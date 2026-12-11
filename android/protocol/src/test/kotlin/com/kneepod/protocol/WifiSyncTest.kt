package com.kneepod.protocol

import org.junit.jupiter.api.Assertions.assertArrayEquals
import org.junit.jupiter.api.Assertions.assertEquals
import org.junit.jupiter.api.Assertions.assertFalse
import org.junit.jupiter.api.Assertions.assertNotEquals
import org.junit.jupiter.api.Assertions.assertNull
import org.junit.jupiter.api.Assertions.assertTrue
import org.junit.jupiter.api.Test
import org.junit.jupiter.api.assertThrows
import java.io.IOException

/**
 * Wi-Fi sync against wsync_vectors.json: a verbatim copy of tech/iot/tests/wsync_vectors.json
 * (written by firmware/knee_pod_s3/test/host/gen_wsync_vectors.py with Python hashlib/hmac and
 * `cryptography`; the C host test checks pod_wsync.c against the same bytes). Copied by
 * protocol/tools/gen_fixtures.py. Layout checks mirror tech/iot/tests/test_wifi_sync.py.
 */
class WifiSyncTest {
    @Suppress("UNCHECKED_CAST")
    private val vec = MiniJson.parse(Vectors.text("wsync_vectors.json")) as Map<String, Any?>
    private fun hex(key: String) = hexToBytes(vec[key] as String)
    private val key = hex("sync_key")
    private val sid = hex("sync_id")

    @Suppress("UNCHECKED_CAST")
    private fun list(key: String) = vec[key] as List<Map<String, Any?>>
    private fun Map<String, Any?>.s(k: String) = this[k] as String
    private fun Map<String, Any?>.l(k: String) = (this[k] as Number).toLong()

    @Test
    fun sha256AndSubkeys() {
        for (v in list("sha256")) {
            val d = java.security.MessageDigest.getInstance("SHA-256").digest(hexToBytes(v.s("msg")))
            assertEquals(v.s("digest"), d.toHex())
        }
        val k = WifiCrypto.deriveKeys(key)
        assertEquals(vec["k_mac"], k.mac.toHex())
        assertEquals(vec["k_enc"], k.enc.toHex())
        assertEquals("Keys(<redacted>)", k.toString())
    }

    @Test
    fun requestVectors() {
        val k = WifiCrypto.deriveKeys(key)
        assertEquals(4, list("requests").size)
        for (r in list("requests")) {
            val body = hexToBytes(r.s("body"))
            assertEquals(r.s("msg"), WifiCrypto.authMessage(sid, r.s("method"), r.s("target"), r.l("ctr"), body).toHex())
            val h = WifiCrypto.authHeader(k.mac, sid, r.s("method"), r.s("target"), r.l("ctr"), body)
            assertEquals(r.s("header"), h)
            assertEquals(WifiCrypto.AUTH_HEX_LEN, h.length)
        }
    }

    @Test
    fun requestBindsEveryField() {
        val k = WifiCrypto.deriveKeys(key)
        val base = WifiCrypto.authHeader(k.mac, sid, "GET", "/v1/info", 1)
        assertNotEquals(base, WifiCrypto.authHeader(k.mac, sid, "GET", "/v1/info", 2))
        assertNotEquals(base, WifiCrypto.authHeader(k.mac, sid, "POST", "/v1/info", 1))
        assertNotEquals(base, WifiCrypto.authHeader(k.mac, ByteArray(8), "GET", "/v1/info", 1))
        assertNotEquals(base.substring(8), WifiCrypto.authHeader(k.mac, sid, "GET", "/v1/info", 1, "x".toByteArray()).substring(8))
        assertThrows<IllegalArgumentException> { WifiCrypto.authMessage(sid, "GET", "/" + "a".repeat(96), 1) }
        assertThrows<IllegalArgumentException> { WifiCrypto.authMessage("short".toByteArray(), "GET", "/v1/info", 1) }
        assertThrows<IllegalArgumentException> { WifiCrypto.authMessage(sid, "GETPOSTXX", "/v1/info", 1) }
        assertThrows<IllegalArgumentException> { WifiCrypto.authMessage(sid, "GET", "/v1/info", 1, ByteArray(65)) }
    }

