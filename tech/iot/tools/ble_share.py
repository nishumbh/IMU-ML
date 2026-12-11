#!/usr/bin/env python3
"""Talk to the knee pods over Bluetooth LE: scan, control, status, pull data, sync, setup.

Both pods serve the same GATT service. The thigh ("KneePod-T....") is always reachable.
The shank ("KneePod-S....") advertises only while it is not logging: unprovisioned, in
setup mode (3 quick power cycles), or idle (thigh off or stopped for 30 s, or right away
after `shank-sync` on a stopped thigh). The shank serves GETINFO, PROVISION, CAL_STILL,
GETCAL, CLEAR_BONDS, LIST, READ, ACK, DELETE, TIME and status; START, STOP, EXERCISE, STREAM,
MARK, SHANK_SYNC and the Wi-Fi opcodes answer ERROR not_supported.
Wire formats match firmware/knee_pod_s3/lib/pod_core/include/pod_core.h (POD_BLE_*,
POD_STATUS_*) and firmware/knee_pod_s3/src/ble_link.h (UUIDs).

Pairing: LE Secure Connections with a 6-digit passkey, shown on the pod's serial log.
The link must be encrypted and passkey-authenticated, or the pod disconnects.
This script asks for the passkey and calls pair(), but on Linux (BlueZ) and Windows
the OS pairing agent does the actual passkey exchange, so type the code in its prompt.

Commands:
  ble_share.py scan [--timeout S] [--all]          (lists thigh and shank pods)
  ble_share.py status   --address ADDR
  ble_share.py start    --address ADDR
  ble_share.py stop     --address ADDR
  ble_share.py exercise {none,squat,extension,gait} --address ADDR
  ble_share.py pull     --address ADDR --out FILE.csv [--start-seq N] [--idle-timeout S]
  ble_share.py sync     --address ADDR --out DIR     (flash log: LIST, READ, verify, ACK)
  ble_share.py ack      --address ADDR --session N --segment N
  ble_share.py delete   --address ADDR --session N --segment N   (acked segments only)
  ble_share.py time     --address ADDR                (sends this computer's clock)
  ble_share.py info     --address ADDR                (GETINFO: role, Wi-Fi MAC, calibration)
  ble_share.py provision --thigh ADDR --shank ADDR [--channel N]
                        (GETINFO both, new keys, PROVISION shank then thigh; power-cycle after.
                         Asks the thigh for SHANK_SYNC first so a provisioned shank opens BLE)
  ble_share.py provision --thigh ADDR --shank-mac MAC --pair-file F
                        (thigh over BLE, keys saved for provision.py over USB)
  ble_share.py shank-sync --address THIGH [--stop]
                        (the thigh asks the shank to open BLE now; the thigh must be stopped)
  ble_share.py calibrate --address ADDR [--seconds N]  (pod lying still; STOP/START around it)
  ble_share.py mark     --address ADDR --kind standing|marker
  ble_share.py getcal   --address ADDR                (the stored calibration, both pods)
  ble_share.py clear-bonds --address ADDR           (forget every paired phone after this link)
  ble_share.py wifi-set --address THIGH --ssid S [--key-file F]
                        (prompts for the password; new 32-byte sync key saved to F, mode 600)
  ble_share.py wifi-clear --address THIGH
  ble_share.py wifi-sync --address THIGH --out DIR [--key-file F] [--host IP] [--mdns]
                        (WIFI_SYNC over BLE, then every unsynced segment over HTTP on the LAN,
                         sealed with AES-256-GCM; verify, ack, done)

Only the parsing, gap detection and CSV code is pure Python. `bleak` is imported only
by the commands that talk to the radio, so the unit tests run without it.

Flash log sync: each pod writes its own 6 channels to segment files (format in
pod_core.h, "flash log segments"). `sync` lists the sealed segments, reads every
unacked one (resuming from a partial <session>_<segment>.kpl.part in DIR), checks the
SEGEND CRC and every chunk CRC, writes <session>_<segment>.kpl and a decoded .csv,
then ACKs it. A frame that does not check inside a segment is skipped to the next frame
that does (length prefix + CRC) and reported as a gap; a torn tail is reported too.
Merging thigh and shank files by session + seq is done later, offline.

Answers: every control write gets exactly one terminal record, in write order: OK or ERROR
(LISTEND, SEGEND, END, INFO or CAL for LIST, READ, STREAM, GETINFO and GETCAL).

Wi-Fi sync (thigh only; README "Wi-Fi sync"): the request MAC, the sealed response format
and the URLs are pure functions here (mirror of pod_wsync.h). AES-GCM needs the
`cryptography` package; `zeroconf` (mDNS) is optional. Both are imported lazily.
"""
import argparse
import asyncio
import csv
import hashlib
import hmac
import importlib.util
from pathlib import Path
import json
import os
import re
import secrets
import struct
import sys
import time
import zlib

NAME_PREFIX = "KneePod-"  # KneePod-T<mac4> (thigh), KneePod-S<mac4> (shank)
NAME_ROLES = {"T": "thigh", "S": "shank"}

SERVICE_UUID = "7b1d0000-6e7e-4c2b-9a51-6b6e65000000"
CONTROL_UUID = "7b1d0001-6e7e-4c2b-9a51-6b6e65000000"
STATUS_UUID = "7b1d0002-6e7e-4c2b-9a51-6b6e65000000"
DATA_UUID = "7b1d0003-6e7e-4c2b-9a51-6b6e65000000"

# Record types on the data characteristic (POD_BLE_REC_*).
REC_ROW = 0x01
REC_END = 0x02
REC_GAP = 0x03
REC_EVENT = 0x04
REC_RANGE = 0x05
# Flash log records (answers to the storage opcodes).
REC_SEG = 0x06
REC_SEGDATA = 0x07
REC_SEGEND = 0x08
REC_ERROR = 0x09
REC_LISTEND = 0x0A
REC_OK = 0x0B
# Setup records (answers to GETINFO, CAL_STILL, MARK).
REC_INFO = 0x0C
REC_CAL = 0x0D
REC_MARK = 0x0E
REC_WIFI = 0x0F  # thigh Wi-Fi sync state (pod_wsync.h)
REC_NAMES = {REC_ROW: "row", REC_END: "end", REC_GAP: "gap", REC_EVENT: "event", REC_RANGE: "range",
             REC_SEG: "seg", REC_SEGDATA: "segdata", REC_SEGEND: "segend", REC_ERROR: "error",
             REC_LISTEND: "listend", REC_OK: "ok", REC_INFO: "info", REC_CAL: "cal",
             REC_MARK: "mark", REC_WIFI: "wifi"}
SEGDATA_MAX = 200
ERROR_NAMES = {1: "not_found", 2: "not_sealed", 3: "not_acked", 4: "range", 5: "io", 6: "no_log",
               7: "recording", 8: "not_recording", 9: "bad_arg", 10: "wrong_role",
               11: "not_still", 12: "not_ready", 13: "not_supported", 14: "queue_full",
               15: "busy", 16: "not_calibrated", 17: "battery_low"}
# ERROR detail (segment field) for bad_arg on opcodes without their own detail table.
DETAIL_LENGTH = 1
DETAIL_VALUE = 2
INFO_PAYLOAD = 17
CAL_PAYLOAD = 49
MARK_PAYLOAD = 9
INFO_PROVISIONED = 0x01
INFO_CALIBRATED = 0x02
INFO_RECORDING = 0x04
INFO_PENDING = 0x08
INFO_WIFI_CREDS = 0x10
INFO_WIFI_ACTIVE = 0x20
ROLES = {1: "thigh", 2: "shank"}
ROLE_CODES = {name: code for code, name in ROLES.items()}
CAL_STATUS = {0: "ok", 1: "gyro_moving", 2: "accel_moving", 3: "gravity_out_of_range",
              4: "too_few_samples", 5: "stored"}
CAL_STORED = 5  # GETCAL: the stored record, not a fresh measurement (n 0, stats 0)
CAL_MIN_SECONDS, CAL_MAX_SECONDS = 2, 10
MARK_KINDS = {"standing": 1, "marker": 2}
MARK_KIND_NAMES = {code: name for name, code in MARK_KINDS.items()}
# Row flags (POD_FLAG_*): the first row at or after a MARK seq carries the mark flag.
# 0x02 and 0x04 are reserved (never set: a failed thigh IMU read is a missing seq, a shank
# that cannot read its IMU does not answer, so the row has FLAG_LINK_LOSS); ignore them.
FLAG_LINK_LOSS = 0x01
FLAG_RESERVED_02 = 0x02
FLAG_RESERVED_04 = 0x04
FLAG_LOG_DROP = 0x08
FLAG_MARK_ZERO = 0x10
FLAG_MARK_MARKER = 0x20

# GAP reasons from the pod (POD_BLE_GAP_*). GAP_NOT_RECEIVED is added by this host when a
# seq jumps without a pod gap record (the stream itself lost it).
GAP_AGED = 0
GAP_NOT_CAPTURED = 1
GAP_SYNC = 2  # thigh: not recorded while a Wi-Fi sync ran
GAP_NOT_RECEIVED = "not_received"
GAP_LABELS = {GAP_AGED: "aged_out", GAP_NOT_CAPTURED: "not_captured", GAP_SYNC: "wifi_sync",
              GAP_NOT_RECEIVED: "not_received"}

# Control opcodes (POD_BLE_CMD_*).
CMD_START = 0x01
CMD_STOP = 0x02
CMD_EXERCISE = 0x03
CMD_STREAM = 0x04
CMD_LIST = 0x10
CMD_READ = 0x11
CMD_ACK = 0x12
CMD_DELETE = 0x13
CMD_TIME = 0x14
CMD_GETINFO = 0x20
CMD_PROVISION = 0x21
CMD_CAL_STILL = 0x22
CMD_MARK = 0x23
CMD_SHANK_SYNC = 0x24
CMD_WIFI_SET = 0x25
CMD_WIFI_CLEAR = 0x26
CMD_WIFI_SYNC = 0x27
CMD_GETCAL = 0x28  # both pods
CMD_CLEAR_BONDS = 0x29  # both pods
SHANK_ONLY_NOT_SUPPORTED = (CMD_START, CMD_STOP, CMD_EXERCISE, CMD_STREAM, CMD_MARK, CMD_SHANK_SYNC,
                            CMD_WIFI_SET, CMD_WIFI_CLEAR, CMD_WIFI_SYNC)
PROV_VERSION = 1
PROV_BLOB_LEN = 47

EXERCISES = {"none": 0, "squat": 1, "extension": 2, "gait": 3}
EXERCISE_NAMES = {code: name for name, code in EXERCISES.items()}

ROW_PAYLOAD = 33
STATUS_LEN = 80
STATUS_VERSION = 3
STATUS_V2_LEN = 48  # older firmware; still decoded (without the timing fields)
STATUS_LOG_MOUNTED = 0x01
STATUS_LOG_OPEN = 0x02
STATE_NAMES = {0: "idle", 1: "recording", 2: "shank_setup", 3: "shank_sync",
               4: "shank_unprovisioned"}
