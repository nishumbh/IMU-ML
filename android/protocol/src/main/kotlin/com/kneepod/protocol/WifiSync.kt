package com.kneepod.protocol

import java.io.IOException
import java.security.MessageDigest
import java.security.SecureRandom
import javax.crypto.AEADBadTagException
import javax.crypto.Cipher
import javax.crypto.Mac
import javax.crypto.spec.GCMParameterSpec
import javax.crypto.spec.SecretKeySpec

/*
 * Wi-Fi sync of the thigh's flash log (firmware README "Wi-Fi sync", pod_wsync.h, and the
 * reference client ble_share.py wifi-set / wifi-sync). Pure JVM: the HTTP transport is an
 * interface so the whole exchange is unit-tested without a network.
 */

/** Sync states (WIFI record, status byte 47 bits 1..3). */
object WifiState {
    const val IDLE = 0
    const val STOPPING = 1
    const val CONNECTING = 2
    const val SERVING = 3

    fun label(code: Int): String = when (code) {
        IDLE -> "idle"; STOPPING -> "stopping"; CONNECTING -> "connecting"; SERVING -> "serving"
        else -> code.toString()
    }
}

/** Sync results (WIFI record, status byte 47 bits 4..7). */
object WifiResult {
    const val NONE = 0
    const val OK = 1
    const val IDLE_TIMEOUT = 2
    const val CONNECT_FAILED = 3
    const val WIFI_LOST = 4
    const val SERVER_FAILED = 5
    const val LOW_MEMORY = 6
    const val ABORTED = 7
    const val ESPNOW_RESTORE_FAILED = 8

    fun label(code: Int): String = when (code) {
        NONE -> "none"; OK -> "ok"; IDLE_TIMEOUT -> "idle_timeout"; CONNECT_FAILED -> "connect_failed"
        WIFI_LOST -> "wifi_lost"; SERVER_FAILED -> "server_failed"; LOW_MEMORY -> "low_memory"
        ABORTED -> "aborted"; ESPNOW_RESTORE_FAILED -> "espnow_restore_failed"
        else -> "code_$code"
    }

    /** A sentence for the UI. */
    fun describe(code: Int): String = when (code) {
        NONE -> "no result yet"
        OK -> "finished"
        IDLE_TIMEOUT -> "the thigh gave up after 10 min without a request"
        CONNECT_FAILED -> "the thigh could not join the Wi-Fi (wrong password, or the network is out of reach / 5 GHz only)"
        WIFI_LOST -> "the thigh lost the Wi-Fi"
        SERVER_FAILED -> "the thigh could not start its server"
        LOW_MEMORY -> "the thigh was low on memory"
        ABORTED -> "the sync was ended (STOP or low battery)"
        ESPNOW_RESTORE_FAILED -> "the thigh could not restore its link to the shank (it retries)"
        else -> "result code $code"
    }
}

/** Keys, request authentication and response sealing (pod_wsync.h "Crypto format"). */
object WifiCrypto {
    const val KEY_LEN = 32
    const val SYNC_ID_LEN = 8
    const val NONCE_LEN = 12
    const val TAG_LEN = 16
    const val SEAL_HDR = 16
    const val AUTH_HEX_LEN = 72
    const val AUTH_HEADER = "X-KP-Auth"
    const val METHOD_MAX = 8
    const val TARGET_MAX = 96
    const val BODY_MAX = 64
    private val LABEL_MAC = "kneepod-wifi-v1 mac".toByteArray(Charsets.US_ASCII)
    private val LABEL_ENC = "kneepod-wifi-v1 enc".toByteArray(Charsets.US_ASCII)
    private val MAGIC_REQ = "KPQ1".toByteArray(Charsets.US_ASCII)
    private val MAGIC_AAD = "KPR1".toByteArray(Charsets.US_ASCII)
    val SEAL_MAGIC: ByteArray get() = "KPS1".toByteArray(Charsets.US_ASCII)

    /** The two subkeys. Wipe them with [wipe] when the sync ends. */
    class Keys(val mac: ByteArray, val enc: ByteArray) {
        fun wipe() {
            mac.fill(0)
            enc.fill(0)
        }
        override fun toString() = "Keys(<redacted>)"
    }

    /** 32-byte sync key from a CSPRNG, never all zero (the pod refuses an all-zero key). */
    fun generateSyncKey(random: SecureRandom = SecureRandom()): ByteArray {
        while (true) {
            val k = ByteArray(KEY_LEN).also(random::nextBytes)
            if (k.any { it.toInt() != 0 }) return k
        }
    }

    fun hmacSha256(key: ByteArray, msg: ByteArray): ByteArray {
        val mac = Mac.getInstance("HmacSHA256")
        mac.init(SecretKeySpec(key, "HmacSHA256"))
        return mac.doFinal(msg)
    }

