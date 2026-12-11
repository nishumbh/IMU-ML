package com.kneepod.protocol

/**
 * Test fixtures under src/test/resources/vectors, produced by android/protocol/tools/gen_fixtures.py:
 *  - chunk_vectors.h: verbatim copy of firmware/knee_pod_s3/test/host/chunk_vectors.h (C encoder
 *    output), parsed here with the same regex as tech/iot/tests/test_chunk_codec.py.
 *  - pod_vectors.txt: V_* byte vectors of firmware/knee_pod_s3/test/host/test_pod_core.c and
 *    status bytes from tech/iot/tests/test_ble_share.py.
 *  - seg_*.kpl + .expected.csv: segment files packed like tech/iot/tests/test_log_sync.py and
 *    the rows ble_share.parse_segment_file decodes from them.
 */
object Vectors {
    fun resource(name: String): ByteArray =
        requireNotNull(Vectors::class.java.getResourceAsStream("/vectors/$name")) { "missing $name" }.use { it.readBytes() }

    fun text(name: String): String = resource(name).toString(Charsets.UTF_8)

    private val pod: Map<String, ByteArray> by lazy {
        text("pod_vectors.txt").lines()
            .filter { it.isNotBlank() && !it.startsWith("#") }
            .associate { line -> line.substringBefore(' ') to hexToBytes(line.substringAfter(' ')) }
    }

    fun pod(name: String): ByteArray = requireNotNull(pod[name]) { "no vector $name" }.copyOf()

    // ---- chunk_vectors.h ----
    private val chunkH by lazy { text("chunk_vectors.h") }

    fun cArray(name: String): List<Long> {
        val m = Regex("""static const \w+ $name\[\] = \{(.*?)\};""", RegexOption.DOT_MATCHES_ALL).find(chunkH)
            ?: error("$name not found in chunk_vectors.h")
        return m.groupValues[1].split(',').map { it.trim() }.filter { it.isNotEmpty() }
            .map { it.trimEnd('u', 'U').let { t -> if (t.startsWith("0x")) t.substring(2).toLong(16) else t.toLong() } }
    }

    class ChunkCase(val chunk: ChunkCodec.Chunk, val bytes: ByteArray)

    val chunkCases: List<ChunkCase> by lazy {
        val counts = cArray("CV_N")
        val nch = cArray("CV_NCH")
        val ash = cArray("CV_ASH")
        val gsh = cArray("CV_GSH")
        val blen = cArray("CV_BLEN")
        val seqs = cArray("CV_SEQ")
        val ts = cArray("CV_T")
        val flags = cArray("CV_FLAGS")
        val raw = cArray("CV_RAW")
        val blob = cArray("CV_BYTES").map { it.toByte() }.toByteArray()
        var rowOff = 0
        var rawOff = 0
        var byteOff = 0
        counts.indices.map { k ->
            val n = counts[k].toInt()
            val c = nch[k].toInt()
            val rows = List(n) { i ->
                ChunkCodec.Row(seqs[rowOff + i], ts[rowOff + i], flags[rowOff + i].toInt(),
                    IntArray(c) { j -> raw[rawOff + i * c + j].toInt() })
            }
            val case = ChunkCase(ChunkCodec.Chunk(rows, c, ash[k].toInt(), gsh[k].toInt()),
                blob.copyOfRange(byteOff, byteOff + blen[k].toInt()))
            rowOff += n
            rawOff += n * c
            byteOff += blen[k].toInt()
            case
        }
    }

    val rounding: List<Triple<Int, Int, Int>> by lazy {
        val a = cArray("CV_ROUND_IN")
        val k = cArray("CV_ROUND_K")
        val o = cArray("CV_ROUND_OUT")
        a.indices.map { Triple(a[it].toInt(), k[it].toInt(), o[it].toInt()) }
    }

    /** Expected decoded rows of a seg_*.kpl fixture. */
    fun expectedRows(name: String): List<ChunkCodec.Row> =
        text("$name.expected.csv").lines().filter { it.isNotBlank() && !it.startsWith("#") && !it.startsWith("seq") }
            .map { line ->
                val v = line.split(',').map { it.toLong() }
                ChunkCodec.Row(v[0], v[1], v[2].toInt(), IntArray(6) { v[3 + it].toInt() })
            }
}

/** Recompute the trailing CRC over the body, as the C and Python tests do. */
fun recrc(data: ByteArray): ByteArray {
    val body = if (data.size >= 4) data.copyOfRange(0, data.size - 4) else data
    return LeWriter(body.size + 4).bytes(body).u32(crc32(body)).toByteArray()
}
