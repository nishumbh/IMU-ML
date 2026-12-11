package com.kneepod.protocol

import kotlin.math.PI
import kotlin.math.atan2

/**
 * Per-pod still-pose calibration, raw counts. Convention (firmware README "Calibration"):
 * corrected = raw - value; accel offset for ax ay az, gyro bias for gx gy gz.
 * Order of operations for log rows: unround (ChunkCodec.counts) first, then [apply], then
 * convert to SI with [Si]. Never subtract offsets from shifted values.
 */
data class Calibration(val version: Int, val accelOffset: List<Int>, val gyroBias: List<Int>) {
    init {
        require(accelOffset.size == 3 && gyroBias.size == 3)
    }

    /** Applies to 6 raw counts (ax ay az gx gy gz); returns corrected counts (not clamped). */
    fun apply(raw: IntArray, from: Int = 0): IntArray = IntArray(6) { c ->
        raw[from + c] - if (c < 3) accelOffset[c] else gyroBias[c - 3]
    }

    val isNone get() = version == 0

    companion object {
        val NONE = Calibration(0, listOf(0, 0, 0), listOf(0, 0, 0))

        fun fromCal(cal: PodRecord.Cal) = Calibration(cal.calibVersion, cal.accelOffset, cal.gyroBias)
    }
}

/** Counts -> SI, same maths as pod_accel_to_ms2 / pod_gyro_to_rads. */
object Si {
    fun accelMs2(counts: Number, lsbPerG: Double = ImuScale.ACCEL_LSB_PER_G): Double =
        counts.toDouble() / lsbPerG * ImuScale.G_MS2

    fun gyroRads(counts: Number, lsbPerDps: Double = ImuScale.GYRO_LSB_PER_DPS): Double =
        counts.toDouble() / lsbPerDps * PI / 180.0

    /** 6 counts (ax ay az gx gy gz) -> m/s^2 and rad/s. */
    fun toSi(counts: IntArray, from: Int = 0): DoubleArray = DoubleArray(6) { c ->
        if (c < 3) accelMs2(counts[from + c]) else gyroRads(counts[from + c])
    }
}

/**
 * Complementary tilt filter, a port of pod_tilt_update: tilt = atan2(-ax, az) in degrees and the
 * gyro rate about +Y is its derivative. Knee flexion = thigh tilt - shank tilt (pod_core.h).
 * TODO(hardware): confirm the pod mounting axes match this convention on the real straps.
 */
class TiltFilter(private val alpha: Double = 0.98, private val maxGapS: Double = 0.5) {
    private var angle = 0.0
    private var prevT = 0.0
    private var hasPrev = false

    fun update(axMs2: Double, azMs2: Double, gyRads: Double, tS: Double): Double {
        val accelDeg = atan2(-axMs2, azMs2) * 180.0 / PI
        val dt = tS - prevT
        angle = if (!hasPrev || dt <= 0.0 || dt > maxGapS) {
            accelDeg
        } else {
            alpha * (angle + gyRads * 180.0 / PI * dt) + (1 - alpha) * accelDeg
        }
        prevT = tS
        hasPrev = true
        return angle
    }

    fun reset() {
        hasPrev = false
    }
}

/** Knee flexion from 12 raw channels (thigh 6, shank 6), with per-pod calibration. */
class KneeAngleEstimator(
    var thighCal: Calibration = Calibration.NONE,
    var shankCal: Calibration = Calibration.NONE,
) {
    private val thigh = TiltFilter()
    private val shank = TiltFilter()
    var zeroDeg = 0.0

    /** Latest segment tilts in degrees (filter output), for live displays. Null until seen. */
    var thighDeg: Double? = null
        private set
    var shankDeg: Double? = null
        private set

    /** Raw (un-zeroed) flexion in degrees for one ROW, or null when the shank half is missing. */
    fun rawFlexion(raw12: IntArray, flags: Int, tMs: Long): Double? {
        val t = tMs / 1000.0
        val th = Si.toSi(thighCal.apply(raw12, 0))
        val th0 = thigh.update(th[0], th[2], th[4], t)
        thighDeg = th0
        if (flags and RowFlags.LINK_LOSS != 0) return null
        val sh = Si.toSi(shankCal.apply(raw12, 6))
        val sh0 = shank.update(sh[0], sh[2], sh[4], t)
        shankDeg = sh0
        return th0 - sh0
    }

    fun flexion(raw12: IntArray, flags: Int, tMs: Long): Double? = rawFlexion(raw12, flags, tMs)?.minus(zeroDeg)

    fun reset() {
        thigh.reset()
        shank.reset()
        thighDeg = null
        shankDeg = null
    }
}

/**
 * What a knee can actually do. Readings in [MIN_PLAUSIBLE, MAX_PLAUSIBLE] are real; a little
 * below 0 is the zero being slightly off and shows as 0 (never a negative angle). Outside the
 * plausible range it is not a knee angle (a pod loose, flipped or off the leg): never shown as
 * a number, never counted, and the app warns instead.
 */
object KneeRange {
    const val MIN_PLAUSIBLE = -10.0
    const val MAX_PLAUSIBLE = 160.0

    fun isPlausible(deg: Double): Boolean = deg in MIN_PLAUSIBLE..MAX_PLAUSIBLE

    /** The angle to show and count: clamped to 0..MAX_PLAUSIBLE, or null when implausible. */
    fun shown(deg: Double?): Double? = deg?.takeIf(::isPlausible)?.coerceIn(0.0, MAX_PLAUSIBLE)
}
