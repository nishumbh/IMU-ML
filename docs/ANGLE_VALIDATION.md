# Knee-angle validation on GAITEX (KB-020, KB-021)

2026-12-09. Code: `src/knee_rehab/gaitex.py`, `src/knee_rehab/gaitex_validate.py`.
Outputs: `artifacts/gaitex_angle_validation/` (`per_trial.csv`, `summary.csv`,
`summary_trusted.csv`, `results.json`; not tracked in git). Rerun:

```bash
PYTHONPATH=src python -m knee_rehab.gaitex_validate --output-dir artifacts/gaitex_angle_validation
```

## What was tested

GAITEX has no raw accelerometer or gyro data, so **our pods are simulated** from the
marker clusters on the right thigh and shank IMU housings: orientation from the four
markers, acceleration from their centroid, then MPU6050 effects (10 Hz low-pass, 50 Hz,
noise, residual gyro bias after CAL_STILL, rounding to counts). The estimate is the
Python reference (`knee_angle.py`) that the app ports. Two references, both zeroed on the
same 2 s standing window:

* **optical**: knee flexion from anatomical markers (greater trochanter, femoral
  epicondyles, malleoli). Independent of every IMU.
* **opensim**: the dataset's OpenSim `knee_angle_r`, computed by the authors from the
  Xsens IMUs. A different model of the knee; not independent of the Xsens.

Conditions (estimator / how the IMU sits in the pod):

| Condition | Meaning |
|---|---|
| fixed / y_flexion | original fixed mode (`estimate_knee_angle`), IMU exactly as documented |
| known / y_flexion | gravity-referenced known axis (`estimate_knee_angle_auto`, default), IMU as documented |
| **known / y_strap** | the same with each pod turned up to 20 deg about the leg, tilted up to 10 deg, and 2.5 deg of build error. **The realistic case for the app.** |
| pca / flat_random | IMU flat in the pod at any of 8 turns or flips, plus strap error; axis from the dominant rotation in the trial |
| hinge / flat_random | the same, axis from the Seel hinge fit |

Samples count only where the simulation is valid (both marker clusters rigid within
2 cm) and, for the optical reference, where it has no marker glitch. **Trusted** trials:
at least 80% valid samples and the two references agreeing (correlation >= 0.9).
`neves/rgs` has no medial epicondyle marker and is skipped.

## Results (median over trials; error = estimate - reference, degrees)

Realistic case, **known / y_strap**:

| Exercise | Trials (trusted) | vs optical: RMSE median / 90th pct | vs OpenSim: RMSE median / 90th pct | Peak-flexion error per rep, median (optical) | Flexion range |
|---|---|---|---|---|---|
| Resisted gait simulation (rgs) | 17 (17) | 4.99 / 7.53 | 3.79 / 5.98 | 7.2 | about 110 deg |
| Treadmill walking (ng), trusted | 16 | 5.85 / 7.32 | 5.31 / 7.79 | 4.8 | about 65 deg |
| Treadmill walking (ng), all | 18 | 6.19 / 12.83 | 5.48 / 19.15 | 4.9 | |
| Walking, knee locked (gwo), all | 18 (8) | 6.32 / 11.38 | 4.20 / 6.28 | 10.1 | about 20-30 deg |

Correlation with the references: 0.98-1.00 for rgs and ng. For gwo it is low (median
0.45-0.7) because the knee barely moves; the RMSE is the useful number there, and
correlation-based "trust" excludes most gwo trials for the same reason.

All conditions, trusted trials, RMSE median vs optical (vs OpenSim):

| Exercise | fixed / y_flexion | known / y_flexion | known / y_strap | pca / flat_random | hinge / flat_random |
|---|---|---|---|---|---|
| rgs | 5.66 (3.39) | 5.07 (2.93) | 4.99 (3.79) | 5.25 (2.92) | 4.76 (3.37) |
| ng | 5.96 (4.82) | 5.27 (4.46) | 5.85 (5.31) | 5.70 (5.30) | 8.19 (8.83) |
| gwo | 6.19 (2.86) | 6.73 (2.70) | 7.32 (4.19) | 7.89 (3.01) | 9.27 (8.73) |

The 90th percentiles tell the methods apart: hinge reaches 12-20 deg on rgs and ng, pca
up to 10 deg on rgs; known stays at 5-8 deg.

## Conclusions

1. **The app should use the gravity-referenced known axis** (`method="known"`,
   documented mounting). About 5-6 deg RMSE against an independent optical reference
   for knee movements of 65-110 deg, and the same with realistic strap error. It never
   wraps at +-180 deg, which the original fixed mode can if the IMU sits with an axis
   along the leg.
2. **Mounting convention (KB-021):** IMU +Y along the knee's flexion axis (across the
   leg), the GY-521 flat in the pod; pods on the front of thigh and shin. If a pod's IMU
   ends up turned, set that pod's axis in the app (`known_axis` takes one axis per pod)
   rather than relying on pca or hinge: both were thrown off by thigh soft tissue and
   hip motion (`docs/TEAM_GUIDE.md` section 4 has a 10-second check).
3. **Calibrate the signs on a session where the knee bends**, and reuse them for
   sessions where it barely moves (knee locked, standing exercises): the sign rule needs
   real flexion. Validated here by taking each subject's walking calibration for the
   knee-locked trials.
4. **Gravity-gated filtering was tried and rejected**: lowering the accelerometer
   weight when |a| is not near 1 g made walking worse (8 -> 18 deg on one trial),
   because the gyro then drifts. The complementary filter stays at alpha 0.98.
5. About 3 deg of the optical bias is a fixed offset between the marker-based angle and
   the filter after zeroing (the anatomical axes are not the pod axes); a range-of-motion
   log should report change from the standing zero, as the app does.

## Limits

* **Simulated pods.** The thigh marker cluster sits on soft tissue (marker distances
  change by up to 3.5 cm), so the simulated thigh signals are noisier than a strapped pod
  would be; on the other hand the simulation has no strap slip and no sensor
  non-linearity. Real-pod numbers can be better or worse: KB-079 (goniometer or video
  check) and KB-043 are needed.
* Healthy adults, one GAITEX session each; no squat or seated knee extension in GAITEX.
* The optical reference is a simple two-vector angle in the sagittal plane of the
  femoral epicondyle axis, not a full joint coordinate system.
* Rejected samples: a few percent of the hip marker (R_FTC) in some trials; whole
  trials where the references disagree (austra/ng: the OpenSim result is broken there;
  marquise ng/gwo).
