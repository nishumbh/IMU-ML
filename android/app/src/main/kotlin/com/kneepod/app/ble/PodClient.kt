package com.kneepod.app.ble

import android.util.Log
import java.security.MessageDigest
import com.kneepod.protocol.Commands
import com.kneepod.protocol.Exercise
import com.kneepod.protocol.FrameException
import com.kneepod.protocol.MarkKind
import com.kneepod.protocol.Opcode
import com.kneepod.protocol.PodErrorCode
import com.kneepod.protocol.PodRecord
import com.kneepod.protocol.PodStatus
import com.kneepod.protocol.RecordReassembler
import com.kneepod.protocol.Role
import com.kneepod.protocol.SegmentReader
import com.kneepod.protocol.WifiState
import kotlinx.coroutines.TimeoutCancellationException
import kotlinx.coroutines.channels.Channel
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withTimeout

/** The pod answered an opcode with an ERROR record. */
class PodErrorException(val error: PodRecord.Error) :
    Exception("${Opcode.name(error.opcode)} refused: ${error.reason}" +
        if (error.session != 0L || error.segment != 0) " (session ${error.session}, segment ${error.segment})" else "") {
    val code: PodErrorCode? get() = PodErrorCode.of(error.code)
}

/** No answer in time. Some refusals are silent (busy STREAM, full job queue): retry later. */
class PodTimeoutException(message: String) : Exception(message)

/**
 * Protocol operations on one connected pod, mirroring the radio commands of
 * tech/iot/tools/ble_share.py. Records carry no request id, so requests are strictly one at a
 * time ([lock]) and stale records are drained before each request (as ble_share's _Link.drain).
 */
class PodClient(val role: Role, val conn: GattConnection) {
    private val reassembler = RecordReassembler()
    private val inbox = Channel<Result<PodRecord>>(Channel.UNLIMITED)
    private val lock = Mutex()
    private val _status = MutableStateFlow<PodStatus?>(null)
    val status: StateFlow<PodStatus?> = _status.asStateFlow()

    /** Records that arrive outside a request (e.g. EVENT after TIME), for logging only. */
    init {
        conn.onData = { bytes ->
            synchronized(reassembler) {
                try {
                    for (rec in reassembler.feed(bytes)) inbox.trySend(Result.success(rec))
                } catch (e: FrameException) {
                    reassembler.reset()
                    inbox.trySend(Result.failure(e))
                }
            }
        }
        conn.onStatus = { bytes ->
            // Below MTU 83 a notification is cut: ignore it, refreshStatus() reads the whole value.
            try {
                _status.value = PodStatus.parse(bytes)
            } catch (e: FrameException) {
                Log.d(TAG, "status notification ignored: ${e.message}")
            }
        }
    }

    /** True when status notifications arrive whole; otherwise poll [refreshStatus]. */
    val wholeStatusNotifications: Boolean get() = conn.mtu >= 83

    suspend fun refreshStatus(): PodStatus {
        val st = PodStatus.parse(conn.readStatus())
        _status.value = st
        return st
    }

    private fun drain() {
        while (inbox.tryReceive().isSuccess) Unit
    }

    private suspend fun next(timeoutMs: Long): PodRecord = try {
        withTimeout(timeoutMs) { inbox.receive() }.getOrThrow()
    } catch (e: TimeoutCancellationException) {
        throw PodTimeoutException("no answer from the $role pod in ${timeoutMs / 1000} s")
    }

    private fun requireSupported(opcode: Int) {
        if (!Commands.supported(role, opcode)) {
            throw IllegalStateException("${Opcode.name(opcode)} is not supported on the $role pod")
        }
    }

