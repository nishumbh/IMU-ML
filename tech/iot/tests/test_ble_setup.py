"""Host tests for the setup part of tools/ble_share.py: the PROVISION blob, GETINFO, CAL
and MARK records and the setup commands.

The blob and record bytes are the vectors firmware/knee_pod_s3/test/host/test_pod_core.c
checks the C encoders against (V_PROV_BLOB, V_REC_INFO, V_REC_CAL, V_REC_MARK), read from
that file so the two sides cannot drift. No radio and no bleak.
Run: python -m unittest discover -s tech/iot/tests -v
"""
import contextlib
import importlib.util
import io
import json
import os
from pathlib import Path
import re
import stat
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
spec = importlib.util.spec_from_file_location('ble_share', ROOT / 'tech/iot/tools/ble_share.py')
ble = importlib.util.module_from_spec(spec)
spec.loader.exec_module(ble)

C_TEST = ROOT / 'firmware/knee_pod_s3/test/host/test_pod_core.c'
POD_CORE_H = ROOT / 'firmware/knee_pod_s3/lib/pod_core/include/pod_core.h'


def c_vector(name):
    text = C_TEST.read_text()
    m = re.search(r'static const uint8_t ' + name + r'\[\d+\] = \{(.*?)\};', text, re.S)
    if m is None:
        raise AssertionError(f'{name} not found in test_pod_core.c')
    return bytes(int(tok.strip(), 0) for tok in m.group(1).split(',') if tok.strip())


def c_define(name):
    m = re.search(r'#define ' + name + r' (0x[0-9A-Fa-f]+|\d+)u?\b', POD_CORE_H.read_text())
    if m is None:
        raise AssertionError(f'{name} not found in pod_core.h')
    return int(m.group(1), 0)


THIGH_MAC = bytes([0x24, 0x6F, 0x28, 0, 0, 1])
SHANK_MAC = bytes([0x24, 0x6F, 0x28, 0, 0, 2])
PMK = bytes(range(1, 17))
LMK = bytes(range(0x21, 0x31))


class ProvisionBlobTests(unittest.TestCase):
    def test_blob_matches_c(self):
        blob = ble.pack_provision_blob('thigh', 6, PMK, LMK, THIGH_MAC, SHANK_MAC)
        self.assertEqual(blob, c_vector('V_PROV_BLOB'))
        self.assertEqual(len(blob), ble.PROV_BLOB_LEN)
        self.assertEqual(ble.PROV_BLOB_LEN, c_define('POD_PROV_BLOB_LEN'))

    def test_both_blobs_differ_only_in_role(self):
        t = ble.pack_provision_blob('thigh', 6, PMK, LMK, THIGH_MAC, SHANK_MAC)
        s = ble.pack_provision_blob('shank', 6, PMK, LMK, THIGH_MAC, SHANK_MAC)
        self.assertEqual([i for i in range(len(t)) if t[i] != s[i]], [1])
        self.assertEqual(s[1], 2)

    def test_parse_roundtrip(self):
        fields = ble.parse_provision_blob(c_vector('V_PROV_BLOB'))
        self.assertEqual(fields, {'role': 'thigh', 'channel': 6, 'pmk': PMK, 'lmk': LMK,
                                  'thigh_mac': THIGH_MAC, 'shank_mac': SHANK_MAC})

    def test_invalid_blobs(self):
        good = c_vector('V_PROV_BLOB')
        bad = {
            'short': good[:-1],
            'long': good + b'\x00',
            'version': bytes([2]) + good[1:],
            'role': good[:1] + bytes([3]) + good[2:],
            'channel 0': good[:2] + bytes([0]) + good[3:],
            'channel 14': good[:2] + bytes([14]) + good[3:],
            'zero pmk': good[:3] + bytes(16) + good[19:],
            'zero lmk': good[:19] + bytes(16) + good[35:],
            'zero mac': good[:41] + bytes(6),
            'multicast': good[:35] + bytes([0x25]) + good[36:],
            'same macs': good[:41] + good[35:41],
        }
        for name, blob in bad.items():
            with self.subTest(case=name), self.assertRaises(ValueError):
                ble.parse_provision_blob(blob)

    def test_pack_checks(self):
        with self.assertRaises(ValueError):
            ble.pack_provision_blob('knee', 6, PMK, LMK, THIGH_MAC, SHANK_MAC)
        with self.assertRaises(ValueError):
            ble.pack_provision_blob('thigh', 0, PMK, LMK, THIGH_MAC, SHANK_MAC)
        with self.assertRaises(ValueError):
            ble.pack_provision_blob('thigh', 6, PMK[:15], LMK, THIGH_MAC, SHANK_MAC)
        with self.assertRaises(ValueError):
            ble.pack_provision_blob('thigh', 6, PMK, LMK, THIGH_MAC, THIGH_MAC)

    def test_command_and_length(self):
        blob = c_vector('V_PROV_BLOB')
        cmd = ble.command_provision(blob)
        self.assertEqual(len(cmd), c_define('POD_BLE_LEN_PROVISION'))
        self.assertEqual(cmd[0], c_define('POD_BLE_CMD_PROVISION'))
        self.assertLessEqual(len(cmd), c_define('POD_BLE_CONTROL_MAX'))
        with self.assertRaises(ValueError):
            ble.command_provision(blob[:-1])

    def test_generated_keys(self):
        pmk, lmk = ble.generate_keys()
        self.assertEqual((len(pmk), len(lmk)), (16, 16))
        self.assertTrue(any(pmk) and any(lmk))
        self.assertNotEqual(ble.generate_keys(), ble.generate_keys())

    def test_mac_text(self):
        self.assertEqual(ble.parse_mac('24:6F:28:00:00:01'), THIGH_MAC)
        self.assertEqual(ble.parse_mac('24-6f-28-00-00-02'), SHANK_MAC)
        self.assertEqual(ble.parse_mac('246f28000001'), THIGH_MAC)
        self.assertEqual(ble.format_mac(THIGH_MAC), '24:6f:28:00:00:01')
        for bad in ('24:6F:28:00:00', 'zz:6F:28:00:00:01', ''):
            with self.subTest(value=bad), self.assertRaises(ValueError):
                ble.parse_mac(bad)

    def test_pair_file(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, 'pair.json')
            pmk, lmk, created = ble.load_or_create_pair_file(path)
            self.assertTrue(created)
            self.assertEqual(stat.S_IMODE(os.stat(path).st_mode), 0o600)
            with open(path, encoding='utf-8') as fh:
                self.assertEqual(json.load(fh), {'pmk': pmk.hex(), 'lmk': lmk.hex()})
            self.assertEqual(ble.load_or_create_pair_file(path), (pmk, lmk, False))


