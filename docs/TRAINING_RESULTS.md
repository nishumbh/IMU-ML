# Stored KneE-PAD reference models

## Scope

Completed offline RF baseline training, leave-one-subject-out (LOSO) evaluation,
final all-input fitting, persistence, and successful reload/prediction checks.
**No firmware or embedded integration was performed; the on-device study below is a record only (models now run on the phone, 2026-12-09).** These are
research reference models, not clinically validated models or a deployable
single-IMU brace solution.

Input: the local numeric release in `data/raw/dataset`, verified against
[Zenodo 12112951](https://doi.org/10.5281/zenodo.12112951) and
[the dataset paper](https://doi.org/10.1038/s41597-025-04963-4).
Separate models preserve each exercise's original two error types. All models
use **all eight fixed IMU placements / 48 channels**, converted to SI units.
No sEMG, subject attributes or label metadata are input features.

## Saved files

Paths relative to the project root:

| Exercise | Saved final model | Size (bytes) |
|---|---|---:|
| Seated leg extension | `artifacts/knee_pad_extension_rf_v1/final.joblib` | 522,474 |
| Squat | `artifacts/knee_pad_squat_rf_v1/final.joblib` | 584,570 |
| Gait | `artifacts/knee_pad_gait_rf_v1/final.joblib` | 532,170 |

Keep the **entire directory**, not just `final.joblib`: inference also needs
saved preprocessing, feature settings and class/channel mappings. Each directory
includes `metadata.json`, `feature_names.json`, `feature_config.json`,
`cv_results.json` and the input manifest snapshot. Metadata includes package
versions, the original manifest path/hash and selected source file SHA-256s.
Only load trusted joblib artifacts using compatible package versions.

The local backup bundle is `artifacts/knee_pad_models_v1.zip`; it contains all
three model directories plus this report. `artifacts/knee_pad_models_v1.sha256`
records the archive checksum. Both are gitignored, as are the model directories
and generated manifests: **back them up separately** if preserving the models
outside this checkout. Raw source data is not included in the archive.

## Evaluation results

Default preprocessing: 148.14814814814815 Hz input → 50 Hz polyphase resampling,
causal fourth-order 10 Hz low-pass, full two-second windows with 50% overlap,
and 14 features/channel (672 total). RF: 64 trees, maximum depth 6, minimum leaf
size 2, balanced class weights, seed 42. No parameter search was performed.

| Exercise | Participants / LOSO folds | Manifest trials | Trials yielding windows | Windows | Raw pooled accuracy | Raw false acceptance |
|---|---:|---:|---:|---:|---:|---:|
| Seated leg extension | 29 | 914 | 914 | 1,899 | 75.83% | 142 / 1,266 = 11.22% |
| Squat | 31 | 1,075 | 1,073 | 2,562 | 56.36% | 447 / 1,335 = 33.48% |
| Gait | 28 | 95 | 95 | 1,156 | 58.74% | 141 / 830 = 16.99% |

False acceptance is an actual incorrect-form window predicted `Correct Form`,
divided by all actual incorrect-form windows. Accuracy is pooled **window-level**
accuracy, not independent-patient accuracy. Missing participant activities are
expected in this release; no missing classes or trials were fabricated.

### Illustrative 0.9 threshold — not a usable validated setting

The stored conservative policy rejects a winning `Correct Form` prediction
whose correct-class probability is below 0.9. It never promotes another class.

| Exercise | Conservative false acceptance | Correct-form recall | Conservative accuracy (rejections count as wrong) |
|---|---:|---:|---:|
| Seated leg extension | 0 / 1,266 = 0.00% | **0.00%** | 51.18% |
| Squat | 0 / 1,335 = 0.00% | **0.00%** | 27.01% |
| Gait | 2 / 830 = 0.24% | 17.79% | 42.30% |

**Zero false acceptance here does not establish useful or safe performance:**
the extension and squat models accept no correct-form windows at this
threshold. The threshold was retained as the scaffold's illustrative,
prespecified setting, not tuned on held-out subjects. Choosing a useful operating
point needs inner subject-disjoint validation plus a separate outer/prospective
evaluation. Unknown movement can still be falsely accepted. Squat/gait raw
performance is modest and needs further research, not deployment.

## Data exclusions

The 2,086 source trials contain two empty IMU arrays, explicitly excluded from
the gait manifest using `--skip-empty`:

- `Subject_18/6/Trial_1/imu.npy` — `[48, 0]`;
- `Subject_27/6/Trial_1/imu.npy` — `[48, 0]`.

The squat manifest retains two short trials that preprocessing warns about and
skips because they cannot produce a two-second window:

- `Subject_10/0/Trial_1/imu.npy` — 222 samples, 1.4985 seconds;
- `Subject_18/0/Trial_6/imu.npy` — 222 samples, 1.4985 seconds.

Their IDs appear in `metadata.json` under `skipped_recording_ids`; each recording
also has its output window count. Raw files were not changed.

## Verification and reuse

All three saved pipelines were reloaded and produced valid class probabilities
for all their usable windows: 1,899 extension, 2,562 squat and 1,156 gait. This is
**persistence verification, not new evaluation**: final artifacts are fitted on
all available subjects. The LOSO results come from independently fitted folds.

```bash
# From the project root, with the package installed or PYTHONPATH=src:
PYTHONPATH=src python -m unittest discover -s tests -v

PYTHONPATH=src python -m knee_rehab.predict \
  --model-dir artifacts/knee_pad_extension_rf_v1 \
  --manifest data/interim/knee_pad_extension_all_imus.json \
  --output artifacts/new_extension_predictions.json
```

The predictor reuses saved DSP/features and refuses incompatible ordered channel
names, inconsistent feature mappings and output overwrites. Input labels are
required by the current manifest schema but are not model inputs. Exercise type
is assumed known, not inferred. `README.md` documents manifest generation and
retraining, including explicit fixed sensor selection for future reduced-sensor
experiments. Embedded adaptation remains deferred.

# On-device model study (KB-002, KB-016): record only

Two-IMU (thigh + shank) KneE-PAD windows, window-level LOSO, raw argmax. Candidates
sized for the ESP32 (emlearn random forests, int8 CNNs). Full tables:
`artifacts/edge_{extension,squat,gait}/comparison.md`.

| Exercise | RF reference acc / false accept | Best small model (macro-F1) | Qualified? |
|---|---|---|---|
| Seated leg extension | 66.4% / 20.0% | rf_t32_d8, 58 KB: 65.1%, FA 26.2% | no |
| Squat | 47.4% / 35.7% | rf_t32_d8, 80 KB: 47.6%, FA 44.9% | no |
| Gait | 54.9% / 22.3% | rf_t32_d8, 59 KB: 53.8%, FA 23.5% | no |

No small model kept the reference's macro-F1 within 2 points without a worse false-accept
rate. Since 2026-12-09 the models run in the phone app, so model size no longer limits
the choice; the low KneE-PAD accuracy (different sensors and placement from our pods)
still does.

# GAITEX form models with simulated pods (KB-030, KB-031)

2026-12-09. Code: `src/knee_rehab/gaitex_train.py`; outputs `artifacts/gaitex_form/`
(`comparison.md`, `results.json`, `features.npz`). Rerun:
`PYTHONPATH=src python -m knee_rehab.gaitex_train --output-dir artifacts/gaitex_form`.

Our two pods are simulated from GAITEX marker clusters with realistic strap error
(`docs/ANGLE_VALIDATION.md`), the knee angle comes from the app's method, and each
repetition (rgs) or 2 s window (gait) is one sample. Leave-one-subject-out; model
settings fixed in advance (the baseline RF and SVM); no threshold tuning.

**Features:** `angle` = 14 features of the knee angle and segment tilts
(`angle_features.py`, independent of the IMU mounting); `imu` = the 168 MCU-portable
features of the 12 raw channels (`preprocess.extract_features`); `both` = 182.

### Resisted gait simulation, 4 classes (678 reps, 17 subjects)

| Features / model | Accuracy | Macro-F1 | Incorrect reps called correct | Correct recall | Worst subject |
|---|---|---|---|---|---|
| angle / RF | 71.8% | 0.724 | 10.7% | 59.9% | 47.5% |
| angle / SVM | 71.7% | 0.722 | 12.1% | 65.1% | 48.9% |
| imu / RF | 76.8% | 0.770 | 5.9% | 71.5% | 45.0% |
| imu / SVM | 79.8% | 0.800 | 4.3% | 80.2% | 57.5% |
| both / RF | 76.0% | 0.762 | 7.9% | 69.2% | 57.5% |
| **both / SVM** | **80.5%** | **0.807** | **4.9%** | **79.7%** | 55.0% |

both / SVM per-class recall: correct 79.7%, flexion 69.4%, abduction 91.8%, stork 81.3%.
Most confusion is flexion vs stork (both lift the leg high). This model is exported for the
phone: `artifacts/phone_model/rgs_form/` (ONNX, 402 KB, `model_card.json`,
`parity_vectors.json`; ONNX Runtime matches scikit-learn within 5e-7).

### Gait: normal vs knee locked by an orthosis (3,582 windows, 18 subjects)

| Features / model | Accuracy | Locked windows called normal | Normal recall | Worst subject |
|---|---|---|---|---|
| angle / RF | 95.9% | 6.5% | 98.2% | 58.5% |
| angle / SVM | 96.0% | 6.7% | 98.6% | 58.5% |
| imu / RF | 95.6% | 2.8% | 94.0% | 61.7% |
| both / RF | 95.7% | 6.6% | 98.0% | 59.5% |

A sanity check more than a product feature: a locked knee is an easy, large change.

### GAITEX vs KneE-PAD (KB-031)

| | KneE-PAD two-IMU (window LOSO) | GAITEX simulated pods (rep LOSO) |
|---|---|---|
| Best accuracy | 47-66% (squat, gait, extension) | 80.5% (rgs, 4 classes) |
| Incorrect called correct | 20-36% | 4.9% |
| Sensors | KneE-PAD's IMUs on rectus femoris and tibialis anterior | our pod position, MPU6050 model |
| Unit | 2 s windows | whole repetitions |

Not a like-for-like comparison: different exercises and error types, whole reps instead
of fixed windows, and simulated sensors. What carries over: (1) classify **whole
repetitions** with **angle + IMU features**, not fixed windows of raw IMU features;
(2) sensors placed and modelled like ours matter. For squat and knee extension we need
our own labelled recordings (KB-043, KB-080); GAITEX has neither exercise.

**Limits:** simulated pods; healthy adults imitating foot-drop errors, not patients;
one session per subject; the worst subject is near 50-60% in every task, so per-person
calibration or more data is needed before feedback to a user.