STATUS_FLAG_IMU_OK = 0x01
STATUS_FLAG_CONFIG_OK = 0x02
STATUS_FLAG_STREAM_BUSY = 0x04
STATUS_FLAG_SHANK = 0x08  # shank status: the thigh-only fields below are n/a (None)
STATUS_NA_U8 = 0xFF
STATUS_NA_U32 = 0xFFFFFFFF
SHANK_NA_FIELDS = ("exercise", "window_oldest", "window_next", "window_empty", "pair_timeouts",
                   "pair_late")

CHANNELS = ["t_ax", "t_ay", "t_az", "t_gx", "t_gy", "t_gz",
            "s_ax", "s_ay", "s_az", "s_gx", "s_gy", "s_gz"]
CSV_FIELDS = ["record", "seq", "t_ms", "flags"] + CHANNELS + ["gap_count", "gap_reason", "exercise"]


class FrameError(ValueError):
    """Malformed record or status bytes from the pod."""


# ---- pure: data stream -------------------------------------------------------

def _row_from_payload(payload):
    seq, t_ms = struct.unpack_from("<II", payload, 0)
    flags = payload[8]
    raw = list(struct.unpack_from("<12h", payload, 9))
    return {"type": "row", "seq": seq, "t_ms": t_ms, "flags": flags, "raw": raw}


def parse_record(rtype, payload):
    """Decode one record payload (length already checked by StreamParser)."""
    if rtype == REC_ROW:
        if len(payload) != ROW_PAYLOAD:
            raise FrameError(f"row payload is {len(payload)} bytes, want {ROW_PAYLOAD}")
        return _row_from_payload(payload)
    if rtype == REC_GAP:
        if len(payload) != 9:
            raise FrameError(f"gap payload is {len(payload)} bytes, want 9")
        first, count = struct.unpack_from("<II", payload, 0)
        return {"type": "gap", "first": first, "count": count, "reason": payload[8]}
    if rtype == REC_EVENT:
        if len(payload) != 5:
            raise FrameError(f"event payload is {len(payload)} bytes, want 5")
        seq = struct.unpack_from("<I", payload, 0)[0]
        return {"type": "event", "seq": seq, "exercise": payload[4]}
    if rtype == REC_RANGE:
        if len(payload) != 8:
            raise FrameError(f"range payload is {len(payload)} bytes, want 8")
        oldest, nxt = struct.unpack_from("<II", payload, 0)
        return {"type": "range", "oldest": oldest, "next": nxt}
    if rtype == REC_END:
        if len(payload) != 4:
            raise FrameError(f"end payload is {len(payload)} bytes, want 4")
        return {"type": "end", "next": struct.unpack_from("<I", payload, 0)[0]}
    if rtype == REC_SEG:
        if len(payload) != 19:
            raise FrameError(f"seg payload is {len(payload)} bytes, want 19")
        session, segment, size, first, last = struct.unpack_from("<IHIII", payload, 0)
        return {"type": "seg", "session": session, "segment": segment, "size": size,
                "first_seq": first, "last_seq": last, "acked": bool(payload[18])}
    if rtype == REC_SEGDATA:
        if not 5 <= len(payload) <= 4 + SEGDATA_MAX:
            raise FrameError(f"segdata payload is {len(payload)} bytes, want 5..{4 + SEGDATA_MAX}")
        return {"type": "segdata", "offset": struct.unpack_from("<I", payload, 0)[0],
                "data": bytes(payload[4:])}
    if rtype == REC_SEGEND:
        if len(payload) != 14:
            raise FrameError(f"segend payload is {len(payload)} bytes, want 14")
        session, segment, size, crc = struct.unpack_from("<IHII", payload, 0)
        return {"type": "segend", "session": session, "segment": segment, "size": size, "crc": crc}
    if rtype == REC_ERROR:
        if len(payload) != 8:
            raise FrameError(f"error payload is {len(payload)} bytes, want 8")
        opcode, code = payload[0], payload[1]
        session, segment = struct.unpack_from("<IH", payload, 2)
        return {"type": "error", "opcode": opcode, "code": code,
                "reason": ERROR_NAMES.get(code, f"code_{code}"), "session": session,
                "segment": segment}
    if rtype == REC_LISTEND:
        if len(payload) != 2:
            raise FrameError(f"listend payload is {len(payload)} bytes, want 2")
        return {"type": "listend", "count": struct.unpack_from("<H", payload, 0)[0]}
    if rtype == REC_OK:
        if len(payload) != 7:
            raise FrameError(f"ok payload is {len(payload)} bytes, want 7")
        session, segment = struct.unpack_from("<IH", payload, 1)
        return {"type": "ok", "opcode": payload[0], "session": session, "segment": segment}
    if rtype == REC_INFO:
        if len(payload) != INFO_PAYLOAD:
            raise FrameError(f"info payload is {len(payload)} bytes, want {INFO_PAYLOAD}")
        return parse_info(payload)
    if rtype == REC_CAL:
        if len(payload) != CAL_PAYLOAD:
            raise FrameError(f"cal payload is {len(payload)} bytes, want {CAL_PAYLOAD}")
        return parse_cal(payload)
    if rtype == REC_MARK:
        if len(payload) != MARK_PAYLOAD:
            raise FrameError(f"mark payload is {len(payload)} bytes, want {MARK_PAYLOAD}")
        session, seq = struct.unpack_from("<II", payload, 0)
        return {"type": "mark", "session": session, "seq": seq,
                "kind": MARK_KIND_NAMES.get(payload[8], str(payload[8]))}
    if rtype == REC_WIFI:
        if len(payload) != WIFI_PAYLOAD:
            raise FrameError(f"wifi payload is {len(payload)} bytes, want {WIFI_PAYLOAD}")
        return parse_wifi(payload)
    raise FrameError(f"unknown record type 0x{rtype:02x}")


class StreamParser:
    """Reassembles records from notification fragments of any size.

    Each record is type u8, length u8, payload. Notifications may cut the byte stream
    anywhere, so bytes are buffered until a whole record is present.
    """

    def __init__(self):
        self._buf = bytearray()

    def feed(self, data):
        self._buf.extend(data)
        out = []
        while len(self._buf) >= 2:
            rtype, plen = self._buf[0], self._buf[1]
            if len(self._buf) < 2 + plen:
                break
            payload = bytes(self._buf[2:2 + plen])
            del self._buf[:2 + plen]
            out.append(parse_record(rtype, payload))
        return out

    @property
    def pending_bytes(self):
        return len(self._buf)


def parse_stream(data):
    """Parse a complete byte stream. Raises FrameError if bytes are left over."""
    parser = StreamParser()
    records = parser.feed(data)
    if parser.pending_bytes:
        raise FrameError(f"{parser.pending_bytes} trailing bytes do not form a record")
    return records


# ---- pure: gap detection and CSV rows ------------------------------------------

def assemble(records, start_seq=0):
    """Turn the decoded records of one pull into CSV rows, with gaps made explicit.

    Rows are kept in the order received. Every seq in [start_seq, end) that has no row
    gets a gap row: the pod's own GAP records are passed through, and any remaining
    jump in seq is reported as "not_received" (the host never saw that seq). Duplicate
    or out-of-order rows are dropped and counted.

    Returns (csv_rows, summary). summary has: rows, events, duplicates, next_seq (resume
    point for the next pull), missing (seq count per reason label), truncated (no END).
    """
    out = []
    expected = start_seq
    summary = {"rows": 0, "events": 0, "duplicates": 0, "next_seq": start_seq,
               "missing": {}, "truncated": False}
    end_next = None

    def add_gap(first, count, reason):
        if count <= 0:
            return
        label = GAP_LABELS.get(reason, f"reason_{reason}")
        out.append({"record": "gap", "seq": first, "gap_count": count, "gap_reason": label})
        summary["missing"][label] = summary["missing"].get(label, 0) + count

    for rec in records:
        kind = rec["type"]
        if kind == "row":
            seq = rec["seq"]
            if seq < expected:
                summary["duplicates"] += 1
                continue
            if seq > expected:
                add_gap(expected, seq - expected, GAP_NOT_RECEIVED)
            out.append({"record": "row", "seq": seq, "t_ms": rec["t_ms"], "flags": rec["flags"],
                        **dict(zip(CHANNELS, rec["raw"]))})
            summary["rows"] += 1
            expected = seq + 1
        elif kind == "gap":
            first, count = rec["first"], rec["count"]
            if first < expected:  # overlaps what we already have: keep the new tail only
                skip = expected - first
                if skip >= count:
                    summary["duplicates"] += 1
                    continue
                first, count = expected, count - skip
            if first > expected:
                add_gap(expected, first - expected, GAP_NOT_RECEIVED)
            add_gap(first, count, rec["reason"])
            expected = first + count
        elif kind == "event":
            out.append({"record": "event", "seq": rec["seq"],
                        "exercise": EXERCISE_NAMES.get(rec["exercise"], str(rec["exercise"]))})
            summary["events"] += 1
        elif kind == "end":
            end_next = rec["next"]
        # "range" is informational (the pod's window at stream start); nothing to write.

    if end_next is not None:
        if end_next > expected:
            add_gap(expected, end_next - expected, GAP_NOT_RECEIVED)
            expected = end_next
        summary["next_seq"] = end_next
    else:
        summary["next_seq"] = expected
        summary["truncated"] = True
    return out, summary


def csv_row_to_fields(entry):
    """Flatten one assemble() entry into a CSV dict with every column present."""
    fields = {name: "" for name in CSV_FIELDS}
    fields.update({k: v for k, v in entry.items() if k in fields})
    return fields


def write_csv(path, entries):
    with open(path, "w", newline="", encoding="utf-8") as fh:
        writer = csv.DictWriter(fh, fieldnames=CSV_FIELDS)
        writer.writeheader()
        for entry in entries:
            writer.writerow(csv_row_to_fields(entry))


# ---- pure: commands and status ---------------------------------------------------

def command_start():
    return bytes([CMD_START])


def command_stop():
    return bytes([CMD_STOP])


def command_exercise(name):
    if name not in EXERCISES:
        raise ValueError(f"unknown exercise {name!r}; use one of {', '.join(EXERCISES)}")
    return bytes([CMD_EXERCISE, EXERCISES[name]])


def command_stream(start_seq):
    if not 0 <= start_seq <= 0xFFFFFFFF:
        raise ValueError("start_seq must fit in 32 bits")
    return struct.pack("<BI", CMD_STREAM, start_seq)


def command_list():
    return bytes([CMD_LIST])


def _check_seg_id(session, segment):
    if not 0 <= session <= 0xFFFFFFFF or not 0 <= segment <= 0xFFFF:
        raise ValueError("session must fit in 32 bits and segment in 16 bits")