    /**
     * Sends [cmd] and feeds every following record to [handle] until it returns non-null.
     * An ERROR record for the same opcode throws [PodErrorException]. [timeoutMs] is per record.
     */
    private suspend fun <T : Any> request(cmd: ByteArray, timeoutMs: Long, handle: (PodRecord) -> T?): T =
        lock.withLock {
            val opcode = cmd[0].toInt() and 0xFF
            requireSupported(opcode)
            drain()
            conn.writeControl(cmd)
            while (true) {
                val rec = next(timeoutMs)
                handle(rec)?.let { return@withLock it }
                if (rec is PodRecord.Error && rec.opcode == opcode) throw PodErrorException(rec)
            }
            @Suppress("UNREACHABLE_CODE")
            error("unreachable")
        }

    private suspend fun awaitOk(cmd: ByteArray, timeoutMs: Long = 10_000): PodRecord.Ok {
        val opcode = cmd[0].toInt() and 0xFF
        return request(cmd, timeoutMs) { it as? PodRecord.Ok }.also { check(it.opcode == opcode) }
    }

    // ---- control (no answer record: START, STOP, EXERCISE only change state) ----

    private suspend fun writeOnly(cmd: ByteArray) = lock.withLock {
        requireSupported(cmd[0].toInt() and 0xFF)
        conn.writeControl(cmd)
    }

    /** START has no answer record; the status shows recording when it worked. */
    suspend fun start(): PodStatus {
        writeOnly(Commands.start())
        return waitForState(recording = true)
    }

    suspend fun stop(): PodStatus {
        writeOnly(Commands.stop())
        return waitForState(recording = false)
    }

    suspend fun setExercise(e: Exercise) = writeOnly(Commands.exercise(e))

    private suspend fun waitForState(recording: Boolean, timeoutMs: Long = 3_000): PodStatus {
        val deadline = System.currentTimeMillis() + timeoutMs
        var st = refreshStatus()
        while (st.recording != recording && System.currentTimeMillis() < deadline) {
            kotlinx.coroutines.delay(250)
            st = refreshStatus()
        }
        if (st.recording != recording) {
            // START refusals (unprovisioned, calibration running, battery) are only on the serial log.
            throw PodTimeoutException(if (recording) "the pod did not start recording" else "the pod did not stop")
        }
        return st
    }

    // ---- setup ----

    suspend fun getInfo(): PodRecord.Info = request(Commands.getInfo(), 10_000) { it as? PodRecord.Info }

    /** PROVISION needs MTU >= 51 for one write; Android falls back to a prepared (long) write. */
    suspend fun provision(blob: ByteArray) {
        if (conn.mtu < 51) Log.w(TAG, "MTU ${conn.mtu} < 51: PROVISION uses a long write") // TODO(hardware): verify
        val cmd = Commands.provision(blob)
        try {
            awaitOk(cmd)
        } finally {
            cmd.fill(0) // the write carries the keys
        }
    }

    /** CAL_STILL: CAL record (pass or reject), then OK or ERROR. Returns the CAL record. */
    suspend fun calStill(seconds: Int): PodRecord.Cal {
        val cmd = Commands.calStill(seconds)
        var cal: PodRecord.Cal? = null
        try {
            request(cmd, seconds * 1000L + 15_000) { rec ->
                if (rec is PodRecord.Cal) cal = rec
                rec as? PodRecord.Ok
            }
        } catch (e: PodErrorException) {
            // not_still comes after a CAL record that says why; return it to the UI.
            cal?.let { return it }
            throw e
        }
        return requireNotNull(cal) { "OK without a CAL record" }
    }

    suspend fun mark(kind: MarkKind): PodRecord.Mark {
        var mark: PodRecord.Mark? = null
        request(Commands.mark(kind), 10_000) { rec ->
            if (rec is PodRecord.Mark) mark = rec
            rec as? PodRecord.Ok
        }
        return requireNotNull(mark) { "OK without a MARK record" }
    }

    suspend fun time(unixMillis: Long = System.currentTimeMillis()) = awaitOk(Commands.time(unixMillis))

    suspend fun shankSync() = awaitOk(Commands.shankSync())

    /** GETCAL (both pods): the stored calibration as a CAL record with status 5, or ERROR not_calibrated. */
    suspend fun getCal(): PodRecord.Cal = request(Commands.getCal(), 10_000) { it as? PodRecord.Cal }

