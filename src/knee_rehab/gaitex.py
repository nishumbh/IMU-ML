"""GAITEX: load trials, simulate our two pods, and give a knee-angle reference.

GAITEX (Spilz et al., Zenodo 15729056) has 19 healthy adults, 100 Hz Qualisys
markers, 9 Xsens IMUs (orientation only, no raw accel or gyro) and OpenSim inverse
kinematics computed from the IMUs. Every IMU housing carries four markers.

What we use
-----------
* Simulated pods. The thigh and shank pods are simulated from the right thigh and
  right shank marker clusters (R_THI1..4, R_SHIN1..4: the markers on the Xsens
  housings), so position and orientation come from the optical system, not from the
  Xsens fusion. Accelerometer = R^T (a + g up) with a the second derivative of the
  cluster centroid; gyro = body angular velocity from the cluster rotation. Then the
  MPU6050 path: 10 Hz low-pass (DLPF), 50 Hz, noise, residual gyro bias, rounding to
  counts (+-4 g, +-500 deg/s).
* Optical reference. Knee flexion from anatomical markers: thigh axis from the knee
  centre (mid R_FLE/R_FME) to R_FTC (greater trochanter), shank axis from the ankle
  centre (mid R_FAL/R_TAM) to the knee centre, signed about the femoral epicondyle
  axis. Independent of every IMU.
* OpenSim reference. ``knee_angle_r`` from the IMU-driven inverse kinematics in the
  dataset (the authors' processing). Not independent of the Xsens IMUs.
* Labels. ``timestamps_<subject>_<exercise>.csv`` (rep or bout segments).

Exercise codes (paper, Table 1)
-------------------------------
* ``rd``  Resisted dorsiflexion (ankle; knee barely moves). Variants correct, toes,
  supination, pronation. Not a knee exercise: not used for our models.
* ``rgs`` Resisted gait simulation: half a gait cycle on the right leg and back.
  Variants correct, flexion (exaggerated hip/knee flexion), abduction (reduced knee
  flexion, more hip abduction), stork (static hip, exaggerated leg lift). The
  closest GAITEX has to our "form" problem.
* ``ng``  Normal treadmill gait at three speeds (v0, v1, v2).
* ``gwo`` The same with a right knee orthosis locking flexion at 0 deg.
There is no squat and no seated knee extension in GAITEX.

Layout expected under ``root`` (as in the zip, without the leading ``data/``):
``<subject>/<exercise>/qualisys_marker_data_<subject>_<exercise>.csv`` and so on.
"""

from __future__ import annotations

import json
import math
from dataclasses import dataclass, field
from pathlib import Path

import numpy as np
import pandas as pd
from scipy.signal import butter, sosfiltfilt
from scipy.spatial.transform import Rotation

G = 9.80665
MARKER_FS = 100.0
POD_FS = 50.0
ACCEL_LSB_PER_G = 8192.0  # MPU6050 +-4 g
GYRO_LSB_PER_DEG_S = 65.5  # MPU6050 +-500 deg/s

EXERCISES = ("rd", "rgs", "ng", "gwo")
THIGH_CLUSTER = ("R_THI1", "R_THI2", "R_THI3", "R_THI4")
SHANK_CLUSTER = ("R_SHIN1", "R_SHIN2", "R_SHIN3", "R_SHIN4")
ANATOMICAL = ("R_FTC", "R_FLE", "R_FME", "R_FAL", "R_TAM")
JUMP_M = 0.06  # marker swap detection: jump per 100 Hz sample
SWAP_MAX_SAMPLES = 200  # a swap lasts at most 2 s
CLUSTER_RESID_M = 0.02  # rigid-fit residual above this marks the simulation invalid
REF_JUMP_DEG = 8.0  # optical flexion change per 100 Hz sample above this is a glitch
DEFAULT_ROOT = Path.home() / "Development" / "datasets" / "gaitex" / "extract"


