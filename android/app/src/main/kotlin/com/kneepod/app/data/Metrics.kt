package com.kneepod.app.data

import com.kneepod.app.ui.charts.Target
import com.kneepod.protocol.Calibration
import com.kneepod.protocol.Exercise
import com.kneepod.protocol.KneeAngleEstimator
import com.kneepod.protocol.MergedSession
import com.kneepod.protocol.RowFlags
import com.kneepod.protocol.SessionSummary

/** The patient-facing exercises, mapped onto the firmware's exercise codes. */
enum class Move(
    val exercise: Exercise,
    val title: String,
    val subtitle: String,
    val aim: String,
    /** Target band shown on the dial and charts; null = no fixed target (walking). */
    val target: Target?,
) {
    BENDS(Exercise.SQUAT, "Knee bends", "Slow, controlled bends", "Aim: bend to about 70–90°", Target(70f, 90f)),
    STRAIGHTEN(Exercise.EXTENSION, "Straightening", "Gently straighten your leg", "Aim: get close to 0°", Target(0f, 10f)),
    WALK(Exercise.GAIT, "Walking", "A short, easy walk", "Just walk at your own pace", null);

    companion object {
        fun of(code: Int?): Move? = entries.firstOrNull { it.exercise.code == code }
    }
}

/**
 * Counts reps from the knee angle with hysteresis, so jitter around a threshold is one rep.
 * Bends: past [Target.low] and back under 40 % of it. Straightening: under high+5° after being
 * above 35°. Walking: steps, above 40° then under 15°.
 */
class RepCounter(private val move: Move?) {
    var reps = 0
        private set
    private var armed = false

    fun reset() { reps = 0; armed = false }

    fun update(angle: Double) {
        when (move) {
            Move.BENDS -> {
                val t = move.target!!
                if (!armed && angle >= t.low) armed = true
                else if (armed && angle <= t.low * 0.4) { armed = false; reps++ }
            }
            Move.STRAIGHTEN -> {
                if (!armed && angle >= 35.0) armed = true
                else if (armed && angle <= move.target!!.high + 5.0) { armed = false; reps++ }
            }
            Move.WALK, null -> {
                if (!armed && angle >= 40.0) armed = true
                else if (armed && angle <= 15.0) { armed = false; reps++ }
            }
        }
    }
}

/** What a synced session means to the patient: computed once from the merged rows. */
data class SessionMetrics(
    val session: Long,
    val summary: SessionSummary,
    val move: Move?,
    val durationS: Double,
    val bestBend: Float?,
    val straightest: Float?,
    val reps: Int,
    val inRangePct: Int?,
    /** Knee angle at about 5 Hz for charts; null where data is missing. */
    val trace: List<Float?>,
    /** Whether a "stand tall" zero was marked in the session (else the zero is estimated). */
    val zeroMarked: Boolean,
    /** Share of readings a knee cannot produce (KneeRange): a loose or flipped pod. */
    val oddReadingsPct: Int = 0,
)

object Metrics {
    private val cache = HashMap<Pair<Long, Int>, SessionMetrics>()

    fun of(m: MergedSession): SessionMetrics = synchronized(cache) {
        cache.getOrPut(m.sessionCounter to m.rows.size) { compute(m) }
    }

    private fun compute(m: MergedSession): SessionMetrics {
        val est = KneeAngleEstimator()
        val angles = ArrayList<Double?>(m.rows.size)
        var zeroStart = -1
        var prevSeq: Long? = null
        for (r in m.rows) {
            if (prevSeq != null && r.seq > prevSeq + 1) est.reset()
            prevSeq = r.seq
            val t = r.thighRaw
            val s = r.shankRaw
            if (t == null || s == null) { angles += null; continue }
            est.thighCal = r.thighCal ?: Calibration.NONE
            est.shankCal = r.shankCal ?: Calibration.NONE
            angles += est.rawFlexion(t + s, r.flags, r.tMs)
            if (zeroStart < 0 && r.flags and RowFlags.MARK_ZERO != 0) zeroStart = angles.size - 1
        }
        val valid = angles.filterNotNull()
        val zero = if (zeroStart >= 0) {
            // One second of rows at this session's rate (50 rows at 50 Hz, 25 at 25 Hz).
            angles.subList(zeroStart, minOf(angles.size, zeroStart + m.summary.sampleHz)).filterNotNull().average().takeIf { !it.isNaN() }
        } else null
        // No marked zero: assume the straightest moments (2nd percentile) were a straight leg.
        val z = zero ?: percentile(valid, 0.02) ?: 0.0
        val zeroedRaw = angles.map { it?.minus(z) }
        // Never negative, never impossible (KneeRange): impossible readings are dropped and counted.
        val zeroed = zeroedRaw.map { com.kneepod.protocol.KneeRange.shown(it) }
        val odd = zeroedRaw.count { it != null && !com.kneepod.protocol.KneeRange.isPlausible(it) }
        val zv = zeroed.filterNotNull()
        val move = m.summary.exercises.firstNotNullOfOrNull { Move.of(it) }
        val reps = RepCounter(move).also { rc -> zv.forEach(rc::update) }.reps
        val target = move?.target
        val inRange = if (target != null && zv.isNotEmpty() && move == Move.BENDS) {
            // Share of time spent in the band, among the time spent bending past half the target.
            val bending = zv.filter { it >= target.low * 0.5 }
            if (bending.isEmpty()) null else (100 * bending.count { it >= target.low && it <= target.high } / bending.size)
        } else null
        val trace = zeroed.chunked(maxOf(1, m.summary.sampleHz / 5)).map { c -> c.filterNotNull().takeIf { it.isNotEmpty() }?.average()?.toFloat() }
        return SessionMetrics(
            session = m.sessionCounter, summary = m.summary, move = move, durationS = m.summary.durationS,
            bestBend = percentile(zv, 0.98)?.toFloat(), straightest = percentile(zv, 0.02)?.toFloat()?.coerceAtLeast(0f),
            reps = reps, inRangePct = inRange, trace = trace, zeroMarked = zero != null,
            oddReadingsPct = if (zeroedRaw.any { it != null }) 100 * odd / zeroedRaw.count { it != null } else 0,
        )
    }

    private fun percentile(v: List<Double>, q: Double): Double? {
        if (v.isEmpty()) return null
        val s = v.sorted()
        return s[((s.size - 1) * q).toInt()]
    }
}
