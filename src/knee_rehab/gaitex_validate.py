"""KB-020: validate the knee-angle estimator on GAITEX with simulated pods.

For every trial (rgs, ng, gwo) the right thigh and shank pods are simulated from the
marker clusters (``gaitex.simulate_pods``) and run through ``knee_angle``. The
estimate is compared with two references, both zeroed on the same standing window:

* ``optical``: anatomical-marker knee flexion (independent of every IMU);
* ``opensim``: the dataset's IMU-driven OpenSim ``knee_angle_r``.

Conditions (estimator / simulated mounting):

* ``fixed/y_flexion``: the original fixed mode (``estimate_knee_angle``, sensor +Y is
  the flexion axis), the IMU mounted exactly as documented.
* ``known/y_flexion``: gravity-referenced known axis (``estimate_knee_angle_auto``,
  method ``known``), documented mounting.
* ``known/y_strap``: the same with strap and build error on each pod.
* ``pca/flat_random``: unknown mounting (GY-521 flat in the pod at any of 8 turns or
  flips, plus strap error); the axis from the trial's own movement.
* ``hinge/flat_random``: the same, with the Seel hinge fit.

Run:
    PYTHONPATH=src python -m knee_rehab.gaitex_validate --output-dir artifacts/gaitex_angle_validation
"""

from __future__ import annotations

import argparse
import json
import os
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import numpy as np
import pandas as pd

from knee_rehab import gaitex as gx
from knee_rehab.knee_angle import KneeAngleConfig, estimate_knee_angle, estimate_knee_angle_auto

CONDITIONS = (
    ("fixed", "y_flexion"),
    ("known", "y_flexion"),
    ("known", "y_strap"),
    ("pca", "flat_random"),
    ("hinge", "flat_random"),
)
EXERCISES = ("rgs", "ng", "gwo")


def _seed(subject: str) -> int:
    # Same mounting for every exercise of a subject (the pods stay on the leg).
    return sum(ord(c) * (i + 1) for i, c in enumerate(subject)) % (2**31)


def _segments(lab: np.ndarray) -> list[tuple[str, int, int]]:
    out, i = [], 0
    while i < len(lab):
        if lab[i]:
            j = i
            while j < len(lab) and lab[j] == lab[i]:
                j += 1
            out.append((lab[i], i, j))
            i = j
        else:
            i += 1
    return out


def evaluate_trial(subject: str, exercise: str, root: str) -> list[dict]:
    cfg = KneeAngleConfig()
    trial = gx.load_trial(subject, exercise, Path(root))
    cal_trial = None
    if exercise in gx.CALIBRATE_ON:
        try:
            cal_trial = gx.load_trial(subject, gx.CALIBRATE_ON[exercise], Path(root), with_ik=False)
        except (FileNotFoundError, gx.MissingMarkers):
            cal_trial = None
    rows = []
    for method, mount in CONDITIONS:
        pods = gx.simulate_pods(trial, seed=_seed(subject), mount=mount)
        t = pods.time_s
        standing = t <= cfg.standing_seconds
        refs = gx.references_at(trial, pods)
        opt_ok = refs.pop("optical_valid")
        sim_ok = pods.info["valid"]
        lab = gx.label_at(trial, t + pods.t0_s)
        note = ""
        try:
            if method == "fixed":
                est = estimate_knee_angle(t, pods.thigh, pods.shank, cfg).flexion_deg
            else:
                reuse = None
                if cal_trial is not None:
                    cpods = gx.simulate_pods(cal_trial, seed=_seed(subject), mount=mount)
                    _, reuse = gx.pods_angle(cal_trial, cpods, method)
                    note = f"axes from {gx.CALIBRATE_ON[exercise]}; "
                res, cal = gx.pods_angle(trial, pods, method, reuse=reuse)
                est, note = res.flexion_deg, note + "; ".join(cal.notes)
        except (ValueError, np.linalg.LinAlgError) as exc:
            rows.append({"subject": subject, "exercise": exercise, "method": method, "mount": mount,
                         "error": str(exc)})
            continue
        active = lab != ""
        if active.sum() < 100:
            active = np.ones_like(active)
        both = active & sim_ok & opt_ok
        agree = float("nan")
        if "opensim" in refs and both.sum() > 100:
            agree = float(np.corrcoef(refs["optical"][both], refs["opensim"][both])[0, 1])
        for ref_name, ref in refs.items():
            ok = active & sim_ok & (opt_ok if ref_name == "optical" else True)
            if ok.sum() < 100:
                continue
            ref = ref - ref[standing & sim_ok].mean()
            e = (est - ref)[ok]
            # Peak flexion per labelled rep or bout: what a range-of-motion log reports.
            peaks = [(est[a:b].max() - ref[a:b].max()) for _, a, b in _segments(lab)
                     if b - a > 25 and ok[a:b].all()]
            rows.append({
                "subject": subject, "exercise": exercise, "method": method, "mount": mount,
                "reference": ref_name,
                "rmse_deg": float(np.sqrt(np.mean(e**2))),
                "bias_deg": float(np.mean(e)),
                "mae_deg": float(np.mean(np.abs(e))),
                "corr": float(np.corrcoef(est[ok], ref[ok])[0, 1]),
                "peak_err_mean_deg": float(np.mean(peaks)) if peaks else float("nan"),
                "peak_err_abs_mean_deg": float(np.mean(np.abs(peaks))) if peaks else float("nan"),
                "ref_range_deg": float(np.ptp(ref[ok])),
                "n_segments": len(peaks),
                "valid_fraction": float(ok.sum() / max(1, active.sum())),
                "reference_agreement": agree,
                "gap_fraction": trial.gap_fraction,
                "duration_s": float(t[-1]),
                "note": note,
            })
    return rows


