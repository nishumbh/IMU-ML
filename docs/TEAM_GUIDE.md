# Team guide: building, wearing and recording with the knee pods

Current as of 2026-12-09 (CAD rev 8.1, ESP32-C3-Zero pods, phone app). The old
SD-card / cabled-sensor guide is `TWO_STRAP_TEAM_GUIDE.md` (history only).

Research prototype. It is not a medical device and gives no clinical advice. Follow the
treating clinician's limits for range, load and exercise; nothing here replaces them.

## 1. The system in one paragraph

Two identical pods, one on the thigh and one on the shank, each with an ESP32-C3-Zero,
a GY-521 (MPU6050) IMU, a swappable LiPo and a slide switch. The thigh pod sets the
50 Hz clock and talks to the shank over ESP-NOW. Each pod logs its own six channels
(accel and gyro) to its flash. The phone app pairs and calibrates the pods, syncs the
logs over Bluetooth (the thigh also over Wi-Fi), merges them, computes the knee angle
and runs the form model. **No model runs on the pods.** Firmware updates go over
Bluetooth (A/B slots with rollback) or USB.

## 2. Build a pod

1. **Parts:** `tech/BOM_S3.csv`; wiring and power in `docs/HARDWARE.md`.
2. **Print:** `tech/cad/revisions/rev8.1/out/print/` (one 3MF per job) and the
   `PRINT_NOTES.md` next to it. Both pods use the same body and lid. Rev 8.1 moved the
   USB-C opening 3 mm toward the wall centre; nothing else changed from rev 8.
3. **Assemble:** the IMU lies flat on the floor of the pod under the ESP (hot glue or
   foam tape), the ESP on its corner ledge with USB-C at the -X wall, the battery beside
   them, the switch at the top of the +X wall. **Mind the IMU direction (section 4).**
4. **Flash:** `cd firmware/knee_pod_s3 && pio run -e thigh -t upload` (or `-e shank`).
   Board-specific build flags, if a board needs them, go in that board's own copy of
   the config, not in the repository.
5. **Host tests** (no hardware): `sh firmware/knee_pod_s3/test/host/run.sh`.

## 3. Pair and calibrate (first connection)

The app does this; the command-line reference client is
`tech/iot/tools/ble_share.py` (`firmware/README.md`, "Build and test"):

1. `provision --thigh ADDR --shank ADDR`: pairs the two pods (ESP-NOW keys and channel).
2. `calibrate --address ADDR`: with the pod lying still on a table (gyro bias, accel
   offset). Do each pod.
3. `time --address ADDR`: sets the session clock.

## 4. IMU direction and wearing (KB-021)

**Convention:** the IMU's **+Y axis lies along the knee's flexion axis**, across the leg
(the pod's X axis, the direction the strap runs). The GY-521 lies flat, so its Z axis
points out of the leg. Both pods the same way. Pods sit on the **front** of the thigh
(about a hand above the kneecap) and the front of the shin (below the tibial tuberosity),
strap snug but not tight.

Check each pod before the first session (10 seconds):

1. Stream live data (app live view, or `ble_share.py pull`).
2. Hold the pod with its strap direction horizontal and tip it forward and back, like a
   leg bending at the knee.
3. The **gy** (gyro Y) channel must change the most. If gx changes the most, the IMU
   is turned 90 deg in that pod: either re-seat it, or set that pod's axis in the app to
   X (`known_axis=((0,1,0),(1,0,0))` for a shank turned this way). Signs do not matter;
   the app works them out from the data.

Why it matters: the knee-angle code takes the axis from this convention and the
direction of gravity while standing. On GAITEX with simulated pods this gave about 3.3
to 5 deg median error against the references, also with the pod 20 deg turned or 10 deg
tilted on the strap (`docs/ANGLE_VALIDATION.md`). The form model's IMU features also
assume this direction.

## 5. A recording session

1. Switch both pods on (thigh first). The thigh starts recording on power-on.
2. **Stand straight and still for 2 s** and tap "standing zero" (MARK kind 1). The knee
   angle is zeroed on the mean of that window, and each pod's gravity direction comes
   from it.
3. Do the exercise. One exercise per segment; changing the exercise starts a new one.
4. Switch off, or let the app stop the session. Sync later: the pods keep about 33 min
   each in flash (estimate; to be measured, KB-075). The app acknowledges a segment
   only after it has checked it.

## 6. What the app computes

Steps and the Python reference for each: `docs/APP_PROTOCOL.md` sections 9.5 (knee
angle) and 9.6 (form model). The model file, its features, labels and test vectors are
in `artifacts/phone_model/<name>/`. The app must match the parity vectors before it
shows any result.

## 7. Before anyone else wears it

- Ethics approval and consent before recording other people (KB-042).
- The form model is trained on healthy adults imitating errors in a gait exercise, with
  simulated pods (GAITEX). Our own exercises (squat, knee extension) need our own
  labelled recordings (KB-043, KB-050) before any form feedback is shown.
- Treat every output as a research estimate. A probability is not clinical certainty.

## 8. Handoff checklist

- [ ] Pod printed from rev 8.1; USB-C reachable through the opening.
- [ ] IMU direction checked on both pods (section 4); photo of each pod open.
- [ ] Host tests pass; both firmware envs build.
- [ ] Pods paired and calibrated; a 1-minute test session synced and checked.
- [ ] Standing zero done at the start of every session.
- [ ] No outputs described as medical clearance.
