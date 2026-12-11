package com.kneepod.protocol

import java.security.SecureRandom

/**
 * Control characteristic payloads (byte 0 = opcode, little-endian args, exact lengths).
 * Mirrors the command_* functions of tech/iot/tools/ble_share.py byte for byte.
 */
object Commands {
    const val CAL_MIN_SECONDS = 2
    const val CAL_MAX_SECONDS = 10
    const val CONTROL_MAX = 136 // POD_BLE_CONTROL_MAX (WIFI_SET is up to 131 B)

    fun start(): ByteArray = byteArrayOf(Opcode.START.toByte())
    fun stop(): ByteArray = byteArrayOf(Opcode.STOP.toByte())
    fun exercise(e: Exercise): ByteArray = byteArrayOf(Opcode.EXERCISE.toByte(), e.code.toByte())

    fun stream(startSeq: Long): ByteArray {
        requireU32(startSeq, "start_seq")
        return LeWriter(5).u8(Opcode.STREAM).u32(startSeq).toByteArray()
    }

    fun list(): ByteArray = byteArrayOf(Opcode.LIST.toByte())

    fun read(session: Long, segment: Int, offset: Long = 0): ByteArray {
        checkSegId(session, segment)
        requireU32(offset, "offset")
        return LeWriter(11).u8(Opcode.READ).u32(session).u16(segment).u32(offset).toByteArray()
    }

    fun ack(session: Long, segment: Int): ByteArray {
        checkSegId(session, segment)
        return LeWriter(7).u8(Opcode.ACK).u32(session).u16(segment).toByteArray()
    }

    fun delete(session: Long, segment: Int): ByteArray {
        checkSegId(session, segment)
        return LeWriter(7).u8(Opcode.DELETE).u32(session).u16(segment).toByteArray()
    }

    /** TIME: unix seconds u32 and milliseconds u16 (rounded like ble_share.command_time). */
    fun time(unixMillis: Long): ByteArray {
        val secs = unixMillis / 1000
        val ms = (unixMillis % 1000).toInt()
        requireU32(secs, "unix time")
        return LeWriter(7).u8(Opcode.TIME).u32(secs).u16(ms).toByteArray()
    }

    fun getInfo(): ByteArray = byteArrayOf(Opcode.GETINFO.toByte())

    fun provision(blob: ByteArray): ByteArray {
        require(blob.size == Provisioning.BLOB_LEN) { "blob must be ${Provisioning.BLOB_LEN} bytes" }
        return byteArrayOf(Opcode.PROVISION.toByte()) + blob
    }

    fun calStill(seconds: Int): ByteArray {
        require(seconds in CAL_MIN_SECONDS..CAL_MAX_SECONDS) { "seconds must be $CAL_MIN_SECONDS..$CAL_MAX_SECONDS" }
        return byteArrayOf(Opcode.CAL_STILL.toByte(), seconds.toByte())
    }

    fun mark(kind: MarkKind): ByteArray = byteArrayOf(Opcode.MARK.toByte(), kind.code.toByte())

    fun shankSync(): ByteArray = byteArrayOf(Opcode.SHANK_SYNC.toByte())

    /** GETCAL (both pods): the stored calibration as a CAL record with status 5, or ERROR not_calibrated. */
    fun getCal(): ByteArray = byteArrayOf(Opcode.GETCAL.toByte())

    /** CLEAR_BONDS (both pods): OK, then the pod deletes every bond once this link has closed. */
    fun clearBonds(): ByteArray = byteArrayOf(Opcode.CLEAR_BONDS.toByte())

    // ---- Firmware OTA over BLE (both pods; A/B slots, see partitions.csv) ----
    // OTA_BEGIN: [u16 version][u32 total size][32 B SHA-256 of the image]. OTA_WRITE:
    // [u32 offset][chunk 1..232 B] (128 B before fw 1.1). OTA_STREAM (fw 1.1+): the same, unanswered. OTA_END: no args; the pod verifies size+hash, switches
    // the boot slot and reboots (the link drops right after the OK). OTA_ABORT: no args.
    // For OTA opcodes the OK record's session field carries bytes written so far.