class SetupRecordTests(unittest.TestCase):
    def test_info_matches_c(self):
        recs = ble.parse_stream(c_vector('V_REC_INFO'))
        self.assertEqual(len(recs), 1)
        info = recs[0]
        self.assertEqual(info['type'], 'info')
        self.assertEqual(info['role'], 'thigh')
        self.assertEqual(info['mac'], THIGH_MAC)
        self.assertEqual(info['firmware'], '1.3')
        self.assertTrue(info['provisioned'] and info['calibrated'])
        self.assertFalse(info['recording'] or info['pending_reboot'])
        self.assertEqual((info['calib_version'], info['session_counter']), (7, 42))

    def test_cal_matches_c(self):
        cal = ble.parse_stream(c_vector('V_REC_CAL'))[0]
        self.assertEqual(cal['type'], 'cal')
        self.assertTrue(cal['ok'])
        self.assertEqual(cal['status'], 'ok')
        self.assertEqual((cal['calib_version'], cal['samples']), (7, 250))
        self.assertEqual(cal['gyro_bias'], [-40, 25, 7])
        self.assertEqual(cal['accel_offset'], [-192, 3, -1])
        self.assertEqual(cal['accel_norm'], 8000.0)
        self.assertEqual(cal['gyro_std'], [1.5, 2.0, 2.5])
        self.assertEqual(cal['accel_std'], [12.0, 13.0, 14.0])
        self.assertEqual(cal['unix_s'], 1760000000)

    def test_cal_rejection_status(self):
        raw = bytearray(c_vector('V_REC_CAL'))
        raw[2] = 1  # status byte: gyro moving
        cal = ble.parse_stream(bytes(raw))[0]
        self.assertFalse(cal['ok'])
        self.assertEqual(cal['status'], 'gyro_moving')

    def test_mark_matches_c(self):
        mark = ble.parse_stream(c_vector('V_REC_MARK'))[0]
        self.assertEqual(mark, {'type': 'mark', 'session': 42, 'seq': 10000, 'kind': 'standing'})

    def test_record_lengths_checked(self):
        for name in ('V_REC_INFO', 'V_REC_CAL', 'V_REC_MARK'):
            raw = c_vector(name)
            short = bytes([raw[0], raw[1] - 1]) + raw[2:-1]
            with self.subTest(record=name), self.assertRaises(ble.FrameError):
                ble.parse_stream(short)

    def test_new_error_codes(self):
        payload = bytes([ble.CMD_PROVISION, 10]) + bytes(6)
        rec = ble.parse_stream(bytes([ble.REC_ERROR, len(payload)]) + payload)[0]
        self.assertEqual(rec['reason'], 'wrong_role')
        self.assertEqual(ble.ERROR_NAMES[11], 'not_still')

    def test_constants_match_c(self):
        for py, c in ((ble.REC_INFO, 'POD_BLE_REC_INFO'), (ble.REC_CAL, 'POD_BLE_REC_CAL'),
                      (ble.REC_MARK, 'POD_BLE_REC_MARK'), (ble.CMD_GETINFO, 'POD_BLE_CMD_GETINFO'),
                      (ble.CMD_CAL_STILL, 'POD_BLE_CMD_CAL_STILL'), (ble.CMD_MARK, 'POD_BLE_CMD_MARK'),
                      (ble.FLAG_MARK_ZERO, 'POD_FLAG_MARK_ZERO'),
                      (ble.FLAG_MARK_MARKER, 'POD_FLAG_MARK_MARKER'),
                      (ble.STATUS_LEN, 'POD_STATUS_LEN'), (ble.STATUS_VERSION, 'POD_STATUS_VERSION'),
                      (ble.CAL_MIN_SECONDS, 'POD_CAL_MIN_SECONDS'),
                      (ble.CAL_MAX_SECONDS, 'POD_CAL_MAX_SECONDS')):
            with self.subTest(name=c):
                self.assertEqual(py, c_define(c))


