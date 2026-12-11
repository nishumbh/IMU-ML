# Knee pods: app protocol (BLE contract for the Android app)

Status: **draft, written from the implemented code, not verified on hardware.** Nothing
here has run on a real pod with a real phone yet (see section 16). Research prototype,
not a medical device.

Snapshot described: branch `knee-s3-pipeline`, HEAD `242dc31` plus the working tree of
2026-12-08 after the Wi-Fi sync and the protocol fix pass (firmware 1.0, wire v2, status
v3, INFO v1, segment header v1, chunk codec v2, pairing blob v1, Wi-Fi sync v1: `KPQ1` /
`KPR1` / `KPS1`). If `firmware/` changes, re-check the sections that cite it.

Later addition (same day, not yet hardware-validated): phone-delivered BLE OTA with A/B slots
(opcodes 0x2A-0x2D, section 3.7) and the repartitioned flash layout (log 0xE0000); the passkey is
labelled on the pod and may be remembered in-app (section 2.3).

Sources of truth, in this order: `firmware/knee_pod_s3/lib/pod_core/include/pod_core.h`,
`pod_wsync.h` and `src/pod_core.c`, `src/pod_wsync.c` (every byte layout, the Wi-Fi
crypto and state machine), `src/ble_link.cpp` (GATT and pairing), `src/pod_service.cpp`
(shared opcodes, reply ordering), `src/main_thigh.cpp` and `src/main_shank.cpp` (role
opcodes, status), `src/wifi_sync.cpp` (Wi-Fi sync, HTTP), `src/log_store.cpp` (segment
files), `src/pod_setup.cpp` (GETINFO, PROVISION, CAL_STILL). The design notes are in
`firmware/README.md`. The reference client is `tech/iot/tools/ble_share.py` with
`chunk_codec.py`; it is an executable spec and its byte layouts were checked against the
C code (section 14). Wi-Fi crypto test vectors: `tech/iot/tests/wsync_vectors.json`.

All integers are **little endian**. "u32" is unsigned 32-bit, "i16" signed 16-bit, "f32"
IEEE-754 single. Offsets are in bytes from 0.

---

## 1. Overview

### 1.1 Two pods

| | Thigh pod | Shank pod |
|---|---|---|
| BLE name | `KneePod-T` + 4 hex digits (example `KneePod-T1A2B`) | `KneePod-S` + 4 hex digits |
| Role code (INFO, segment header, PROVISION) | 1 | 2 |
| Radio role | ESP-NOW master: owns the 50 Hz clock and the seq numbers | ESP-NOW slave: answers each thigh request with its latest sample |
| BLE | always available (advertises whenever no phone is connected) | only while it is not logging (section 1.5) |
| Wi-Fi sync | yes (section 12) | no: BLE only |
| Stores | its own 6 channels on flash, plus a RAM window of the merged 12 channels | its own 6 channels on flash |
| ML | no: models run in the phone app on synced data (section 9.6) | no |

Hardware: Waveshare ESP32-C3-Zero, GY-521 (MPU6050), one swappable LiPo, a slide switch.
There is no SD card and no button. The only user input on the pod is the slide switch.
The pods update over BLE (A/B slots, section 3.7): the phone sends a firmware image with its
SHA-256, the pod verifies it, switches slots and reboots, rolling back if the new image fails
to boot. The phone also changes settings and calibration.

The 4 hex digits in the name are the last two bytes of the pod's **Wi-Fi STA MAC**,
uppercase (`ble_link.cpp`, `ble_begin`). They are not the BLE address.

### 1.2 What each pod stores

- Each pod writes **only its own 6 channels** (ax, ay, az, gx, gy, gz) as **raw sensor
  counts** to a LittleFS partition of 896 KiB (`0xE0000`; the rest of the 4 MB flash is two
  1.5 MiB OTA app slots plus otadata, section 3.7), in segment files (section 7). The log
  writer rounds the counts before encoding (accel to 1/8, gyro to 1/2: section 9.3).
- The thigh also keeps the last 1024 merged rows (about 20 s, 12 channels, unrounded) in
  RAM for the live `STREAM` opcode.
- Calibration is **metadata**: rows stay raw counts; each segment header carries the
  calibration in force when it was opened (section 9.2).
- Sensor range: ±4 g (8192 LSB/g), ±500 deg/s (65.536 LSB per deg/s), DLPF 10 Hz,
  50 Hz output.

### 1.3 Sessions, segments, seq

- **Session**: one power-on of the thigh. It has an 8-byte id: a u32 counter (bytes
  0..3, little endian; never 0) followed by 4 random bytes. The counter is bumped once
  per thigh boot. The shank adopts the thigh's session from the requests.
- **seq**: the thigh's tick number since its sampler started at boot (u32, one per
  20 ms). On thigh rows `t_ms == seq * 20` exactly. The shank logs each row under the
  **thigh's** seq and t_ms (from the request), never its own clock.
- **Segment**: one file. A new segment starts at every START, at every exercise change
  while recording, after about 32 KB, and on the shank whenever logging resumes. Segment
  numbers are counted **per pod**: thigh segment 3 and shank segment 3 are unrelated.
- **Merge rule**: the app merges thigh and shank data by **(full 8-byte session from the
  segment headers, seq)**. Never merge by segment number. The opcodes LIST, READ, ACK and
  DELETE name a segment by (session counter u32, segment u16), which is unique on one pod.
  Store sessions in the app under the full 8 bytes: after a full flash erase of the thigh
  the counter can restart, and only the random half then tells sessions apart.
- Which seqs exist:
  - A seq where the thigh IMU read failed is skipped by the thigh: it exists on neither pod.
  - A seq the shank did not answer in time is a thigh row with flag `0x01` LINK_LOSS (its
    thigh channels are valid). The shank logs every response it handed to its radio, so a
    late or lost-in-the-air response can still be in the **shank** log for a thigh row
    flagged LINK_LOSS. Prefer the shank log's values when they exist.
  - The shank logs nothing while its BLE is open, while the thigh is not recording, for
    requests it never received, and when its own sample is stale (it then does not
    answer either).
  - A row dropped because the log queue was full is missing from that pod's log; the
    next logged row has flag `0x08`.
  - Seqs between the pause and the resume of a thigh Wi-Fi sync are recorded on neither
    pod (STREAM shows them as GAP reason 2; in the log they are a seq jump between two
    segments).

### 1.4 Live data and ML

The thigh merges the shank's response into 12-channel rows (thigh ax..gz, then shank
ax..gz) and keeps them in RAM. The phone can pull the RAM window with `STREAM` (section
3.4). No model runs on the pods (decided 2026-12-09): the knee angle and the form model
run in the app on synced or streamed data (sections 9.5, 9.6).

### 1.5 When the shank is reachable (shank BLE state machine)

The shank must never run BLE while it logs. Its state machine (`pod_sble_*` in
`pod_core.c`, run every 10 ms in `main_shank.cpp`):

