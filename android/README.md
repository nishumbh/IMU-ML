# KneePod Android app (MVP)

Companion app for the two knee pods (thigh `KneePod-T....`, shank `KneePod-S....`). It scans,
pairs, sets up both pods, shows a live knee angle, syncs the flash logs over BLE, merges thigh
and shank by session + seq, and exports CSV.

Kotlin, Jetpack Compose (Material 3), coroutines + Flow, Gradle Kotlin DSL with a version catalog.
minSdk 29 (Android 10), compile/target SDK 35. Package id `com.kneepod.app` (rename it in
`app/build.gradle.kts` `namespace` / `applicationId` and in the Kotlin `package` lines).

Protocol source of truth: `firmware/README.md`, `firmware/knee_pod_s3/lib/pod_core/include/pod_core.h`
and the reference client `tech/iot/tools/ble_share.py` + `chunk_codec.py`.

## Build

Android Studio (Ladybug 2024.2 or newer):

1. Install Android Studio; in the SDK Manager install Android SDK Platform 35 and Build-Tools 35.
2. File > Open > select this `android/` folder. Let Gradle sync (it downloads the dependencies).
3. Run the `app` configuration on a phone with Android 10 or newer (BLE does not work in the emulator).

Command line (JDK 17+, `ANDROID_HOME` set, or a `local.properties` with `sdk.dir=...`):

```sh
cd android
./gradlew :protocol:test            # pure JVM protocol tests
./gradlew :app:assembleDebug        # app/build/outputs/apk/debug/app-debug.apk
adb install -r app/build/outputs/apk/debug/app-debug.apk
```

The Gradle wrapper (8.11.1, matching AGP 8.7.3) is committed. If `gradle/wrapper/gradle-wrapper.jar`
is ever missing, run `gradle wrapper --gradle-version 8.11.1` once in this folder (or just open the
project in Android Studio).

## Modules

| module | what |
|---|---|
| `:protocol` | pure Kotlin/JVM, no Android imports. Constants and command builders for every opcode (`Commands`, `Provisioning`), record parsers and the notification reassembler (`Records.kt`), status v3/v2 (`PodStatus`), codec v2 chunk decoder + encoder (`ChunkCodec`), `.kpl` segment parser, `SegmentReader` (READ with resume), live gap assembly (`assembleStream`, port of `ble_share.assemble`), counts to SI, calibration (`corrected = raw - value`), tilt/knee angle, and the thigh/shank merge by session + seq with gap marking (`SessionMerger`, `SessionCsv`). Wi-Fi sync (`WifiSync.kt`): WIFI_SET/CLEAR/SYNC builders, WIFI record, status byte 47, INFO flags 0x10/0x20, GAP reason 2, key derivation, request HMAC, response opening (AES-256-GCM), URLs, DATA answers, and `WifiSession` (counters, LIST, READ with resume and retry, ACK, done) over a `WifiTransport` interface. |
| `:protocol` tests | JUnit 5. Fixtures in `protocol/src/test/resources/vectors/` are copied from the repo by `protocol/tools/gen_fixtures.py`: `chunk_vectors.h` (verbatim, C encoder output), the `V_*` vectors of `test_pod_core.c`, status bytes from `test_ble_share.py`, `wsync_vectors.json` (verbatim copy of `tech/iot/tests/wsync_vectors.json`, from `gen_wsync_vectors.py`; the C host test checks the same bytes), and two segment files with the rows `ble_share.parse_segment_file` decodes from them. Rerun the script if the firmware vectors change. |
| `:app` | Android. `ble/GattConnection` (coroutine wrapper over BluetoothGatt: connect with retry, bond with the system passkey dialog, MTU 247, CCCD, serialized operations with timeouts, both API-33 and legacy callbacks), `ble/PodClient` (one request at a time, drains stale records, every opcode), `ble/PodRepository` (scan filtered by the service UUID, role from the name, one client per role, reconnect), `sync/` (log sync, the shank-sync routine, Wi-Fi sync: `WifiSync.kt` + `PodHttp.kt`), `data/` (Keystore-encrypted provisioning keys, per-pod BLE passkeys, Wi-Fi sync key, prefs, segment files + `index.json`), `ui/` (screens). Manual DI in `KneePodApp.kt`. |

## Screens and protocol flows

