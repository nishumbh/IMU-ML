# Knee pods: work plan (step by step)

Status as of 2026-12-08. Branch `knee-s3-pipeline`. **Nothing is committed yet**: every change below is in the working tree.
Nothing has run on a real pod or phone; every hardware item is listed in step 9.

## Decisions (fixed)
- Each pod = ESP32-C3-Zero + GY-521 IMU + PKCELL LP552035 (350 mAh) + slide switch. No SD card, no button.
- Thigh = master (ML runs only here); shank = slave over ESP-NOW.
- Each pod stores its OWN 6 channels in its own flash (raw counts, lightly rounded: accel -3 bits, gyro -1 bit); the phone merges by session + seq.
- BLE OTA with rollback: two 1.5 MiB app slots (ota_0/ota_1) + otadata; the log shrinks to 896 KiB (about 32 min per pod). The phone sends a .bin over BLE (SHA-256 checked, no signing in v1); a bad image rolls back in the bootloader. The thigh refuses OTA while recording.
- The phone pairs, calibrates and syncs both pods over BLE; the shank's BLE is off while recording.
- Wi-Fi sync on the thigh only; credentials sent over the encrypted BLE link; recording and Wi-Fi never run at the same time.
- App: Android, Kotlin + Jetpack Compose, minSdk 29, in `android/`.

## Step 1. CAD rev7: DONE
- Compact stacked pod (ESP over IMU, switch in front, battery beside), no internal supports, no SD/button/door.
- Frozen in `tech/cad/revisions/rev7/`. BOM and `docs/HARDWARE.md` list the LP552035.
- Open: the strap plates still report overhangs that need supports (their fins cover it, as in rev6); decide whether to redesign.

## Step 2. BLE data sharing, SD removed: DONE
- `firmware/knee_pod_s3`: SD code and button removed; NimBLE GATT service with LE Secure Connections, bonding, passkey (DisplayOnly), one central at a time.

## Step 3. Phase 1: compression and flash log: DONE
- Codec v2 in `lib/pod_core` (2nd-order predictor, Rice coding, rounding shifts, CRC32), C and Python identical bytes.
- No-OTA partition table, size gate (`scripts/size_gate.py`), `src/log_store.*` (32 KB segments, ack by rename, torn-tail truncation).
- Monotonic session counter, auto-start recording at boot, BLE LIST / READ / ACK / DELETE / TIME.

## Step 4. Phase 2: setup and calibration: DONE
- Thigh: GETINFO, PROVISION (pairing blob), CAL_STILL (still-pose calibration, stored as metadata), MARK (standing zero), flash-stall counters in status.
- Shank: same BLE service; BLE on when unprovisioned, after 3 quick power cycles, on SHANK_SYNC / ENTER_SYNC, or after 30 s idle; off while recording.

## Step 5. Phase 4: Wi-Fi sync on the thigh: DONE
- WIFI_SET / WIFI_CLEAR / WIFI_SYNC over BLE; HTTP on port 8080, mDNS `_kneepod._tcp`; AES-256-GCM responses and HMAC-signed requests.
- Biggest risk: heap on the C3 with BLE + Wi-Fi + HTTP + mDNS at once (no PSRAM).

## Step 6. Firmware fix pass: DONE
- Every command gets exactly one final reply; new errors 14-17; GETCAL (0x28), CLEAR_BONDS (0x29); window rule (empty when oldest == next); subscriptions need an authenticated link; TIME while recording starts a new segment; bad frames resync as gaps; on-device HMAC via mbedTLS.
- Verified: host C tests 810 checks, 0 failures; Python 201 tests OK; `pio run -e thigh -e shank` succeeds (thigh headroom about 224 KiB, shank about 321 KiB).

