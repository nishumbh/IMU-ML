"""Knee flexion angle and angular speed from two IMUs (thigh and shank).

Method
------
Each IMU gives the orientation of its segment in the sagittal plane:

* accelerometer tilt: with the sensor at rest the accelerometer reads the
  reaction to gravity, so the tilt is ``atan2(-ax, az)``. Accurate on average,
  but noisy and disturbed by real movement.
* gyro integration: the gyro reports the rotation rate about the flexion axis.
  Smooth and fast, but it drifts when integrated.

A complementary filter blends the two (``alpha`` on the gyro path). The knee
angle is the signed difference of the two segment angles, zeroed by averaging a
standing reference period at the start of the recording.

Conventions (checked by ``tests/test_knee_angle.py``)
-----------------------------------------------------
* Rotation is about the sensor's +Y axis (``sagittal_axis='y'``). The
  accelerometer tilt is ``atan2(-ax, az)`` and the gyro rate about +Y equals
  the derivative of that tilt. The sign is verified by simulating a rotating
  rigid body with exact kinematics, not by hand-derived formulas.
* Flexion is positive when the thigh-to-shank angle increases. Mounting both
  sensors the same way is assumed. If a flexion test moves the number the wrong
  way, set ``flexion_sign=-1`` in ``KneeAngleConfig``.

Limits
------
* Assumes the flexion axis is the sensor Y axis and both sensors share the same
  mounting. Mounting errors and skin movement are not modelled.
* The zero point is the mean of the standing reference window (the same rule as
  ``pod_knee_zero_*`` in the pod firmware). This assumes the
  person really is straight at the start. Nothing here is clinically validated;
  check against a goniometer or video before using it on a patient.
"""

from __future__ import annotations

import argparse
import csv
import math
from dataclasses import dataclass, field
from pathlib import Path

import numpy as np

DEG_PER_RAD = 180.0 / math.pi

THIGH_COLUMNS = ("thigh_ax", "thigh_ay", "thigh_az", "thigh_gx", "thigh_gy", "thigh_gz")
SHANK_COLUMNS = ("shank_ax", "shank_ay", "shank_az", "shank_gx", "shank_gy", "shank_gz")


@dataclass(frozen=True)
class KneeAngleConfig:
    """Tunable parameters. Every value here is an assumption until validated."""

    alpha: float = 0.98  # gyro weight in the complementary filter
    flexion_sign: float = 1.0  # +1: thigh-minus-shank increases with flexion
    gyro_sign: float = 1.0  # multiply gyro rate by this before integration
    standing_seconds: float = 2.0  # zero reference window at the start
    max_gap_s: float = 0.1  # longer gaps restart the filter from the accelerometer
    speed_smoothing_samples: int = 5  # moving-median window for angular speed


@dataclass
class KneeAngleResult:
    time_s: np.ndarray
    thigh_deg: np.ndarray  # filtered thigh angle, raw sensor zero
    shank_deg: np.ndarray  # filtered shank angle, raw sensor zero
    flexion_deg: np.ndarray  # calibrated knee flexion (0 = standing reference)
    speed_deg_s: np.ndarray  # angular speed of the knee, smoothed
    zero_offset_deg: float
    notes: list[str] = field(default_factory=list)

    @property
    def peak_flexion_deg(self) -> float:
        return float(np.max(self.flexion_deg)) if self.flexion_deg.size else float("nan")

    @property
    def min_flexion_deg(self) -> float:
        return float(np.min(self.flexion_deg)) if self.flexion_deg.size else float("nan")


def accel_tilt_deg(ax: np.ndarray, az: np.ndarray) -> np.ndarray:
    """Sagittal tilt from the accelerometer (valid when the sensor is not accelerating much)."""
    return np.degrees(np.arctan2(-ax, az))