    @Test
    fun sealVectors() {
        val k = WifiCrypto.deriveKeys(key)
        assertEquals(3, list("seals").size)
        for (v in list("seals")) {
            val pt = hexToBytes(v.s("plaintext"))
            assertEquals(v.s("aad"), WifiCrypto.responseAad(sid, v.s("method"), v.s("target"), v.l("ctr")).toHex())
            val sealed = WifiCrypto.seal(k.enc, sid, v.l("rctr"), v.s("method"), v.s("target"), v.l("ctr"), pt)
            assertEquals(v.s("sealed"), sealed.toHex())
            val opened = WifiCrypto.open(k.enc, sid, v.s("method"), v.s("target"), v.l("ctr"), hexToBytes(v.s("sealed")))
            assertEquals(v.l("rctr"), opened.rctr)
            assertArrayEquals(pt, opened.plaintext)
        }
    }

    @Test
    fun openRejects() {
        val k = WifiCrypto.deriveKeys(key)
        val v = list("seals")[0]
        val body = hexToBytes(v.s("sealed"))
        val m = v.s("method"); val t = v.s("target"); val c = v.l("ctr")
        for (i in listOf(0, 5, 16, body.size - 1)) { // magic, nonce, ciphertext, tag
            val bad = body.copyOf().also { it[i] = (it[i].toInt() xor 1).toByte() }
            assertThrows<FrameException> { WifiCrypto.open(k.enc, sid, m, t, c, bad) }
        }
        assertThrows<FrameException> { WifiCrypto.open(k.enc, sid, m, t, c + 1, body) } // other request
        assertThrows<FrameException> { WifiCrypto.open(k.enc, sid, m, "/v1/segments", c, body) } // other path
        assertThrows<FrameException> { WifiCrypto.open(k.enc, ByteArray(8), m, t, c, body) } // other sync
        assertThrows<FrameException> { WifiCrypto.open(k.enc, sid, m, t, c, body, lastRctr = v.l("rctr")) } // replay
        assertThrows<FrameException> { WifiCrypto.open(k.enc, sid, m, t, c, body.copyOf(20)) } // short
        assertThrows<FrameException> { WifiCrypto.open(ByteArray(32), sid, m, t, c, body) } // wrong key
    }

    @Test
    fun urls() {
        assertEquals("/v1/info", WifiUrls.info())
        assertEquals("/v1/segments", WifiUrls.segments())
        assertEquals("/v1/done", WifiUrls.done())
        assertEquals(list("requests")[1].s("target"), WifiUrls.read(0x2a, 3, 16384, 16384))
        assertEquals(list("requests")[2].s("target"), WifiUrls.ack(0x2a, 3))
        assertEquals(list("seals")[1].s("target"), WifiUrls.read(0x2a, 3, 0, 1000))
        for ((s, g, o, n) in listOf(listOf(0x2aL, 3L, 0L, 0L), listOf(0x2aL, 3L, 0L, 16385L), listOf(0x2aL, 3L, -1L, 1L),
            listOf(1L shl 32, 0L, 0L, 1L), listOf(0L, 1L shl 16, 0L, 1L))) {
            assertThrows<IllegalArgumentException> { WifiUrls.read(s, g.toInt(), o, n.toInt()) }
        }
    }

    @Test
    fun wifiSetLayout() {
        val k = ByteArray(32) { (it + 1).toByte() }
        val cmd = Commands.wifiSet("lab".toByteArray(), "password1".toByteArray(), k)
        assertArrayEquals(byteArrayOf(0x25, 3) + "lab".toByteArray() + byteArrayOf(9) + "password1".toByteArray() + k, cmd)
        assertEquals(35 + 3 + 9, cmd.size)
        assertEquals(Commands.WIFI_SET_MAX, Commands.wifiSet(ByteArray(32) { 's'.code.toByte() }, ByteArray(64) { 'A'.code.toByte() }, k).size)
        assertEquals(Commands.WIFI_SET_MIN, Commands.wifiSet("o".toByteArray(), ByteArray(0), k).size)
        assertTrue(Commands.WIFI_SET_MAX <= Commands.CONTROL_MAX)
        assertEquals(64, Commands.wifiSet("x".toByteArray(), "0123456789abcdefABCDEF0123456789abcdef0123456789abcdef0123456789".toByteArray(), k).size - 35 - 1)
        for ((ssid, pw, kk) in listOf(
            Triple("", "password1", k), Triple("x".repeat(33), "password1", k), Triple("a\u0000b", "password1", k),
            Triple("lab", "short", k), Triple("lab", "p".repeat(65), k), Triple("lab", "g".repeat(64), k),
            Triple("lab", "pass\tword", k), Triple("lab", "password1", ByteArray(32)), Triple("lab", "password1", k.copyOf(31)),
        )) {
            val e = assertThrows<IllegalArgumentException> { Commands.wifiSet(ssid.toByteArray(), pw.toByteArray(), kk) }
            assertFalse(e.message!!.contains(pw) && pw.length >= 8, "error message leaks the password")
        }
        assertArrayEquals(byteArrayOf(0x26), Commands.wifiClear())
        assertArrayEquals(byteArrayOf(0x27), Commands.wifiSync())
        for (op in listOf(Opcode.WIFI_SET, Opcode.WIFI_CLEAR, Opcode.WIFI_SYNC)) {
            assertFalse(Commands.supported(Role.SHANK, op))
            assertTrue(Commands.supported(Role.THIGH, op))
        }
        val g1 = WifiCrypto.generateSyncKey()
        assertEquals(32, g1.size)
        assertFalse(g1.contentEquals(WifiCrypto.generateSyncKey()))
    }

