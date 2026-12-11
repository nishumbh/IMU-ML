package com.kneepod.protocol

/**
 * IMU row chunk codec v2: a Kotlin port of tech/iot/tools/chunk_codec.py (itself the mirror of
 * pod_chunk_encode / pod_chunk_decode in firmware/knee_pod_s3/lib/pod_core). Layout in pod_core.h:
 *
 *   magic u8 0x02, seq0 u32, t0 u32, n u8 (1..50), n_ch u8 (1..12), flags u8 (OR of row flags),
 *   ash u8, gsh u8, [n per-row flags if flags != 0], deltas (LEB128 varints of seq and t_ms
 *   differences, rows 1..n-1), payload (per channel: k 4 bits then n Rice codes of the zigzag
 *   2nd-order residuals, MSB first; escape = 24 zeros + 18 bits), zero padding, CRC-32.
 *
 * decode returns the stored (shifted) values; [counts] undoes the rounding shifts.
 */
object ChunkCodec {
    const val MAGIC = 0x02
    const val MAX_CH = 12
    const val MAX_ROWS = 50
    const val MAX_SHIFT = 15
    const val HEADER_SIZE = 14
    const val CRC_SIZE = 4
    const val MAX_BYTES = 2289
    private const val ESC_ZEROS = 24
    private const val ESC_BITS = 18

    // Error codes, same values as POD_CHUNK_ERR_* in pod_core.h.
    const val ERR_ARG = -1
    const val ERR_SPACE = -2
    const val ERR_TRUNC = -3
    const val ERR_CRC = -4
    const val ERR_VARINT = -5
    const val ERR_RANGE = -6
    const val ERR_COUNT = -7
    const val ERR_TRAILING = -8
    const val ERR_FLAGS = -9
    const val ERR_FORMAT = -10
    const val ERR_CODE = -11

    class ChunkException(val code: Int) : Exception("chunk error $code")

    data class Row(val seq: Long, val tMs: Long, val flags: Int, val raw: IntArray) {
        override fun equals(other: Any?) = other is Row && seq == other.seq && tMs == other.tMs &&
            flags == other.flags && raw.contentEquals(other.raw)
        override fun hashCode() = (seq.hashCode() * 31 + tMs.hashCode()) * 31 + raw.contentHashCode()
    }

    data class Chunk(val rows: List<Row>, val nCh: Int, val accelShift: Int, val gyroShift: Int)

    // ---- rounding ---------------------------------------------------------------------

    /** pod_round_shift: round half up of v / 2^k, saturated to [-(32768>>k), 32767>>k]. */
    fun roundShift(v: Int, k: Int): Int {
        val s = minOf(k, MAX_SHIFT)
        if (s == 0) return v
        val q = (v + (1 shl (s - 1))) shr s
        return q.coerceIn(-(32768 shr s), 32767 shr s)
    }

    /** pod_unround: v * 2^k saturated to int16. */
    fun unround(v: Int, k: Int): Int {
        val s = minOf(k, MAX_SHIFT)
        return (v.toLong() * (1L shl s)).coerceIn(-32768L, 32767L).toInt()
    }

    /** Channel c is an accelerometer axis when c % 6 < 3 (pod_chunk_shift). */
    fun channelShift(c: Int, accelShift: Int, gyroShift: Int): Int = if (c % 6 < 3) accelShift else gyroShift

    private fun lo(shift: Int) = -(32768 shr shift)
    private fun hi(shift: Int) = 32767 shr shift

    /** Rows of a decoded chunk with the shifts undone (raw int16 counts). */
    fun counts(chunk: Chunk): List<Row> = chunk.rows.map { r ->
        r.copy(raw = IntArray(chunk.nCh) { c -> unround(r.raw[c], channelShift(c, chunk.accelShift, chunk.gyroShift)) })
    }

    // ---- decode -----------------------------------------------------------------------

