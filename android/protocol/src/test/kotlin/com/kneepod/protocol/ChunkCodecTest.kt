package com.kneepod.protocol

import org.junit.jupiter.api.Assertions.assertArrayEquals
import org.junit.jupiter.api.Assertions.assertEquals
import org.junit.jupiter.api.Assertions.assertTrue
import org.junit.jupiter.api.Test
import org.junit.jupiter.api.assertThrows
import kotlin.random.Random

/** Port of tech/iot/tests/test_chunk_codec.py against the C vectors (chunk_vectors.h). */
class ChunkCodecTest {
    private val cases = Vectors.chunkCases

    @Test
    fun crcCheckValue() {
        assertEquals(0xCBF43926L, crc32("123456789".toByteArray()))
    }

    @Test
    fun vectorsPresent() {
        assertEquals(7, cases.size)
        assertEquals(listOf(50, 50, 1, 50, 50, 50, 37), cases.map { it.chunk.rows.size })
        assertEquals(listOf(6, 12, 12, 12, 6, 1, 12), cases.map { it.chunk.nCh })
    }

    @Test
    fun encoderMatchesCBytes() {
        cases.forEachIndexed { k, c ->
            val enc = ChunkCodec.encode(c.chunk.rows, c.chunk.nCh, c.chunk.accelShift, c.chunk.gyroShift)
            assertArrayEquals(c.bytes, enc, "case $k")
        }
    }

    @Test
    fun decoderMatchesCRows() {
        cases.forEachIndexed { k, c -> assertEquals(c.chunk, ChunkCodec.decode(c.bytes), "case $k") }
    }

    @Test
    fun roundingMatchesC() {
        assertTrue(Vectors.rounding.size > 100)
        for ((v, k, out) in Vectors.rounding) assertEquals(out, ChunkCodec.roundShift(v, k), "v=$v k=$k")
    }

    @Test
    fun roundingEdges() {
        assertEquals(2, ChunkCodec.roundShift(12, 3))
        assertEquals(-1, ChunkCodec.roundShift(-12, 3))
        assertEquals(-2, ChunkCodec.roundShift(-13, 3))
        assertEquals(4095, ChunkCodec.roundShift(32767, 3))
        assertEquals(-4096, ChunkCodec.roundShift(-32768, 3))
        assertEquals(32760, ChunkCodec.unround(4095, 3))
        assertEquals(32767, ChunkCodec.unround(5000, 3))
    }

    @Test
    fun gapAndLinkLossPreserved() {
        val rows = ChunkCodec.decode(cases[1].bytes).rows
        assertEquals(219L, rows[19].seq)
        assertEquals(222L, rows[20].seq)
        assertEquals(0x01, rows[30].flags)
        assertEquals(0x05, rows[41].flags)
        assertEquals(0, rows[31].flags)
    }

    @Test
    fun seqWrapIsKeptAsUnsigned() {
        val seqs = cases.flatMap { c -> c.chunk.rows.map { it.seq } }
        assertTrue(4294967295L in seqs, "the vectors include a seq wrap")
        val decoded = cases.flatMap { c -> ChunkCodec.decode(c.bytes).rows.map { it.seq } }
        assertEquals(seqs, decoded)
    }

    @Test
    fun kExtremes() {
        assertEquals(15, (cases[3].bytes[14 + 50 + 98].toInt() and 0xFF) shr 4)
        assertEquals(0, (cases[5].bytes[14 + 98].toInt() and 0xFF) shr 4)
    }

    @Test
    fun countsReconstruct() {
        val chunk = ChunkCodec.decode(cases[4].bytes)
        assertEquals(3, chunk.accelShift)
        assertEquals(1, chunk.gyroShift)
        val full = ChunkCodec.counts(chunk)
        assertEquals(chunk.rows[0].raw[0] * 8, full[0].raw[0])
        assertEquals(chunk.rows[0].raw[3] * 2, full[0].raw[3])
        assertEquals(cases[0].chunk.rows, ChunkCodec.counts(ChunkCodec.decode(cases[0].bytes)))
    }

