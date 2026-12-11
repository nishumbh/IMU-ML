# Dataset integration contract

Raw datasets are not redistributed or assumed to have a universal layout.
The files in `configs/` remain **mapping templates, not verified source
schemas**: even the example 100 Hz rate, column numbers, units, sensor placement,
and segment bounds must be replaced from the release documentation.

## Verified local KneE-PAD adapter

`python -m knee_rehab.knee_pad` implements the specific numeric NPY release
[10.5281/zenodo.12112951](https://doi.org/10.5281/zenodo.12112951), using its
`metadata.txt` and the Data Records section / Tables 2 and 3 in Kasnesis et al.,
*A Knee Rehabilitation Exercises Dataset for Postural Assessment using Wearable
Devices*, Scientific Data (2025),
[10.1038/s41597-025-04963-4](https://doi.org/10.1038/s41597-025-04963-4).
Consult the source release for its applicable data license and attribution
requirements; the article is CC BY 4.0. The adapter never downloads data.

Verified mapping:

- `Subject_<ID>/<class ID>/Trial_<ID>/imu.npy`, numeric `[48, time]` arrays.
- IMU sampling rate: **148.14814814814815 Hz** (not the template's 100 Hz).
- Per sensor: accelerometer X/Y/Z in g, then gyroscope X/Y/Z in deg/s.
  Loader converts these to m/s² and rad/s; no EMG is selected.
- Sensor IDs 1–4: right rectus femoris, hamstrings, tibialis anterior,
  gastrocnemius. IDs 5–8: the corresponding left-side placements.
- Original subject IDs are retained as globally scoped `knee_pad:P001`, etc.
  Missing per-subject activities are expected; no classes are synthesized.

| Exercise | Correct class | Error class 1 | Error class 2 |
|---|---|---|---|
| Squat | 0 | 1: weight transfer to healthy leg | 2: injured leg placed in front |
| Seated leg extension | 3 | 4: incomplete extension | 5: limb lift from chair |
| Gait | 6 | 7: incomplete knee extension | 8: hip abduction with extended knee |

The source label is retained in every record's metadata. Each exercise gets a
separate manifest/model, so no cross-exercise error taxonomy is fabricated.
This is a source-aligned research label mapping, not clinical approval.
Default selection is **all eight IMUs / 48 channels**. `--sensor-ids 1` selects
only the fixed right rectus femoris IMU. Do not silently replace this with the
injured side or a shank IMU. Reduced-sensor models require their own retraining
and evaluation; the reference model makes no single-brace performance claim.

The uploaded data has 2,086 IMU trials. Two are empty (`[48, 0]`):
`Subject_18/6/Trial_1/imu.npy` and `Subject_27/6/Trial_1/imu.npy`. Default import
fails; `--skip-empty` explicitly excludes and records these in `excluded_trials`
with path, shape, reason and SHA-256. Other invalid layouts/nonfinite selected
channels still fail. This leaves 914 extension, 1,075 squat and 95 gait trials
before window-length checks. Every selected source file is hashed, and hashes
are retained in the manifest and training metadata. Training records skipped
because they cannot produce a full window are listed in `metadata.json`.

Manifests contain paths relative to their original location. An archived
`input_manifest.json` is an exact provenance snapshot, not a rebased runnable
manifest; `metadata.json` records its original location and hash. Keep that
original manifest location when replaying training, or explicitly rebase the
paths when relocating data. See the README for generation/training commands.

## GAITEX (angle validation and form models)

Spilz et al., "GAITEX: human motion dataset from impaired gait and rehabilitation
exercises of inertial and optical sensor data", data on Zenodo
[15729056](https://zenodo.org/records/15729056) (preprint 15792584). 19 healthy adults;
Qualisys markers at 100 Hz (35 anatomical, plus 4 on each IMU housing); 9 Xsens MTw
Awinda IMUs (orientation quaternions only, no raw accelerometer or gyro); OpenSim models
and IMU-driven inverse kinematics; rep and bout labels.

**Local copy.** Only the files we use, pulled out of the 17.7 GB `data.zip` with HTTP
range requests (entries are stored uncompressed) into
`~/Development/datasets/gaitex/extract/<subject>/<exercise>/`: marker CSV, raw Xsens CSV,
OpenSim `.mot`, `metadata_*.json`, `timestamps_*.csv` for `rgs`, `ng`, `gwo` (about 7.5 GB),
and metadata and labels for every trial. `knee_rehab.gaitex.DEFAULT_ROOT` points there.

**Exercise codes (paper, Table 1) and how we use them**

| Code | Exercise | Variants (labels) | Used for |
|---|---|---|---|
| `rd` | Resisted dorsiflexion (ankle) | correct, toes, supination, pronation | not used (knee barely moves) |
| `rgs` | Resisted gait simulation (half a gait cycle on the right leg) | correct, flexion, abduction, stork | angle validation; 4-class form model |
| `ng` | Treadmill walking at three speeds | v0, v1, v2 (speed in km/h in a 4th column) | angle validation; "normal" gait |
| `gwo` | The same with a right knee orthosis locking flexion at 0 deg | v0, v1, v2 | angle validation; "knee locked" gait |

There is **no squat and no seated knee extension** in GAITEX, so it cannot replace
KneE-PAD or our own recordings for those exercises.

**Quirks handled in `knee_rehab.gaitex`**

- Lost markers are exported as NaN **or exactly (0, 0, 0)**; both are gaps.
- Short marker label swaps (for example R_FTC jumping 30 cm for 0.4 s) are found as a
  pair of jumps of more than 6 cm between two 100 Hz samples, at most 2 s apart, and
  treated as gaps. (A running-median test was tried first and wrongly flagged normal
  ankle motion in treadmill gait.)
- What cleaning misses is masked, not fixed: the simulation is marked invalid where
  either marker cluster's rigid-fit residual exceeds 2 cm, and the optical reference
  where the knee angle jumps more than 8 deg in 10 ms. Metrics use only valid samples;
  trials whose two references disagree (correlation below 0.9, for example austra/ng,
  where the OpenSim result is broken) are reported but left out of the "trusted" summary.
- `gwo` (knee locked): the knee hardly bends, so axis signs cannot be found from the
  trial itself; the same subject's `ng` calibration is reused (`gaitex.CALIBRATE_ON`).
- `neves/rgs` has no R_FME (medial epicondyle) column: no knee centre, so the trial is
  skipped and listed in the outputs.
- `ng`/`gwo` label files have a 4th column (treadmill speed).
- Delayed T-poses (Etsuko rgs, Julia rd, Erna ng and gwo, Yaxkin rgs): `start_ts` in the
  metadata gives the calibration time; our standing window starts there.
- Laurel gwo: the right tibia Xsens was mounted 180 deg turned. We simulate pods from the
  markers, so this does not affect us.

**Simulated pods.** See `src/knee_rehab/gaitex.py`: orientation from the R_THI1..4 and
R_SHIN1..4 clusters (Kabsch), accelerometer = R^T (centroid acceleration + g),
gyro from the rotation, then MPU6050 effects (10 Hz DLPF, 50 Hz, noise, residual bias,
+-4 g / +-500 deg/s counts). The thigh cluster sits on soft tissue (marker distances
change by up to 3.5 cm), so the simulated thigh gyro is noisier than a strapped pod
would be; real-pod recordings are still needed (KB-043).

## Sources and intended use

| Source | Loader input | Intended use / important constraint |
|---|---|---|
| KneE-PAD, article PMC11992047 | Numeric 2-D `.npy`, explicit time axis and IMU column indices | Primary supervised form assessment. Recover actual participant, exercise, trial and error annotations from release metadata. |
| BLISS | CSV tables or a documented conversion to CSV | Walking robustness/pretraining. Impairment/able-bodied status is NOT a correct/incorrect exercise label. |
| Intelligent Knee Sleeves (NeurIPS) | CSV tables or a documented conversion to CSV | Representation pretraining / motion context only unless compatible form labels exist. Exclude pressure and magnetometer channels; use only accelerometer and gyro. |
| Mendeley Sensor-based Knee Movement Tracking | CSV tables | Kinematic robustness/pretraining. Stairs or walking speed are activity labels, not form-quality ground truth. |

A common CSV adapter is used for all three supplementary sources; different
column names, separators and rates are configuration, not guessed per-dataset
heuristics. Native MAT/HDF5 or object/nested NPY releases require a separately
verified conversion. `np.load(..., allow_pickle=False)` is intentional.

### Safe integration workflow

1. Check dataset license, consent restrictions and release version. Keep raw data
   immutable and record checksums, citation/version and conversion history.
2. Inspect real file shapes, annotation files, rate/time units, accelerometer and
   gyro units, sensor side/placement and frame conventions. Do not select channels
   just because they have the same count as the target hardware.
3. Produce a JSON manifest (`records` list). One record is a single participant,
   constant-label contiguous segment of one trial. `sample_start` is inclusive;
   `sample_stop` is exclusive. Exclude transition/ambiguous annotation intervals
   rather than joining them or assigning a majority label. Segment a trial at
   every label transition; never concatenate intervals separated by gaps.
4. Use globally unique participant identifiers, e.g. `knee_pad:P001`. All sessions
   from one person must share the same ID, including across releases if they are
   known to be the same person. Do not namespace a known shared person into
   separate folds. A multi-subject source file must be split into per-person
   files first. Copies of one subject under different file names cannot be
   detected automatically; audit provenance.
5. Select **only** accelerometer and gyroscope channels with `kind`, input `unit`,
   and semantic `name` for each. Output units are m/s² and rad/s. Input `scale`
   and `offset` are optional raw calibration parameters applied before SI unit
   conversion. They are not an orientation transform. Full frame rotations,
   side mirroring and mounting calibration must be explicitly applied upstream,
   recorded, and reproduced on the hardware. Never fabricate a missing sensor
   with zero channels to make incompatible placements fit the same manifest.
6. Match the same ordered physical channels across subjects/datasets. A thigh-only
   six-channel IMU model cannot silently consume shank-only channels, bilateral
   channels, or knee-angle ground truth computed from more sensors than the
   prototype. Whether one IMU is sufficient for a given compensation is a study
   question, not solved by a classifier.
7. Preserve original labels and exercise in `metadata`. Have a qualified domain
   expert approve any many-to-one form mapping. Lack of **extension** is not
   incomplete **flexion**. Preserve `Incomplete Extension` as its own class if
   present, or use an explicitly reviewed alternative taxonomy. The example
   three-class config is not a claim about any release's annotations.
8. Do not add supplementary unassessed gait to supervised form training. Mark it
   with `metadata.usage = "pretraining_only"` and `label = "Unassessed Gait"` in a
   separate manifest. The training CLI rejects these. The loaders make such data
   accessible; a masked-reconstruction/contrastive pretraining stage and domain
   adaptation are **not implemented** in this initial scaffold. If adding them,
   exclude outer LOSO participants from all pretraining, augmentation fitting,
   normalization, threshold selection and calibration.

### Manifest fields

Required per record: `path`, `dataset`, `recording_id`, `subject_id`, `label`,
`sample_rate_hz`, and `channels` (list of mappings). Each channel specifies `name`,
`column` (integer position or CSV header), `kind` (`accelerometer`/`gyroscope`),
and `unit` (`m/s^2`/`g` or `rad/s`/`deg/s`). Every record must contain both kinds.
Channel names must be unique and ordered identically across records.

Optional: `format` (`npy`/`csv`, inferred from extension), `time_axis` (NPY only,
0 by default), `sample_start`, `sample_stop`, `metadata`, `csv_options`
(`sep`, `header`, `skiprows`, `encoding`). Headerless CSV uses `"header": null`
and numeric channel indices. Numeric timestamps may be checked using
`"timestamps": {"column": "time", "unit": "ms", "relative_tolerance": 0.05}`.
The tolerance is a per-interval relative error bound around the declared rate.
Timestamps must be strictly increasing. Irregular clocks/missing samples are
rejected, not silently regridded or dropped. If needed, implement gap-aware
regridding before this loader, with a documented maximum interpolated gap.

Top-level optional `channel_names` asserts the layout; `allowed_labels` asserts
the chosen taxonomy. Relative source paths resolve from the manifest directory.
No sEMG, pressure or unselected channels enter the arrays or model.
