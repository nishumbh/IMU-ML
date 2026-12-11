package com.kneepod.app.data

import android.content.Context
import com.kneepod.protocol.Calibration
import com.kneepod.protocol.FrameException
import com.kneepod.protocol.MergedSession
import com.kneepod.protocol.PodRecord
import com.kneepod.protocol.Role
import com.kneepod.protocol.SegmentFile
import com.kneepod.protocol.SessionMerger
import org.json.JSONArray
import org.json.JSONObject
import java.io.File

/** Non-secret settings: known pod addresses, last calibration per pod, pending provisioning. */
class AppPrefs(context: Context) {
    private val prefs = context.getSharedPreferences("kp_prefs", Context.MODE_PRIVATE)

    fun address(role: Role): String? = prefs.getString("addr_${role.name}", null)
    fun setAddress(role: Role, address: String?) = prefs.edit().putString("addr_${role.name}", address).apply()

    fun calibration(role: Role): Calibration {
        val s = prefs.getString("cal_${role.name}", null) ?: return Calibration.NONE
        val v = s.split(',').map { it.toInt() }
        return Calibration(v[0], v.subList(1, 4), v.subList(4, 7))
    }

    /** Keeps the newest calibration version seen (CAL result or a synced segment header). */
    fun updateCalibration(role: Role, cal: Calibration) {
        if (cal.isNone || cal.version < calibration(role).version) return
        val s = (listOf(cal.version) + cal.accelOffset + cal.gyroBias).joinToString(",")
        prefs.edit().putString("cal_${role.name}", s).apply()
    }

    /** Provisioning in progress: channel and MACs (keys are in [SecretStore]). */
    var pendingPairing: String?
        get() = prefs.getString("pending_pairing", null)
        set(v) = prefs.edit().putString("pending_pairing", v).apply()

    var setupDone: Boolean
        get() = prefs.getBoolean("setup_done", false)
        set(v) = prefs.edit().putBoolean("setup_done", v).apply()

    /** Patient's first name for the greeting (optional). */
    var patientName: String
        get() = prefs.getString("patient_name", "") ?: ""
        set(v) = prefs.edit().putString("patient_name", v.trim()).apply()

    var welcomeSeen: Boolean
        get() = prefs.getBoolean("welcome_seen", false)
        set(v) = prefs.edit().putBoolean("welcome_seen", v).apply()

    /** "Details for your physio or technician": shows the technical screens and values. */
    var technicalDetails: Boolean
        get() = prefs.getBoolean("technical_details", false)
        set(v) = prefs.edit().putBoolean("technical_details", v).apply()

    var cueSounds: Boolean
        get() = prefs.getBoolean("cue_sounds", true)
        set(v) = prefs.edit().putBoolean("cue_sounds", v).apply()

    /** "How did your knee feel?" 1 (sore) .. 5 (great), per thigh session counter. */
    fun feeling(session: Long): Int? = prefs.getInt("feel_$session", 0).takeIf { it in 1..5 }
    fun setFeeling(session: Long, value: Int) = prefs.edit().putInt("feel_$session", value).apply()
}

/**
 * Synced segment files on disk, plus a small JSON index:
 *   files/logs/thigh/0000002a_0003.kpl   (and .kpl.part while a READ is incomplete)
 *   files/logs/shank/...
 *   files/logs/index.json                [{role, session, segment, size, crc, rows, first_seq, last_seq, synced_at}]
 * Thigh and shank segment numbers are independent, so each role has its own folder.
 */
class SessionStore(context: Context) {
    private val root = File(context.filesDir, "logs")
    private val indexFile = File(root, "index.json")

    data class Entry(
        val role: Role, val session: Long, val segment: Int, val size: Long, val crc: Long,
        val rows: Int, val firstSeq: Long, val lastSeq: Long, val syncedAt: Long,
    )

    private fun dir(role: Role) = File(root, role.name.lowercase()).apply { mkdirs() }
    private fun file(role: Role, session: Long, segment: Int) = File(dir(role), SegmentFile.basename(session, segment) + ".kpl")
    private fun part(role: Role, session: Long, segment: Int) = File(dir(role), SegmentFile.basename(session, segment) + ".kpl.part")

    @Synchronized
    fun entries(): List<Entry> {
        if (!indexFile.exists()) return emptyList()
        val arr = JSONArray(indexFile.readText())
        return List(arr.length()) { i ->
            val o = arr.getJSONObject(i)
            Entry(Role.valueOf(o.getString("role")), o.getLong("session"), o.getInt("segment"), o.getLong("size"),
                o.getLong("crc"), o.getInt("rows"), o.getLong("first_seq"), o.getLong("last_seq"), o.getLong("synced_at"))
        }
    }

    @Synchronized
    private fun writeIndex(list: List<Entry>) {
        val arr = JSONArray()
        for (e in list) {
            arr.put(JSONObject().put("role", e.role.name).put("session", e.session).put("segment", e.segment)
                .put("size", e.size).put("crc", e.crc).put("rows", e.rows).put("first_seq", e.firstSeq)
                .put("last_seq", e.lastSeq).put("synced_at", e.syncedAt))
        }
        root.mkdirs()
        val tmp = File(root, "index.json.tmp")
        tmp.writeText(arr.toString(1))
        tmp.renameTo(indexFile)
    }

    fun has(role: Role, seg: PodRecord.Seg): Boolean = file(role, seg.session, seg.segment).exists()

    fun readPart(role: Role, seg: PodRecord.Seg): ByteArray =
        part(role, seg.session, seg.segment).takeIf { it.exists() }?.readBytes() ?: ByteArray(0)

    fun writePart(role: Role, seg: PodRecord.Seg, data: ByteArray) {
        part(role, seg.session, seg.segment).writeBytes(data)
    }

    fun dropPart(role: Role, seg: PodRecord.Seg) {
        part(role, seg.session, seg.segment).delete()
    }

    /** Stores a verified segment (parsed with every CRC checked) and updates the index. */
    @Synchronized
    fun commit(role: Role, seg: PodRecord.Seg, data: ByteArray, parsed: SegmentFile, crc: Long) {
        val target = file(role, seg.session, seg.segment)
        val tmp = File(target.path + ".tmp")
        tmp.writeBytes(data)
        if (!tmp.renameTo(target)) throw java.io.IOException("cannot save ${target.name}")
        dropPart(role, seg)
        val entry = Entry(role, seg.session, seg.segment, data.size.toLong(), crc, parsed.rows.size,
            parsed.rows.firstOrNull()?.seq ?: seg.firstSeq, parsed.rows.lastOrNull()?.seq ?: seg.lastSeq,
            System.currentTimeMillis())
        writeIndex(entries().filterNot { it.role == role && it.session == seg.session && it.segment == seg.segment } + entry)
    }

    /** Session counters with at least one stored segment, newest first. */
    fun sessions(): List<Long> = entries().map { it.session }.distinct().sortedDescending()

    /** Parses and merges every stored segment of one session (thigh + shank by seq). */
    fun loadSession(session: Long): MergedSession? {
        val segs = entries().filter { it.session == session }.mapNotNull { e ->
            try {
                SegmentFile.parse(file(e.role, e.session, e.segment).readBytes())
            } catch (ex: FrameException) {
                null
            } catch (ex: java.io.IOException) {
                null
            }
        }
        return SessionMerger.merge(segs).firstOrNull()
    }

    @Synchronized
    fun deleteSession(session: Long) {
        val keep = entries().filter { e ->
            if (e.session == session) {
                file(e.role, e.session, e.segment).delete()
                false
            } else true
        }
        writeIndex(keep)
    }
}