def command_read(session, segment, offset=0):
    _check_seg_id(session, segment)
    if not 0 <= offset <= 0xFFFFFFFF:
        raise ValueError("offset must fit in 32 bits")
    return struct.pack("<BIHI", CMD_READ, session, segment, offset)


def command_ack(session, segment):
    _check_seg_id(session, segment)
    return struct.pack("<BIH", CMD_ACK, session, segment)


def command_delete(session, segment):
    _check_seg_id(session, segment)
    return struct.pack("<BIH", CMD_DELETE, session, segment)


def command_time(unix_time=None):
    """TIME with the host clock (or the given float seconds): unix s u32, ms u16."""
    t = time.time() if unix_time is None else unix_time
    secs = int(t)
    ms = int(round((t - secs) * 1000.0))
    if ms >= 1000:
        secs, ms = secs + 1, ms - 1000
    if not 0 <= secs <= 0xFFFFFFFF:
        raise ValueError("time out of the u32 range")
    return struct.pack("<BIH", CMD_TIME, secs, ms)


def decode_status(data):
    """Decode the status characteristic: 80 bytes version 3 (48 bytes version 2 still read).

    A notification is cut to MTU - 3 bytes, so with the default MTU (23) only reads give
    the whole value; negotiate MTU >= 83 for whole status notifications."""
    sizes = {STATUS_VERSION: STATUS_LEN, 2: STATUS_V2_LEN}
    if not data or data[0] not in sizes:
        raise FrameError(f"status version {data[0] if data else None}, this tool reads 2 and 3")
    if len(data) != sizes[data[0]]:
        raise FrameError(f"status v{data[0]} is {len(data)} bytes, want {sizes[data[0]]}")
    state, exercise, flags, fw_major, fw_minor = data[1], data[2], data[3], data[4], data[5]
    battery_mv, samples, link_loss, oldest, nxt = struct.unpack_from("<HIIII", data, 6)
    stored, free, counter, overwritten, drops, unsynced = struct.unpack_from("<IIIIIH", data, 24)
    log_flags = data[46]
    out = {
        "state": STATE_NAMES.get(state, str(state)),
        "exercise": EXERCISE_NAMES.get(exercise, str(exercise)),
        "imu_ok": bool(flags & STATUS_FLAG_IMU_OK),
        "config_ok": bool(flags & STATUS_FLAG_CONFIG_OK),
        "stream_busy": bool(flags & STATUS_FLAG_STREAM_BUSY),
        "firmware": f"{fw_major}.{fw_minor}",
        "battery_v": battery_mv / 1000.0,
        "samples": samples,
        "link_loss_rows": link_loss,
        # Thigh RAM window [oldest, next): empty exactly when oldest == next (the pod never
        # sends a sentinel; 0xFFFFFFFF in both is the shank's "not applicable").
        "window_oldest": oldest,
        "window_next": nxt,
        "window_empty": oldest == nxt,
        "log_mounted": bool(log_flags & STATUS_LOG_MOUNTED),
        "log_segment_open": bool(log_flags & STATUS_LOG_OPEN),
        "stored_bytes": stored,
        "free_bytes": free,
        "session_counter": counter,
        "unsynced_segments": unsynced,
        "overwritten_unsynced": overwritten,
        "log_drops": drops,
        **_status_timing(data),
    }
    out["role"] = "shank" if flags & STATUS_FLAG_SHANK else "thigh"
    if not flags & STATUS_FLAG_SHANK:
        out.update(decode_wifi_byte(data[47]))
    if flags & STATUS_FLAG_SHANK:
        # Shank: samples = rows it logged this boot, link_loss_rows = requests it could not
        # answer (stale sample); thigh-only fields are not applicable.
        for key in SHANK_NA_FIELDS:
            if key in out:
                out[key] = None
    return out


def _status_timing(data):
    """v3 timing counters (this boot): judge flash stalls against the 50 Hz clock."""
    if len(data) < STATUS_LEN:
        return {}
    names = ("tick_late_max_us", "tick_late_total_ms", "tick_late_count", "pair_timeouts",
             "pair_late", "log_write_max_us", "log_sync_max_us", "log_fs_max_us")
    return dict(zip(names, struct.unpack_from("<8I", data, 48)))


# ---- pure: setup (GETINFO, PROVISION, CAL_STILL, MARK) -------------------------------

def parse_mac(text):
    """'24:6F:28:00:00:01' (or '-' / no separator) -> 6 bytes."""
    hexs = re.sub(r"[:\-]", "", text.strip()).lower()
    if not re.fullmatch(r"[0-9a-f]{12}", hexs):
        raise ValueError(f"not a MAC address: {text!r}")
    return bytes.fromhex(hexs)


def format_mac(mac):
    return ":".join(f"{b:02x}" for b in mac)


def parse_info(payload):
    version, role = payload[0], payload[1]
    mac = bytes(payload[2:8])
    fw_major, fw_minor, flags = payload[8], payload[9], payload[10]
    calib_version, counter = struct.unpack_from("<HI", payload, 11)
    if version != 1:
        raise FrameError(f"info version {version}, this tool reads 1")
    return {"type": "info", "role": ROLES.get(role, str(role)), "mac": mac,
            "firmware": f"{fw_major}.{fw_minor}", "provisioned": bool(flags & INFO_PROVISIONED),
            "calibrated": bool(flags & INFO_CALIBRATED), "recording": bool(flags & INFO_RECORDING),
            "pending_reboot": bool(flags & INFO_PENDING), "calib_version": calib_version,
            "session_counter": counter, "wifi_creds": bool(flags & INFO_WIFI_CREDS),
            "wifi_active": bool(flags & INFO_WIFI_ACTIVE)}


def parse_cal(payload):
    status, version, n = struct.unpack_from("<BHH", payload, 0)
    gyro_bias = list(struct.unpack_from("<3h", payload, 5))
    accel_offset = list(struct.unpack_from("<3h", payload, 11))
    accel_norm = struct.unpack_from("<f", payload, 17)[0]
    gyro_std = list(struct.unpack_from("<3f", payload, 21))
    accel_std = list(struct.unpack_from("<3f", payload, 33))
    unix_s = struct.unpack_from("<I", payload, 45)[0]
    return {"type": "cal", "status": CAL_STATUS.get(status, f"code_{status}"), "ok": status == 0,
            "stored": status == CAL_STORED, "calib_version": version, "samples": n, "gyro_bias": gyro_bias,
            "accel_offset": accel_offset, "accel_norm": accel_norm, "gyro_std": gyro_std,
            "accel_std": accel_std, "unix_s": unix_s}


def generate_keys():
    """PMK and LMK for ESP-NOW from the OS CSPRNG (never random.random). 16 B each, never
    all zero (the pod refuses an all-zero key)."""
    while True:
        pmk, lmk = secrets.token_bytes(16), secrets.token_bytes(16)
        if any(pmk) and any(lmk):
            return pmk, lmk


def pack_provision_blob(role, channel, pmk, lmk, thigh_mac, shank_mac):
    """The 47-byte PROVISION blob (pod_prov_pack). role is 'thigh' or 'shank': the role the
    receiving pod must have; everything else is identical for both pods."""
    if role not in ROLE_CODES:
        raise ValueError("role must be thigh or shank")
    if not 1 <= channel <= 13:
        raise ValueError("channel must be 1..13")
    if len(pmk) != 16 or len(lmk) != 16 or not any(pmk) or not any(lmk):
        raise ValueError("pmk and lmk must be 16 bytes, not all zero")
    for mac in (thigh_mac, shank_mac):
        if len(mac) != 6 or not any(mac) or mac[0] & 0x01:
            raise ValueError("MACs must be 6-byte unicast addresses")
    if bytes(thigh_mac) == bytes(shank_mac):
        raise ValueError("thigh and shank MACs must differ")
    return (bytes([PROV_VERSION, ROLE_CODES[role], channel]) + bytes(pmk) + bytes(lmk)
            + bytes(thigh_mac) + bytes(shank_mac))


def parse_provision_blob(blob):
    """Inverse of pack_provision_blob (for tests and debugging; same checks as the pod,
    without the own-MAC check)."""
    if len(blob) != PROV_BLOB_LEN:
        raise ValueError(f"blob is {len(blob)} bytes, want {PROV_BLOB_LEN}")
    if blob[0] != PROV_VERSION:
        raise ValueError(f"blob version {blob[0]}")
    role = ROLES.get(blob[1])
    if role is None:
        raise ValueError(f"blob role {blob[1]}")
    fields = {"role": role, "channel": blob[2], "pmk": bytes(blob[3:19]),
              "lmk": bytes(blob[19:35]), "thigh_mac": bytes(blob[35:41]),
              "shank_mac": bytes(blob[41:47])}
    pack_provision_blob(**fields)  # the same validation
    return fields


def command_shank_sync():
    return bytes([CMD_SHANK_SYNC])


def role_from_name(name):
    """'KneePod-T1A2B' -> 'thigh', 'KneePod-S1A2B' -> 'shank', anything else -> None."""
    if not name or not name.startswith(NAME_PREFIX) or len(name) <= len(NAME_PREFIX):
        return None
    return NAME_ROLES.get(name[len(NAME_PREFIX)])


def pod_supports(role, opcode):
    """True if a pod of this role serves the opcode (the shank answers not_supported)."""
    return not (role == "shank" and opcode in SHANK_ONLY_NOT_SUPPORTED)


def provision_steps(role):
    """Control writes for one pod during `provision`: STOP first on the thigh only
    (PROVISION is refused while recording; the shank never records with BLE on)."""
    return ["stop", "provision"] if role == "thigh" else ["provision"]


def command_getinfo():
    return bytes([CMD_GETINFO])


def command_provision(blob):
    if len(blob) != PROV_BLOB_LEN:
        raise ValueError(f"blob must be {PROV_BLOB_LEN} bytes")
    return bytes([CMD_PROVISION]) + bytes(blob)


def command_cal_still(seconds):
    if not CAL_MIN_SECONDS <= seconds <= CAL_MAX_SECONDS:
        raise ValueError(f"seconds must be {CAL_MIN_SECONDS}..{CAL_MAX_SECONDS}")
    return bytes([CMD_CAL_STILL, seconds])


def command_getcal():
    return bytes([CMD_GETCAL])


def command_clear_bonds():
    return bytes([CMD_CLEAR_BONDS])


def control_result(records, opcode):
    """The terminal answer to one control write among the records received: ("ok", rec),
    ("error", rec), or (None, None) if it has not arrived yet."""
    for rec in records:
        if rec["type"] in ("ok", "error") and rec.get("opcode") == opcode:
            return rec["type"], rec
    return None, None


