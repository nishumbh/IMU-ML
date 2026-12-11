"""Host tests for tools/chunk_codec.py (codec v2), checked against the C codec.

The vectors come from firmware/knee_pod_s3/test/host/chunk_vectors.h, which
gen_chunk_vectors.c writes with pod_chunk_encode. The Python encoder must reproduce
those bytes exactly, and the Python decoder must return the same rows and format.
Run: python -m unittest discover -s tech/iot/tests -p 'test_chunk_codec.py' -v
"""
import importlib.util
from pathlib import Path
import random
import re
import struct
import unittest
import zlib

ROOT = Path(__file__).resolve().parents[3]
spec = importlib.util.spec_from_file_location('chunk_codec', ROOT / 'tech/iot/tools/chunk_codec.py')
cc = importlib.util.module_from_spec(spec)
spec.loader.exec_module(cc)

VECTORS = ROOT / 'firmware/knee_pod_s3/test/host/chunk_vectors.h'


def _array(text, name):
    m = re.search(r'static const \w+ ' + name + r'\[\] = \{(.*?)\};', text, re.S)
    if m is None:
        raise AssertionError(f'{name} not found in chunk_vectors.h')
    return [int(tok.strip().rstrip('uU'), 0) for tok in m.group(1).split(',') if tok.strip()]


def load_vectors():
    text = VECTORS.read_text()
    counts = _array(text, 'CV_N')
    nch = _array(text, 'CV_NCH')
    ash = _array(text, 'CV_ASH')
    gsh = _array(text, 'CV_GSH')
    blen = _array(text, 'CV_BLEN')
    seqs = _array(text, 'CV_SEQ')
    ts = _array(text, 'CV_T')
    flags = _array(text, 'CV_FLAGS')
    raw = _array(text, 'CV_RAW')
    blob = bytes(_array(text, 'CV_BYTES'))
    cases = []
    row_off = raw_off = byte_off = 0
    for n, c, a, g, b in zip(counts, nch, ash, gsh, blen):
        rows = [cc.Row(seqs[row_off + i], ts[row_off + i], flags[row_off + i],
                       tuple(raw[raw_off + i * c:raw_off + (i + 1) * c]))
                for i in range(n)]
        cases.append((cc.Chunk(rows, c, a, g), blob[byte_off:byte_off + b]))
        row_off += n
        raw_off += n * c
        byte_off += b
    rounding = list(zip(_array(text, 'CV_ROUND_IN'), _array(text, 'CV_ROUND_K'),
                        _array(text, 'CV_ROUND_OUT')))
    return cases, rounding


CASES, ROUNDING = load_vectors()


def recrc(data):
    """Return data with a CRC recomputed over its body, as the C tests do."""
    body = bytes(data[:-4]) if len(data) >= 4 else bytes(data)
    return body + struct.pack('<I', zlib.crc32(body))


def make_chunk(n, n_ch, bits, flags=0, ash=0, gsh=0, pre=b'', extra=0):
    """Hand-made chunk like make_chunk() in test_pod_core.c: bits is a '0'/'1' string."""
    bits = bits.replace(' ', '')
    bits += '0' * (-len(bits) % 8)
    payload = bytes(int(bits[i:i + 8], 2) for i in range(0, len(bits), 8))
    body = struct.pack('<BIIBBBBB', cc.MAGIC, 7, 140, n, n_ch, flags, ash, gsh)
    body += bytes(pre) + payload + bytes(extra)
    return body + struct.pack('<I', zlib.crc32(body))


def b(v, width):
    return format(v, f'0{width}b')


def encode(chunk):
    return cc.encode_chunk(chunk.rows, chunk.n_ch, chunk.accel_shift, chunk.gyro_shift)


