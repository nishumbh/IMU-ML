#!/usr/bin/env python3
"""Provision a knee pod over USB serial (bench path; NVS keys, see firmware/README.md).

The normal path is the phone app over BLE (GETINFO both pods, PROVISION both, see
firmware/README.md "First connection"). This tool is the bench fallback: it writes the
same NVS keys with `KPOD set` lines. Secrets (PMK, LMK) are never printed.

Examples (run from the repo root, with the venv that has pyserial):
  python firmware/knee_pod_s3/tools/provision.py status --port /dev/ttyACM0
  python firmware/knee_pod_s3/tools/provision.py show-passkey --port /dev/ttyACM0
  python firmware/knee_pod_s3/tools/provision.py pod --port /dev/ttyACM0 --role thigh \\
      --channel 1 --peer-mac 24:6F:28:AA:BB:02 --pair-file ~/knee_pod/pair.json
  python firmware/knee_pod_s3/tools/provision.py pod --port /dev/ttyACM1 --role shank \\
      --channel 1 --peer-mac 24:6F:28:AA:BB:01 --pair-file ~/knee_pod/pair.json

--pair-file holds the ESP-NOW PMK/LMK (secrets, created once with mode 600 from a CSPRNG
and reused for both pods). Keep it outside the repository. `ble_share.py provision
--shank-mac ... --pair-file F` writes the same format.
"""
import argparse
import json
import os
import re
import secrets
import sys
import time


def load_or_create_pair(path: str) -> dict:
    if os.path.exists(path):
        with open(path, encoding="utf-8") as fh:
            pair = json.load(fh)
        if len(bytes.fromhex(pair["pmk"])) != 16 or len(bytes.fromhex(pair["lmk"])) != 16:
            raise SystemExit("pair file has wrong key lengths")
        return pair
    pair = {"pmk": secrets.token_hex(16), "lmk": secrets.token_hex(16)}
    fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    with os.fdopen(fd, "w", encoding="utf-8") as fh:
        json.dump(pair, fh)
    print(f"created {path} (mode 600): ESP-NOW keys, keep it out of git")
    return pair


class Pod:
    def __init__(self, port: str, baud: int = 115200):
        import serial  # pyserial

        self.ser = serial.Serial(port, baud, timeout=0.2)
        time.sleep(0.5)
        self.ser.reset_input_buffer()

    def send(self, line: str, wait: float = 0.6) -> list[str]:
        self.ser.write((line + "\n").encode("ascii"))
        end = time.time() + wait
        out = []
        while time.time() < end:
            raw = self.ser.readline().decode("utf-8", "replace").strip()
            if raw:
                out.append(raw)
        return out

    def close(self) -> None:
        self.ser.close()


def cmd_status(args) -> int:
    pod = Pod(args.port)
    for line in pod.send("KPOD status", 1.0):
        print(line)
    pod.close()
    return 0


def cmd_show_passkey(args) -> int:
    """Prints this pod's 6-digit BLE pairing passkey (KPOD show-passkey; thigh or shank, each
    has its own, created at boot when BLE starts). Keep it private."""
    pod = Pod(args.port)
    lines = pod.send("KPOD show-passkey", 1.0)
    pod.close()
    for line in lines:
        print(line)
    return 0 if any("passkey:" in line for line in lines) else 1


def cmd_pod(args) -> int:
    pair = load_or_create_pair(args.pair_file)
    mac = args.peer_mac.replace(":", "").lower()
    if not re.fullmatch(r"[0-9a-f]{12}", mac):
        raise SystemExit("peer-mac must be six hex bytes")
    settings = [
        ("role", args.role),
        ("channel", str(args.channel)),
        ("peer_mac", mac),
        ("pmk", pair["pmk"]),
        ("lmk", pair["lmk"]),
    ]
    pod = Pod(args.port)
    failed = False
    for name, value in settings:
        reply = pod.send(f"KPOD set {name} {value}", 0.4)
        ok = any("# OK" in r for r in reply)
        shown = value if name not in ("pmk", "lmk") else "<hidden>"
        print(f"set {name} {shown}: {'ok' if ok else 'FAILED ' + ' | '.join(reply)}")
        failed = failed or not ok
    for line in pod.send("KPOD status", 1.0):
        print(line)
    pod.close()
    if failed:
        return 1
    print("done. Power-cycle the pod to apply.")
    return 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    s = sub.add_parser("status", help="print NVS status and the pod MAC")
    s.add_argument("--port", required=True)
    s.set_defaults(func=cmd_status)
    k = sub.add_parser("show-passkey", help="print this pod's BLE pairing passkey (thigh or shank)")
    k.add_argument("--port", required=True)
    k.set_defaults(func=cmd_show_passkey)
    p = sub.add_parser("pod", help="write provisioning for one pod")
    p.add_argument("--port", required=True)
    p.add_argument("--role", choices=["thigh", "shank"], required=True)
    p.add_argument("--channel", type=int, default=1, help="Wi-Fi channel 1..13, same on both pods")
    p.add_argument("--peer-mac", required=True, help="MAC of the other pod (from status)")
    p.add_argument("--pair-file", required=True, help="ESP-NOW PMK/LMK JSON, created if missing")
    p.set_defaults(func=cmd_pod)
    args = ap.parse_args(argv)
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())
