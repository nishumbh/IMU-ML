package com.kneepod.protocol

import java.util.zip.CRC32

/** Little-endian field access on a ByteArray. Unsigned u32 come back as Long. */
internal fun ByteArray.u8(at: Int): Int = this[at].toInt() and 0xFF
internal fun ByteArray.u16(at: Int): Int = u8(at) or (u8(at + 1) shl 8)
internal fun ByteArray.i16(at: Int): Int = u16(at).toShort().toInt()
internal fun ByteArray.u32(at: Int): Long =
    (u8(at).toLong() or (u8(at + 1).toLong() shl 8) or (u8(at + 2).toLong() shl 16) or
        (u8(at + 3).toLong() shl 24)) and U32_MASK
internal fun ByteArray.f32(at: Int): Float = Float.fromBits(u32(at).toInt())

/** Small little-endian builder for command payloads. */
internal class LeWriter(capacity: Int = 16) {
    private var buf = ByteArray(capacity)
    var size = 0
        private set

    private fun ensure(n: Int) {
        if (size + n > buf.size) buf = buf.copyOf(maxOf(buf.size * 2, size + n))
    }

    fun u8(v: Int) = apply { ensure(1); buf[size++] = v.toByte() }
    fun u16(v: Int) = apply { u8(v and 0xFF); u8((v ushr 8) and 0xFF) }
    fun u32(v: Long) = apply { for (i in 0 until 4) u8(((v ushr (8 * i)) and 0xFF).toInt()) }
    fun bytes(b: ByteArray) = apply { ensure(b.size); b.copyInto(buf, size); size += b.size }
    fun toByteArray(): ByteArray = buf.copyOf(size)
}

/** IEEE CRC-32 as zlib.crc32 / pod_crc32. */
fun crc32(data: ByteArray, from: Int = 0, to: Int = data.size): Long {
    val c = CRC32()
    c.update(data, from, to - from)
    return c.value
}

fun ByteArray.toHex(): String = joinToString("") { "%02x".format(it.toInt() and 0xFF) }

fun hexToBytes(hex: String): ByteArray {
    val clean = hex.filterNot { it.isWhitespace() }
    require(clean.length % 2 == 0) { "odd hex length" }
    return ByteArray(clean.length / 2) { clean.substring(2 * it, 2 * it + 2).toInt(16).toByte() }
}
