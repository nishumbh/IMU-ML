"""Host tests for the flash log sync part of tools/ble_share.py.

The record and header bytes are the same vectors firmware/knee_pod_s3/test/host/
test_pod_core.c checks the C encoders against (V_SEG_HEADER, V_REC_*), read from that
file so the two sides cannot drift. No radio and no bleak.
Run: python -m unittest discover -s tech/iot/tests -v
"""
import csv
import importlib.util
from pathlib import Path
import re
import struct
import tempfile
import unittest
import zlib

ROOT = Path(__file__).resolve().parents[3]
TOOLS = ROOT / 'tech/iot/tools'
spec = importlib.util.spec_from_file_location('ble_share', TOOLS / 'ble_share.py')
ble = importlib.util.module_from_spec(spec)
spec.loader.exec_module(ble)
cc = ble._codec()

C_TEST = ROOT / 'firmware/knee_pod_s3/test/host/test_pod_core.c'


def c_vector(name):
    text = C_TEST.read_text()
    m = re.search(r'static const uint8_t ' + name + r'\[\d+\] = \{(.*?)\};', text, re.S)
    if m is None:
        raise AssertionError(f'{name} not found in test_pod_core.c')
    return bytes(int(tok.strip(), 0) for tok in m.group(1).split(',') if tok.strip())


def header_bytes(role=1, counter=9, segment=0, n_ch=6, ash=3, gsh=1, first_seq=100):
    """Python packer for the 80-byte header (same layout as pod_seg_header_put)."""
    session = struct.pack('<I', counter) + b'\xA1\xB2\xC3\xD4'
    body = struct.pack('<4sBBH8sHBBIIHBBffH6h3hIHI6x', b'KPL1', 1, role, 80, session, segment,
                       n_ch, 0xFF, first_seq, first_seq * 20, 50, ash, gsh, 8192.0, 65.536, 0,
                       *([0] * 6), *([0] * 3), 0, 0, 0)
    return body + struct.pack('<I', zlib.crc32(body))


def make_segment(rows_counts, role=1, counter=9, segment=0, chunk=50):
    """Header + (len u16, chunk) frames, rounded like the pod's log writer."""
    out = bytearray(header_bytes(role, counter, segment, first_seq=rows_counts[0][0]))
    for i in range(0, len(rows_counts), chunk):
        part = rows_counts[i:i + chunk]
        rows = [cc.Row(seq, seq * 20, flags,
                       tuple(cc.round_shift(v, cc.channel_shift(c, 3, 1)) for c, v in enumerate(raw)))
                for seq, flags, raw in part]
        enc = cc.encode_chunk(rows, n_ch=6, accel_shift=3, gyro_shift=1)
        out += struct.pack('<H', len(enc)) + enc
    return bytes(out)


def sample_rows(n=120, first=100):
    return [(first + i, 0x08 if i == 60 else 0,
             tuple(((first + i) * 37 + c * 1000) % 20000 - 10000 for c in range(6)))
            for i in range(n)]