    /** k_mac = HMAC-SHA256(sync_key, "kneepod-wifi-v1 mac"), k_enc = HMAC-SHA256(sync_key, "... enc"). */
    fun deriveKeys(syncKey: ByteArray): Keys {
        require(syncKey.size == KEY_LEN) { "sync key must be 32 bytes" }
        return Keys(hmacSha256(syncKey, LABEL_MAC), hmacSha256(syncKey, LABEL_ENC))
    }

    private fun prefix(magic: ByteArray, syncId: ByteArray, method: String, target: String, ctr: Long): LeWriter {
        val m = method.toByteArray(Charsets.US_ASCII)
        val t = target.toByteArray(Charsets.US_ASCII)
        require(syncId.size == SYNC_ID_LEN && m.size in 1..METHOD_MAX && t.size in 1..TARGET_MAX) {
            "bad sync id, method or target length"
        }
        require(ctr in 0..U32_MASK) { "counter must fit in 32 bits" }
        return LeWriter(32 + m.size + t.size).bytes(magic).bytes(syncId).u8(m.size).bytes(m)
            .u16(t.size).bytes(t).u32(ctr)
    }

    /** M = "KPQ1" | sync_id | method_len u8 | method | target_len u16 | target | ctr u32 | body_len u32 | body. */
    fun authMessage(syncId: ByteArray, method: String, target: String, ctr: Long, body: ByteArray = ByteArray(0)): ByteArray {
        require(body.size <= BODY_MAX) { "body longer than $BODY_MAX bytes" }
        return prefix(MAGIC_REQ, syncId, method, target, ctr).u32(body.size.toLong()).bytes(body).toByteArray()
    }

    /** X-KP-Auth value: ctr as 8 lower-case hex digits (big endian as printed), then the 64-hex HMAC. */
    fun authHeader(kMac: ByteArray, syncId: ByteArray, method: String, target: String, ctr: Long,
                   body: ByteArray = ByteArray(0)): String =
        "%08x".format(ctr) + hmacSha256(kMac, authMessage(syncId, method, target, ctr, body)).toHex()

    /** AAD = "KPR1" | sync_id | method_len u8 | method | target_len u16 | target | ctr u32 (the request's). */
    fun responseAad(syncId: ByteArray, method: String, target: String, ctr: Long): ByteArray =
        prefix(MAGIC_AAD, syncId, method, target, ctr).toByteArray()

    /** nonce = sync_id 8 | rctr u32. */
    fun responseNonce(syncId: ByteArray, rctr: Long): ByteArray {
        require(syncId.size == SYNC_ID_LEN && rctr in 0..U32_MASK) { "bad sync id or response counter" }
        return LeWriter(NONCE_LEN).bytes(syncId).u32(rctr).toByteArray()
    }

    /** What the pod sends: "KPS1" | nonce | ciphertext | tag (for tests and a fake pod). */
    fun seal(kEnc: ByteArray, syncId: ByteArray, rctr: Long, method: String, target: String, ctr: Long,
             plaintext: ByteArray): ByteArray {
        val nonce = responseNonce(syncId, rctr)
        val c = Cipher.getInstance("AES/GCM/NoPadding")
        c.init(Cipher.ENCRYPT_MODE, SecretKeySpec(kEnc, "AES"), GCMParameterSpec(TAG_LEN * 8, nonce))
        c.updateAAD(responseAad(syncId, method, target, ctr))
        return SEAL_MAGIC + nonce + c.doFinal(plaintext)
    }

    class Opened(val rctr: Long, val plaintext: ByteArray)

    /**
     * Checks and decrypts a sealed answer (ble_share.open_response). The nonce must carry this
     * sync's id and a response counter above [lastRctr]. Throws [FrameException] otherwise or when
     * the tag does not verify (another key, request, path or a modified byte).
     */
    fun open(kEnc: ByteArray, syncId: ByteArray, method: String, target: String, ctr: Long, body: ByteArray,
             lastRctr: Long = 0): Opened {
        if (body.size < SEAL_HDR + TAG_LEN || !body.copyOfRange(0, 4).contentEquals(SEAL_MAGIC)) {
            throw FrameException("not a sealed answer")
        }
        val nonce = body.copyOfRange(4, SEAL_HDR)
        if (!MessageDigest.isEqual(nonce.copyOfRange(0, SYNC_ID_LEN), syncId)) throw FrameException("answer from another sync")
        val rctr = nonce.u32(SYNC_ID_LEN)
        if (rctr <= lastRctr) throw FrameException("response counter not increasing (replayed answer)")
        val pt = try {
            val c = Cipher.getInstance("AES/GCM/NoPadding")
            c.init(Cipher.DECRYPT_MODE, SecretKeySpec(kEnc, "AES"), GCMParameterSpec(TAG_LEN * 8, nonce))
            c.updateAAD(responseAad(syncId, method, target, ctr))
            c.doFinal(body, SEAL_HDR, body.size - SEAL_HDR)
        } catch (e: AEADBadTagException) {
            throw FrameException("answer failed authentication")
        } catch (e: java.security.GeneralSecurityException) {
            throw FrameException("answer failed authentication")
        }
        return Opened(rctr, pt)
    }
}