## Step 7. Android app: PARTLY DONE (was interrupted)
- Done and verified before the interruption: MVP (Pods, Setup, Live, Sync, Sessions screens, BLE wrapper, Keystore-encrypted keys) and Wi-Fi sync client; 65 protocol tests passed; debug APK built.
- **Interrupted mid-edit** while adopting the Step 6 firmware changes. Current state: `./gradlew :protocol:test` FAILS to compile: `android/protocol/src/test/kotlin/com/kneepod/protocol/RecordsTest.kt:223` still uses `GENERIC` (renamed to `MARKER`). Some Step 6 items may be half-done in `:protocol`.
- To finish:
  1. Fix the compile error and review what the interrupted agent changed in `android/protocol` (Commands.kt, Merge.kt, PodProtocol.kt, Units.kt, test fixtures).
  2. `:protocol`: new opcodes GETCAL / CLEAR_BONDS, error codes 14-17, CAL status 5, window rule, marker naming, reserved flags 0x02/0x04, bad-frame resync as gaps, a reply matcher that pairs each write with its final record; port vectors from `tech/iot/tests/test_protocol_fixes.py`.
  3. `:app`: use real replies for START/STOP/EXERCISE (keep a timeout), clear message per error code, "Read calibration", "Forget paired phone" (with instructions to also remove the Android bond), subscribe only after bonding, apply a session's TIME anchor to all its segments.
  4. Update `android/README.md`.
  5. Verify: `source ~/.local/opt/android-env.sh && cd android && ./gradlew --no-build-cache :protocol:test --rerun-tasks :app:assembleDebug :app:lintDebug`.

## Step 8. Protocol doc: PARTLY DONE (was interrupted)
- `docs/APP_PROTOCOL.md` exists (written from the code before Wi-Fi and Step 6) and was being updated when stopped; it may be partly edited.
- To finish:
  1. Replace the Wi-Fi TODO with the full Wi-Fi section from the "Wi-Fi sync" section of `firmware/README.md` (opcodes 0x25-0x27, record 0x0F, status byte 47, INFO flags 0x10/0x20, GAP reason 2, HTTP endpoints, crypto, worked example from `tech/iot/tests/wsync_vectors.json`).
  2. Add the Step 6 rules (reply table, errors 14-17, GETCAL, CLEAR_BONDS, window rule, marker, reserved flags, TIME while recording, authenticated subscriptions, bad-frame resync, control max 136 B); the shank's not_supported list includes 0x25-0x27.
  3. Re-check every byte layout against `pod_core.h`; update the Discrepancies section and the hardware checklist.
  4. `docs/BACKLOG.md`: update KB-071..075 and add a Wi-Fi sync hardware-validation ticket.

## Step 9. Final check, then hardware
1. Run a checker over firmware, docs and app together (all tests, both firmware builds, app build, doc vs code).
2. Commit on `knee-s3-pipeline` once you approve.
3. On hardware, in order:
   - Flash both pods together (the ESP-NOW protocol version changed).
   - Boot log: `Wi-Fi power save:` line and heap prints.
   - BLE pairing from the phone, MTU >= 83, passkey entry.
   - Setup flow: GETINFO both, PROVISION both, power-cycle, TIME, CAL_STILL each (check thresholds), MARK standing.
   - Recording for 10+ min: flash-stall counters (late ticks, pair misses, longest write); compare 5 s vs 1 s flush.
   - Sync over BLE, then Wi-Fi sync (heap floors, router join with BLE connected, HTTP headers from Android, resume after a drop).
   - Shank BLE: 3-power-cycle trigger, LED codes, SHANK_SYNC, 30 s idle rule.
   - Re-measure compression and storage time on a real capture.
   - Battery life with the 350 mAh cell.

## Known limits to carry
- Passkey is readable only over USB (`KPOD show-passkey`): label each pod at bench setup with its passkey; the app may also remember it per pod (Keystore-encrypted, masked on the Pods screen) so re-pairing needs no USB. The user still types it into the Android dialog.
- More than 16 pending replies drops a command (logged); CLEAR_BONDS is lost if the pod reboots first.
- Android allows cleartext HTTP app-wide; the app only connects to private/link-local IPv4, and payloads are encrypted.
- A power cut can lose about 6 s of log (5 s flush).
- `plan.md`, `docs/SD_LOG_FORMAT.md`, `docs/TWO_STRAP_TEAM_GUIDE.md` and `tech/iot/app/` are marked as legacy/superseded.