| screen | flow |
|---|---|
| Pods | scan (service UUID filter), connect + pair, status (state, battery, session, unsynced segments, log space); status by notification when MTU >= 83, else polled by read. **Forget paired phone** sends CLEAR_BONDS to the pod and clears the remembered address — also remove the Android Bluetooth bond (Settings > Connected devices > pod > Forget), or the pod and phone disagree about pairing and the next connection fails. |
| Setup | GETINFO both (if the thigh is already provisioned: STOP + SHANK_SYNC first) -> new PMK/LMK from `SecureRandom` -> PROVISION shank (no STOP) -> STOP + PROVISION thigh -> power-cycle both -> TIME on the thigh -> CAL_STILL thigh (STOP, CAL, START) -> CAL_STILL shank (thigh STOP + SHANK_SYNC, connect shank, CAL, disconnect, thigh START) -> done. The CAL steps also have **Read stored cal** (GETCAL, opcode 0x28) to show the calibration in force without a fresh measurement; a pod with none answers `not_calibrated` (error 16). |
| Live | thigh only. STREAM is a pull: STREAM(next) -> records until END -> next = END.next, every 250 ms, starting at the status `window_next`. START / STOP / EXERCISE (no answer record: confirmed through the status). MARK standing zero: the next 50 rows' mean flexion becomes the zero |
| Live data | Today shows a **Live now** card whenever the thigh pod is connected (knee angle, thigh and shin tilt, last 10 s); **All live data** (also Me > technical links) adds both pods' calibrated accel (g) and gyro (deg/s), |accel|, shin-link loss over the last 5 s, and pod health (battery, sensor, recording, session, unsaved recordings, log space, firmware). Same STREAM pull as Live; it never starts or stops recording by itself (Start button when the thigh is stopped). Set zero = mean of the next 50 rows, app-side only (no MARK). |
| Recalibrate | Me > **Recalibrate pods** (also linked from Live data): CAL_STILL again for both pods or one, without PROVISION. Thigh: STOP, CAL, START (PodOps.calibrate). Shin: used directly if already connected or advertising (thigh off), else thigh STOP + SHANK_SYNC (PodOps.withShank), thigh resumes. A passing result is stored on the pod and in the app prefs; a rejection says why (moved, gravity, too few samples). |
| Sync | thigh: LIST -> READ each unacked segment (resume from `.kpl.part`, restart at 0 on a bad offset/CRC) -> SEGEND size + CRC -> decode every chunk -> save -> ACK. Shank: the same through the shank-sync routine. Wi-Fi card: see "Wi-Fi sync" below. Firmware update card: pick a `.bin` (SAF) and send it to the thigh or the shank over BLE (`PodClient.otaUpdate`: OTA_BEGIN with the SHA-256, 128-byte OTA_WRITE chunks with progress, OTA_END, cancel via OTA_ABORT quiet; the pod reboots into the new slot, link drop after END is success) |
| Sessions | merged sessions (duration, rows, thigh-only / shank-only rows, gaps, markers, exercises, start time from the TIME anchor); CSV export via the share sheet (SI units, calibrated per segment header) |

Provisioning keys: kept only while a PROVISION run is in progress (AES-GCM, key in the Android
Keystore), so a failed thigh write can be retried with the same keys; deleted once both pods
answered OK. Never logged or displayed.

## Wi-Fi sync (thigh)

Spec: firmware/README.md "Wi-Fi sync"; reference client `ble_share.py wifi-set` / `wifi-sync`.
The shank always syncs over BLE.

1. **Save Wi-Fi** (Sync screen, Wi-Fi card): SSID + password. The app makes a new 32-byte sync key
   with `SecureRandom`, sends WIFI_SET (STOP first if the thigh records, START after), and on OK stores
   the key AES-GCM encrypted with its own Android Keystore key (`WifiKeyStore`, prefs `kp_wifi`, bound
   to the thigh's BLE address; separate from the provisioning `SecretStore`, which is wiped after
   setup). The SSID is kept for display; the password is never stored or logged, the WIFI_SET bytes
   are wiped after the write, and the key copies are wiped after use. "Erase" sends WIFI_CLEAR and
   forgets the key. Replacing the network makes a new key.
2. **Sync thigh over Wi-Fi**: the phone must be on the same Wi-Fi. WIFI_SYNC over BLE, then WIFI
   records (stopping, connecting, serving) until serving with IP, port and sync id. If the IP is
   0.0.0.0 or does not answer, `NsdManager` looks for `KneePod-T...._kneepod._tcp`. HTTP goes out on
   the phone's Wi-Fi `Network` (also when Android prefers cellular because the Wi-Fi has no internet),
   one connection per request (`Connection: close`), counter from 1, every attempt a new counter.
   GET /v1/info (role check), GET /v1/segments, then for each unacked segment GET ...?offset=&len=
   in 16 KB pieces, resuming from the same `.kpl.part` as the BLE sync, retrying a network error or a
   cut body up to 5 times in a row; then the same verify-and-save as BLE (`SyncEngine.verifyAndSave`:
   header CRC, every chunk CRC, role), ACK, and finally POST /v1/done. The pod restarts recording by
   itself if it was recording.
3. **Failure**: the app sends a BLE STOP (ends the sync without resuming), waits for the status Wi-Fi
   state to return to idle, and STARTs the thigh again if it was recording. Errors show the pod's
   WIFI result in words (connect failed = wrong password / out of range / 5 GHz only, etc.).