    /** CLEAR_BONDS: OK, then the pod deletes every bond once this link has closed. */
    suspend fun clearBonds(): PodRecord.Ok = awaitOk(Commands.clearBonds())

    // ---- Wi-Fi sync (thigh) ----

    /** WIFI_SET (built by Commands.wifiSet). The write carries the password and the sync key: wiped after. */
    suspend fun wifiSet(cmd: ByteArray) {
        check((cmd[0].toInt() and 0xFF) == Opcode.WIFI_SET)
        try {
            awaitOk(cmd)
        } finally {
            cmd.fill(0)
        }
    }

    suspend fun wifiClear() = awaitOk(Commands.wifiClear())

    /**
     * WIFI_SYNC: OK, then WIFI records (stopping, connecting, serving). Returns the first record in
     * state serving (IP, port, sync id), or the idle record that ends a failed start (its result
     * says why). ERROR not_ready throws [PodErrorException] (segment 1 = no credentials, 2 = a sync
     * is already running). [timeoutMs] is per record: stopping takes up to 5 s, joining up to 20 s.
     */
    suspend fun wifiSync(timeoutMs: Long = 40_000, onRecord: (PodRecord.Wifi) -> Unit = {}): PodRecord.Wifi {
        var started = false
        return request(Commands.wifiSync(), timeoutMs) { rec ->
            when {
                rec is PodRecord.Ok && rec.opcode == Opcode.WIFI_SYNC -> { started = true; null }
                rec is PodRecord.Wifi -> {
                    onRecord(rec)
                    if (rec.state != WifiState.IDLE) started = true
                    rec.takeIf { it.state == WifiState.SERVING || (started && it.state == WifiState.IDLE) }
                }
                else -> null
            }
        }
    }

    // ---- live stream ----

    /** One STREAM pull: records from [startSeq] up to and including END. */
    suspend fun stream(startSeq: Long, idleTimeoutMs: Long = 5_000): List<PodRecord> {
        val out = ArrayList<PodRecord>()
        request(Commands.stream(startSeq), idleTimeoutMs) { rec ->
            out += rec
            rec as? PodRecord.End
        }
        return out
    }

    // ---- flash log ----

    suspend fun list(): List<PodRecord.Seg> {
        val segs = ArrayList<PodRecord.Seg>()
        request(Commands.list(), 15_000) { rec ->
            if (rec is PodRecord.Seg) segs += rec
            rec as? PodRecord.ListEnd
        }
        return segs
    }

    /**
     * READ one segment from have.size, resuming after a stall (ble_share._read_segment).
     * [savePart] is called with everything received so far after each attempt (for resume).
     */
    suspend fun readSegment(
        seg: PodRecord.Seg,
        have: ByteArray,
        savePart: (ByteArray) -> Unit,
        onProgress: (Long) -> Unit,
        attempts: Int = 5,
        idleTimeoutMs: Long = 15_000,
    ): ByteArray {
        var prefix = if (have.size > seg.size) ByteArray(0) else have
        repeat(attempts) {
            val reader = SegmentReader(seg.session, seg.segment, prefix)
            var stalled = false
            try {
                request(Commands.read(seg.session, seg.segment, prefix.size.toLong()), idleTimeoutMs) { rec ->
                    val st = reader.feed(rec)
                    if (rec is PodRecord.SegData) onProgress(reader.size.toLong())
                    st.takeIf { it != SegmentReader.State.READING }
                }
            } catch (e: PodTimeoutException) {
                stalled = true
            }
            val data = reader.data()
            savePart(data)
            when (reader.state) {
                SegmentReader.State.DONE -> return data
                SegmentReader.State.ERROR -> throw IllegalStateException("READ refused: ${reader.message}")
                SegmentReader.State.BAD -> { Log.w(TAG, "READ bad: ${reader.message}; restarting at 0"); prefix = ByteArray(0) }
                SegmentReader.State.READING -> { Log.w(TAG, "READ stalled=$stalled; resuming at ${data.size}"); prefix = data }
            }
        }
        throw PodTimeoutException("READ failed after $attempts attempts; sync again to resume")
    }

