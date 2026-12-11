"""KB-029: features of one repetition (or window) from the knee-angle output.

Input is what ``knee_angle`` gives: knee flexion and the two segment tilts in degrees
on a time base. Everything here is in angle space, so the features do not depend on
how the IMU sits in the pod once the axes are calibrated. The phone app computes the
same features (keep this file and the app in step; ``tests/test_angle_features.py``
pins the values).

Features (name: meaning)
------------------------
* ``flex_peak``, ``flex_min``, ``flex_range``, ``flex_mean``: knee flexion, deg.
* ``flex_time_to_peak``: share of the rep before peak flexion (0..1).
* ``flex_speed_peak``, ``ext_speed_peak``: largest flexing and extending speed, deg/s.
* ``speed_abs_mean``: mean absolute knee speed, deg/s.
* ``thigh_range``, ``thigh_peak``, ``shank_range``, ``shank_peak``: segment tilt
  range and peak relative to the start of the rep, deg (hip and shank swing).
* ``thigh_shank_ratio``: thigh_range / (shank_range + 1): how much of the movement
  comes from the hip.
* ``duration``: seconds.
"""

from __future__ import annotations

import numpy as np

FEATURE_NAMES = (
    "flex_peak", "flex_min", "flex_range", "flex_mean", "flex_time_to_peak",
    "flex_speed_peak", "ext_speed_peak", "speed_abs_mean",
    "thigh_range", "thigh_peak", "shank_range", "shank_peak",
    "thigh_shank_ratio", "duration",
)


def _speed(angle_deg: np.ndarray, time_s: np.ndarray) -> np.ndarray:
    if len(angle_deg) < 3:
        return np.zeros_like(angle_deg)
    # Central difference over +-2 samples: light smoothing, reproducible anywhere.
    v = np.zeros_like(angle_deg)
    v[2:-2] = (angle_deg[4:] - angle_deg[:-4]) / (time_s[4:] - time_s[:-4])
    v[:2], v[-2:] = v[2], v[-3]
    return v


def rep_features(time_s: np.ndarray, flexion_deg: np.ndarray, thigh_deg: np.ndarray,
                 shank_deg: np.ndarray) -> np.ndarray:
    """Feature vector (len ``FEATURE_NAMES``) for one repetition or window."""
    t = np.asarray(time_s, float)
    f = np.asarray(flexion_deg, float)
    th = np.asarray(thigh_deg, float)
    sh = np.asarray(shank_deg, float)
    if not (len(t) == len(f) == len(th) == len(sh)) or len(t) < 5:
        raise ValueError("need at least 5 equally long samples")
    sp = _speed(f, t)
    i_peak = int(np.argmax(f))
    th_rel = th - th[0]
    sh_rel = sh - sh[0]
    thigh_range = float(np.ptp(th_rel))
    shank_range = float(np.ptp(sh_rel))
    out = np.array([
        f.max(), f.min(), np.ptp(f), f.mean(), i_peak / max(1, len(f) - 1),
        max(0.0, sp.max()), max(0.0, -sp.min()), np.mean(np.abs(sp)),
        thigh_range, th_rel[np.argmax(np.abs(th_rel))], shank_range, sh_rel[np.argmax(np.abs(sh_rel))],
        thigh_range / (shank_range + 1.0), t[-1] - t[0],
    ], dtype=float)
    return out
