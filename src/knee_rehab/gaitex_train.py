"""KB-030: leave-one-subject-out form classifiers on GAITEX with simulated pods.

Tasks
-----
* ``rgs``: resisted gait simulation, one sample per labelled repetition, four classes
  (correct, flexion, abduction, stork). ``rgs_correct`` is the "correct form" class,
  so a false accept is an incorrect rep called correct.
* ``gait``: 2 s windows (1 s hop) of treadmill walking, normal (``ng_*``) vs knee
  orthosis locked at 0 deg (``gwo_*``). A gait-anomaly sanity check.

Features
--------
* ``angle``: ``angle_features.rep_features`` (knee flexion and segment tilts). Do not
  depend on the IMU mounting once the axes are calibrated.
* ``imu``: ``preprocess.extract_features`` on the 12 raw channels (both pods). These
  depend on the mounting; the pods are simulated with the documented mounting plus
  strap error (``y_strap``), as the app would see them.
* ``both``: the two together.

Pods are simulated with ``gaitex.simulate_pods(mount="y_strap")`` and the angle comes
from ``estimate_knee_angle_auto(method="known")``: the app's intended path.

Run:
    PYTHONPATH=src python -m knee_rehab.gaitex_train --output-dir artifacts/gaitex_form
"""

from __future__ import annotations

import argparse
import json
import os
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import numpy as np

from knee_rehab import gaitex as gx
from knee_rehab.angle_features import FEATURE_NAMES, rep_features
from knee_rehab.baseline import fit_loso
from knee_rehab.knee_angle import KneeAngleConfig, estimate_knee_angle_auto
from knee_rehab.preprocess import extract_features

RGS_LABELS = ("rgs_correct", "rgs_flexion", "rgs_abduction", "rgs_stork")
GAIT_LABELS = ("normal", "knee_locked")
WINDOW_S, HOP_S = 2.0, 1.0
SKIPPED: list[str] = []


def _seed(subject: str) -> int:
    return sum(ord(c) * (i + 1) for i, c in enumerate(subject)) % (2**31)


def _imu_features(chunk: np.ndarray) -> np.ndarray:
    f, _ = extract_features(chunk[None, :, :], gx.POD_FS)
    return f[0]


def trial_samples(subject: str, exercise: str, root: str) -> dict:
    """Angle and IMU features for each rep (rgs) or window (ng, gwo) of one trial."""
    trial = gx.load_trial(subject, exercise, Path(root), with_ik=False)
    pods = gx.simulate_pods(trial, seed=_seed(subject), mount="y_strap")
    t = pods.time_s
    reuse = None
    if exercise in gx.CALIBRATE_ON:
        # The knee hardly bends in this exercise: reuse the axes found on another trial.
        cal_trial = gx.load_trial(subject, gx.CALIBRATE_ON[exercise], Path(root), with_ik=False)
        _, reuse = gx.pods_angle(cal_trial, gx.simulate_pods(cal_trial, seed=_seed(subject), mount="y_strap"))
    res, _ = gx.pods_angle(trial, pods, "known", reuse=reuse)
    valid = pods.info["valid"]
    raw = np.hstack([pods.thigh, pods.shank])
    angle, imu, y = [], [], []
    if exercise == "rgs":
        for row in trial.labels.itertuples(index=False):
            m = (t + pods.t0_s >= row.start_s) & (t + pods.t0_s < row.end_s)
            if m.sum() < 25 or row.label not in RGS_LABELS or not valid[m].all():
                continue
            angle.append(rep_features(t[m], res.flexion_deg[m], res.thigh_deg[m], res.shank_deg[m]))
            imu.append(_imu_features(raw[m]))
            y.append(row.label)
    else:
        n, hop = int(WINDOW_S * gx.POD_FS), int(HOP_S * gx.POD_FS)
        cls = "normal" if exercise == "ng" else "knee_locked"
        for row in trial.labels.itertuples(index=False):
            idx = np.flatnonzero((t + pods.t0_s >= row.start_s) & (t + pods.t0_s < row.end_s))
            for a in range(0, len(idx) - n + 1, hop):
                sl = idx[a:a + n]
                if not valid[sl].all():
                    continue
                angle.append(rep_features(t[sl], res.flexion_deg[sl], res.thigh_deg[sl], res.shank_deg[sl]))
                imu.append(_imu_features(raw[sl]))
                y.append(cls)
    return {"subject": subject, "exercise": exercise, "angle": np.array(angle), "imu": np.array(imu),
            "y": np.array(y, dtype=object)}


def build(root: Path, exercises: tuple[str, ...], jobs: int) -> list[dict]:
    trials = gx.list_trials(root, exercises)
    out = []
    with ProcessPoolExecutor(jobs) as ex:
        futs = [(s, e, ex.submit(trial_samples, s, e, str(root))) for s, e in trials]
        for s, e, f in futs:
            try:
                r = f.result()
            except (gx.MissingMarkers, FileNotFoundError) as exc:
                SKIPPED.append(str(exc))
                print(f"skipped: {exc}", flush=True)
                continue
            if len(r["y"]):
                out.append(r)
            print(f"features {r['subject']} {r['exercise']}: {len(r['y'])}", flush=True)
    return out


