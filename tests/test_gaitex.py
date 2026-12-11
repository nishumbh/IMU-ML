"""GAITEX helpers on synthetic markers (no dataset needed)."""
import unittest

import numpy as np
import pandas as pd
from scipy.spatial.transform import Rotation

from knee_rehab import gaitex as gx


def _leg(flex_deg: np.ndarray) -> dict[str, np.ndarray]:
    """Right leg markers (metres, Z up, +X forward, -Y lateral) for a knee flexion series."""
    n = len(flex_deg)
    knee = np.array([0.0, -0.1, 0.5])
    hip = knee + np.array([0.0, 0.0, 0.4])
    lat = np.array([0.0, -1.0, 0.0])
    out = {"R_FTC": np.tile(hip, (n, 1)),
           "R_FLE": np.tile(knee + 0.05 * lat, (n, 1)),
           "R_FME": np.tile(knee - 0.05 * lat, (n, 1))}
    # Flexion swings the shank backwards (-X) about the lateral axis.
    rot = Rotation.from_rotvec(np.outer(np.radians(flex_deg), -lat))
    down = rot.apply(np.array([0.0, 0.0, -0.4]))
    ankle = knee + down
    out["R_FAL"] = ankle + 0.035 * lat
    out["R_TAM"] = ankle - 0.035 * lat
    return out


class GaitexHelperTests(unittest.TestCase):
    def test_kabsch_recovers_rotation(self):
        rng = np.random.default_rng(0)
        ref = rng.normal(size=(4, 3))
        rots = Rotation.random(6, random_state=2).as_matrix()
        cur = np.einsum("nij,kj->nki", rots, ref) + rng.normal(size=(6, 1, 3))
        np.testing.assert_allclose(gx._kabsch(ref, cur), rots, atol=1e-9)

    def test_optical_flexion_sign_and_size(self):
        flex = np.concatenate([np.zeros(200), np.linspace(0, 90, 300)])
        trial = gx.Trial("s", "rgs", np.arange(len(flex)) / 100.0, _leg(flex), 0.0,
                         pd.DataFrame(columns=["label", "start_s", "end_s"]), 0.0)
        got = gx.optical_flexion_deg(trial)
        self.assertLess(np.max(np.abs(got[250:-50] - flex[250:-50])), 0.5)

    def test_zero_markers_are_gaps(self):
        v = np.tile(np.array([0.1, 0.2, 0.3]), (300, 1))
        v[100:110] = 0.0
        v[200] = np.nan
        filled, frac = gx._fill_gaps(v)
        np.testing.assert_allclose(filled, np.tile([0.1, 0.2, 0.3], (300, 1)))
        self.assertAlmostEqual(frac, 11 / 300)

    def test_marker_swap_spike_is_a_gap(self):
        v = np.tile(np.array([0.1, 0.2, 0.3]), (400, 1))
        v[150:190] += np.array([0.3, 0.0, 0.0])  # 0.4 s jump of 30 cm
        filled, frac = gx._fill_gaps(v)
        self.assertLess(np.max(np.abs(filled - [0.1, 0.2, 0.3])), 1e-9)
        self.assertGreater(frac, 0.09)

    def test_fast_real_motion_is_not_a_gap(self):
        # An ankle in treadmill gait: 0.6 m swing at 1 Hz (peak about 1.9 m/s).
        t = np.arange(0, 10, 0.01)
        v = np.column_stack([0.3 * np.sin(2 * np.pi * t), np.zeros_like(t), 0.1 + 0.05 * np.cos(2 * np.pi * t)])
        filled, frac = gx._fill_gaps(v)
        self.assertEqual(frac, 0.0)

    def test_optical_glitch_is_masked(self):
        t = np.arange(0, 10, 0.01)
        flex = 30 + 30 * np.sin(2 * np.pi * 0.5 * t)  # 0..60 deg, 94 deg/s peak
        flex[400:430] += 170.0  # label swap: 0.3 s jump
        ok = gx.optical_valid(flex)
        self.assertFalse(ok[395:435].any())
        self.assertTrue(ok[:380].all() and ok[460:].all())


if __name__ == "__main__":
    unittest.main()
