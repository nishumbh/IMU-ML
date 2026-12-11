package com.kneepod.protocol

import org.junit.jupiter.api.Assertions.assertArrayEquals
import org.junit.jupiter.api.Assertions.assertEquals
import org.junit.jupiter.api.Assertions.assertFalse
import org.junit.jupiter.api.Assertions.assertNull
import org.junit.jupiter.api.Assertions.assertTrue
import org.junit.jupiter.api.Test
import org.junit.jupiter.api.assertThrows

/** Records, status and commands: ports of test_ble_share.py, test_log_sync.py, test_ble_setup.py. */
class RecordsTest {
    private fun row(seq: Long, raw0: Int = 0): ByteArray =
        LeWriter().u8(RecordType.ROW).u8(33).u32(seq).u32(seq * 20).u8(0).u16(raw0 and 0xFFFF)
            .bytes(ByteArray(22)).toByteArray()

    private fun gap(first: Long, count: Long, reason: Int) =
        LeWriter().u8(RecordType.GAP).u8(9).u32(first).u32(count).u8(reason).toByteArray()

    private fun end(next: Long) = LeWriter().u8(RecordType.END).u8(4).u32(next).toByteArray()
    private fun event(seq: Long, code: Int) = LeWriter().u8(RecordType.EVENT).u8(5).u32(seq).u8(code).toByteArray()

    @Test
    fun rowMatchesFirmwareVector() {
        val rec = RecordReassembler.parseAll(Vectors.pod("V_BLE_ROW")).single() as PodRecord.Row
        assertEquals(0x01020304L, rec.seq)
        assertEquals(10L, rec.tMs)
        assertEquals(0x02, rec.flags)
        assertEquals(0x1234, rec.raw[0])
        assertEquals(-2, rec.raw[1])
        assertEquals(-32768, rec.raw[11])
        assertEquals(12, rec.raw.size)
    }

    @Test
    fun fragmentsOfAnySizeGiveTheSameRecords() {
        val blob = row(1) + gap(2, 3, 0) + event(5, 2) + Vectors.pod("V_BLE_ROW") + end(9)
        val whole = RecordReassembler.parseAll(blob)
        for (size in listOf(1, 2, 3, 7, 20, 23, 244)) {
            val r = RecordReassembler()
            val got = ArrayList<PodRecord>()
            var i = 0
            while (i < blob.size) {
                got += r.feed(blob.copyOfRange(i, minOf(blob.size, i + size)))
                i += size
            }
            assertEquals(whole, got, "fragment $size")
            assertEquals(0, r.pendingBytes)
        }
    }

    @Test
    fun badFramesAreRefused() {
        assertThrows<FrameException> { RecordReassembler.parseAll(byteArrayOf(RecordType.ROW.toByte(), 32) + ByteArray(32)) }
        assertThrows<FrameException> { RecordReassembler.parseAll(byteArrayOf(0x7F, 0)) }
        assertThrows<FrameException> { RecordReassembler.parseAll(row(1) + byteArrayOf(1)) }
    }

    @Test
    fun incompleteRecordWaitsForMoreBytes() {
        val v = Vectors.pod("V_BLE_ROW")
        val r = RecordReassembler()
        assertTrue(r.feed(v.copyOfRange(0, 10)).isEmpty())
        assertEquals(10, r.pendingBytes)
        assertEquals(1, r.feed(v.copyOfRange(10, v.size)).size)
    }

    @Test
    fun storageRecordsMatchC() {
        val recs = RecordReassembler.parseAll(
            Vectors.pod("V_REC_SEG") + Vectors.pod("V_REC_SEGDATA") + Vectors.pod("V_REC_SEGEND") +
                Vectors.pod("V_REC_ERROR") + Vectors.pod("V_REC_LISTEND") + Vectors.pod("V_REC_OK"),
        )
        assertEquals(PodRecord.Seg(42, 3, 32768, 1000, 1999, true), recs[0])
        val data = recs[1] as PodRecord.SegData
        assertEquals(80L, data.offset)
        assertArrayEquals(byteArrayOf(0xAA.toByte(), 0xBB.toByte(), 0xCC.toByte()), data.data)
        assertEquals(PodRecord.SegEnd(42, 3, 32768, 0x12345678), recs[2])
        val err = recs[3] as PodRecord.Error
        assertEquals(Opcode.DELETE, err.opcode)
        assertEquals("not_acked", err.reason)
        assertEquals(42L, err.session)
        assertEquals(3, err.segment)
        assertEquals(PodRecord.ListEnd(5), recs[4])
        assertEquals(PodRecord.Ok(Opcode.ACK, 42, 3), recs[5])
    }