class SharedVectorTests(unittest.TestCase):
    def test_header_vector_matches_c(self):
        v = c_vector('V_SEG_HEADER')
        h = ble.parse_segment_header(v)
        self.assertEqual((h['role'], h['session_counter'], h['segment']), ('shank', 42, 3))
        self.assertEqual((h['first_seq'], h['first_t_ms'], h['sample_hz']), (1000, 20000, 50))
        self.assertEqual((h['n_ch'], h['accel_shift'], h['gyro_shift']), (6, 3, 1))
        self.assertEqual(h['exercise'], 'squat')
        self.assertEqual(h['accel_lsb_per_g'], 8192.0)
        self.assertAlmostEqual(h['gyro_lsb_per_dps'], 65.536, places=5)
        self.assertEqual(h['calib_version'], 1)
        self.assertEqual(h['calib_offset'], [1, -2, 3, 0, 0, -32768])
        self.assertEqual(h['gyro_bias'], [5, -6, 0])
        self.assertEqual((h['time_unix_s'], h['time_unix_ms'], h['time_t_ms']),
                         (1765000000, 500, 20000))

    def test_header_errors(self):
        v = bytearray(c_vector('V_SEG_HEADER'))
        with self.assertRaises(ble.FrameError):
            ble.parse_segment_header(bytes(v[:79]))
        bad = bytearray(v)
        bad[20] ^= 1
        with self.assertRaisesRegex(ble.FrameError, 'CRC'):
            ble.parse_segment_header(bytes(bad))
        bad = bytearray(v)
        bad[0] = ord('X')
        with self.assertRaisesRegex(ble.FrameError, 'magic'):
            ble.parse_segment_header(bytes(bad))

    def test_python_header_packer_matches_layout(self):
        h = ble.parse_segment_header(header_bytes(role=2, counter=7, segment=4))
        self.assertEqual((h['role'], h['session_counter'], h['segment']), ('shank', 7, 4))

    def test_storage_records_match_c(self):
        recs = ble.parse_stream(c_vector('V_REC_SEG') + c_vector('V_REC_SEGDATA') +
                                c_vector('V_REC_SEGEND') + c_vector('V_REC_ERROR') +
                                c_vector('V_REC_LISTEND') + c_vector('V_REC_OK'))
        seg, data, end, err, lend, ok = recs
        self.assertEqual(seg, {'type': 'seg', 'session': 42, 'segment': 3, 'size': 32768,
                               'first_seq': 1000, 'last_seq': 1999, 'acked': True})
        self.assertEqual(data, {'type': 'segdata', 'offset': 80, 'data': b'\xAA\xBB\xCC'})
        self.assertEqual(end, {'type': 'segend', 'session': 42, 'segment': 3, 'size': 32768,
                               'crc': 0x12345678})
        self.assertEqual((err['opcode'], err['reason'], err['session'], err['segment']),
                         (ble.CMD_DELETE, 'not_acked', 42, 3))
        self.assertEqual(lend, {'type': 'listend', 'count': 5})
        self.assertEqual(ok, {'type': 'ok', 'opcode': ble.CMD_ACK, 'session': 42, 'segment': 3})

    def test_record_lengths_are_checked(self):
        for rtype, n in ((ble.REC_SEG, 18), (ble.REC_SEGEND, 13), (ble.REC_ERROR, 9),
                         (ble.REC_LISTEND, 3), (ble.REC_OK, 6), (ble.REC_SEGDATA, 4),
                         (ble.REC_SEGDATA, 205)):
            with self.assertRaises(ble.FrameError, msg=f'type {rtype} len {n}'):
                ble.parse_record(rtype, bytes(n))
        # 200 data bytes is the largest SEGDATA, and it survives fragmentation.
        rec = bytes([ble.REC_SEGDATA, 204]) + struct.pack('<I', 7) + bytes(range(200))
        parser = ble.StreamParser()
        got = []
        for i in range(0, len(rec), 20):
            got += parser.feed(rec[i:i + 20])
        self.assertEqual(len(got), 1)
        self.assertEqual(got[0]['data'], bytes(range(200)))


class CommandTests(unittest.TestCase):
    def test_storage_opcodes(self):
        self.assertEqual(ble.command_list(), b'\x10')
        self.assertEqual(ble.command_read(42, 3, 80),
                         bytes([0x11, 42, 0, 0, 0, 3, 0, 80, 0, 0, 0]))
        self.assertEqual(len(ble.command_read(1, 1)), 11)
        self.assertEqual(ble.command_ack(42, 3), bytes([0x12, 42, 0, 0, 0, 3, 0]))
        self.assertEqual(ble.command_delete(42, 3), bytes([0x13, 42, 0, 0, 0, 3, 0]))
        with self.assertRaises(ValueError):
            ble.command_ack(1, 0x10000)
        with self.assertRaises(ValueError):
            ble.command_read(-1, 0)

    def test_time(self):
        self.assertEqual(ble.command_time(1765000000.25),
                         bytes([0x14]) + struct.pack('<IH', 1765000000, 250))
        self.assertEqual(ble.command_time(10.9999), bytes([0x14]) + struct.pack('<IH', 11, 0))
        self.assertEqual(len(ble.command_time()), 7)