class ChunkVectorTests(unittest.TestCase):
    def test_crc_check_value(self):
        self.assertEqual(zlib.crc32(b'123456789'), 0xCBF43926)

    def test_vectors_present(self):
        self.assertEqual(len(CASES), 7)
        self.assertEqual([len(c.rows) for c, _ in CASES], [50, 50, 1, 50, 50, 50, 37])
        self.assertEqual([c.n_ch for c, _ in CASES], [6, 12, 12, 12, 6, 1, 12])

    def test_encoder_matches_c_bytes(self):
        for k, (chunk, expected) in enumerate(CASES):
            with self.subTest(case=k):
                self.assertEqual(encode(chunk), expected)

    def test_decoder_matches_c_rows(self):
        for k, (chunk, data) in enumerate(CASES):
            with self.subTest(case=k):
                self.assertEqual(cc.decode_chunk(data), chunk)

    def test_rounding_matches_c(self):
        self.assertGreater(len(ROUNDING), 100)
        for v, k, out in ROUNDING:
            with self.subTest(v=v, k=k):
                self.assertEqual(cc.round_shift(v, k), out)

    def test_rounding_edges(self):
        self.assertEqual(cc.round_shift(12, 3), 2)
        self.assertEqual(cc.round_shift(-12, 3), -1)
        self.assertEqual(cc.round_shift(-13, 3), -2)
        self.assertEqual(cc.round_shift(32767, 3), 4095)
        self.assertEqual(cc.round_shift(-32768, 3), -4096)
        self.assertEqual(cc.unround(4095, 3), 32760)
        self.assertEqual(cc.unround(5000, 3), 32767)
        for k in range(16):
            for v in range(-32768, 32768, 7):
                r = cc.round_shift(v, k)
                self.assertTrue(-(32768 >> k) <= r <= 32767 >> k)

    def test_gap_and_link_loss_preserved(self):
        rows = cc.decode_chunk(CASES[1][1]).rows
        self.assertEqual(rows[19].seq, 219)
        self.assertEqual(rows[20].seq, 222)  # two rows missing before row 20
        self.assertEqual(rows[30].flags, 0x01)  # LINK_LOSS
        self.assertEqual(rows[41].flags, 0x05)
        self.assertEqual(rows[31].flags, 0)

    def test_k_extremes(self):
        # Full-scale swings pick k = 15; the one-channel escape case picks k = 0.
        self.assertEqual(CASES[3][1][14 + 50 + 98] >> 4, 15)
        self.assertEqual(CASES[5][1][14 + 98] >> 4, 0)

    def test_sizes(self):
        self.assertLess(len(CASES[0][1]), 50 * 12)  # one pod beats raw int16
        self.assertLess(len(CASES[4][1]), len(CASES[0][1]))  # rounding helps

    def test_counts_reconstruct(self):
        chunk = cc.decode_chunk(CASES[4][1])
        self.assertEqual((chunk.accel_shift, chunk.gyro_shift), (3, 1))
        full = cc.counts(chunk)
        self.assertEqual(full[0].raw[0], chunk.rows[0].raw[0] * 8)
        self.assertEqual(full[0].raw[3], chunk.rows[0].raw[3] * 2)
        self.assertEqual(cc.counts(cc.decode_chunk(CASES[0][1])), CASES[0][0].rows)


class ChunkRoundTripTests(unittest.TestCase):
    def test_random_round_trip(self):
        rng = random.Random(7)
        for _ in range(300):
            n = rng.randint(1, 50)
            n_ch = rng.choice([6, 12, rng.randint(1, 12)])
            ash, gsh = rng.choice([(0, 0), (3, 1)])
            seq = rng.randrange(1 << 32)
            t = rng.randrange(1 << 32)
            cur = [rng.randint(-32768, 32767) for _ in range(n_ch)]
            rows = []
            for i in range(n):
                if i:
                    seq = (seq + (rng.randint(1, 1000) if rng.random() < 0.06 else 1)) & 0xFFFFFFFF
                    t = (t + rng.choice([20, 20, 20, rng.randrange(5000)])) & 0xFFFFFFFF
                flags = rng.randrange(8) if rng.random() < 0.1 else 0
                cur = [max(-32768, min(32767, v + rng.randint(-20, 20)))
                       if rng.random() < 0.75 else rng.randint(-32768, 32767) for v in cur]
                raw = tuple(cc.round_shift(v, cc.channel_shift(c, ash, gsh))
                            for c, v in enumerate(cur))
                rows.append(cc.Row(seq, t, flags, raw))
            data = cc.encode_chunk(rows, n_ch, ash, gsh)
            self.assertLessEqual(len(data), cc.MAX_BYTES)
            self.assertEqual(cc.decode_chunk(data), cc.Chunk(rows, n_ch, ash, gsh))

    def test_full_scale_alternating(self):
        rows = [cc.Row(i, 20 * i, 0, tuple(32767 if (i + c) & 1 else -32768 for c in range(12)))
                for i in range(50)]
        data = cc.encode_chunk(rows)
        self.assertEqual(cc.decode_chunk(data).rows, rows)

    def test_encoder_rejects_bad_arguments(self):
        row = cc.Row(0, 0, 0, (0,) * 6)
        for args, code in (([], cc.ERR_ARG), ([row] * 51, cc.ERR_ARG)):
            with self.assertRaises(cc.ChunkError) as ctx:
                cc.encode_chunk(args, 6)
            self.assertEqual(ctx.exception.code, code)
        for kw in ({'n_ch': 13}, {'n_ch': 0}, {'accel_shift': 16}):
            with self.assertRaises(cc.ChunkError) as ctx:
                cc.encode_chunk([row], **kw)
            self.assertEqual(ctx.exception.code, cc.ERR_ARG)
        with self.assertRaises(cc.ChunkError) as ctx:
            cc.encode_chunk([cc.Row(0, 0, 0, (4096, 0, 0, 0, 0, 0))], 6, 3, 1)
        self.assertEqual(ctx.exception.code, cc.ERR_RANGE)
        cc.encode_chunk([cc.Row(0, 0, 0, (4095, -4096, 0, 16383, -16384, 0))], 6, 3, 1)