def _stack(parts: list[dict]):
    angle = np.vstack([p["angle"] for p in parts])
    imu = np.vstack([p["imu"] for p in parts])
    y = np.concatenate([p["y"] for p in parts]).astype(str)
    subj = np.concatenate([[p["subject"]] * len(p["y"]) for p in parts])
    return {"angle": angle, "imu": imu, "both": np.hstack([angle, imu])}, y, subj


def run_task(name: str, parts: list[dict], labels: tuple[str, ...], correct: str, kinds=("rf", "svm")) -> dict:
    feats, y, subj = _stack(parts)
    results = {"task": name, "labels": list(labels), "correct_label": correct,
               "samples": int(len(y)), "subjects": sorted(set(subj)),
               "class_counts": {k: int((y == k).sum()) for k in labels}, "runs": {}}
    for fs, x in feats.items():
        for kind in kinds:
            report, _ = fit_loso(x, y, subj, list(labels), correct, kind=kind)
            raw = report["pooled"]["raw"]
            f1 = float(np.mean([raw["per_class"][k]["f1"] for k in labels]))
            per_subject = [f["metrics"]["raw"]["accuracy"] for f in report["folds"]]
            results["runs"][f"{fs}/{kind}"] = {
                "accuracy": raw["accuracy"], "macro_f1": f1,
                "false_accept_rate": raw["false_acceptance"]["rate"],
                "correct_recall": raw["per_class"][correct]["recall"],
                "per_class_recall": {k: raw["per_class"][k]["recall"] for k in labels},
                "confusion_matrix": raw["confusion_matrix"],
                "subject_accuracy_min": float(np.min(per_subject)),
                "subject_accuracy_median": float(np.median(per_subject)),
            }
            print(f"{name} {fs}/{kind}: acc {raw['accuracy']:.3f} macroF1 {f1:.3f} "
                  f"FA {raw['false_acceptance']['rate']:.3f}", flush=True)
    return results


def write_markdown(path: Path, tasks: list[dict]) -> None:
    lines = ["# GAITEX form classifiers (simulated pods, leave-one-subject-out)", ""]
    for t in tasks:
        lines += [f"## {t['task']}", "",
                  f"{t['samples']} samples from {len(t['subjects'])} subjects; classes {t['class_counts']}.",
                  f"Correct-form class: `{t['correct_label']}`.", "",
                  "| Features / model | Accuracy | Macro-F1 | False accept | Correct recall | Worst subject acc |",
                  "|---|---|---|---|---|---|"]
        for k, r in t["runs"].items():
            fa = "n/a" if r["false_accept_rate"] is None else f"{r['false_accept_rate']:.1%}"
            lines.append(f"| {k} | {r['accuracy']:.1%} | {r['macro_f1']:.3f} | {fa} | "
                         f"{r['correct_recall']:.1%} | {r['subject_accuracy_min']:.1%} |")
        lines.append("")
    lines += ["Pods simulated from GAITEX marker clusters (`gaitex.simulate_pods`, mount `y_strap`);",
              "angle from `estimate_knee_angle_auto(method=\"known\")`. Healthy adults imitating errors,",
              "not patients. Repetition-level LOSO; hyperparameters fixed in advance (baseline defaults).", ""]
    path.write_text("\n".join(lines))


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--root", type=Path, default=gx.DEFAULT_ROOT)
    ap.add_argument("--output-dir", type=Path, required=True)
    ap.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 2) - 2))
    args = ap.parse_args(argv)
    args.output_dir.mkdir(parents=True, exist_ok=True)
    parts = build(args.root, ("rgs", "ng", "gwo"), args.jobs)
    tasks = []
    rgs = [p for p in parts if p["exercise"] == "rgs"]
    if rgs:
        tasks.append(run_task("rgs (4-class form)", rgs, RGS_LABELS, "rgs_correct"))
    gait = [p for p in parts if p["exercise"] in ("ng", "gwo")]
    if len({p["exercise"] for p in gait}) == 2:
        tasks.append(run_task("gait (normal vs knee locked)", gait, GAIT_LABELS, "normal"))
    np.savez_compressed(args.output_dir / "features.npz", **{
        f"{p['subject']}__{p['exercise']}__{k}": p[k] for p in parts for k in ("angle", "imu", "y")})
    (args.output_dir / "results.json").write_text(json.dumps({
        "dataset": "GAITEX (Zenodo 15729056)", "angle_feature_names": list(FEATURE_NAMES),
        "skipped_trials": SKIPPED,
        "tasks": tasks}, indent=1))
    write_markdown(args.output_dir / "comparison.md", tasks)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