class MarkerInLogTests(unittest.TestCase):
    def test_python_decoder_reads_mark_flags(self):
        # A synced segment whose rows carry the MARK flags: the decoder needs no change.
        import struct
        import zlib
        cc = ble._codec()
        session = struct.pack('<I', 9) + bytes(4)
        body = struct.pack('<4sBBH8sHBBIIHBBffH6h3hIHI6x', b'KPL1', 1, 1, 80, session, 0, 6,
                           0xFF, 100, 2000, 50, 3, 1, 8192.0, 65.536, 0, *([0] * 9), 0, 0, 0)
        flags = {3: ble.FLAG_MARK_ZERO, 7: ble.FLAG_MARK_MARKER | ble.FLAG_LINK_LOSS}
        rows = [cc.Row(100 + i, (100 + i) * 20, flags.get(i, 0), (0, 0, 1024, 0, 0, 0))
                for i in range(10)]
        enc = cc.encode_chunk(rows, n_ch=6, accel_shift=3, gyro_shift=1)
        data = body + struct.pack('<I', zlib.crc32(body)) + struct.pack('<H', len(enc)) + enc
        _, got = ble.parse_segment_file(data)
        self.assertEqual({r.seq: r.flags for r in got if r.flags},
                         {103: ble.FLAG_MARK_ZERO, 107: ble.FLAG_MARK_MARKER | ble.FLAG_LINK_LOSS})


class SetupCommandTests(unittest.TestCase):
    def test_commands(self):
        self.assertEqual(ble.command_getinfo(), b'\x20')
        self.assertEqual(ble.command_cal_still(5), b'\x22\x05')
        self.assertEqual(ble.command_mark('standing'), b'\x23\x01')
        self.assertEqual(ble.command_mark('marker'), b'\x23\x02')
        for bad in (1, 11):
            with self.subTest(seconds=bad), self.assertRaises(ValueError):
                ble.command_cal_still(bad)
        with self.assertRaises(ValueError):
            ble.command_mark('zero')

    def test_cli_parses(self):
        p = ble.build_parser()
        a = p.parse_args(['provision', '--thigh', 'T', '--shank', 'S', '--channel', '11'])
        self.assertEqual((a.thigh, a.shank, a.channel), ('T', 'S', 11))
        a = p.parse_args(['provision', '--thigh', 'T', '--shank-mac', '24:6f:28:00:00:02',
                          '--pair-file', 'x.json'])
        self.assertEqual(a.shank_mac, '24:6f:28:00:00:02')
        self.assertEqual(p.parse_args(['calibrate', '--address', 'A']).seconds, 5)
        self.assertEqual(p.parse_args(['mark', '--address', 'A', '--kind', 'marker']).kind, 'marker')
        self.assertEqual(p.parse_args(['info', '--address', 'A']).command, 'info')
        for argv in (['provision', '--thigh', 'T'],
                     ['calibrate', '--address', 'A', '--seconds', '11'],
                     ['provision', '--thigh', 'T', '--shank', 'S', '--channel', '14']):
            with self.subTest(argv=argv), self.assertRaises(SystemExit), \
                    contextlib.redirect_stderr(io.StringIO()):
                p.parse_args(argv)

    def test_bleak_still_lazy(self):
        self.assertNotIn('bleak', ble.__dict__)


