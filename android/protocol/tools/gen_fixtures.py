#!/usr/bin/env python3
"""Regenerate the :protocol test fixtures from the repository's executable spec.

Sources (nothing here is typed by hand):
  - firmware/knee_pod_s3/test/host/chunk_vectors.h   copied verbatim (C encoder output)
  - tech/iot/tests/wsync_vectors.json                 copied verbatim (Wi-Fi sync crypto vectors,
                                                      written by test/host/gen_wsync_vectors.py)
  - firmware/knee_pod_s3/test/host/test_pod_core.c   V_* byte vectors -> pod_vectors.txt
  - tech/iot/tools/ble_share.py + chunk_codec.py     segment files and their decoded rows,
                                                      status bytes (same packer as
                                                      tech/iot/tests/test_ble_share.py)
  - tech/iot/tests/test_protocol_fixes.py            seg_resync.kpl: the clean 3-frame file its
                                                      resync tests corrupt (header_bytes, frames)
  - firmware/knee_pod_s3/lib/pod_core/include/pod_core.h  #define values -> pod_defines.txt

Run from the repository root:  python3 android/protocol/tools/gen_fixtures.py
"""
import importlib.util
from pathlib import Path
import re
import shutil
import struct
import zlib

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'android/protocol/src/test/resources/vectors'
C_TEST = ROOT / 'firmware/knee_pod_s3/test/host/test_pod_core.c'
POD_CORE_H = ROOT / 'firmware/knee_pod_s3/lib/pod_core/include/pod_core.h'
FIXES_TEST = ROOT / 'tech/iot/tests/test_protocol_fixes.py'
CHUNK_H = ROOT / 'firmware/knee_pod_s3/test/host/chunk_vectors.h'
WSYNC_JSON = ROOT / 'tech/iot/tests/wsync_vectors.json'


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


cc = load('chunk_codec', ROOT / 'tech/iot/tools/chunk_codec.py')
import sys
sys.modules['chunk_codec'] = cc
ble = load('ble_share', ROOT / 'tech/iot/tools/ble_share.py')


def c_vector(name):
    text = C_TEST.read_text()
    m = re.search(r'static const uint8_t ' + name + r'\[\d+\] = \{(.*?)\};', text, re.S)
    body = re.sub(r"/\*.*?\*/", "", m.group(1), flags=re.S)
    return bytes(int(tok.strip(), 0) for tok in body.split(',') if tok.strip())


# Same packers as tech/iot/tests/test_log_sync.py
def header_bytes(role=1, counter=9, segment=0, n_ch=6, ash=3, gsh=1, first_seq=100,
                 calib=(0, (0,) * 6, (0,) * 3), anchor=(0, 0, 0), exercise=0xFF):
    session = struct.pack('<I', counter) + b'\xA1\xB2\xC3\xD4'
    body = struct.pack('<4sBBH8sHBBIIHBBffH6h3hIHI6x', b'KPL1', 1, role, 80, session, segment,
                       n_ch, exercise, first_seq, first_seq * 20, 50, ash, gsh, 8192.0, 65.536,
                       calib[0], *calib[1], *calib[2], *anchor)
    return body + struct.pack('<I', zlib.crc32(body))


def make_segment(rows_counts, role=1, counter=9, segment=0, chunk=50, **kw):
    out = bytearray(header_bytes(role, counter, segment, first_seq=rows_counts[0][0], **kw))
    for i in range(0, len(rows_counts), chunk):
        part = rows_counts[i:i + chunk]
        rows = [cc.Row(seq, seq * 20, flags,
                       tuple(cc.round_shift(v, cc.channel_shift(c, 3, 1)) for c, v in enumerate(raw)))
                for seq, flags, raw in part]
        enc = cc.encode_chunk(rows, n_ch=6, accel_shift=3, gyro_shift=1)
        out += struct.pack('<H', len(enc)) + enc
    return bytes(out)


def sample_rows(n=120, first=100, skip=()):
    return [(first + i, 0x08 if i == 60 else (0x10 if i == 70 else 0),
             tuple(((first + i) * 37 + c * 1000) % 20000 - 10000 for c in range(6)))
            for i in range(n) if i not in skip]


