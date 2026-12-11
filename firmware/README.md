# Knee pod firmware (knee_pod_s3): Bluetooth LE data sharing

Each pod is an ESP32-C3-Zero with a GY-521 (MPU6050), a LiPo and a slide switch on the
battery line. There is **no SD card and no button**. Power is the slide switch.

- **Thigh pod (master)** owns the 50 Hz clock and merges the shank packets. Its BLE is
  always available (NimBLE-Arduino).
- **Shank pod (slave)** samples its IMU and answers over ESP-NOW. It runs the **same BLE
  service** (same code: `ble_link.cpp`, `pod_service.cpp`, `pod_setup.cpp`) for setup,
  calibration and log sync, but **only while it is not logging** (see "Shank BLE"). The
  phone syncs and sets up each pod directly. The WS2812 status LED is kept on both pods.
- **Setup** (pairing both pods, calibration) is done by the phone over BLE at the first
  connection; firmware updates arrive over BLE OTA (see "OTA"). Settings and calibration
  likewise. See "Setup".

## Storage

Two stores, for different jobs:

- **RAM window (thigh, live)**: the last `KP_RING_ROWS` = 1024 merged 12-channel seqs
  (about 20 s), unrounded, for the live BLE stream (`STREAM`). No model runs on the pods
  (removed 2026-12-09): the phone app runs the knee angle and the form model on synced data.
- **Flash log (both pods, sync later)**: each pod writes only its **own 6 channels** to
  LittleFS on its own `log` partition (`src/log_store.cpp`). The phone syncs each pod
  over BLE and merges thigh and shank by session + seq. Rounding (accel >> 3, gyro >> 1,
  round half up, `pod_round_shift`) is applied only by the log writer, never to the live
  stream.

### Partition table (4 MB A/B OTA, no coredump)

| name | type | offset | size |
|---|---|---|---|
| nvs | data/nvs | 0x9000 | 0x6000 |
| phy_init | data/phy | 0xF000 | 0x1000 |
| otadata | data/ota | 0x10000 | 0x2000 |
| ota_0 | app/ota_0 | 0x20000 | 0x180000 (1.5 MiB) |
| ota_1 | app/ota_1 | 0x1A0000 | 0x180000 (1.5 MiB) |
| log | data/spiffs, mounted as LittleFS | 0x320000 | 0xE0000 (896 KiB) |

ESP32-C3 app partitions must be 0x10000-aligned, so `ota_0` starts at 0x20000 (a 56 KB
gap after otadata); `CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y` (`sdkconfig.defaults`)
rolls back a bad image.

`scripts/ota_offsets.py` (post-build) makes `pio run -t upload` write the app at 0x20000
and `boot_app0.bin` at 0x10000 (otadata). Without it PlatformIO uses the default-table
offsets (app 0x10000, boot_app0 0xe000): the app lands on otadata, the last NVS page is
erased, and the pod does not boot ("No bootable app partitions"). The first USB flash of a
pod that still has the old factory table also replaces the table; it wipes the old log, so
read it out first if it matters (`esptool read_flash 0x1b0000 0x250000 old_log.bin`).

`scripts/size_gate.py` (post-build) fails the build when `firmware.bin` is larger than
the OTA slot (0x180000) minus 64 KiB, and prints the headroom. It runs only when the .bin is
rebuilt. `KP_SIZE_MARGIN=<bytes>` overrides the margin (used to check that it fails).

### OTA (BLE, A/B)

Opcodes 0x2A-0x2D (`OTA_BEGIN/WRITE/END/ABORT`, `docs/APP_PROTOCOL.md` section 3.7) receive a
firmware image in 128-byte chunks on the inactive slot via the ESP-IDF `esp_ota_*` ops:
BEGIN carries the total size + SHA-256, WRITE appends at an offset (re-ACKs idempotently; a
wrong offset answers the expected offset in the ERROR session field), END verifies
size+SHA-256, sets the boot partition, answers OK and reboots ~0.5 s later. The thigh
refuses BEGIN while recording. Each role calls `esp_ota_mark_app_valid_cancel_rollback()`
once per boot (after config load + IMU-ok); a bad image therefore rolls back to the
previous slot in the bootloader. No image signing in v1 (the SHA-256 is integrity only;
the BLE bond gates flashing).

### Sessions

- One power-on of the thigh = one session. The 8-byte session field is a **u32
  counter** (LE, bytes 0..3) and 4 random bytes. The thigh keeps the counter in NVS
  `kpstate`/`sess` and sets it, once per boot before sampling, to
  `max(NVS, highest counter in the log file names) + 1`. `KPOD erase` does not touch
  `kpstate`.
- Once provisioned, the thigh **starts recording at boot** with the last exercise
  (saved in `kpstate`/`ex` when BLE changes it). BLE STOP and START still work. A STOP
  then START in one boot starts a **new segment in the same session** (the RAM window
  restarts too). An exercise change while recording also starts a new segment, so each
  segment has one exercise.
- Because of auto-start, provisioning writes (`KPOD set`, `erase`) are refused until
  `KPOD stop` or a BLE STOP. `KPOD status`, `KPOD show-passkey` and `KPOD stop` always work.
- Shank gate: it adopts a new session only if its counter is **greater** than the last
  one it accepted. Older or equal counters are rejected (`old_session`), so a recorded
  old-session request can no longer be replayed. The accepted session is persisted
  (`kpstate`/`acc_sess`) and restored at boot, so a shank reboot keeps answering the
  current thigh session. `KPOD set peer_mac` on the shank clears it. Recovery after a
  full flash erase of the thigh: re-set `peer_mac` on the shank (or `esptool erase_flash`
  both pods).
