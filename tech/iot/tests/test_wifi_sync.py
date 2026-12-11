"""Host tests for the Wi-Fi sync part of tools/ble_share.py (thigh only).

The request MAC, the AAD and the sealed answers are checked against wsync_vectors.json,
written by firmware/knee_pod_s3/test/host/gen_wsync_vectors.py from hashlib/hmac and the
`cryptography` package; the C host test checks pod_wsync.c against the same bytes
(wsync_vectors.h). Constants are cross-checked with pod_core.h and pod_wsync.h.
No radio, no bleak, no zeroconf, no network.
Run: python -m unittest discover -s tech/iot/tests -v
"""
import importlib.util
import json
import os
from pathlib import Path
import re
import stat
import struct
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
spec = importlib.util.spec_from_file_location('ble_share', ROOT / 'tech/iot/tools/ble_share.py')
ble = importlib.util.module_from_spec(spec)
spec.loader.exec_module(ble)

VEC = json.loads((Path(__file__).resolve().parent / 'wsync_vectors.json').read_text())
POD_CORE_H = (ROOT / 'firmware/knee_pod_s3/lib/pod_core/include/pod_core.h').read_text()
POD_WSYNC_H = (ROOT / 'firmware/knee_pod_s3/lib/pod_core/include/pod_wsync.h').read_text()

try:
    import cryptography  # noqa: F401
    HAVE_CRYPTO = True
except ImportError:
    HAVE_CRYPTO = False


def c_define(text, name):
    m = re.search(rf'#define {name} (0x[0-9A-Fa-f]+|\d+)u?\b', text)
    if not m:
        raise AssertionError(f'{name} not found')
    return int(m.group(1), 0)


KEY = bytes.fromhex(VEC['sync_key'])
SID = bytes.fromhex(VEC['sync_id'])


class Constants(unittest.TestCase):
    def test_match_firmware(self):
        self.assertEqual(ble.CMD_WIFI_SET, c_define(POD_CORE_H, 'POD_BLE_CMD_WIFI_SET'))
        self.assertEqual(ble.CMD_WIFI_CLEAR, c_define(POD_CORE_H, 'POD_BLE_CMD_WIFI_CLEAR'))
        self.assertEqual(ble.CMD_WIFI_SYNC, c_define(POD_CORE_H, 'POD_BLE_CMD_WIFI_SYNC'))
        self.assertEqual(ble.GAP_SYNC, c_define(POD_CORE_H, 'POD_BLE_GAP_SYNC'))
        self.assertEqual(ble.INFO_WIFI_CREDS, c_define(POD_CORE_H, 'POD_INFO_WIFI_CREDS'))
        self.assertEqual(ble.INFO_WIFI_ACTIVE, c_define(POD_CORE_H, 'POD_INFO_WIFI_ACTIVE'))
        self.assertEqual(ble.REC_WIFI, c_define(POD_WSYNC_H, 'POD_BLE_REC_WIFI'))
        self.assertEqual(ble.WIFI_PAYLOAD, c_define(POD_WSYNC_H, 'POD_BLE_WIFI_PAYLOAD'))
        self.assertEqual(ble.WIFI_HTTP_PORT, c_define(POD_WSYNC_H, 'POD_WS_HTTP_PORT'))
        self.assertEqual(ble.WIFI_READ_MAX, c_define(POD_WSYNC_H, 'POD_WS_READ_MAX'))
        self.assertEqual(ble.WS_REC_DATA, c_define(POD_WSYNC_H, 'POD_WS_REC_DATA'))
        self.assertEqual(ble.WS_DATA_HDR, c_define(POD_WSYNC_H, 'POD_WS_DATA_HDR'))
        self.assertEqual(c_define(POD_WSYNC_H, 'POD_WS_RES_LINK'), 8)
        self.assertEqual(ble.WIFI_RESULTS[8], 'espnow_restore_failed')
        self.assertEqual(c_define(POD_WSYNC_H, 'POD_WS_ST_SERVING'), 3)
        self.assertEqual(ble.WIFI_STATES[3], 'serving')

    def test_shank_refuses_wifi(self):
        for op in (ble.CMD_WIFI_SET, ble.CMD_WIFI_CLEAR, ble.CMD_WIFI_SYNC):
            self.assertFalse(ble.pod_supports('shank', op))
            self.assertTrue(ble.pod_supports('thigh', op))