    suspend fun ack(session: Long, segment: Int) = awaitOk(Commands.ack(session, segment))

    suspend fun delete(session: Long, segment: Int) = awaitOk(Commands.delete(session, segment))

    // ---- firmware OTA over BLE (both pods; A/B slots) ----
    // For OTA opcodes the OK record's session field carries bytes written so far.
    // The pod refuses OTA_BEGIN while recording (ERROR recording) and verifies the
    // SHA-256 at OTA_END before switching the boot slot and rebooting; a failed
    // boot rolls back to the previous slot in the bootloader.

    /**
     * Sends a whole firmware image: OTA_BEGIN (SHA-256 of [image]), 128-byte OTA_WRITE chunks
     * (each retried up to 3 times on timeout; the pod re-ACKs a repeated chunk idempotently),
     * then OTA_END. After the END OK the pod reboots into the new slot and the link drops, so a
     * timeout/disconnect while awaiting the END reply counts as success; an ERROR reply (hash
     * mismatch, recording, ...) is a real failure via [PodErrorException]. [image] is not mutated.
     */
    suspend fun otaUpdate(
        image: ByteArray,
        version: Int = 1,
        onProgress: (written: Long, total: Long) -> Unit = { _, _ -> },
    ) {
        val sha256 = MessageDigest.getInstance("SHA-256").digest(image)
        val st = runCatching { refreshStatus() }.getOrNull()
        // fw 1.2+: big unanswered OTA_STREAM chunks with periodic acknowledged checkpoints. Older
        // pods (some test builds were labelled 1.1 without it): one acknowledged 128-byte OTA_WRITE
        // at a time, the only route they know.
        val fast = st != null && (st.fwMajor > 1 || (st.fwMajor == 1 && st.fwMinor >= 2)) &&
            conn.mtu >= 3 + 5 + Commands.OTA_CHUNK_MAX
        val chunkMax = if (fast) Commands.OTA_CHUNK_MAX else Commands.OTA_CHUNK_MAX_V10
        Log.i(TAG, "OTA: ${image.size} B, ${if (fast) "fast stream" else "acknowledged"} route, chunk $chunkMax, MTU ${conn.mtu}")
        conn.setHighPriority(true)
        try {
            try {
                awaitOk(Commands.otaBegin(version, image.size.toLong(), sha256), 20_000)
            } catch (e: PodErrorException) {
                if (e.code != PodErrorCode.BUSY) throw e
                // fw 1.0 keeps an unfinished transfer until OTA_ABORT (1.1+ replaces it itself).
                otaAbortQuietly()
                awaitOk(Commands.otaBegin(version, image.size.toLong(), sha256), 20_000)
            }
            if (fast) streamImage(image, chunkMax, onProgress) else writeImageAcked(image, chunkMax, onProgress)
        } finally {
            conn.setHighPriority(false)
        }
        try {
            awaitOk(Commands.otaEnd(), 10_000)
        } catch (e: PodErrorException) {
            throw e // hash/size refusal: the pod stays on the old firmware
        } catch (e: PodTimeoutException) {
            // Expected on success: the pod rebooted before the OK could be read.
        } catch (e: BleException) {
            // Link dropped during the reboot: also expected on success.
        }
    }

    private fun chunkAt(image: ByteArray, offset: Long, max: Int): ByteArray =
        image.copyOfRange(offset.toInt(), minOf(image.size, offset.toInt() + max))