- Shank logging follows `POD_REQ_RECORDING`: a new segment on false->true or a session
  change, sealed on true->false. Only rows the shank actually served are logged, with
  the request's seq and t_ms and the raw counts before the float conversion. During
  link loss nothing is logged: the thigh's `LINK_LOSS` row flags mark those seqs.
  The check is a level, made on every request: the shank logs only while RECORDING is
  set, ENTER_SYNC is clear and its BLE is off. `ENTER_SYNC` (the thigh's SHANK_SYNC)
  seals the segment and opens the shank's BLE (see "Shank BLE").
- Both pods seal on STOP / RECORDING false and at the size limit. A low battery never
  stops or refuses recording (the battery-critical case was removed 2026-12-09).
  A power cut (the normal end of a session) seals implicitly: every file on flash at
  mount is sealed.

### Segment files

`/s/<session counter 8 hex>_<segment 4 hex>.kpl`, renamed to `.kpa` when the phone
acks it (LittleFS rename is atomic, so ack state survives a power cut). A segment is
sealed at about 32 KB. Layout (all little endian, full table in `pod_core.h`):

- an **80-byte header**: magic `KPL1`, version 1, role (1 thigh, 2 shank), header
  length, the 8-byte session, segment index, n_ch 6, exercise (0xFF unknown on the
  shank), first seq, first t_ms, 50 Hz, accel and gyro shifts (3, 1), accel 8192 LSB/g
  and gyro 65.536 LSB/(deg/s) as float32, a calibration record (version u16, 6 x i16
  offsets, 3 x i16 gyro bias; all zero until CAL_STILL, see "Setup": offsets 0..2 = accel
  offset, 3..5 = 0), a time anchor (unix
  s u32, ms u16, t_ms u32; 0 if unknown), 6 reserved bytes, then CRC-32 over bytes 0..75
- then **frames back to back**: `len u16` + one codec v2 chunk of up to 50 rows,
  n_ch 6. The length prefix is needed because a chunk does not carry its own length.
- **Reader rule (pod mount scan and `ble_share.py read_segment_file`)**: a frame is taken
  when its length is 18..2289, it fits, its chunk decodes (CRC-32) and its format equals the
  header's. At a frame that does not check, the reader moves one byte at a time to the next
  offset where a whole frame checks and reports the skipped bytes as a gap (`bad_frame`, with
  the seqs on both sides); bytes after the last good frame are a `torn_tail` gap. The CRC
  makes a false match negligible. `parse_segment_file(strict=True)` still refuses any bad
  byte.

The writer is a FreeRTOS task (priority 3: below the esp_timer sampler and BLE, above
loop). The sampler and radio callbacks only copy rows into a 384-row RAM ring under a
spinlock. If the ring is full, the row is dropped and counted, and the next logged row
gets `POD_FLAG_LOG_DROP` (0x08). The file is synced every 5 chunks (5 s,
`KP_LOG_FLUSH_CHUNKS`; it was every chunk), and a partial chunk is written and synced
after 2 s without rows. A short (partial) chunk write seeks back to the end of the last
whole frame, so the next frame overwrites it (no bad frame is left inside the segment); the
leftover bytes are truncated at seal. Why: each LittleFS sync commits the partial last block, and the
next append copies that block into a newly erased one, so a sync every second cost about
one 4 KB erase per second, and on the C3 every erase stalls the cache (sampler, Wi-Fi,
BLE). Cost: a power cut (the normal end of a session) loses up to about 6 s of the log
(5 chunks + the open one). STOP seals with no loss. At mount the files are scanned frame
by frame (`pod_seg_frame_check`): a frame that does not check in the middle is skipped to
the next frame that does (`pod_seg_resync`, logged; the bytes stay in the served file and
the phone's reader reports them as a gap), and a torn tail after the last good frame (power
cut) is **truncated off the file** (`truncate()` through the LittleFS VFS), so the file, its
served size and the SEGEND CRC agree. Rotation:
when free space is below 2 segments (or the 192-entry index is full), the oldest acked
segment is deleted. If none is acked, the oldest one is deleted anyway and counted as
"overwritten unsynced" (persistent, `kpstate`/`log_ovw`). The open segment and the one
being read are never deleted.

**Storage-time estimate**: about 465 B/s per pod (measured on gait data with these
shifts) gives about 32 min per pod in the 896 KiB log partition, before LittleFS overhead (4 KB
blocks, metadata). This is an estimate: recheck it on a real capture.

## BLE GATT (both pods)

All UUIDs are project-specific and fixed (`src/ble_link.h`). The shank serves the same
service and pairing policy; the opcodes it does not serve answer ERROR not_supported
(table in "Shank BLE").

| Item | UUID | Access | Content |
|---|---|---|---|
| service | `7b1d0000-6e7e-4c2b-9a51-6b6e65000000` | | advertised |
| control | `7b1d0001-6e7e-4c2b-9a51-6b6e65000000` | write with response, up to 136 B | opcodes below |
| status | `7b1d0002-6e7e-4c2b-9a51-6b6e65000000` | read, notify (1 Hz) | 80 bytes (v3) |
| data | `7b1d0003-6e7e-4c2b-9a51-6b6e65000000` | notify | record stream |

Advertised name: `KneePod-T` (thigh) or `KneePod-S` (shank) + the last two Wi-Fi MAC bytes
in hex. Both pods restart advertising after a disconnect from their loop (`ble_poll`);
NimBLE does not do it by itself (`advertiseOnDisconnect` is off), so the thigh also
re-advertises now after the phone leaves (before Phase 2b it advertised only once per
boot).

**Control** (byte 0 = opcode, little endian args).

**Answer rule (every opcode, both pods).** Every control write gets exactly **one terminal
record** on the data characteristic: OK or ERROR; on success LIST ends with LISTEND, READ
with SEGEND, STREAM with END, GETINFO with INFO and GETCAL with CAL (each preceded by its
other records). Answers leave **in the order the writes arrived**: each write takes a ticket
in the NimBLE task; writes answered at once (START, STOP, EXERCISE, SHANK_SYNC, CLEAR_BONDS,
every refusal) go into a 16-entry reply ring, the rest into the data task's 4-job queue, and
the data task sends ring entries older than the next job first (`pod_rq_*`, host-tested). A
full job queue answers **ERROR queue_full** and the command is not run (state-changing hooks
check for room before they act). Only if more than 16 immediate answers are pending at once
is a command dropped without an answer (log line). A wrong length on any opcode answers
ERROR bad_arg, detail 1; an unknown opcode answers ERROR not_supported.

| opcode | len | args | answer on data |
|---|---|---|---|
| 0x01 START | 1 | | OK(session counter), or ERROR recording (already) / not_ready (unprovisioned, no RAM window, Wi-Fi sync) / busy (CAL_STILL running) |
| 0x02 STOP | 1 | | OK(session counter) (also when it ends a Wi-Fi sync), or ERROR not_recording |
| 0x03 EXERCISE | 2 | code u8 (0 none, 1 squat, 2 extension, 3 gait) | OK(session counter, segment = code), or ERROR bad_arg (detail 2) / not_ready (Wi-Fi sync) |
| 0x04 STREAM | 5 | start seq u32 | RANGE .. END, or ERROR busy (a STREAM is running) / queue_full |

Flash log opcodes (exact lengths, including the opcode byte; the control characteristic
takes up to 136 bytes):

| opcode | len | args | answer on data |
|---|---|---|---|
| 0x10 LIST | 1 | | one SEG per sealed segment, then LISTEND |
| 0x11 READ | 11 | session u32, segment u16, offset u32 | SEGDATA from offset to the end, then SEGEND |
| 0x12 ACK | 7 | session u32, segment u16 | OK (rename to .kpa) |
| 0x13 DELETE | 7 | session u32, segment u16 | OK, or ERROR not_acked |
| 0x14 TIME | 7 | unix s u32, ms u16 | EVENT (seq of the anchor, current exercise) + OK(session counter) |

Setup opcodes (section "Setup" has the layouts):

| opcode | len | args | answer on data |
|---|---|---|---|
| 0x20 GETINFO | 1 | | INFO |
| 0x21 PROVISION | 48 | 47-byte pairing blob | OK, or ERROR (recording, wrong_role, bad_arg + detail, io) |
| 0x22 CAL_STILL | 2 | duration_s u8 (2..10) | CAL, then OK (segment = new calibration version) or ERROR (not_still + detail = CAL status, recording, not_ready, io) |
| 0x23 MARK | 2 | kind u8 (1 standing zero, 2 marker) | MARK + OK, or ERROR not_recording / bad_arg (detail 2) / queue_full |
| 0x24 SHANK_SYNC | 1 | | thigh only: OK(session counter), or ERROR recording (STOP first) / not_ready (unprovisioned, no sampler) |
| 0x25..0x27 WIFI_SET, WIFI_CLEAR, WIFI_SYNC | | | thigh only: see "Wi-Fi sync" |
| 0x28 GETCAL | 1 | | both pods: CAL with status 5 (stored: the record in NVS, not a fresh measurement; samples 0, norm and stds 0), or ERROR not_calibrated |
| 0x29 CLEAR_BONDS | 1 | | both pods, authenticated link only: OK, then every NimBLE bond is deleted once this link has disconnected (the pod does not drop it; the phone disconnects). The passkey is printed on the serial log right then, and again on every connect while no bond exists. Pending only in RAM: a reboot before the disconnect cancels it |

**SHANK_SYNC** (thigh): the thigh sets `POD_REQ_ENTER_SYNC` in its ESP-NOW requests for
5 s (`POD_SHANK_SYNC_REQ_MS`). The shank seals its segment and advertises at once instead
of after 30 s idle. Refused while the thigh records: the shank closes BLE again as soon as
it sees RECORDING without ENTER_SYNC, so the phone sends STOP first and START when done.

Any opcode with a wrong length gets ERROR bad_arg, detail 1 (the older opcodes used to be
only logged). The 48-byte PROVISION write needs a long (prepared) write or an MTU of at
least 51.

TIME stores the anchor (session counter, t_ms, unix time) in NVS `kpstate`/`anchor` and in
segment headers of this session. **While the thigh records, TIME seals the open segment and
starts a new one (same session and exercise) at the anchor seq**, so the anchor is in that
new header at once; no new frame type, so every existing reader stays valid. The phone
applies a session's anchor (from any of its headers) to all segments of that session. The
EVENT before the OK carries the anchor seq (`ble_share.py time` prints it). On the shank
TIME never meets an open segment (it logs only while its BLE is off) and goes into its next
segment header. Only sealed segments are listed or read.
The open one is never read from flash (ERROR not_sealed). The storage work runs in the
data task, never in the NimBLE callback.

**Status** (80 B, version 3): byte 0 version, then state (0 idle, 1 recording),
exercise, flags (bit0 IMU ok, bit1 config ok = provisioned this boot, bit2 data task
busy), fw major, fw minor, battery mV (u16 at 6), samples recorded this session (u32 at
8), link-loss rows (u32), oldest seq in the window (u32), next seq (u32): the window is
`[oldest, next)` and is **empty exactly when oldest == next** (`pod_hist_oldest` never returns
a sentinel; RANGE uses the same rule). 0xFFFFFFFF in both is only the shank's "not
applicable". Then at 24: stored bytes u32, free bytes u32, session counter u32,
overwritten-unsynced u32, log ring drops u32, unsynced segments u16, log flags u8 (bit0
mounted, bit1 segment open), Wi-Fi byte u8 at 47 (thigh, see "Wi-Fi sync"; 0 on the shank). v3 adds the timing counters at 48..79 (u32
each, this boot, see "Flash stall counters"): tick_late_max_us, tick_late_total_ms,
tick_late_count, pair_timeouts, pair_late, log_write_max_us, log_sync_max_us,
log_fs_max_us. 80 B does not fit one notification at the default MTU (23, 20 B payload):
reads still work (long read), but **the app must request MTU >= 83** to get whole status
notifications (the 20 B status already did not fit since v2). `ble_share.py` still
decodes a 48-byte v2 status.

**Data**: a byte stream of records, each `type u8, length u8, payload`. Notifications
cut the stream at any byte (ATT MTU - 3), so the host reassembles it.

| type | payload |
|---|---|
| 0x01 ROW | seq u32, t_ms u32, flags u8, 12 x int16 raw counts (thigh 6, shank 6) |
| 0x02 END | next u32: resume point for the next pull |
| 0x03 GAP | first u32, count u32, reason u8 (0 aged out, 1 not captured, 2 Wi-Fi sync) |
| 0x04 EVENT | seq u32, exercise u8: effective from that seq |
| 0x05 RANGE | oldest u32, next u32: window at stream start |
| 0x06 SEG | session u32, segment u16, size u32, first_seq u32, last_seq u32, acked u8 (19 B) |
| 0x07 SEGDATA | offset u32, then 1..200 file bytes (5..204 B) |
| 0x08 SEGEND | session u32, segment u16, size u32, CRC-32 of the whole file (14 B) |
| 0x09 ERROR | opcode u8, code u8 (1 not found, 2 not sealed, 3 not acked, 4 range, 5 io, 6 no log), session u32, segment u16 (8 B) |
| 0x0A LISTEND | count u16 (2 B) |
| 0x0B OK | opcode u8, session u32, segment u16 (7 B) |
| 0x0C INFO | 17 B, see "Setup" |
| 0x0D CAL | 49 B, see "Setup" (status 5 = stored, from GETCAL) |
| 0x0E MARK | session u32 (counter), seq u32, kind u8 (9 B) |
| 0x0F WIFI | state u8, result u8, IPv4 4 B, port u16, sync_id 8 B (16 B; thigh, see "Wi-Fi sync") |

ERROR codes 7..12 belong to the setup opcodes: 7 recording (send STOP first),
8 not_recording, 9 bad_arg (segment = detail code), 10 wrong_role, 11 not_still
(segment = CAL status), 12 not_ready (unprovisioned, no sampler, or busy).
13 not_supported: the opcode is not served by this pod's role (shank: START, STOP,
EXERCISE, STREAM, MARK, SHANK_SYNC, WIFI_*) or is unknown. 14 queue_full (the data task's
queue was full: nothing was done, retry), 15 busy (STREAM while a STREAM runs; START while
CAL_STILL runs), 16 not_calibrated (GETCAL), 17 battery_low (reserved; no longer sent since 2026-12-09).
bad_arg detail for opcodes without their own table: 1 wrong length, 2 value out of range.

