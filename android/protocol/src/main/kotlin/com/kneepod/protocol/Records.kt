package com.kneepod.protocol

/**
 * Records on the data characteristic: type u8, length u8, payload. Payload lengths are checked
 * exactly like ble_share.parse_record.
 */
sealed class PodRecord {
    /** ROW: seq u32, t_ms u32, flags u8, 12 x i16 raw counts (thigh 6 then shank 6). */
    data class Row(val seq: Long, val tMs: Long, val flags: Int, val raw: IntArray) : PodRecord() {
        override fun equals(other: Any?) = other is Row && seq == other.seq && tMs == other.tMs &&
            flags == other.flags && raw.contentEquals(other.raw)
        override fun hashCode() = (seq * 31 + flags).hashCode() * 31 + raw.contentHashCode()
    }

    data class End(val next: Long) : PodRecord()
    data class Gap(val first: Long, val count: Long, val reason: Int) : PodRecord()
    data class Event(val seq: Long, val exercise: Int) : PodRecord()
    data class Range(val oldest: Long, val next: Long) : PodRecord()
    data class Seg(
        val session: Long, val segment: Int, val size: Long,
        val firstSeq: Long, val lastSeq: Long, val acked: Boolean,
    ) : PodRecord()

    class SegData(val offset: Long, val data: ByteArray) : PodRecord() {
        override fun toString() = "SegData(offset=$offset, ${data.size} B)"
    }

    data class SegEnd(val session: Long, val segment: Int, val size: Long, val crc: Long) : PodRecord()
    data class Error(val opcode: Int, val code: Int, val session: Long, val segment: Int) : PodRecord() {
        val reason: String get() = PodErrorCode.label(code)
    }

    data class ListEnd(val count: Int) : PodRecord()
    data class Ok(val opcode: Int, val session: Long, val segment: Int) : PodRecord()
    data class Info(
        val role: Role?, val roleCode: Int, val mac: ByteArray, val fwMajor: Int, val fwMinor: Int,
        val flags: Int, val calibVersion: Int, val sessionCounter: Long,
    ) : PodRecord() {
        val provisioned get() = flags and 0x01 != 0
        val calibrated get() = flags and 0x02 != 0
        val recording get() = flags and 0x04 != 0
        val pendingReboot get() = flags and 0x08 != 0
        /** Thigh: Wi-Fi credentials and sync key stored (POD_INFO_WIFI_CREDS). */
        val wifiCreds get() = flags and INFO_WIFI_CREDS != 0
        /** Thigh: a Wi-Fi sync is running (POD_INFO_WIFI_ACTIVE). */
        val wifiActive get() = flags and INFO_WIFI_ACTIVE != 0
        val firmware get() = "$fwMajor.$fwMinor"
        val macText get() = Mac.format(mac)
        override fun equals(other: Any?) = other is Info && roleCode == other.roleCode &&
            mac.contentEquals(other.mac) && fwMajor == other.fwMajor && fwMinor == other.fwMinor &&
            flags == other.flags && calibVersion == other.calibVersion && sessionCounter == other.sessionCounter
        override fun hashCode() = mac.contentHashCode() * 31 + sessionCounter.hashCode()
    }

    /**
     * CAL: answer to CAL_STILL (a measurement, then OK or ERROR) or to GETCAL (status 5 = stored:
     * the record in force, samples, |mean accel| and the stds all 0). Raw counts; corrected = raw - value.
     */
    data class Cal(
        val status: Int, val calibVersion: Int, val samples: Int,
        val gyroBias: List<Int>, val accelOffset: List<Int>, val accelNorm: Float,
        val gyroStd: List<Float>, val accelStd: List<Float>, val unixS: Long,
    ) : PodRecord() {
        /** A fresh measurement that passed (false for a stored record). */
        val ok get() = status == CalStatus.OK
        /** GETCAL answer: the stored calibration, not a measurement. */
        val stored get() = status == CalStatus.STORED
        val statusLabel: String get() = CalStatus.label(status)
    }

    data class Mark(val session: Long, val seq: Long, val kind: Int) : PodRecord()

    /** WIFI (0x0F, thigh): state, result, IPv4 (a.b.c.d order), port, sync id. On every state change. */
    class Wifi(val state: Int, val result: Int, val ip: ByteArray, val port: Int, val syncId: ByteArray) : PodRecord() {
        val ipText: String get() = ip.joinToString(".") { (it.toInt() and 0xFF).toString() }
        val hasIp: Boolean get() = ip.any { it.toInt() != 0 }
        val stateLabel: String get() = WifiState.label(state)
        val resultLabel: String get() = WifiResult.label(result)
        override fun equals(other: Any?) = other is Wifi && state == other.state && result == other.result &&
            ip.contentEquals(other.ip) && port == other.port && syncId.contentEquals(other.syncId)
        override fun hashCode() = (state * 31 + result) * 31 + ip.contentHashCode()
        override fun toString() = "Wifi($stateLabel, $resultLabel, $ipText:$port)"
    }

