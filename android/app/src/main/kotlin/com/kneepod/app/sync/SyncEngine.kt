package com.kneepod.app.sync

import com.kneepod.app.ble.PodClient
import com.kneepod.app.ble.PodErrorException
import com.kneepod.app.ble.PodRepository
import com.kneepod.app.data.AppPrefs
import com.kneepod.app.data.SessionStore
import com.kneepod.protocol.FrameException
import com.kneepod.protocol.PodErrorCode
import com.kneepod.protocol.PodRecord
import com.kneepod.protocol.Role
import com.kneepod.protocol.SegmentFile
import com.kneepod.protocol.crc32
import com.kneepod.protocol.segmentsToSync
import kotlinx.coroutines.delay

/**
 * Shared multi-step routines (firmware README "First-connection flow" and "Later syncs").
 */
class PodOps(private val repo: PodRepository) {
    /**
     * Opens the shank's BLE: thigh STOP (if recording) + SHANK_SYNC, wait, then scan for and connect
     * to the shank. Runs [block] with the shank, disconnects it, and STARTs the thigh again in a
     * finally if it was recording (the shank closes BLE again as soon as it sees RECORDING).
     */
    suspend fun <T> withShank(log: (String) -> Unit, block: suspend (PodClient) -> T): T {
        val thigh = repo.connect(Role.THIGH)
        val wasRecording = thigh.refreshStatus().recording
        try {
            if (wasRecording) {
                log("Thigh: STOP")
                thigh.stop()
            }
            try {
                thigh.shankSync()
                log("Thigh: SHANK_SYNC sent; the shank opens BLE within a second")
            } catch (e: PodErrorException) {
                // not_ready: thigh unprovisioned or no link; an unprovisioned shank advertises anyway.
                log("Thigh refused SHANK_SYNC (${e.error.reason}); trying the shank anyway")
            }
            delay(1_500)
            log("Looking for the shank...")
            if (!repo.scanFor(Role.SHANK, 20_000)) {
                throw IllegalStateException("The shank is not advertising. Is it on? (or: switch the thigh off and wait 30 s)")
            }
            val shank = repo.connect(Role.SHANK)
            try {
                return block(shank)
            } finally {
                repo.disconnect(Role.SHANK)
            }
        } finally {
            if (wasRecording) {
                log("Thigh: START")
                runCatching { repo.connect(Role.THIGH).start() }.onFailure { log("Thigh START failed: ${it.message}") }
            }
        }
    }

    /** STOP (if recording), CAL_STILL, START again (thigh). The shank never records with BLE on. */
    suspend fun calibrate(client: PodClient, seconds: Int, log: (String) -> Unit) =
        if (client.role == Role.THIGH) {
            val wasRecording = client.refreshStatus().recording
            try {
                if (wasRecording) client.stop()
                client.calStill(seconds)
            } finally {
                if (wasRecording) runCatching { client.start() }.onFailure { log("START failed: ${it.message}") }
            }
        } else {
            client.calStill(seconds)
        }
}

/** Progress of a log sync, for the Sync screen. */
data class SyncProgress(
    val role: Role,
    val segment: String,
    val index: Int,
    val total: Int,
    val bytes: Long,
    val size: Long,
)

/**
 * Flash log sync over BLE (ble_share cmd_sync): LIST, READ every unacked segment with resume from a
 * .part file, check SEGEND size + CRC, decode every chunk (all CRCs), save, then ACK. A segment is
 * acked only once it is on disk and fully parsed.
 */
