"""Host tests for tools/ble_share.py: frame parsing, gap detection, commands, CSV.

No radio and no bleak: the pure functions are the whole point of these tests.
Run: python -m unittest discover -s tech/iot/tests -v
"""
import csv
import importlib.util
from pathlib import Path
import struct
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('ble_share', ROOT / 'tools/ble_share.py')
ble = importlib.util.module_from_spec(spec)
spec.loader.exec_module(ble)

# The same 35 bytes the firmware host test (test/host/test_pod_core.c, V_BLE_ROW) checks
# pod_ble_put_row() against: seq 0x01020304, t_ms 10, flags 2, raw[0]=0x1234,
# raw[1]=-2, raw[11]=-32768, everything else zero.
V_BLE_ROW = bytes(
    [0x01, 0x21, 0x04, 0x03, 0x02, 0x01, 0x0A, 0x00, 0x00, 0x00, 0x02, 0x34, 0x12, 0xFE, 0xFF]
    + [0x00] * 18
    + [0x00, 0x80]
)


def row(seq, raw0=0, t_ms=None, flags=0):
    payload = struct.pack('<II', seq, seq * 20 if t_ms is None else t_ms) + bytes([flags])
    payload += struct.pack('<12h', raw0, *([0] * 11))
    return bytes([ble.REC_ROW, len(payload)]) + payload


def gap(first, count, reason):
    payload = struct.pack('<II', first, count) + bytes([reason])
    return bytes([ble.REC_GAP, len(payload)]) + payload


def end(next_seq):
    payload = struct.pack('<I', next_seq)
    return bytes([ble.REC_END, len(payload)]) + payload


def event(seq, code):
    payload = struct.pack('<I', seq) + bytes([code])
    return bytes([ble.REC_EVENT, len(payload)]) + payload


class StreamParsingTests(unittest.TestCase):
    def test_row_matches_firmware_vector(self):
        (rec,) = ble.parse_stream(V_BLE_ROW)
        self.assertEqual(rec['type'], 'row')
        self.assertEqual(rec['seq'], 0x01020304)
        self.assertEqual(rec['t_ms'], 10)
        self.assertEqual(rec['flags'], 0x02)
        self.assertEqual(rec['raw'][0], 0x1234)
        self.assertEqual(rec['raw'][1], -2)
        self.assertEqual(rec['raw'][11], -32768)
        self.assertEqual(len(rec['raw']), 12)

    def test_fragments_of_any_size_give_the_same_records(self):
        blob = row(1) + gap(2, 3, ble.GAP_AGED) + event(5, 2) + V_BLE_ROW + end(9)
        whole = ble.parse_stream(blob)
        for size in (1, 2, 3, 7, 20, 23):
            with self.subTest(fragment=size):
                parser = ble.StreamParser()
                got = []
                for i in range(0, len(blob), size):
                    got.extend(parser.feed(blob[i:i + size]))
                self.assertEqual(got, whole)
                self.assertEqual(parser.pending_bytes, 0)

    def test_bad_frames_are_refused(self):
        bad_row = bytes([ble.REC_ROW, 32]) + bytes(32)
        with self.assertRaises(ble.FrameError):
            ble.parse_stream(bad_row)
        with self.assertRaises(ble.FrameError):
            ble.parse_stream(bytes([0x7F, 0]))  # unknown type
        with self.assertRaises(ble.FrameError):
            ble.parse_stream(row(1) + b'\x01')  # trailing partial record

    def test_incomplete_record_waits_for_more_bytes(self):
        parser = ble.StreamParser()
        self.assertEqual(parser.feed(V_BLE_ROW[:10]), [])
        self.assertEqual(parser.pending_bytes, 10)
        self.assertEqual(len(parser.feed(V_BLE_ROW[10:])), 1)