    fun decode(data: ByteArray, maxRows: Int = MAX_ROWS): Chunk {
        if (data.size < HEADER_SIZE + CRC_SIZE) throw ChunkException(ERR_TRUNC)
        val bodyEnd = data.size - CRC_SIZE
        if (crc32(data, 0, bodyEnd) != data.u32(bodyEnd)) throw ChunkException(ERR_CRC)
        val magic = data.u8(0)
        var seq = data.u32(1)
        var tMs = data.u32(5)
        val n = data.u8(9)
        val nCh = data.u8(10)
        val flags = data.u8(11)
        val ash = data.u8(12)
        val gsh = data.u8(13)
        if (magic != MAGIC || nCh !in 1..MAX_CH || ash > MAX_SHIFT || gsh > MAX_SHIFT) throw ChunkException(ERR_FORMAT)
        if (n == 0 || n > MAX_ROWS || n > maxRows) throw ChunkException(ERR_COUNT)

        var pos = HEADER_SIZE
        fun byte(): Int {
            if (pos >= bodyEnd) throw ChunkException(ERR_TRUNC)
            return data.u8(pos++)
        }
        fun varint(): Long {
            var acc = 0L
            for (i in 0 until 5) {
                val b = byte()
                if (i == 4 && (b and 0xF0) != 0) throw ChunkException(ERR_VARINT)
                if (i > 0 && b == 0) throw ChunkException(ERR_VARINT)
                acc = acc or ((b and 0x7F).toLong() shl (7 * i))
                if (b and 0x80 == 0) return acc
            }
            throw ChunkException(ERR_VARINT)
        }

        val rowFlags = IntArray(n)
        if (flags != 0) for (i in 0 until n) rowFlags[i] = byte()
        var orAll = 0
        for (f in rowFlags) orAll = orAll or f
        if (orAll != flags) throw ChunkException(ERR_FLAGS)
        val seqs = LongArray(n)
        val ts = LongArray(n)
        seqs[0] = seq
        ts[0] = tMs
        for (i in 1 until n) {
            seq = (seq + varint()) and U32_MASK
            tMs = (tMs + varint()) and U32_MASK
            seqs[i] = seq
            ts[i] = tMs
        }

        val br = BitReader(data, pos, bodyEnd)
        val columns = Array(nCh) { IntArray(n) }
        for (c in 0 until nCh) {
            val shift = channelShift(c, ash, gsh)
            val lo = lo(shift)
            val hi = hi(shift)
            val k = br.get(4)
            val xs = columns[c]
            for (i in 0 until n) {
                val e = unzigzag(br.rice(k))
                val x = when (i) {
                    0 -> e
                    1 -> e + xs[0]
                    else -> e + 2 * xs[i - 1] - xs[i - 2]
                }
                if (x < lo || x > hi) throw ChunkException(ERR_RANGE)
                xs[i] = x
            }
        }
        val used = (br.bit + 7) / 8
        if (used * 8 != br.nbits || br.get(br.nbits - br.bit) != 0) throw ChunkException(ERR_TRAILING)
        val rows = List(n) { i -> Row(seqs[i], ts[i], rowFlags[i], IntArray(nCh) { c -> columns[c][i] }) }
        return Chunk(rows, nCh, ash, gsh)
    }

    private fun unzigzag(z: Int): Int = if (z and 1 != 0) -(z ushr 1) - 1 else z ushr 1
    private fun zigzag(v: Int): Int = if (v >= 0) v shl 1 else ((-(v + 1)) shl 1) or 1

    private class BitReader(private val data: ByteArray, private val start: Int, end: Int) {
        val nbits = (end - start) * 8
        var bit = 0

        fun get(count: Int): Int {
            if (count > nbits - bit) throw ChunkException(ERR_TRUNC)
            var acc = 0
            repeat(count) {
                val at = bit++
                acc = (acc shl 1) or ((data[start + at / 8].toInt() shr (7 - at % 8)) and 1)
            }
            return acc
        }

