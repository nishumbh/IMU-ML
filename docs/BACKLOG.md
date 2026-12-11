# Backlog

Tickets for the knee-rehab project. Status: **Done**, **Partial**, **Todo**, **Blocked**, **In progress**.
Size: **S** under 1 day, **M** 1–3 days, **L** about a week, **XL** several weeks or more. Sprint numbers are in `docs/SPRINT_PLAN.md`.
Tickets KB-001 to KB-013 record work completed on 2026-11-22/23 so the history is traceable.

## Completed (2026-11-22/23)

| ID | Title | Area | Status | Notes |
|---|---|---|---|---|
| KB-001 | Python 3.12 venv with TensorFlow 2.21, emlearn, cryptography; baseline 66 tests pass | Env | Done | `.venv/` (gitignored) |
| KB-002 | Edge benchmark, extension (two-IMU), LOSO: RF/ET/CNN, int8 | ML | Partial | Extension only, see KB-016. Best deployable RF (32 trees) is 58 KB flash, 65% accuracy, 26% false-accept. None met the selection rule. `artifacts/edge_extension/` |
| KB-003 | Encrypted `.kbx` SD log format: spec, Python reader/writer, CLI, fixtures, review page | Data | Done | `docs/SD_LOG_FORMAT.md`, `src/knee_rehab/secure_log.py`, `tests/fixtures/kbx/`. 106+ tests pass. **Superseded 2026-12-08:** no SD card since CAD rev 7; pods log to flash and sync over BLE (`docs/APP_PROTOCOL.md`). Kept as a reference format |
| KB-004 | Journey website (React/Vite/TS): in-browser decrypt, dashboard, sessions, import, settings | Web | Done | 33 tests, typecheck, build pass. Not yet tested in a real browser (KB-027) |
| KB-005 | S3 pod firmware scaffold (PlatformIO, partitions, pins, pod_core, provisioning tool) | Firmware | Partial | Shank env builds. Thigh env not built (KB-014). Inference is a stub |
| KB-006 | Circuit schematics for thigh and shank pods (KiCad 9), ERC clean, PDFs exported | HW | Done | `tech/electronics_s3/`. Design issues open (KB-035) |
| KB-007 | Materials list (BOM) and hardware guide | HW | Done | `tech/BOM_S3.csv`, `docs/HARDWARE.md`. Verify-before-ordering list open (KB-036) |
| KB-008 | Parametric CAD for pods, lids, curved magnetic plates; STEP/STL/3MF export; print notes | CAD | Done | `tech/cad/`. Dimensions are placeholders (KB-037) |
| KB-009 | Knee angle estimator in Python (complementary filter, standing-zero, angular speed) + tests | ML/Angle | Done | `src/knee_rehab/knee_angle.py`, `tests/test_knee_angle.py`. Checked on simulated rigid-body motion only |
| KB-010 | Web angle fix: accelerometer tilt `atan2(-ax, az)`, signed flexion zeroed on standing period | Web | Done | Matches Python convention. Needs real-data check (KB-020) |
| KB-011 | C tilt filter, gap reset and flexion zeroing in pod_core + host tests (84 checks) | Firmware | Done | `firmware/knee_pod_s3/lib/pod_core/`. Not yet wired into the thigh loop (KB-023) |
| KB-012 | Dependency split: cryptography in core requirements, emlearn in `edge` extra | Env | Done | `requirements.txt`, `pyproject.toml` |
| KB-013 | Project plan written | Docs | Done | `plan.md` (original 8-phase plan) |

## Completed or dropped (2026-12-09)

Machine-learning and documentation pass. Decision the same day: **no model runs on the
pods**; the phone app computes the knee angle and runs the form model on synced data.
Tickets that only served on-device inference or the retired `.kbx` log are dropped.