4. Afterwards sync the shank over BLE ("Sync shank only"): it opened BLE when the sync began.

**Cleartext HTTP.** A network security config matches host names only, never IP ranges, and the
pod's address comes from DHCP, so cleartext cannot be scoped to "the pod" in XML. The config permits
cleartext in `base-config` (lint `InsecureBaseConfiguration` suppressed on purpose), and the app scopes
it in code: `PodHttpTransport` accepts only IPv4 literals in 10/8, 172.16/12, 192.168/16 or 169.254/16.
The app makes no other HTTP requests. Confidentiality and integrity come from the app layer: every
answer is AES-256-GCM sealed with a key derived from the sync key (nonce bound to the sync id, AAD
bound to the request) and every request carries an HMAC-SHA256 with a strictly increasing counter, so
a LAN observer sees only sizes and cannot read, replay, ack or end the sync.

**Permissions**: INTERNET and ACCESS_NETWORK_STATE (normal, no prompt). NEARBY_WIFI_DEVICES is not
needed: it covers Wi-Fi Aware / P2P / hotspot APIs, not NsdManager, at targetSdk 35.

## TODO

- Wi-Fi sync has no background / foreground-service mode: keep the app open (as for BLE sync).
- ESP-NOW channel is fixed at 1 (`SetupViewModel.CHANNEL`, ble_share's default); no picker yet.
- No DELETE UI (acked segments are rotated by the pod itself).
- Live view uses the last calibration the app saw (CAL result or a synced header) and the
  `pod_core` tilt convention; mounting axes are unverified.
- No background sync / foreground service: keep the app open while syncing.
- No instrumented (on-device) tests; only `:protocol` has unit tests.

## Test on real hardware

1. Pairing: the passkey dialog appears on connect, on Android 10, 12 and 14; whether the pod drops
   the unauthenticated link while the user is still typing; whether our `createBond()` races the
   pod's own security request; a wrong passkey gives a clear error. Bench flow: read the passkey
   once over USB-C and write it on the pod's paper label; the app can remember it per pod
   (Keystore-encrypted `PasskeyStore`, masked with Show/Hide on the Pods screen, saved in Setup)
   so re-pairing needs no USB — but the user still types it into the Android dialog (no injection).
2. MTU: the negotiated value (expect 247); status notifications whole (>= 83); PROVISION (48 B) in
   one write; the long-write fallback if MTU < 51.
3. Setup end to end: GETINFO roles and Wi-Fi MACs, PROVISION both, power-cycle, `pending reboot`
   cleared, TIME, CAL_STILL pass and `not_still` rejection (pod in hand), SHANK_SYNC then the shank
   advertising within ~1.5 s, the thigh STARTed again afterwards.
4. Live: STREAM pull rate vs 50 Hz, silent STREAM refusals while the data task is busy (the
   retry path), link-loss rows, MARK while streaming (no FrameException after it), the knee angle
   sign and zero on a real leg.
5. Sync: throughput, resume after walking out of range mid-READ, CRC checks, ACK only after save,
   shank sync while the thigh was recording (thigh restarted), two pods connected at once.
6. Reconnect after a pod power-cycle; status 133 retries; Bluetooth toggled off/on.
7. Android 10-11: scan with Location off (the app shows a hint), fine-location permission flow.
8. Wi-Fi sync (thigh; none of it has run against a board):
   - WIFI_SET of 131 B (32-char SSID, 64-hex PSK) in one write at MTU 247 and the long-write path at
     a low MTU; refusal while recording handled (STOP, START); wrong password -> `connect_failed`
     shown; WIFI_CLEAR.
   - WIFI records arrive in order after WIFI_SYNC (stopping, connecting, serving) with the right IP;
     the time to serving.
   - HTTP from Android `HttpURLConnection` is accepted by esp_http_server: request header size within
     the IDF default header buffer (no override in `wifi_sync.cpp`), `Content-Length: 0` POSTs,
     chunked answers decrypt, no 401 from a reused counter.
   - Throughput of 16 KB pieces; resume after the phone leaves the Wi-Fi mid-segment (next sync starts
     at the `.part` offset); a forced cut body is retried.
   - Phone on a Wi-Fi without internet while cellular is on (requests must still use the Wi-Fi);
     guest / client-isolated networks give a clear "cannot reach" error.
   - mDNS fallback (`NsdManager`) on Android 10, 13 and 14+ (`hostAddresses` path).
   - After done: status Wi-Fi byte back to idle with result ok, recording resumed (new segment, same
     session) if it was recording; after a failure: BLE STOP ends the sync and the app's START works.
   - BLE disconnect during the sync (the sync must continue; the app reconnects for the end check).
   - Shank sync over BLE right after a Wi-Fi sync; the GAP reason 2 (wifi_sync) in a merged session.