/** Request targets (pod_ws_route: lower-case hex, exact query "offset=..&len=.."). */
object WifiUrls {
    const val HTTP_PORT = 8080
    const val READ_MAX = 16384
    const val MDNS_SERVICE = "_kneepod._tcp"

    fun info() = "/v1/info"
    fun segments() = "/v1/segments"
    fun done() = "/v1/done"

    fun read(session: Long, segment: Int, offset: Long, length: Int): String {
        checkSegId(session, segment)
        require(offset in 0..U32_MASK && length in 1..READ_MAX) { "offset must be a u32 and length 1..$READ_MAX" }
        return "/v1/segments/%08x/%04x?offset=%d&len=%d".format(session, segment, offset, length)
    }

    fun ack(session: Long, segment: Int): String {
        checkSegId(session, segment)
        return "/v1/segments/%08x/%04x/ack".format(session, segment)
    }

    private fun checkSegId(session: Long, segment: Int) =
        require(session in 0..U32_MASK && segment in 0..0xFFFF) { "session must fit in 32 bits and segment in 16 bits" }
}

/** Plaintext of a READ answer: DATA (0x10 header + file bytes) or one ERROR record. */
sealed class WifiReadAnswer {
    class Data(val session: Long, val segment: Int, val size: Long, val offset: Long, val data: ByteArray) : WifiReadAnswer() {
        override fun toString() = "Data(session=$session, segment=$segment, size=$size, offset=$offset, ${data.size} B)"
    }

    data class Error(val error: PodRecord.Error) : WifiReadAnswer()

    companion object {
        const val REC_DATA = 0x10
        const val DATA_HDR = 15

        /** DATA is not a type-length record (its body runs to the end), so it is parsed by hand. */
        fun parse(pt: ByteArray): WifiReadAnswer {
            if (pt.isNotEmpty() && pt.u8(0) == REC_DATA) {
                if (pt.size < DATA_HDR) throw FrameException("short data answer")
                return Data(pt.u32(1), pt.u16(5), pt.u32(7), pt.u32(11), pt.copyOfRange(DATA_HDR, pt.size))
            }
            val recs = RecordReassembler.parseAll(pt)
            val err = recs.singleOrNull() as? PodRecord.Error ?: throw FrameException("unexpected read answer")
            return Error(err)
        }
    }
}

/** One HTTP exchange's outcome. Only 200 bodies are sealed; 4xx/5xx bodies are empty. */
class HttpReply(val status: Int, val body: ByteArray)

/** Sends one request (a new connection each time). Throws [IOException] on a network failure or a cut body. */
fun interface WifiTransport {
    fun exchange(method: String, target: String, authHeader: String, body: ByteArray): HttpReply
}

/** The pod answered a non-200 status (401 = wrong key / stale sync id, 400/404/405/413 = malformed request). */
class WifiHttpException(val status: Int, method: String, target: String) :
    Exception("HTTP $status for $method $target" + if (status == 401) " (the pod did not accept the request: sync key or sync id mismatch)" else "")

/** The pod answered with an ERROR record over HTTP. */
class WifiPodException(val error: PodRecord.Error) :
    Exception("${Opcode.name(error.opcode)} refused over Wi-Fi: ${error.reason}")

/**
 * One sync's HTTP session (ble_share.WifiClient). Every request carries the HMAC header with a
 * counter that starts at 1 and grows with every attempt (retries included); every answer is
 * opened and checked. Blocking; not thread safe. Call [close] at the end to wipe the subkeys.
 */
class WifiSession(private val transport: WifiTransport, syncKey: ByteArray, syncId: ByteArray) : AutoCloseable {
    private val keys = WifiCrypto.deriveKeys(syncKey)
    val syncId: ByteArray = syncId.copyOf().also { require(it.size == WifiCrypto.SYNC_ID_LEN) { "sync id must be 8 bytes" } }
    var ctr = 0L
        private set
    var rctr = 0L
        private set