    @Test
    fun recordLengthsAreChecked() {
        val table = listOf(RecordType.SEG to 18, RecordType.SEGEND to 13, RecordType.ERROR to 9,
            RecordType.LISTEND to 3, RecordType.OK to 6, RecordType.SEGDATA to 4, RecordType.SEGDATA to 205)
        for ((type, n) in table) assertThrows<FrameException>("type $type len $n") { PodRecord.parse(type, ByteArray(n)) }
        val rec = LeWriter().u8(RecordType.SEGDATA).u8(204).u32(7).bytes(ByteArray(200) { it.toByte() }).toByteArray()
        val r = RecordReassembler()
        val got = ArrayList<PodRecord>()
        for (i in rec.indices step 20) got += r.feed(rec.copyOfRange(i, minOf(rec.size, i + 20)))
        assertEquals(1, got.size)
        assertArrayEquals(ByteArray(200) { it.toByte() }, (got[0] as PodRecord.SegData).data)
    }

    @Test
    fun infoMatchesC() {
        val info = RecordReassembler.parseAll(Vectors.pod("V_REC_INFO")).single() as PodRecord.Info
        assertEquals(Role.THIGH, info.role)
        assertEquals("24:6f:28:00:00:01", info.macText)
        assertEquals("1.3", info.firmware)
        assertTrue(info.provisioned && info.calibrated)
        assertFalse(info.recording || info.pendingReboot)
        assertEquals(7, info.calibVersion)
        assertEquals(42L, info.sessionCounter)
    }

    @Test
    fun calMatchesC() {
        val cal = RecordReassembler.parseAll(Vectors.pod("V_REC_CAL")).single() as PodRecord.Cal
        assertTrue(cal.ok)
        assertEquals("ok", cal.statusLabel)
        assertEquals(7, cal.calibVersion)
        assertEquals(250, cal.samples)
        assertEquals(listOf(-40, 25, 7), cal.gyroBias)
        assertEquals(listOf(-192, 3, -1), cal.accelOffset)
        assertEquals(8000.0f, cal.accelNorm)
        assertEquals(listOf(1.5f, 2.0f, 2.5f), cal.gyroStd)
        assertEquals(listOf(12.0f, 13.0f, 14.0f), cal.accelStd)
        assertEquals(1760000000L, cal.unixS)
        val raw = Vectors.pod("V_REC_CAL")
        raw[2] = 1
        val rejected = RecordReassembler.parseAll(raw).single() as PodRecord.Cal
        assertFalse(rejected.ok)
        assertEquals("gyro_moving", rejected.statusLabel)
    }

    @Test
    fun storedCalMatchesC() {
        val cal = RecordReassembler.parseAll(Vectors.pod("V_REC_CAL_STORED")).single() as PodRecord.Cal
        assertTrue(cal.stored)
        assertFalse(cal.ok) // not a fresh measurement
        assertEquals("stored", cal.statusLabel)
        assertEquals(7, cal.calibVersion)
        assertEquals(0, cal.samples)
        assertEquals(listOf(-2, 3, 0), cal.gyroBias)
        assertEquals(listOf(16, -16, 8), cal.accelOffset)
        assertEquals(0x5B5EL, cal.unixS)
    }

    @Test
    fun markMatchesC() {
        assertEquals(PodRecord.Mark(42, 10000, MarkKind.STANDING_ZERO.code),
            RecordReassembler.parseAll(Vectors.pod("V_REC_MARK")).single())
    }