class MissingMarkers(ValueError):
    """A marker the simulation or the reference needs is not in the trial's export."""


@dataclass
class Trial:
    subject: str
    exercise: str
    time_s: np.ndarray  # marker time, 100 Hz
    markers: dict[str, np.ndarray]  # name -> (n, 3) metres, world frame, Z up, gaps filled
    start_ts: float  # T-pose time (calibration), seconds
    labels: pd.DataFrame  # label, start_s, end_s
    gap_fraction: float  # share of samples that were interpolated (worst marker)
    ik_time_s: np.ndarray | None = None
    ik_knee_deg: np.ndarray | None = None  # OpenSim knee_angle_r


def trial_dir(root: Path, subject: str, exercise: str) -> Path:
    return Path(root) / subject / exercise


def list_trials(root: Path = DEFAULT_ROOT, exercises: tuple[str, ...] = EXERCISES) -> list[tuple[str, str]]:
    """(subject, exercise) pairs whose marker file is present."""
    out = []
    for sub in sorted(p.name for p in Path(root).iterdir() if p.is_dir()):
        for ex in exercises:
            if (trial_dir(root, sub, ex) / f"qualisys_marker_data_{sub}_{ex}.csv").exists():
                out.append((sub, ex))
    return out


def _fill_gaps(v: np.ndarray) -> tuple[np.ndarray, float]:
    # Qualisys exports a lost marker as NaN or as exactly (0, 0, 0).
    bad = np.isnan(v).any(axis=1) | (v == 0.0).all(axis=1)
    # Label swaps: the marker jumps away (more than 6 cm between two 100 Hz samples,
    # far faster than any limb moves) and jumps back within 2 s. Mark that stretch.
    if (~bad).sum() > 50:
        idx0 = np.arange(len(v))
        tmp = v.copy()
        for k in range(3):
            tmp[bad, k] = np.interp(idx0[bad], idx0[~bad], v[~bad, k])
        jumps = np.flatnonzero(np.linalg.norm(np.diff(tmp, axis=0), axis=1) > JUMP_M) + 1
        i = 0
        while i + 1 < len(jumps):
            a0, a1 = jumps[i], jumps[i + 1]
            if a1 - a0 <= SWAP_MAX_SAMPLES:
                bad[a0:a1] = True
                i += 2
            else:
                i += 1
    if not bad.any():
        return v, 0.0
    if bad.all():
        raise ValueError("marker never visible")
    idx = np.arange(len(v))
    out = v.copy()
    for k in range(3):
        out[bad, k] = np.interp(idx[bad], idx[~bad], v[~bad, k])
    return out, float(bad.mean())


def load_trial(subject: str, exercise: str, root: Path = DEFAULT_ROOT, with_ik: bool = True) -> Trial:
    d = trial_dir(root, subject, exercise)
    names = THIGH_CLUSTER + SHANK_CLUSTER + ANATOMICAL
    cols = ["time_[s]"] + [f"{m}_{a}_[mm]" for m in names for a in "XYZ"]
    path = d / f"qualisys_marker_data_{subject}_{exercise}.csv"
    header = pd.read_csv(path, nrows=0).columns
    missing = sorted({c.split("_")[0] + "_" + c.split("_")[1] for c in cols[1:] if c not in header})
    if missing:
        raise MissingMarkers(f"{subject}/{exercise}: markers not in the export: {', '.join(missing)}")
    q = pd.read_csv(path, usecols=cols)
    t = q["time_[s]"].to_numpy(float)
    markers, worst = {}, 0.0
    for m in names:
        v = q[[f"{m}_{a}_[mm]" for a in "XYZ"]].to_numpy(float) / 1000.0
        markers[m], frac = _fill_gaps(v)
        worst = max(worst, frac)
    meta = json.loads((d / f"metadata_{subject}_{exercise}.json").read_text())
    lab = pd.read_csv(d / f"timestamps_{subject}_{exercise}.csv")
    # Gait files (ng, gwo) carry a 4th column: treadmill speed in km/h.
    lab.columns = ["label", "start_s", "end_s", "speed_km_h"][: len(lab.columns)]
    ik_t = ik_k = None
    mot = d / "ik_imus" / "results_imu_ik" / f"ik_segment_registered_imu_data_{subject}_{exercise}.mot"
    if with_ik and mot.exists():
        m = pd.read_csv(mot, sep="\t", skiprows=6, usecols=["time", "knee_angle_r"])
        ik_t, ik_k = m["time"].to_numpy(float), m["knee_angle_r"].to_numpy(float)
    return Trial(subject, exercise, t, markers, float(meta.get("start_ts", 0.0)), lab, worst, ik_t, ik_k)


