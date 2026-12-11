package com.kneepod.protocol

// ---- live stream (STREAM pulls) ------------------------------------------------------

/** One entry of an assembled live pull: a row, a gap or an exercise event (ble_share.assemble). */
sealed class StreamEntry {
    data class RowEntry(val row: PodRecord.Row) : StreamEntry()
    data class GapEntry(val first: Long, val count: Long, val reason: GapReason) : StreamEntry()
    data class EventEntry(val seq: Long, val exercise: Int) : StreamEntry()
}

data class StreamSummary(
    val rows: Int,
    val events: Int,
    val duplicates: Int,
    /** Resume point for the next STREAM. */
    val nextSeq: Long,
    val missing: Map<GapReason, Long>,
    /** No END record: the pull may be incomplete. */
    val truncated: Boolean,
)

/**
 * Turns the records of one STREAM pull into entries with every missing seq made explicit.
 * Pod GAP records pass through; any other seq jump becomes a NOT_RECEIVED gap. Duplicate or
 * out-of-order rows are dropped and counted. Port of ble_share.assemble.
 */
fun assembleStream(records: List<PodRecord>, startSeq: Long): Pair<List<StreamEntry>, StreamSummary> {
    val out = ArrayList<StreamEntry>()
    val missing = LinkedHashMap<GapReason, Long>()
    var expected = startSeq
    var rows = 0
    var events = 0
    var duplicates = 0
    var endNext: Long? = null

    fun addGap(first: Long, count: Long, reason: GapReason) {
        if (count <= 0) return
        out += StreamEntry.GapEntry(first, count, reason)
        missing[reason] = (missing[reason] ?: 0L) + count
    }

    for (rec in records) {
        when (rec) {
            is PodRecord.Row -> {
                if (rec.seq < expected) {
                    duplicates++
                    continue
                }
                if (rec.seq > expected) addGap(expected, rec.seq - expected, GapReason.NOT_RECEIVED)
                out += StreamEntry.RowEntry(rec)
                rows++
                expected = rec.seq + 1
            }
            is PodRecord.Gap -> {
                var first = rec.first
                var count = rec.count
                if (first < expected) { // overlaps what we already have: keep the new tail only
                    val skip = expected - first
                    if (skip >= count) {
                        duplicates++
                        continue
                    }
                    first = expected
                    count -= skip
                }
                if (first > expected) addGap(expected, first - expected, GapReason.NOT_RECEIVED)
                addGap(first, count, GapReason.fromPod(rec.reason))
                expected = first + count
            }
            is PodRecord.Event -> {
                out += StreamEntry.EventEntry(rec.seq, rec.exercise)
                events++
            }
            is PodRecord.End -> endNext = rec.next
            else -> Unit // RANGE is informational
        }
    }
    val end = endNext
    val next: Long
    val truncated: Boolean
    if (end != null) {
        if (end > expected) addGap(expected, end - expected, GapReason.NOT_RECEIVED)
        next = end
        truncated = false
    } else {
        next = expected
        truncated = true
    }
    return out to StreamSummary(rows, events, duplicates, next, missing, truncated)
}

// ---- synced sessions: merge thigh and shank by session + seq ----------------------------

/** One seq of a merged session. A side is null when that pod has no row for the seq. */
class MergedRow(
    val seq: Long,
    val tMs: Long,
    val thighFlags: Int?,
    val thighRaw: IntArray?,
    val thighCal: Calibration?,
    val shankFlags: Int?,
    val shankRaw: IntArray?,
    val shankCal: Calibration?,
) {
    val flags: Int get() = (thighFlags ?: 0) or (shankFlags ?: 0)
    val complete: Boolean get() = thighRaw != null && shankRaw != null
}

/** A run of seqs that neither pod has. */
data class SeqGap(val first: Long, val count: Long)

data class SessionSummary(
    val sessionCounter: Long,
    val firstSeq: Long,
    val lastSeq: Long,
    val rows: Int,
    val completeRows: Int,
    val thighOnlyRows: Int,
    val shankOnlyRows: Int,
    val gapCount: Int,
    val gapSeqs: Long,
    val duplicates: Int,
    val thighSegments: Int,
    val shankSegments: Int,
    val exercises: Set<Int>,
    val markSeqs: List<Long>,
    val startUnixMs: Long?,
    /** Sample rate from the segment headers (50 before fw 1.1, 25 from 1.1). */
    val sampleHz: Int = ImuScale.SAMPLE_HZ,
) {
    /** Span covered, first to last seq inclusive, at this session's own rate. */
    val durationS: Double get() = if (rows == 0) 0.0 else (lastSeq - firstSeq + 1) / sampleHz.toDouble()
}

class MergedSession(
    val sessionCounter: Long,
    val rows: List<MergedRow>,
    val gaps: List<SeqGap>,
    val summary: SessionSummary,
    /** Header with a TIME anchor (thigh preferred), to convert t_ms to unix time. */
    val anchor: SegmentHeader?,
) {
    fun unixMillisAt(tMs: Long): Long? = anchor?.unixMillisAt(tMs)
}

object SessionMerger {
    /**
     * Groups decoded segments by session counter and merges thigh and shank rows by seq.
     * Within one pod a seq seen twice keeps the first row (counted as a duplicate). Seqs between
     * the first and last row that neither pod has become [SeqGap]s. The shank logs the thigh's
     * seq and t_ms, so t_ms comes from whichever side has the row (thigh first).
     */
    fun merge(segments: List<SegmentFile>): List<MergedSession> =
        segments.groupBy { it.header.sessionCounter }.toSortedMap().map { (counter, segs) -> mergeOne(counter, segs) }