    fun request(method: String, target: String, body: ByteArray = ByteArray(0)): ByteArray {
        ctr += 1
        val c = ctr
        val reply = transport.exchange(method, target, WifiCrypto.authHeader(keys.mac, syncId, method, target, c, body), body)
        if (reply.status != 200) throw WifiHttpException(reply.status, method, target)
        val opened = WifiCrypto.open(keys.enc, syncId, method, target, c, reply.body, rctr)
        rctr = opened.rctr
        return opened.plaintext
    }

    private fun records(pt: ByteArray, opcode: Int): List<PodRecord> {
        val recs = RecordReassembler.parseAll(pt)
        recs.filterIsInstance<PodRecord.Error>().firstOrNull()?.let { throw WifiPodException(it) }
        return recs.also { if (it.isEmpty()) throw FrameException("empty ${Opcode.name(opcode)} answer") }
    }

    /** GET /v1/info: the INFO and WIFI records (BLE format). */
    fun info(): Pair<PodRecord.Info, PodRecord.Wifi> {
        val recs = records(request("GET", WifiUrls.info()), Opcode.GETINFO)
        val info = recs.filterIsInstance<PodRecord.Info>().firstOrNull() ?: throw FrameException("no INFO in /v1/info")
        val wifi = recs.filterIsInstance<PodRecord.Wifi>().firstOrNull() ?: throw FrameException("no WIFI in /v1/info")
        return info to wifi
    }

    /** GET /v1/segments: SEG records + LISTEND, the same bytes as the BLE LIST answer. */
    fun list(): List<PodRecord.Seg> {
        val recs = records(request("GET", WifiUrls.segments()), Opcode.LIST)
        val end = recs.last() as? PodRecord.ListEnd ?: throw FrameException("LIST answer without LISTEND")
        val segs = recs.filterIsInstance<PodRecord.Seg>()
        if (end.count != segs.size) throw FrameException("LISTEND says ${end.count}, got ${segs.size} SEG records")
        return segs
    }

    fun read(session: Long, segment: Int, offset: Long, length: Int): WifiReadAnswer =
        WifiReadAnswer.parse(request("GET", WifiUrls.read(session, segment, offset, length)))

    fun ack(session: Long, segment: Int) {
        val ok = records(request("POST", WifiUrls.ack(session, segment)), Opcode.ACK).first() as? PodRecord.Ok
        if (ok == null || ok.opcode != Opcode.ACK || ok.session != session || ok.segment != segment) {
            throw FrameException("unexpected ACK answer")
        }
    }

    /** POST /v1/done: the pod answers OK (opcode WIFI_SYNC) and then tears the sync down. */
    fun done() {
        val ok = records(request("POST", WifiUrls.done()), Opcode.WIFI_SYNC).first() as? PodRecord.Ok
        if (ok == null || ok.opcode != Opcode.WIFI_SYNC) throw FrameException("unexpected done answer")
    }

    /**
     * Downloads one sealed segment from have.size in pieces of at most [WifiUrls.READ_MAX] bytes.
     * [savePart] gets everything received so far after each piece (for resume across syncs). A
     * network error or a cut body (flash read error on the pod) is retried from the current offset,
     * at most [attempts] times in a row. An ERROR record or an inconsistent DATA header throws.
     */
    fun downloadSegment(
        seg: PodRecord.Seg,
        have: ByteArray,
        savePart: (ByteArray) -> Unit,
        onProgress: (Long) -> Unit,
        attempts: Int = 5,
    ): ByteArray {
        require(seg.size <= Int.MAX_VALUE) { "segment too large" }
        val size = seg.size.toInt()
        var data = if (have.size > size) ByteArray(0) else have
        val buf = java.io.ByteArrayOutputStream(size).apply { write(data) }
        var failures = 0
        while (buf.size() < size) {
            val offset = buf.size()
            val want = minOf(WifiUrls.READ_MAX, size - offset)
            val ans = try {
                read(seg.session, seg.segment, offset.toLong(), want)
            } catch (e: IOException) {
                if (++failures >= attempts) throw e
                continue
            } catch (e: WifiHttpException) {
                if (e.status != 500 || ++failures >= attempts) throw e
                continue
            }
            when (ans) {
                is WifiReadAnswer.Error -> throw WifiPodException(ans.error)
                is WifiReadAnswer.Data -> {
                    if (ans.session != seg.session || ans.segment != seg.segment || ans.size != seg.size ||
                        ans.offset != offset.toLong() || ans.data.isEmpty() || ans.data.size > want) {
                        throw FrameException("unexpected data answer (offset ${ans.offset}, ${ans.data.size} B)")
                    }
                    buf.write(ans.data)
                    failures = 0
                    data = buf.toByteArray()
                    savePart(data)
                    onProgress(data.size.toLong())
                }
            }
        }
        return buf.toByteArray()
    }

    override fun close() = keys.wipe()

    override fun toString() = "WifiSession(ctr=$ctr, rctr=$rctr)"
}