    @Test
    fun setupRecordLengthsChecked() {
        for (name in listOf("V_REC_INFO", "V_REC_CAL", "V_REC_MARK")) {
            val raw = Vectors.pod(name)
            val short = byteArrayOf(raw[0], (raw[1] - 1).toByte()) + raw.copyOfRange(2, raw.size - 1)
            assertThrows<FrameException>(name) { RecordReassembler.parseAll(short) }
        }
        val p = byteArrayOf(Opcode.MARK.toByte(), 13) + ByteArray(6)
        val rec = RecordReassembler.parseAll(byteArrayOf(RecordType.ERROR.toByte(), 8) + p).single() as PodRecord.Error
        assertEquals("not_supported", rec.reason)
    }

    // ---- Step 6 error codes 14-17 (from test_protocol_fixes.py) ----

    @Test
    fun step6ErrorCodes() {
        // queue_full (14), busy (15), not_calibrated (16), battery_low (17)
        fun errRec(opcode: Int, code: Int): PodRecord.Error {
            val payload = LeWriter().u8(opcode).u8(code).u32(0).u16(0).toByteArray()
            return RecordReassembler.parseAll(byteArrayOf(RecordType.ERROR.toByte(), 8) + payload).single() as PodRecord.Error
        }
        assertEquals("queue_full", errRec(Opcode.READ, 14).reason)
        assertEquals("busy", errRec(Opcode.STREAM, 15).reason)
        assertEquals("not_calibrated", errRec(Opcode.GETCAL, 16).reason)
        assertEquals("battery_low", errRec(Opcode.START, 17).reason)
        // Also verify the enum labels directly
        assertEquals("queue_full", PodErrorCode.QUEUE_FULL.label)
        assertEquals("busy", PodErrorCode.BUSY.label)
        assertEquals("not_calibrated", PodErrorCode.NOT_CALIBRATED.label)
        assertEquals("battery_low", PodErrorCode.BATTERY_LOW.label)
    }

    // ---- status ----

    @Test
    fun statusV3Decodes() {
        val st = PodStatus.parse(Vectors.pod("STATUS_V3"))
        assertEquals("recording", st.stateLabel)
        assertEquals(Exercise.GAIT.code, st.exercise)
        assertTrue(st.imuOk && st.configOk && !st.streamBusy)
        assertEquals("1.0", st.firmware)
        assertEquals(3900, st.batteryMv)
        assertEquals(500L, st.windowOldest)
        assertEquals(1500L, st.windowNext)
        assertTrue(st.logMounted && st.logSegmentOpen)
        assertEquals(65536L, st.storedBytes)
        assertEquals(2000000L, st.freeBytes)
        assertEquals(42L, st.sessionCounter)
        assertEquals(1L, st.overwrittenUnsynced)
        assertEquals(2L, st.logDrops)
        assertEquals(3, st.unsyncedSegments)
        assertEquals(PodStatus.Timing(45000, 120, 3, 17, 2, 9000, 52000, 31000), st.timing)
        assertEquals(Role.THIGH, st.role)
    }

    @Test
    fun statusV2StillDecodes() {
        val st = PodStatus.parse(Vectors.pod("STATUS_V2"))
        assertEquals(42L, st.sessionCounter)
        assertNull(st.timing)
    }

    @Test
    fun shankStatusFieldsNotApplicable() {
        val st = PodStatus.parse(Vectors.pod("STATUS_SHANK"))
        assertEquals(Role.SHANK, st.role)
        assertEquals("shank sync", st.stateLabel)
        assertNull(st.exercise)
        assertNull(st.windowOldest)
        assertNull(st.windowNext)
        assertNull(st.timing!!.pairTimeouts)
        assertNull(st.timing!!.pairLate)
        assertEquals(500L, st.samples)
        assertEquals(7L, st.linkLossRows)
    }

    @Test
    fun badStatusRefused() {
        val v3 = Vectors.pod("STATUS_V3")
        val v2 = Vectors.pod("STATUS_V2")
        for (bad in listOf(v3.copyOf(20), v3.copyOf(24), v3.copyOf(48), v2 + ByteArray(32), ByteArray(0),
            byteArrayOf(1) + v3.copyOfRange(1, 80))) {
            assertThrows<FrameException> { PodStatus.parse(bad) }
        }
    }

    // ---- commands ----

    private fun bytes(vararg v: Int) = ByteArray(v.size) { v[it].toByte() }