def complementary_tilt_deg(
    ax: np.ndarray,
    az: np.ndarray,
    gy_rad_s: np.ndarray,
    time_s: np.ndarray,
    cfg: KneeAngleConfig,
) -> np.ndarray:
    """Complementary-filter tilt for one segment, one value per sample (degrees).

    Gaps longer than ``cfg.max_gap_s`` (for example radio loss) restart the filter
    from the accelerometer, so a stale gyro integral is never carried across a gap.
    """
    accel = accel_tilt_deg(ax, az)
    out = np.empty_like(accel)
    angle = accel[0] if accel.size else 0.0
    gyro_deg_s = np.degrees(gy_rad_s) * cfg.gyro_sign
    for i in range(accel.size):
        if i == 0:
            angle = accel[i]
        else:
            dt = time_s[i] - time_s[i - 1]
            if not np.isfinite(dt) or dt <= 0 or dt > cfg.max_gap_s:
                angle = accel[i]
            else:
                angle = cfg.alpha * (angle + gyro_deg_s[i] * dt) + (1.0 - cfg.alpha) * accel[i]
        out[i] = angle
    return out


def _moving_median(values: np.ndarray, window: int) -> np.ndarray:
    if window <= 1 or values.size < window:
        return values.copy()
    half = window // 2
    padded = np.pad(values, (half, half), mode="edge")
    return np.array([np.median(padded[i : i + window]) for i in range(values.size)])


def estimate_knee_angle(
    time_s: np.ndarray,
    thigh: np.ndarray,
    shank: np.ndarray,
    cfg: KneeAngleConfig = KneeAngleConfig(),
) -> KneeAngleResult:
    """Knee flexion and angular speed from IMU arrays.

    ``thigh`` and ``shank`` are ``(n, 6)`` arrays in the column order
    ``ax, ay, az, gx, gy, gz`` with accelerometer in m/s^2 and gyro in rad/s.
    ``time_s`` is seconds from the start of the recording.
    """
    time_s = np.asarray(time_s, dtype=float)
    thigh = np.asarray(thigh, dtype=float)
    shank = np.asarray(shank, dtype=float)
    if thigh.shape != shank.shape or thigh.shape[0] != time_s.size or thigh.shape[1] != 6:
        raise ValueError("thigh and shank must be (n, 6) arrays matching time_s")
    if time_s.size < 2:
        raise ValueError("need at least two samples")

    t_angle = complementary_tilt_deg(thigh[:, 0], thigh[:, 2], thigh[:, 4], time_s, cfg)
    s_angle = complementary_tilt_deg(shank[:, 0], shank[:, 2], shank[:, 4], time_s, cfg)

    raw_flex = cfg.flexion_sign * (t_angle - s_angle)

    notes: list[str] = []
    standing = time_s - time_s[0] <= cfg.standing_seconds
    if standing.sum() < 2:
        zero = float(raw_flex[0])
        notes.append("standing reference window too short; zeroed on first sample")
    else:
        # Mean, not median: the pods (pod_knee_zero_*) keep a running sum and cannot
        # buffer the window, and both sides must use one rule (shared test vectors).
        zero = float(np.mean(raw_flex[standing]))
    flexion = raw_flex - zero

    dt = np.gradient(time_s)
    dt[dt <= 0] = np.nan
    speed = np.gradient(flexion) / dt
    speed = _moving_median(np.nan_to_num(speed), cfg.speed_smoothing_samples)

    return KneeAngleResult(
        time_s=time_s,
        thigh_deg=t_angle,
        shank_deg=s_angle,
        flexion_deg=flexion,
        speed_deg_s=speed,
        zero_offset_deg=zero,
        notes=notes,
    )


# ---------------------------------------------------------------------------
# Mounting-independent mode (the phone app path)
# ---------------------------------------------------------------------------
# The fixed mode above assumes the flexion axis is the sensor +Y axis on both pods.
# The pods' IMU orientation is not fixed yet (KB-021), and a strap can sit rotated on
# the leg, so this mode finds each segment's axes from the data instead:
#   * gravity direction u0: the mean accelerometer vector over the standing window;
#   * flexion axis a: by default the documented mounting axis ("known"); or the
#     dominant gyro direction during a calibration movement ("pca"); or the knee
#     hinge axis in each sensor frame from the gyros alone ("hinge",
#     (Seel, Raisch and Schauer 2012, "IMU-based joint angle measurement for gait
#     analysis"): for a hinge, the angular-velocity parts perpendicular to the axis
#     have the same size in both segments; least squares). Then made perpendicular
#     to u0 (the axis is horizontal when standing). On GAITEX the hinge and PCA fits
#     were thrown off by thigh soft tissue and hip motion, see docs/ANGLE_VALIDATION.md;
#   * planar signals: az' = acc . u0, ax' = acc . (a x u0), gy' = gyro . a. With a = +Y
#     and u0 = +Z these are exactly (ax, az, gy), so the fixed mode is a special case.
# Flipping a segment's axis only flips the sign of its tilt. The four sign
# combinations are scored and the one where flexion is large and mostly positive
# from the standing zero wins (a knee hardly hyperextends; a wrong sign adds hip or
# shank swing that goes strongly negative).


