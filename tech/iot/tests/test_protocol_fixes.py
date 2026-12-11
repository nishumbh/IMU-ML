"""Host tests for the control-answer, GETCAL, CLEAR_BONDS, TIME, marker-name, reserved-flag
and segment-resync rules of tools/ble_share.py, checked against the C definitions in
firmware/knee_pod_s3/lib/pod_core/include/pod_core.h and the vectors in test_pod_core.c.
No radio. Run: python -m unittest discover -s tech/iot/tests -v
"""
import importlib.util
from pathlib import Path
import re
import struct
import unittest
import zlib

ROOT = Path(__file__).resolve().parents[3]
spec = importlib.util.spec_from_file_location('ble_share', ROOT / 'tech/iot/tools/ble_share.py')
ble = importlib.util.module_from_spec(spec)
spec.loader.exec_module(ble)
cc = ble._codec()

POD_CORE_H = ROOT / 'firmware/knee_pod_s3/lib/pod_core/include/pod_core.h'
C_TEST = ROOT / 'firmware/knee_pod_s3/test/host/test_pod_core.c'


def c_define(name):
    m = re.search(r'#define ' + name + r' (0x[0-9A-Fa-f]+|\d+)u?\b', POD_CORE_H.read_text())
    if m is None:
        raise AssertionError(f'{name} not found in pod_core.h')
    return int(m.group(1), 0)


def c_vector(name):
    m = re.search(r'static const uint8_t ' + name + r'\[\d+\] = \{(.*?)\};', C_TEST.read_text(), re.S)
    if m is None:
        raise AssertionError(f'{name} not found in test_pod_core.c')
    return bytes(int(tok.strip(), 0) for tok in m.group(1).split(',') if tok.strip())


def rec(rtype, payload):
    return bytes([rtype, len(payload)]) + payload


def ok(opcode, session=0, segment=0):
    return rec(ble.REC_OK, struct.pack('<BIH', opcode, session, segment))


def err(opcode, code, session=0, segment=0):
    return rec(ble.REC_ERROR, struct.pack('<BBIH', opcode, code, session, segment))


class ConstantsTests(unittest.TestCase):
    def test_new_codes_and_opcodes_match_c(self):
        for py, c in ((ble.CMD_GETCAL, 'POD_BLE_CMD_GETCAL'),
                      (ble.CMD_CLEAR_BONDS, 'POD_BLE_CMD_CLEAR_BONDS'),
                      (ble.CAL_STORED, 'POD_CAL_STORED'),
                      (ble.DETAIL_LENGTH, 'POD_BLE_DETAIL_LENGTH'),
                      (ble.DETAIL_VALUE, 'POD_BLE_DETAIL_VALUE'),
                      (ble.FLAG_RESERVED_02, 'POD_FLAG_RESERVED_02'),
                      (ble.FLAG_RESERVED_04, 'POD_FLAG_RESERVED_04'),
                      (ble.FLAG_MARK_MARKER, 'POD_FLAG_MARK_MARKER'),
                      (ble.MARK_KINDS['marker'], 'POD_MARK_MARKER'),
                      (ble.MARK_KINDS['standing'], 'POD_MARK_STANDING_ZERO')):
            with self.subTest(name=c):
                self.assertEqual(py, c_define(c))
        for code, c in ((14, 'POD_BLE_ERR_QUEUE_FULL'), (15, 'POD_BLE_ERR_BUSY'),
                        (16, 'POD_BLE_ERR_NOT_CALIBRATED'), (17, 'POD_BLE_ERR_BATTERY')):
            with self.subTest(name=c):
                self.assertEqual(c_define(c), code)
        self.assertEqual([ble.ERROR_NAMES[c] for c in (14, 15, 16, 17)],
                         ['queue_full', 'busy', 'not_calibrated', 'battery_low'])

    def test_one_name_for_mark_kind_2(self):
        text = POD_CORE_H.read_text()
        self.assertNotIn('GENERIC', text)
        self.assertNotIn('generic', text)
        self.assertEqual(ble.MARK_KIND_NAMES[2], 'marker')
        self.assertFalse(hasattr(ble, 'FLAG_MARK_GENERIC'))

    def test_reserved_flags_are_documented_as_never_set(self):
        text = POD_CORE_H.read_text()
        self.assertIn('0x02 and 0x04 are RESERVED', text)
        self.assertFalse(hasattr(ble, 'FLAG_THIGH_ERROR') or hasattr(ble, 'FLAG_SHANK_ERROR'))