    @Test
    fun randomRoundTrip() {
        val rng = Random(7)
        repeat(300) {
            val n = rng.nextInt(1, 51)
            val nCh = listOf(6, 12, rng.nextInt(1, 13)).random(rng)
            val (ash, gsh) = if (rng.nextBoolean()) 0 to 0 else 3 to 1
            var seq = rng.nextLong(0, 1L shl 32)
            var t = rng.nextLong(0, 1L shl 32)
            var cur = IntArray(nCh) { rng.nextInt(-32768, 32768) }
            val rows = List(n) { i ->
                if (i > 0) {
                    seq = (seq + if (rng.nextDouble() < 0.06) rng.nextLong(1, 1001) else 1) and 0xFFFFFFFFL
                    t = (t + listOf(20L, 20L, 20L, rng.nextLong(0, 5000)).random(rng)) and 0xFFFFFFFFL
                }
                val flags = if (rng.nextDouble() < 0.1) rng.nextInt(8) else 0
                cur = IntArray(nCh) { c ->
                    if (rng.nextDouble() < 0.75) (cur[c] + rng.nextInt(-20, 21)).coerceIn(-32768, 32767)
                    else rng.nextInt(-32768, 32768)
                }
                ChunkCodec.Row(seq, t, flags, IntArray(nCh) { c ->
                    ChunkCodec.roundShift(cur[c], ChunkCodec.channelShift(c, ash, gsh))
                })
            }
            val data = ChunkCodec.encode(rows, nCh, ash, gsh)
            assertTrue(data.size <= ChunkCodec.MAX_BYTES)
            assertEquals(ChunkCodec.Chunk(rows, nCh, ash, gsh), ChunkCodec.decode(data))
        }
    }

    // ---- rejection (exact error codes, as test_chunk_codec.ChunkRejectTests) ----

    private fun assertCode(code: Int, data: ByteArray, maxRows: Int = 50) {
        val e = assertThrows<ChunkCodec.ChunkException> { ChunkCodec.decode(data, maxRows) }
        assertEquals(code, e.code)
    }

    @Test
    fun badCrcRejectedForEveryByte() {
        val data = cases[0].bytes
        for (j in data.indices) {
            val bad = data.copyOf()
            bad[j] = (bad[j].toInt() xor 0x10).toByte()
            assertCode(ChunkCodec.ERR_CRC, bad)
        }
    }

    @Test
    fun truncationWithValidCrcRejected() {
        for (c in cases) {
            for (k in ChunkCodec.HEADER_SIZE until c.bytes.size - 4) {
                assertCode(ChunkCodec.ERR_TRUNC, recrc(c.bytes.copyOfRange(0, k) + ByteArray(4)))
            }
        }
    }

    @Test
    fun shortInputRejected() {
        assertCode(ChunkCodec.ERR_TRUNC, ByteArray(0))
        assertCode(ChunkCodec.ERR_TRUNC, ByteArray(17))
    }

    @Test
    fun headerChecks() {
        val data = cases[0].bytes
        val table = listOf(
            Triple(9, 0, ChunkCodec.ERR_COUNT), Triple(9, 51, ChunkCodec.ERR_COUNT),
            Triple(0, 1, ChunkCodec.ERR_FORMAT), Triple(10, 0, ChunkCodec.ERR_FORMAT),
            Triple(10, 13, ChunkCodec.ERR_FORMAT), Triple(12, 16, ChunkCodec.ERR_FORMAT),
            Triple(13, 255, ChunkCodec.ERR_FORMAT), Triple(10, 12, ChunkCodec.ERR_TRUNC),
        )
        for ((at, v, code) in table) {
            val bad = data.copyOf()
            bad[at] = v.toByte()
            assertCode(code, recrc(bad))
        }
        assertCode(ChunkCodec.ERR_COUNT, data, maxRows = 49)
    }

    /** Hand-made chunk like make_chunk() in test_chunk_codec.py: bits is a '0'/'1' string. */
    private fun makeChunk(n: Int, nCh: Int, bitsIn: String, flags: Int = 0, ash: Int = 0, gsh: Int = 0,
                          pre: ByteArray = ByteArray(0), extra: Int = 0): ByteArray {
        var bits = bitsIn.replace(" ", "")
        bits += "0".repeat((8 - bits.length % 8) % 8)
        val payload = ByteArray(bits.length / 8) { bits.substring(8 * it, 8 * it + 8).toInt(2).toByte() }
        val body = LeWriter().u8(ChunkCodec.MAGIC).u32(7).u32(140).u8(n).u8(nCh).u8(flags).u8(ash).u8(gsh)
            .bytes(pre).bytes(payload).bytes(ByteArray(extra)).toByteArray()
        return LeWriter().bytes(body).u32(crc32(body)).toByteArray()
    }

    private fun b(v: Int, width: Int) = Integer.toBinaryString(v).padStart(width, '0')
    private fun first(data: ByteArray) = ChunkCodec.decode(data).rows[0].raw.toList()