@dataclass(frozen=True)
class AxisCalibration:
    """Per-segment sensor-frame directions found by ``calibrate_axes``."""

    thigh_gravity: np.ndarray
    thigh_axis: np.ndarray
    shank_gravity: np.ndarray
    shank_axis: np.ndarray
    sign_score: float = float("nan")
    notes: tuple[str, ...] = ()


def _unit(v: np.ndarray) -> np.ndarray:
    n = float(np.linalg.norm(v))
    if not np.isfinite(n) or n < 1e-9:
        raise ValueError("cannot normalise a zero vector")
    return v / n


def _sph(p: np.ndarray) -> np.ndarray:
    return np.array([np.cos(p[0]) * np.cos(p[1]), np.cos(p[0]) * np.sin(p[1]), np.sin(p[0])])


def hinge_axes(gyro_thigh: np.ndarray, gyro_shank: np.ndarray, max_samples: int = 4000,
               seed: int = 0) -> tuple[np.ndarray, np.ndarray, float]:
    """Knee hinge axis in each sensor frame from gyro data (Seel et al. 2012).

    Returns (j1, j2, rms residual in rad/s). Signs are arbitrary.
    """
    from scipy.optimize import least_squares

    g1 = np.asarray(gyro_thigh, float)
    g2 = np.asarray(gyro_shank, float)
    if len(g1) > max_samples:
        keep = np.linspace(0, len(g1) - 1, max_samples).astype(int)
        g1, g2 = g1[keep], g2[keep]

    def resid(p):
        return np.linalg.norm(np.cross(g1, _sph(p[:2])), axis=1) - np.linalg.norm(np.cross(g2, _sph(p[2:])), axis=1)

    rng = np.random.default_rng(seed)
    best = None
    starts = [np.zeros(4)] + [rng.uniform(-np.pi, np.pi, 4) for _ in range(11)]
    for x0 in starts:
        r = least_squares(resid, x0, method="lm")
        if best is None or r.cost < best.cost:
            best = r
    rms = float(np.sqrt(2 * best.cost / len(g1)))
    return _sph(best.x[:2]), _sph(best.x[2:]), rms


def _segment_axes(seg: np.ndarray, standing: np.ndarray, axis: np.ndarray) -> np.ndarray:
    """Gravity direction (standing) and the hinge axis made perpendicular to it."""
    u0 = _unit(seg[standing, :3].mean(axis=0))
    a = axis - np.dot(axis, u0) * u0
    return u0, _unit(a)


def _planar(seg: np.ndarray, u0: np.ndarray, a: np.ndarray) -> np.ndarray:
    e2 = np.cross(a, u0)
    out = np.zeros_like(seg)
    out[:, 0] = seg[:, :3] @ e2
    out[:, 2] = seg[:, :3] @ u0
    out[:, 4] = seg[:, 3:6] @ a
    return out


def _sign_score(flexion: np.ndarray) -> float:
    lo, hi = np.percentile(flexion, [2.0, 98.0])
    return float(hi - 3.0 * max(0.0, -lo))


def _pca_axis(gyro: np.ndarray) -> np.ndarray:
    w, v = np.linalg.eigh(gyro.T @ gyro)
    return v[:, -1]