    @Test
    fun wifiRecordStatusInfoGap() {
        val payload = byteArrayOf(3, 0, 192.toByte(), 168.toByte(), 1, 50) + byteArrayOf(0x90.toByte(), 0x1F) + sid
        val rec = RecordReassembler.parseAll(byteArrayOf(0x0F, payload.size.toByte()) + payload).single() as PodRecord.Wifi
        assertEquals(PodRecord.Wifi(WifiState.SERVING, WifiResult.NONE, byteArrayOf(192.toByte(), 168.toByte(), 1, 50), 8080, sid), rec)
        assertEquals("192.168.1.50", rec.ipText)
        assertEquals("serving", rec.stateLabel)
        assertThrows<FrameException> { RecordReassembler.parseAll(byteArrayOf(0x0F, 15) + payload.copyOf(15)) }

        val st = ByteArray(80).also { it[0] = 3; it[47] = (1 or (3 shl 1) or (8 shl 4)).toByte() }
        val s = PodStatus.parse(st)
        assertTrue(s.wifiCreds)
        assertEquals(WifiState.SERVING, s.wifiState)
        assertEquals("espnow_restore_failed", WifiResult.label(s.wifiLastResult!!))
        st[3] = PodStatus.FLAG_SHANK.toByte()
        val sh = PodStatus.parse(st)
        assertNull(sh.wifiState)
        assertFalse(sh.wifiCreds)

        val info = byteArrayOf(1, 1) + ByteArray(6) + byteArrayOf(1, 0, 0x10, 0, 0, 7, 0, 0, 0)
        val i = PodRecord.parse(RecordType.INFO, info) as PodRecord.Info
        assertTrue(i.wifiCreds)
        assertFalse(i.wifiActive)
        assertEquals(GapReason.WIFI_SYNC, GapReason.fromPod(2))
        assertEquals("wifi_sync", GapReason.WIFI_SYNC.label)
    }

    @Test
    fun dataAnswer() {
        val hdr = LeWriter().u8(0x10).u32(0x2a).u16(3).u32(1000).u32(16).toByteArray()
        val a = WifiReadAnswer.parse(hdr + "abc".toByteArray()) as WifiReadAnswer.Data
        assertEquals(listOf(0x2aL, 3L, 1000L, 16L), listOf(a.session, a.segment.toLong(), a.size, a.offset))
        assertArrayEquals("abc".toByteArray(), a.data)
        val err = byteArrayOf(0x09, 8, 0x11, 2) + LeWriter().u32(0x2a).u16(3).toByteArray()
        assertEquals("not_sealed", (WifiReadAnswer.parse(err) as WifiReadAnswer.Error).error.reason)
        assertThrows<FrameException> { WifiReadAnswer.parse(hdr.copyOf(10)) }
    }

    /** A fake thigh that checks requests like pod_ws_auth_check and seals like the pod. */
    private class FakePod(syncKey: ByteArray, val sid: ByteArray, val file: ByteArray) : WifiTransport {
        val k = WifiCrypto.deriveKeys(syncKey)
        var lastCtr = 0L
        var rctr = 0L
        var acked = false
        var done = false
        var cutNext = 1 // first READ fails like a cut body
        val targets = ArrayList<String>()