| state | BLE | logging | entered | left |
|---|---|---|---|---|
| UNPROV | advertising | no (no ESP-NOW) | boot without a complete pairing | only by a reboot |
| SETUP | advertising | no (no ESP-NOW yet) | provisioned pod, 3 quick power cycles | after 5 min, or when the phone disconnects after a PROVISION was stored, to CLOSING |
| SYNC | advertising / connected | no (still answers the thigh) | from OFF: a thigh request with ENTER_SYNC (the thigh's `SHANK_SYNC`), or no request with RECORDING for 30 s (thigh off or stopped) | a request with RECORDING and without ENTER_SYNC, to CLOSING |
| CLOSING | advertising stopped, link dropped by the pod | no | from SETUP or SYNC | radio idle, to OFF (or back to SYNC on ENTER_SYNC) |
| OFF | off | yes, while the thigh records | provisioned boot, CLOSING | as above |

For the app this means:
- A new or unprovisioned shank always advertises.
- A provisioned shank advertises only when the thigh is stopped or off. The fast way is:
  thigh `STOP`, thigh `SHANK_SYNC`, then scan for `KneePod-S...` (it appears within about
  a second). The slow way is to switch the thigh off and wait 30 s.
- The shank stays reachable until the thigh records again. **A thigh `START` makes the
  shank drop the phone's link.** Finish the shank work before you START the thigh.
- 3 quick power cycles of the shank (on, off within 5 s, on, off within 5 s, on) give 5
  minutes of setup mode with no ESP-NOW. Use it only to re-pair a shank whose thigh is
  unavailable.
- Entering SYNC seals the shank's open segment, so everything it logged is listable.

Shank LED: blue = unprovisioned; cyan blinking 4 Hz = setup mode; white blinking 1 Hz =
PROVISION stored, power-cycle to apply; dim cyan = sync, advertising; bright cyan = sync,
phone connected; green = logging; dim green = running, not logging; amber = battery below
3.5 V; red = IMU or ESP-NOW failure. The thigh LED shows the exercise colour (dim while
stopped), blue when unprovisioned, amber for low battery, red for an IMU failure.

---

## 2. BLE transport

### 2.1 Advertising and scanning

- Advertising data: flags (general discoverable) and the **128-bit service UUID**.
- Scan response: the complete local name (`KneePod-T....` / `KneePod-S....`).
- Filter scans by the service UUID (`ScanFilter.setServiceUuid`). Read the name from the
  scan record to know the role. Advertising restarts by itself after the phone
  disconnects (the pod's loop calls `ble_poll`).

### 2.2 GATT

| Item | UUID | Properties | Max length | Content |
|---|---|---|---|---|
| service | `7b1d0000-6e7e-4c2b-9a51-6b6e65000000` | primary | | |
| control | `7b1d0001-6e7e-4c2b-9a51-6b6e65000000` | write (with response), authenticated | 136 B (`POD_BLE_CONTROL_MAX`) | one command per write: opcode byte + arguments (section 3) |
| status | `7b1d0002-6e7e-4c2b-9a51-6b6e65000000` | read (authenticated), notify (CCCD authenticated) | 80 B | status v3 (section 6), notified once a second |
| data | `7b1d0003-6e7e-4c2b-9a51-6b6e65000000` | notify (CCCD authenticated) | | record stream (section 4) |

Both pods serve the same service. Opcodes a pod does not serve answer `ERROR
not_supported` (section 3.1). The longest write is WIFI_SET (up to 131 bytes): it needs
MTU >= 134 or a long (prepared) write.

### 2.3 Security and pairing

- LE Secure Connections, bonding and MITM protection, **passkey entry**. The pod's IO
  capability is **DisplayOnly**: the pod has the passkey and the **phone must type it**.
  Android does this in its system pairing dialog (the phone is KeyboardDisplay). A
  central that offers no keyboard ends up with Just Works; the pod then disconnects it.
  Bench flow: read the passkey once with `show-passkey` over USB-C before first use and write
  it on the pod's paper label. The app can also remember it per pod (Keystore-encrypted,
  shown masked on the Pods screen with Show/Hide), so re-pairing needs no USB; the user still
  types it into the Android dialog (the app never injects it).
- The pod sends a security request as soon as a central connects. On Android, call
  `createBond()` yourself (or let the first authenticated access trigger it) and wait for
  `BOND_BONDED` **before any GATT operation**. On an unpaired link the status read, the
  control write **and the notification subscriptions** fail with ATT insufficient
  authentication / insufficient encryption: every CCCD (status, data, and the GATT
  service's Service Changed CCCD) is registered with encrypted + authenticated read and
  write permissions (`ble_gatts_set_clt_cfg_perm_flags`, `ble_link.cpp:278`). So **bond
  first, then enable notifications**; if a CCCD write fails with insufficient
  authentication or encryption, bond (or wait for `BOND_BONDED`) and write the CCCD
  again. In addition the pod sends nothing (no status, no data) until the link is
  encrypted and passkey-authenticated (`g_secure`), and it disconnects a link whose
  pairing ended without MITM authentication.
- **The passkey**: 6 decimal digits, random per pod, created on the first boot and kept
  in NVS (`kpod`/`ble_pk`). It can be below 100000: show and accept leading zeros. How the
  user gets it today:
  1. the pod's USB serial log prints it at boot and on every connect, **but only while the
     pod has no bond yet**; or
  2. over USB: `python firmware/knee_pod_s3/tools/provision.py show-passkey --port PORT`
     (`KPOD show-passkey`), at any time.

  Both need a computer with a USB cable. This is a known UX limitation for a phone-only
  user (section 15). Keep the passkey private.
- Each pod has its own passkey and its own bonds. **CLEAR_BONDS** (`0x29`, section 3.6)
  deletes every bond on the pod once the current link is down. If the pod lost its bond
  but the phone still has one (or the reverse), the encryption fails: tell the user to
  "forget" the pod in Android Bluetooth settings and pair again.
- Rotating a passkey: `KPOD erase` over USB removes `ble_pk` (and the pairing keys); a new
  one is made at the next boot. The NimBLE bonds are not erased by it (section 15).

### 2.4 Connections

- **One central per pod.** A second connection is disconnected while one is live.
- The phone may hold a link to the thigh and a link to the shank at the same time (two
  `BluetoothGatt` objects). The shank's link exists only while its BLE window is open.
- After a disconnect the pod advertises again within about 10 ms of its loop.

### 2.5 MTU

- Request **MTU 247** right after connecting (`requestMtu(247)`). The pod cuts the data
  stream into notifications of `MTU - 3` bytes, capped at 244 (`ble_link.cpp`, `MAX_CHUNK`).
- The minimum the app must get is **83** (the 80-byte status fits one notification).
  With a smaller MTU, status notifications are truncated: read the characteristic instead
  (a long read works).
- PROVISION is a 48-byte write: one write request needs MTU >= 51. WIFI_SET is up to 131
  bytes: MTU >= 134. Android falls back to a long (prepared) write automatically for a
  longer value; that path is not yet tested on hardware.
- The pod's own preferred MTU is the NimBLE-Arduino default (the firmware does not set
  it). Log the negotiated value (`onMtuChanged`).

### 2.6 The data stream: framing and reassembly

The data characteristic carries one byte stream of **records**:

```
type u8 | length u8 | payload (length bytes)
```

- A notification can end in the middle of a record, and one notification can hold several
  records (the pod batches up to 512 bytes per send, then cuts at `MTU - 3`).
- Records from one command are contiguous, and replies come in the order the commands
  were written (section 2.7). The only unsolicited records are the thigh's WIFI records
  (0x0F, section 12.3): they can arrive between the answers of two commands, never inside
  one. Route records by type and, for OK/ERROR, by the opcode byte.
- The longest record is 206 bytes (SEGDATA with 200 file bytes).
- Keep one reassembly buffer per pod link. Clear it when the link drops.

```kotlin
// One per connected pod. feed() is called from onCharacteristicChanged(data UUID).
class RecordParser {
    private val buf = java.io.ByteArrayOutputStream()
    fun feed(chunk: ByteArray): List<Pair<Int, ByteArray>> {
        buf.write(chunk)
        val all = buf.toByteArray()
        val out = mutableListOf<Pair<Int, ByteArray>>()
        var pos = 0
        while (all.size - pos >= 2) {
            val type = all[pos].toInt() and 0xFF
            val len = all[pos + 1].toInt() and 0xFF
            if (all.size - pos < 2 + len) break
            out += type to all.copyOfRange(pos + 2, pos + 2 + len)
            pos += 2 + len
        }
        buf.reset(); buf.write(all, pos, all.size - pos)
        return out
    }
    fun reset() = buf.reset()
}
```

Check each record's payload length against section 4 and treat a mismatch as a protocol
error (drop the link state and retry). The reference client raises on an unknown type;
the app may instead skip unknown types by their length byte, which is safer for newer
firmware.

### 2.7 Command model: the reply rule

- The ATT write response only says the pod received the bytes. The real answer comes on
  the data characteristic.
- **Every control write ends in exactly one final record**, and the final records leave
  **in the order the writes arrived** (`pod_core.h` "reply ordering", `pod_rq_*`,
  host-tested). Each write takes a ticket in the NimBLE task. Writes answered at once
  (START, STOP, EXERCISE, SHANK_SYNC, CLEAR_BONDS, and every refusal: wrong length,
  not_supported, bad argument, queue_full, ...) put their OK or ERROR into a 16-entry
  reply ring; the others go into the data task's 4-job queue. The data task sends ring
  entries older than its next job first, so the order holds across both paths.
- The final record per opcode (section 3.1, "Final record"): OK or ERROR for most
  opcodes; on success LIST ends with LISTEND, READ with SEGEND, STREAM with END, GETINFO
  with INFO and GETCAL with CAL. A CAL record is final **only** for GETCAL: CAL_STILL
  sends CAL and then OK or ERROR. TIME sends EVENT then OK; MARK sends MARK then OK. An
  ERROR for the opcode is always final.
- **A full job queue answers ERROR queue_full (14)**: nothing was done, retry. Hooks that
  change state check for room before they act, so a queue_full command was not executed.
- **Wrong length on any opcode** answers ERROR bad_arg with detail (`segment`) 1. An
  unknown opcode answers ERROR not_supported (13). An empty write (no opcode byte) gets
  no answer.
- Only when more than 16 immediate answers are pending at once is a command dropped
  without an answer (serial log line only). Those hooks check for room first, so a
  dropped command was not executed either. A pipelining app never gets near this; still,
  use a timeout for every command.
- The final record can also go missing when the link drops mid-answer, or when the
  pod's notifications stall for about 2 s (`ble_send` gives up and drops the rest of
  that answer, `ble_link.cpp:378`). Treat a timeout as "unknown outcome": re-read the
  state (status, GETINFO, LIST) before you repeat a state-changing command.