def time_reply(records):
    """TIME answer: the EVENT (anchor seq, exercise in force) before OK. Returns a dict with
    seq, exercise (None on the shank), session; raises FrameError on ERROR or no EVENT."""
    event = None
    for rec in records:
        if rec["type"] == "event":
            event = rec
        elif rec["type"] == "error" and rec["opcode"] == CMD_TIME:
            raise FrameError(f"TIME refused: {rec['reason']}")
        elif rec["type"] == "ok" and rec["opcode"] == CMD_TIME:
            if event is None:
                raise FrameError("TIME answered OK without the EVENT carrying the anchor seq")
            ex = event["exercise"]
            return {"seq": event["seq"], "session": rec["session"],
                    "exercise": None if ex == 0xFF else EXERCISE_NAMES.get(ex, str(ex))}
    raise FrameError("no TIME answer")


def command_mark(kind):
    if kind not in MARK_KINDS:
        raise ValueError(f"kind must be one of {', '.join(MARK_KINDS)}")
    return bytes([CMD_MARK, MARK_KINDS[kind]])


def load_or_create_pair_file(path):
    """Same JSON as firmware/knee_pod_s3/tools/provision.py --pair-file: {"pmk", "lmk"} hex.
    Created with mode 600 from the CSPRNG if missing, else reused."""
    if os.path.exists(path):
        with open(path, encoding="utf-8") as fh:
            pair = json.load(fh)
        pmk, lmk = bytes.fromhex(pair["pmk"]), bytes.fromhex(pair["lmk"])
        if len(pmk) != 16 or len(lmk) != 16:
            raise SystemExit("pair file has wrong key lengths")
        return pmk, lmk, False
    pmk, lmk = generate_keys()
    fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    with os.fdopen(fd, "w", encoding="utf-8") as fh:
        json.dump({"pmk": pmk.hex(), "lmk": lmk.hex()}, fh)
    return pmk, lmk, True


# ---- pure: flash log segments ------------------------------------------------------

SEG_MAGIC = b"KPL1"
SEG_VERSION = 1
SEG_HEADER_SIZE = 80
SEG_ROLES = {1: "thigh", 2: "shank"}
SEG_AXES = ["ax", "ay", "az", "gx", "gy", "gz"]
_SEG_STRUCT = struct.Struct("<4sBBH8sHBBIIHBBff H6h3h IHI6xI")
assert _SEG_STRUCT.size == SEG_HEADER_SIZE


def _codec():
    """chunk_codec.py from this directory (works when loaded by file path too)."""
    mod = sys.modules.get("chunk_codec")
    if mod is None:
        spec = importlib.util.spec_from_file_location(
            "chunk_codec", Path(__file__).resolve().parent / "chunk_codec.py")
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)
        sys.modules["chunk_codec"] = mod
    return mod


def parse_segment_header(data):
    """Decode and check the 80-byte segment header (pod_seg_header_get)."""
    if len(data) < SEG_HEADER_SIZE:
        raise FrameError(f"segment header is {len(data)} bytes, want {SEG_HEADER_SIZE}")
    f = _SEG_STRUCT.unpack_from(data, 0)
    (magic, version, role, hlen, session, segment, n_ch, exercise, first_seq, first_t_ms,
     sample_hz, ash, gsh, accel_lsb, gyro_lsb, calib_version) = f[:16]
    calib_offset = list(f[16:22])
    gyro_bias = list(f[22:25])
    unix_s, unix_ms, anchor_t_ms, crc = f[25:29]
    if magic != SEG_MAGIC:
        raise FrameError("segment magic is not KPL1")
    if version != SEG_VERSION or hlen != SEG_HEADER_SIZE:
        raise FrameError(f"segment header version {version} / length {hlen} not supported")
    if zlib.crc32(bytes(data[:76])) != crc:
        raise FrameError("segment header CRC mismatch")
    if not 1 <= n_ch <= 12 or ash > 15 or gsh > 15:
        raise FrameError("segment header format out of range")
    return {
        "role": SEG_ROLES.get(role, str(role)), "session": bytes(session),
        "session_counter": struct.unpack_from("<I", session, 0)[0], "segment": segment,
        "n_ch": n_ch, "exercise": EXERCISE_NAMES.get(exercise, "unknown"),
        "first_seq": first_seq, "first_t_ms": first_t_ms, "sample_hz": sample_hz,
        "accel_shift": ash, "gyro_shift": gsh, "accel_lsb_per_g": accel_lsb,
        "gyro_lsb_per_dps": gyro_lsb, "calib_version": calib_version,
        "calib_offset": calib_offset, "gyro_bias": gyro_bias,
        "time_unix_s": unix_s, "time_unix_ms": unix_ms, "time_t_ms": anchor_t_ms,
    }


def _frame_check(codec, data, pos, header):
    """A whole frame at pos that decodes with the header's format: (rows, end) or None."""
    if pos + 2 > len(data):
        return None
    n = struct.unpack_from("<H", data, pos)[0]
    if (n < 18 or n > codec.MAX_BYTES or pos + 2 + n > len(data)
            or data[pos + 2] != codec.MAGIC):
        return None
    try:
        chunk = codec.decode_chunk(data[pos + 2:pos + 2 + n])
    except codec.ChunkError:
        return None
    if (chunk.n_ch, chunk.accel_shift, chunk.gyro_shift) != (
            header["n_ch"], header["accel_shift"], header["gyro_shift"]):
        return None
    return codec.counts(chunk), pos + 2 + n


def read_segment_file(data):
    """Decode a segment file, resynchronising past bad frames (pod_seg_resync).

    Frames that check (length prefix in range, chunk CRC and format) are taken. At a frame
    that does not check, the reader moves byte by byte to the next offset where a whole frame
    checks, and reports the skipped bytes as a gap; bytes after the last good frame are a
    torn tail. Returns (header, rows, gaps): rows are chunk_codec.Row with the rounding undone,
    gaps a list of {"offset", "bytes", "kind": "bad_frame"|"torn_tail", "after_seq",
    "before_seq"} (seqs of the rows around it, None at an end). A bad header raises."""
    codec = _codec()
    data = bytes(data)
    header = parse_segment_header(data)
    pos, rows, gaps = SEG_HEADER_SIZE, [], []
    while pos < len(data):
        got = _frame_check(codec, data, pos, header)
        if got is not None:
            rows.extend(got[0])
            pos = got[1]
            continue
        q = pos + 1
        while q < len(data) and _frame_check(codec, data, q, header) is None:
            q += 1
        gaps.append({"offset": pos, "bytes": q - pos,
                     "kind": "bad_frame" if q < len(data) else "torn_tail",
                     "after_seq": rows[-1].seq if rows else None, "before_seq": None,
                     "_rows": len(rows)})
        pos = q
    for g in gaps:
        i = g.pop("_rows")
        g["before_seq"] = rows[i].seq if i < len(rows) else None
    return header, rows, gaps


def parse_segment_file(data, strict=True):
    """Decode a whole segment file: header, then (len u16, chunk) frames.

    Every chunk is decoded with chunk_codec (its CRC and format are checked) and must
    match the header's channel count and shifts. Returns (header, rows) where rows are
    chunk_codec.Row with the rounding undone (raw count units). strict: raises FrameError
    on any bad byte, including a torn frame at the end; strict=False skips bad frames like
    read_segment_file (use that to get the gaps)."""
    if not strict:
        header, rows, _ = read_segment_file(data)
        return header, rows
    codec = _codec()
    data = bytes(data)
    header = parse_segment_header(data)
    pos, rows = SEG_HEADER_SIZE, []
    while pos < len(data):
        if pos + 2 > len(data):
            raise FrameError(f"torn frame length at byte {pos}")
        n = struct.unpack_from("<H", data, pos)[0]
        if n == 0 or pos + 2 + n > len(data):
            raise FrameError(f"torn or empty frame at byte {pos}")
        try:
            chunk = codec.decode_chunk(data[pos + 2:pos + 2 + n])
        except codec.ChunkError as exc:
            raise FrameError(f"chunk at byte {pos}: {exc}") from exc
        if (chunk.n_ch, chunk.accel_shift, chunk.gyro_shift) != (
                header["n_ch"], header["accel_shift"], header["gyro_shift"]):
            raise FrameError(f"chunk at byte {pos} does not match the header format")
        rows.extend(codec.counts(chunk))
        pos += 2 + n
    return header, rows


def describe_gaps(gaps):
    """One line per gap for the sync output."""
    return [f"  gap: {g['bytes']} bad bytes at offset {g['offset']} ({g['kind']}), rows "
            f"{g['after_seq']} .. {g['before_seq']}" for g in gaps]


def segment_csv_fields(header):
    prefix = "t_" if header["role"] == "thigh" else "s_" if header["role"] == "shank" else ""
    return ["session", "segment", "seq", "t_ms", "flags"] + [prefix + a for a in SEG_AXES[:header["n_ch"]]]


def write_segment_csv(path, header, rows):
    fields = segment_csv_fields(header)
    with open(path, "w", newline="", encoding="utf-8") as fh:
        w = csv.writer(fh)
        w.writerow(fields)
        for r in rows:
            w.writerow([header["session_counter"], header["segment"], r.seq, r.t_ms, r.flags,
                        *r.raw])


def segment_basename(session, segment):
    return f"{session:08x}_{segment:04x}"


def segments_to_sync(seg_records):
    """SEG records the phone still has to fetch (not acked), oldest first."""
    todo = [r for r in seg_records if not r["acked"]]
    return sorted(todo, key=lambda r: (r["session"], r["segment"]))


class SegmentReader:
    """Collects the answer to one READ: SEGDATA in offset order, then SEGEND.

    `have` is the prefix already on disk (a resume). Records for other segments are
    ignored. state is "reading", "done", "error" (pod ERROR record) or "bad" (offset
    jump, size or CRC mismatch). On "bad" or a stall, READ again from len(data)."""

    def __init__(self, session, segment, have=b""):
        self.session, self.segment = session, segment
        self.data = bytearray(have)
        self.state = "reading"
        self.message = ""

    def feed(self, rec):
        if self.state != "reading":
            return self.state
        kind = rec["type"]
        if kind == "segdata":
            if rec["offset"] != len(self.data):
                self.state, self.message = "bad", (
                    f"SEGDATA at offset {rec['offset']}, expected {len(self.data)}")
            else:
                self.data.extend(rec["data"])
        elif kind == "segend" and (rec["session"], rec["segment"]) == (self.session, self.segment):
            if rec["size"] != len(self.data):
                self.state, self.message = "bad", f"size {len(self.data)}, pod says {rec['size']}"
            elif zlib.crc32(bytes(self.data)) != rec["crc"]:
                self.state, self.message = "bad", "file CRC mismatch"
            else:
                self.state = "done"
        elif kind == "error" and rec["opcode"] == CMD_READ:
            self.state, self.message = "error", rec["reason"]
        return self.state


def check_passkey(text):
    """The pod's passkey is exactly six decimal digits."""
    code = text.strip()
    if not re.fullmatch(r"\d{6}", code):
        raise ValueError("passkey must be exactly 6 digits")
    return code


# ---- pure: Wi-Fi sync (thigh; mirror of firmware pod_wsync.h) ------------------------