| ID | Title | Status | Notes |
|---|---|---|---|
| KB-014 | Thigh firmware env builds; sizes recorded | Done | Both envs build. Sizes in `firmware/README.md` ("Memory"), not a separate BUILD_SIZES.md. Thigh headroom about 91.5 KiB in the 1.5 MiB OTA slot |
| KB-016 | Edge benchmark for squat and gait | Done | `artifacts/edge_squat/`, `artifacts/edge_gait/`; table in TRAINING_RESULTS. No small model qualified; moot now that models run on the phone |
| KB-018 | GAITEX download | Done (changed) | Only the needed files (7.0 GB) taken out of the 17.7 GB zip by HTTP range requests (entries are stored); see `docs/DATASETS.md`. No whole-zip checksum, since the zip is not downloaded whole |
| KB-019 | GAITEX reference and label mapping | Done | `docs/DATASETS.md` (exercise table, quirks); `src/knee_rehab/gaitex.py`. No squat or knee extension in GAITEX |
| KB-020 | Angle validation against GAITEX | Done | `docs/ANGLE_VALIDATION.md`; `knee_rehab.gaitex_validate`. Simulated pods, optical and OpenSim references |
| KB-021 | Mounting convention | Done (doc) | IMU +Y along the flexion axis, pods on the front of thigh and shin: `docs/TEAM_GUIDE.md` section 4, `docs/APP_PROTOCOL.md` 9.1/9.5. Physical check on the built pods: KB-078 |
| KB-022 | ANGLE record in `.kbx` | Dropped | `.kbx` retired; the phone computes the angle from the raw log |
| KB-023 | Angle filter in the thigh loop, ANGLE records | Dropped | Same reason. `pod_tilt_*` / `pod_knee_zero_*` stay in pod_core, tested against Python |
| KB-024 | One zeroing rule | Done | Mean of the standing window in Python, C and the website |
| KB-025 | Shared Python/C angle vectors | Done | `firmware/knee_pod_s3/test/host/gen_angle_vectors.py` -> `angle_vectors.h`, checked in the host test (813 checks pass) |
| KB-026 | Website reads ANGLE records | Dropped | No ANGLE record |
| KB-029 | Angle features | Done | `src/knee_rehab/angle_features.py` + tests. Port to the app: KB-077 |
| KB-030 | LOSO classifiers on GAITEX | Done | `knee_rehab.gaitex_train`, `artifacts/gaitex_form/`; TRAINING_RESULTS |
| KB-031 | Compare with KneE-PAD | Done | TRAINING_RESULTS ("GAITEX vs KneE-PAD") |
| KB-032 | Quantize and export | Done (changed) | Phone export instead of int8 C: `knee_rehab.phone_export` -> `artifacts/phone_model/rgs_form/` (ONNX, model card, parity vectors). Tracked in git |
| KB-033 | Firmware inference and parity | Dropped | Replaced by KB-077 (app) |
| KB-040 | Docs pass | Done | README overview, `docs/TEAM_GUIDE.md` (new), APP_PROTOCOL 9.5/9.6, firmware README, HARDWARE, DATASETS, TRAINING_RESULTS, plan status. Stale checkout path removed |
| KB-060 | Board-side features and inference | Dropped | Replaced by KB-077 |
| - | Mounting-independent knee angle | Done | `estimate_knee_angle_auto`: gravity-referenced axes; methods `known` (default, per-pod axes allowed), `pca`, `hinge` |
| - | On-pod inference code removed | Done | `src/infer.*`, `src/model/` and the thigh loop's window feed deleted; both envs build |

### New (2026-12-09)

