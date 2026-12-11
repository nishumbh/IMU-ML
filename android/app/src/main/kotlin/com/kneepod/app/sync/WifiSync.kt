package com.kneepod.app.sync

import android.content.Context
import com.kneepod.app.ble.PodErrorException
import com.kneepod.app.ble.PodTimeoutException
import com.kneepod.app.ble.PodRepository
import com.kneepod.app.data.SessionStore
import com.kneepod.app.data.WifiKeyStore
import com.kneepod.protocol.Commands
import com.kneepod.protocol.PodErrorCode
import com.kneepod.protocol.PodRecord
import com.kneepod.protocol.Role
import com.kneepod.protocol.SegmentFile
import com.kneepod.protocol.WifiCrypto
import com.kneepod.protocol.WifiResult
import com.kneepod.protocol.WifiSession
import com.kneepod.protocol.WifiState
import com.kneepod.protocol.WifiUrls
import com.kneepod.protocol.segmentsToSync
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.NonCancellable
import kotlinx.coroutines.delay
import kotlinx.coroutines.withContext
import java.io.IOException

/**
 * Wi-Fi log sync of the thigh (firmware README "Wi-Fi sync"; the reference client is
 * ble_share.py wifi-set / wifi-sync). The shank always syncs over BLE.
 */
interface WifiSync {
    val available: Boolean

    /** SSID of the stored credentials (for display), or null when none were sent from this phone. */
    fun configuredSsid(): String?

    /** WIFI_SET to the thigh with a new random sync key (kept in the Keystore). */
    suspend fun sendCredentials(ssid: String, password: String, log: (String) -> Unit)

    /** WIFI_CLEAR on the thigh and forgets the sync key. */
    suspend fun clearCredentials(log: (String) -> Unit)

    /** WIFI_SYNC over BLE, then every unsynced segment over HTTP into the same [SessionStore]. */
    suspend fun sync(log: (String) -> Unit, progress: (SyncProgress?) -> Unit): Int
}