# ---------------------------------------------------------------- geometry --
def _lowpass(x: np.ndarray, fc: float, fs: float, order: int = 4) -> np.ndarray:
    sos = butter(order, fc, btype="low", fs=fs, output="sos")
    return sosfiltfilt(sos, x, axis=0)


def _norm(v: np.ndarray) -> np.ndarray:
    return v / np.linalg.norm(v, axis=-1, keepdims=True)


def _kabsch(ref: np.ndarray, cur: np.ndarray) -> np.ndarray:
    """Rotations R (n, 3, 3) with cur_i - c_i ~= R (ref - c_ref); ref (k, 3), cur (n, k, 3)."""
    p = ref - ref.mean(axis=0)
    q = cur - cur.mean(axis=1, keepdims=True)
    h = np.einsum("ki,nkj->nij", p, q)
    u, _, vt = np.linalg.svd(h)
    d = np.sign(np.linalg.det(np.einsum("nij,njk->nik", u, vt)))
    fix = np.ones((len(d), 3))
    fix[:, 2] = d
    return np.einsum("nji,nj,nkj->nik", vt, fix, u)


def knee_center(markers: dict[str, np.ndarray]) -> np.ndarray:
    return 0.5 * (markers["R_FLE"] + markers["R_FME"])


def ankle_center(markers: dict[str, np.ndarray]) -> np.ndarray:
    return 0.5 * (markers["R_FAL"] + markers["R_TAM"])


def optical_flexion_deg(trial: Trial, fc: float = 6.0) -> np.ndarray:
    """Knee flexion from anatomical markers (deg, raw, not zeroed). Positive = flexion."""
    mk = {k: _lowpass(trial.markers[k], fc, MARKER_FS) for k in ANATOMICAL}
    kc, ac = knee_center(mk), ankle_center(mk)
    thigh = _norm(mk["R_FTC"] - kc)  # proximal
    shank = _norm(kc - ac)  # proximal
    ml = mk["R_FLE"] - mk["R_FME"]  # lateral for the right leg
    ml = _norm(ml - np.sum(ml * thigh, axis=1, keepdims=True) * thigh)
    # Flexion turns the shank backwards relative to the thigh: for the right leg the
    # rotation from thigh to shank is about -lateral, so flexion = angle about -ml.
    s = np.sum(np.cross(thigh, shank) * (-ml), axis=1)
    c = np.sum(thigh * shank, axis=1)
    return np.degrees(np.arctan2(s, c))


def _index_at(t: np.ndarray, ts: float) -> int:
    return int(np.clip(np.searchsorted(t, ts), 0, len(t) - 1))


def pod_frame_at(trial: Trial, segment: str, i0: int) -> np.ndarray:
    """World-from-pod rotation (3, 3) at sample i0, from anatomy.

    Pod axes as in tech/cad/common.py with the pod on the front of the segment:
    Y along the leg (proximal), Z outward (anterior), X = Y x Z (lateral for the
    right leg).
    """
    mk = {k: v[i0] for k, v in trial.markers.items()}
    kc = 0.5 * (mk["R_FLE"] + mk["R_FME"])
    ml = mk["R_FLE"] - mk["R_FME"]
    if segment == "thigh":
        y = mk["R_FTC"] - kc
    else:
        y = kc - 0.5 * (mk["R_FAL"] + mk["R_TAM"])
    y = y / np.linalg.norm(y)
    z = np.cross(y, ml)  # proximal x lateral = anterior (right leg)
    z = z / np.linalg.norm(z)
    x = np.cross(y, z)
    return np.column_stack([x, y, z])


