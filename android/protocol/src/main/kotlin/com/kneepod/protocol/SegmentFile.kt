package com.kneepod.protocol

/**
 * Flash log segment files (.kpl): an 80-byte header, then frames of (len u16, codec v2 chunk).
 * Layout: pod_core.h "flash log segments"; parser: ble_share.parse_segment_header /
 * parse_segment_file.
 */
data class SegmentHeader(
    val version: Int,
    val role: Role?,
    val session: ByteArray,
    val sessionCounter: Long,
    val segment: Int,
    val nCh: Int,
    val exercise: Int,
    val firstSeq: Long,
    val firstTMs: Long,
    val sampleHz: Int,
    val accelShift: Int,
    val gyroShift: Int,
    val accelLsbPerG: Float,
    val gyroLsbPerDps: Float,
    val calibVersion: Int,
    /** calib_offset[0..2] = accel offset, [3..5] = 0 today. corrected = raw - value. */
    val calibOffset: List<Int>,
    val gyroBias: List<Int>,
    val timeUnixS: Long,
    val timeUnixMs: Int,
    val timeTMs: Long,
) {
    val hasTimeAnchor get() = timeUnixS != 0L
    val calibration: Calibration get() = Calibration(calibVersion, calibOffset.take(3), gyroBias)

    /** Unix milliseconds of a row's t_ms, if this header carries a TIME anchor. */
    fun unixMillisAt(tMs: Long): Long? =
        if (!hasTimeAnchor) null else timeUnixS * 1000 + timeUnixMs + (tMs - timeTMs)

    override fun equals(other: Any?) = other is SegmentHeader && sessionCounter == other.sessionCounter &&
        segment == other.segment && role == other.role && session.contentEquals(other.session)
    override fun hashCode() = (sessionCounter.hashCode() * 31 + segment) * 31 + (role?.hashCode() ?: 0)

    companion object {
        const val SIZE = 80
        private val MAGIC = "KPL1".toByteArray(Charsets.US_ASCII)

        fun parse(d: ByteArray): SegmentHeader {
            if (d.size < SIZE) throw FrameException("segment header is ${d.size} bytes, want $SIZE")
            if (!d.copyOfRange(0, 4).contentEquals(MAGIC)) throw FrameException("segment magic is not KPL1")
            val version = d.u8(4)
            val hlen = d.u16(6)
            if (version != 1 || hlen != SIZE) {
                throw FrameException("segment header version $version / length $hlen not supported")
            }
            if (crc32(d, 0, 76) != d.u32(76)) throw FrameException("segment header CRC mismatch")
            val nCh = d.u8(18)
            val ash = d.u8(30)
            val gsh = d.u8(31)
            if (nCh !in 1..12 || ash > 15 || gsh > 15) throw FrameException("segment header format out of range")
            return SegmentHeader(
                version = version,
                role = Role.of(d.u8(5)),
                session = d.copyOfRange(8, 16),
                sessionCounter = d.u32(8),
                segment = d.u16(16),
                nCh = nCh,
                exercise = d.u8(19),
                firstSeq = d.u32(20),
                firstTMs = d.u32(24),
                sampleHz = d.u16(28),
                accelShift = ash,
                gyroShift = gsh,
                accelLsbPerG = d.f32(32),
                gyroLsbPerDps = d.f32(36),
                calibVersion = d.u16(40),
                calibOffset = List(6) { d.i16(42 + 2 * it) },
                gyroBias = List(3) { d.i16(54 + 2 * it) },
                timeUnixS = d.u32(60),
                timeUnixMs = d.u16(64),
                timeTMs = d.u32(66),
            )
        }
    }
}

/** A decoded segment: rows hold raw counts (rounding undone), channels ax ay az gx gy gz. */
class SegmentFile(val header: SegmentHeader, val rows: List<ChunkCodec.Row>) {
    companion object {
        /**
         * Decodes a whole segment file. Every chunk's CRC and format is checked and must match
         * the header. Throws [FrameException] on any bad byte, including a torn last frame.
         */
        fun parse(data: ByteArray): SegmentFile {
            val header = SegmentHeader.parse(data)
            var pos = SegmentHeader.SIZE
            val rows = ArrayList<ChunkCodec.Row>()
            while (pos < data.size) {
                if (pos + 2 > data.size) throw FrameException("torn frame length at byte $pos")
                val n = data.u16(pos)
                if (n == 0 || pos + 2 + n > data.size) throw FrameException("torn or empty frame at byte $pos")
                val chunk = try {
                    ChunkCodec.decode(data.copyOfRange(pos + 2, pos + 2 + n))
                } catch (e: ChunkCodec.ChunkException) {
                    val what = if (e.code == ChunkCodec.ERR_CRC) "CRC mismatch" else "error ${e.code}"
                    throw FrameException("chunk at byte $pos: $what")
                }
                if (chunk.nCh != header.nCh || chunk.accelShift != header.accelShift || chunk.gyroShift != header.gyroShift) {
                    throw FrameException("chunk at byte $pos does not match the header format")
                }
                rows += ChunkCodec.counts(chunk)
                pos += 2 + n
            }
            return SegmentFile(header, rows)
        }

        /** "0000002a_0003" for session counter 42, segment 3 (the pod's own naming). */
        fun basename(session: Long, segment: Int): String = "%08x_%04x".format(session, segment)
    }
}

/** SEG records the phone still has to fetch (not acked), oldest first (ble_share.segments_to_sync). */
fun segmentsToSync(segs: List<PodRecord.Seg>): List<PodRecord.Seg> =
    segs.filter { !it.acked }.sortedWith(compareBy({ it.session }, { it.segment }))

/**
 * Collects the answer to one READ: SEGDATA in offset order, then SEGEND (ble_share.SegmentReader).
 * [have] is the prefix already on disk (a resume). SEGEND for another segment is ignored.
 * On BAD or a stall, READ again: from data.size after a stall, from 0 after BAD.
 */
class SegmentReader(val session: Long, val segment: Int, have: ByteArray = ByteArray(0)) {
    enum class State { READING, DONE, ERROR, BAD }

    private val buf = java.io.ByteArrayOutputStream(maxOf(have.size, 1024)).apply { write(have) }
    var state = State.READING
        private set
    var message = ""
        private set
    val size: Int get() = buf.size()
    fun data(): ByteArray = buf.toByteArray()

    fun feed(rec: PodRecord): State {
        if (state != State.READING) return state
        when (rec) {
            is PodRecord.SegData -> {
                if (rec.offset != buf.size().toLong()) {
                    state = State.BAD
                    message = "SEGDATA at offset ${rec.offset}, expected ${buf.size()}"
                } else {
                    buf.write(rec.data)
                }
            }
            is PodRecord.SegEnd -> if (rec.session == session && rec.segment == segment) {
                val bytes = buf.toByteArray()
                when {
                    rec.size != bytes.size.toLong() -> {
                        state = State.BAD
                        message = "size ${bytes.size}, pod says ${rec.size}"
                    }
                    crc32(bytes) != rec.crc -> { state = State.BAD; message = "file CRC mismatch" }
                    else -> state = State.DONE
                }
            }
            is PodRecord.Error -> if (rec.opcode == Opcode.READ) {
                state = State.ERROR
                message = rec.reason
            }
            else -> Unit
        }
        return state
    }
}
