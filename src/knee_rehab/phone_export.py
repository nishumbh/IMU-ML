"""Export a form classifier for the phone app (ONNX) with parity vectors.

Models run on the phone, not on the pods (decided 2026-12-09). The app syncs both
pods' raw logs, computes the knee angle and the features, and runs this model.

Input: ``features.npz`` written by ``knee_rehab.gaitex_train`` (one rep per row).
Output directory:

* ``model.onnx``: the whole scikit-learn pipeline (scaler + classifier). Input
  ``features`` float32 [n, F]; outputs ``label`` and ``probabilities`` [n, classes]
  (columns in ``model_card.json`` ``labels`` order).
* ``model_card.json``: feature order and definitions, labels, units, preprocessing,
  cross-validated metrics, training data, limits.
* ``parity_vectors.json``: (a) feature rows with the expected probabilities from
  scikit-learn; ONNX Runtime is checked against them here, the app must match within
  ``tolerance``; (b) one raw repetition (both pods, SI units, 50 Hz) with the expected
  knee angle and features, to test the app's own angle and feature code.

Run:
    PYTHONPATH=src python -m knee_rehab.phone_export \
        --features artifacts/gaitex_form/features.npz --output-dir artifacts/phone_model/rgs_form
"""

from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path

import numpy as np
from sklearn.pipeline import Pipeline
from sklearn.preprocessing import StandardScaler
from sklearn.svm import SVC

from knee_rehab import gaitex as gx
from knee_rehab.angle_features import FEATURE_NAMES, rep_features
from knee_rehab.baseline import fit_loso
from knee_rehab.knee_angle import KneeAngleConfig, estimate_knee_angle_auto
from knee_rehab.preprocess import extract_features

RGS_LABELS = ["rgs_correct", "rgs_flexion", "rgs_abduction", "rgs_stork"]
TOLERANCE = 1e-4


def load_features(path: Path, exercise: str = "rgs"):
    z = np.load(path, allow_pickle=True)
    keys = sorted({k.rsplit("__", 1)[0] for k in z.files if k.split("__")[1] == exercise})
    x, y, subj = [], [], []
    for k in keys:
        a, i, lab = z[f"{k}__angle"], z[f"{k}__imu"], z[f"{k}__y"]
        if len(lab) == 0:
            continue
        x.append(np.hstack([a, i]))
        y.append(lab.astype(str))
        subj += [k.split("__")[0]] * len(lab)
    return np.vstack(x).astype(np.float32), np.concatenate(y), np.array(subj)


def make_pipeline() -> Pipeline:
    # Same settings as baseline.make_estimator("svm"), the best LOSO run on GAITEX rgs.
    return Pipeline([("scale", StandardScaler()),
                     ("classifier", SVC(C=1.0, kernel="rbf", probability=True,
                                        class_weight="balanced", random_state=42))])


def imu_feature_names() -> list[str]:
    _, names = extract_features(np.zeros((1, 10, 12)), gx.POD_FS)
    return list(names)