| ID | Title | Size | Priority | Depends on | Acceptance criteria |
|---|---|---|---|---|---|
| KB-077 | App analysis: port `estimate_knee_angle_auto` (known axis), `angle_features.rep_features` and `preprocess.extract_features` to Kotlin; run `artifacts/phone_model/rgs_form/model.onnx` with ONNX Runtime | L | High | KB-071 | The app reproduces `parity_vectors.json` (feature rows within 1e-4, the raw rep within the stated angle and feature tolerances); results shown only for the exercise the model was trained on |
| KB-078 | Check the IMU direction on both built pods (TEAM_GUIDE section 4) and photograph them | XS | High | Boards | gy is the dominant axis when tipping each pod about the strap direction, or the per-pod axis is recorded for the app |
| KB-079 | First real-pod angle check: a few knee bends against a goniometer or video, through the app's or Python's angle code | S | High | KB-078 | Peak flexion error per rep recorded; compared with the GAITEX simulation numbers in ANGLE_VALIDATION |
| KB-080 | Form models for our exercises (squat, knee extension) on our own recordings, with the same pipeline (angle + IMU features, LOSO, ONNX export) | L | High | KB-043 | LOSO table and model card; the GAITEX model is not used for these exercises |

## Open

### Angle validation and data

| ID | Title | Size | Priority | Depends on | Acceptance criteria |
|---|---|---|---|---|---|
| KB-015 | Confirm `firmware/knee_pod_s3` state after the stopped firmware agent (review partial work, remove stale build output) | S | Medium | - | Written note of what is done and what is stubbed; `.pio/` stays gitignored |
| KB-017 | Find out what created the untracked `tmp/` folder at the repo root; remove or gitignore it | XS | Low | - | Folder explained or removed |

### Firmware and format integration

| ID | Title | Size | Priority | Depends on | Acceptance criteria |
|---|---|---|---|---|---|
| KB-027 | Browser test of the website: import fixtures, check each page, take screenshots | M | Medium | - | Pages load without console errors; screenshots saved |

### Models

| ID | Title | Size | Priority | Depends on | Acceptance criteria |
|---|---|---|---|---|---|
| KB-034 | Decide whether to keep the KneE-PAD models in the project or mark them as research only | S | Low | KB-031 | Decision recorded in README |

### Hardware, mechanical and docs

| ID | Title | Size | Priority | Depends on | Acceptance criteria |
|---|---|---|---|---|---|
| KB-035 | Fix circuit issues: 4 Schottky diodes not 2 (battery and USB paths); recheck brownout (about 3.7 V under load); check TP4056 charge current (PROG resistor); update BOM | M | High | - | ERC clean; BOM and HARDWARE.md updated; power path reviewed |
| KB-036 | Verify-before-ordering list: LOLIN 5V and LDO behaviour, GY-521 pull-ups and 3.3 V, microSD 3.3 V compatibility, protected 503035 cell size, TP4056 pad labels | S | High | - | Each item checked against a datasheet or a bench test; results recorded |
| KB-037 | Calipers measurements for all VERIFY values in `tech/cad/common.py`; set plate chord and width; test pod fit on the curved plate | M | High | Hardware on hand | No VERIFY placeholders left; fit check passes |
| KB-038 | Run the CAD skill's DFM and interference checks (needs the cad server) | S | Medium | - | Check output saved |
| KB-039 | Legacy cleanup: move the C3 enclosure and KiCad files out of the main path; decide on `core.229531` (217 MB core dump) and the `.ki11.bak` files | S | Low | User approval | Only after you confirm each deletion |
| KB-041 | Hardware-in-loop checklist: latency, parity, link loss, power loss mid-write, ~~full SD card~~ full flash log (SD items superseded 2026-12-08: no SD card since CAD rev 7; see the checklist in `docs/APP_PROTOCOL.md` section 16), battery life | L | High | Boards (KB-046) | Results recorded in `firmware/knee_pod_s3/README.md` |
| KB-042 | Ethics and data protection: university ethics approval and participant consent before any human data collection | M | Blocker | - | Approval reference on file. Needed before KB-043 |
| KB-043 | Record our own labelled sessions with a reference angle (video with markers, or a goniometer later) | L | High | KB-041, KB-042 | Reference data stored, with consent. Used for validation and training |
| KB-044 | Repo hygiene: permission-only changes (about 1,680 files show as modified; `git config core.fileMode false`); decide how to commit this work | S | Medium | Your decision | Clean `git status`; commits agreed with you |
| KB-045 | Security review: key stored unencrypted in NVS, option to enable ESP32 flash encryption, passphrase policy | M | Medium | - | Written findings; decision on flash encryption |
| KB-046 | Order boards and parts from BOM_S3 (after KB-036) | S | High | KB-036 | Parts received |