    @Test
    fun commandBytes() {
        assertArrayEquals(bytes(0x01), Commands.start())
        assertArrayEquals(bytes(0x02), Commands.stop())
        assertArrayEquals(bytes(0x03, 0x02), Commands.exercise(Exercise.EXTENSION))
        assertArrayEquals(bytes(0x04, 0x04, 0x03, 0x02, 0x01), Commands.stream(0x01020304))
        assertArrayEquals(bytes(0x10), Commands.list())
        assertArrayEquals(bytes(0x11, 42, 0, 0, 0, 3, 0, 80, 0, 0, 0), Commands.read(42, 3, 80))
        assertArrayEquals(bytes(0x12, 42, 0, 0, 0, 3, 0), Commands.ack(42, 3))
        assertArrayEquals(bytes(0x13, 42, 0, 0, 0, 3, 0), Commands.delete(42, 3))
        assertArrayEquals(LeWriter().u8(0x14).u32(1765000000).u16(250).toByteArray(), Commands.time(1765000000250))
        assertArrayEquals(bytes(0x20), Commands.getInfo())
        assertArrayEquals(bytes(0x22, 5), Commands.calStill(5))
        assertArrayEquals(bytes(0x23, 1), Commands.mark(MarkKind.STANDING_ZERO))
        assertArrayEquals(bytes(0x23, 2), Commands.mark(MarkKind.MARKER))
        assertArrayEquals(bytes(0x24), Commands.shankSync())
        assertArrayEquals(bytes(0x28), Commands.getCal())
        assertArrayEquals(bytes(0x29), Commands.clearBonds())
        assertArrayEquals(
            LeWriter().u8(0x2A).u16(7).u32(1400000).bytes(ByteArray(32) { 0x5A }).toByteArray(),
            Commands.otaBegin(7, 1400000, ByteArray(32) { 0x5A }))
        assertArrayEquals(
            LeWriter().u8(0x2B).u32(128).bytes(byteArrayOf(1, 2, 3)).toByteArray(),
            Commands.otaWrite(128, byteArrayOf(1, 2, 3)))
        assertEquals(237, Commands.otaWrite(0, ByteArray(Commands.OTA_CHUNK_MAX)).size) // fw 1.1: POD_BLE_CONTROL_MAX
        assertEquals(133, Commands.otaWrite(0, ByteArray(Commands.OTA_CHUNK_MAX_V10)).size)
        val st = Commands.otaStream(0x1234, ByteArray(Commands.OTA_CHUNK_MAX))
        assertEquals(237, st.size); assertEquals(Opcode.OTA_STREAM, st[0].toInt() and 0xFF); assertEquals(0x34, st[1].toInt() and 0xFF)
        assertArrayEquals(bytes(0x2C), Commands.otaEnd())
        assertArrayEquals(bytes(0x2D), Commands.otaAbort())
        assertThrows<IllegalArgumentException> { Commands.otaBegin(0x10000, 10, ByteArray(32)) }
        assertThrows<IllegalArgumentException> { Commands.otaBegin(1, 0, ByteArray(32)) }
        assertThrows<IllegalArgumentException> { Commands.otaBegin(1, Commands.OTA_IMAGE_MAX + 1, ByteArray(32)) }
        assertThrows<IllegalArgumentException> { Commands.otaBegin(1, 10, ByteArray(31)) }
        assertThrows<IllegalArgumentException> { Commands.otaWrite(-1, byteArrayOf(1)) }
        assertThrows<IllegalArgumentException> { Commands.otaWrite(0, ByteArray(0)) }
        assertThrows<IllegalArgumentException> { Commands.otaWrite(0, ByteArray(Commands.OTA_CHUNK_MAX + 1)) }
        assertThrows<IllegalArgumentException> { Commands.stream(-1) }
        assertThrows<IllegalArgumentException> { Commands.stream(1L shl 32) }
        assertThrows<IllegalArgumentException> { Commands.ack(1, 0x10000) }
        assertThrows<IllegalArgumentException> { Commands.calStill(1) }
        assertThrows<IllegalArgumentException> { Commands.calStill(11) }
    }