WIFI_PAYLOAD = 16
WIFI_STATES = {0: "idle", 1: "stopping", 2: "connecting", 3: "serving"}
WIFI_RESULTS = {0: "none", 1: "ok", 2: "idle_timeout", 3: "connect_failed", 4: "wifi_lost",
                5: "server_failed", 6: "low_memory", 7: "aborted", 8: "espnow_restore_failed"}
WIFI_SSID_MAX, WIFI_PASS_MAX, SYNC_KEY_LEN, SYNC_ID_LEN = 32, 64, 32, 8
WIFI_HTTP_PORT = 8080
WIFI_READ_MAX = 16384
WIFI_AUTH_HEADER = "X-KP-Auth"
WIFI_MDNS_SERVICE = "_kneepod._tcp.local."
SEAL_MAGIC = b"KPS1"
WS_REC_DATA = 0x10
WS_DATA_HDR = 15
_LABEL_MAC = b"kneepod-wifi-v1 mac"
_LABEL_ENC = b"kneepod-wifi-v1 enc"


def parse_wifi(payload):
    """WIFI record (0x0F): state, result, IPv4, port, sync id."""
    state, result = payload[0], payload[1]
    port = struct.unpack_from("<H", payload, 6)[0]
    return {"type": "wifi", "state": WIFI_STATES.get(state, str(state)),
            "result": WIFI_RESULTS.get(result, f"code_{result}"),
            "ip": ".".join(str(b) for b in payload[2:6]), "port": port,
            "sync_id": bytes(payload[8:16])}


def decode_wifi_byte(b):
    """Status byte 47 (thigh): bit 0 credentials, bits 1..3 state, bits 4..7 last result."""
    return {"wifi_creds": bool(b & 1), "wifi_state": WIFI_STATES.get((b >> 1) & 7, str((b >> 1) & 7)),
            "wifi_last_result": WIFI_RESULTS.get(b >> 4, f"code_{b >> 4}")}


def generate_sync_key():
    """32-byte sync key from the OS CSPRNG, never all zero."""
    while True:
        key = secrets.token_bytes(SYNC_KEY_LEN)
        if any(key):
            return key


def command_wifi_set(ssid, password, key):
    """WIFI_SET: opcode, ssid_len, ssid, pass_len, pass, key (35 + s + p bytes). Same checks
    as the pod (pod_ws_creds_parse)."""
    ssid = ssid.encode("utf-8") if isinstance(ssid, str) else bytes(ssid)
    pw = password.encode("ascii") if isinstance(password, str) else bytes(password)
    if not 1 <= len(ssid) <= WIFI_SSID_MAX or 0 in ssid:
        raise ValueError("SSID must be 1..32 bytes without NUL")
    if len(pw) > WIFI_PASS_MAX or 0 < len(pw) < 8:
        raise ValueError("password must be empty (open network) or 8..64 characters")
    if len(pw) == 64:
        if not re.fullmatch(rb"[0-9a-fA-F]{64}", pw):
            raise ValueError("a 64-character password must be the hex PSK")
    elif any(c < 0x20 or c > 0x7E for c in pw):
        raise ValueError("the password must be printable ASCII")
    if len(key) != SYNC_KEY_LEN or not any(key):
        raise ValueError("sync key must be 32 bytes, not all zero")
    return (bytes([CMD_WIFI_SET, len(ssid)]) + ssid + bytes([len(pw)]) + pw + bytes(key))


def command_wifi_clear():
    return bytes([CMD_WIFI_CLEAR])


def command_wifi_sync():
    return bytes([CMD_WIFI_SYNC])