    /** One acknowledged OTA_WRITE; returns bytes written on the pod, or the offset it expects. */
    private suspend fun checkpoint(image: ByteArray, offset: Long, max: Int): Long {
        val chunk = chunkAt(image, offset, max)
        var attempt = 0
        while (true) {
            try {
                return awaitOk(Commands.otaWrite(offset, chunk), 10_000).session
            } catch (e: PodTimeoutException) {
                if (++attempt >= 3) throw e
                Log.w(TAG, "OTA checkpoint at $offset timed out, retrying ($attempt/3)")
            } catch (e: PodErrorException) {
                // Wrong offset: a streamed chunk was lost or dropped (queue full). The pod says
                // where it is; continue from there.
                if (e.code == PodErrorCode.BAD_ARG && e.error.segment == DETAIL_VALUE && e.error.session in 0..offset) {
                    return e.error.session
                }
                throw e
            }
        }
    }

    /**
     * The fast route: [STREAM_BURST] - 1 unanswered OTA_STREAM writes (each only waits for the
     * ATT write response, one connection event), then one acknowledged checkpoint that returns
     * the pod's real position. Lost chunks cost one rewind; the SHA-256 at OTA_END decides.
     */
    private suspend fun streamImage(image: ByteArray, max: Int, onProgress: (Long, Long) -> Unit) {
        val total = image.size.toLong()
        var written = 0L
        var rewinds = 0
        while (written < total) {
            var o = written
            var sent = 0
            lock.withLock {
                drain()
                while (sent < STREAM_BURST - 1 && o + max < total) {
                    conn.writeControl(Commands.otaStream(o, chunkAt(image, o, max)))
                    o += max
                    sent++
                }
            }
            val now = checkpoint(image, o, max)
            if (now < o + minOf(max.toLong(), total - o)) {
                if (++rewinds > MAX_REWINDS) throw IllegalStateException("too many lost chunks; move the phone closer and retry")
                Log.w(TAG, "OTA: pod at $now, sent to ${o + max}: rewinding")
            }
            written = now
            onProgress(written, total)
        }
    }

    /**
     * The fw 1.0 route: acknowledged OTA_WRITEs, [LEGACY_WINDOW] in flight per round trip (fw 1.0
     * queues 4 jobs). After each batch the pod's own position (the last OK, or the offset a
     * BAD_ARG asks for) decides where the next batch starts, so a dropped write is just re-sent.
     */
    private suspend fun writeImageAcked(image: ByteArray, max: Int, onProgress: (Long, Long) -> Unit) {
        val total = image.size.toLong()
        var written = 0L
        var stalls = 0
        while (written < total) {
            val pos = lock.withLock {
                drain()
                var o = written
                var sent = 0
                while (sent < LEGACY_WINDOW && o < total) {
                    conn.writeControl(Commands.otaWrite(o, chunkAt(image, o, max)))
                    o += max
                    sent++
                }
                var best = -1L
                repeat(sent) {
                    val rec = try { next(10_000) } catch (e: PodTimeoutException) { return@withLock best }
                    when {
                        rec is PodRecord.Ok && rec.opcode == Opcode.OTA_WRITE -> best = maxOf(best, rec.session)
                        rec is PodRecord.Error && rec.opcode == Opcode.OTA_WRITE -> {
                            if (rec.code == PodErrorCode.BAD_ARG.code && rec.segment == DETAIL_VALUE) best = maxOf(best, rec.session)
                            else if (rec.code != PodErrorCode.BUSY.code) throw PodErrorException(rec)
                        }
                    }
                }
                best
            }
            if (pos > written) { written = pos; stalls = 0 } else if (++stalls > 5) {
                throw IllegalStateException("the pod stopped taking the update at $written bytes")
            }
            onProgress(written, total)
        }
    }

    /** Best-effort OTA_ABORT (after a cancelled [otaUpdate]); failures are ignored. */
    suspend fun otaAbortQuietly() {
        runCatching { awaitOk(Commands.otaAbort(), 3_000) }
    }

    companion object {
        private const val LEGACY_WINDOW = 3 // fw 1.0 job queue is 4 deep
        private const val STREAM_BURST = 32 // chunks per checkpoint (about 7.4 KB)
        private const val MAX_REWINDS = 200
        private const val DETAIL_VALUE = 2 // ERROR detail: bad value (here: offset)
        private const val TAG = "PodClient"
    }
}