class ControlAnswerTests(unittest.TestCase):
    def test_every_control_opcode_answer_is_found(self):
        stream = (ok(ble.CMD_START, 42) + err(ble.CMD_STOP, 8) + ok(ble.CMD_EXERCISE, 42, 2)
                  + err(ble.CMD_STREAM, 15) + err(ble.CMD_READ, 14))
        records = ble.parse_stream(stream)
        kind, r = ble.control_result(records, ble.CMD_START)
        self.assertEqual((kind, r['session']), ('ok', 42))
        kind, r = ble.control_result(records, ble.CMD_STOP)
        self.assertEqual((kind, r['reason']), ('error', 'not_recording'))
        kind, r = ble.control_result(records, ble.CMD_EXERCISE)
        self.assertEqual((kind, r['segment']), ('ok', 2))
        self.assertEqual(ble.control_result(records, ble.CMD_STREAM)[1]['reason'], 'busy')
        self.assertEqual(ble.control_result(records, ble.CMD_READ)[1]['reason'], 'queue_full')
        self.assertEqual(ble.control_result(records, ble.CMD_TIME), (None, None))

    def test_benign_refusals(self):
        self.assertIn('recording', ble.BENIGN_ERRORS[ble.CMD_START])
        self.assertIn('not_recording', ble.BENIGN_ERRORS[ble.CMD_STOP])

    def test_commands_and_cli(self):
        self.assertEqual(ble.command_getcal(), b'\x28')
        self.assertEqual(ble.command_clear_bonds(), b'\x29')
        p = ble.build_parser()
        for name in ('getcal', 'clear-bonds'):
            a = p.parse_args([name, '--address', 'A'])
            self.assertEqual((a.command, a.address), (name, 'A'))
            self.assertIn(name, ble.HANDLERS)
        # both pods serve them
        self.assertTrue(ble.pod_supports('shank', ble.CMD_GETCAL))
        self.assertTrue(ble.pod_supports('shank', ble.CMD_CLEAR_BONDS))


class GetcalTests(unittest.TestCase):
    def test_stored_cal_record_from_c(self):
        cal = ble.parse_stream(c_vector('V_REC_CAL_STORED'))[0]
        self.assertEqual(cal['type'], 'cal')
        self.assertTrue(cal['stored'])
        self.assertFalse(cal['ok'])  # not a fresh measurement
        self.assertEqual(cal['status'], 'stored')
        self.assertEqual((cal['calib_version'], cal['samples']), (7, 0))
        self.assertEqual((cal['gyro_bias'], cal['accel_offset']), ([-2, 3, 0], [16, -16, 8]))
        self.assertEqual(cal['unix_s'], 0x5B5E)

    def test_not_calibrated(self):
        r = ble.parse_stream(err(ble.CMD_GETCAL, 16))[0]
        self.assertEqual(r['reason'], 'not_calibrated')


class TimeReplyTests(unittest.TestCase):
    def test_event_seq_is_returned(self):
        records = ble.parse_stream(rec(ble.REC_EVENT, struct.pack('<IB', 12345, 3))
                                   + ok(ble.CMD_TIME, 42))
        self.assertEqual(ble.time_reply(records), {'seq': 12345, 'session': 42, 'exercise': 'gait'})

    def test_shank_exercise_unknown(self):
        records = ble.parse_stream(rec(ble.REC_EVENT, struct.pack('<IB', 9, 0xFF))
                                   + ok(ble.CMD_TIME, 7))
        self.assertIsNone(ble.time_reply(records)['exercise'])

    def test_errors(self):
        with self.assertRaisesRegex(ble.FrameError, 'not_ready'):
            ble.time_reply(ble.parse_stream(err(ble.CMD_TIME, 12)))
        with self.assertRaisesRegex(ble.FrameError, 'EVENT'):
            ble.time_reply(ble.parse_stream(ok(ble.CMD_TIME, 1)))
        with self.assertRaises(ble.FrameError):
            ble.time_reply([])