- Recommended: one command in flight at a time per pod (simplest, and what the reference
  client does). Pipelining is allowed: match the n-th final record to the n-th write.
- A CAL_STILL blocks the job queue for its whole window (2 to 10 s); commands queued
  meanwhile wait (and a 5th queued one gets queue_full). Immediate answers (START, STOP,
  ...) still come out in order, after the CAL_STILL's answer.
- Recommended timeouts: 5 s for START, STOP, EXERCISE, GETINFO, GETCAL, PROVISION, ACK,
  DELETE, TIME, MARK, SHANK_SYNC, CLEAR_BONDS, WIFI_SET, WIFI_CLEAR, WIFI_SYNC (its OK)
  and LIST; `duration + 5 s` for CAL_STILL; for READ and STREAM an idle timeout of 10 s
  (no record received), not a total timeout. Wi-Fi sync progress: section 12.6.

---

## 3. Control opcodes

Write to the control characteristic: byte 0 = opcode, then the arguments, **exact
length** (the length column includes the opcode byte).

### 3.1 Summary

| Op | Name | Len | Arguments | Thigh | Shank | Preconditions | Success reply on data | ERROR codes | Silent when |
|---|---|---|---|---|---|---|---|---|---|
| 0x01 | START | 1 | | yes | not_supported | thigh provisioned, not recording, no CAL_STILL running | none (status `state` becomes 1) | | refused for any precondition; wrong length |
| 0x02 | STOP | 1 | | yes | not_supported | recording | none (status `state` becomes 0) | | not recording; wrong length |
| 0x03 | EXERCISE | 2 | code u8: 0 none, 1 squat, 2 extension, 3 gait | yes | not_supported | | none (status `exercise`) | | code > 3; wrong length |
| 0x04 | STREAM | 5 | start_seq u32 | yes | not_supported | | RANGE, [GAP], [EVENT], ROW/GAP/EVENT..., END | | a STREAM already running; wrong length |
| 0x10 | LIST | 1 | | yes | yes | | SEG x n, LISTEND | no_log | wrong length |
| 0x11 | READ | 11 | session u32, segment u16, offset u32 | yes | yes | segment sealed | SEGDATA..., SEGEND | not_found, not_sealed, range, io, no_log | wrong length |
| 0x12 | ACK | 7 | session u32, segment u16 | yes | yes | segment sealed | OK | not_found, not_sealed, io, no_log | wrong length |
| 0x13 | DELETE | 7 | session u32, segment u16 | yes | yes | segment acked | OK | not_found, not_acked, io, no_log | wrong length |
| 0x14 | TIME | 7 | unix s u32, ms u16 | yes | yes | shank: a thigh request was seen this boot | EVENT, OK | shank: not_ready | wrong length |
| 0x20 | GETINFO | 1 | | yes | yes | | INFO | bad_arg (length) | |
| 0x21 | PROVISION | 48 | 47-byte pairing blob | yes | yes | thigh: not recording; shank: BLE window open (always true while connected) and not logging | OK | recording, bad_arg (+detail), wrong_role, io, not_ready | |
| 0x22 | CAL_STILL | 2 | duration_s u8, 2..10 | yes | yes | not recording / not logging; sampler running (thigh: provisioned) | CAL, OK | bad_arg, recording, not_ready, not_still (+detail), io | |
| 0x23 | MARK | 2 | kind u8: 1 standing zero, 2 generic | yes | not_supported | recording | MARK, OK | bad_arg, not_recording | |
| 0x24 | SHANK_SYNC | 1 | | yes | not_supported | thigh provisioned, sampler running, **not** recording | OK | recording, not_ready, bad_arg (length) | |
| 0x2A | OTA_BEGIN | 39 | version u16, total_size u32, sha256 32 B | yes | yes | thigh: not recording; no OTA transaction active | OK (session=0) | recording, busy, bad_arg (+detail segment), io | |
| 0x2B | OTA_WRITE | 6..133 | offset u32, chunk 1..128 B | yes | yes | OTA transaction active | OK (session=bytes written) | bad_arg (+detail; session=expected offset when the offset is wrong), io | |
| 0x2C | OTA_END | 1 | | yes | yes | OTA transaction has all bytes | OK (session=total size), then the pod reboots ~0.5 s later | bad_arg (size/hash mismatch), io | |
| 0x2D | OTA_ABORT | 1 | | yes | yes | | OK | | |

"Wrong length" for 0x01..0x14 is only logged on the pod; for 0x20..0x2D it answers
`ERROR bad_arg`. An unknown opcode is only logged. `not_supported` is `ERROR` with code 13,
session 0, segment 0.

### 3.2 START, STOP, EXERCISE (thigh)

- **START**: starts recording. It clears the RAM window (`first` = the next seq), resets
  the status `samples` and `link_loss` counters, ends a SHANK_SYNC window, and opens a new
  log segment **in the same session**. Silently refused when: not provisioned, a
  CAL_STILL is running, the RAM window could not be allocated at boot, or already
  recording. The battery level is never a reason (removed 2026-12-09).
- **STOP**: stops recording; the open segment is sealed once its queued rows are written
  (a fraction of a second). Silently ignored when not recording.
- **EXERCISE**: selects the exercise. Codes above 3 are ignored. A change while recording
  starts a new segment (one exercise per segment) and an EVENT in the RAM window. The
  exercise is saved and reused at the next boot.
- The thigh **auto-starts recording at every provisioned boot** with the last exercise.
  So PROVISION and CAL_STILL on the thigh always need a STOP first, and the app must send
  START again afterwards.

### 3.3 Flash log opcodes (both pods)

Section 7 has the file format and section 11 the flow.

- **LIST** answers one SEG record per **sealed** segment, oldest first by (session
  counter, segment), acked ones included (`acked` = 1), then LISTEND with the count. The
  open segment is never listed. At most 192 segments.
- **READ** streams bytes `[offset, size)` of a sealed segment as SEGDATA records (each
  1..200 bytes, offsets contiguous), then SEGEND with the size and the **CRC-32 of the
  whole file** `[0, size)`, even when offset > 0, so a resumed transfer is checked end to
  end. `offset == size` answers SEGEND only. `offset > size` answers ERROR range. The
  segment is protected from rotation during the READ. If the link drops, nothing more is
  sent: reconnect and READ again from the number of bytes you hold.
- **ACK** marks a segment as synced (the file is renamed `.kpl` to `.kpa`, atomically,
  so it survives a power cut). Acking an acked segment answers OK again.
- **DELETE** removes an **acked** segment at once. Optional: when the flash runs low the
  pod deletes the oldest acked segment by itself; if none is acked it deletes the oldest
  unacked one and counts it in status `overwritten` (data lost).
- For these opcodes the ERROR and OK records carry the session counter and segment of the
  request (LIST: 0, 0).

### 3.4 STREAM (thigh, live RAM window)

`0x04 start_seq u32`. Streams the merged 12-channel rows `[start_seq, next)` from RAM:

