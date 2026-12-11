package com.kneepod.protocol

/**
 * Status characteristic: 80 bytes version 3, or 48 bytes version 2 (ble_share.decode_status).
 * For a shank (flags bit3) the thigh-only fields are not applicable and come back null.
 */
data class PodStatus(
    val version: Int,
    val stateCode: Int,
    val exercise: Int?,
    val flags: Int,
    val fwMajor: Int,
    val fwMinor: Int,
    val batteryMv: Int,
    val samples: Long,
    val linkLossRows: Long,
    /** Thigh RAM window [oldest, next); null on the shank (not applicable). */
    val windowOldest: Long?,
    val windowNext: Long?,
    val storedBytes: Long,
    val freeBytes: Long,
    val sessionCounter: Long,
    val overwrittenUnsynced: Long,
    val logDrops: Long,
    val unsyncedSegments: Int,
    val logFlags: Int,
    val timing: Timing?,
    /** Status byte 47 (thigh): bit 0 credentials, bits 1..3 Wi-Fi state, bits 4..7 last result. Null on the shank. */
    val wifiByte: Int? = null,
) {
    data class Timing(
        val tickLateMaxUs: Long, val tickLateTotalMs: Long, val tickLateCount: Long,
        val pairTimeouts: Long?, val pairLate: Long?, val logWriteMaxUs: Long,
        val logSyncMaxUs: Long, val logFsMaxUs: Long,
    )

    val role: Role get() = if (flags and FLAG_SHANK != 0) Role.SHANK else Role.THIGH
    val imuOk get() = flags and FLAG_IMU_OK != 0
    val configOk get() = flags and FLAG_CONFIG_OK != 0
    val streamBusy get() = flags and FLAG_STREAM_BUSY != 0
    val logMounted get() = logFlags and 0x01 != 0
    val logSegmentOpen get() = logFlags and 0x02 != 0
    val wifiCreds: Boolean get() = wifiByte?.let { it and 0x01 != 0 } ?: false
    /** [WifiState] code, or null on the shank. */
    val wifiState: Int? get() = wifiByte?.let { (it shr 1) and 0x07 }
    /** [WifiResult] code of the last sync, or null on the shank. */
    val wifiLastResult: Int? get() = wifiByte?.let { (it shr 4) and 0x0F }
    val recording get() = stateCode == STATE_RECORDING
    /** The window is empty exactly when oldest == next (no sentinel); null when not applicable. */
    val windowEmpty: Boolean? get() = if (windowOldest == null || windowNext == null) null else windowOldest == windowNext
    val firmware get() = "$fwMajor.$fwMinor"
    val stateLabel: String get() = when (stateCode) {
        0 -> "idle"; 1 -> "recording"; 2 -> "shank setup"; 3 -> "shank sync"
        4 -> "shank unprovisioned"; else -> stateCode.toString()
    }

    companion object {
        const val LEN_V3 = 80
        const val LEN_V2 = 48
        const val FLAG_IMU_OK = 0x01
        const val FLAG_CONFIG_OK = 0x02
        const val FLAG_STREAM_BUSY = 0x04
        const val FLAG_SHANK = 0x08
        const val STATE_IDLE = 0
        const val STATE_RECORDING = 1
        const val STATE_SHANK_SETUP = 2
        const val STATE_SHANK_SYNC = 3
        const val STATE_SHANK_UNPROV = 4
        private const val NA_U32 = 0xFFFFFFFFL

        fun parse(d: ByteArray): PodStatus {
            if (d.isEmpty()) throw FrameException("empty status")
            val want = when (d.u8(0)) {
                3 -> LEN_V3
                2 -> LEN_V2
                else -> throw FrameException("status version ${d.u8(0)}, this app reads 2 and 3")
            }
            if (d.size != want) throw FrameException("status v${d.u8(0)} is ${d.size} bytes, want $want")
            val flags = d.u8(3)
            val shank = flags and FLAG_SHANK != 0
            val oldest = d.u32(16)
            val next = d.u32(20)
            val timing = if (d.size >= LEN_V3) {
                Timing(
                    d.u32(48), d.u32(52), d.u32(56),
                    d.u32(60).takeUnless { shank }, d.u32(64).takeUnless { shank },
                    d.u32(68), d.u32(72), d.u32(76),
                )
            } else null
            return PodStatus(
                version = d.u8(0),
                stateCode = d.u8(1),
                exercise = d.u8(2).takeUnless { shank },
                flags = flags,
                fwMajor = d.u8(4),
                fwMinor = d.u8(5),
                batteryMv = d.u16(6),
                samples = d.u32(8),
                linkLossRows = d.u32(12),
                // 0xFFFFFFFF in both is only the shank's "not applicable"; a thigh window is
                // [oldest, next) with no sentinel (empty when oldest == next).
                windowOldest = if (shank || (oldest == NA_U32 && next == NA_U32)) null else oldest,
                windowNext = if (shank || (oldest == NA_U32 && next == NA_U32)) null else next,
                storedBytes = d.u32(24),
                freeBytes = d.u32(28),
                sessionCounter = d.u32(32),
                overwrittenUnsynced = d.u32(36),
                logDrops = d.u32(40),
                unsyncedSegments = d.u16(44),
                logFlags = d.u8(46),
                timing = timing,
                wifiByte = d.u8(47).takeUnless { shank },
            )
        }
    }
}