**Shank status** (same 80 B v3 layout): flags bit3 (0x08) = shank. Thigh-only fields are
**not applicable** and carry `0xFF` (exercise) or `0xFFFFFFFF` (window oldest, window
next, pair_timeouts, pair_late); `ble_share.py` shows them as `None`. `samples` = rows the
shank logged this boot, `link_loss` = requests it could not answer (stale sample),
session counter = the last thigh session it accepted. `state`: 0 idle, 1 logging (never
seen over BLE), 2 setup mode, 3 sync, 4 unprovisioned. Published once a second only while
its BLE is allowed.

Row flags (ROW records, log chunks): 0x01 link loss, 0x08 log drop, **0x10 standing-zero
mark, 0x20 marker**. **0x02 and 0x04 are reserved** (`POD_FLAG_RESERVED_02/04`): never set by
this firmware, ignore them. A failed thigh IMU read produces no row (the seq is missing: GAP
not_captured on STREAM, a seq jump in the log); a shank that cannot read its IMU does not
answer, so the thigh's row carries 0x01 link loss.

A stream covers `[start, next)` where `next` is the newest stored row plus one. The
pairer emits rows in seq order, so the newest row is never pending. Each seq with no
row becomes a `GAP` (not captured: before START, or the thigh IMU read failed). The
host adds its own `not_received` gaps for any seq jump.

