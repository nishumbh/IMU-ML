import unittest

import numpy as np

from knee_rehab.angle_features import FEATURE_NAMES, rep_features


class AngleFeatureTests(unittest.TestCase):
    def setUp(self):
        self.t = np.arange(0, 2.0, 0.02)
        self.flex = 60.0 * np.sin(np.pi * self.t / 2.0)  # 0 -> 60 -> 0 deg, peak at 1 s
        self.thigh = 20.0 * np.sin(np.pi * self.t / 2.0)
        self.shank = -40.0 * np.sin(np.pi * self.t / 2.0)

    def feats(self):
        return dict(zip(FEATURE_NAMES, rep_features(self.t, self.flex, self.thigh, self.shank)))

    def test_values(self):
        f = self.feats()
        self.assertEqual(len(f), len(FEATURE_NAMES))
        self.assertAlmostEqual(f["flex_peak"], 60.0, places=1)
        self.assertAlmostEqual(f["flex_range"], 60.0, places=1)
        self.assertAlmostEqual(f["flex_time_to_peak"], 0.5, delta=0.02)
        # Peak speed of 60 sin(pi t / 2) is 60 * pi / 2 = 94.2 deg/s.
        self.assertAlmostEqual(f["flex_speed_peak"], 94.2, delta=1.0)
        self.assertAlmostEqual(f["ext_speed_peak"], 94.2, delta=1.5)
        self.assertAlmostEqual(f["thigh_range"], 20.0, places=1)
        self.assertAlmostEqual(f["shank_peak"], -40.0, places=1)
        self.assertAlmostEqual(f["thigh_shank_ratio"], 20.0 / 41.0, places=2)
        self.assertAlmostEqual(f["duration"], 1.98, places=6)

    def test_rejects_short(self):
        with self.assertRaises(ValueError):
            rep_features(self.t[:3], self.flex[:3], self.thigh[:3], self.shank[:3])


if __name__ == "__main__":
    unittest.main()