class ShankBleTests(unittest.TestCase):
    """Phase 2b: the shank serves the same service ("KneePod-S...") with fewer opcodes."""

    def test_role_from_name(self):
        self.assertEqual(ble.role_from_name('KneePod-T1A2B'), 'thigh')
        self.assertEqual(ble.role_from_name('KneePod-S00FF'), 'shank')
        for name in ('KneePod-', 'KneePod-X1234', 'Other-S1234', '', None):
            with self.subTest(name=name):
                self.assertIsNone(ble.role_from_name(name))

    def test_opcode_support(self):
        for op in (ble.CMD_GETINFO, ble.CMD_PROVISION, ble.CMD_CAL_STILL, ble.CMD_LIST,
                   ble.CMD_READ, ble.CMD_ACK, ble.CMD_DELETE, ble.CMD_TIME):
            self.assertTrue(ble.pod_supports('shank', op))
            self.assertTrue(ble.pod_supports('thigh', op))
        for op in (ble.CMD_START, ble.CMD_STOP, ble.CMD_EXERCISE, ble.CMD_STREAM, ble.CMD_MARK,
                   ble.CMD_SHANK_SYNC):
            self.assertFalse(ble.pod_supports('shank', op))
            self.assertTrue(ble.pod_supports('thigh', op))

    def test_require_support(self):
        ble._require_support({'role': 'thigh'}, ble.CMD_START)
        ble._require_support({'role': 'shank'}, ble.CMD_LIST)
        with self.assertRaises(SystemExit):
            ble._require_support({'role': 'shank'}, ble.CMD_STREAM)

    def test_provision_steps(self):
        self.assertEqual(ble.provision_steps('thigh'), ['stop', 'provision'])
        self.assertEqual(ble.provision_steps('shank'), ['provision'])

    def test_shank_sync_command_and_constants(self):
        self.assertEqual(ble.command_shank_sync(), b'\x24')
        self.assertEqual(ble.ERROR_NAMES[13], 'not_supported')
        for py, c in ((ble.CMD_SHANK_SYNC, 'POD_BLE_CMD_SHANK_SYNC'),
                      (13, 'POD_BLE_ERR_NOT_SUPPORTED'),
                      (ble.STATUS_FLAG_SHANK, 'POD_STATUS_FLAG_SHANK'),
                      (ble.STATUS_NA_U8, 'POD_STATUS_NA_U8'),
                      (ble.STATUS_NA_U32, 'POD_STATUS_NA_U32'),
                      (2, 'POD_STATE_SHANK_SETUP'), (3, 'POD_STATE_SHANK_SYNC'),
                      (4, 'POD_STATE_SHANK_UNPROV')):
            with self.subTest(name=c):
                self.assertEqual(py, c_define(c))
        self.assertEqual(ble.STATE_NAMES[c_define('POD_STATE_SHANK_SYNC')], 'shank_sync')
        payload = bytes([ble.CMD_MARK, 13]) + bytes(6)
        rec = ble.parse_stream(bytes([ble.REC_ERROR, len(payload)]) + payload)[0]
        self.assertEqual(rec['reason'], 'not_supported')

    def _status(self, flags, state, exercise, oldest, nxt, pair):
        import struct
        head = struct.pack('<BBBBBBHIIII', 3, state, exercise, flags, 1, 0, 3900, 500, 7,
                           oldest, nxt)
        log = struct.pack('<IIIIIHBB', 1000, 2000000, 42, 0, 0, 2, 1, 0)
        timing = struct.pack('<8I', 100, 5, 0, pair, pair, 900, 1200, 300)
        data = head + log + timing
        self.assertEqual(len(data), ble.STATUS_LEN)
        return data

    def test_shank_status_fields_not_applicable(self):
        na = ble.STATUS_NA_U32
        st = ble.decode_status(self._status(ble.STATUS_FLAG_SHANK | ble.STATUS_FLAG_IMU_OK, 3,
                                            ble.STATUS_NA_U8, na, na, na))
        self.assertEqual(st['role'], 'shank')
        self.assertEqual(st['state'], 'shank_sync')
        for key in ble.SHANK_NA_FIELDS:
            with self.subTest(field=key):
                self.assertIsNone(st[key])
        self.assertEqual((st['samples'], st['link_loss_rows'], st['session_counter']), (500, 7, 42))
        self.assertTrue(st['imu_ok'])
        thigh = ble.decode_status(self._status(ble.STATUS_FLAG_IMU_OK, 1, 1, 10, 20, 3))
        self.assertEqual(thigh['role'], 'thigh')
        self.assertEqual((thigh['exercise'], thigh['window_oldest'], thigh['pair_late']),
                         ('squat', 10, 3))

    def test_cli_shank_sync(self):
        p = ble.build_parser()
        a = p.parse_args(['shank-sync', '--address', 'T', '--stop'])
        self.assertEqual((a.command, a.address, a.stop), ('shank-sync', 'T', True))
        self.assertIn('shank-sync', ble.HANDLERS)


if __name__ == '__main__':
    unittest.main()