# Same as status_bytes() in tech/iot/tests/test_ble_share.py
def status_bytes(**over):
    f = {'version': 3, 'state': 1, 'exercise': 3, 'flags': 0x03, 'fw_major': 1, 'fw_minor': 0,
         'battery_mv': 3900, 'samples': 1000, 'link_loss': 4, 'oldest': 500, 'next': 1500,
         'stored': 65536, 'free': 2000000, 'counter': 42, 'overwritten': 1, 'drops': 2,
         'unsynced': 3, 'log_flags': 0x03,
         'timing': (45000, 120, 3, 17, 2, 9000, 52000, 31000)}
    f.update(over)
    out = bytes([f['version'], f['state'], f['exercise'], f['flags'], f['fw_major'], f['fw_minor']])
    out += struct.pack('<HIIII', f['battery_mv'], f['samples'], f['link_loss'], f['oldest'], f['next'])
    out += struct.pack('<IIIIIHBx', f['stored'], f['free'], f['counter'], f['overwritten'],
                       f['drops'], f['unsynced'], f['log_flags'])
    if f['version'] != 2:
        out += struct.pack('<8I', *f['timing'])
    return out


def write_segment(name, data):
    (OUT / f'{name}.kpl').write_bytes(data)
    header, rows = ble.parse_segment_file(data)
    with open(OUT / f'{name}.expected.csv', 'w') as fh:
        fh.write(f'# decoded by ble_share.parse_segment_file: role={header["role"]} '
                 f'session={header["session_counter"]} segment={header["segment"]}\n')
        fh.write('seq,t_ms,flags,ax,ay,az,gx,gy,gz\n')
        for r in rows:
            fh.write(','.join(str(v) for v in (r.seq, r.t_ms, r.flags, *r.raw)) + '\n')


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(CHUNK_H, OUT / 'chunk_vectors.h')
    shutil.copyfile(WSYNC_JSON, OUT / 'wsync_vectors.json')
    names = ['V_BLE_ROW', 'V_SEG_HEADER', 'V_REC_SEG', 'V_REC_SEGDATA', 'V_REC_SEGEND',
             'V_REC_ERROR', 'V_REC_LISTEND', 'V_REC_OK', 'V_PROV_BLOB', 'V_REC_INFO',
             'V_REC_CAL', 'V_REC_MARK', 'V_REC_CAL_STORED']
    lines = ['# Byte vectors copied from firmware/knee_pod_s3/test/host/test_pod_core.c',
             '# (status_* from status_bytes() in tech/iot/tests/test_ble_share.py).',
             '# Generated by android/protocol/tools/gen_fixtures.py. Format: NAME HEX']
    for n in names:
        lines.append(f'{n} {c_vector(n).hex()}')
    lines.append(f'STATUS_V3 {status_bytes().hex()}')
    lines.append(f'STATUS_V2 {status_bytes(version=2).hex()}')
    na = 0xFFFFFFFF
    lines.append('STATUS_SHANK ' + status_bytes(flags=0x09, state=3, exercise=0xFF, oldest=na,
                                                next=na, samples=500, link_loss=7,
                                                timing=(100, 5, 0, na, na, 900, 1200, 300)).hex())
    (OUT / 'pod_vectors.txt').write_text('\n'.join(lines) + '\n')

    # Segment files: a thigh and a shank of the same session, the shank missing seqs 130..134,
    # the thigh with calibration and a time anchor in its header.
    write_segment('seg_thigh', make_segment(
        sample_rows(), role=1, counter=9, segment=0,
        calib=(2, (-192, 3, -1, 0, 0, 0), (-40, 25, 7)), anchor=(1765000000, 500, 2000),
        exercise=1))
    write_segment('seg_shank', make_segment(
        sample_rows(skip=range(30, 35)), role=2, counter=9, segment=0))

    # The clean segment of test_protocol_fixes.SegmentResyncTests (header + 3 frames of 50 rows,
    # first seq 100); the Kotlin test applies the same corruptions and expects the same gaps.
    fixes = load('test_protocol_fixes', FIXES_TEST)
    (OUT / 'seg_resync.kpl').write_bytes(fixes.header_bytes() + b''.join(fixes.frames()))

    # Protocol constants (POD_BLE_CMD_*, POD_BLE_ERR_*, POD_BLE_DETAIL_*, POD_CAL_*, POD_FLAG_*,
    # POD_MARK_*) so the Kotlin constants are checked against the C header.
    want = ('POD_BLE_CMD_', 'POD_BLE_ERR_', 'POD_BLE_DETAIL_', 'POD_CAL_', 'POD_FLAG_', 'POD_MARK_',
            'POD_BLE_REC_')
    defs = []
    for m in re.finditer(r'^#define (POD_[A-Z0-9_]+) (0x[0-9A-Fa-f]+|\d+)u?\b', POD_CORE_H.read_text(), re.M):
        if m.group(1).startswith(want):
            defs.append(f'{m.group(1)} {int(m.group(2), 0)}')
    (OUT / 'pod_defines.txt').write_text(
        '# #define values from firmware/knee_pod_s3/lib/pod_core/include/pod_core.h\n'
        '# Generated by android/protocol/tools/gen_fixtures.py. Format: NAME VALUE\n'
        + '\n'.join(defs) + '\n')


if __name__ == '__main__':
    main()