class WifiSyncEngine(
    private val context: Context,
    private val repo: PodRepository,
    private val engine: SyncEngine,
    private val store: SessionStore,
    private val keys: WifiKeyStore,
) : WifiSync {
    override val available = true

    override fun configuredSsid(): String? = keys.ssid()

    override suspend fun sendCredentials(ssid: String, password: String, log: (String) -> Unit) {
        require(password.all { it.code in 0x20..0x7E }) { "the password must be printable ASCII" }
        val thigh = repo.connect(Role.THIGH)
        val key = WifiCrypto.generateSyncKey()
        try {
            val pw = password.toByteArray(Charsets.US_ASCII)
            val cmd = try {
                Commands.wifiSet(ssid.toByteArray(Charsets.UTF_8), pw, key)
            } finally {
                pw.fill(0)
            }
            if (cmd.size > thigh.conn.mtu - 3) log("WIFI_SET is ${cmd.size} B: long write (MTU ${thigh.conn.mtu})")
            val wasRecording = thigh.refreshStatus().recording
            try {
                if (wasRecording) {
                    log("Thigh: STOP for WIFI_SET (it is refused while recording)")
                    thigh.stop()
                }
                try {
                    thigh.wifiSet(cmd) // wipes cmd
                } catch (e: PodErrorException) {
                    throw IllegalStateException(wifiSetError(e))
                }
            } finally {
                if (wasRecording) {
                    log("Thigh: START")
                    runCatching { repo.connect(Role.THIGH).start() }.onFailure { log("Thigh START failed: ${it.message}") }
                }
            }
            keys.save(thigh.conn.device.address, ssid, key)
            log("Thigh: Wi-Fi credentials stored for \"$ssid\"; sync key saved on this phone (Keystore)")
        } finally {
            key.fill(0)
        }
    }

    override suspend fun clearCredentials(log: (String) -> Unit) {
        val thigh = repo.connect(Role.THIGH)
        try {
            thigh.wifiClear()
        } catch (e: PodErrorException) {
            if (e.code == PodErrorCode.NOT_READY) throw IllegalStateException("The thigh is syncing over Wi-Fi now; try again after it ends")
            throw e
        }
        keys.clear()
        log("Thigh: Wi-Fi credentials erased; sync key forgotten")
    }

    override suspend fun sync(log: (String) -> Unit, progress: (SyncProgress?) -> Unit): Int {
        val thigh = repo.connect(Role.THIGH)
        val key = keys.load(thigh.conn.device.address)
            ?: throw IllegalStateException("No Wi-Fi sync key for this thigh: save the Wi-Fi network first")
        try {
            val st = thigh.refreshStatus()
            if (!st.wifiCreds) throw IllegalStateException("The thigh has no Wi-Fi credentials: save the Wi-Fi network first")
            val network = findWifiNetwork(context)
                ?: throw IllegalStateException("Connect this phone to the same Wi-Fi network as the thigh first")
            val wasRecording = st.recording

            val serving = try {
                thigh.wifiSync { log("Thigh Wi-Fi: ${it.stateLabel}" + if (it.state == WifiState.IDLE) " (${WifiResult.label(it.result)})" else "") }
            } catch (e: PodErrorException) {
                throw IllegalStateException(
                    when (e.error.segment) {
                        1 -> "The thigh has no Wi-Fi credentials: save the Wi-Fi network first"
                        2 -> "A Wi-Fi sync is already running on the thigh (wait, or STOP it)"
                        else -> e.message ?: "WIFI_SYNC refused"
                    },
                )
            } catch (e: PodTimeoutException) {
                // Unknown state (still joining?): end it so the thigh does not stay off ESP-NOW.
                withContext(NonCancellable) { finish(false, wasRecording, log) }
                throw IllegalStateException("The thigh did not report its Wi-Fi address in time; sync ended")
            }
            if (serving.state != WifiState.SERVING) {
                throw IllegalStateException("The thigh's Wi-Fi sync ended: ${WifiResult.describe(serving.result)}")
            }
            log("Thigh: recording paused; the shank opens BLE for its own sync")

            var ok = false
            var count = 0
            try {
                count = withContext(Dispatchers.IO) { download(network, serving, key, log, progress) }
                ok = true
            } finally {
                withContext(NonCancellable) {
                    progress(null)
                    finish(ok, wasRecording, log)
                }
            }
            // Wi-Fi has no DELETE: clear the segments just saved and acked over Bluetooth.
            runCatching { engine.cleanThigh() }
                .onSuccess { if (it > 0) log("Thigh: removed $it synced segments from the pod") }
                .onFailure { log("Thigh: could not clear synced segments yet (${it.message}); the next sync will") }
            log("Now sync the shank over Bluetooth (\"Sync shank only\"): it opened BLE when the sync began")
            return count
        } finally {
            key.fill(0)
        }
    }

    /** Blocking HTTP part (ble_share._http_sync): LIST, READ with resume, verify, save, ACK, done. */
    private suspend fun download(
        network: android.net.Network,
        serving: PodRecord.Wifi,
        key: ByteArray,
        log: (String) -> Unit,
        progress: (SyncProgress?) -> Unit,
    ): Int {
        val port = serving.port.takeIf { it != 0 } ?: WifiUrls.HTTP_PORT
        var host = serving.ipText.takeIf { serving.hasIp && PodHttpTransport.isPodAddress(it) }
        if (host == null) {
            log("No usable IP in the WIFI record (${serving.ipText}); looking for the thigh with mDNS")
            host = discoverThigh(context)?.first ?: throw IllegalStateException("The thigh was not found on the Wi-Fi network")
        }
        val transport = PodHttpTransport(network, host, port)
        WifiSession(transport, key, serving.syncId).use { s ->
            val (info, _) = try {
                s.info()
            } catch (e: IOException) {
                log("No answer from $host:$port (${e.message}); looking for the thigh with mDNS")
                val found = discoverThigh(context) ?: throw IllegalStateException(
                    "Cannot reach the thigh at $host:$port. Is the phone on the same Wi-Fi (and not a guest network)?",
                )
                transport.host = found.first
                transport.port = found.second
                s.info()
            }
            if (info.role != Role.THIGH) throw IllegalStateException("The pod at ${transport.host} reports role ${info.role}")
            log("Thigh at http://${transport.host}:${transport.port}")
            val segs = s.list()
            val todo = segmentsToSync(segs)
            log("THIGH: ${segs.size} sealed segments, ${todo.size} to sync (over Wi-Fi)")
            for ((i, seg) in todo.withIndex()) {
                val base = SegmentFile.basename(seg.session, seg.segment)
                val have = store.readPart(Role.THIGH, seg)
                if (have.isNotEmpty()) log("$base: resuming at ${have.size} of ${seg.size} bytes")
                progress(SyncProgress(Role.THIGH, base, i + 1, todo.size, have.size.toLong(), seg.size))
                val data = s.downloadSegment(
                    seg, have,
                    savePart = { store.writePart(Role.THIGH, seg, it) },
                    onProgress = { n -> progress(SyncProgress(Role.THIGH, base, i + 1, todo.size, n, seg.size)) },
                )
                val parsed = engine.verifyAndSave(Role.THIGH, seg, data)
                s.ack(seg.session, seg.segment)
                log("$base: ${parsed.rows.size} rows verified, saved and acked")
            }
            s.done()
            return todo.size
        }
    }

    /**
     * After POST /v1/done the pod tears down and resumes recording by itself (if it was
     * recording). After a failure the app ends the sync with a BLE STOP (no resume) and STARTs the
     * thigh again itself if it was recording (ble_share cmd_wifi_sync).
     */
    private suspend fun finish(ok: Boolean, wasRecording: Boolean, log: (String) -> Unit) {
        try {
            var thigh = repo.connect(Role.THIGH)
            if (!ok) {
                log("Ending the Wi-Fi sync over Bluetooth (STOP)")
                runCatching { thigh.stop() }.onFailure { log("STOP failed: ${it.message}") }
            }
            val end = waitIdle(log)
            if (end != null) log("Thigh: Wi-Fi sync ended (${WifiResult.label(end)}), link to the shank restored")
            if (!ok && wasRecording) {
                log("Thigh: START")
                thigh = repo.connect(Role.THIGH)
                runCatching { thigh.start() }.onFailure { log("Thigh START failed: ${it.message}") }
            } else if (ok && wasRecording) {
                log("Thigh: recording again (new segment, same session)")
            }
        } catch (e: Exception) {
            log("Could not confirm the end of the sync over Bluetooth: ${e.message}")
        }
    }

    /** Polls the status Wi-Fi byte until the sync is idle (teardown done). Returns the last result. */
    private suspend fun waitIdle(log: (String) -> Unit, timeoutMs: Long = 30_000): Int? {
        val deadline = System.currentTimeMillis() + timeoutMs
        while (System.currentTimeMillis() < deadline) {
            val st = runCatching { repo.connect(Role.THIGH).refreshStatus() }.getOrNull()
            if (st != null && st.wifiState == WifiState.IDLE) return st.wifiLastResult
            delay(500)
        }
        log("The thigh still reports a Wi-Fi sync after ${timeoutMs / 1000} s")
        return null
    }

    private fun wifiSetError(e: PodErrorException): String = when (e.code) {
        PodErrorCode.RECORDING -> "The thigh is recording (STOP first)"
        PodErrorCode.NOT_READY -> "A Wi-Fi sync is running on the thigh"
        PodErrorCode.BAD_ARG -> "The thigh refused the " + when (e.error.segment) {
            1 -> "message length"; 2 -> "SSID"; 3 -> "password"; 4 -> "sync key"; else -> "settings"
        }
        else -> e.message ?: "WIFI_SET refused"
    }
}