@dataclass(frozen=True)
class SensorModel:
    """MPU6050-like errors. Defaults: datasheet-scale noise, residual bias after CAL_STILL."""

    accel_noise_m_s2: float = 0.04  # rms per sample after the 10 Hz DLPF
    gyro_noise_rad_s: float = math.radians(0.05)
    gyro_bias_rad_s: float = math.radians(0.2)  # residual after CAL_STILL, per axis
    accel_bias_m_s2: float = 0.05
    dlpf_hz: float = 10.0
    quantize: bool = True


@dataclass
class PodSignals:
    time_s: np.ndarray  # 50 Hz, from 0 at the calibration (T-pose) time
    thigh: np.ndarray  # (n, 6) ax, ay, az [m/s^2], gx, gy, gz [rad/s]
    shank: np.ndarray
    t0_s: float  # trial time of time_s == 0
    mount_thigh: np.ndarray  # pod-from-sensor rotation used (3, 3)
    mount_shank: np.ndarray
    info: dict = field(default_factory=dict)


def _segment_imu(trial: Trial, cluster: tuple[str, ...], pod_frame0: np.ndarray, i0: int,
                 mount: np.ndarray, fc: float) -> tuple[np.ndarray, np.ndarray]:
    """Exact accel (specific force) and gyro of a sensor fixed to a marker cluster, 100 Hz.

    Also returns the cluster's rigid-fit residual (m, rms over its markers) per sample.
    """
    pts = np.stack([_lowpass(trial.markers[m], fc, MARKER_FS) for m in cluster], axis=1)  # (n, 4, 3)
    rot = _kabsch(pts[i0], pts)  # world rotation of the cluster since i0
    ref0 = pts[i0] - pts[i0].mean(axis=0)
    fit = np.einsum("nij,kj->nki", rot, ref0)
    resid = np.sqrt(np.mean(np.sum((pts - pts.mean(axis=1, keepdims=True) - fit) ** 2, axis=2), axis=1))
    sensor0 = pod_frame0 @ mount  # world-from-sensor at i0
    r = np.einsum("nij,jk->nik", rot, sensor0)  # world-from-sensor
    centroid = pts.mean(axis=1)
    dt = 1.0 / MARKER_FS
    acc_world = np.gradient(np.gradient(centroid, dt, axis=0), dt, axis=0)
    f_world = acc_world + np.array([0.0, 0.0, G])
    acc = np.einsum("nji,nj->ni", r, f_world)  # R^T f
    rr = Rotation.from_matrix(r)
    rel = rr[:-2].inv() * rr[2:]  # body-frame increments over 2 dt
    w = rel.as_rotvec() / (2 * dt)
    gyro = np.vstack([w[:1], w, w[-1:]])
    return np.hstack([acc, gyro]), resid


def _sensor_errors(sig: np.ndarray, model: SensorModel, rng: np.random.Generator) -> np.ndarray:
    out = sig.copy()
    out[:, :3] += rng.normal(0, model.accel_bias_m_s2, 3) + rng.normal(0, model.accel_noise_m_s2, out[:, :3].shape)
    out[:, 3:] += rng.normal(0, model.gyro_bias_rad_s, 3) + rng.normal(0, model.gyro_noise_rad_s, out[:, 3:].shape)
    if model.quantize:
        a_lsb = G / ACCEL_LSB_PER_G
        g_lsb = math.radians(1.0 / GYRO_LSB_PER_DEG_S)
        out[:, :3] = np.clip(np.round(out[:, :3] / a_lsb), -32768, 32767) * a_lsb
        out[:, 3:] = np.clip(np.round(out[:, 3:] / g_lsb), -32768, 32767) * g_lsb
    return out