def header_bytes(first_seq=100):
    session = struct.pack('<I', 9) + b'\xA1\xB2\xC3\xD4'
    body = struct.pack('<4sBBH8sHBBIIHBBffH6h3hIHI6x', b'KPL1', 1, 1, 80, session, 0, 6, 0xFF,
                       first_seq, first_seq * 20, 50, 3, 1, 8192.0, 65.536, 0, *([0] * 9), 0, 0, 0)
    return body + struct.pack('<I', zlib.crc32(body))


def frames(n_frames=3, per=50, first=100):
    out, ends = [], []
    for f in range(n_frames):
        rows = [cc.Row(first + f * per + i, (first + f * per + i) * 20, 0,
                       tuple(((first + f * per + i) * 53 + c * 777) % 4000 - 2000 for c in range(6)))
                for i in range(per)]
        enc = cc.encode_chunk(rows, n_ch=6, accel_shift=3, gyro_shift=1)
        out.append(struct.pack('<H', len(enc)) + enc)
    return out


class SegmentResyncTests(unittest.TestCase):
    def setUp(self):
        self.fr = frames()
        self.head = header_bytes()
        self.data = self.head + b''.join(self.fr)

    def test_clean_file(self):
        h, rows, gaps = ble.read_segment_file(self.data)
        self.assertEqual((len(rows), gaps), (150, []))
        self.assertEqual(ble.parse_segment_file(self.data)[1], rows)

    def test_bad_middle_frame_is_a_gap(self):
        bad = bytearray(self.data)
        start = len(self.head) + len(self.fr[0])
        bad[start + 30] ^= 0x5A
        _, rows, gaps = ble.read_segment_file(bytes(bad))
        self.assertEqual(len(rows), 100)
        self.assertEqual([r.seq for r in rows][49:51], [149, 200])
        self.assertEqual(len(gaps), 1)
        g = gaps[0]
        self.assertEqual((g['offset'], g['bytes'], g['kind']), (start, len(self.fr[1]), 'bad_frame'))
        self.assertEqual((g['after_seq'], g['before_seq']), (149, 200))
        with self.assertRaisesRegex(ble.FrameError, 'CRC'):
            ble.parse_segment_file(bytes(bad))  # strict mode still refuses
        self.assertEqual(len(ble.parse_segment_file(bytes(bad), strict=False)[1]), 100)

    def test_partial_write_left_in_the_middle(self):
        data = self.head + self.fr[0] + self.fr[1][:40] + self.fr[1] + self.fr[2]
        _, rows, gaps = ble.read_segment_file(data)
        self.assertEqual(len(rows), 150)
        self.assertEqual([(g['bytes'], g['kind']) for g in gaps], [(40, 'bad_frame')])

    def test_wrong_length_prefix(self):
        bad = bytearray(self.data)
        bad[len(self.head) + len(self.fr[0])] ^= 0x01
        _, rows, gaps = ble.read_segment_file(bytes(bad))
        self.assertEqual((len(rows), len(gaps)), (100, 1))

    def test_torn_tail(self):
        _, rows, gaps = ble.read_segment_file(self.data[:-7])
        self.assertEqual(len(rows), 100)
        self.assertEqual(len(gaps), 1)
        self.assertEqual((gaps[0]['kind'], gaps[0]['after_seq'], gaps[0]['before_seq']),
                         ('torn_tail', 199, None))
        _, rows, gaps = ble.read_segment_file(self.data + b'\xA5' * 33)
        self.assertEqual((len(rows), gaps[0]['kind'], gaps[0]['bytes']), (150, 'torn_tail', 33))
        self.assertTrue(ble.describe_gaps(gaps)[0].startswith('  gap: 33 bad bytes'))

    def test_bad_header_still_raises(self):
        bad = bytearray(self.data)
        bad[0] = ord('X')
        with self.assertRaises(ble.FrameError):
            ble.read_segment_file(bytes(bad))


if __name__ == '__main__':
    unittest.main()