        override fun exchange(method: String, target: String, authHeader: String, body: ByteArray): HttpReply {
            val ctr = authHeader.substring(0, 8).toLong(16)
            val want = WifiCrypto.authHeader(k.mac, sid, method, target, ctr, body)
            if (want != authHeader || ctr <= lastCtr) return HttpReply(401, ByteArray(0))
            lastCtr = ctr
            targets += "$method $target"
            val pt: ByteArray = when {
                target == "/v1/segments" -> byteArrayOf(0x06, 19) +
                    LeWriter().u32(0x2a).u16(3).u32(file.size.toLong()).u32(1).u32(2).u8(0).toByteArray() +
                    byteArrayOf(0x0A, 2, 1, 0)
                target.contains("?offset=") -> {
                    if (cutNext-- > 0) throw IOException("unexpected end of stream")
                    val off = Regex("offset=(\\d+)&len=(\\d+)").find(target)!!.groupValues
                    val o = off[1].toInt(); val n = minOf(off[2].toInt(), file.size - o)
                    LeWriter().u8(0x10).u32(0x2a).u16(3).u32(file.size.toLong()).u32(o.toLong()).toByteArray() + file.copyOfRange(o, o + n)
                }
                target.endsWith("/ack") -> { acked = true; byteArrayOf(0x0B, 7, 0x12) + LeWriter().u32(0x2a).u16(3).toByteArray() }
                target == "/v1/done" -> { done = true; byteArrayOf(0x0B, 7, 0x27, 0, 0, 0, 0, 0, 0) }
                else -> return HttpReply(404, ByteArray(0))
            }
            return HttpReply(200, WifiCrypto.seal(k.enc, sid, ++rctr, method, target, ctr, pt))
        }
    }

    @Test
    fun sessionDownloadsWithResumeAndRetry() {
        val file = ByteArray(40_000) { (it * 7).toByte() }
        val pod = FakePod(key, sid, file)
        val parts = ArrayList<Int>()
        WifiSession(pod, key, sid).use { s ->
            val seg = s.list().single()
            assertEquals(file.size.toLong(), seg.size)
            val have = file.copyOf(1000) // a .part from an earlier sync
            val got = s.downloadSegment(seg, have, savePart = { parts += it.size }, onProgress = {})
            assertArrayEquals(file, got)
            s.ack(seg.session, seg.segment)
            s.done()
            assertEquals(listOf(1000 + 16384, 1000 + 2 * 16384, 40_000), parts)
            assertEquals(7L, s.ctr) // list, cut read, 3 reads, ack, done: never reused
        }
        assertTrue(pod.acked && pod.done)
        assertEquals("GET /v1/segments/0000002a/0003?offset=1000&len=16384", pod.targets[1])
    }

    @Test
    fun sessionRejectsWrongKey() {
        val pod = FakePod(key, sid, ByteArray(10))
        val e = assertThrows<WifiHttpException> { WifiSession(pod, ByteArray(32) { 1 }, sid).list() }
        assertEquals(401, e.status)
    }
}

/** Minimal JSON reader for the test vectors (objects, arrays, strings, numbers, literals). */
internal object MiniJson {
    fun parse(text: String): Any? = P(text).run { val v = value(); ws(); require(i == s.length); v }

    private class P(val s: String) {
        var i = 0
        fun ws() { while (i < s.length && s[i].isWhitespace()) i++ }
        fun value(): Any? {
            ws()
            return when (s[i]) {
                '{' -> { i++; val m = LinkedHashMap<String, Any?>(); ws()
                    if (s[i] == '}') { i++; return m }
                    while (true) { ws(); val k = str(); ws(); require(s[i++] == ':'); m[k] = value(); ws()
                        if (s[i++] == '}') return m }
                    @Suppress("UNREACHABLE_CODE") m }
                '[' -> { i++; val l = ArrayList<Any?>(); ws()
                    if (s[i] == ']') { i++; return l }
                    while (true) { l += value(); ws(); if (s[i++] == ']') return l }
                    @Suppress("UNREACHABLE_CODE") l }
                '"' -> str()
                't' -> { i += 4; true }
                'f' -> { i += 5; false }
                'n' -> { i += 4; null }
                else -> { val st = i; while (i < s.length && (s[i].isDigit() || s[i] in "-+.eE")) i++
                    s.substring(st, i).let { it.toLongOrNull() ?: it.toDouble() } }
            }
        }
        fun str(): String {
            require(s[i++] == '"')
            val b = StringBuilder()
            while (s[i] != '"') {
                if (s[i] == '\\') { i++; b.append(when (s[i]) { 'n' -> '\n'; 't' -> '\t'; 'u' -> { val c = s.substring(i + 1, i + 5).toInt(16).toChar(); i += 4; c }; else -> s[i] }) }
                else b.append(s[i])
                i++
            }
            i++
            return b.toString()
        }
    }
}