def random_mount(rng: np.random.Generator, flat_in_pod: bool = True) -> np.ndarray:
    """Pod-from-sensor rotation.

    ``flat_in_pod``: the GY-521 lies flat in the pod (sensor Z = +-pod Z) at one of
    four in-plane turns, plus up to 5 deg of build error; the pod itself sits up to
    20 deg turned about the leg and 10 deg tilted on the strap. Otherwise uniform.
    """
    if not flat_in_pod:
        return Rotation.random(random_state=rng.integers(2**31)).as_matrix()
    flip = Rotation.from_euler("x", rng.choice([0, 180]), degrees=True)
    turn = Rotation.from_euler("z", rng.choice([0, 90, 180, 270]), degrees=True)
    build = Rotation.from_rotvec(np.radians(rng.normal(0, 2.5, 3)))
    strap = Rotation.from_euler("yx", [rng.uniform(-20, 20), rng.uniform(-10, 10)], degrees=True)
    return (strap * build * turn * flip).as_matrix()


def simulate_pods(
    trial: Trial,
    seed: int = 0,
    model: SensorModel = SensorModel(),
    mount: str = "y_flexion",
    marker_fc: float = 12.0,
) -> PodSignals:
    """Simulated pod readings from the right thigh and shank clusters.

    ``mount``: ``"y_flexion"`` puts the sensor +Y on the pod's -X axis (the knee's
    flexion axis, the fixed mode's assumption); ``"y_strap"`` is that plus strap and
    build error; ``"flat_random"`` and
    ``"any_random"`` turn the sensor as in ``random_mount``.
    Time 0 is the T-pose (``start_ts``), so the first seconds are a standing window.
    """
    rng = np.random.default_rng(seed)
    i0 = _index_at(trial.time_s, trial.start_ts)
    mounts = []
    for _ in range(2):
        if mount == "y_flexion":
            # Hip or knee flexion turns a segment about pod -X (medial for the right
            # leg). Columns = sensor axes in pod coordinates: x = pod +Y, y = pod -X,
            # z = pod +Z (outward).
            m = np.array([[0.0, -1.0, 0.0], [1.0, 0.0, 0.0], [0.0, 0.0, 1.0]])
        elif mount == "y_strap":
            # The documented mounting, plus strap error: turned up to 20 deg about the
            # leg, tilted up to 10 deg, and 2.5 deg (sd) of build error.
            nominal = np.array([[0.0, -1.0, 0.0], [1.0, 0.0, 0.0], [0.0, 0.0, 1.0]])
            build = Rotation.from_rotvec(np.radians(rng.normal(0, 2.5, 3)))
            strap = Rotation.from_euler("yx", [rng.uniform(-20, 20), rng.uniform(-10, 10)], degrees=True)
            m = (strap * build).as_matrix() @ nominal
        elif mount == "flat_random":
            m = random_mount(rng, True)
        elif mount == "any_random":
            m = random_mount(rng, False)
        else:
            raise ValueError(mount)
        mounts.append(m)
    th, th_res = _segment_imu(trial, THIGH_CLUSTER, pod_frame_at(trial, "thigh", i0), i0, mounts[0], marker_fc)
    sh, sh_res = _segment_imu(trial, SHANK_CLUSTER, pod_frame_at(trial, "shank", i0), i0, mounts[1], marker_fc)
    th = _lowpass(th, model.dlpf_hz, MARKER_FS, order=2)
    sh = _lowpass(sh, model.dlpf_hz, MARKER_FS, order=2)
    keep = slice(i0, None, int(round(MARKER_FS / POD_FS)))
    t = trial.time_s[keep] - trial.time_s[i0]
    th = _sensor_errors(th[keep], model, rng)
    sh = _sensor_errors(sh[keep], model, rng)
    # Valid where both clusters stay close to rigid (a marker swap or a long gap breaks it).
    rigid = (th_res < CLUSTER_RESID_M) & (sh_res < CLUSTER_RESID_M)
    valid = np.convolve(~rigid, np.ones(25), mode="same") == 0  # 0.25 s margin
    return PodSignals(t, th, sh, float(trial.time_s[i0]), mounts[0], mounts[1],
                      {"mount": mount, "seed": seed, "i0": i0, "valid": valid[keep]})