    /** Largest chunk for fw 1.1+ (5 + 232 = 237 B write, needs ATT MTU >= 240). */
    const val OTA_CHUNK_MAX = 232
    /** Largest chunk the fw 1.0 pods accept. */
    const val OTA_CHUNK_MAX_V10 = 128
    const val OTA_IMAGE_MAX = 0x180000L // one OTA slot (partitions.csv ota_0/ota_1)

    fun otaBegin(version: Int, totalSize: Long, sha256: ByteArray): ByteArray {
        require(version in 0..0xFFFF) { "version must fit in 16 bits" }
        require(totalSize in 1..OTA_IMAGE_MAX) { "total size must be 1..${OTA_IMAGE_MAX} bytes" }
        require(sha256.size == 32) { "sha256 must be 32 bytes" }
        return LeWriter(39).u8(Opcode.OTA_BEGIN).u16(version).u32(totalSize).bytes(sha256).toByteArray()
    }

    fun otaWrite(offset: Long, chunk: ByteArray): ByteArray {
        requireU32(offset, "offset")
        require(chunk.size in 1..OTA_CHUNK_MAX) { "chunk must be 1..$OTA_CHUNK_MAX bytes" }
        return LeWriter(5 + chunk.size).u8(Opcode.OTA_WRITE).u32(offset).bytes(chunk).toByteArray()
    }

    fun otaStream(offset: Long, chunk: ByteArray): ByteArray {
        requireU32(offset, "offset")
        require(chunk.size in 1..OTA_CHUNK_MAX) { "chunk must be 1..$OTA_CHUNK_MAX bytes" }
        return LeWriter(5 + chunk.size).u8(Opcode.OTA_STREAM).u32(offset).bytes(chunk).toByteArray()
    }

    fun otaEnd(): ByteArray = byteArrayOf(Opcode.OTA_END.toByte())

    fun otaAbort(): ByteArray = byteArrayOf(Opcode.OTA_ABORT.toByte())

    // ---- Wi-Fi sync (thigh only; firmware README "Wi-Fi sync") ----

    const val WIFI_SSID_MAX = 32
    const val WIFI_PASS_MAX = 64
    const val WIFI_SET_MIN = 36
    const val WIFI_SET_MAX = 131

    /**
     * WIFI_SET: opcode, ssid_len u8, ssid, pass_len u8, pass, sync key 32 B (35 + s + p bytes).
     * Same checks as the pod (pod_ws_creds_parse) and ble_share.command_wifi_set: SSID 1..32 bytes
     * without NUL; password empty (open network), 8..63 printable ASCII or 64 hex digits; key 32
     * bytes, not all zero. The result carries the password and the key: wipe it after the write.
     * Error messages never contain the password or the key.
     */
    fun wifiSet(ssid: ByteArray, password: ByteArray, key: ByteArray): ByteArray {
        require(ssid.size in 1..WIFI_SSID_MAX && ssid.none { it.toInt() == 0 }) { "SSID must be 1..32 bytes without NUL" }
        require(password.isEmpty() || password.size in 8..WIFI_PASS_MAX) {
            "password must be empty (open network) or 8..64 characters"
        }
        if (password.size == WIFI_PASS_MAX) {
            require(password.all { it.toInt().toChar() in "0123456789abcdefABCDEF" }) { "a 64-character password must be the hex PSK" }
        } else {
            require(password.all { it.toInt() in 0x20..0x7E }) { "the password must be printable ASCII" }
        }
        require(key.size == WifiCrypto.KEY_LEN && key.any { it.toInt() != 0 }) { "sync key must be 32 bytes, not all zero" }
        return LeWriter(35 + ssid.size + password.size).u8(Opcode.WIFI_SET).u8(ssid.size).bytes(ssid)
            .u8(password.size).bytes(password).bytes(key).toByteArray()
    }

    fun wifiClear(): ByteArray = byteArrayOf(Opcode.WIFI_CLEAR.toByte())
    fun wifiSync(): ByteArray = byteArrayOf(Opcode.WIFI_SYNC.toByte())

    /** True if a pod of this role serves the opcode (the shank answers not_supported). */
    fun supported(role: Role, opcode: Int): Boolean =
        !(role == Role.SHANK && opcode in Opcode.SHANK_NOT_SUPPORTED)

