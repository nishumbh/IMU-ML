package com.kneepod.protocol

import org.junit.jupiter.api.Assertions.assertArrayEquals
import org.junit.jupiter.api.Assertions.assertEquals
import org.junit.jupiter.api.Assertions.assertFalse
import org.junit.jupiter.api.Assertions.assertNull
import org.junit.jupiter.api.Assertions.assertTrue
import org.junit.jupiter.api.Test
import org.junit.jupiter.api.assertThrows
import kotlin.math.abs

/** Segment files, READ reassembly, live gap detection and the thigh/shank merge. */
class SegmentAndMergeTest {
    private val thigh = Vectors.resource("seg_thigh.kpl")
    private val shank = Vectors.resource("seg_shank.kpl")

    @Test
    fun headerVectorMatchesC() {
        val h = SegmentHeader.parse(Vectors.pod("V_SEG_HEADER"))
        assertEquals(Role.SHANK, h.role)
        assertEquals(42L, h.sessionCounter)
        assertEquals(3, h.segment)
        assertEquals(1000L, h.firstSeq)
        assertEquals(20000L, h.firstTMs)
        assertEquals(50, h.sampleHz)
        assertEquals(6, h.nCh)
        assertEquals(3, h.accelShift)
        assertEquals(1, h.gyroShift)
        assertEquals(Exercise.SQUAT.code, h.exercise)
        assertEquals(8192.0f, h.accelLsbPerG)
        assertTrue(abs(h.gyroLsbPerDps - 65.536f) < 1e-5)
        assertEquals(1, h.calibVersion)
        assertEquals(listOf(1, -2, 3, 0, 0, -32768), h.calibOffset)
        assertEquals(listOf(5, -6, 0), h.gyroBias)
        assertEquals(1765000000L, h.timeUnixS)
        assertEquals(500, h.timeUnixMs)
        assertEquals(20000L, h.timeTMs)
    }

    @Test
    fun headerErrors() {
        val v = Vectors.pod("V_SEG_HEADER")
        assertThrows<FrameException> { SegmentHeader.parse(v.copyOf(79)) }
        val crc = v.copyOf().also { it[20] = (it[20].toInt() xor 1).toByte() }
        assertTrue(assertThrows<FrameException> { SegmentHeader.parse(crc) }.message!!.contains("CRC"))
        val magic = v.copyOf().also { it[0] = 'X'.code.toByte() }
        assertTrue(assertThrows<FrameException> { SegmentHeader.parse(magic) }.message!!.contains("magic"))
    }

    @Test
    fun segmentFilesDecodeLikePython() {
        for ((name, data) in listOf("seg_thigh" to thigh, "seg_shank" to shank)) {
            val seg = SegmentFile.parse(data)
            assertEquals(Vectors.expectedRows(name), seg.rows, name)
        }
        val t = SegmentFile.parse(thigh)
        assertEquals(Role.THIGH, t.header.role)
        assertEquals(9L, t.header.sessionCounter)
        assertEquals(Calibration(2, listOf(-192, 3, -1), listOf(-40, 25, 7)), t.header.calibration)
        assertEquals(0x08, t.rows[60].flags)
        assertEquals(0x10, t.rows[70].flags)
    }

    @Test
    fun tornOrCorruptFramesRefused() {
        assertTrue(assertThrows<FrameException> { SegmentFile.parse(thigh.copyOf(thigh.size - 5)) }.message!!.contains("torn"))
        assertTrue(assertThrows<FrameException> { SegmentFile.parse(thigh + byteArrayOf(1)) }.message!!.contains("torn"))
        val bad = thigh.copyOf().also { it[80 + 2 + 20] = (it[80 + 2 + 20].toInt() xor 0x40).toByte() }
        assertTrue(assertThrows<FrameException> { SegmentFile.parse(bad) }.message!!.contains("CRC"))
        assertTrue(SegmentFile.parse(thigh.copyOf(80)).rows.isEmpty())
    }

    @Test
    fun namesAndPlan() {
        assertEquals("0000002a_0003", SegmentFile.basename(42, 3))
        val segs = listOf(PodRecord.Seg(9, 1, 0, 0, 0, false), PodRecord.Seg(8, 4, 0, 0, 0, false), PodRecord.Seg(9, 0, 0, 0, 0, true))
        assertEquals(listOf(8L to 4, 9L to 1), segmentsToSync(segs).map { it.session to it.segment })
    }