    private class Side(val row: ChunkCodec.Row, val cal: Calibration)

    private fun mergeOne(counter: Long, segs: List<SegmentFile>): MergedSession {
        val thigh = HashMap<Long, Side>()
        val shank = HashMap<Long, Side>()
        var duplicates = 0
        val exercises = HashSet<Int>()
        val ordered = segs.sortedWith(compareBy({ it.header.role?.code ?: 9 }, { it.header.segment }))
        for (seg in ordered) {
            val map = when (seg.header.role) {
                Role.THIGH -> thigh
                Role.SHANK -> shank
                null -> continue
            }
            if (seg.header.exercise != Exercise.UNKNOWN_CODE) exercises += seg.header.exercise
            val cal = seg.header.calibration
            for (r in seg.rows) {
                if (map.containsKey(r.seq)) duplicates++ else map[r.seq] = Side(r, cal)
            }
        }
        val seqs = (thigh.keys + shank.keys).sorted()
        val rows = ArrayList<MergedRow>(seqs.size)
        val gaps = ArrayList<SeqGap>()
        var complete = 0
        var thighOnly = 0
        var shankOnly = 0
        val marks = ArrayList<Long>()
        var prev: Long? = null
        for (s in seqs) {
            if (prev != null && s > prev + 1) gaps += SeqGap(prev + 1, s - prev - 1)
            prev = s
            val t = thigh[s]
            val k = shank[s]
            when {
                t != null && k != null -> complete++
                t != null -> thighOnly++
                else -> shankOnly++
            }
            val row = MergedRow(
                seq = s,
                tMs = (t ?: k)!!.row.tMs,
                thighFlags = t?.row?.flags, thighRaw = t?.row?.raw, thighCal = t?.cal,
                shankFlags = k?.row?.flags, shankRaw = k?.row?.raw, shankCal = k?.cal,
            )
            if (row.flags and (RowFlags.MARK_ZERO or RowFlags.MARK_MARKER) != 0) marks += s
            rows += row
        }
        val anchor = ordered.firstOrNull { it.header.role == Role.THIGH && it.header.hasTimeAnchor }?.header
            ?: ordered.firstOrNull { it.header.hasTimeAnchor }?.header
        val summary = SessionSummary(
            sessionCounter = counter,
            firstSeq = seqs.firstOrNull() ?: 0,
            lastSeq = seqs.lastOrNull() ?: 0,
            rows = rows.size,
            completeRows = complete,
            thighOnlyRows = thighOnly,
            shankOnlyRows = shankOnly,
            gapCount = gaps.size,
            gapSeqs = gaps.sumOf { it.count },
            duplicates = duplicates,
            thighSegments = segs.count { it.header.role == Role.THIGH },
            shankSegments = segs.count { it.header.role == Role.SHANK },
            exercises = exercises,
            markSeqs = marks,
            startUnixMs = rows.firstOrNull()?.let { anchor?.unixMillisAt(it.tMs) },
            sampleHz = segs.firstNotNullOfOrNull { it.header.sampleHz.takeIf { hz -> hz in 1..1000 } } ?: ImuScale.SAMPLE_HZ,
        )
        return MergedSession(counter, rows, gaps, summary, anchor)
    }
}

/** CSV export of a merged session. Gap runs are written as "gap" lines (like ble_share's CSV). */
object SessionCsv {
    private val AXES = listOf("ax", "ay", "az", "gx", "gy", "gz")

    enum class Units { RAW_COUNTS, SI_CALIBRATED }

    fun header(units: Units): String {
        val suffix = if (units == Units.SI_CALIBRATED) listOf("_ms2", "_ms2", "_ms2", "_rads", "_rads", "_rads") else List(6) { "" }
        val t = AXES.mapIndexed { i, a -> "t_$a${suffix[i]}" }
        val s = AXES.mapIndexed { i, a -> "s_$a${suffix[i]}" }
        return (listOf("record", "session", "seq", "t_ms", "unix_ms", "thigh_flags", "shank_flags") + t + s +
            listOf("gap_count")).joinToString(",")
    }

    fun write(session: MergedSession, out: Appendable, units: Units = Units.SI_CALIBRATED) {
        out.append(header(units)).append('\n')
        val gapsByStart = session.gaps.associateBy { it.first - 1 } // emitted after the row before the gap
        for (r in session.rows) {
            out.append("row,").append(session.sessionCounter.toString()).append(',')
                .append(r.seq.toString()).append(',').append(r.tMs.toString()).append(',')
                .append(session.unixMillisAt(r.tMs)?.toString() ?: "").append(',')
                .append(r.thighFlags?.toString() ?: "").append(',')
                .append(r.shankFlags?.toString() ?: "")
            appendSide(out, r.thighRaw, r.thighCal, units)
            appendSide(out, r.shankRaw, r.shankCal, units)
            out.append(",\n")
            gapsByStart[r.seq]?.let { g ->
                out.append("gap,").append(session.sessionCounter.toString()).append(',')
                    .append(g.first.toString()).append(",,,,").append(",".repeat(12)).append(',')
                    .append(g.count.toString()).append('\n')
            }
        }
    }

    private fun appendSide(out: Appendable, raw: IntArray?, cal: Calibration?, units: Units) {
        if (raw == null) {
            out.append(",".repeat(6))
            return
        }
        when (units) {
            Units.RAW_COUNTS -> for (v in raw) out.append(',').append(v.toString())
            Units.SI_CALIBRATED -> {
                val si = Si.toSi((cal ?: Calibration.NONE).apply(raw))
                for (v in si) out.append(',').append("%.5f".format(java.util.Locale.ROOT, v))
            }
        }
    }
}