1. `RANGE(oldest, next)`: the window when the stream started.
2. If `start_seq` is before the current recording's first seq: `GAP(start, count,
   reason 1 not_captured)` up to it.
3. If still before `oldest`: `GAP(.., reason 0 aged_out)`: those rows left the RAM
   window and are gone (use the flash log).
4. `EVENT(seq, exercise)` for the exercise in force, then ROW records in seq order, with
   `GAP(reason 1)` for seqs that have no row and an EVENT at every exercise change.
5. `END(next)`: the resume point. Use it as `start_seq` of the next STREAM.

When `start_seq >= next`: RANGE then `END(start_seq)`. Add your own "not received" gap
for any seq jump that has no GAP record. ROW values are unrounded raw counts; shank
channels are 0 on LINK_LOSS rows. Calibration is not applied (section 9.2).

### 3.5 TIME (both pods)

`0x14 unix_s u32, unix_ms u16` (ms 0..999; the pod does not check it). Send the phone's
UTC time.

- **Thigh**: anchors `seq = next seq to be sampled`, `t_ms = seq * 20`, to the given
  time. Answers `EVENT(seq, current exercise)` then `OK(0x14, session counter, 0)`.
- **Shank**: it has no seq clock of its own, so it extrapolates the thigh's seq and t_ms
  from the newest thigh request (seq + elapsed / 20 ms). Answers `EVENT(estimated seq,
  0xFF)` then `OK(0x14, accepted session counter, 0)`, or `ERROR not_ready` when no
  thigh request was accepted this boot.
- The anchor is written **only into the next segment opened for that session**, never
  into the open one. The thigh opens its first segment at boot (auto-start), so the first
  segment of every session has no anchor unless the app sends TIME, then STOP and START.
  The anchor lives in RAM for one boot (the thigh also writes it to NVS
  `kpstate`/`anchor`, but nothing reads it back).
- Therefore **the app must keep the mapping itself**: on every connection to the thigh,
  send TIME and store `(session counter, EVENT seq, unix time)`. For a session the app
  never anchored, use any segment header of that session with `time_unix_s != 0`
  (section 9.4). The reference client's `time` command discards the EVENT record.

### 3.6 Setup opcodes

**GETINFO** (`0x20`, both): answers INFO (section 4.11). Works in every state, including
unprovisioned.

**PROVISION** (`0x21` + 47-byte blob, both). The blob:

| Offset | Field |
|---|---|
| 0 | version u8 = 1 |
| 1 | role u8: 1 thigh, 2 shank: the role of the pod that receives it |
| 2 | ESP-NOW channel u8, 1..13 (use 1 unless told otherwise) |
| 3 | PMK, 16 bytes |
| 19 | LMK, 16 bytes |
| 35 | thigh Wi-Fi STA MAC, 6 bytes (from the thigh's INFO) |
| 41 | shank Wi-Fi STA MAC, 6 bytes (from the shank's INFO) |

Both pods get the same blob except byte 1. The pod checks, in this order, and answers
`ERROR` with `segment` = detail code:

| Detail | Check | ERROR code |
|---|---|---|
| 1 | blob is not 47 bytes | bad_arg |
| 2 | version is not 1 | bad_arg |
| 3 | role is not this pod's flashed role | wrong_role |
| 4 | channel outside 1..13 | bad_arg |
| 5 | PMK or LMK all zero | bad_arg |
| 6 | a MAC is zero or multicast (bit 0 of byte 0 set), or the two MACs are equal | bad_arg |
| 7 | this pod's own STA MAC is not at its role's slot | bad_arg |

Other answers: `ERROR recording` (thigh recording, or shank logging; STOP the thigh
first), `ERROR io` (NVS write failed), `ERROR not_ready` (a PROVISION is still being
processed). On success: `OK(0x21, 0, 0)`; the pod stores the pairing and applies it **at
the next power-on** (INFO flag bit 3 until then). The keys are never echoed. NVS is
plaintext on the pod (no flash encryption).

**CAL_STILL** (`0x22 duration_s`, both): the pod must lie still (on a table). It averages
its own raw 50 Hz samples for `duration_s` seconds (2..10), then answers a **CAL record**
(pass or fail) followed by `OK(0x22, 0, new calibration version)` or an ERROR:

- `bad_arg`: duration outside 2..10 (no CAL record).
- `recording`: the thigh is recording (STOP first), or on the shank logging started
  during the window (the thigh STARTed); nothing stored, no CAL record.
- `not_ready`: no sampler (unprovisioned thigh, IMU failure) or a calibration already
  running; no CAL record.
- `not_still` with `segment` = CAL status: 1 gyro moving, 2 accel moving, 3 gravity out
  of range, 4 too few samples (less than 90 % of the expected samples).
- `io`: the pass could not be stored.

Rejection thresholds (in this order): any gyro axis std > 33 counts (about 0.5 deg/s);
any accel axis std > 82 counts (about 0.01 g); |mean accel| outside 6963..9421 counts
(0.85..1.15 g). These are not yet checked against real pods (KB-074).

On a pass the pod stores `version + 1` and uses it in every **new** segment header.

**MARK** (`0x23 kind`, thigh only, while recording): takes the next seq at once and
answers `MARK(session counter, seq, kind)` then `OK(0x23, session counter, 0)`. The first
row stored with `seq >=` that seq gets the row flag `0x10` (kind 1, standing zero) or
`0x20` (kind 2, generic), in the RAM window and in the thigh's flash log. Shank rows never
carry mark flags. Errors: `bad_arg` (kind not 1 or 2), `not_recording`.

**SHANK_SYNC** (`0x24`, thigh only): the thigh sets ENTER_SYNC in its ESP-NOW requests
for 5 s, so the shank seals its segment and opens BLE now. Answers `OK(0x24, session
counter, 0)`. Errors: `recording` (send STOP first), `not_ready` (thigh unprovisioned or
its sampler is not running). OK does not prove the shank heard it: scan for
`KneePod-S....` to confirm.

### 3.7 OTA (both pods)

Firmware update over BLE with A/B slots (`partitions.csv`): `otadata` at 0x10000/0x2000,
`ota_0` at 0x20000/0x180000, `ota_1` at 0x1A0000/0x180000 (ESP32-C3 app partitions are
0x10000-aligned, hence the 0x20000 start), and `log` shrunk to 0x320000/0xE0000
(896 KiB, about 32 min per pod). The bootloader rolls an image back if it does not call
`esp_ota_mark_app_valid_cancel_rollback()`; both roles call it once after config load +
IMU-ok, before recording starts. For all four opcodes the OK record's **session field is
the byte count written so far** (segment 0), not the session counter.

- **OTA_BEGIN** (`0x2A`, payload `[version u16 LE][total_size u32 LE][sha256 32 B]`, whole
  command 39 B): starts the transaction on the next-update partition. Answers `OK` with
  session 0. Errors: `recording` (thigh recording; STOP first), `busy` (a transaction is
  already active), `bad_arg` with `segment`=1 (wrong length) or 2 (bad value: total_size 0
  or over the 0x180000 slot), `io` (no update partition).
- **OTA_WRITE** (`0x2B`, payload `[offset u32 LE][chunk 1..128 B]`, command 6..133 B):
  appends at `offset`. Answers `OK` with session = bytes written. Re-sending a chunk that
  lies fully behind the write position is re-ACKed unchanged (idempotent retry). A wrong
  offset answers `ERROR bad_arg` (segment=2) with **session = the expected offset**; with
  no active transaction, `bad_arg` segment=3. A wrong length is `bad_arg` segment=1.
- **OTA_END** (`0x2C`): the pod checks the received size and the SHA-256 from OTA_BEGIN,
  then `esp_ota_end` + `esp_ota_set_boot_partition`, answers `OK` (session = total size)
  and **reboots about 0.5 s later**: the link dropping right after the END OK is the
  success signal (the app also treats a timeout/disconnect while awaiting that OK as
  success). A size or hash mismatch answers `ERROR bad_arg` (segment=2), aborts the
  transaction and keeps running the old firmware.
- **OTA_ABORT** (`0x2D`): discards the transaction (`esp_ota_abort` if active), answers
  `OK`; harmless with no transaction.

The shank accepts OTA only while its BLE window is open, like every opcode. There is no
image signing in v1: the SHA-256 is an integrity check; flashing still requires the bond.

---

## 4. Records on the data characteristic

`type u8, length u8, payload`. Payload offsets below.

| Type | Name | Payload length |
|---|---|---|
| 0x01 | ROW | 33 |
| 0x02 | END | 4 |
| 0x03 | GAP | 9 |
| 0x04 | EVENT | 5 |
| 0x05 | RANGE | 8 |
| 0x06 | SEG | 19 |
| 0x07 | SEGDATA | 5..204 |
| 0x08 | SEGEND | 14 |
| 0x09 | ERROR | 8 |
| 0x0A | LISTEND | 2 |
| 0x0B | OK | 7 |
| 0x0C | INFO | 17 |
| 0x0D | CAL | 49 |
| 0x0E | MARK | 9 |

4.1 **ROW** (STREAM): `0 seq u32 | 4 t_ms u32 | 8 flags u8 | 9 raw 12 x i16` (thigh ax,
ay, az, gx, gy, gz, then shank ax..gz; raw unrounded counts).

4.2 **END**: `0 next u32` (resume point).

4.3 **GAP**: `0 first u32 | 4 count u32 | 8 reason u8` (0 aged_out, 1 not_captured;
reason 2 is being added by the Wi-Fi work: treat unknown reasons as "missing").

4.4 **EVENT**: `0 seq u32 | 4 exercise u8` (effective from seq; 0xFF = unknown, shank TIME).

4.5 **RANGE**: `0 oldest u32 | 4 next u32` (RAM window at stream start; empty when
oldest == next).

4.6 **SEG**: `0 session counter u32 | 4 segment u16 | 6 size u32 | 10 first_seq u32 |
14 last_seq u32 | 18 acked u8` (0 or 1). `size` is the served size in bytes (header
included; a torn tail after a power cut is left out).

4.7 **SEGDATA**: `0 offset u32 | 4 file bytes (1..200)`.

4.8 **SEGEND**: `0 session counter u32 | 4 segment u16 | 6 size u32 | 10 crc32 u32` (of
the whole file `[0, size)`).

4.9 **ERROR**: `0 opcode u8 | 1 code u8 | 2 session u32 | 6 segment u16`. For log
opcodes session/segment are the request's; for setup opcodes session is 0 and segment is
the detail code (PROVISION detail, CAL status, CAL_STILL OK version) or 0.

4.10 **LISTEND**: `0 count u16` (number of SEG records sent).

4.11 **OK**: `0 opcode u8 | 1 session u32 | 5 segment u16`. Meaning of session/segment:
ACK/DELETE: the segment; TIME/MARK/SHANK_SYNC: the session counter, 0; CAL_STILL: 0, new
calibration version; PROVISION: 0, 0.

4.12 **INFO**: `0 info_version u8 (1) | 1 role u8 (flashed role: 1 thigh, 2 shank) |
2 Wi-Fi STA MAC 6 B | 8 fw major u8 | 9 fw minor u8 | 10 flags u8 | 11 calib_version u16
| 13 session counter u32`.
- flags: bit 0 provisioned (the pairing in use this boot is complete), bit 1 calibrated
  (a calibration record exists), bit 2 recording (thigh) / logging (shank), bit 3 a
  PROVISION was stored this boot: power-cycle to apply. Bits 4 and 5 are being added by
  the Wi-Fi work (section 12); ignore unknown bits.
- session counter: thigh, this boot's session; shank, the last thigh session it accepted
  (0 = none yet).
- The MAC is the **ESP-NOW address** to put in the PROVISION blob. Never use the BLE
  address for it.

4.13 **CAL**: `0 status u8 | 1 calib_version u16 | 3 samples u16 | 5 gyro_bias 3 x i16 |
11 accel_offset 3 x i16 | 17 accel_norm f32 | 21 gyro_std 3 x f32 | 33 accel_std 3 x f32 |
45 unix_s u32`.
- status: 0 ok, 1 gyro moving, 2 accel moving, 3 gravity out of range, 4 too few samples.
- `gyro_bias` and `accel_offset` are the values computed in this window (raw counts);
  `calib_version` is the version **in force after** this attempt (the new one on a pass,
  the old one on a rejection); `unix_s` is the stored record's time (0 if rejected or no
  TIME anchor this session). Norm and std are in counts.

4.14 **MARK**: `0 session counter u32 | 4 seq u32 | 8 kind u8`.

---

## 5. Error codes (ERROR record `code`)

| Code | Name | Meaning | Show the user |
|---|---|---|---|
| 1 | not_found | no such segment | "Already synced or removed." Refresh with LIST. |
| 2 | not_sealed | the segment is still being written | Not shown (LIST never lists it). Retry after STOP. |
| 3 | not_acked | DELETE of a segment the phone never acked | Not shown; ACK first. |
| 4 | range | READ offset beyond the file | Not shown; restart the READ from 0. |
| 5 | io | flash or NVS operation failed | "The pod could not read or write its memory. Try again; if it repeats, power-cycle the pod." |
| 6 | no_log | the log file system is not mounted | "This pod's storage is not available. Power-cycle it; if it repeats, the pod needs service." |
| 7 | recording | refused while recording / logging | Send STOP and retry; tell the user only if it repeats. |
| 8 | not_recording | MARK while stopped | "Start recording first." |
| 9 | bad_arg | wrong length or invalid field (`segment` = detail) | App bug: log it, "Something went wrong (code 9.detail)." |
| 10 | wrong_role | PROVISION blob for the other role | App bug or swapped pods: "This is the {thigh/shank} pod; check which pod is which." |
| 11 | not_still | CAL_STILL rejected (`segment` = CAL status) | 1/2: "Keep the pod completely still on a table and try again." 3: "The pod reads an unusual gravity value; place it flat and retry. If it repeats, the sensor may be faulty." 4: "Too few samples; try again." |
| 12 | not_ready | not provisioned, no sampler, busy, or (shank TIME) no thigh seen | Depends on the opcode: "Finish pairing and power-cycle both pods first", or "The sensor is not running", or retry in a few seconds. |
| 13 | not_supported | opcode not served by this pod's role | App bug: you sent a thigh opcode to the shank. |

Also handle: no answer within the timeout ("The pod did not answer. Move closer and
retry."), link lost during a transfer (resume silently, section 11.2), and pairing
failure (section 2.3).

---

## 6. Status characteristic (version 3, 80 bytes)

Read it, or subscribe: it is notified once a second (thigh: always; shank: only while
its BLE window is open). Status v2 (48 bytes) is the same as bytes 0..47.

| Off | Type | Field | Thigh | Shank (flags bit 3 set) |
|---|---|---|---|---|
| 0 | u8 | version | 3 | 3 |
| 1 | u8 | state | 0 idle, 1 recording | 2 setup mode, 3 sync (BLE open), 4 unprovisioned (0 idle / 1 logging are defined but never sent: the shank publishes only while BLE is open) |
| 2 | u8 | exercise | 0..3 | 0xFF (n/a) |
| 3 | u8 | flags | bit 0 IMU ok, bit 1 provisioned this boot, bit 2 data task busy (a command or STREAM is being served) | same, plus **bit 3 = shank** |
| 4 | u8 | fw major | 1 | 1 |
| 5 | u8 | fw minor | 0 | 0 |
| 6 | u16 | battery mV | 0 = no reading yet (the first one comes about 5 s after boot) | same |
| 8 | u32 | samples | rows stored in the RAM window **since the last START** | rows the shank logged this boot |
| 12 | u32 | link_loss | LINK_LOSS rows since the last START | requests it could not answer (stale sample) this boot |
| 16 | u32 | window oldest | first seq still in the RAM window (window empty when oldest == next) | 0xFFFFFFFF (n/a) |
| 20 | u32 | window next | one past the newest stored seq | 0xFFFFFFFF (n/a) |
| 24 | u32 | stored bytes | bytes in all segment files (open and acked included) | same |
| 28 | u32 | free bytes | free log space (estimate between scans) | same |
| 32 | u32 | session counter | this boot's session | last accepted thigh session (0 none) |
| 36 | u32 | overwritten | unacked segments deleted by rotation (persistent, never resets): **data lost** | same |
| 40 | u32 | log drops | rows the log queue dropped this boot | same |
| 44 | u16 | unsynced segments | segments not acked (the open one included) | same |
| 46 | u8 | log flags | bit 0 log mounted, bit 1 a segment is open | same |
| 47 | u8 | reserved | 0 (**being repurposed** by the Wi-Fi sync work as the thigh's Wi-Fi sync byte; see section 12) | 0 |
| 48 | u32 | tick_late_max_us | worst lateness of the 50 Hz tick this boot | same |
| 52 | u32 | tick_late_total_ms | sum of the lateness | same |
| 56 | u32 | tick_late_count | ticks more than 5 ms late | same |
| 60 | u32 | pair_timeouts | requests without a shank answer within 15 ms (also counts every tick while the shank is off) | 0xFFFFFFFF (n/a) |
| 64 | u32 | pair_late | shank answers that came after the 15 ms deadline (or did not match) | 0xFFFFFFFF (n/a) |
| 68 | u32 | log_write_max_us | longest chunk write | same |
| 72 | u32 | log_sync_max_us | longest flush + fsync | same |
| 76 | u32 | log_fs_max_us | longest open, close or rotation delete | same |

The timing counters (48..79) are wall times since boot. They exist to check on hardware
whether flash work breaks the 50 Hz clock: if `tick_late_max_us` tracks
`log_sync_max_us` / `log_fs_max_us` and `pair_late` grows while recording, it does
(KB-072). The app should show them only on a diagnostics screen. Useful user-facing
signals: battery, `overwritten` (warn: "some recordings were overwritten before they were
synced"), `unsynced segments`, `free bytes`, and on the thigh the link-loss ratio
`link_loss / samples` (a high value means the shank is off or out of range).

Battery threshold in the firmware: a warning below 3.5 V (serial log and LED only).
There is no critical cut-off any more (removed 2026-12-09, it blocked sessions): a pod
records until the cell or its protection cuts power, and the power cut seals the
segment. The app should warn the user from `battery_mv`.

---

## 7. Flash log: segment files

### 7.1 File

Name on the pod: `/s/<session counter, 8 lowercase hex>_<segment, 4 lowercase hex>.kpl`,
`.kpa` once acked. The phone never sees names, only (counter, segment). A segment is
sealed when it reaches about 32 KB, on STOP (thigh) or when logging stops (shank), at an
exercise change, and implicitly by a power cut (every file
on flash at boot is sealed). A power cut loses up to about 6 s of the newest rows (the log
is synced every 5 chunks); STOP loses nothing.

Layout: an 80-byte header, then frames back to back:

```
header (80 B) | len u16 | chunk (len B) | len u16 | chunk | ...
```

The `len` prefix is needed because a chunk does not carry its own length. Each chunk is
codec v2 (section 8) with `n_ch = 6` and up to 50 rows (1 s).

### 7.2 Header (80 bytes)

| Off | Type | Field | Value |
|---|---|---|---|
| 0 | 4 B | magic | ASCII `KPL1` |
| 4 | u8 | version | 1 |
| 5 | u8 | role | 1 thigh, 2 shank |
| 6 | u16 | header length | 80 |
| 8 | 8 B | session | counter u32 LE + 4 random bytes (the thigh's session) |
| 16 | u16 | segment | per pod |
| 18 | u8 | n_ch | 6 |
| 19 | u8 | exercise | thigh: 0..3 at segment start; shank: 0xFF unknown |
| 20 | u32 | first_seq | seq of the first row |
| 24 | u32 | first_t_ms | t_ms of the first row |
| 28 | u16 | sample_hz | 50 |
| 30 | u8 | accel_shift | 3 |
| 31 | u8 | gyro_shift | 1 |
| 32 | f32 | accel_lsb_per_g | 8192.0 |
| 36 | f32 | gyro_lsb_per_dps | 65.536 |
| 40 | u16 | calib_version | 0 = no calibration |
| 42 | 6 x i16 | calib_offset | [0..2] accel offset ax, ay, az (raw counts); [3..5] always 0 |
| 54 | 3 x i16 | gyro_bias | gx, gy, gz (raw counts) |
| 60 | u32 | time_unix_s | 0 = no anchor |
| 64 | u16 | time_unix_ms | |
| 66 | u32 | time_t_ms | the t_ms that equals the unix time above |
| 70 | 6 B | reserved | 0 |
| 76 | u32 | crc32 | CRC-32 of bytes 0..75 |

Reject the file when magic, version or header length differ, the CRC fails, `n_ch` is
outside 1..12 or a shift is above 15. Check that every chunk's `n_ch` and shifts equal
the header's.

### 7.3 CRCs

All CRCs are IEEE CRC-32 (reflected, polynomial 0xEDB88320, initial and final XOR
0xFFFFFFFF), the same as `java.util.zip.CRC32` and Python `zlib.crc32`. Check value:
CRC-32 of ASCII `123456789` is `0xCBF43926`. Three levels:
1. SEGEND crc32: the whole served file `[0, size)`, transport check.
2. Header crc32: bytes 0..75.
3. Each chunk's trailing crc32: every chunk byte before it.

---

## 8. Chunk codec v2

### 8.1 Layout

| Off | Type | Field |
|---|---|---|
| 0 | u8 | magic 0x02 |
| 1 | u32 | seq0: seq of row 0 |
| 5 | u32 | t0: t_ms of row 0 |
| 9 | u8 | n: rows, 1..50 |
| 10 | u8 | n_ch: channels, 1..12 (6 in segment files) |
| 11 | u8 | flags: OR of all row flags |
| 12 | u8 | ash: accel shift 0..15 |
| 13 | u8 | gsh: gyro shift 0..15 |
| 14 | n x u8 | per-row flags, **only when the flags byte is nonzero** |
| .. | varints | for rows 1..n-1: `(seq_i - seq_{i-1}) mod 2^32`, then `(t_i - t_{i-1}) mod 2^32` |
| .. | bits | payload: for each channel c = 0..n_ch-1 in order: k_c (4 bits), then n Rice codes |
| len-4 | u32 | crc32 of every byte before it |

Channel c is an accelerometer axis when `c % 6 < 3`, else a gyro axis; the shift of a
channel follows from that.

**Varints** are unsigned LEB128: 7 bits per byte, least significant group first, high bit
set on every byte but the last; minimal (no trailing zero byte); at most 5 bytes, and the
5th may carry only bits 28..31. Reject anything else.

**Payload bits** are read MSB first within each byte. For each channel:

1. `k` = the next 4 bits (0..15).
2. For i = 0..n-1 read one Rice code `u`:
   - count zero bits `q` until a one bit;
   - if `q < 24`: read `k` more bits `low`; `u = (q << k) | low`;
   - if 24 zeros are read (no one bit after them): **escape**: `u` = the next 18 bits.
     Reject an escape whose `u >> k` is below 24 (non-canonical).
3. Un-zigzag: `e = (u >>> 1) xor -(u and 1)`, that is `e = u / 2` for even u and
   `-(u + 1) / 2` for odd u.
4. Second-order prediction, per channel, restarting at each chunk:
   - `x_0 = e_0`
   - `x_1 = e_1 + x_0`
   - `x_i = e_i + 2 x_{i-1} - x_{i-2}` for i >= 2
5. Reject `x` outside `[-(32768 >> shift), 32767 >> shift]`.

After the last channel, the payload must end inside the last byte before the CRC, and the
padding bits must be zero.

### 8.2 Validation order (match it to get the same errors as the reference)

1. Length at least 18 bytes, else truncated.
2. CRC of the body, else CRC error.
3. Magic, n_ch 1..12, shifts 0..15, else format error.
4. n 1..50, else count error.
5. Per-row flags (if any): their OR must equal the flags byte.
6. Varints, then the bit payload; then the padding check.

### 8.3 Un-rounding

Stored values are `x = round_shift(count, shift)` with `round_shift(v, k) =
floor(v / 2^k + 1/2)` (round half up) saturated to `[-(32768 >> k), 32767 >> k]`. The
decoder restores counts with `count = x * 2^k`, saturated to int16 (exact for every stored
value). Resolution after rounding: accel 8 counts (about 0.98 mg), error at most ±4
counts; gyro 2 counts (about 0.031 deg/s), error at most ±1 count. Full scale +32767 is
stored as 4095 (accel) and comes back as 32760.

### 8.4 Worked example 1: a real log chunk

Test vector case 4 of `firmware/knee_pod_s3/test/host/chunk_vectors.h`: 6 channels, 50
rows, accel shift 3, gyro shift 1, 362 bytes. This is the segment-file format.

Header (14 bytes):

```
02            magic
4d 00 00 00   seq0 = 77
04 06 00 00   t0 = 1540 ms (= 77 x 20)
32            n = 50
06            n_ch = 6
00            flags = 0: no per-row flag bytes follow
03 01         ash = 3, gsh = 1
```

Deltas: 49 pairs `01 14` (seq + 1, t + 20 ms), 98 bytes. The bit payload starts at byte
112: `20 00 00 00 07 88 67 57 ...`. In bits:

```
0010                                   k = 2 for channel 0 (ax)
000000000000000000000000               24 zeros: escape
000000000111100010                     u = 482          -> e = 241
0001 10                                q = 3, low = 2: u = 14 -> e = 7
01 11                                  q = 1, low = 3: u = 7  -> e = -4
01 01                                  q = 1, low = 1: u = 5  -> e = -3
```

Prediction: `x0 = 241`, `x1 = 7 + 241 = 248`, `x2 = -4 + 2*248 - 241 = 251`,
`x3 = -3 + 2*251 - 248 = 251`. These are rows seq 77..80 of channel ax. The first row of
the chunk decodes to stored `(241, 229, 1131, -763, -2448, -2995)`; un-rounded
(x8, x8, x8, x2, x2, x2) to counts `(1928, 1832, 9048, -1526, -4896, -5990)`.
In SI units: ax = 1928 / 8192 g = 0.2354 g = 2.308 m/s^2; gx = -1526 / 65.536 =
-23.28 deg/s = -0.4064 rad/s. The last 4 bytes `e5 fe d1 05` are the CRC, 0x05D1FEE5.

### 8.5 Worked example 2: per-row flags, small k values

Test vector case 2: one 12-channel row, no shifts, 33 bytes:

```
02 07 00 00 00 8c 00 00 00 01 0c 02 00 00 | 02 | 08 42 10 84 2e c8 86 42 0a c4 b2 09 7d 00 | d4 1e ca b9
```

- Header: seq0 7, t0 140, n 1, n_ch 12, flags 0x02 (nonzero, so one per-row flag byte
  follows: `02`), no shifts. n = 1, so no varints.
- Payload (14 bytes, 112 bits): channels 0..6 are each `0000` (k 0) + `1` (u 0, e 0);
  channel 7 is `0111` (k 7) + `0 1 1001000` (q 1, low 72, u 200, e 100); channels 8..11
  decode to 200, 300, 400, 500 the same way; 5 zero padding bits.
- CRC `d4 1e ca b9` = 0xB9CA1ED4.

The full set of 7 vectors (gaps, link-loss flags, seq and t wrap-around, escapes, k = 15)
is in `chunk_vectors.h`; `tech/iot/tests/test_chunk_codec.py` shows how to load them.
Run them in the app's unit tests: the decoder must produce exactly the rows listed there.

---

## 9. From counts to physics

### 9.1 Units

Use the header's `accel_lsb_per_g` and `gyro_lsb_per_dps` (today 8192 and 65.536):

```
accel_g     = counts / 8192
accel_m_s2  = counts / 8192 * 9.80665
gyro_deg_s  = counts / 65.536
gyro_rad_s  = counts / 65.536 * pi / 180
```

Axes are the MPU6050's own axes on each pod. Mounting convention (KB-021, section 9.5):
the IMU's **+Y axis lies along the knee's flexion axis** (the pod's -X axis, across the
leg), the same on both pods; the GY-521 lies flat in the pod, so its Z axis is the pod's
outward axis. Check the arrow on the lid against the GY-521 silkscreen before the first
session. The app's angle code also works with other mountings (section 9.5).

### 9.2 Calibration

Order: decode, un-round (section 8.3), subtract the calibration, then convert to units.

```
corrected_accel[i] = counts_accel[i] - calib_offset[i]   (i = 0..2)
corrected_gyro[i]  = counts_gyro[i]  - gyro_bias[i]      (i = 0..2)
```

- Take the values from **each segment's own header**. `calib_version = 0` means apply
  nothing. A CAL_STILL changes only segments opened after it.
- Accel offset = `m - m * 8192 / |m|` (m = mean accel vector during CAL_STILL): it makes
  the still vector 1 g long along its measured direction; no axis is assumed vertical.
- For the live STREAM rows there is no header. The app must keep the last CAL record per
  pod (or take the values from that pod's newest segment header). No opcode returns the
  current calibration values; INFO gives only the version (section 15).

### 9.3 Row flags

| Bit | Name | Produced today by |
|---|---|---|
| 0x01 | link loss: no shank answer in time | thigh rows (STREAM and thigh log) |
| 0x02 | thigh IMU error | defined, **never produced** (the thigh skips the tick instead) |
| 0x04 | shank error | defined, **never produced** |
| 0x08 | log drop: rows before this one were dropped | thigh and shank logs |
| 0x10 | MARK standing zero | thigh rows only |
| 0x20 | MARK generic | thigh rows only |

### 9.4 Time

For a session, with an anchor `(unix_s, unix_ms, t_ms_anchor)` from TIME or from a
header (`time_unix_s`, `time_unix_ms`, `time_t_ms`):

```
unix_ms(row) = unix_s * 1000 + unix_ms + (row.t_ms - t_ms_anchor)
```

`t_ms` comes from the thigh's crystal (shank rows carry the thigh's t_ms), so one anchor
covers both pods. The clock drift over a long session is not measured yet.

### 9.5 Knee angle and the standing zero

The pod does not compute the knee zero; the app does. The reference is
`src/knee_rehab/knee_angle.py` (and `pod_tilt_*` / `pod_knee_*` in `pod_core.c`):

1. Per pod, find the axes (`estimate_knee_angle_auto`, method `known`): gravity
   direction u0 = mean accel vector over the standing window; flexion axis a = the IMU +Y
   axis (section 9.1) made perpendicular to u0. Planar signals: `az' = acc . u0`,
   `ax' = acc . (a x u0)`, `gy' = gyro . a`. The signs of a on each pod come from the data
   (flexion is large and mostly positive from the standing zero). With the IMU exactly as
   documented this is the plain `atan2(-ax, az)` / `gy` filter of `pod_tilt_*`, but it
   stays right when the pod sits tilted on the strap and it never wraps at +-180 deg.