### Product readiness (added 2026-11-25)

Work needed to go from research prototype to a product. Size **XL** means several weeks or more, often with outside help. Start with KB-047: it decides how much of the rest applies.

#### Intended use and regulation

| ID | Title | Size | Priority | Depends on | Acceptance criteria |
|---|---|---|---|---|---|
| KB-047 | Decide the intended use: activity and range-of-motion log (wellness) or exercise-form feedback for rehab patients (likely a medical device) | S | Blocker | - | Written intended-use statement; decision on launching as a tracker first |
| KB-048 | Regulatory classification for the chosen use (EU MDR software rules, FDA device class or wellness exemption), with expert advice | M | High | KB-047 | Classification and route recorded, with the reasoning and sources |
| KB-049 | If medical: quality management system (ISO 13485), software lifecycle (IEC 62304), risk management file (ISO 14971) | XL | High | KB-048 | QMS in place; risk file and software plan started |

#### Clinical evidence and data

| ID | Title | Size | Priority | Depends on | Acceptance criteria |
|---|---|---|---|---|---|
| KB-050 | Labelled dataset with our own sensors and placement, from many participants (extends KB-043) | XL | High | KB-042, KB-046 | Dataset with consent, documented protocol, enough subjects for leave-one-subject-out testing |
| KB-051 | Validate the knee angle on real legs against a reference (motion capture or clinical goniometer) | L | High | KB-050 | Error per exercise reported; acceptance limit agreed with a clinician |
| KB-052 | Retrain and re-evaluate the form models on our own data; set a false-accept target with a clinician | L | High | KB-050 | Model meets the agreed accuracy and false-accept targets on unseen subjects, or the form feature stays out of the product |
| KB-053 | Pilot study with physiotherapists and patients (usability, adherence, usefulness) | XL | Medium | KB-051, ethics | Study report |

#### Hardware

| ID | Title | Size | Priority | Depends on | Acceptance criteria |
|---|---|---|---|---|---|
| KB-054 | Custom PCB replacing the dev boards and hand wiring (C3 module, IMU, flash, power; the SD option is superseded 2026-12-08: the pods log to internal flash) | L | High | KB-047 | Board passes ERC and DRC; assembled boards pass bring-up tests |
| KB-055 | Sealed battery with on-board charging and protection; certified cell (IEC 62133, UN 38.3); consider pogo-pin or wireless charging | L | High | KB-054 | No user-removable bare LiPo; charge and protection tested |
| KB-056 | Measure battery life; add sleep and power management | M | Medium | KB-054 | Measured hours per charge against a target |
| KB-057 | Sweat and water resistance (IP54 or better), drop tests, enclosure redesigned for injection moulding | L | Medium | KB-054 | Test results; mould-ready CAD |
| KB-058 | Skin-contact materials and washable straps (ISO 10993 where needed) | M | Medium | KB-057 | Material choices documented with supplier data |
| KB-059 | Certification testing: electrical safety (IEC 60601-1 if medical), EMC, radio (CE/RED, FCC) | XL | High | KB-054, KB-048 | Test reports from an accredited lab |

#### Firmware and security