    @Test
    fun shankOpcodeSupport() {
        for (op in listOf(Opcode.GETINFO, Opcode.PROVISION, Opcode.CAL_STILL, Opcode.LIST, Opcode.READ, Opcode.ACK, Opcode.DELETE, Opcode.TIME, Opcode.GETCAL, Opcode.CLEAR_BONDS, Opcode.OTA_BEGIN, Opcode.OTA_WRITE, Opcode.OTA_END, Opcode.OTA_ABORT)) {
            assertTrue(Commands.supported(Role.SHANK, op))
        }
        for (op in listOf(Opcode.START, Opcode.STOP, Opcode.EXERCISE, Opcode.STREAM, Opcode.MARK, Opcode.SHANK_SYNC)) {
            assertFalse(Commands.supported(Role.SHANK, op))
            assertTrue(Commands.supported(Role.THIGH, op))
        }
        assertEquals(Role.THIGH, Role.fromAdvertisedName("KneePod-T1A2B"))
        assertEquals(Role.SHANK, Role.fromAdvertisedName("KneePod-S00FF"))
        for (n in listOf("KneePod-", "KneePod-X1234", "Other-S1234", "", null)) assertNull(Role.fromAdvertisedName(n))
    }

    // ---- provisioning blob ----

    private val thighMac = bytes(0x24, 0x6F, 0x28, 0, 0, 1)
    private val shankMac = bytes(0x24, 0x6F, 0x28, 0, 0, 2)
    private fun keys() = Provisioning.Keys(ByteArray(16) { (it + 1).toByte() }, ByteArray(16) { (0x21 + it).toByte() })

    @Test
    fun blobMatchesC() {
        val blob = Provisioning.pack(Role.THIGH, 6, keys(), thighMac, shankMac)
        assertArrayEquals(Vectors.pod("V_PROV_BLOB"), blob)
        assertEquals(48, Commands.provision(blob).size)
        assertEquals(Opcode.PROVISION, Commands.provision(blob)[0].toInt())
        val shank = Provisioning.pack(Role.SHANK, 6, keys(), thighMac, shankMac)
        assertEquals(listOf(1), blob.indices.filter { blob[it] != shank[it] })
        assertEquals(2, shank[1].toInt())
        val f = Provisioning.parse(Vectors.pod("V_PROV_BLOB"))
        assertEquals(Role.THIGH, f.role)
        assertEquals(6, f.channel)
    }

    @Test
    fun invalidBlobs() {
        val good = Vectors.pod("V_PROV_BLOB")
        val bad = listOf(
            good.copyOf(46), good + byteArrayOf(0),
            byteArrayOf(2) + good.copyOfRange(1, 47),
            good.copyOf().also { it[1] = 3 },
            good.copyOf().also { it[2] = 0 }, good.copyOf().also { it[2] = 14 },
            good.copyOf().also { it.fill(0, 3, 19) }, good.copyOf().also { it.fill(0, 19, 35) },
            good.copyOf().also { it.fill(0, 41, 47) },
            good.copyOf().also { it[35] = 0x25 },
            good.copyOf().also { good.copyInto(it, 41, 35, 41) },
        )
        for ((i, b) in bad.withIndex()) assertThrows<IllegalArgumentException>("case $i") { Provisioning.parse(b) }
    }

    @Test
    fun generatedKeys() {
        val k = Provisioning.generateKeys()
        assertEquals(16, k.pmk.size)
        assertTrue(k.pmk.any { it.toInt() != 0 } && k.lmk.any { it.toInt() != 0 })
        assertFalse(k.pmk.contentEquals(Provisioning.generateKeys().pmk))
        assertFalse(k.toString().contains(k.pmk.toHex()))
        k.wipe()
        assertTrue(k.pmk.all { it.toInt() == 0 })
    }

    @Test
    fun macText() {
        assertArrayEquals(thighMac, Mac.parse("24:6F:28:00:00:01"))
        assertArrayEquals(shankMac, Mac.parse("24-6f-28-00-00-02"))
        assertEquals("24:6f:28:00:00:01", Mac.format(thighMac))
        for (b in listOf("24:6F:28:00:00", "zz:6F:28:00:00:01", "")) assertThrows<IllegalArgumentException> { Mac.parse(b) }
    }
}