class SyncEngine(
    private val repo: PodRepository,
    private val ops: PodOps,
    private val store: SessionStore,
    private val prefs: AppPrefs,
) {
    suspend fun syncThigh(log: (String) -> Unit, progress: (SyncProgress?) -> Unit): Int =
        syncClient(repo.connect(Role.THIGH), log, progress)

    suspend fun syncShank(log: (String) -> Unit, progress: (SyncProgress?) -> Unit): Int =
        ops.withShank(log) { shank -> syncClient(shank, log, progress) }

    private suspend fun syncClient(client: PodClient, log: (String) -> Unit, progress: (SyncProgress?) -> Unit): Int {
        val role = client.role
        val segs = try {
            client.list()
        } catch (e: PodErrorException) {
            if (e.code == PodErrorCode.NO_LOG) throw IllegalStateException("$role: the log is not mounted") else throw e
        }
        val todo = segmentsToSync(segs)
        log("$role: ${segs.size} sealed segments, ${todo.size} to sync")
        var done = 0
        for ((i, seg) in todo.withIndex()) {
            val base = SegmentFile.basename(seg.session, seg.segment)
            val have = store.readPart(role, seg)
            if (have.isNotEmpty()) log("$base: resuming at ${have.size} of ${seg.size} bytes")
            progress(SyncProgress(role, base, i + 1, todo.size, have.size.toLong(), seg.size))
            val data = client.readSegment(
                seg, have,
                savePart = { store.writePart(role, seg, it) },
                onProgress = { n -> progress(SyncProgress(role, base, i + 1, todo.size, n, seg.size)) },
            )
            val parsed = verifyAndSave(role, seg, data)
            client.ack(seg.session, seg.segment)
            // The phone now holds the only copy (saved and verified above): free the pod.
            val gone = runCatching { client.delete(seg.session, seg.segment) }.isSuccess
            log("$base: ${parsed.rows.size} rows verified, saved, acked${if (gone) " and deleted from the pod" else " (delete failed; kept)"}")
            done++
        }
        // Segments synced earlier (acked) but still on the pod, e.g. after a Wi-Fi sync.
        val cleaned = cleanSynced(client, segs.filter { it.acked })
        if (cleaned > 0) log("$role: removed $cleaned already-synced segments from the pod")
        progress(null)
        return done
    }

    /** DELETE every acked segment in [acked] whose file is on this phone. Returns how many went. */
    private suspend fun cleanSynced(client: PodClient, acked: List<PodRecord.Seg>): Int {
        var n = 0
        for (seg in acked) {
            if (!store.has(client.role, seg)) continue // never delete what the phone lacks
            if (runCatching { client.delete(seg.session, seg.segment) }.isSuccess) n++
        }
        return n
    }

    /** Thigh and shank: delete synced segments only (no download). For the Pods page. */
    suspend fun cleanThigh(): Int {
        val c = repo.connect(Role.THIGH)
        return cleanSynced(c, c.list().filter { it.acked })
    }

    suspend fun cleanShank(log: (String) -> Unit): Int =
        ops.withShank(log) { c -> cleanSynced(c, c.list().filter { it.acked }) }

    /**
     * Wipes a pod's log: every sealed segment is ACKed (if not yet) and DELETEd, synced or not.
     * The pod only deletes acked segments, so this is ACK + DELETE. Recording must be stopped
     * first (the open segment is not sealed). Returns how many segments went.
     */
    private suspend fun eraseAll(client: PodClient, log: (String) -> Unit): Int {
        var n = 0
        for (seg in client.list()) {
            try {
                if (!seg.acked) client.ack(seg.session, seg.segment)
                client.delete(seg.session, seg.segment)
                n++
            } catch (e: PodErrorException) {
                log("${client.role}: could not erase ${SegmentFile.basename(seg.session, seg.segment)}: ${e.message}")
            }
        }
        log("${client.role}: erased $n segments")
        return n
    }

    suspend fun eraseThigh(log: (String) -> Unit): Int {
        val c = repo.connect(Role.THIGH)
        if (c.refreshStatus().recording) { log("Thigh: STOP before erasing"); c.stop() }
        return eraseAll(c, log)
    }

    suspend fun eraseShank(log: (String) -> Unit): Int = ops.withShank(log) { c -> eraseAll(c, log) }

    /**
     * Shared by the BLE and the Wi-Fi sync: parses the whole segment (header CRC and every chunk
     * CRC), checks the role, saves it (.kpl + index) and keeps the newest calibration. Throws, and
     * the caller must not ACK, when anything is wrong (a bad .part is dropped so the next sync
     * starts at 0).
     */
    fun verifyAndSave(role: Role, seg: PodRecord.Seg, data: ByteArray): SegmentFile {
        val base = SegmentFile.basename(seg.session, seg.segment)
        val parsed = try {
            SegmentFile.parse(data)
        } catch (e: FrameException) {
            store.dropPart(role, seg)
            throw IllegalStateException("$base: bad segment (${e.message}); not acked")
        }
        if (parsed.header.role != role) {
            throw IllegalStateException("$base: header says ${parsed.header.role}, expected $role; not acked")
        }
        store.commit(role, seg, data, parsed, crc32(data))
        prefs.updateCalibration(role, parsed.header.calibration)
        return parsed
    }
}