    private fun requireU32(v: Long, what: String) =
        require(v in 0..U32_MASK) { "$what must fit in 32 bits" }

    private fun checkSegId(session: Long, segment: Int) =
        require(session in 0..U32_MASK && segment in 0..0xFFFF) {
            "session must fit in 32 bits and segment in 16 bits"
        }
}

/**
 * PROVISION pairing blob (pod_prov_pack, 47 bytes after the opcode):
 *   0 version (1), 1 role, 2 channel 1..13, 3 PMK 16 B, 19 LMK 16 B, 35 thigh MAC, 41 shank MAC.
 * Identical for both pods except the role byte.
 */
object Provisioning {
    const val VERSION = 1
    const val BLOB_LEN = 47
    const val KEY_LEN = 16

    class Keys(val pmk: ByteArray, val lmk: ByteArray) {
        /** Overwrites both keys. Call when they are no longer needed. */
        fun wipe() {
            pmk.fill(0)
            lmk.fill(0)
        }
        override fun toString(): String = "Keys(<redacted>)"
    }

    /** PMK and LMK from a CSPRNG, never all zero (the pod refuses an all-zero key). */
    fun generateKeys(random: SecureRandom = SecureRandom()): Keys {
        while (true) {
            val pmk = ByteArray(KEY_LEN).also(random::nextBytes)
            val lmk = ByteArray(KEY_LEN).also(random::nextBytes)
            if (pmk.any { it.toInt() != 0 } && lmk.any { it.toInt() != 0 }) return Keys(pmk, lmk)
        }
    }

    fun pack(role: Role, channel: Int, keys: Keys, thighMac: ByteArray, shankMac: ByteArray): ByteArray {
        require(channel in 1..13) { "channel must be 1..13" }
        require(keys.pmk.size == KEY_LEN && keys.lmk.size == KEY_LEN &&
            keys.pmk.any { it.toInt() != 0 } && keys.lmk.any { it.toInt() != 0 }) {
            "pmk and lmk must be 16 bytes, not all zero"
        }
        for (mac in listOf(thighMac, shankMac)) {
            require(mac.size == 6 && mac.any { it.toInt() != 0 } && (mac[0].toInt() and 0x01) == 0) {
                "MACs must be 6-byte unicast addresses"
            }
        }
        require(!thighMac.contentEquals(shankMac)) { "thigh and shank MACs must differ" }
        return LeWriter(BLOB_LEN).u8(VERSION).u8(role.code).u8(channel)
            .bytes(keys.pmk).bytes(keys.lmk).bytes(thighMac).bytes(shankMac).toByteArray()
    }

    data class Fields(val role: Role, val channel: Int, val thighMac: ByteArray, val shankMac: ByteArray)

    /** Inverse of [pack] for tests and debugging (no keys returned; same checks as the pod). */
    fun parse(blob: ByteArray): Fields {
        require(blob.size == BLOB_LEN) { "blob is ${blob.size} bytes, want $BLOB_LEN" }
        require(blob.u8(0) == VERSION) { "blob version ${blob.u8(0)}" }
        val role = requireNotNull(Role.of(blob.u8(1))) { "blob role ${blob.u8(1)}" }
        val keys = Keys(blob.copyOfRange(3, 19), blob.copyOfRange(19, 35))
        val thigh = blob.copyOfRange(35, 41)
        val shank = blob.copyOfRange(41, 47)
        try {
            pack(role, blob.u8(2), keys, thigh, shank)
        } finally {
            keys.wipe()
        }
        return Fields(role, blob.u8(2), thigh, shank)
    }
}

object Mac {
    /** "24:6F:28:00:00:01" (or '-' / no separator) -> 6 bytes. */
    fun parse(text: String): ByteArray {
        val hex = text.trim().replace(":", "").replace("-", "").lowercase()
        require(Regex("[0-9a-f]{12}").matches(hex)) { "not a MAC address: $text" }
        return hexToBytes(hex)
    }

    fun format(mac: ByteArray): String = mac.joinToString(":") { "%02x".format(it.toInt() and 0xFF) }
}
