"""Read the model test output from the board and compare with tools/expected.json.

Usage: .venv/bin/python firmware/model_test_s3/tools/read_results.py /dev/ttyACM0
Sends 'r' to trigger a run, collects lines until DONE, prints a report and writes
tools/device_results.json.
"""
import json
import sys
import time
from pathlib import Path

import serial  # pyserial, installed with platformio

HERE = Path(__file__).resolve().parent


def main() -> int:
    port = sys.argv[1] if len(sys.argv) > 1 else "/dev/ttyACM0"
    expected = json.loads((HERE / "expected.json").read_text())
    cases, summary, raw = [], {}, []
    with serial.Serial(port, 115200, timeout=1) as ser:
        time.sleep(1.0)
        ser.reset_input_buffer()
        ser.write(b"r")
        deadline = time.time() + 60
        started = False
        while time.time() < deadline:
            line = ser.readline().decode(errors="replace").strip()
            if not line:
                continue
            raw.append(line)
            if line.startswith("BEGIN"):
                started, cases, summary = True, [], {}
            elif started and line.startswith("CASE,"):
                p = line.split(",")
                cases.append({"i": int(p[1]), "expected": int(p[2]), "got": int(p[3]),
                              "true": int(p[4]), "us": int(p[5]),
                              "proba": [float(v) for v in p[6:9]]})
            elif started and line.startswith("SUMMARY,"):
                for kv in line.split(",")[1:]:
                    k, _, v = kv.partition("=")
                    summary[k] = v
            elif started and line == "DONE":
                break
    if not cases:
        print("No results received. Raw output:")
        print("\n".join(raw[-20:]))
        return 1
    n = len(cases)
    match = sum(c["expected"] == c["got"] for c in cases)
    sk = expected["sklearn_class"]
    sk_match = sum(c["got"] == sk[c["i"]] for c in cases)
    proba_err = max(abs(a - b) for c in cases
                    for a, b in zip(c["proba"], expected["emlearn_proba"][c["i"]]))
    print(f"model: {expected['model']}  vectors: {n}")
    print(f"device == host emlearn class: {match}/{n}")
    print(f"device == host sklearn class: {sk_match}/{n}")
    print(f"max |device proba - host proba|: {proba_err:.6f}")
    print(f"device == true label (training windows, not accuracy): "
          f"{sum(c['got'] == c['true'] for c in cases)}/{n}")
    for k, v in summary.items():
        print(f"  {k}: {v}")
    out = {"cases": cases, "summary": summary, "parity_match": match, "count": n,
           "sklearn_match": sk_match, "max_proba_abs_err": proba_err}
    (HERE / "device_results.json").write_text(json.dumps(out, indent=1))
    return 0 if match == n else 2


if __name__ == "__main__":
    raise SystemExit(main())