def calibrate_axes(
    time_s: np.ndarray,
    thigh: np.ndarray,
    shank: np.ndarray,
    cfg: KneeAngleConfig = KneeAngleConfig(),
    method: str = "known",
    known_axis=(0.0, 1.0, 0.0),
    window: np.ndarray | None = None,
    moving_rad_s: float = 0.35,
    keep_signs: bool = False,
) -> AxisCalibration:
    """Find gravity and flexion-axis directions for both segments (sensor frames).

    Gravity always comes from the standing window at the start
    (``cfg.standing_seconds``). The flexion axis comes from ``method``:

    * ``"known"``: ``known_axis`` (sensor frame), from the documented mounting: one
      3-vector for both pods, or a pair ``(thigh_axis, shank_axis)`` when the pods'
      IMUs sit differently. Robust; tolerates the pod sitting tilted on the strap.
    * ``"pca"``: the dominant rotation direction of each segment over ``window``
      (a boolean mask: a calibration movement such as a few squats or walking).
      Needs mostly sagittal movement in that window.
    * ``"hinge"``: the Seel et al. hinge fit over ``window``. Sensitive to soft
      tissue and knee rotation; kept for research.

    Signs are then chosen from the data (see the module notes). That needs real knee
    flexion in ``window``. To reuse an earlier calibration on a session with little knee
    movement (a locked knee, standing work), pass that calibration's axes as
    ``known_axis=(cal.thigh_axis, cal.shank_axis)`` with ``keep_signs=True``: only the
    gravity directions are taken from the new standing window.
    """
    time_s = np.asarray(time_s, dtype=float)
    thigh = np.asarray(thigh, dtype=float)
    shank = np.asarray(shank, dtype=float)
    standing = time_s - time_s[0] <= cfg.standing_seconds
    if standing.sum() < 2:
        raise ValueError("standing window too short for axis calibration")
    win = np.ones(len(time_s), dtype=bool) if window is None else np.asarray(window, dtype=bool)
    moving = win & ((np.linalg.norm(thigh[:, 3:6], axis=1) > moving_rad_s)
                    | (np.linalg.norm(shank[:, 3:6], axis=1) > moving_rad_s))
    notes_list = [f"axis method: {method}"]
    if method == "known":
        k = np.asarray(known_axis, dtype=float)
        if k.shape == (3,):
            j1 = j2 = k
        elif k.shape == (2, 3):
            j1, j2 = k[0], k[1]
        else:
            raise ValueError("known_axis must be a 3-vector or a (thigh, shank) pair")
    else:
        if moving.sum() < 50:
            raise ValueError("calibration window has too little movement")
        if method == "pca":
            j1, j2 = _pca_axis(thigh[moving, 3:6]), _pca_axis(shank[moving, 3:6])
        elif method == "hinge":
            j1, j2, rms = hinge_axes(thigh[moving, 3:6], shank[moving, 3:6])
            notes_list.append(f"hinge fit residual {rms:.3f} rad/s")
        else:
            raise ValueError(f"unknown method {method!r}")
    ut, at = _segment_axes(thigh, standing, j1)
    us, as_ = _segment_axes(shank, standing, j2)
    pt, ps = _planar(thigh, ut, at), _planar(shank, us, as_)
    fixed = KneeAngleConfig(
        alpha=cfg.alpha, flexion_sign=1.0, gyro_sign=1.0,
        standing_seconds=cfg.standing_seconds, max_gap_s=cfg.max_gap_s,
        speed_smoothing_samples=1,
    )
    tt = complementary_tilt_deg(pt[:, 0], pt[:, 2], pt[:, 4], time_s, fixed)
    ts = complementary_tilt_deg(ps[:, 0], ps[:, 2], ps[:, 4], time_s, fixed)
    if keep_signs:
        notes_list.append("signs kept from the given axes")
        return AxisCalibration(ut, at, us, as_, float("nan"), tuple(notes_list))
    best = None
    for st in (1.0, -1.0):
        for ss in (1.0, -1.0):
            flex = st * tt - ss * ts
            flex = flex - flex[standing].mean()
            score = _sign_score(flex[win])
            if best is None or score > best[0]:
                best = (score, st, ss)
    score, st, ss = best
    return AxisCalibration(ut, st * at, us, ss * as_, score, tuple(notes_list))