class Keys(unittest.TestCase):
    def test_derive(self):
        k_mac, k_enc = ble.derive_sync_keys(KEY)
        self.assertEqual(k_mac.hex(), VEC['k_mac'])
        self.assertEqual(k_enc.hex(), VEC['k_enc'])

    def test_generate(self):
        a, b = ble.generate_sync_key(), ble.generate_sync_key()
        self.assertEqual(len(a), 32)
        self.assertNotEqual(a, b)

    def test_key_file_mode_600(self):
        with tempfile.TemporaryDirectory() as d:
            p = Path(d) / 'k.json'
            ble.save_key_file(p, KEY, 'AA:BB')
            self.assertEqual(stat.S_IMODE(os.stat(p).st_mode), 0o600)
            self.assertEqual(ble.load_key_file(p), KEY)
            ble.save_key_file(p, bytes(range(1, 33)), 'AA:BB')  # replaced
            self.assertEqual(ble.load_key_file(p), bytes(range(1, 33)))
            self.assertEqual(stat.S_IMODE(os.stat(p).st_mode), 0o600)
        self.assertEqual(ble.default_key_file('AA:BB:CC'), 'kneepod-sync-AABBCC.json')


class Auth(unittest.TestCase):
    def test_vectors(self):
        k_mac, _ = ble.derive_sync_keys(KEY)
        for r in VEC['requests']:
            body = bytes.fromhex(r['body'])
            msg = ble.auth_message(SID, r['method'], r['target'], r['ctr'], body)
            self.assertEqual(msg.hex(), r['msg'])
            self.assertEqual(ble.auth_header(k_mac, SID, r['method'], r['target'], r['ctr'], body),
                             r['header'])

    def test_bound_fields(self):
        k_mac, _ = ble.derive_sync_keys(KEY)
        base = ble.auth_header(k_mac, SID, 'GET', '/v1/info', 1)
        self.assertEqual(len(base), 72)
        self.assertNotEqual(base, ble.auth_header(k_mac, SID, 'GET', '/v1/info', 2))
        self.assertNotEqual(base, ble.auth_header(k_mac, SID, 'POST', '/v1/info', 1))
        self.assertNotEqual(base, ble.auth_header(k_mac, bytes(8), 'GET', '/v1/info', 1))
        self.assertNotEqual(base[8:], ble.auth_header(k_mac, SID, 'GET', '/v1/info', 1, b'x')[8:])
        with self.assertRaises(ValueError):
            ble.auth_message(SID, 'GET', '/' + 'a' * 96, 1)
        with self.assertRaises(ValueError):
            ble.auth_message(b'short', 'GET', '/v1/info', 1)


@unittest.skipUnless(HAVE_CRYPTO, 'cryptography not installed')
class Sealing(unittest.TestCase):
    def test_vectors(self):
        _, k_enc = ble.derive_sync_keys(KEY)
        for v in VEC['seals']:
            pt = bytes.fromhex(v['plaintext'])
            self.assertEqual(ble.response_aad(SID, v['method'], v['target'], v['ctr']).hex(), v['aad'])
            sealed = ble.seal_response(k_enc, SID, v['rctr'], v['method'], v['target'], v['ctr'], pt)
            self.assertEqual(sealed.hex(), v['sealed'])
            rctr, got = ble.open_response(k_enc, SID, v['method'], v['target'], v['ctr'],
                                          bytes.fromhex(v['sealed']))
            self.assertEqual((rctr, got), (v['rctr'], pt))

    def test_rejects(self):
        _, k_enc = ble.derive_sync_keys(KEY)
        v = VEC['seals'][0]
        body = bytes.fromhex(v['sealed'])
        args = (k_enc, SID, v['method'], v['target'], v['ctr'])
        for i in (0, 5, 16, len(body) - 1):  # magic, nonce, ciphertext, tag
            bad = bytearray(body)
            bad[i] ^= 1
            with self.assertRaises(ble.FrameError):
                ble.open_response(*args, bytes(bad))
        with self.assertRaises(ble.FrameError):  # other request (AAD)
            ble.open_response(k_enc, SID, v['method'], v['target'], v['ctr'] + 1, body)
        with self.assertRaises(ble.FrameError):  # other path
            ble.open_response(k_enc, SID, v['method'], '/v1/segments', v['ctr'], body)
        with self.assertRaises(ble.FrameError):  # other sync
            ble.open_response(k_enc, bytes(8), v['method'], v['target'], v['ctr'], body)
        with self.assertRaises(ble.FrameError):  # replayed / reused counter
            ble.open_response(*args, body, last_rctr=v['rctr'])
        with self.assertRaises(ble.FrameError):
            ble.open_response(*args, body[:20])
        with self.assertRaises(ble.FrameError):  # wrong key
            ble.open_response(bytes(32), SID, v['method'], v['target'], v['ctr'], body)


class Urls(unittest.TestCase):
    def test_build(self):
        self.assertEqual(ble.url_info(), '/v1/info')
        self.assertEqual(ble.url_segments(), '/v1/segments')
        self.assertEqual(ble.url_done(), '/v1/done')
        self.assertEqual(ble.url_read(0x2a, 3, 16384, 16384),
                         '/v1/segments/0000002a/0003?offset=16384&len=16384')
        self.assertEqual(ble.url_ack(0x2a, 3), '/v1/segments/0000002a/0003/ack')
        self.assertEqual(ble.url_read(0x2a, 3, 16384, 16384), VEC['requests'][1]['target'])
        for bad in ((0x2a, 3, 0, 0), (0x2a, 3, 0, 16385), (0x2a, 3, -1, 1), (1 << 32, 0, 0, 1),
                    (0, 1 << 16, 0, 1)):
            with self.assertRaises(ValueError):
                ble.url_read(*bad)