| ID | Title | Size | Priority | Depends on | Acceptance criteria |
|---|---|---|---|---|---|
| KB-061 | Secure boot and flash encryption; keys no longer readable from flash (extends KB-045) | M | High | - | Enabled and tested on a sacrificial board first (irreversible) |
| KB-062 | Signed over-the-air firmware updates | M | Medium | KB-061 | Update tested, including rollback on failure |
| KB-072 | Hardware check of the flash-stall counters (status v3 bytes 48..79) on real pods: record them while recording, while syncing and across a segment rotation | S | High | Boards | Values recorded in `firmware/README.md`; decision whether LittleFS breaks the 50 Hz timing (tick lateness vs sync/fs times, `pair_late`) |
| KB-073 | Wi-Fi sync hardware test (credentials over BLE, transfer, fallback to BLE) once the firmware lands | M | High | Wi-Fi sync firmware, Boards | Sync of a full log over Wi-Fi works on both pods; throughput and BLE/ESP-NOW coexistence recorded; `docs/APP_PROTOCOL.md` section 12 filled |
| KB-074 | CAL_STILL thresholds on real pods: gyro std 33, accel std 82 counts, gravity 0.85..1.15 g | S | Medium | Boards | Pass on a table and reject in a hand on every pod; thresholds kept or changed with the measured noise recorded |
| KB-075 | Re-measure log compression on a real pod capture (estimate: about 465 B/s per pod, about 32 min in the 896 KiB log partition) | S | Medium | Boards | Bytes per second and minutes per pod measured on a real session with `chunk_codec.py`; `firmware/README.md` updated |
| KB-076 | BLE OTA hardware validation: send a full image to each pod role from the phone (Sync screen firmware card), verify SHA-256 end, boot into the new slot, forced-rollback (image that never calls mark-valid) returns to the old slot, OTA while thigh recording refused, shank OTA inside its BLE window, cancel/abort mid-write leaves the old firmware running. Also transfer time for a full 1.4 MB image over BLE | M | High | Boards, BLE OTA firmware | Both roles updated over BLE on hardware; rollback demonstrated; timings recorded in `firmware/README.md` |

#### User experience and privacy

| ID | Title | Size | Priority | Depends on | Acceptance criteria |
|---|---|---|---|---|---|
| KB-063 | **In progress / superseded 2026-12-08:** Bluetooth sync to a phone app ~~instead of removing the microSD card~~ (there is no SD card). The pod side is implemented (flash log, LIST/READ/ACK over BLE; contract in `docs/APP_PROTOCOL.md`); the app is KB-071 | L | Medium | KB-047 | Sessions sync without opening the device |
| KB-071 | Android app MVP (Kotlin, Jetpack Compose): scan, bond with passkey, first-connection setup of both pods (GETINFO, PROVISION, CAL_STILL, TIME, MARK), sync with resume and CRC checks, ACK, merge by session + seq, status screen | L | High | - | Follows `docs/APP_PROTOCOL.md`; decoder passes the `chunk_vectors.h` test vectors; full setup and sync done on real pods |
| KB-064 | Passphrase or key recovery plan, so a lost passphrase does not mean lost data | M | High | - | Recovery method designed and documented with its security trade-offs |
| KB-065 | Clinician view: patients share progress with their physio, with consent and access control | L | Medium | KB-063 | Sharing works end to end; consent recorded |
| KB-066 | Usability testing with older users | M | Medium | KB-063 | Findings and fixes recorded |
| KB-067 | Privacy compliance (GDPR, and HIPAA for the US) once any data leaves the device | M | High | KB-063 or KB-065 | Data protection impact assessment and privacy policy |

#### Business and manufacturing

| ID | Title | Size | Priority | Depends on | Acceptance criteria |
|---|---|---|---|---|---|
| KB-068 | Production cost at volume, supplier list, second sources for key parts | M | Medium | KB-054 | Costed BOM at 100 and 1,000 units |
| KB-069 | Assembly and test jigs, per-unit calibration and end-of-line test | L | Medium | KB-054 | Every unit tested before shipping |
| KB-070 | User manual, labelling, warranty and support process | M | Low | KB-048 | Documents ready for the chosen market |

## Legacy (C3 design)

Not in active development. Listed so nothing is lost.

- KiCad board `tech/designs/board.kicad_pcb`: 22 footprints, no tracks, R2 shorted (both pins on net LED), U4 footprint mismatch (SOT-23-5 vs SOT-89), strapping pins IO8/IO9 used for SD.
- The MicroPython `tech/iot/` protocol is the reference for ESP-NOW. Its SD storage is unencrypted.