class GapDetectionTests(unittest.TestCase):
    def test_clean_stream_has_no_gaps(self):
        records = ble.parse_stream(b''.join(row(s) for s in range(5)) + end(5))
        entries, summary = ble.assemble(records, 0)
        self.assertEqual([e['seq'] for e in entries], [0, 1, 2, 3, 4])
        self.assertEqual(summary['missing'], {})
        self.assertEqual(summary['next_seq'], 5)
        self.assertFalse(summary['truncated'])

    def test_pod_gap_record_is_written_as_a_gap_row(self):
        blob = row(0) + row(1) + row(2) + gap(3, 4, ble.GAP_AGED) + row(7) + end(8)
        entries, summary = ble.assemble(ble.parse_stream(blob), 0)
        gaps = [e for e in entries if e['record'] == 'gap']
        self.assertEqual(gaps, [{'record': 'gap', 'seq': 3, 'gap_count': 4,
                                 'gap_reason': 'aged_out'}])
        self.assertEqual(summary['missing'], {'aged_out': 4})
        self.assertEqual(summary['rows'], 4)

    def test_silent_jump_is_detected_by_the_host(self):
        blob = row(0) + row(1) + row(4) + end(5)
        entries, summary = ble.assemble(ble.parse_stream(blob), 0)
        gaps = [e for e in entries if e['record'] == 'gap']
        self.assertEqual(gaps, [{'record': 'gap', 'seq': 2, 'gap_count': 2,
                                 'gap_reason': 'not_received'}])
        self.assertEqual(summary['missing'], {'not_received': 2})

    def test_missing_rows_before_the_first_row_are_reported(self):
        blob = row(12) + row(13) + end(14)
        entries, summary = ble.assemble(ble.parse_stream(blob), 10)
        self.assertEqual(entries[0], {'record': 'gap', 'seq': 10, 'gap_count': 2,
                                      'gap_reason': 'not_received'})
        self.assertEqual(summary['missing'], {'not_received': 2})

    def test_duplicates_are_counted_and_dropped(self):
        blob = row(0) + row(1) + row(1) + row(2) + end(3)
        entries, summary = ble.assemble(ble.parse_stream(blob), 0)
        self.assertEqual([e['seq'] for e in entries if e['record'] == 'row'], [0, 1, 2])
        self.assertEqual(summary['duplicates'], 1)

    def test_gap_overlapping_known_rows_keeps_only_the_new_tail(self):
        blob = row(0) + row(1) + gap(0, 4, ble.GAP_AGED) + end(4)
        entries, summary = ble.assemble(ble.parse_stream(blob), 0)
        gaps = [e for e in entries if e['record'] == 'gap']
        self.assertEqual(gaps, [{'record': 'gap', 'seq': 2, 'gap_count': 2,
                                 'gap_reason': 'aged_out'}])
        self.assertEqual(summary['duplicates'], 0)

    def test_resume_point_and_truncation(self):
        _, summary = ble.assemble(ble.parse_stream(row(3) + end(4)), 3)
        self.assertEqual(summary['next_seq'], 4)
        _, summary = ble.assemble(ble.parse_stream(row(3)), 3)
        self.assertTrue(summary['truncated'])
        self.assertEqual(summary['next_seq'], 4)

    def test_end_before_start_keeps_the_requested_start(self):
        _, summary = ble.assemble(ble.parse_stream(end(50)), 100)
        self.assertEqual(summary['next_seq'], 50)

    def test_events_are_kept_in_order_with_exercise_names(self):
        blob = event(0, 1) + row(0) + event(1, 3) + row(1) + end(2)
        entries, summary = ble.assemble(ble.parse_stream(blob), 0)
        self.assertEqual([(e['record'], e['seq']) for e in entries],
                         [('event', 0), ('row', 0), ('event', 1), ('row', 1)])
        self.assertEqual(entries[2]['exercise'], 'gait')
        self.assertEqual(summary['events'], 2)


class CsvTests(unittest.TestCase):
    def test_csv_has_header_and_all_columns(self):
        blob = row(0, raw0=7) + gap(1, 2, ble.GAP_NOT_CAPTURED) + row(3) + end(4)
        entries, _ = ble.assemble(ble.parse_stream(blob), 0)
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'out.csv'
            ble.write_csv(path, entries)
            with path.open(newline='', encoding='utf-8') as fh:
                rows = list(csv.DictReader(fh))
            header = path.read_text(encoding='utf-8').splitlines()[0]
        self.assertEqual(header.split(','), ble.CSV_FIELDS)
        self.assertEqual(rows[0]['record'], 'row')
        self.assertEqual(rows[0]['t_ax'], '7')
        self.assertEqual(rows[1]['record'], 'gap')
        self.assertEqual(rows[1]['gap_count'], '2')
        self.assertEqual(rows[1]['gap_reason'], 'not_captured')
        self.assertEqual(rows[2]['seq'], '3')


class CommandTests(unittest.TestCase):
    def test_command_bytes(self):
        self.assertEqual(ble.command_start(), bytes([0x01]))
        self.assertEqual(ble.command_stop(), bytes([0x02]))
        self.assertEqual(ble.command_exercise('extension'), bytes([0x03, 0x02]))
        self.assertEqual(ble.command_exercise('none'), bytes([0x03, 0x00]))
        self.assertEqual(ble.command_stream(0x01020304), bytes([0x04, 0x04, 0x03, 0x02, 0x01]))

    def test_bad_commands_are_refused(self):
        with self.assertRaises(ValueError):
            ble.command_exercise('running')
        with self.assertRaises(ValueError):
            ble.command_stream(-1)
        with self.assertRaises(ValueError):
            ble.command_stream(1 << 32)

    def test_passkey_format(self):
        self.assertEqual(ble.check_passkey(' 012345 '), '012345')
        for bad in ('12345', '1234567', 'abcdef', ''):
            with self.subTest(value=bad), self.assertRaises(ValueError):
                ble.check_passkey(bad)