def optical_valid(flex_deg: np.ndarray) -> np.ndarray:
    """Samples of the optical flexion that are not marker glitches.

    A knee does not turn 8 deg in 10 ms (800 deg/s); such a jump starts or ends a
    glitch. Every stretch between two such jumps shorter than 3 s is marked, and so
    is anything beyond 150 deg. A 0.1 s margin is added on both sides.
    """
    bad = np.abs(flex_deg) > 150.0
    jumps = np.flatnonzero(np.abs(np.diff(flex_deg)) > REF_JUMP_DEG) + 1
    for a0 in jumps:
        bad[max(0, a0 - 1):a0 + 1] = True
    i = 0
    while i + 1 < len(jumps):
        if jumps[i + 1] - jumps[i] <= 300:
            bad[jumps[i]:jumps[i + 1]] = True
            i += 2
        else:
            i += 1
    return np.convolve(bad, np.ones(21), mode="same") == 0


def references_at(trial: Trial, pods: PodSignals) -> dict[str, np.ndarray]:
    """Optical and OpenSim knee flexion on the pod time base (raw, not zeroed).

    ``optical_valid`` (bool) marks where the optical reference is free of glitches.
    """
    t_trial = pods.time_s + pods.t0_s
    flex = optical_flexion_deg(trial)
    idx = np.clip(np.searchsorted(trial.time_s, t_trial), 0, len(trial.time_s) - 1)
    out = {"optical": np.interp(t_trial, trial.time_s, flex),
           "optical_valid": optical_valid(flex)[idx]}
    if trial.ik_knee_deg is not None:
        out["opensim"] = np.interp(t_trial, trial.ik_time_s, trial.ik_knee_deg)
    return out


def label_at(trial: Trial, t_trial: np.ndarray) -> np.ndarray:
    """Label for each time (empty string outside every labelled segment)."""
    lab = np.full(len(t_trial), "", dtype=object)
    for row in trial.labels.itertuples(index=False):
        lab[(t_trial >= row.start_s) & (t_trial < row.end_s)] = row.label
    return lab


# Exercises whose own movement cannot fix the axis signs (the knee hardly bends):
# calibrate on another trial of the same subject, as the app would reuse an earlier
# calibration. The pods are simulated with the same seed, so the mounting is the same.
CALIBRATE_ON = {"gwo": "ng"}


def pods_angle(trial: Trial, pods: PodSignals, method: str = "known", reuse=None):
    """Knee angle from simulated pods, the app's way. Returns (KneeAngleResult, AxisCalibration).

    ``reuse``: an AxisCalibration from another session of the same pods; its axes and
    signs are kept and only gravity comes from this session's standing window.
    """
    from knee_rehab.knee_angle import KneeAngleConfig, estimate_knee_angle_auto

    t = pods.time_s
    lab = label_at(trial, t + pods.t0_s)
    valid = pods.info.get("valid", np.ones(len(t), dtype=bool))
    window = (lab != "") & valid
    if window.sum() < 100:
        window = valid
    if reuse is not None:
        return estimate_knee_angle_auto(t, pods.thigh, pods.shank, KneeAngleConfig(), method="known",
                                        known_axis=(reuse.thigh_axis, reuse.shank_axis), keep_signs=True)
    return estimate_knee_angle_auto(t, pods.thigh, pods.shank, KneeAngleConfig(), method=method, window=window)