Wire formats and tests: `lib/pod_core/include/pod_core.h`
(`test/host/test_pod_core.c` and `tech/iot/tests/test_ble_share.py` share the same
row bytes); the host tool is `tech/iot/tools/ble_share.py`.

## Setup (pairing, calibration, markers)

The phone sets up **both pods together** at the first connection. Shared code:
`lib/pod_core` (blob, calibration maths, records, pure C, host-tested), `src/pod_setup.cpp`
(GETINFO, PROVISION, CAL_STILL without BLE code) and `kp_config_store` / `kp_cal_*` in
`src/pod_config.cpp`. All three build in both envs.

**Setup mode (thigh).** A thigh without a complete pairing in NVS still starts BLE (blue
LED): GETINFO, PROVISION and the log opcodes work; no ESP-NOW, no sampler, no recording
(START is refused), CAL_STILL answers not_ready. An unprovisioned **shank** advertises
too (blue LED), runs its sampler (so CAL_STILL works before pairing) and has no ESP-NOW.

### First-connection flow (the app, both pods)

New pods (both unprovisioned, both advertising, blue LEDs):

1. **Scan**: `KneePod-T....` is the thigh, `KneePod-S....` the shank. Connect to each and
   pair (passkey from that pod's serial log; `tools/provision.py show-passkey` over USB).
   Request MTU >= 83 (whole status notifications) and >= 51 (PROVISION in one write).
2. **GETINFO** on both: role and Wi-Fi STA MAC (the ESP-NOW address; never use the BLE
   address, which is a different MAC, or a macOS UUID).
3. **Generate PMK and LMK** (16 B each) with a CSPRNG (`SecRandomCopyBytes`,
   `SecureRandom`, Python `secrets`), never a plain PRNG; neither may be all zero.
4. **PROVISION the shank first**, then **STOP + PROVISION the thigh** (the blob differs
   only in the role byte; the shank needs no STOP, it never logs while BLE is on). If the
   thigh fails, run the flow again.
5. **CAL_STILL on the shank** now, lying still on a table (its sampler runs while
   unprovisioned), and disconnect. Optional: CAL_STILL can also be done later (step 8).
6. **Power-cycle both pods** (slide switch). The pairing applies at the next boot; ESP-NOW
   keys are never swapped live. GETINFO shows `pending reboot` until then; a provisioned
   shank shows a white blinking LED until the power cycle.
7. After the power cycle the thigh auto-starts recording and the shank logs with it (BLE
   off, green LED). **TIME** on the thigh (unix time of a seq).
8. **CAL_STILL on the thigh**, lying still: STOP, CAL_STILL, START. For the shank (if not
   done in step 5): thigh STOP, **SHANK_SYNC**, connect to the shank (cyan LED), CAL_STILL,
   disconnect, thigh START.
9. Wear the pods; with the wearer standing straight and still, **MARK standing zero** (thigh).

Later syncs: thigh `sync` any time (LIST, READ, ACK). Shank: thigh STOP + SHANK_SYNC (or
switch the thigh off and wait 30 s), connect to `KneePod-S....`, LIST, READ, ACK, then
disconnect and START the thigh. The phone merges thigh and shank segments by session + seq
(the shank logs the thigh's seq and t_ms, so the thigh's TIME anchor covers both).

Re-pairing a provisioned shank: thigh STOP + SHANK_SYNC, or **3 quick power cycles** of the
shank (setup mode, cyan blinking), then the same steps 2-6.

### Pairing blob (PROVISION, 47 B after the opcode)

| offset | field |
|---|---|
| 0 | version u8 = 1 |
| 1 | role u8: 1 thigh, 2 shank (the role the receiving pod must have) |
| 2 | channel u8, 1..13 |
| 3 | PMK 16 B |
| 19 | LMK 16 B |
| 35 | thigh MAC 6 B |
| 41 | shank MAC 6 B |

The pod refuses (ERROR, `segment` = detail): wrong length (1), version (2), role not
the flashed role (3, code wrong_role), channel (4), an all-zero key (5), a zero,
multicast or duplicate MAC (6), its own MAC not at its role's slot (7). Refused while
recording (STOP first). It stores `role`, `channel`, `pmk`, `lmk` and `peer_mac` (the
other pod's MAC) in NVS `kpod`, the same keys `KPOD set` writes, clears
`kpstate`/`acc_sess`, and replies OK. The keys are never printed or echoed; the copies
in RAM and the control characteristic value are wiped after use (best effort: the
NimBLE host's own buffers are not under our control). NVS is plaintext unless flash
encryption is enabled.

### GETINFO (INFO record, 17 B)

info_version u8 (1), role u8 (flashed role), Wi-Fi STA MAC 6 B, fw major u8, fw minor
u8, flags u8 (bit0 provisioned this boot, bit1 calibrated, bit2 recording, bit3
PROVISION stored, power-cycle to apply, bit4 Wi-Fi credentials stored, bit5 Wi-Fi sync
running; bits 4-5 thigh only), calibration version u16, session counter u32.

### Calibration (CAL_STILL)

Refused while recording. The pod averages its own raw counts from the 50 Hz sampler
for `duration_s` (2..10) seconds (the data task waits; other BLE jobs queue). Needs at
least 90 % of the expected samples. Then, in this order, it rejects when:

| check | threshold | why |
|---|---|---|
| gyro std, any axis | > 33 counts (about 0.5 deg/s) | noise at DLPF 10 Hz is 1-2 counts; hand tremor is several deg/s |
| accel std, any axis | > 82 counts (about 0.01 g) | noise is about 13 counts rms (400 ug/rtHz) |
| \|mean accel\| | outside 0.85..1.15 g (6963..9421 counts) | covers the datasheet zero-g offset (80 mg) and sensitivity (3 %) |

Results, all in raw counts, **corrected = raw - value**: gyro bias = mean gyro; accel
offset = m - m * 8192 / |m| (m = mean accel vector), which makes the still vector 1 g
long along its measured direction (no axis is assumed vertical). A pass stores the record
in NVS `kpstate`/`cal` (survives `KPOD erase`): format u8 1, version u16 (incremented
each time), gyro bias 3 x i16, accel offset 3 x i16, unix s u32 (from this session's TIME
anchor, else 0). It goes into every new segment header: `calib_version`,
`calib_offset[0..2]` = accel offset, `calib_offset[3..5]` = 0, `gyro_bias[0..2]`.
**Calibration is metadata**: stored rows and the live stream stay raw counts; the app
applies it.

CAL record (49 B, sent on pass and on rejection): status u8 (0 ok, 1 gyro moving, 2 accel
moving, 3 gravity out of range, 4 too few samples, 5 stored: a GETCAL answer, the record in
force rather than a measurement, with samples, |mean accel| and the stds all 0), calibration version u16 (the one in
force), samples u16, gyro bias 3 x i16, accel offset 3 x i16, |mean accel| f32, gyro std
3 x f32, accel std 3 x f32 (counts), unix s u32. Then OK or ERROR.

### Marker (MARK)

Only while recording. The pod takes the current seq at once (in the BLE callback, so a
running sync does not delay it), sends a MARK record (session, seq, kind) on the data
characteristic, and sets a **row flag** on the first stored row with seq >= that seq:
0x10 standing zero, 0x20 marker (kind 2, "marker" everywhere). The flag is in the RAM window (STREAM rows) and in the
flash log rows (codec v2 already stores per-row flags), so the decoders need no change:
the `flags` column of the segment CSV shows it. The knee zero is computed by the app
from the data around that seq; the pod does not compute it.

### Flash stall counters

Status v3 and `KPOD status` (both pods; the shank prints only) report, since boot:

- `tick_late_max_us`, `tick_late_total_ms`, `tick_late_count`: lateness of the 50 Hz
  esp_timer tick n against `start + (n + 1) * 20 ms` (esp_timer catches up after a stall,
  so every tick runs); count = ticks more than 5 ms late.
- `pair_timeouts`: requests with no shank response by the 15 ms deadline (this also
  counts every tick while the shank is off); `pair_late`: responses that came after the
  deadline (unmatched), the signature of a stall.
- `log_write_max_us` (one chunk write), `log_sync_max_us` (flush + fsync) and
  `log_fs_max_us` (open, close, rotation remove) of the log writer. These are wall times,
  so preemption by higher-priority tasks is included: an upper bound.

On hardware: if `tick_late_max_us` tracks `log_sync_max_us` / `log_fs_max_us` and
`pair_late` grows while recording, LittleFS is breaking the 50 Hz timing.

## Shank BLE

The shank's BLE must never run while it logs (it would disturb the 50 Hz ESP-NOW timing;
both radios share one antenna on the C3). NimBLE is initialised **once at boot** and
never deinitialised; only advertising and the link are switched. The pure state machine
is `pod_sble_*` in `lib/pod_core` (host-tested in `test_shank_ble_window`); `main_shank.cpp`
runs it from `loop()` every 10 ms.

| state | BLE | ESP-NOW / logging | entered | left |
|---|---|---|---|---|
| UNPROV | advertising | no ESP-NOW | boot without a complete pairing | never (power-cycle after PROVISION) |
| SETUP | advertising | no ESP-NOW yet, no logging | 3 quick boots (below), provisioned | after 5 min, or when the phone disconnects after a PROVISION was stored -> CLOSING; ESP-NOW then starts (unless a PROVISION is pending) |
| SYNC | advertising / connected | answers the thigh, **no logging** | from OFF: a request with ENTER_SYNC, or no request with RECORDING for 30 s (thigh off or stopped) | a request with RECORDING and no ENTER_SYNC -> CLOSING |
| CLOSING | advertising stopped, link being dropped | answers, no logging | from SETUP or SYNC | radio idle (no advertising, no link) -> OFF |
| OFF | off | logs while RECORDING | boot (provisioned), CLOSING | as above |

Rules that keep BLE and logging apart:

- The Wi-Fi receive callback never calls NimBLE. It records the request flags (under a
  spinlock) and checks `g_log_ok` on every request. `loop()` clears `g_log_ok` **before**
  it allows BLE, and sets it again only in OFF once `ble_radio_idle()` is true (advertising
  stopped and the link gone). Rows served between RECORDING and that moment are answered
  but not logged on the shank (expected: a fraction of a second; the thigh's rows exist).
- Entering SYNC seals the open segment (also when no request comes at all).
- CAL_STILL and PROVISION are refused unless BLE is really open (SETUP, SYNC, UNPROV) and
  nothing is logged; a CAL_STILL whose window is cut by RECORDING stores nothing (ERROR
  recording).
- Setup mode wins over a recording thigh: ESP-NOW is not started during it, so the shank
  neither answers nor logs for up to 5 minutes.
- "Idle" means no request **with RECORDING** for 30 s: a stopped thigh keeps sending
  requests without RECORDING, and the shank then opens BLE as well.

**Setup-mode trigger (3 quick power cycles).** Every boot adds 1 to `kpstate`/`boots`
(first thing in `setup()`, before the 3 s USB serial wait); after 5 s of uptime the pod
clears it. The boot that reaches 3 enters setup mode and clears the counter. So: switch
on, off within 5 s, on, off within 5 s, on.

**LED codes (shank)**, in priority order:

| LED | meaning |
|---|---|
| red | IMU or ESP-NOW init failure |
| amber | battery below 3.5 V |
| blue, steady | unprovisioned, BLE advertising |
| cyan, blinking 4 Hz | setup mode (3 quick power cycles), 5 min |
| white, blinking 1 Hz | PROVISION stored: power-cycle to apply |
| cyan, dim | sync: BLE advertising for the phone |
| cyan, bright | sync: phone connected |
| green | logging (BLE off) |
| green, dim | running, not logging (thigh stopped or absent, BLE closing) |

The thigh's LED is unchanged (exercise colour, dim while stopped; blue unprovisioned).

**Opcodes per pod**

| opcode | thigh | shank |
|---|---|---|
| 0x01 START, 0x02 STOP, 0x03 EXERCISE, 0x04 STREAM | yes | ERROR not_supported |
| 0x10 LIST, 0x11 READ, 0x12 ACK, 0x13 DELETE | yes | yes (its own segments) |
| 0x14 TIME | yes (anchor at its seq) | yes: the thigh's clock is extrapolated from the newest accepted request (seq, t_ms); EVENT(seq, exercise 0xFF) + OK(session); not_ready if no request this boot. Not saved in NVS. |
| 0x20 GETINFO, 0x21 PROVISION, 0x22 CAL_STILL | yes | yes (refused while logging) |
| 0x23 MARK | yes | ERROR not_supported (marks are thigh rows) |
| 0x24 SHANK_SYNC | yes | ERROR not_supported |
| 0x25 WIFI_SET, 0x26 WIFI_CLEAR, 0x27 WIFI_SYNC | yes | ERROR not_supported |
| 0x28 GETCAL, 0x29 CLEAR_BONDS | yes | yes |
| status characteristic | yes | yes, shank fields (see "Shank status") |

Heap: both pods print `heap after BLE init` and `heap with ESP-NOW and BLE up` (free,
largest block, min free) at boot; the shank adds `heap free, min free since boot` to its
5 s report. `espnow_link` logs the Wi-Fi power-save mode actually in force (it must be
off; with BT on, coexistence may change it).

## Pairing

- LE Secure Connections, bonding, MITM (passkey). The pod uses DisplayOnly, so the
  central must offer keyboard input (KeyboardOnly or KeyboardDisplay), or the link is
  Just Works and the pod refuses it.
- The 6-digit passkey is random per pod (thigh and shank each create their own at boot when
  BLE starts, provisioned or not), stored in NVS (`kpod`/`ble_pk`), and printed on the serial
  log at boot and on connect only while no central is bonded yet, and once when
  CLEAR_BONDS deletes the bonds. `KPOD show-passkey` prints it any time. Keep
  the serial log private.
- Same policy on both pods, each with its own passkey and bonds.
- One central at a time: a second connection is refused while one is live.
- The pod starts pairing as soon as a central connects. Every access needs an encrypted,
  passkey-authenticated (MITM) link: status read (`READ_AUTHEN`), control write
  (`WRITE_AUTHEN`), and the **notify subscriptions**: the CCCD descriptors of status and
  data (read and write) are registered with encrypted + authenticated permissions
  (`ble_gatts_set_clt_cfg_perm_flags` before the server starts; this also covers the GATT
  service's Service Changed CCCD). A subscribe on an unpaired link gets ATT error
  insufficient authentication / encryption (the central then pairs). In addition nothing is
  notified (status or data) before the link is authenticated (`g_secure`), and an
  unauthenticated link is disconnected after pairing completes.
- Bonds live in the NimBLE store. **CLEAR_BONDS** (0x29) forgets every phone once the
  current link is down (pair a new phone; the passkey is printed again). To rotate the
  passkey itself: `KPOD erase`, reboot, and clear the bond on the host.

## Wi-Fi sync (thigh only)

The thigh can upload its flash log over the home Wi-Fi instead of BLE. The shank still
syncs over BLE (the Wi-Fi sync asks it to open BLE). **Recording and Wi-Fi never run at the
same time**: ESP-NOW is pinned to the pods' channel and joining a router moves the radio.
Code: `src/wifi_sync.{h,cpp}` (thigh env only) and the pure, host-tested part
`lib/pod_core/{include/pod_wsync.h,src/pod_wsync.c}` (request MAC, sealing, routes, state
machine, WIFI_SET parsing). Python reference: `ble_share.py wifi-set`, `wifi-clear`,
`wifi-sync`.

### BLE opcodes (thigh; the shank answers ERROR not_supported)

| opcode | len | args | answer on data |
|---|---|---|---|
| 0x25 WIFI_SET | 35 + s + p (36..131) | ssid_len u8 (s = 1..32), ssid (no NUL), pass_len u8 (p = 0 open network, or 8..63 printable ASCII, or 64 hex PSK), pass, sync key 32 B (phone CSPRNG, not all zero) | OK, or ERROR recording (STOP first) / not_ready (sync running) / bad_arg + detail (1 length, 2 ssid, 3 password, 4 key) / io |
| 0x26 WIFI_CLEAR | 1 | | OK, or ERROR not_ready (sync running) / io |
| 0x27 WIFI_SYNC | 1 | | OK (started), then WIFI records; or ERROR not_ready + detail (1 no credentials, 2 already running) |

The control characteristic now takes up to 136 bytes (`POD_BLE_CONTROL_MAX`): a 131-byte
WIFI_SET needs a long write or MTU >= 134. The write is authenticated like every control
write. WIFI_SET stores `ssid`, `pass` and `key` in NVS namespace **`kpwifi`** (plaintext
unless flash encryption is on). `KPOD erase` now clears `kpod` **and** `kpwifi`. The
password and the key are never printed or echoed; the RAM copies and the control value are
wiped (best effort, as for PROVISION). `WiFi.persistent(false)` keeps IDF from copying
them into its own Wi-Fi NVS, and the teardown erases the driver's RAM config.

**WIFI record** (0x0F, 16 B payload): state u8, result u8, IPv4 4 B (a.b.c.d order),
port u16, sync_id 8 B. Sent on every state change.
States: 0 idle, 1 stopping, 2 connecting, 3 serving. Results: 0 none, 1 ok (phone posted
done), 2 idle timeout, 3 connect failed (no IP in 20 s), 4 Wi-Fi lost, 5 server failed
(mDNS, HTTP, AES-GCM self-test), 6 low memory, 7 aborted (BLE STOP),
8 ESP-NOW restore failed (retried every 2 s from loop).
**Status byte 47** (reserved before; version stays 3): bit 0 credentials stored, bits 1..3
state, bits 4..7 last result. 0 on the shank. **INFO flags**: 0x10 credentials stored,
0x20 sync running. **GAP reason 2** (STREAM): the seqs between the sync's pause and the
resumed START (in the flash log it shows only as a seq jump between two segments).

### State machine (`pod_ws_step`, run from `loop()` every 10 ms)

| state | what runs | leaves |
|---|---|---|
| idle | normal recording | WIFI_SYNC -> stopping: STOP (seals the segment), ENTER_SYNC in the ESP-NOW requests for 5 s (the shank seals and opens BLE), new random 8-byte sync_id |
| stopping | ESP-NOW still up, sampler runs, nothing logged | after >= 2 s and the segment sealed (at most 5 s) -> connecting: `link_end` (sends stop, ESP-NOW deinit), heap check (free >= 60000 and largest block >= 16000, else low_mem), STA joins the stored network |
| connecting | | IP -> serving: AES-GCM self-test, buffers, mDNS, HTTP. 20 s without IP -> connect failed |
| serving | HTTP on port 8080 | POST /v1/done -> ok; 10 min without an authenticated request -> idle timeout; STA lost -> wifi_lost; any start failure -> its result |

Every path out (including BLE STOP in any state) runs the same **teardown**: HTTP stop,
mDNS free, STA disconnect (config erased), buffers freed, subkeys wiped, then ESP-NOW is
rebuilt exactly as at boot (channel, init, PMK, callbacks, encrypted peer, power save
off; the channel is read back and logged). Recording resumes (**new segment, same
session**) only if it was recording before and the end was not a STOP. While a sync runs
the thigh refuses START, EXERCISE and SHANK_SYNC (log line), answers LIST, READ, ACK,
DELETE, PROVISION and CAL_STILL with ERROR not_ready (the HTTP server owns the log), and a
BLE **STOP ends the sync** without resuming (the phone's way out if HTTP fails). BLE stays
up the whole time. A BLE disconnect does not end the sync. The sampler keeps ticking (no
`esp_now_send` while paused; the pairer still counts timeouts, so `pair_timeouts` grows
during a sync). Nothing of this runs in the sampler or a radio callback.

### HTTP API (port 8080, mDNS `KneePod-T<mac4>._kneepod._tcp`, host `kneepod-t<mac4>`)

| method, target | answer plaintext |
|---|---|
| GET `/v1/info` | INFO record + WIFI record (BLE record format) |
| GET `/v1/segments` | SEG records + LISTEND, the same bytes as the BLE LIST answer |
| GET `/v1/segments/<session 8 hex>/<segment 4 hex>?offset=<dec>&len=<dec>` | DATA: 0x10, session u32, segment u16, size u32 (whole file), offset u32, then file bytes [offset, offset + n), n = min(len, size - offset); len 1..16384. Only sealed segments; ERROR record (not_found, not_sealed, range, io, not_ready) otherwise |
| POST `/v1/segments/<s>/<g>/ack` | OK (opcode 0x12) or ERROR |
| POST `/v1/done` | OK (opcode 0x27); the pod then tears down |

Hex is lower case, the query exactly `offset=..&len=..`. Unauthenticated or malformed
requests get an empty 401 / 400 / 404 / 405 / 413 and are not sealed. Answers are sent
with chunked transfer encoding, sealed piece by piece (1 KB plaintext, separate in and out
buffers), so the pod holds no 16 KB buffer. A cut body (flash read error) closes the socket;
the client retries from its offset. The phone verifies every chunk CRC (`chunk_codec.py`)
before it acks, as in the BLE sync.

### Crypto format (exact)

All integers little endian unless stated.

- Subkeys: `k_mac = HMAC-SHA256(sync_key, "kneepod-wifi-v1 mac")`,
  `k_enc = HMAC-SHA256(sync_key, "kneepod-wifi-v1 enc")` (ASCII labels, no NUL).
- **Request**: header `X-KP-Auth: <ctr 8 hex><mac 64 hex>` (72 lower-case hex chars, ctr
  printed big-endian). `mac = HMAC-SHA256(k_mac, M)`,
  `M = "KPQ1" | sync_id 8 | method_len u8 | method | target_len u16 | target | ctr u32 | body_len u32 | body`.
  `target` is the request target as sent (path and query). `ctr` starts at 1 each sync and
  must be strictly greater than the last accepted one. The MAC is compared in constant
  time; only an authentic request moves the counter. Body at most 64 bytes, target at
  most 96.
- **Response**: `"KPS1" | nonce 12 | ciphertext | tag 16`, AES-256-GCM with `k_enc`,
  `nonce = sync_id 8 | rctr u32` (rctr = 1, 2, ... per sealed answer; never reused within a
  sync; sync_id is fresh random per sync),
  `AAD = "KPR1" | sync_id 8 | method_len u8 | method | target_len u16 | target | ctr u32`
  (the request's counter, so an answer cannot be swapped onto another request).
- The pod runs a known-answer AES-GCM test and an HMAC-SHA256 test (RFC 4231 cases 2 and
  6, `pod_ws_hmac_selftest`) before each sync and refuses to serve if either fails. On the
  pod both use **mbedTLS** (`mbedtls_md_hmac` with SHA-256 on the C3's SHA accelerator); the
  pure C SHA-256/HMAC in pod_wsync.c is compiled only for the host (not on `ESP_PLATFORM`).
  The host test runs the same vectors through the pure C code and through OpenSSL (the
  stand-in for mbedTLS, `pod_ws_set_hmac`). Wire format unchanged.
- Vectors: `test/host/gen_wsync_vectors.py` (Python hashlib/hmac + `cryptography`) writes
  `test/host/wsync_vectors.h` and `tech/iot/tests/wsync_vectors.json`; the C host test (via
  OpenSSL for GCM) and the Python tests check the same bytes.

### Limits

- Only the thigh; one client at a time (2 sockets). The LAN sees the pod's IP, port, mDNS
  name and traffic sizes; not the data, and it cannot read, ack, delete or end the sync.
  A replayed request is refused; a power cut mid-sync loses nothing (acks are renames).
- The sync key and the Wi-Fi password sit in plaintext NVS unless flash encryption is on.
- No TLS: the app-layer seal replaces it (no certificate handling on the pod).
- Recording pauses for the whole sync (rows are not buffered; GAP reason 2 covers them).
- Python: `ble_share.py wifi-set --address THIGH --ssid S` prompts for the password and
  saves the sync key to `kneepod-sync-<addr>.json` (mode 600). `wifi-sync --address THIGH
  --out DIR` sends WIFI_SYNC, uses the IP from the WIFI record (or `--host`, or `--mdns`
  with `zeroconf`), fetches, verifies, acks, posts done; on an HTTP failure it sends STOP
  and, if the thigh was recording, START. Needs `cryptography`.

### Memory (build numbers; runtime heap needs hardware)

| env | static RAM before | after | flash used (pio) before | after | firmware.bin | size-gate headroom after |
|---|---|---|---|---|---|---|
| thigh | 75064 B | 77928 B | 1272855 B | 1368157 B | 1405504 B | 232896 B (227.4 KiB; was about 330 KiB) |
| shank | 71200 B | 71272 B | 1269779 B | 1270661 B | 1306144 B | 332256 B (324.5 KiB) |

After the answer-rule / GETCAL / CLEAR_BONDS / resync / mbedTLS HMAC changes: thigh static
RAM 78152 B, flash 1370525 B, firmware.bin 1408480 B, headroom 229920 B (224.5 KiB); shank
71488 B, 1273369 B, 1309312 B, headroom 329088 B (321.4 KiB).

2026-12-09, inference stub removed, 1.5 MiB OTA slots (0x180000): thigh static RAM 74632 B,
flash 1375611 B, firmware.bin 1413616 B, size-gate headroom 93712 B (91.5 KiB); shank
71592 B, 1279249 B, 1315376 B, headroom 191952 B (187.5 KiB). The earlier headroom figures
above were measured against a larger slot. The thigh has the least room: new thigh
features must fit in about 90 KiB.

esp_http_server, mDNS and the STA path cost about 95 KB of flash on the thigh. At runtime
the STA join adds the WPA supplicant, lwIP sockets and buffers (dynamic RX up to 32
buffers), the httpd task (6 KB stack) and mDNS on top of NimBLE and the Wi-Fi driver; the
sync's own buffers are about 6 KB. The pod prints the heap (free, largest block, min free)
before the join, after the IP, after HTTP/mDNS start and after the teardown, and refuses
to join below 60000 B free / 16000 B largest block, and prints the httpd stack high-water
mark at teardown. Those floors are guesses: set them
from the prints on a real board.

## Build and test

```sh
cd firmware/knee_pod_s3
pio run -e thigh -e shank            # both envs; both pull NimBLE-Arduino
sh test/host/run.sh                  # pod_core C tests (host, no hardware)
cd ../.. && python -m unittest discover -s tech/iot/tests -v   # ble_share tests, no bleak
```

`bleak` is needed only for the radio commands: `pip install bleak`.

```sh
python tech/iot/tools/ble_share.py scan                                # KneePod-T / KneePod-S
python tech/iot/tools/ble_share.py shank-sync --address THIGH --stop  # open the shank's BLE
python tech/iot/tools/ble_share.py status --address ADDR
python tech/iot/tools/ble_share.py exercise squat --address ADDR
python tech/iot/tools/ble_share.py start --address ADDR
python tech/iot/tools/ble_share.py stop --address ADDR
python tech/iot/tools/ble_share.py pull --address ADDR --out session.csv --start-seq 0
python tech/iot/tools/ble_share.py time --address ADDR
python tech/iot/tools/ble_share.py sync --address ADDR --out logs/    # LIST, READ, verify, ACK
python tech/iot/tools/ble_share.py delete --address ADDR --session 0x2a --segment 0
python tech/iot/tools/ble_share.py info --address ADDR
python tech/iot/tools/ble_share.py provision --thigh ADDR --shank ADDR [--channel 1]
python tech/iot/tools/ble_share.py provision --thigh ADDR --shank-mac MAC --pair-file pair.json
python tech/iot/tools/ble_share.py calibrate --address ADDR --seconds 5
python tech/iot/tools/ble_share.py mark --address ADDR --kind standing
python tech/iot/tools/ble_share.py getcal --address ADDR       # stored calibration
python tech/iot/tools/ble_share.py clear-bonds --address ADDR  # forget paired phones
python tech/iot/tools/ble_share.py wifi-set --address THIGH --ssid MyWifi   # prompts password
python tech/iot/tools/ble_share.py wifi-sync --address THIGH --out logs/    # needs cryptography
python tech/iot/tools/ble_share.py wifi-clear --address THIGH
```

`sync`, `info`, `calibrate`, `time` and `provision` take a shank address too.
`provision --thigh ADDR --shank ADDR` pairs both pods over BLE: GETINFO on both (if the
thigh is already provisioned it first sends STOP + SHANK_SYNC so a provisioned shank
opens BLE), then PROVISION on the shank (no STOP) and STOP + PROVISION on the thigh. It
stops with a clear message, writing nothing, if the shank cannot be reached.
`--shank-mac` (from `KPOD status` on the shank) still provisions the thigh over BLE and
saves the keys to `--pair-file` (mode 600) for `tools/provision.py pod --role shank
--pair-file ...` over USB.
`tools/provision.py` (USB serial, pyserial) has `status`, `show-passkey` and `pod`
(`KPOD set` for role, channel, peer_mac, pmk, lmk). The SD-era key derivation is gone.

`sync` resumes a partial `<session>_<segment>.kpl.part` by offset. It checks the SEGEND
size and CRC, decodes every chunk (and its CRC) with `chunk_codec.py`, skipping bad frames
to the next good one and printing each gap, writes `.kpl` and a decoded `.csv` (raw-count
units with the rounding undone), and only then ACKs. `start`, `stop` and `exercise` wait for
the OK / ERROR; `time` prints the anchor seq from the EVENT.

## Not verified on hardware

Compiled with PlatformIO on the dev machine, not run on a board. Not yet checked: pairing
and the passkey prompt on each OS, real throughput and MTU, and ESP-NOW latency and loss
while a BLE link is up (both use the radio on the C3). The RAM and flash numbers are
from the build only, not a runtime heap measurement after NimBLE starts. The flash log
also needs hardware checks:
- On the single-core C3, every flash erase or program stalls the cache. The sampler
  (esp_timer), Wi-Fi and BLE all stop during it, so expect pairer timeouts (15 ms
  deadline) during sector erases and rotation deletes.
- Not measured yet: LittleFS write and erase time against the 50 Hz tick (read the
  status v3 timing counters while recording), ring headroom, mount-scan time on a full
  partition, flash wear with a sync every 5 s, the log lost at a power cut, and real
  BLE throughput for `sync`.
- Setup: PROVISION over a real link (long write), the setup-mode boot, a pairing applied
  after the power cycle, CAL_STILL thresholds against real pods on a table and in a hand,
  and MARK flags in synced segments.
- **First check:** the boot line `Wi-Fi power save:` on both pods. The shank now enables
  the BT controller next to Wi-Fi; if IDF coexistence overrides `WIFI_PS_NONE`, the 50 Hz
  request/response timing suffers.
- Wi-Fi sync (none of it has run on a board): the heap at each print (NimBLE + Wi-Fi STA
  + httpd + mDNS, no PSRAM), the httpd stack high-water mark, joining a WPA2 router with
  BLE connected (coexistence), real throughput, mDNS discovery from a phone, that
  `link_restore` really brings the channel and ESP-NOW timing back (watch
  `ESP-NOW restored: channel` and `pair_timeouts` after the sync), that IDF does not
  keep the credentials elsewhere in NVS, and the shank's BLE sync running at the same time.
- Shank BLE: Wi-Fi/BLE coexistence on the shank (the thigh already runs both), the time from RECORDING to "radio idle" (how many rows go unlogged),
  advertising restart after a disconnect on both pods, the 3-quick-boot trigger with the
  real slide switch (and that brown-outs do not count), SHANK_SYNC end to end, the LED
  codes, and the heap left after NimBLE init (the boot print; the build gives static RAM
  only).

---

# Legacy: two_imu_logger and on-device inference

[`two_imu_logger/two_imu_logger.ino`](two_imu_logger/two_imu_logger.ino) is the old
two-MPU6050 + SPI SD acquisition sketch (one board, both IMUs cabled). It is kept for
reference only; the pods above replace it.

On-device inference is **not planned** any more (decided 2026-12-09). The pods only
record; the phone app computes the knee angle and runs the form model on synced data
(`docs/APP_PROTOCOL.md` sections 9.5 and 9.6). The thigh firmware's inference stub
(`src/infer.*`, `src/model/`) was removed. `firmware/model_test_s3` and the int8 TFLite /
emlearn exports in `artifacts/edge_*` stay as a record of the on-device study
(`docs/TRAINING_RESULTS.md`).

The Python angle filter and the pods' `pod_tilt_*` / `pod_knee_zero_*` must still agree
(the app may show either): `test/host/angle_vectors.h` is generated by
`test/host/gen_angle_vectors.py` from `knee_rehab.knee_angle` and checked by the host test
(`sh firmware/knee_pod_s3/test/host/run.sh`).