    companion object {
        const val ROW_PAYLOAD = 33
        const val SEGDATA_MAX = 200
        const val INFO_PAYLOAD = 17
        const val CAL_PAYLOAD = 49
        const val MARK_PAYLOAD = 9
        const val WIFI_PAYLOAD = 16
        const val INFO_WIFI_CREDS = 0x10
        const val INFO_WIFI_ACTIVE = 0x20

        fun parse(type: Int, p: ByteArray): PodRecord {
            fun want(n: Int, name: String) {
                if (p.size != n) throw FrameException("$name payload is ${p.size} bytes, want $n")
            }
            return when (type) {
                RecordType.ROW -> {
                    want(ROW_PAYLOAD, "row")
                    Row(p.u32(0), p.u32(4), p.u8(8), IntArray(12) { p.i16(9 + 2 * it) })
                }
                RecordType.GAP -> { want(9, "gap"); Gap(p.u32(0), p.u32(4), p.u8(8)) }
                RecordType.EVENT -> { want(5, "event"); Event(p.u32(0), p.u8(4)) }
                RecordType.RANGE -> { want(8, "range"); Range(p.u32(0), p.u32(4)) }
                RecordType.END -> { want(4, "end"); End(p.u32(0)) }
                RecordType.SEG -> {
                    want(19, "seg")
                    Seg(p.u32(0), p.u16(4), p.u32(6), p.u32(10), p.u32(14), p.u8(18) != 0)
                }
                RecordType.SEGDATA -> {
                    if (p.size !in 5..4 + SEGDATA_MAX) {
                        throw FrameException("segdata payload is ${p.size} bytes, want 5..${4 + SEGDATA_MAX}")
                    }
                    SegData(p.u32(0), p.copyOfRange(4, p.size))
                }
                RecordType.SEGEND -> { want(14, "segend"); SegEnd(p.u32(0), p.u16(4), p.u32(6), p.u32(10)) }
                RecordType.ERROR -> { want(8, "error"); Error(p.u8(0), p.u8(1), p.u32(2), p.u16(6)) }
                RecordType.LISTEND -> { want(2, "listend"); ListEnd(p.u16(0)) }
                RecordType.OK -> { want(7, "ok"); Ok(p.u8(0), p.u32(1), p.u16(5)) }
                RecordType.INFO -> {
                    want(INFO_PAYLOAD, "info")
                    if (p.u8(0) != 1) throw FrameException("info version ${p.u8(0)}, this app reads 1")
                    Info(Role.of(p.u8(1)), p.u8(1), p.copyOfRange(2, 8), p.u8(8), p.u8(9), p.u8(10),
                        p.u16(11), p.u32(13))
                }
                RecordType.CAL -> {
                    want(CAL_PAYLOAD, "cal")
                    Cal(
                        status = p.u8(0), calibVersion = p.u16(1), samples = p.u16(3),
                        gyroBias = List(3) { p.i16(5 + 2 * it) },
                        accelOffset = List(3) { p.i16(11 + 2 * it) },
                        accelNorm = p.f32(17),
                        gyroStd = List(3) { p.f32(21 + 4 * it) },
                        accelStd = List(3) { p.f32(33 + 4 * it) },
                        unixS = p.u32(45),
                    )
                }
                RecordType.MARK -> { want(MARK_PAYLOAD, "mark"); Mark(p.u32(0), p.u32(4), p.u8(8)) }
                RecordType.WIFI -> {
                    want(WIFI_PAYLOAD, "wifi")
                    Wifi(p.u8(0), p.u8(1), p.copyOfRange(2, 6), p.u16(6), p.copyOfRange(8, 16))
                }
                else -> throw FrameException("unknown record type 0x%02x".format(type))
            }
        }
    }
}

/** CAL record status (POD_CAL_*). */
object CalStatus {
    const val OK = 0
    const val GYRO_MOVING = 1
    const val ACCEL_MOVING = 2
    const val GRAVITY = 3
    const val FEW_SAMPLES = 4
    const val STORED = 5

    fun label(status: Int): String = when (status) {
        OK -> "ok"; GYRO_MOVING -> "gyro_moving"; ACCEL_MOVING -> "accel_moving"
        GRAVITY -> "gravity_out_of_range"; FEW_SAMPLES -> "too_few_samples"; STORED -> "stored"
        else -> "code_$status"
    }
}

/**
 * Reassembles records from notification fragments of any size (ble_share.StreamParser).
 * Not thread safe: feed it from one consumer, in arrival order.
 */
class RecordReassembler {
    private var buf = ByteArray(512)
    private var len = 0

    val pendingBytes: Int get() = len

    /** Returns the whole records completed by [data]. Throws [FrameException] on a bad record. */
    fun feed(data: ByteArray): List<PodRecord> {
        if (len + data.size > buf.size) buf = buf.copyOf(maxOf(buf.size * 2, len + data.size))
        data.copyInto(buf, len)
        len += data.size
        val out = ArrayList<PodRecord>()
        var pos = 0
        try {
            while (len - pos >= 2) {
                val type = buf[pos].toInt() and 0xFF
                val plen = buf[pos + 1].toInt() and 0xFF
                if (len - pos < 2 + plen) break
                val payload = buf.copyOfRange(pos + 2, pos + 2 + plen)
                pos += 2 + plen
                out += PodRecord.parse(type, payload)
            }
        } finally {
            buf.copyInto(buf, 0, pos, len)
            len -= pos
        }
        return out
    }

    /** Drops buffered bytes (use after a FrameException or a reconnect, never mid-record). */
    fun reset() {
        len = 0
    }

    companion object {
        /** Parses a complete byte stream; trailing bytes are an error (ble_share.parse_stream). */
        fun parseAll(data: ByteArray): List<PodRecord> {
            val r = RecordReassembler()
            val recs = r.feed(data)
            if (r.pendingBytes != 0) throw FrameException("${r.pendingBytes} trailing bytes do not form a record")
            return recs
        }
    }
}