class SegmentFileTests(unittest.TestCase):
    def test_roundtrip_within_rounding(self):
        src = sample_rows()
        data = make_segment(src)
        header, rows = ble.parse_segment_file(data)
        self.assertEqual(header['role'], 'thigh')
        self.assertEqual([r.seq for r in rows], [s for s, _, _ in src])
        self.assertEqual(rows[60].flags, 0x08)
        for r, (_, _, raw) in zip(rows, src):
            for c, (got, want) in enumerate(zip(r.raw, raw)):
                half = 4 if c < 3 else 1
                self.assertLessEqual(abs(got - want), half)

    def test_torn_or_corrupt_frames_are_refused(self):
        data = make_segment(sample_rows())
        with self.assertRaisesRegex(ble.FrameError, 'torn'):
            ble.parse_segment_file(data[:-5])
        with self.assertRaisesRegex(ble.FrameError, 'torn'):
            ble.parse_segment_file(data + b'\x01')
        bad = bytearray(data)
        bad[80 + 2 + 20] ^= 0x40  # inside the first chunk: its CRC fails
        with self.assertRaisesRegex(ble.FrameError, 'CRC'):
            ble.parse_segment_file(bytes(bad))
        # A header-only file is valid and has no rows.
        self.assertEqual(ble.parse_segment_file(header_bytes())[1], [])

    def test_format_mismatch(self):
        rows = [cc.Row(1, 20, 0, (0,) * 6)]
        enc = cc.encode_chunk(rows, n_ch=6, accel_shift=0, gyro_shift=0)
        data = header_bytes() + struct.pack('<H', len(enc)) + enc
        with self.assertRaisesRegex(ble.FrameError, 'header format'):
            ble.parse_segment_file(data)

    def test_csv(self):
        header, rows = ble.parse_segment_file(make_segment(sample_rows(10), role=2, counter=5))
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'x.csv'
            ble.write_segment_csv(path, header, rows)
            with open(path, newline='') as fh:
                got = list(csv.reader(fh))
        self.assertEqual(got[0], ['session', 'segment', 'seq', 't_ms', 'flags',
                                  's_ax', 's_ay', 's_az', 's_gx', 's_gy', 's_gz'])
        self.assertEqual(len(got), 11)
        self.assertEqual(got[1][:4], ['5', '0', '100', '2000'])

    def test_names_and_plan(self):
        self.assertEqual(ble.segment_basename(42, 3), '0000002a_0003')
        segs = [{'session': 9, 'segment': 1, 'acked': False},
                {'session': 8, 'segment': 4, 'acked': False},
                {'session': 9, 'segment': 0, 'acked': True}]
        self.assertEqual([(s['session'], s['segment']) for s in ble.segments_to_sync(segs)],
                         [(8, 4), (9, 1)])


def segdata_records(data, start=0, piece=200):
    return [{'type': 'segdata', 'offset': off, 'data': data[off:off + piece]}
            for off in range(start, len(data), piece)]


class SegmentReaderTests(unittest.TestCase):
    def setUp(self):
        self.file = make_segment(sample_rows())
        self.end = {'type': 'segend', 'session': 9, 'segment': 0, 'size': len(self.file),
                    'crc': zlib.crc32(self.file)}

    def test_full_read(self):
        r = ble.SegmentReader(9, 0)
        for rec in segdata_records(self.file):
            self.assertEqual(r.feed(rec), 'reading')
        self.assertEqual(r.feed({'type': 'segend', 'session': 9, 'segment': 1, 'size': 0,
                                 'crc': 0}), 'reading')  # other segment: ignored
        self.assertEqual(r.feed(self.end), 'done')
        self.assertEqual(bytes(r.data), self.file)

    def test_resume_from_partial(self):
        cut = 333
        r = ble.SegmentReader(9, 0, self.file[:cut])
        for rec in segdata_records(self.file, start=cut):
            r.feed(rec)
        self.assertEqual(r.feed(self.end), 'done')
        self.assertEqual(bytes(r.data), self.file)

    def test_offset_jump_size_and_crc(self):
        recs = segdata_records(self.file)
        r = ble.SegmentReader(9, 0)
        r.feed(recs[0])
        self.assertEqual(r.feed(recs[2]), 'bad')
        r = ble.SegmentReader(9, 0)
        for rec in recs[:-1]:
            r.feed(rec)
        self.assertEqual(r.feed(self.end), 'bad')
        self.assertIn('size', r.message)
        r = ble.SegmentReader(9, 0)
        for rec in recs:
            r.feed(rec)
        self.assertEqual(r.feed(dict(self.end, crc=self.end['crc'] ^ 1)), 'bad')

    def test_pod_error(self):
        r = ble.SegmentReader(9, 0)
        self.assertEqual(r.feed({'type': 'error', 'opcode': ble.CMD_READ, 'code': 2,
                                 'reason': 'not_sealed', 'session': 9, 'segment': 0}), 'error')
        self.assertEqual(r.message, 'not_sealed')


class ParserTests(unittest.TestCase):
    def test_new_commands_parse(self):
        p = ble.build_parser()
        a = p.parse_args(['sync', '--address', 'AA', '--out', '/tmp/x'])
        self.assertEqual((a.command, a.out), ('sync', '/tmp/x'))
        a = p.parse_args(['delete', '--address', 'AA', '--session', '0x2a', '--segment', '3'])
        self.assertEqual((a.session, a.segment), (42, 3))
        self.assertEqual(p.parse_args(['time', '--address', 'AA']).command, 'time')
        self.assertNotIn('bleak', ble.__dict__)


if __name__ == '__main__':
    unittest.main()