def save_key_file(path, key, address):
    """Writes {"address", "sync_key"} with mode 600 (replacing an older file atomically)."""
    path = Path(path)
    tmp = path.with_name(path.name + ".tmp")
    if tmp.exists():
        tmp.unlink()
    fd = os.open(tmp, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    with os.fdopen(fd, "w", encoding="utf-8") as fh:
        json.dump({"address": address, "sync_key": bytes(key).hex()}, fh)
    os.replace(tmp, path)


def load_key_file(path):
    with open(path, encoding="utf-8") as fh:
        data = json.load(fh)
    key = bytes.fromhex(data["sync_key"])
    if len(key) != SYNC_KEY_LEN:
        raise ValueError("sync key in the key file is not 32 bytes")
    return key


def default_key_file(address):
    return f"kneepod-sync-{re.sub(r'[^0-9A-Za-z]', '', address)}.json"


def derive_sync_keys(key):
    """(k_mac, k_enc) = HMAC-SHA256(key, label) for the two labels."""
    return (hmac.new(bytes(key), _LABEL_MAC, hashlib.sha256).digest(),
            hmac.new(bytes(key), _LABEL_ENC, hashlib.sha256).digest())


def _req_prefix(magic, sync_id, method, target, ctr):
    m, t = method.encode("ascii"), target.encode("ascii")
    if len(sync_id) != SYNC_ID_LEN or not 1 <= len(m) <= 8 or not 1 <= len(t) <= 96:
        raise ValueError("bad sync id, method or target length")
    return magic + bytes(sync_id) + bytes([len(m)]) + m + struct.pack("<H", len(t)) + t + struct.pack("<I", ctr)


def auth_message(sync_id, method, target, ctr, body=b""):
    """M = "KPQ1" | sync_id | method_len u8 | method | target_len u16 | target | ctr u32
    | body_len u32 | body (all little endian)."""
    return _req_prefix(b"KPQ1", sync_id, method, target, ctr) + struct.pack("<I", len(body)) + bytes(body)


def auth_header(k_mac, sync_id, method, target, ctr, body=b""):
    """X-KP-Auth value: ctr as 8 hex digits, then the 64-hex HMAC-SHA256."""
    mac = hmac.new(k_mac, auth_message(sync_id, method, target, ctr, body), hashlib.sha256).hexdigest()
    return f"{ctr:08x}{mac}"


def response_aad(sync_id, method, target, ctr):
    return _req_prefix(b"KPR1", sync_id, method, target, ctr)


def response_nonce(sync_id, rctr):
    return bytes(sync_id) + struct.pack("<I", rctr)


def _aesgcm(key):
    try:
        from cryptography.hazmat.primitives.ciphers.aead import AESGCM  # noqa: WPS433
    except ImportError:
        raise SystemExit("the cryptography package is needed for Wi-Fi sync: pip install cryptography")
    return AESGCM(key)


def seal_response(k_enc, sync_id, rctr, method, target, ctr, plaintext):
    """What the pod sends (for tests): "KPS1" | nonce | ciphertext | tag."""
    nonce = response_nonce(sync_id, rctr)
    return SEAL_MAGIC + nonce + _aesgcm(k_enc).encrypt(
        nonce, bytes(plaintext), response_aad(sync_id, method, target, ctr))


def open_response(k_enc, sync_id, method, target, ctr, body, last_rctr=0):
    """Checks and decrypts a sealed answer. Returns (rctr, plaintext). The nonce must carry
    this sync's id and a response counter above last_rctr (never reused)."""
    body = bytes(body)
    if len(body) < 16 + 16 or body[:4] != SEAL_MAGIC:
        raise FrameError("not a sealed answer")
    nonce = body[4:16]
    if nonce[:8] != bytes(sync_id):
        raise FrameError("answer from another sync")
    rctr = struct.unpack_from("<I", nonce, 8)[0]
    if rctr <= last_rctr:
        raise FrameError("response counter not increasing (replayed answer)")
    try:
        pt = _aesgcm(k_enc).decrypt(nonce, body[16:], response_aad(sync_id, method, target, ctr))
    except Exception as exc:  # cryptography.exceptions.InvalidTag
        raise FrameError("answer failed authentication") from exc
    return rctr, pt


def url_info():
    return "/v1/info"


def url_segments():
    return "/v1/segments"


def url_read(session, segment, offset, length):
    _check_seg_id(session, segment)
    if not 0 <= offset <= 0xFFFFFFFF or not 1 <= length <= WIFI_READ_MAX:
        raise ValueError(f"offset must be a u32 and length 1..{WIFI_READ_MAX}")
    return f"/v1/segments/{session:08x}/{segment:04x}?offset={offset}&len={length}"


def url_ack(session, segment):
    _check_seg_id(session, segment)
    return f"/v1/segments/{session:08x}/{segment:04x}/ack"


def url_done():
    return "/v1/done"


def parse_data_answer(pt):
    """Plaintext of a READ answer: DATA header + bytes, or an ERROR record."""
    if pt and pt[0] == WS_REC_DATA:
        if len(pt) < WS_DATA_HDR:
            raise FrameError("short data answer")
        session, segment, size, offset = struct.unpack_from("<IHII", pt, 1)
        return {"type": "data", "session": session, "segment": segment, "size": size,
                "offset": offset, "data": bytes(pt[WS_DATA_HDR:])}
    recs = parse_stream(pt)
    if len(recs) == 1 and recs[0]["type"] == "error":
        return recs[0]
    raise FrameError("unexpected read answer")


class WifiClient:
    """One sync's HTTP session (blocking, stdlib http.client). Every request carries the
    HMAC header with a counter that starts at 1; every answer is opened and checked."""

    def __init__(self, host, port, sync_key, sync_id, timeout=15.0):
        self.host, self.port, self.timeout = host, port, timeout
        self.k_mac, self.k_enc = derive_sync_keys(sync_key)
        self.sync_id = bytes(sync_id)
        self.ctr = 0
        self.rctr = 0

    def request(self, method, target, body=b""):
        import http.client  # noqa: WPS433 (lazy: the pure code does not need it)
        self.ctr += 1
        conn = http.client.HTTPConnection(self.host, self.port, timeout=self.timeout)
        try:
            headers = {WIFI_AUTH_HEADER: auth_header(self.k_mac, self.sync_id, method, target,
                                                     self.ctr, body)}
            conn.request(method, target, body=body or None, headers=headers)
            resp = conn.getresponse()
            data = resp.read()
        finally:
            conn.close()
        if resp.status != 200:
            raise FrameError(f"HTTP {resp.status} for {method} {target}")
        self.rctr, pt = open_response(self.k_enc, self.sync_id, method, target, self.ctr, data,
                                      self.rctr)
        return pt


# ---- radio (bleak, imported lazily) -------------------------------------------------

def _bleak():
    try:
        import bleak  # noqa: WPS433 (lazy import: the pure code above must not need it)
    except ImportError:
        sys.exit("bleak is not installed. Install it with: pip install bleak")
    return bleak


async def cmd_scan(args):
    bleak = _bleak()
    found = await bleak.BleakScanner.discover(timeout=args.timeout, return_adv=True)
    shown = 0
    for address, (device, adv) in sorted(found.items()):
        name = adv.local_name or device.name or ""
        role = role_from_name(name)
        if not args.all and role is None:
            continue
        print(f"{address}  {name or '(no name)'}  {role or '-'}  rssi={adv.rssi}")
        shown += 1
    if shown == 0:
        print(f"no device named {NAME_PREFIX}T*/S* found (try --all, or move closer; a "
              "logging shank does not advertise: stop the thigh and run shank-sync)")
    return 0


async def _pair_if_needed(client):
    """Called when an encrypted characteristic refused access. Asks for the passkey."""
    print("The pod needs pairing. Read the 6-digit passkey from its serial log "
          "(printed on boot and on connect) and type it into the pairing prompt.")
    try:
        check_passkey(input("Passkey: "))
    except ValueError as exc:
        raise SystemExit(str(exc))
    try:
        await client.pair()
    except NotImplementedError:
        raise SystemExit("this backend cannot pair from bleak; pair the pod in the OS first")


async def _open(args):
    bleak = _bleak()
    client = bleak.BleakClient(args.address, timeout=args.timeout)
    await client.connect()
    try:
        try:
            status = await client.read_gatt_char(STATUS_UUID)
        except Exception:  # insufficient authentication: pair and retry once
            await _pair_if_needed(client)
            status = await client.read_gatt_char(STATUS_UUID)
        return client, decode_status(bytes(status))
    except BaseException:
        await client.disconnect()
        raise


async def cmd_status(args):
    client, status = await _open(args)
    try:
        for key, value in status.items():
            print(f"{key}: {value}")
    finally:
        await client.disconnect()
    return 0


def _require_support(status, opcode):
    """Exit at once (instead of waiting for an answer) for an opcode the pod's role does
    not serve: the shank answers START, STOP, EXERCISE, STREAM, MARK with not_supported."""
    role = status.get("role", "thigh")
    if not pod_supports(role, opcode):
        raise SystemExit(f"opcode 0x{opcode:02x} is not supported on the {role} pod "
                         "(use the thigh's address)")


# Refusals that leave the pod in the state the command asked for.
BENIGN_ERRORS = {CMD_START: ("recording",), CMD_STOP: ("not_recording",)}


async def _send(args, payload):
    """One control write and its OK / ERROR answer."""
    client, status = await _open(args)
    opcode = payload[0]
    try:
        _require_support(status, opcode)
        async with _Link(client) as link:
            await link.send(payload)
            while True:
                rec = await link.next(args.timeout)
                kind, rec = control_result([rec], opcode)
                if kind == "ok":
                    print(f"ok (session {rec['session']})")
                    return 0
                if kind == "error":
                    if rec["reason"] in BENIGN_ERRORS.get(opcode, ()):
                        print(f"nothing to do: {rec['reason']}")
                        return 0
                    raise SystemExit(f"pod refused: {rec['reason']} (detail {rec['segment']})")
    finally:
        await client.disconnect()


async def cmd_start(args):
    return await _send(args, command_start())


async def cmd_stop(args):
    return await _send(args, command_stop())


async def cmd_exercise(args):
    return await _send(args, command_exercise(args.name))


async def cmd_getcal(args):
    client, _ = await _open(args)
    try:
        async with _Link(client) as link:
            await link.send(command_getcal())
            cal = await _wait_record(link, "cal", CMD_GETCAL, args.timeout)
    finally:
        await client.disconnect()
    print(f"calibration v{cal['calib_version']} ({cal['status']}): gyro bias {cal['gyro_bias']}, "
          f"accel offset {cal['accel_offset']} (corrected = raw - value), unix {cal['unix_s']}")
    return 0


async def cmd_clear_bonds(args):
    client, _ = await _open(args)
    try:
        async with _Link(client) as link:
            await link.send(command_clear_bonds())
            await link.wait_ok(CMD_CLEAR_BONDS, args.timeout)
    finally:
        await client.disconnect()
    print("the pod forgets every bond now that this link is closed; remove the pod from this "
          "host's Bluetooth settings too. Next pairing: the passkey is on the serial log again.")
    return 0


async def cmd_pull(args):
    client, status = await _open(args)
    records = []
    try:
        _require_support(status, CMD_STREAM)
        print(f"pod window: seq {status['window_oldest']}..{status['window_next']}, "
              f"state {status['state']}, exercise {status['exercise']}")
        parser = StreamParser()
        done = asyncio.Event()
        failure = []

        def on_data(_sender, data):
            try:
                for rec in parser.feed(bytes(data)):
                    records.append(rec)
                    if rec["type"] == "end":
                        done.set()
                    elif rec["type"] == "error" and rec["opcode"] == CMD_STREAM:
                        failure.append(f"STREAM refused: {rec['reason']}")
                        done.set()
            except FrameError as exc:
                failure.append(exc)
                done.set()

        await client.start_notify(DATA_UUID, on_data)
        await client.write_gatt_char(CONTROL_UUID, command_stream(args.start_seq), response=True)
        try:
            await asyncio.wait_for(done.wait(), timeout=args.idle_timeout)
        except asyncio.TimeoutError:
            raise SystemExit("no end of stream from the pod (link lost or stalled)")
        finally:
            try:
                await client.stop_notify(DATA_UUID)
            except Exception:
                pass
        if failure:
            raise SystemExit(f"bad data from the pod: {failure[0]}")
    finally:
        await client.disconnect()

    entries, summary = assemble(records, args.start_seq)
    write_csv(args.out, entries)
    missing = ", ".join(f"{k} {v}" for k, v in sorted(summary["missing"].items())) or "none"
    print(f"wrote {args.out}: {summary['rows']} rows, {summary['events']} events, "
          f"duplicates {summary['duplicates']}, missing seqs: {missing}")
    if summary["truncated"]:
        print("warning: the stream ended without an END record; the file may be incomplete")
    print(f"resume the next pull with --start-seq {summary['next_seq']}")
    print("aged_out = left the pod's RAM window (about 20 s); this data is gone for good")
    return 0


class _Link:
    """Connected client with the data characteristic subscribed into a record queue."""

    def __init__(self, client):
        self.client = client
        self.parser = StreamParser()
        self.queue = asyncio.Queue()

    async def __aenter__(self):
        def on_data(_sender, data):
            try:
                for rec in self.parser.feed(bytes(data)):
                    self.queue.put_nowait(rec)
            except FrameError as exc:
                self.queue.put_nowait({"type": "frame_error", "message": str(exc)})
        await self.client.start_notify(DATA_UUID, on_data)
        return self

    async def __aexit__(self, *exc):
        try:
            await self.client.stop_notify(DATA_UUID)
        except Exception:
            pass

    def drain(self):
        while not self.queue.empty():
            self.queue.get_nowait()

    async def send(self, payload):
        await self.client.write_gatt_char(CONTROL_UUID, payload, response=True)

    async def next(self, timeout):
        rec = await asyncio.wait_for(self.queue.get(), timeout=timeout)
        if rec["type"] == "frame_error":
            raise SystemExit(f"bad data from the pod: {rec['message']}")
        return rec

    async def wait_ok(self, opcode, timeout):
        while True:
            rec = await self.next(timeout)
            if rec["type"] == "ok" and rec["opcode"] == opcode:
                return rec
            if rec["type"] == "error" and rec["opcode"] == opcode:
                raise SystemExit(f"pod refused: {rec['reason']} (session {rec['session']}, "
                                 f"segment {rec['segment']})")


async def _list(link, timeout):
    await link.send(command_list())
    segs = []
    while True:
        rec = await link.next(timeout)
        if rec["type"] == "seg":
            segs.append(rec)
        elif rec["type"] == "listend":
            return segs
        elif rec["type"] == "error" and rec["opcode"] == CMD_LIST:
            raise SystemExit(f"LIST refused: {rec['reason']}")


async def _read_segment(link, seg, part_path, timeout, attempts=5):
    have = part_path.read_bytes() if part_path.exists() else b""
    if len(have) > seg["size"]:
        have = b""
    for _ in range(attempts):
        reader = SegmentReader(seg["session"], seg["segment"], have)
        link.drain()  # late records of an earlier, stalled READ must not reach this one
        await link.send(command_read(seg["session"], seg["segment"], len(have)))
        try:
            while reader.state == "reading":
                reader.feed(await link.next(timeout))
        except asyncio.TimeoutError:
            reader.message = "stalled"
        part_path.write_bytes(bytes(reader.data))
        if reader.state == "done":
            return bytes(reader.data)
        if reader.state == "error":
            raise SystemExit(f"READ refused: {reader.message}")
        print(f"  {reader.message or reader.state}; resuming at {len(reader.data)}")
        have = bytes(reader.data) if reader.state != "bad" else b""
    raise SystemExit("READ failed after several attempts; run sync again to resume")


async def cmd_sync(args):
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    client, status = await _open(args)
    try:
        async with _Link(client) as link:
            segs = await _list(link, args.idle_timeout)
            todo = segments_to_sync(segs)
            print(f"{len(segs)} sealed segments on the pod, {len(todo)} to sync "
                  f"(session counter now {status['session_counter']})")
            for seg in todo:
                base = segment_basename(seg["session"], seg["segment"])
                part = out / f"{base}.kpl.part"
                print(f"{base}: {seg['size']} bytes, seq {seg['first_seq']}..{seg['last_seq']}")
                data = await _read_segment(link, seg, part, args.idle_timeout)
                try:
                    header, rows, gaps = read_segment_file(data)
                except FrameError as exc:
                    part.unlink(missing_ok=True)
                    raise SystemExit(f"{base}: bad segment ({exc}); not acked")
                for line in describe_gaps(gaps):
                    print(line)
                (out / f"{base}.kpl").write_bytes(data)
                write_segment_csv(out / f"{base}.csv", header, rows)
                part.unlink(missing_ok=True)
                await link.send(command_ack(seg["session"], seg["segment"]))
                await link.wait_ok(CMD_ACK, args.idle_timeout)
                print(f"  {header['role']}: {len(rows)} rows, verified and acked")
    finally:
        await client.disconnect()
    return 0


async def _one_shot(args, payload, opcode):
    client, _ = await _open(args)
    try:
        async with _Link(client) as link:
            await link.send(payload)
            rec = await link.wait_ok(opcode, args.timeout)
            print(f"ok: session {rec['session']} segment {rec['segment']}")
    finally:
        await client.disconnect()
    return 0


async def cmd_ack(args):
    return await _one_shot(args, command_ack(args.session, args.segment), CMD_ACK)


async def cmd_delete(args):
    return await _one_shot(args, command_delete(args.session, args.segment), CMD_DELETE)


async def cmd_time(args):
    client, _ = await _open(args)
    records = []
    try:
        async with _Link(client) as link:
            await link.send(command_time())
            while True:
                rec = await link.next(args.timeout)
                records.append(rec)
                if rec["type"] in ("ok", "error") and rec["opcode"] == CMD_TIME:
                    break
    finally:
        await client.disconnect()
    try:
        ans = time_reply(records)
    except FrameError as exc:
        raise SystemExit(str(exc))
    ex = f", exercise {ans['exercise']}" if ans["exercise"] else ""
    print(f"time anchor: seq {ans['seq']} = this computer's clock at the write (session "
          f"{ans['session']}{ex})")
    return 0


async def _wait_record(link, kind, opcode, timeout):
    """Next record of this type; an ERROR for opcode raises SystemExit."""
    while True:
        rec = await link.next(timeout)
        if rec["type"] == kind:
            return rec
        if rec["type"] == "error" and rec["opcode"] == opcode:
            raise SystemExit(f"pod refused opcode 0x{opcode:02x}: {rec['reason']}")


async def _getinfo(address, timeout, setup_check=False):
    """GETINFO from one pod. setup_check: say clearly when the device has no setup service
    (a shank without the Phase 2b firmware)."""
    args = argparse.Namespace(address=address, timeout=timeout)
    if setup_check:
        bleak = _bleak()
        probe = bleak.BleakClient(address, timeout=timeout)
        try:
            await probe.connect()
        except Exception as exc:
            raise SystemExit(f"{address}: cannot connect ({exc}). The shank advertises only "
                             "while it is not logging (unprovisioned, 3 quick power cycles, or "
                             "a stopped thigh: shank-sync). Nothing was written.")
        try:
            has_service = probe.services.get_service(SERVICE_UUID) is not None
        finally:
            await probe.disconnect()
        if not has_service:
            raise SystemExit(f"{address}: no knee pod service (old shank firmware?). Nothing "
                             "was written. Use --shank-mac MAC --pair-file F and provision the "
                             "shank over USB with firmware/knee_pod_s3/tools/provision.py.")
    client, _ = await _open(args)
    try:
        async with _Link(client) as link:
            await link.send(command_getinfo())
            return await _wait_record(link, "info", CMD_GETINFO, timeout)
    finally:
        await client.disconnect()


def _print_info(info):
    print(f"role {info['role']}, Wi-Fi MAC {format_mac(info['mac'])}, firmware {info['firmware']}, "
          f"provisioned {info['provisioned']}, pending reboot {info['pending_reboot']}, "
          f"calibration v{info['calib_version']}, session {info['session_counter']}, "
          f"recording {info['recording']}")


async def cmd_info(args):
    _print_info(await _getinfo(args.address, args.timeout))
    return 0


async def _provision_one(address, timeout, blob, role):
    args = argparse.Namespace(address=address, timeout=timeout)
    client, _ = await _open(args)
    commands = {"stop": command_stop, "provision": lambda: command_provision(blob)}
    try:
        async with _Link(client) as link:
            for step in provision_steps(role):  # the thigh refuses PROVISION while recording
                await link.send(commands[step]())
            await link.wait_ok(CMD_PROVISION, timeout)
    finally:
        await client.disconnect()
    print(f"{role}: pairing stored (applied at the next power-on)")


async def cmd_provision(args):
    thigh = await _getinfo(args.thigh, args.timeout)
    if thigh["role"] != "thigh":
        raise SystemExit(f"{args.thigh} reports role {thigh['role']}, expected thigh")
    _print_info(thigh)
    shank = None
    if args.shank_mac:
        if not args.pair_file:
            raise SystemExit("--shank-mac needs --pair-file (the shank gets the keys over USB)")
        shank_mac = parse_mac(args.shank_mac)
        pmk, lmk, created = load_or_create_pair_file(args.pair_file)
        print(f"{'created' if created else 'reusing'} {args.pair_file} (mode 600, keep it secret)")
    else:
        if thigh["provisioned"]:
            # A provisioned shank keeps BLE off while it may log: ask the thigh to send
            # ENTER_SYNC (STOP first). An unprovisioned shank advertises anyway.
            await _shank_sync(args.thigh, args.timeout, stop=True, quiet_errors=True)
        shank = await _getinfo(args.shank, args.timeout, setup_check=True)
        if shank["role"] != "shank":
            raise SystemExit(f"{args.shank} reports role {shank['role']}, expected shank")
        _print_info(shank)
        shank_mac = shank["mac"]
        pmk, lmk = generate_keys()
    blobs = {role: pack_provision_blob(role, args.channel, pmk, lmk, thigh["mac"], shank_mac)
             for role in ("thigh", "shank")}
    del pmk, lmk
    if shank is not None:
        await _provision_one(args.shank, args.timeout, blobs["shank"], "shank")
        try:
            await _provision_one(args.thigh, args.timeout, blobs["thigh"], "thigh")
        except BaseException:
            print("the shank has the NEW keys but the thigh does not: run provision again")
            raise
    else:
        await _provision_one(args.thigh, args.timeout, blobs["thigh"], "thigh")
        print("now the shank over USB: python firmware/knee_pod_s3/tools/provision.py pod "
              f"--port PORT --role shank --channel {args.channel} --peer-mac "
              f"{format_mac(thigh['mac'])} --pair-file {args.pair_file}")
    print("power-cycle both pods, then: time, calibrate (each pod lying still), wear, "
          "mark --kind standing")
    return 0


async def _shank_sync(address, timeout, stop, quiet_errors=False):
    """Thigh: (STOP,) SHANK_SYNC. The shank then seals and advertises within a second."""
    args = argparse.Namespace(address=address, timeout=timeout)
    client, _ = await _open(args)
    try:
        async with _Link(client) as link:
            if stop:
                await link.send(command_stop())
            await link.send(command_shank_sync())
            while True:
                rec = await link.next(timeout)
                if rec["type"] == "ok" and rec["opcode"] == CMD_SHANK_SYNC:
                    print("thigh: shank asked to open BLE (ENTER_SYNC for 5 s)")
                    break
                if rec["type"] == "error" and rec["opcode"] == CMD_SHANK_SYNC:
                    msg = f"thigh refused SHANK_SYNC: {rec['reason']}"
                    if rec["reason"] == "recording":
                        msg += " (stop the thigh first, or use --stop)"
                    if not quiet_errors:
                        raise SystemExit(msg)
                    print(msg + "; trying the shank anyway")
                    break
    finally:
        await client.disconnect()
    await asyncio.sleep(1.0)  # the shank's BLE window machine runs every 10 ms; scan cache


async def cmd_shank_sync(args):
    await _shank_sync(args.address, args.timeout, args.stop)
    print("now: sync / info / calibrate / time with the shank's address (KneePod-S...); "
          "start the thigh again afterwards")
    return 0


async def cmd_calibrate(args):
    command = command_cal_still(args.seconds)
    client, status = await _open(args)
    was_recording = status["state"] == "recording"
    cal = None
    try:
        async with _Link(client) as link:
            if was_recording:
                print("pod was recording: STOP for the calibration, START after it")
                await link.send(command_stop())
            try:
                print(f"keep the pod still for {args.seconds} s ...")
                await link.send(command)
                cal = await _wait_record(link, "cal", CMD_CAL_STILL, args.seconds + args.timeout)
                print(f"status {cal['status']}, samples {cal['samples']}, |a| "
                      f"{cal['accel_norm']:.1f} counts, gyro std "
                      f"{[round(v, 2) for v in cal['gyro_std']]}, accel std "
                      f"{[round(v, 2) for v in cal['accel_std']]}")
                print(f"gyro bias {cal['gyro_bias']}, accel offset {cal['accel_offset']} "
                      f"(corrected = raw - value), calibration v{cal['calib_version']}")
                await link.wait_ok(CMD_CAL_STILL, args.timeout)
            except asyncio.TimeoutError:
                raise SystemExit("no answer from the pod (link lost or stalled)")
            finally:
                if was_recording:  # every exit path, so the pod never stays stopped
                    await link.send(command_start())
    finally:
        await client.disconnect()
    return 0 if cal and cal["ok"] else 1


async def cmd_mark(args):
    command = command_mark(args.kind)
    client, status = await _open(args)
    try:
        _require_support(status, CMD_MARK)
        async with _Link(client) as link:
            await link.send(command)
            rec = await _wait_record(link, "mark", CMD_MARK, args.timeout)
            await link.wait_ok(CMD_MARK, args.timeout)
    finally:
        await client.disconnect()
    print(f"mark {rec['kind']} at session {rec['session']} seq {rec['seq']}")
    return 0


async def cmd_wifi_set(args):
    import getpass  # noqa: WPS433
    password = getpass.getpass("Wi-Fi password (empty for an open network): ")
    key = generate_sync_key()
    payload = command_wifi_set(args.ssid, password, key)
    del password
    key_file = args.key_file or default_key_file(args.address)
    client, status = await _open(args)
    was_recording = status["state"] == "recording"
    try:
        _require_support(status, CMD_WIFI_SET)
        async with _Link(client) as link:
            if was_recording:  # the pod refuses WIFI_SET while recording
                print("thigh was recording: STOP for WIFI_SET, START after it")
                await link.send(command_stop())
            try:
                await link.send(payload)
                await link.wait_ok(CMD_WIFI_SET, args.timeout)
            finally:
                if was_recording:
                    await link.send(command_start())
    finally:
        await client.disconnect()
    save_key_file(key_file, key, args.address)
    print(f"Wi-Fi credentials stored on the thigh; sync key saved to {key_file} (mode 600, "
          "keep it secret: it decrypts the synced data)")
    return 0


async def cmd_wifi_clear(args):
    client, status = await _open(args)
    try:
        _require_support(status, CMD_WIFI_CLEAR)
        async with _Link(client) as link:
            await link.send(command_wifi_clear())
            await link.wait_ok(CMD_WIFI_CLEAR, args.timeout)
    finally:
        await client.disconnect()
    print("Wi-Fi credentials erased on the thigh")
    return 0


async def _wait_wifi(link, states, timeout):
    """Next WIFI record whose state is in states (or idle with a failure)."""
    loop = asyncio.get_running_loop()
    deadline = loop.time() + timeout
    while True:
        left = deadline - loop.time()
        if left <= 0:
            raise asyncio.TimeoutError
        rec = await link.next(left)
        if rec["type"] == "error" and rec["opcode"] == CMD_WIFI_SYNC:
            detail = {1: "no credentials (wifi-set first)", 2: "a sync is already running"}
            raise SystemExit(f"pod refused WIFI_SYNC: {rec['reason']} "
                             f"{detail.get(rec['segment'], '')}".strip())
        if rec["type"] != "wifi":
            continue
        print(f"  pod Wi-Fi: {rec['state']} (last result {rec['result']})")
        if rec["state"] in states or rec["state"] == "idle":
            return rec


def _mdns_lookup(timeout):
    try:
        from zeroconf import ServiceBrowser, Zeroconf  # noqa: WPS433
    except ImportError:
        return None
    found = []

    class _Listener:
        def add_service(self, zc, type_, name):
            info = zc.get_service_info(type_, name)
            if info and info.parsed_addresses():
                found.append((info.parsed_addresses()[0], info.port))

        def update_service(self, *a):
            pass

        def remove_service(self, *a):
            pass

    zc = Zeroconf()
    try:
        ServiceBrowser(zc, WIFI_MDNS_SERVICE, _Listener())
        end = time.time() + timeout
        while not found and time.time() < end:
            time.sleep(0.1)
    finally:
        zc.close()
    return found[0] if found else None


def _http_sync(wc, out):
    """Blocking: LIST, READ (resume from .part), verify, ACK every unsynced segment."""
    segs = [r for r in parse_stream(wc.request("GET", url_segments())) if r["type"] == "seg"]
    todo = segments_to_sync(segs)
    print(f"{len(segs)} sealed segments on the thigh, {len(todo)} to sync (over Wi-Fi)")
    for seg in todo:
        base = segment_basename(seg["session"], seg["segment"])
        part = out / f"{base}.kpl.part"
        data = bytearray(part.read_bytes() if part.exists() else b"")
        if len(data) > seg["size"]:
            data = bytearray()
        while len(data) < seg["size"]:
            want = min(WIFI_READ_MAX, seg["size"] - len(data))
            ans = parse_data_answer(wc.request(
                "GET", url_read(seg["session"], seg["segment"], len(data), want)))
            if ans["type"] == "error":
                raise SystemExit(f"{base}: READ refused: {ans['reason']}")
            if ans["offset"] != len(data) or ans["size"] != seg["size"] or not ans["data"]:
                raise SystemExit(f"{base}: unexpected data answer (offset {ans['offset']})")
            data.extend(ans["data"])
            part.write_bytes(bytes(data))
        try:
            header, rows, gaps = read_segment_file(bytes(data))
        except FrameError as exc:
            part.unlink(missing_ok=True)
            raise SystemExit(f"{base}: bad segment ({exc}); not acked")
        for line in describe_gaps(gaps):
            print(line)
        (out / f"{base}.kpl").write_bytes(bytes(data))
        write_segment_csv(out / f"{base}.csv", header, rows)
        part.unlink(missing_ok=True)
        recs = parse_stream(wc.request("POST", url_ack(seg["session"], seg["segment"])))
        if not recs or recs[0]["type"] != "ok":
            raise SystemExit(f"{base}: ACK refused: {recs[0].get('reason') if recs else 'no answer'}")
        print(f"  {base}: {len(rows)} rows, verified and acked")
    recs = parse_stream(wc.request("POST", url_done()))
    return bool(recs) and recs[0]["type"] == "ok"


async def cmd_wifi_sync(args):
    key = load_key_file(args.key_file or default_key_file(args.address))
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    client, status = await _open(args)
    was_recording = status["state"] == "recording"
    try:
        _require_support(status, CMD_WIFI_SYNC)
        async with _Link(client) as link:
            await link.send(command_wifi_sync())
            await link.wait_ok(CMD_WIFI_SYNC, args.timeout)
            print("thigh: Wi-Fi sync started (recording paused; the shank opens BLE for its own sync)")
            rec = await _wait_wifi(link, ("serving",), args.join_timeout)
            if rec["state"] != "serving":
                raise SystemExit(f"thigh Wi-Fi sync ended: {rec['result']}")
            host, port = args.host, rec["port"] or WIFI_HTTP_PORT
            if not host and (args.mdns or rec["ip"] == "0.0.0.0"):
                found = await asyncio.to_thread(_mdns_lookup, 5.0)
                if found:
                    host, port = found
            host = host or rec["ip"]
            print(f"thigh at http://{host}:{port} (sync id {rec['sync_id'].hex()})")
            wc = WifiClient(host, port, key, rec["sync_id"], timeout=args.idle_timeout)
            ok = False
            try:
                ok = await asyncio.to_thread(_http_sync, wc, out)
            finally:
                if not ok:
                    # HTTP broke: end the sync over BLE (STOP = end, no resume) and restart
                    # recording ourselves if the thigh was recording.
                    print("ending the sync over BLE")
                    await link.send(command_stop())
                    try:
                        await _wait_wifi(link, (), args.join_timeout)
                    except asyncio.TimeoutError:
                        pass
                    if was_recording:
                        await link.send(command_start())
            if ok:
                end = await _wait_wifi(link, (), args.join_timeout)
                print(f"thigh: sync ended ({end['result']}), ESP-NOW restored"
                      f"{', recording again' if was_recording else ''}")
    finally:
        await client.disconnect()
    print("now sync the shank over BLE (it opened BLE when the sync began): "
          "sync --address SHANK --out DIR")
    return 0


def build_parser():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    sub = parser.add_subparsers(dest="command", required=True)

    scan = sub.add_parser("scan", help="list nearby knee pods")
    scan.add_argument("--timeout", type=float, default=8.0)
    scan.add_argument("--all", action="store_true", help="show every device, not just pods")

    for name, text in (("status", "read the pod status"), ("start", "start recording"),
                       ("stop", "stop recording")):
        p = sub.add_parser(name, help=text)
        p.add_argument("--address", required=True)
        p.add_argument("--timeout", type=float, default=20.0)

    ex = sub.add_parser("exercise", help="select the exercise")
    ex.add_argument("name", choices=sorted(EXERCISES))
    ex.add_argument("--address", required=True)
    ex.add_argument("--timeout", type=float, default=20.0)

    pull = sub.add_parser("pull", help="download the pod's RAM window to CSV")
    pull.add_argument("--address", required=True)
    pull.add_argument("--out", required=True, help="CSV file to write")
    pull.add_argument("--start-seq", type=int, default=0,
                      help="first seq wanted (use the resume value from the last pull)")
    pull.add_argument("--timeout", type=float, default=20.0)
    pull.add_argument("--idle-timeout", type=float, default=60.0,
                      help="give up if the stream stalls this long")

    sync = sub.add_parser("sync", help="download, verify and ack the pod's flash log segments")
    sync.add_argument("--address", required=True)
    sync.add_argument("--out", required=True, help="directory for .kpl and .csv files")
    sync.add_argument("--timeout", type=float, default=20.0)
    sync.add_argument("--idle-timeout", type=float, default=15.0,
                      help="resume a READ if no record arrives for this long")

    for name, text in (("ack", "mark a segment as synced"),
                       ("delete", "delete an acked segment")):
        p = sub.add_parser(name, help=text)
        p.add_argument("--address", required=True)
        p.add_argument("--session", type=lambda v: int(v, 0), required=True)
        p.add_argument("--segment", type=lambda v: int(v, 0), required=True)
        p.add_argument("--timeout", type=float, default=20.0)

    for name, text in (("getcal", "read the stored calibration (GETCAL)"),
                       ("clear-bonds", "forget every paired phone once this link closes")):
        p = sub.add_parser(name, help=text)
        p.add_argument("--address", required=True)
        p.add_argument("--timeout", type=float, default=20.0)

    tm = sub.add_parser("time", help="send this computer's clock as the time anchor")
    tm.add_argument("--address", required=True)
    tm.add_argument("--timeout", type=float, default=20.0)

    info = sub.add_parser("info", help="GETINFO: role, Wi-Fi MAC, calibration, session")
    info.add_argument("--address", required=True)
    info.add_argument("--timeout", type=float, default=20.0)

    prov = sub.add_parser("provision", help="pair both pods (new ESP-NOW keys)")
    prov.add_argument("--thigh", required=True, help="BLE address of the thigh pod")
    who = prov.add_mutually_exclusive_group(required=True)
    who.add_argument("--shank", help="BLE address of the shank pod (KneePod-S...)")
    who.add_argument("--shank-mac", help="shank Wi-Fi MAC (KPOD status), keys go to --pair-file")
    prov.add_argument("--pair-file", help="with --shank-mac: JSON keys for provision.py (mode 600)")
    prov.add_argument("--channel", type=int, default=1, choices=range(1, 14), metavar="1..13")
    prov.add_argument("--timeout", type=float, default=20.0)

    cal = sub.add_parser("calibrate", help="still-pose calibration (pod lying still)")
    cal.add_argument("--address", required=True)
    cal.add_argument("--seconds", type=int, default=5,
                     choices=range(CAL_MIN_SECONDS, CAL_MAX_SECONDS + 1), metavar="2..10")
    cal.add_argument("--timeout", type=float, default=20.0)

    ss = sub.add_parser("shank-sync", help="thigh: make the shank open BLE now (thigh stopped)")
    ss.add_argument("--address", required=True, help="BLE address of the THIGH pod")
    ss.add_argument("--stop", action="store_true", help="send STOP to the thigh first")
    ss.add_argument("--timeout", type=float, default=20.0)

    mk = sub.add_parser("mark", help="mark the standing zero (or a plain time marker)")
    mk.add_argument("--address", required=True)
    mk.add_argument("--kind", choices=sorted(MARK_KINDS), default="standing")
    mk.add_argument("--timeout", type=float, default=20.0)
    ws = sub.add_parser("wifi-set", help="thigh: store Wi-Fi credentials and a new sync key")
    ws.add_argument("--address", required=True, help="BLE address of the THIGH pod")
    ws.add_argument("--ssid", required=True)
    ws.add_argument("--key-file", help="where to save the sync key (default kneepod-sync-<addr>.json)")
    ws.add_argument("--timeout", type=float, default=20.0)

    wc = sub.add_parser("wifi-clear", help="thigh: erase the Wi-Fi credentials")
    wc.add_argument("--address", required=True)
    wc.add_argument("--timeout", type=float, default=20.0)

    wy = sub.add_parser("wifi-sync", help="thigh: sync the flash log over Wi-Fi (encrypted)")
    wy.add_argument("--address", required=True, help="BLE address of the THIGH pod")
    wy.add_argument("--out", required=True, help="directory for .kpl and .csv files")
    wy.add_argument("--key-file", help="sync key file from wifi-set")
    wy.add_argument("--host", help="thigh IP (default: the IP the pod reports over BLE)")
    wy.add_argument("--mdns", action="store_true", help="find the pod with mDNS (needs zeroconf)")
    wy.add_argument("--timeout", type=float, default=20.0)
    wy.add_argument("--join-timeout", type=float, default=60.0,
                    help="wait this long for the pod to join Wi-Fi")
    wy.add_argument("--idle-timeout", type=float, default=15.0, help="HTTP timeout per request")
    return parser


HANDLERS = {"scan": cmd_scan, "status": cmd_status, "start": cmd_start, "stop": cmd_stop,
            "exercise": cmd_exercise, "pull": cmd_pull, "sync": cmd_sync, "ack": cmd_ack,
            "delete": cmd_delete, "time": cmd_time, "info": cmd_info, "provision": cmd_provision,
            "calibrate": cmd_calibrate, "mark": cmd_mark, "shank-sync": cmd_shank_sync,
            "wifi-set": cmd_wifi_set, "wifi-clear": cmd_wifi_clear, "wifi-sync": cmd_wifi_sync,
            "getcal": cmd_getcal, "clear-bonds": cmd_clear_bonds}


def main(argv=None):
    args = build_parser().parse_args(argv)
    if args.command == "pull" and args.start_seq < 0:
        raise SystemExit("--start-seq must be 0 or more")
    return asyncio.run(HANDLERS[args.command](args))


if __name__ == "__main__":
    sys.exit(main())