    // ---- SegmentReader (ble_share.SegmentReader) ----

    private fun segdata(data: ByteArray, start: Int = 0) =
        (start until data.size step 200).map { PodRecord.SegData(it.toLong(), data.copyOfRange(it, minOf(data.size, it + 200))) }

    private val segEnd get() = PodRecord.SegEnd(9, 0, thigh.size.toLong(), crc32(thigh))

    @Test
    fun fullRead() {
        val r = SegmentReader(9, 0)
        for (rec in segdata(thigh)) assertEquals(SegmentReader.State.READING, r.feed(rec))
        assertEquals(SegmentReader.State.READING, r.feed(PodRecord.SegEnd(9, 1, 0, 0)))
        assertEquals(SegmentReader.State.DONE, r.feed(segEnd))
        assertArrayEquals(thigh, r.data())
    }

    @Test
    fun resumeFromPartial() {
        val r = SegmentReader(9, 0, thigh.copyOf(333))
        for (rec in segdata(thigh, 333)) r.feed(rec)
        assertEquals(SegmentReader.State.DONE, r.feed(segEnd))
        assertArrayEquals(thigh, r.data())
    }

    @Test
    fun offsetJumpSizeAndCrc() {
        val recs = segdata(thigh)
        SegmentReader(9, 0).apply {
            feed(recs[0])
            assertEquals(SegmentReader.State.BAD, feed(recs[2]))
        }
        SegmentReader(9, 0).apply {
            recs.dropLast(1).forEach { feed(it) }
            assertEquals(SegmentReader.State.BAD, feed(segEnd))
            assertTrue(message.contains("size"))
        }
        SegmentReader(9, 0).apply {
            recs.forEach { feed(it) }
            assertEquals(SegmentReader.State.BAD, feed(segEnd.copy(crc = segEnd.crc xor 1)))
        }
        SegmentReader(9, 0).apply {
            assertEquals(SegmentReader.State.ERROR, feed(PodRecord.Error(Opcode.READ, 2, 9, 0)))
            assertEquals("not_sealed", message)
        }
    }

    // ---- live gap detection (ble_share.assemble) ----

    private fun row(seq: Long) = PodRecord.Row(seq, seq * 20, 0, IntArray(12))

    @Test
    fun cleanStreamHasNoGaps() {
        val (entries, s) = assembleStream((0L until 5).map { row(it) } + PodRecord.End(5), 0)
        assertEquals(5, entries.size)
        assertTrue(s.missing.isEmpty())
        assertEquals(5L, s.nextSeq)
        assertFalse(s.truncated)
    }

    @Test
    fun podGapAndSilentJump() {
        val (e1, s1) = assembleStream(listOf(row(0), row(1), row(2), PodRecord.Gap(3, 4, 0), row(7), PodRecord.End(8)), 0)
        assertEquals(listOf(StreamEntry.GapEntry(3, 4, GapReason.AGED_OUT)), e1.filterIsInstance<StreamEntry.GapEntry>())
        assertEquals(mapOf(GapReason.AGED_OUT to 4L), s1.missing)
        assertEquals(4, s1.rows)
        val (e2, _) = assembleStream(listOf(row(0), row(1), row(4), PodRecord.End(5)), 0)
        assertEquals(listOf(StreamEntry.GapEntry(2, 2, GapReason.NOT_RECEIVED)), e2.filterIsInstance<StreamEntry.GapEntry>())
        val (e3, _) = assembleStream(listOf(row(12), row(13), PodRecord.End(14)), 10)
        assertEquals(StreamEntry.GapEntry(10, 2, GapReason.NOT_RECEIVED), e3[0])
    }