    @Test
    fun ricePaths() {
        val z = "0".repeat(24)
        assertEquals(listOf(-12), first(makeChunk(1, 1, "0000" + "0".repeat(23) + "1")))
        assertEquals(listOf(12), first(makeChunk(1, 1, "0000" + z + b(24, 18))))
        assertCode(ChunkCodec.ERR_CODE, makeChunk(1, 1, "0000" + z + b(23, 18)))
        assertCode(ChunkCodec.ERR_TRUNC, makeChunk(1, 1, "0000" + z + "0".repeat(10)))
        assertCode(ChunkCodec.ERR_TRUNC, makeChunk(1, 1, "0000" + "0".repeat(12)))
        assertCode(ChunkCodec.ERR_CODE, makeChunk(1, 1, "0000" + "0".repeat(200)))
        assertCode(ChunkCodec.ERR_RANGE, makeChunk(1, 1, "0000" + z + b(0x3FFFF, 18)))
        assertEquals(listOf(-32768), first(makeChunk(1, 1, "0000" + z + b(65535, 18))))
        assertCode(ChunkCodec.ERR_RANGE, makeChunk(1, 1, "0000" + z + b(65536, 18)))
        assertEquals(listOf(4095), first(makeChunk(1, 1, "0000" + z + b(8190, 18), ash = 3)))
        assertCode(ChunkCodec.ERR_RANGE, makeChunk(1, 1, "0000" + z + b(8192, 18), ash = 3))
        assertEquals(listOf(-16384), first(makeChunk(1, 1, "1111" + "1" + b(0x7FFF, 15))))
        assertCode(ChunkCodec.ERR_RANGE, makeChunk(1, 1, "1111" + "0".repeat(23) + "1" + "0".repeat(15)))
        assertCode(ChunkCodec.ERR_CODE, makeChunk(1, 1, "1111" + z + b(0x3FFFF, 18)))
        assertCode(ChunkCodec.ERR_TRUNC, makeChunk(1, 1, ""))
        assertCode(ChunkCodec.ERR_TRAILING, makeChunk(1, 1, "0000 1 001"))
        assertCode(ChunkCodec.ERR_TRAILING, makeChunk(1, 1, "0000 1", extra = 1))
        val rows = ChunkCodec.decode(makeChunk(3, 1, "0000" + "0".repeat(20) + "1" + "0".repeat(6) + "1" +
            "0".repeat(8) + "1", pre = byteArrayOf(1, 20, 1, 20))).rows
        assertEquals(listOf(10, 13, 20), rows.map { it.raw[0] })
        assertEquals(listOf(7L, 8L, 9L), rows.map { it.seq })
    }

    @Test
    fun flagsAndVarints() {
        assertEquals(2, ChunkCodec.decode(makeChunk(1, 1, "0000 1", flags = 2, pre = byteArrayOf(2))).rows[0].flags)
        assertCode(ChunkCodec.ERR_FLAGS, makeChunk(1, 1, "0000 1", flags = 1, pre = byteArrayOf(2)))
        fun bytes(vararg v: Int) = ByteArray(v.size) { v[it].toByte() }
        assertCode(ChunkCodec.ERR_VARINT, makeChunk(2, 1, "0000 1 1", pre = bytes(0x80, 0x00, 0x14)))
        assertCode(ChunkCodec.ERR_VARINT, makeChunk(2, 1, "0000 1 1", pre = bytes(0x80, 0x80, 0x80, 0x80, 0x80, 0x01)))
        assertCode(ChunkCodec.ERR_VARINT, makeChunk(2, 1, "0000 1 1", pre = bytes(0xff, 0xff, 0xff, 0xff, 0x1f, 0x14)))
        val rows = ChunkCodec.decode(makeChunk(2, 1, "0000 1 1", pre = bytes(0xff, 0xff, 0xff, 0xff, 0x0f, 0x14))).rows
        assertEquals(6L, rows[1].seq)
        assertEquals(160L, rows[1].tMs)
    }

    @Test
    fun randomMutationsNeverEscapeChunkException() {
        val rng = Random(11)
        repeat(2000) { it ->
            var data = cases.random(rng).bytes.copyOf()
            when (it % 5) {
                0 -> { repeat(rng.nextInt(1, 4)) { val j = rng.nextInt(data.size - 4); data[j] = (data[j].toInt() xor (1 shl rng.nextInt(8))).toByte() }; data = recrc(data) }
                1 -> data = recrc(data.copyOfRange(0, rng.nextInt(data.size + 1)))
                2 -> { for (h in 0 until ChunkCodec.HEADER_SIZE) if (rng.nextDouble() < 0.3) data[h] = rng.nextInt(256).toByte(); data = recrc(data) }
                3 -> { for (j in ChunkCodec.HEADER_SIZE until data.size - 4) if (rng.nextDouble() < 0.5) data[j] = rng.nextInt(256).toByte(); data = recrc(data) }
                else -> data = ByteArray(rng.nextInt(120)) { rng.nextInt(256).toByte() }
            }
            try {
                val chunk = ChunkCodec.decode(data, rng.nextInt(0, 53))
                assertTrue(chunk.rows.size in 1..50)
            } catch (e: ChunkCodec.ChunkException) {
                assertTrue(e.code < 0)
            }
        }
    }
}
