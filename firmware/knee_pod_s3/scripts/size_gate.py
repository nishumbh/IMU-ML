"""PlatformIO post-build gate: fail if firmware.bin does not fit the OTA slot.

Reads the ota_0 partition size from the board's partitions.csv and requires
bin size <= ota_0 size - margin (64 KiB by default, so the image can grow a bit
before it has to be cut). Prints the headroom on every build of the .bin.
Override the margin for a test with KP_SIZE_MARGIN=<bytes>.
"""
import os
from pathlib import Path

Import("env")  # noqa: F821  (PlatformIO SCons global)

MARGIN = int(os.environ.get("KP_SIZE_MARGIN", 64 * 1024))


def ota_slot_size(csv_path):
    for line in Path(csv_path).read_text().splitlines():
        line = line.split("#", 1)[0].strip()
        if not line:
            continue
        cols = [c.strip() for c in line.split(",")]
        if len(cols) >= 5 and cols[1] == "app" and cols[2] == "ota_0" and cols[0] == "ota_0":
            return int(cols[4], 0)
    raise ValueError(f"no ota_0 app partition in {csv_path}")


def check_size(source, target, env):  # noqa: ARG001
    bin_path = Path(str(target[0]))
    part = Path(env.subst("$PROJECT_DIR")) / env.GetProjectOption("board_build.partitions")
    slot = ota_slot_size(part)
    size = bin_path.stat().st_size
    limit = slot - MARGIN
    headroom = limit - size
    print(f"size gate [{env.subst('$PIOENV')}]: firmware.bin {size} B, ota_0 slot {slot} B, "
          f"margin {MARGIN} B, headroom {headroom} B ({headroom / 1024:.1f} KiB)")
    if size > limit:
        print("size gate: FAILED, the image is too close to (or over) the OTA slot")
        env.Exit(1)

env.AddPostAction("$BUILD_DIR/${PROGNAME}.bin", check_size)  # noqa: F821
