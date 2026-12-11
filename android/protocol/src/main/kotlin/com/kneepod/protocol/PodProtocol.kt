package com.kneepod.protocol

import java.util.UUID

/**
 * Constants of the knee pod BLE protocol.
 *
 * Source of truth: firmware/knee_pod_s3/lib/pod_core/include/pod_core.h (POD_BLE_*, POD_STATUS_*),
 * firmware/knee_pod_s3/src/ble_link.h (UUIDs) and the reference client tech/iot/tools/ble_share.py.
 * All integers on the wire are little endian. Every u32 is held in a Long (masked), never an Int.
 */
object PodUuids {
    val SERVICE: UUID = UUID.fromString("7b1d0000-6e7e-4c2b-9a51-6b6e65000000")
    val CONTROL: UUID = UUID.fromString("7b1d0001-6e7e-4c2b-9a51-6b6e65000000")
    val STATUS: UUID = UUID.fromString("7b1d0002-6e7e-4c2b-9a51-6b6e65000000")
    val DATA: UUID = UUID.fromString("7b1d0003-6e7e-4c2b-9a51-6b6e65000000")

    /** Client Characteristic Configuration descriptor (standard). */
    val CCCD: UUID = UUID.fromString("00002902-0000-1000-8000-00805f9b34fb")
}

/** Control opcodes (POD_BLE_CMD_*). */
object Opcode {
    const val START = 0x01
    const val STOP = 0x02
    const val EXERCISE = 0x03
    const val STREAM = 0x04
    const val LIST = 0x10
    const val READ = 0x11
    const val ACK = 0x12
    const val DELETE = 0x13
    const val TIME = 0x14
    const val GETINFO = 0x20
    const val PROVISION = 0x21
    const val CAL_STILL = 0x22
    const val MARK = 0x23
    const val SHANK_SYNC = 0x24
    const val WIFI_SET = 0x25
    const val WIFI_CLEAR = 0x26
    const val WIFI_SYNC = 0x27
    const val GETCAL = 0x28
    const val CLEAR_BONDS = 0x29
    const val OTA_BEGIN = 0x2A
    const val OTA_WRITE = 0x2B
    const val OTA_END = 0x2C
    const val OTA_ABORT = 0x2D
    /** fw 1.1+: an OTA_WRITE the pod never answers (checkpoints find gaps; SHA-256 decides). */
    const val OTA_STREAM = 0x2E

    /** Opcodes the shank answers with ERROR not_supported. */
    val SHANK_NOT_SUPPORTED = setOf(START, STOP, EXERCISE, STREAM, MARK, SHANK_SYNC, WIFI_SET, WIFI_CLEAR, WIFI_SYNC)

    fun name(op: Int): String = when (op) {
        START -> "START"; STOP -> "STOP"; EXERCISE -> "EXERCISE"; STREAM -> "STREAM"
        LIST -> "LIST"; READ -> "READ"; ACK -> "ACK"; DELETE -> "DELETE"; TIME -> "TIME"
        GETINFO -> "GETINFO"; PROVISION -> "PROVISION"; CAL_STILL -> "CAL_STILL"
        MARK -> "MARK"; SHANK_SYNC -> "SHANK_SYNC"
        WIFI_SET -> "WIFI_SET"; WIFI_CLEAR -> "WIFI_CLEAR"; WIFI_SYNC -> "WIFI_SYNC"
        GETCAL -> "GETCAL"; CLEAR_BONDS -> "CLEAR_BONDS"
        OTA_BEGIN -> "OTA_BEGIN"; OTA_WRITE -> "OTA_WRITE"; OTA_END -> "OTA_END"; OTA_ABORT -> "OTA_ABORT"; OTA_STREAM -> "OTA_STREAM"
        else -> "0x%02x".format(op)
    }
}

/** Record types on the data characteristic (POD_BLE_REC_*). */
object RecordType {
    const val ROW = 0x01
    const val END = 0x02
    const val GAP = 0x03
    const val EVENT = 0x04
    const val RANGE = 0x05
    const val SEG = 0x06
    const val SEGDATA = 0x07
    const val SEGEND = 0x08
    const val ERROR = 0x09
    const val LISTEND = 0x0A
    const val OK = 0x0B
    const val INFO = 0x0C
    const val CAL = 0x0D
    const val MARK = 0x0E
    const val WIFI = 0x0F
}