2. Accel tilt = `atan2(-ax', az')` in degrees; complementary filter:
   `angle = 0.98 * (angle + gy'_deg_s * dt) + 0.02 * accel_tilt`; restart from the accel
   tilt after a gap longer than 0.1 s.
3. Raw flexion = thigh angle - shank angle (merged by seq).
4. Zero: find the first **thigh** row with flag `0x10`. Take the 2 s (100 seqs) from that
   row, require that the pod was still (low gyro), and use the **mean** of the raw flexion
   there as the zero. Python (`knee_angle.py`), the pods (`pod_knee_zero_*`) and the website
   all use the mean (KB-024, 2026-12-09); `firmware/knee_pod_s3/test/host/angle_vectors.h`
   checks Python against C. Flexion = raw flexion - zero.
5. Without a mark, `knee_angle.py` uses the first 2 s of the recording.

Tell the user to stand straight and still for at least 2 s after tapping "standing zero".

---

### 9.6 Form model (in the app)

No model runs on the pods. The app does the analysis on the synced logs (or on `STREAM`
rows), with the reference implementation in Python:

1. **Counts to SI** (9.1), calibration applied (9.2), thigh and shank merged by
   session + seq (each pod logs only its own 6 channels).
2. **Knee angle**: section 9.5. Validated on GAITEX with simulated pods:
   `docs/ANGLE_VALIDATION.md`.