def raw_rep_vector(root: Path) -> dict:
    """One real repetition, simulated pods, with the expected angle and features."""
    for subject, exercise in gx.list_trials(root, ("rgs",)):
        try:
            trial = gx.load_trial(subject, exercise, root, with_ik=False)
        except gx.MissingMarkers:
            continue
        pods = gx.simulate_pods(trial, seed=7, mount="y_strap")
        row = trial.labels.iloc[0]
        # One contiguous stretch: from the standing window (time 0) to the end of the
        # first labelled rep. The expected values are computed on exactly these samples.
        keep = pods.time_s + pods.t0_s < row.end_s
        t = pods.time_s[keep]
        thigh, shank = pods.thigh[keep], pods.shank[keep]
        m = t + pods.t0_s >= row.start_s
        cfg = KneeAngleConfig()
        res, cal = estimate_knee_angle_auto(t, thigh, shank, cfg, method="known", window=m)
        raw = np.hstack([thigh, shank])
        imu, _ = extract_features(raw[m][None], gx.POD_FS)
        feats = np.concatenate([rep_features(t[m], res.flexion_deg[m], res.thigh_deg[m], res.shank_deg[m]), imu[0]])
        return {
            "source": f"GAITEX {subject}/{exercise}, first labelled rep ({row.label}), simulated pods",
            "note": "Contiguous session from the standing window (time 0, first 2 s) to the end of "
                    "the rep. Run the angle estimator on the whole session: method 'known', axis "
                    "(0,1,0) on both pods, calibration window = rep_mask (the signs come from it). "
                    "Then features on the rep samples only.",
            "time_s": t.round(6).tolist(),
            "rep_mask": m.astype(int).tolist(),
            "thigh": thigh.round(7).tolist(),
            "shank": shank.round(7).tolist(),
            "expected_flexion_deg": res.flexion_deg.round(5).tolist(),
            "expected_features": feats.round(7).tolist(),
            "angle_tolerance_deg": 0.05,
            "feature_rel_tolerance": 1e-3,
        }
    return {}


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--features", type=Path, required=True)
    ap.add_argument("--output-dir", type=Path, required=True)
    ap.add_argument("--root", type=Path, default=gx.DEFAULT_ROOT)
    args = ap.parse_args(argv)

    from skl2onnx import convert_sklearn
    from skl2onnx.common.data_types import FloatTensorType
    import onnxruntime as ort

    x, y, subj = load_features(args.features)
    names = list(FEATURE_NAMES) + imu_feature_names()
    assert x.shape[1] == len(names), (x.shape, len(names))

    # Cross-validated numbers for the card (the exported model is fitted on everyone).
    report, _ = fit_loso(x, y, subj, RGS_LABELS, "rgs_correct", kind="svm")
    raw = report["pooled"]["raw"]

    model = make_pipeline().fit(x, y)
    order = [list(model.classes_).index(c) for c in RGS_LABELS]
    onx = convert_sklearn(model, initial_types=[("features", FloatTensorType([None, x.shape[1]]))],
                          options={id(model.steps[-1][1]): {"zipmap": False}}, target_opset=17)
    args.output_dir.mkdir(parents=True, exist_ok=True)
    onnx_path = args.output_dir / "model.onnx"
    onnx_path.write_bytes(onx.SerializeToString())

    # Parity: scikit-learn vs ONNX Runtime on 20 spread-out rows.
    idx = np.linspace(0, len(x) - 1, 20).astype(int)
    expected = model.predict_proba(x[idx])[:, order]
    sess = ort.InferenceSession(str(onnx_path))
    out = sess.run(None, {"features": x[idx]})
    onnx_classes = list(model.classes_)
    got = np.asarray(out[1])[:, [onnx_classes.index(c) for c in RGS_LABELS]]
    max_diff = float(np.max(np.abs(got - expected)))
    if max_diff > TOLERANCE:
        raise SystemExit(f"ONNX parity failed: max diff {max_diff}")

    vectors = {
        "labels": RGS_LABELS, "tolerance": TOLERANCE, "onnx_max_diff": max_diff,
        "onnx_output_columns": onnx_classes,
        "rows": [{"features": x[i].tolist(), "expected_probabilities": expected[k].tolist(),
                  "expected_label": RGS_LABELS[int(np.argmax(expected[k]))]} for k, i in enumerate(idx)],
        "raw_rep": raw_rep_vector(args.root),
    }
    (args.output_dir / "parity_vectors.json").write_text(json.dumps(vectors))

    card = {
        "name": "gaitex_rgs_form_svm",
        "task": "Form of one resisted-gait-simulation repetition: correct, exaggerated knee/hip "
                "flexion, hip abduction, or stork (static hip).",
        "onnx_sha256": hashlib.sha256(onnx_path.read_bytes()).hexdigest(),
        "onnx_inputs": {"features": f"float32 [n, {x.shape[1]}]"},
        "onnx_outputs": {"label": "string [n]",
                         "probabilities": f"float32 [n, {len(onnx_classes)}], columns {onnx_classes}"},
        "labels": RGS_LABELS,
        "correct_label": "rgs_correct",
        "feature_names": names,
        "features": {
            "0..13": "knee_rehab.angle_features.rep_features(time_s, flexion_deg, thigh_deg, shank_deg) "
                     "on the rep's samples; angle from knee_angle.estimate_knee_angle_auto(method='known', "
                     "known_axis=(0,1,0)) run on the whole session (2 s standing window first).",
            f"14..{x.shape[1] - 1}": "knee_rehab.preprocess.extract_features on the rep's raw 12 channels "
                                    "(thigh ax ay az gx gy gz, shank ax ay az gx gy gz; m/s^2 and rad/s; "
                                    "after calibration), sample rate 50 Hz, one window = the whole rep.",
        },
        "sample_rate_hz": gx.POD_FS,
        "units": {"accel": "m/s^2", "gyro": "rad/s", "angles": "deg"},
        "mounting": "IMU +Y along the knee's flexion axis (pod -X), as documented for KB-021. The IMU "
                    "features depend on this; the angle features do not.",
        "cross_validation": {
            "scheme": "leave-one-subject-out, repetition level",
            "subjects": int(len(set(subj))), "reps": int(len(y)),
            "accuracy": raw["accuracy"],
            "macro_f1": float(np.mean([raw["per_class"][k]["f1"] for k in RGS_LABELS])),
            "false_accept_rate": raw["false_acceptance"]["rate"],
            "per_class_recall": {k: raw["per_class"][k]["recall"] for k in RGS_LABELS},
            "confusion_matrix": raw["confusion_matrix"],
        },
        "training_data": "GAITEX (Zenodo 15729056), healthy adults imitating foot-drop errors; pods "
                         "simulated from marker clusters (knee_rehab.gaitex.simulate_pods, mount y_strap).",
        "limits": [
            "Simulated pods, not recordings from our hardware: re-validate on real pod data (KB-043/050).",
            "Healthy adults imitating errors, not patients.",
            "Only this exercise (resisted gait simulation). Not squat or knee extension.",
            "Not a medical device; no clinical claim (KB-047).",
        ],
    }
    (args.output_dir / "model_card.json").write_text(json.dumps(card, indent=1))
    print(f"wrote {onnx_path} ({onnx_path.stat().st_size} B); ONNX parity max diff {max_diff:.2e}")
    print(f"LOSO accuracy {raw['accuracy']:.3f}, false accept {raw['false_acceptance']['rate']:.3f}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