    @Test
    fun duplicatesOverlapsAndResume() {
        val (e, s) = assembleStream(listOf(row(0), row(1), row(1), row(2), PodRecord.End(3)), 0)
        assertEquals(3, e.size)
        assertEquals(1, s.duplicates)
        val (e2, s2) = assembleStream(listOf(row(0), row(1), PodRecord.Gap(0, 4, 0), PodRecord.End(4)), 0)
        assertEquals(listOf(StreamEntry.GapEntry(2, 2, GapReason.AGED_OUT)), e2.filterIsInstance<StreamEntry.GapEntry>())
        assertEquals(0, s2.duplicates)
        assertEquals(4L, assembleStream(listOf(row(3), PodRecord.End(4)), 3).second.nextSeq)
        val t = assembleStream(listOf(row(3)), 3).second
        assertTrue(t.truncated)
        assertEquals(4L, t.nextSeq)
        assertEquals(50L, assembleStream(listOf(PodRecord.End(50)), 100).second.nextSeq)
    }

    // ---- merge ----

    @Test
    fun mergeThighAndShankBySessionAndSeq() {
        val sessions = SessionMerger.merge(listOf(SegmentFile.parse(shank), SegmentFile.parse(thigh)))
        assertEquals(1, sessions.size)
        val m = sessions[0]
        val s = m.summary
        assertEquals(9L, s.sessionCounter)
        assertEquals(120, s.rows)
        assertEquals(115, s.completeRows)
        assertEquals(5, s.thighOnlyRows)
        assertEquals(0, s.shankOnlyRows)
        assertEquals(0, s.gapCount)
        assertEquals(100L, s.firstSeq)
        assertEquals(219L, s.lastSeq)
        assertEquals(2.4, s.durationS, 1e-9)
        assertEquals(setOf(Exercise.SQUAT.code), s.exercises)
        assertEquals(listOf(170L), s.markSeqs)
        val r130 = m.rows.first { it.seq == 130L }
        assertNull(r130.shankRaw)
        assertFalse(r130.complete)
        // Anchor from the thigh header: unix 1765000000.500 at t_ms 2000.
        assertEquals(1765000000500L, s.startUnixMs)
        assertEquals(1765000000520L, m.unixMillisAt(2020))
    }

    @Test
    fun mergeMarksGapsWhenNeitherPodHasTheSeq() {
        val t = SegmentFile.parse(thigh)
        val holes = SegmentFile(t.header, t.rows.filterNot { it.seq in 150L..159L })
        val m = SessionMerger.merge(listOf(holes, SegmentFile.parse(shank).let { sh ->
            SegmentFile(sh.header, sh.rows.filterNot { it.seq in 150L..159L })
        }))[0]
        assertEquals(listOf(SeqGap(150, 10)), m.gaps)
        assertEquals(10L, m.summary.gapSeqs)
        val csv = StringBuilder().also { SessionCsv.write(m, it, SessionCsv.Units.RAW_COUNTS) }.toString().lines()
        val header = csv[0].split(',')
        assertEquals(20, header.size)
        val gapLine = csv.first { it.startsWith("gap,") }.split(',')
        assertEquals(20, gapLine.size)
        assertEquals("150", gapLine[2])
        assertEquals("10", gapLine.last())
        csv.filter { it.startsWith("row,") }.forEach { assertEquals(20, it.split(',').size) }
    }

    @Test
    fun duplicateSeqKeepsFirstRow() {
        val t = SegmentFile.parse(thigh)
        val m = SessionMerger.merge(listOf(t, t))[0]
        assertEquals(120, m.summary.rows)
        assertEquals(120, m.summary.duplicates)
    }

    // ---- units and calibration ----

    @Test
    fun countsToSiAndCalibration() {
        assertEquals(9.80665, Si.accelMs2(8192), 1e-12)
        assertEquals(Math.toRadians(1.0), Si.gyroRads(65.536), 1e-12)
        val cal = Calibration(2, listOf(-192, 3, -1), listOf(-40, 25, 7))
        assertArrayEquals(intArrayOf(192, -3, 8193, 40, -25, -7), cal.apply(intArrayOf(0, 0, 8192, 0, 0, 0)))
        val twelve = IntArray(12).also { it[6 + 2] = 100 }
        assertEquals(100 - (-1), cal.apply(twelve, 6)[2])
    }

    @Test
    fun tiltFilterStartsFromAccelerometer() {
        val f = TiltFilter()
        assertEquals(0.0, f.update(0.0, 9.80665, 0.0, 0.0), 1e-9)
        assertEquals(-90.0, TiltFilter().update(9.80665, 0.0, 0.0, 0.0), 1e-9)
    }
}