TRUSTED = "valid_fraction >= 0.8 and reference_agreement >= 0.9"


def summarise(df: pd.DataFrame, trusted_only: bool = False) -> pd.DataFrame:
    ok = df.dropna(subset=["rmse_deg"])
    if trusted_only:
        ok = ok.query(TRUSTED)
    g = ok.groupby(["reference", "exercise", "method", "mount"])
    out = g.agg(
        trials=("subject", "count"),
        rmse_median=("rmse_deg", "median"),
        rmse_p90=("rmse_deg", lambda x: float(np.percentile(x, 90))),
        bias_mean=("bias_deg", "mean"),
        corr_median=("corr", "median"),
        peak_abs_err_median=("peak_err_abs_mean_deg", "median"),
        ref_range_median=("ref_range_deg", "median"),
    ).reset_index()
    return out


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--root", type=Path, default=gx.DEFAULT_ROOT)
    ap.add_argument("--output-dir", type=Path, required=True)
    ap.add_argument("--exercises", default=",".join(EXERCISES))
    ap.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 2) - 2))
    args = ap.parse_args(argv)
    exercises = tuple(args.exercises.split(","))
    trials = gx.list_trials(args.root, exercises)
    args.output_dir.mkdir(parents=True, exist_ok=True)
    rows: list[dict] = []
    with ProcessPoolExecutor(args.jobs) as ex:
        futs = {ex.submit(evaluate_trial, s, e, str(args.root)): (s, e) for s, e in trials}
        for f, (s, e) in futs.items():
            try:
                rows.extend(f.result())
            except Exception as exc:  # a broken trial must not stop the run
                rows.append({"subject": s, "exercise": e, "error": repr(exc)})
            print(f"done {s} {e}", flush=True)
    df = pd.DataFrame(rows)
    df.to_csv(args.output_dir / "per_trial.csv", index=False)
    summ = summarise(df)
    summ.to_csv(args.output_dir / "summary.csv", index=False)
    trusted = summarise(df, trusted_only=True)
    trusted.to_csv(args.output_dir / "summary_trusted.csv", index=False)
    (args.output_dir / "results.json").write_text(json.dumps({
        "dataset": "GAITEX (Zenodo 15729056)",
        "trials": [f"{s}/{e}" for s, e in trials],
        "conditions": [f"{m}/{n}" for m, n in CONDITIONS],
        "errors": df[df.get("error").notna()].to_dict("records") if "error" in df else [],
        "trusted_rule": TRUSTED,
        "summary": summ.to_dict("records"),
        "summary_trusted": trusted.to_dict("records"),
    }, indent=1, default=float))
    with pd.option_context("display.width", 200, "display.max_columns", 20):
        print(summ.round(2).to_string(index=False))
        print("\ntrusted trials only:", TRUSTED)
        print(trusted.round(2).to_string(index=False))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