class ChunkRejectTests(unittest.TestCase):
    def assertRaisesCode(self, code, data, max_rows=50):
        with self.assertRaises(cc.ChunkError) as ctx:
            cc.decode_chunk(data, max_rows)
        self.assertEqual(ctx.exception.code, code)

    def test_bad_crc_rejected_for_every_byte(self):
        data = CASES[0][1]
        for j in range(len(data)):
            bad = bytearray(data)
            bad[j] ^= 0x10
            self.assertRaisesCode(cc.ERR_CRC, bytes(bad))

    def test_truncation_with_valid_crc_rejected(self):
        for _, data in CASES:
            for k in range(cc.HEADER_SIZE, len(data) - 4):
                self.assertRaisesCode(cc.ERR_TRUNC, recrc(data[:k] + b'\0\0\0\0'))

    def test_short_input_rejected(self):
        self.assertRaisesCode(cc.ERR_TRUNC, b'')
        self.assertRaisesCode(cc.ERR_TRUNC, bytes(17))

    def test_header_checks(self):
        data = CASES[0][1]
        for at, v, code in ((9, 0, cc.ERR_COUNT), (9, 51, cc.ERR_COUNT),
                            (0, 1, cc.ERR_FORMAT), (10, 0, cc.ERR_FORMAT),
                            (10, 13, cc.ERR_FORMAT), (12, 16, cc.ERR_FORMAT),
                            (13, 255, cc.ERR_FORMAT), (10, 12, cc.ERR_TRUNC)):
            bad = bytearray(data)
            bad[at] = v
            with self.subTest(at=at, v=v):
                self.assertRaisesCode(code, recrc(bytes(bad)))
        self.assertRaisesCode(cc.ERR_COUNT, data, max_rows=49)

    def test_rice_paths(self):
        z = '0' * 24
        self.assertEqual(cc.decode_chunk(make_chunk(1, 1, '0000' + '0' * 23 + '1')).rows[0].raw, (-12,))
        self.assertEqual(cc.decode_chunk(make_chunk(1, 1, '0000' + z + b(24, 18))).rows[0].raw, (12,))
        self.assertRaisesCode(cc.ERR_CODE, make_chunk(1, 1, '0000' + z + b(23, 18)))
        self.assertRaisesCode(cc.ERR_TRUNC, make_chunk(1, 1, '0000' + z + '0' * 10))
        self.assertRaisesCode(cc.ERR_TRUNC, make_chunk(1, 1, '0000' + '0' * 12))
        self.assertRaisesCode(cc.ERR_CODE, make_chunk(1, 1, '0000' + '0' * 200))
        self.assertRaisesCode(cc.ERR_RANGE, make_chunk(1, 1, '0000' + z + b(0x3FFFF, 18)))
        self.assertEqual(cc.decode_chunk(make_chunk(1, 1, '0000' + z + b(65535, 18))).rows[0].raw,
                         (-32768,))
        self.assertRaisesCode(cc.ERR_RANGE, make_chunk(1, 1, '0000' + z + b(65536, 18)))
        self.assertEqual(cc.decode_chunk(make_chunk(1, 1, '0000' + z + b(8190, 18), ash=3))
                         .rows[0].raw, (4095,))
        self.assertRaisesCode(cc.ERR_RANGE, make_chunk(1, 1, '0000' + z + b(8192, 18), ash=3))
        self.assertEqual(cc.decode_chunk(make_chunk(1, 1, '1111' + '1' + b(0x7FFF, 15))).rows[0].raw,
                         (-16384,))
        self.assertRaisesCode(cc.ERR_RANGE, make_chunk(1, 1, '1111' + '0' * 23 + '1' + '0' * 15))
        self.assertRaisesCode(cc.ERR_CODE, make_chunk(1, 1, '1111' + z + b(0x3FFFF, 18)))
        self.assertRaisesCode(cc.ERR_TRUNC, make_chunk(1, 1, ''))
        self.assertRaisesCode(cc.ERR_TRAILING, make_chunk(1, 1, '0000 1 001'))
        self.assertRaisesCode(cc.ERR_TRAILING, make_chunk(1, 1, '0000 1', extra=1))
        rows = cc.decode_chunk(make_chunk(3, 1, '0000' + '0' * 20 + '1' + '0' * 6 + '1' +
                                          '0' * 8 + '1', pre=bytes([1, 20, 1, 20]))).rows
        self.assertEqual([r.raw[0] for r in rows], [10, 13, 20])
        self.assertEqual([r.seq for r in rows], [7, 8, 9])

    def test_flags_and_varints(self):
        self.assertEqual(cc.decode_chunk(make_chunk(1, 1, '0000 1', flags=2, pre=b'\x02'))
                         .rows[0].flags, 2)
        self.assertRaisesCode(cc.ERR_FLAGS, make_chunk(1, 1, '0000 1', flags=1, pre=b'\x02'))
        self.assertRaisesCode(cc.ERR_VARINT, make_chunk(2, 1, '0000 1 1', pre=b'\x80\x00\x14'))
        self.assertRaisesCode(cc.ERR_VARINT,
                              make_chunk(2, 1, '0000 1 1', pre=b'\x80\x80\x80\x80\x80\x01'))
        self.assertRaisesCode(cc.ERR_VARINT,
                              make_chunk(2, 1, '0000 1 1', pre=b'\xff\xff\xff\xff\x1f\x14'))
        rows = cc.decode_chunk(make_chunk(2, 1, '0000 1 1', pre=b'\xff\xff\xff\xff\x0f\x14')).rows
        self.assertEqual((rows[1].seq, rows[1].t_ms), (6, 160))

    def test_random_mutations_never_escape_chunk_error(self):
        rng = random.Random(11)
        seeds = [data for _, data in CASES]
        for it in range(2000):
            data = bytearray(rng.choice(seeds))
            mode = it % 5
            if mode == 0:
                for _ in range(rng.randint(1, 3)):
                    data[rng.randrange(len(data) - 4)] ^= 1 << rng.randrange(8)
                data = bytearray(recrc(data))
            elif mode == 1:
                data = bytearray(recrc(bytes(data[:rng.randrange(len(data) + 1)])))
            elif mode == 2:
                for h in range(cc.HEADER_SIZE):
                    if rng.random() < 0.3:
                        data[h] = rng.randrange(256)
                data = bytearray(recrc(data))
            elif mode == 3:
                for j in range(cc.HEADER_SIZE, len(data) - 4):
                    if rng.random() < 0.5:
                        data[j] = rng.randrange(256)
                data = bytearray(recrc(data))
            else:
                data = bytearray(rng.randrange(256) for _ in range(rng.randrange(120)))
            try:
                chunk = cc.decode_chunk(bytes(data), rng.randint(0, 52))
            except cc.ChunkError as exc:
                self.assertLess(exc.code, 0)
            else:
                self.assertTrue(1 <= len(chunk.rows) <= 50)


class MeasureTests(unittest.TestCase):
    def test_demo_csv_measures_below_ble_baseline(self):
        csv_path = ROOT / 'data/interim/two_imu_demo.csv'
        total_bytes, total_rows, clipped, _ = cc.measure_csv(csv_path)
        self.assertEqual(total_rows, 500)
        self.assertEqual(clipped, 0)
        self.assertLess(total_bytes / (total_rows / 50), cc.BLE_ROW_BYTES * 50)


if __name__ == '__main__':
    unittest.main()