def status_bytes(**over):
    """Status v3 (80 B); version=2 builds the older 48-byte v2 layout."""
    fields = {
        'version': 3, 'state': 1, 'exercise': 3, 'flags': 0x03, 'fw_major': 1, 'fw_minor': 0,
        'battery_mv': 3900, 'samples': 1000, 'link_loss': 4, 'oldest': 500, 'next': 1500,
        'stored': 65536, 'free': 2000000, 'counter': 42, 'overwritten': 1, 'drops': 2,
        'unsynced': 3, 'log_flags': 0x03,
        'timing': (45000, 120, 3, 17, 2, 9000, 52000, 31000),
    }
    fields.update(over)
    out = bytes([fields['version'], fields['state'], fields['exercise'], fields['flags'],
                 fields['fw_major'], fields['fw_minor']])
    out += struct.pack('<HIIII', fields['battery_mv'], fields['samples'], fields['link_loss'],
                       fields['oldest'], fields['next'])
    out += struct.pack('<IIIIIHBx', fields['stored'], fields['free'], fields['counter'],
                       fields['overwritten'], fields['drops'], fields['unsynced'],
                       fields['log_flags'])
    if fields['version'] != 2:
        out += struct.pack('<8I', *fields['timing'])
    return out


class StatusTests(unittest.TestCase):
    def test_status_decodes(self):
        st = ble.decode_status(status_bytes())
        self.assertEqual(st['state'], 'recording')
        self.assertEqual(st['exercise'], 'gait')
        self.assertTrue(st['imu_ok'] and st['config_ok'] and not st['stream_busy'])
        self.assertEqual(st['firmware'], '1.0')
        self.assertAlmostEqual(st['battery_v'], 3.9)
        self.assertEqual(st['window_oldest'], 500)
        self.assertEqual(st['window_next'], 1500)
        self.assertEqual(len(status_bytes()), 80)
        self.assertTrue(st['log_mounted'] and st['log_segment_open'])
        self.assertEqual((st['stored_bytes'], st['free_bytes'], st['session_counter']),
                         (65536, 2000000, 42))
        self.assertEqual((st['overwritten_unsynced'], st['log_drops'], st['unsynced_segments']),
                         (1, 2, 3))
        self.assertEqual((st['tick_late_max_us'], st['tick_late_total_ms'], st['tick_late_count']),
                         (45000, 120, 3))
        self.assertEqual((st['pair_timeouts'], st['pair_late']), (17, 2))
        self.assertEqual((st['log_write_max_us'], st['log_sync_max_us'], st['log_fs_max_us']),
                         (9000, 52000, 31000))

    def test_v2_status_still_decodes(self):
        st = ble.decode_status(status_bytes(version=2))
        self.assertEqual(st['session_counter'], 42)
        self.assertNotIn('tick_late_max_us', st)

    def test_empty_window_is_oldest_equal_next(self):
        # One rule on both sides (pod_hist_oldest): empty exactly when oldest == next.
        st = ble.decode_status(status_bytes(oldest=1234, next=1234))
        self.assertTrue(st['window_empty'])
        self.assertEqual((st['window_oldest'], st['window_next']), (1234, 1234))
        st = ble.decode_status(status_bytes(oldest=0, next=0))  # boot: empty, not "no oldest"
        self.assertTrue(st['window_empty'] and st['window_oldest'] == 0)
        self.assertFalse(ble.decode_status(status_bytes())['window_empty'])  # 500..1500

    def test_wrong_length_or_version_is_refused(self):
        with self.assertRaises(ble.FrameError):
            ble.decode_status(status_bytes()[:20])
        with self.assertRaises(ble.FrameError):
            ble.decode_status(status_bytes(version=1))
        with self.assertRaises(ble.FrameError):
            ble.decode_status(status_bytes()[:24])  # a v1-sized status
        with self.assertRaises(ble.FrameError):
            ble.decode_status(status_bytes()[:48])  # v3 cut to the v2 length
        with self.assertRaises(ble.FrameError):
            ble.decode_status(status_bytes(version=2) + bytes(32))  # v2 with v3 length
        with self.assertRaises(ble.FrameError):
            ble.decode_status(b'')


class NoRadioImportTests(unittest.TestCase):
    def test_module_does_not_import_bleak_at_load(self):
        # bleak is imported lazily by the radio commands only.
        self.assertNotIn('bleak', ble.__dict__)
        self.assertEqual(len(ble.parse_stream(V_BLE_ROW)), 1)


if __name__ == '__main__':
    unittest.main()