def estimate_knee_angle_auto(
    time_s: np.ndarray,
    thigh: np.ndarray,
    shank: np.ndarray,
    cfg: KneeAngleConfig = KneeAngleConfig(),
    calib: AxisCalibration | None = None,
    **calib_kwargs,
) -> tuple[KneeAngleResult, AxisCalibration]:
    """Knee flexion for any IMU mounting: calibrate axes, then the fixed-mode filter.

    ``cfg.flexion_sign`` and ``cfg.gyro_sign`` are ignored here: the calibration
    chooses the signs. Pass ``calib`` to reuse a calibration from an earlier session.
    """
    time_s = np.asarray(time_s, dtype=float)
    thigh = np.asarray(thigh, dtype=float)
    shank = np.asarray(shank, dtype=float)
    if calib is None:
        calib = calibrate_axes(time_s, thigh, shank, cfg, **calib_kwargs)
    pt = _planar(thigh, calib.thigh_gravity, calib.thigh_axis)
    ps = _planar(shank, calib.shank_gravity, calib.shank_axis)
    fixed = KneeAngleConfig(
        alpha=cfg.alpha, flexion_sign=1.0, gyro_sign=1.0,
        standing_seconds=cfg.standing_seconds, max_gap_s=cfg.max_gap_s,
        speed_smoothing_samples=cfg.speed_smoothing_samples,
    )
    res = estimate_knee_angle(time_s, pt, ps, fixed)
    res.notes.extend(calib.notes)
    return res, calib


def read_firmware_csv(path: Path) -> tuple[np.ndarray, np.ndarray, np.ndarray]:
    """Read a two_imu_logger / knee_pod CSV (SI units) into time, thigh and shank arrays."""
    with Path(path).open(newline="") as fh:
        reader = csv.DictReader(fh)
        rows = list(reader)
    if not rows:
        raise ValueError(f"{path}: no data rows")
    time_s = np.array([float(r["time_ms"]) for r in rows]) / 1000.0
    thigh = np.array([[float(r[c]) for c in THIGH_COLUMNS] for r in rows])
    shank = np.array([[float(r[c]) for c in SHANK_COLUMNS] for r in rows])
    return time_s - time_s[0], thigh, shank


def write_result_csv(result: KneeAngleResult, path: Path) -> None:
    with Path(path).open("w", newline="") as fh:
        writer = csv.writer(fh)
        writer.writerow(["time_s", "thigh_deg", "shank_deg", "flexion_deg", "speed_deg_s"])
        for row in zip(
            result.time_s, result.thigh_deg, result.shank_deg, result.flexion_deg, result.speed_deg_s
        ):
            writer.writerow([f"{v:.4f}" for v in row])


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Knee flexion angle from two-IMU CSV logs.")
    parser.add_argument("--input", type=Path, required=True, help="firmware CSV (SI units)")
    parser.add_argument("--output", type=Path, required=True, help="output CSV path (must not exist)")
    parser.add_argument("--alpha", type=float, default=KneeAngleConfig.alpha)
    parser.add_argument("--flexion-sign", type=float, default=KneeAngleConfig.flexion_sign)
    parser.add_argument("--gyro-sign", type=float, default=KneeAngleConfig.gyro_sign)
    parser.add_argument("--standing-seconds", type=float, default=KneeAngleConfig.standing_seconds)
    args = parser.parse_args(argv)

    if args.output.exists():
        parser.error(f"{args.output} exists; refusing to overwrite")
    cfg = KneeAngleConfig(
        alpha=args.alpha,
        flexion_sign=args.flexion_sign,
        gyro_sign=args.gyro_sign,
        standing_seconds=args.standing_seconds,
    )
    time_s, thigh, shank = read_firmware_csv(args.input)
    result = estimate_knee_angle(time_s, thigh, shank, cfg)
    write_result_csv(result, args.output)
    print(f"samples: {time_s.size}, duration: {time_s[-1]:.1f} s")
    print(f"zero offset (raw): {result.zero_offset_deg:.2f} deg")
    print(f"flexion range: {result.min_flexion_deg:.1f} to {result.peak_flexion_deg:.1f} deg (uncalibrated against a goniometer)")
    for note in result.notes:
        print(f"note: {note}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