3. **Features per repetition**: `knee_rehab.angle_features.rep_features` (14 angle
   features) followed by `knee_rehab.preprocess.extract_features` on the rep's 12 raw
   channels (50 Hz).
4. **Model**: ONNX, run with ONNX Runtime for Android. The model, its feature order,
   labels and cross-validated numbers are in `artifacts/phone_model/<name>/model_card.json`;
   `parity_vectors.json` there holds feature rows with the expected probabilities and one raw
   repetition with the expected angle and features. The app must reproduce both within the
   stated tolerances before showing any result.

## 10. First connection (both pods new)

Both pods arrive unprovisioned: both advertise, both LEDs blue.

1. **Scan** by service UUID. `KneePod-T....` is the thigh, `KneePod-S....` the shank.
   Ask the user to switch on one pod at a time if several kits are near.
2. **Connect and bond each pod** (section 2.3: the user types the passkey shown in the
   pod's USB serial log or by `provision.py show-passkey`). Request MTU 247, enable
   notifications on data and status.
3. **GETINFO on both.** Check role 1 on the T pod and role 2 on the S pod. Keep each
   pod's STA MAC. If INFO flag bit 0 (provisioned) is already set, this is a re-pair
   (step 3a).
   - 3a. Re-pair of a provisioned shank: it does not advertise while it logs. Thigh STOP,
     thigh SHANK_SYNC, then connect to the shank. (Or 3 quick power cycles of the shank.)
4. **Generate the keys** with a CSPRNG: `java.security.SecureRandom`, 16 bytes PMK and 16
   bytes LMK; regenerate if either is all zero. Never use `kotlin.random` or
   `java.util.Random`. The app does not need to keep the keys after step 6.
5. **Build the two blobs** (section 3.6), channel 1, thigh MAC and shank MAC from INFO.
6. **PROVISION the shank** (no STOP needed), wait for OK. Then on the thigh: **STOP**
   (if INFO bit 2 or status state 1), **PROVISION**, wait for OK. If the thigh fails after
   the shank succeeded, run the whole flow again with new keys (an unprovisioned shank
   stays in UNPROV and accepts a new PROVISION).
7. Optional now: **CAL_STILL on the shank** with it lying still on a table (its sampler
   runs while unprovisioned). Otherwise step 11 does it.
8. Disconnect. Tell the user to **power-cycle both pods** with the slide switch. The
   pairing applies only at the next power-on; GETINFO shows bit 3 (pending) and the shank
   blinks white until then.
9. After the power cycle the thigh starts recording by itself and the shank logs with it
   (shank BLE off, green LED). Reconnect to the thigh (bonded: no passkey). GETINFO: bit 0
   set, bit 3 clear. Status: state 1, and within a few seconds `link_loss` should stay
   far below `samples` (the shank answers). If not, the pairing did not take: repeat.
10. **TIME** on the thigh; store `(session counter, EVENT seq, time)`.
11. **Calibrate**, each pod lying still on a table:
    1. thigh **STOP**, thigh **CAL_STILL 5**: CAL + OK, or not_still (ask again);
    2. if the shank was not calibrated in step 7: thigh **SHANK_SYNC**, connect to the
       shank, optional **TIME**, **CAL_STILL 5**, disconnect from the shank;
    3. thigh **START**. The new segments carry the calibration and the anchor.
12. **Wear the pods.** With the wearer standing straight and still: thigh **MARK 1**
    (standing zero), MARK + OK. Keep standing for 2 s.

---

## 11. Regular sync

### 11.1 Thigh (any time, also while recording)

1. Connect, wait for the bond, MTU 247, enable notifications.
2. **TIME** (keep the anchor).
3. **LIST**. The open segment is not listed; to include the newest data, STOP first (and
   START afterwards), or sync again later.
4. For each SEG with `acked = 0`, oldest first:
   1. If a partial file for (counter, segment) is stored, `have = its length` (start over
      at 0 if `have > size`), else `have = 0`.
   2. **READ** (counter, segment, have). Append each SEGDATA whose offset equals the
      bytes held; any other offset means restart this READ from 0. Persist the partial file
      as you go, so a dropped link resumes by offset.
   3. On SEGEND: check `size == bytes held` and CRC-32 of all bytes == `crc32`. On a
      mismatch, delete the partial file and READ from 0.
   4. Parse the header (CRC) and every frame (length, chunk CRC, format), section 7 and 8.
   5. Store the file and the decoded rows durably, **then ACK** (counter, segment) and wait
      for OK.
5. Optional: **DELETE** acked segments the phone has stored, to free space at once.
6. Sync SEG records with `acked = 1` only if the phone lost its copy (READ still works).

If the transport CRC is right but a chunk fails to decode, the bytes on the pod are bad
and reading again will not help. The reference client stops and does not ACK such a
segment. The app should keep the raw file and the rows before the bad frame and show the
problem; whether to ACK it anyway (so rotation can reuse the space) is a product decision.

### 11.2 Shank

1. On the thigh: **STOP**, **SHANK_SYNC** (OK). Alternatively the thigh is off and 30 s
   have passed.
2. Scan for `KneePod-S....` (it appears within about a second), connect, bond, MTU.
3. **LIST / READ / ACK** exactly as for the thigh (optional TIME).
4. Disconnect from the shank, then thigh **START** (this would drop the shank link anyway).

### 11.3 Merge

Read both pods' segments of a session (match the 8-byte session in the headers). Build a
row per seq from `first_seq` to the last seq on either side; thigh channels from the
thigh log, shank channels from the shank log, missing values left empty (never zero, never
the previous value). Keep the flags of both. Exercise: from each thigh segment's header.

### 11.4 What to show the user

| Situation | Message |
|---|---|
| Thigh not found in a scan | "Switch the thigh pod on and bring it close." |
| Shank not found after SHANK_SYNC | "Stop recording and keep the shank pod close. If it still does not appear, switch the thigh pod off and wait 30 seconds." |
| Pairing failed / encryption failed | "Pairing failed. Check the 6-digit code. If the pod was paired with this phone before, remove it in Bluetooth settings and pair again." |
| No answer (timeout) | "The pod did not answer. Move closer and try again." |
| Link lost during READ | Resume silently; after 5 failed attempts: "Sync interrupted; it will resume next time." |
| SEGEND CRC mismatch twice | "The transfer was corrupted. Try again closer to the pod." |
| Chunk decode error | "Part of a recording on the pod is damaged. The readable part was saved." |
| status `overwritten` increased | "Some recordings were overwritten before they were synced. Sync more often." |
| many unsynced segments (for example `unsynced segments` x 32 KB above 75 % of `stored bytes + free bytes`) | "The pod's memory is nearly full of unsynced recordings. Sync now." (Rotation keeps `free bytes` near 64 KB once the log is full, so free space alone is not a warning.) |
| Battery below 3.5 V | "Pod battery low: replace the battery soon." |
| ERROR codes | section 5 |

---

## 12. Wi-Fi sync

> **TODO (Wi-Fi sync):** being implemented in `firmware/` at the time of writing; this
> section will be filled from `firmware/README.md` once it lands. It will also cover the
> opcode that sends the Wi-Fi credentials over BLE. While this document was written,
> `pod_core.h` gained draft definitions (opcodes 0x25 WIFI_SET, 0x26 WIFI_CLEAR, 0x27
> WIFI_SYNC, thigh only; status byte 47; INFO flags 0x10 and 0x20; GAP reason 2; control
> length 136). They are not documented here until the firmware is finished.

---

## 13. Live stream use

`STREAM` (section 3.4) gives the last about 20 s of merged rows from the thigh's RAM. It is
meant for a live view and quick checks; the flash log is the record of the session. Poll
it with the `END` resume point; rows older than the window come back as `aged_out` gaps.

---

## 14. Discrepancies found while writing this

Byte layouts: **no disagreement** between the C code and the Python reference. Checked:
every record payload (`pod_ble_put_*` against `parse_record`, `parse_info`, `parse_cal`),
the status v3 offsets (`pod_status_put` against `decode_status`), the segment header
(`pod_seg_header_put` against `_SEG_STRUCT` in `ble_share.py`), the pairing blob, the
command encodings, rounding, CRC and the chunk codec (`pod_chunk_*` against
`chunk_codec.py`, including the validation order).

Behaviour and documentation differences (line numbers as of 2026-12-08, before the
Wi-Fi sync changes to `firmware/README.md`):

1. **Empty RAM window value.** `firmware/README.md:167` says "oldest seq in the window
   (0xFFFFFFFF if empty)" and `tech/iot/tools/ble_share.py:462` maps 0xFFFFFFFF to `None`.
   `pod_hist_oldest` (`pod_core.c:403-407`) never returns 0xFFFFFFFF: an empty window has
   oldest == next. Only the shank sends 0xFFFFFFFF there (not applicable).
2. **Passkey wording.** `firmware/knee_pod_s3/src/pod_config.cpp:201` ("the thigh creates
   it at its first provisioned boot") and `tools/provision.py:119` ("the thigh's
   passkey") are stale: `ble_begin` (`ble_link.cpp`, `load_or_create_passkey`) creates a
   passkey on both pods at every boot, provisioned or not.
3. **"Every access needs an authenticated link"** (`firmware/README.md:432-434`). The
   status read and control write are authentication-gated. Per the declared properties,
   the data characteristic (`ble_link.cpp:251`, NOTIFY only) and the notification
   subscriptions are not (unverified: it depends on how NimBLE creates the CCCD); the pod
   in any case sends nothing until the link is authenticated. Same effect for the app.
4. **TIME reply.** `ble_share.py:1051-1072` (`_one_shot`, `cmd_time`) waits for OK and
   throws away the EVENT record that carries the anchor seq. The app needs it (3.5).
5. **MARK kind 2 naming:** `generic` in C (`POD_MARK_GENERIC`), `marker` in `ble_share.py`
   (`MARK_KINDS`). Same value 2.
6. **Row flags 0x02 and 0x04** are documented as produced ("thigh values are zero",
   `pod_core.h` POD_FLAG_*), but no code path sets them today (section 9.3).

---

## 15. Not defined or unclear in the code

- **No way to read the current calibration values** over BLE (INFO has the version only).
  Needed for the live STREAM and for a phone that reinstalls.
- **Passkey delivery needs USB.** A phone-only user cannot pair a new pod. A pod has no
  display; some other channel (printed label, QR code at manufacture) is not designed.
- **Bonds on the pod** cannot be removed (no opcode; `KPOD erase` keeps the NimBLE bond
  store). Behaviour when the NimBLE bond store is full is not set by this firmware.
  After `KPOD erase`, a pod that still has a bond no longer prints the new passkey on
  connect.
- **TIME on an unprovisioned thigh** anchors seq 0 (no sampler); meaningless, not refused.
- **Partial chunk write**: if a flash write writes only part of a frame (`log_store.cpp`,
  `write_chunk`), the served size skips it but later frames are appended after the
  partial bytes, so the served file can contain a bad frame in the middle until the next
  boot's scan cuts it there. The app should handle a chunk error mid-file (11.1). Not
  confirmed on hardware.
- **Silent refusals** (START, STOP, EXERCISE, STREAM busy, wrong lengths of 0x01..0x14, a
  full job queue): the app can only infer them from the status or a timeout.
- **Clock drift** between the thigh's crystal and real time is not measured.
- **Battery percentage**: only mV and two thresholds exist; no discharge curve.

---

## 16. Hardware verification checklist (needs a real pod and a phone)

- [ ] Android pairing: system passkey dialog against a DisplayOnly pod that sends a
      security request at connect; bond survives a pod power cycle; "forget and re-pair".
- [ ] Negotiated MTU with the pod's default preference; whole 80-byte status
      notifications at MTU >= 83.
- [ ] Whether subscribing to data/status notifications before bonding is refused
      (CCCD permissions, section 14 item 3).
- [ ] Data notifications longer than 20 bytes arrive (the data characteristic is created
      with an initial length of 20).
- [ ] PROVISION 48-byte write: single write at MTU >= 51 and the long-write path.
- [ ] READ throughput on a full 32 KB segment; resume by offset after a dropped link.
- [ ] Two links at once (thigh and shank) while ESP-NOW runs; second-central refusal.
- [ ] Advertising restart after a disconnect, on both pods.
- [ ] Shank: SHANK_SYNC end to end, time from thigh START to "radio idle" (rows the shank
      does not log), 30 s idle entry, 3-quick-boot setup mode with the real slide switch.
- [ ] Wi-Fi / BLE coexistence: the boot line `Wi-Fi power save:` must show it off.
- [ ] Flash stall counters (status 48..79) while recording and while syncing (KB-072).
- [ ] CAL_STILL thresholds on real pods on a table and in a hand (KB-074).
- [ ] MARK flags present in synced thigh segments; the knee zero from them.
- [ ] TIME anchors in headers after STOP/START; drift over a 1 h session.
- [ ] Power cut at the end of a session: torn tail handled, about 6 s lost.
- [ ] Log rate on a real capture (estimate: about 465 B/s per pod, about 32 min in the 896 KiB log partition)
      (KB-075).
- [ ] Battery mV against a multimeter; warning behaviour.
- [ ] Wi-Fi sync (section 12) (KB-073).