class Records(unittest.TestCase):
    def test_wifi_record(self):
        payload = bytes([3, 0, 192, 168, 1, 50]) + struct.pack('<H', 8080) + SID
        rec = ble.parse_stream(bytes([ble.REC_WIFI, len(payload)]) + payload)[0]
        self.assertEqual(rec, {'type': 'wifi', 'state': 'serving', 'result': 'none',
                               'ip': '192.168.1.50', 'port': 8080, 'sync_id': SID})
        with self.assertRaises(ble.FrameError):
            ble.parse_stream(bytes([ble.REC_WIFI, 15]) + payload[:15])

    def test_status_byte(self):
        self.assertEqual(ble.decode_wifi_byte(1 | (3 << 1) | (8 << 4)),
                         {'wifi_creds': True, 'wifi_state': 'serving',
                          'wifi_last_result': 'espnow_restore_failed'})
        st = bytearray(80)
        st[0] = 3
        st[47] = 1 | (1 << 4)
        out = ble.decode_status(bytes(st))
        self.assertTrue(out['wifi_creds'])
        self.assertEqual(out['wifi_last_result'], 'ok')
        st[3] = ble.STATUS_FLAG_SHANK
        self.assertNotIn('wifi_creds', ble.decode_status(bytes(st)))

    def test_info_flags(self):
        payload = bytes([1, 1]) + bytes(6) + bytes([1, 0, ble.INFO_WIFI_CREDS]) + struct.pack('<HI', 0, 7)
        info = ble.parse_info(payload)
        self.assertTrue(info['wifi_creds'])
        self.assertFalse(info['wifi_active'])

    def test_gap_label(self):
        self.assertEqual(ble.GAP_LABELS[ble.GAP_SYNC], 'wifi_sync')

    def test_data_answer(self):
        hdr = bytes([0x10]) + struct.pack('<IHII', 0x2a, 3, 1000, 16)
        ans = ble.parse_data_answer(hdr + b'abc')
        self.assertEqual((ans['session'], ans['segment'], ans['size'], ans['offset'], ans['data']),
                         (0x2a, 3, 1000, 16, b'abc'))
        err = bytes([ble.REC_ERROR, 8, ble.CMD_READ, 2]) + struct.pack('<IH', 0x2a, 3)
        self.assertEqual(ble.parse_data_answer(err)['reason'], 'not_sealed')
        with self.assertRaises(ble.FrameError):
            ble.parse_data_answer(hdr[:10])


class WifiSet(unittest.TestCase):
    def test_layout(self):
        key = bytes(range(1, 33))
        cmd = ble.command_wifi_set('lab', 'password1', key)
        self.assertEqual(cmd, bytes([0x25, 3]) + b'lab' + bytes([9]) + b'password1' + key)
        self.assertEqual(len(cmd), 35 + 3 + 9)
        self.assertEqual(len(ble.command_wifi_set('s' * 32, 'A' * 64, key)),
                         c_define(POD_CORE_H, 'POD_BLE_LEN_WIFI_SET_MAX'))
        self.assertEqual(len(ble.command_wifi_set('o', '', key)),
                         c_define(POD_CORE_H, 'POD_BLE_LEN_WIFI_SET_MIN'))
        self.assertLessEqual(c_define(POD_CORE_H, 'POD_BLE_LEN_WIFI_SET_MAX'),
                             c_define(POD_CORE_H, 'POD_BLE_CONTROL_MAX'))

    def test_rejects_like_the_pod(self):
        key = bytes(range(1, 33))
        for ssid, pw, k in (('', 'password1', key), ('x' * 33, 'password1', key),
                            ('a\0b', 'password1', key), ('lab', 'short', key),
                            ('lab', 'p' * 65, key), ('lab', 'g' * 64, key),
                            ('lab', 'pass\tword', key), ('lab', 'password1', bytes(32)),
                            ('lab', 'password1', key[:31])):
            with self.assertRaises(ValueError):
                ble.command_wifi_set(ssid, pw, k)
        self.assertEqual(ble.command_wifi_clear(), b'\x26')
        self.assertEqual(ble.command_wifi_sync(), b'\x27')


class Parser(unittest.TestCase):
    def test_commands(self):
        p = ble.build_parser()
        a = p.parse_args(['wifi-sync', '--address', 'X', '--out', 'd', '--host', '10.0.0.2'])
        self.assertEqual((a.command, a.host, a.mdns), ('wifi-sync', '10.0.0.2', False))
        a = p.parse_args(['wifi-set', '--address', 'X', '--ssid', 'lab'])
        self.assertEqual(a.ssid, 'lab')
        self.assertIn('wifi-clear', ble.HANDLERS)


if __name__ == '__main__':
    unittest.main()
