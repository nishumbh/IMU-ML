# Knee rehabilitation: two-pod knee brace, phone app and models

Two wearable pods (thigh and shank) record knee movement; a phone app collects the
data, computes the knee angle and runs the form model. Research prototype: not a
clinical model or a safety-certified device.

**Documentation site:** `site/` (user guide, design story and tech docs).
**Want to help?** See [Contributing](#contributing).

## How it fits together (2026-12-09)

```text
 thigh pod (ESP32-C3-Zero + MPU6050) ── ESP-NOW 50 Hz ── shank pod (same hardware)
   │  logs its own 6 channels to flash              │  logs its own 6 channels to flash
   └──────── BLE (and Wi-Fi for the thigh) ─────────┘
                         │ sync, setup, calibration, firmware updates (BLE OTA)
                     Android app (android/)
                         │ merge by session + seq, counts -> SI, calibration
                         │ knee angle (knee_angle.py port), features, ONNX form model
                     results for the user (and later the clinician)
```

| Part | Where | Status |
|---|---|---|
| Pod firmware (C++, PlatformIO) | `firmware/knee_pod_s3/` (old name; the boards are ESP32-C3-Zero) | builds; hardware tests open (`firmware/README.md`) |
| App contract (BLE, log format, analysis steps) | `docs/APP_PROTOCOL.md` | written from the code |
| Android app (Kotlin, Compose) | `android/` | MVP in progress (KB-071) |
| Enclosure CAD (build123d) | `tech/cad/`, frozen revisions in `tech/cad/revisions/` | rev 8.1 |
| Schematics, BOM, hardware guide | `tech/electronics_s3/`, `tech/BOM_S3.csv`, `docs/HARDWARE.md` | |
| Knee angle (Python reference) | `src/knee_rehab/knee_angle.py` | validated on GAITEX with simulated pods (`docs/ANGLE_VALIDATION.md`) |
| Form models | `src/knee_rehab/gaitex_train.py`, `docs/TRAINING_RESULTS.md` | GAITEX: 80% (4 classes, LOSO); KneE-PAD: 55-66% |
| Phone model export (ONNX) | `src/knee_rehab/phone_export.py`, `artifacts/phone_model/` | with parity vectors for the app |
| Journey website (browser only) | `web/` | reads the older `.kbx` files; not updated for the phone path |
| Backlog | `docs/BACKLOG.md` | |

**No model runs on the pods** (decided 2026-12-09): the pods only record and the app
does the analysis. The on-device study (int8 TFLite, emlearn) is kept in
`artifacts/edge_*` and `docs/TRAINING_RESULTS.md` as a record.

## Data and models

* **KneE-PAD** (`data/raw/dataset`, 2,086 trials, 31 participants): the original
  training data. 48 channels at 148.148 Hz, squat, seated leg extension and gait with
  two documented errors each. The two-IMU models (thigh + shank) reach 55-66% accuracy
  leave-one-subject-out; the sensors and their placement differ from our pods.
* **GAITEX** (Zenodo 15729056, 19 adults, markers + IMUs): used to validate the knee
  angle and to train form models, with our pods simulated from the thigh and shank
  marker clusters (`src/knee_rehab/gaitex.py`). See `docs/DATASETS.md`.

```bash
# Knee angle validation and form models on GAITEX (needs the extracted dataset)
PYTHONPATH=src python -m knee_rehab.gaitex_validate --output-dir artifacts/gaitex_angle_validation
PYTHONPATH=src python -m knee_rehab.gaitex_train --output-dir artifacts/gaitex_form
PYTHONPATH=src python -m knee_rehab.phone_export --features artifacts/gaitex_form/features.npz \
    --output-dir artifacts/phone_model/rgs_form        # needs: pip install -e '.[phone]'
```

## Legacy

* `tech/iot/`: the earlier MicroPython two-board design (ESP-NOW protocol reference).
* `firmware/two_imu_logger/`: single-board, two-IMU SD logger sketch.
* `src/knee_rehab/interface.py`: local review page for SD CSV recordings.
* `docs/SD_LOG_FORMAT.md` (`.kbx`): the encrypted SD format, retired with the SD card.

The KneE-PAD training reference follows.

## Directory layout

```text
.
├── README.md
├── pyproject.toml
├── requirements.txt
├── configs/
│   ├── manifest.example.json               # Numeric KneE-PAD NPY mapping template
│   ├── manifest.csv.example.json           # Supplementary CSV mapping template
│   └── resource_measurements.example.json  # Null/unverified: intentionally fails gate
├── src/knee_rehab/
│   ├── __init__.py
│   ├── data_loader.py                      # Explicit, SI-unit IMU-only NPY/CSV ingestion
│   ├── preprocess.py                       # Resampling, causal DSP, windows, cheap features
│   ├── baseline.py                         # Bounded RF and scaled RBF SVM; LOSO
│   ├── models.py                           # Compact temporal CNN; fold-local channel scaling
│   ├── evaluate.py                         # Fixed confusion matrices + false acceptance
│   ├── export.py                           # Training-calibrated full-int8 TFLite export
│   ├── check_resources.py                  # Fail-closed measured-resource gate
│   ├── train.py                            # CLI + artifacts/provenance
│   ├── knee_angle.py                       # Knee flexion from two IMUs (fixed and gravity-referenced modes)
│   ├── angle_features.py                   # Per-rep features from the knee angle
│   ├── gaitex.py                           # GAITEX loader, pod simulator, optical reference
│   ├── gaitex_validate.py                  # Angle validation on GAITEX (KB-020)
│   ├── gaitex_train.py                     # LOSO form classifiers on GAITEX (KB-030)
│   ├── phone_export.py                     # ONNX export + parity vectors for the app
│   ├── benchmark_edge.py                   # On-device model study (record only)
│   └── secure_log.py                       # Retired .kbx SD format (reference)
├── scripts/create_demo_data.py             # SYNTHETIC mixed-format smoke test only
├── tests/
│   ├── test_data_loader.py
│   ├── test_preprocess.py
│   ├── test_evaluation.py
│   ├── test_resources.py
│   └── test_export.py                      # Skipped without TensorFlow
├── docs/DATASETS.md                        # Mapping, alignment, labels, integration rules
├── firmware/knee_pod_s3/                    # Pod firmware (README: design, partitions, tests)
├── android/                                # Phone app (Kotlin)
├── web/                                    # Journey website (browser only)
├── tech/cad/                               # Enclosure CAD and frozen revisions
├── data/
│   ├── raw/                               # External, untracked, immutable sources
│   ├── interim/                           # Verified conversions/alignment
│   └── processed/                         # Optional cached windows/features
├── artifacts/                             # One new/empty directory per training run
└── notebooks/                             # Optional exploratory analysis
```

## Install and run

Python 3.10–3.13; Python 3.11/3.12 is a practical choice for TensorFlow wheel
availability on supported platforms.

```bash
python -m venv .venv
source .venv/bin/activate
python -m pip install -r requirements.txt
python -m pip install -e .

# No dataset credentials required: SYNTHETIC pipeline smoke test only
python scripts/create_demo_data.py
python -m knee_rehab.train \
  --manifest data/demo_manifest.json --output-dir artifacts/demo_rf \
  --model rf --correct-threshold 0.9

python -m knee_rehab.train \
  --manifest data/demo_manifest.json --output-dir artifacts/demo_svm \
  --model svm --correct-threshold 0.9

# Tests work with the standard library, without pytest
PYTHONPATH=src python -m unittest discover -s tests -v
# Or: pip install -e '.[dev]' && pytest
```

Synthetic results test plumbing, **not** rehabilitation accuracy. The demo has
four fake participants and three deliberately separable simulated classes. Use
a distinct empty output directory for every run to prevent stale model/report
mixups. Recent scikit-learn versions may warn that SVC's probability API is
being deprecated; this baseline currently uses that API.

For real data, copy a manifest template, replace all placeholders from the
actual release and follow [docs/DATASETS.md](docs/DATASETS.md). Then:

```bash
python -m knee_rehab.train \
  --manifest configs/my_verified_knee_pad.json \
  --output-dir artifacts/knee_pad_rf_v1 --model rf \
  --target-rate-hz 50 --cutoff-hz 10 --filter-order 4 \
  --window-seconds 2 --overlap 0.5 --correct-threshold 0.9
```

`0.9` is an **illustrative prespecified threshold**, not a validated safety
setting. Estimate a clinically acceptable operating point using inner,
subject-disjoint validation and a separate outer/prospective evaluation. Do not
tune a threshold on the held-out participant.

## Train and store models from the local release

The completed reference run and saved artifact paths are documented in
[docs/TRAINING_RESULTS.md](docs/TRAINING_RESULTS.md), including the low recall
at the illustrative 0.9 threshold and the source exclusions.

Run from the project root. No TensorFlow, firmware, quantization, or target
hardware is required for the random forest models. Pick new manifest/output
paths if these already exist; the commands intentionally refuse overwrites.

```bash
# Build exercise-specific manifests; checks shapes, units and source SHA-256.
for exercise in extension squat gait; do
  python -m knee_rehab.knee_pad \
    --dataset-dir data/raw/dataset --exercise "$exercise" --skip-empty \
    --output "data/interim/knee_pad_${exercise}_all_imus.json"
done

# LOSO evaluation, followed by a final fit on all available subjects.
for exercise in extension squat gait; do
  python -m knee_rehab.train \
    --manifest "data/interim/knee_pad_${exercise}_all_imus.json" \
    --output-dir "artifacts/knee_pad_${exercise}_rf_v1" \
    --model rf --correct-threshold 0.9
done
```

`--skip-empty` only permits explicit exclusion of fewer-than-two-sample trials;
NaN/Inf, unknown class folders and invalid channel layouts still fail. Excluded
paths, shapes, reasons and hashes are retained in the manifest. The two empty
files are `Subject_18/6/Trial_1/imu.npy` and `Subject_27/6/Trial_1/imu.npy`.
Raw files are never modified. All eight fixed anatomical sensor placements are
used by default. For a single fixed right rectus femoris IMU, build a **new**
manifest with `--sensor-ids 1`; this is not automatically the injured leg.

Each output directory stores:

- `final.joblib`: final RF pipeline, fitted on all included subjects;
- `cv_results.json`: held-out-subject and pooled raw/conservative results;
- `metadata.json`: ordered channels, labels, preprocessing, window/subject
  counts, skipped recordings, source hashes and Python/package versions;
- `feature_config.json`, `feature_names.json`: exact feature mapping;
- `input_manifest.json`: original mapping/provenance snapshot. Its relative
  paths are anchored to the original `manifest_path` in metadata, not to the
  snapshot's new directory; use the original manifest for replay.

`artifacts/` and `data/interim/` are gitignored: keep a separate backup of model
artifacts and manifests. Joblib files must only be loaded from trusted sources,
using compatible package versions (recorded in metadata).

### Reload for offline predictions

```bash
python -m knee_rehab.predict \
  --model-dir artifacts/knee_pad_extension_rf_v1 \
  --manifest data/interim/knee_pad_extension_all_imus.json \
  --output artifacts/extension_predictions.json
```

This reuses saved preprocessing and checks channel compatibility. Predictions
on the training manifest are a persistence/plumbing check, **not** a new test
score; use `cv_results.json` for LOSO results. The exercise must already be known:
these are three form models, not an automatic exercise recognizer. Gait has far
fewer trials and missing class coverage per subject. A 0.9 rejection threshold
is illustrative, not clinically validated; low false acceptance alone does not
mean useful correct-form recall.

## Data loading and preprocessing APIs

```python
from knee_rehab.data_loader import load_manifest
from knee_rehab.preprocess import PreprocessConfig, prepare_windows, extract_features

recordings = load_manifest("configs/my_verified_knee_pad.json")
batch = prepare_windows(recordings, PreprocessConfig(
    target_rate_hz=50, cutoff_hz=10, filter_order=4,
    window_seconds=2, overlap=0.5,
))
features, names = extract_features(batch.X, batch.sample_rate_hz)
# batch.X: float32 [windows, 100 samples, channels]
# batch.y / batch.subject_ids / batch.recording_ids: one value per window
# Six IMU channels -> features.shape == (windows, 84)
```

Each manifest record is one contiguous, constant-label, single-subject trial
segment. Paths are relative to the manifest. Only selected acceleration and
rotation channels are read into model inputs; sEMG, pressure, magnetometer,
subject information and labels never become features. Subject information is
retained only for grouping/evaluation. Acceleration/rotation are converted to
m/s² and rad/s. Missing/invalid readings and irregular timestamps are rejected
rather than silently dropping rows or mixing samples across gaps.

Processing order per record:

1. `resample_poly`: rational polyphase conversion, including anti-aliasing for
   downsampling. This is an **offline, noncausal** FIR. It is not the MCU's causal
   Butterworth filter. Acquire directly at the target rate on-device, or validate
   a streaming rate converter with the same effective transfer function/delay.
2. Butterworth low-pass using **causal** second-order sections (`sosfilt`), not
   `filtfilt`. Initialize using `sosfilt_zi * first_channel_value`. Retain state
   across windows; reset only at stream/segment boundaries. Audit startup effects
   and transition latency before deploying.
3. Full, unpadded fixed windows. Default: 100 samples and 50-sample hop at 50 Hz.
   Hop is `round(window_samples * (1-overlap))`, so arbitrary requested overlap is
   sample-rounded. Trailing partial windows are discarded; too-short records are
   reported and skipped. Windows never cross label, subject or recording bounds.

Fixed windows are **not automatically discrete repetitions**. Repetition onset,
exercise recognition, a resting/unknown state and temporal decision smoothing
require separately validated logic. No augmentation or learned preprocessing
runs before LOSO splitting.

### Features that can be ported to C/C++

Per channel, in this order:

- Mean, population variance, standard deviation, population skewness, demeaned
  zero-crossing rate, minimum, maximum, RMS and peak-to-peak amplitude.
- Demeaned rectangular-window Goertzel power at 0.5, 1, 2, 3 and 5 Hz, normalized
  by `N*N`. These are **frequency probes**, not broadband energy or a full FFT.

14 features/channel, channel-major. Mean/variance/skewness use finite sums;
constants produce zero skewness and zero ZCR. A standard-deviation floor of
`1e-8` stabilizes skewness. ZCR treats exactly zero as nonnegative and divides by
`N-1`. Goertzel uses precomputed `2*cos(2*pi*f/fs)` coefficients and only basic
addition/multiplication per sample. Square root is needed for std/RMS. There is
no runtime SciPy/stats/FFT dependency in the algorithm that must be ported.
Change the function's probe frequencies for low-rate applications; the CLI's
default probes require a target rate strictly above 10 Hz.

## Training and evaluation

- **RF:** 64 trees, depth capped at 6, minimum leaf size 2, balanced class weights.
  A baseline for comparison, not automatically an MCU-compatible executable.
- **SVM:** RBF SVC with `StandardScaler` inside each fold's pipeline and balanced
  class weights. Support-vector size can grow; no ESP32 size promise. Internal
  SVC probability calibration uses training-fold data, not the held-out subject;
  it is not a substitute for subject-grouped clinical threshold validation.
- **CNN:** two temporal convolution blocks (8 and 12 filters), two max pools,
  flatten and softmax dense output. Expressed as `(k,1)` Conv2D for TFLM-friendly
  operator support. No LSTM, batch norm, dropout or embedded floating normalizer.
  Per-channel means/scales are fitted on training folds only. Fixed epochs avoid
  selecting epochs using the outer held-out participant.

LOSO holds out **all windows/sessions of each actual person**. Dataset-specific
participant IDs must be globally unambiguous. Each fold must have at least two
training classes; missing other classes are reported, with a fixed label order
and zero-support-safe metrics. Class names are manifest driven: preserve
`Incomplete Extension` separately from `Incomplete Flexion` when appropriate.
Unassessed or pretraining-only supplementary records are rejected by the
supervised training CLI.

`cv_results.json` contains per-subject and pooled confusion matrices (rows=true,
columns=predicted), per-class precision/recall/F1 and safety metrics:

```text
false acceptance rate = actual incorrect windows predicted Correct Form
                       / all actual incorrect windows
```

If there are no incorrect examples the rate is `null`, not a misleading zero.
With `--correct-threshold`, a winning correct-class prediction below the
threshold becomes `__REJECT__`; no other class is promoted to Correct Form.
Both raw and conservative reports are retained. Unknown real-world movements
can still be falsely accepted: confidence thresholding is **not OOD detection**.

Never randomly split overlapping windows into train/test. Windows from one
participant are correlated: a large window count is not a large independent
sample size. Per-subject results should drive failure analysis. Comparing many
models/thresholds on the same LOSO folds and reporting the winner's LOSO score
as unbiased is invalid; add nested grouped selection or an independent
prospective cohort. For multiple exercise types, also stratify errors by exercise
and prevent exercise/dataset identity from becoming a proxy for form.

After CV, the CLI fits a final model on **all supplied participants** for storage.
That fit is explicitly marked non-evaluation. Artifacts include the manifest
snapshot/hash, class/channel mapping, preprocessing coefficients and metadata,
CV results and `final.joblib` or `final.keras`. Do not load joblib artifacts from
untrusted sources. Source data checksums/environment lockfiles should be added
for a regulated/reproducible study.

## Optional CNN and int8 edge export

```bash
pip install -e '.[train]'
python -m knee_rehab.train \
  --manifest configs/my_verified_knee_pad.json \
  --output-dir artifacts/knee_pad_cnn_v1 --model cnn \
  --epochs 15 --batch-size 32 --correct-threshold 0.9 \
  --export-int8 --max-flash-bytes 262144 --calibration-windows 256
```

Without `--export-int8`, CNN training only stores the Keras model, scaling,
metadata and CV results. The explicit optional flag above additionally enables
legacy edge export; it is outside the current offline-only scope. With the
flag, training writes:

- `final.keras`, `scaling.json`, `metadata.json`, `cv_results.json`;
- `final.int8.tflite` with **int8 input/output** and integer-only converter ops;
- `final.int8.tflite.deployment.json`, including model bytes/hash,
  quantization parameters, operators and explicit unverified deployment status.

The 256 KiB model-only flash cap is an **example reservation**, not the usable
flash of every ESP32. Override it using your partition and firmware budgets.
Exceeding it fails export without writing the new `.tflite` file. Representative
samples are drawn only from the model's training data. In the final all-input
fit, all supplied subjects are training subjects; the export has no remaining
independent validation set. To quantize inside LOSO, call `export_int8` with only
that fold's training windows and assess the resulting artifact on that fold's
held-out subject. That quantized LOSO loop is not implemented here.

Current CV reports describe **float CNN predictions**, not int8 performance.
Quantized accuracy, especially false acceptance, must be tested before use.
Conversion and CNN runtime were not exercised in the initial environment
because TensorFlow was absent; `tests/test_export.py` runs conversion when the
extra is installed. See [firmware/README.md](firmware/README.md) for the strict
resource gate and required target measurements.

## Contributing

Bug reports, fixes, build notes and ideas are welcome.

**Report a problem** by [opening an issue](https://github.com/nishumbh/IMU-ML/issues). Say what you
did, what you expected and what happened, plus the firmware version, pod (thigh or shank), CAD
revision and phone. The repository is public: **never post** pairing codes, keys, Wi-Fi details,
Bluetooth or MAC addresses, serial logs that contain them, or anyone's movement recordings.

**Send a change**

1. Fork the repository and make a branch from `main`.
2. Keep each pull request to one change.
3. Run the checks for what you touched:

   | You changed | Run |
   |---|---|
   | Firmware | `sh firmware/knee_pod_s3/test/host/run.sh` and `cd firmware/knee_pod_s3 && pio run -e thigh -e shank` |
   | BLE/Wi-Fi tools or Python | `pip install -e '.[dev]' && pytest tests tech/iot/tests` |
   | Android app | `cd android && ./gradlew :protocol:test :app:assembleDebug` |
   | Website | `cd site && npm ci && npm run build` |
   | Enclosure CAD | `python tech/cad/build_all.py` (needs build123d) |

4. Open a pull request. Say what changed, why, and what you tested. Say if you did **not** try it
   on real pods.

**Ground rules**

- A protocol or file format change updates the firmware, `ble_share.py`, the Android app and
  `docs/APP_PROTOCOL.md` together.
- A new enclosure design gets a new `REVISION` in `tech/cad/common.py` and is frozen with
  `tech/cad/freeze_revision.py`. Never overwrite a frozen revision.
- This is not a medical device. Do not add medical claims, and do not record other people without
  consent and any ethics approval you need.

## License

[MIT](LICENSE). Contributions are accepted under the same license. Third-party material keeps its
own terms: the Nunito font (SIL OFL), libraries, the datasets used for training and validation, and
the Remotion skill files in `project_video/`.