        fun rice(k: Int): Int {
            var q = 0
            while (get(1) == 0) {
                q++
                if (q == ESC_ZEROS) {
                    val u = get(ESC_BITS)
                    if ((u shr k) < ESC_ZEROS) throw ChunkException(ERR_CODE)
                    return u
                }
            }
            return (q shl k) or (if (k != 0) get(k) else 0)
        }
    }

    // ---- encode (used by tests and tools; the pods are the only real writers) ----------

    fun encode(rows: List<Row>, nCh: Int = rows.firstOrNull()?.raw?.size ?: 0, accelShift: Int = 0, gyroShift: Int = 0): ByteArray {
        val n = rows.size
        if (n !in 1..MAX_ROWS || nCh !in 1..MAX_CH || accelShift !in 0..MAX_SHIFT || gyroShift !in 0..MAX_SHIFT) {
            throw ChunkException(ERR_ARG)
        }
        if (rows.any { it.raw.size != nCh }) throw ChunkException(ERR_ARG)
        for (c in 0 until nCh) {
            val s = channelShift(c, accelShift, gyroShift)
            if (rows.any { it.raw[c] < lo(s) || it.raw[c] > hi(s) }) throw ChunkException(ERR_RANGE)
        }
        var flags = 0
        for (r in rows) flags = flags or r.flags
        val out = LeWriter(256).u8(MAGIC).u32(rows[0].seq).u32(rows[0].tMs).u8(n).u8(nCh).u8(flags)
            .u8(accelShift).u8(gyroShift)
        if (flags != 0) for (r in rows) out.u8(r.flags and 0xFF)
        for (i in 1 until n) {
            putVarint(out, (rows[i].seq - rows[i - 1].seq) and U32_MASK)
            putVarint(out, (rows[i].tMs - rows[i - 1].tMs) and U32_MASK)
        }
        val bw = BitWriter()
        for (c in 0 until nCh) {
            val xs = IntArray(n) { rows[it].raw[c] }
            val zs = IntArray(n) { i ->
                zigzag(when (i) { 0 -> xs[0]; 1 -> xs[1] - xs[0]; else -> xs[i] - 2 * xs[i - 1] + xs[i - 2] })
            }
            val k = bestK(zs)
            bw.put(k, 4)
            for (u in zs) bw.rice(u, k)
        }
        out.bytes(bw.toByteArray())
        val body = out.toByteArray()
        return LeWriter(body.size + 4).bytes(body).u32(crc32(body)).toByteArray()
    }

    private fun putVarint(out: LeWriter, value: Long) {
        var v = value
        while (true) {
            val b = (v and 0x7F).toInt()
            v = v ushr 7
            if (v != 0L) out.u8(b or 0x80) else { out.u8(b); return }
        }
    }

    private fun riceBits(u: Int, k: Int): Int {
        val q = u shr k
        return if (q < ESC_ZEROS) q + 1 + k else ESC_ZEROS + ESC_BITS
    }

    private fun bestK(zs: IntArray): Int {
        var bestK = 0
        var best = Long.MAX_VALUE
        for (k in 0..15) {
            var bits = 0L
            for (u in zs) bits += riceBits(u, k)
            if (bits < best) { best = bits; bestK = k } // lowest k wins a tie
        }
        return bestK
    }

    private class BitWriter {
        private val out = LeWriter(256)
        private var acc = 0
        private var nacc = 0

        fun put(v: Int, count: Int) {
            for (i in count - 1 downTo 0) {
                acc = (acc shl 1) or ((v shr i) and 1)
                if (++nacc == 8) { out.u8(acc); acc = 0; nacc = 0 }
            }
        }

        fun rice(u: Int, k: Int) {
            val q = u shr k
            if (q < ESC_ZEROS) {
                repeat(q) { put(0, 1) }
                put(1, 1)
                if (k != 0) put(u and ((1 shl k) - 1), k)
            } else {
                put(0, ESC_ZEROS)
                put(u, ESC_BITS)
            }
        }

        fun toByteArray(): ByteArray {
            if (nacc > 0) { out.u8(acc shl (8 - nacc)); acc = 0; nacc = 0 }
            return out.toByteArray()
        }
    }
}