/** ERROR record codes (POD_BLE_ERR_*). */
enum class PodErrorCode(val code: Int, val label: String) {
    NOT_FOUND(1, "not_found"),
    NOT_SEALED(2, "not_sealed"),
    NOT_ACKED(3, "not_acked"),
    RANGE(4, "range"),
    IO(5, "io"),
    NO_LOG(6, "no_log"),
    RECORDING(7, "recording"),
    NOT_RECORDING(8, "not_recording"),
    BAD_ARG(9, "bad_arg"),
    WRONG_ROLE(10, "wrong_role"),
    NOT_STILL(11, "not_still"),
    NOT_READY(12, "not_ready"),
    NOT_SUPPORTED(13, "not_supported"),
    QUEUE_FULL(14, "queue_full"),
    BUSY(15, "busy"),
    NOT_CALIBRATED(16, "not_calibrated"),
    BATTERY_LOW(17, "battery_low");

    companion object {
        fun of(code: Int): PodErrorCode? = entries.firstOrNull { it.code == code }
        fun label(code: Int): String = of(code)?.label ?: "code_$code"
    }
}

enum class Role(val code: Int, val letter: Char) {
    THIGH(1, 'T'),
    SHANK(2, 'S');

    companion object {
        fun of(code: Int): Role? = entries.firstOrNull { it.code == code }

        /** "KneePod-T1A2B" -> THIGH, "KneePod-S00FF" -> SHANK, anything else -> null. */
        fun fromAdvertisedName(name: String?): Role? {
            if (name == null || !name.startsWith(NAME_PREFIX) || name.length <= NAME_PREFIX.length) return null
            return when (name[NAME_PREFIX.length]) {
                'T' -> THIGH
                'S' -> SHANK
                else -> null
            }
        }

        const val NAME_PREFIX = "KneePod-"
    }
}

enum class Exercise(val code: Int, val label: String) {
    NONE(0, "none"),
    SQUAT(1, "squat"),
    EXTENSION(2, "extension"),
    GAIT(3, "gait");

    companion object {
        const val UNKNOWN_CODE = 0xFF
        fun of(code: Int): Exercise? = entries.firstOrNull { it.code == code }
        fun label(code: Int): String = of(code)?.label ?: if (code == UNKNOWN_CODE) "unknown" else code.toString()
    }
}

enum class MarkKind(val code: Int, val label: String) {
    STANDING_ZERO(1, "standing"),
    MARKER(2, "marker");

    companion object {
        fun of(code: Int): MarkKind? = entries.firstOrNull { it.code == code }
    }
}

/** ERROR detail (segment field) of bad_arg for the opcodes without their own table (POD_BLE_DETAIL_*). */
object ErrorDetail {
    const val LENGTH = 1 // wrong write length
    const val VALUE = 2  // an argument out of range (EXERCISE code > 3, MARK kind)
}

/**
 * Row flags (POD_FLAG_*), in ROW records and in log chunks. 0x02 and 0x04 are reserved: never
 * set by the firmware, decoders accept and ignore them (a failed thigh IMU read is a missing seq;
 * a shank that cannot read its IMU does not answer, so the row has [LINK_LOSS]).
 */
object RowFlags {
    const val LINK_LOSS = 0x01
    const val RESERVED_02 = 0x02
    const val RESERVED_04 = 0x04
    const val LOG_DROP = 0x08
    const val MARK_ZERO = 0x10
    /** MARK kind 2, "marker": a plain time marker. */
    const val MARK_MARKER = 0x20
}

/** GAP reasons (POD_BLE_GAP_*), plus the host's own "not received". */
enum class GapReason(val label: String) {
    AGED_OUT("aged_out"),
    NOT_CAPTURED("not_captured"),
    WIFI_SYNC("wifi_sync"),
    NOT_RECEIVED("not_received"),
    UNKNOWN("unknown");

    companion object {
        fun fromPod(code: Int): GapReason = when (code) {
            0 -> AGED_OUT
            1 -> NOT_CAPTURED
            2 -> WIFI_SYNC
            else -> UNKNOWN
        }
    }
}

/** IMU scale (pod_core.h). MPU6050 at +/-4 g and +/-500 deg/s. */
object ImuScale {
    const val ACCEL_LSB_PER_G = 8192.0
    const val GYRO_LSB_PER_DPS = 65.536
    const val G_MS2 = 9.80665
    /** Current firmware rate (fw 1.1+). Old logs carry their own rate in the header. */
    const val SAMPLE_HZ = 25
    const val SAMPLE_PERIOD_MS = 20
}

/** Malformed bytes from a pod (record, status, header or segment file). */
class FrameException(message: String) : Exception(message)

internal const val U32_MASK = 0xFFFFFFFFL
