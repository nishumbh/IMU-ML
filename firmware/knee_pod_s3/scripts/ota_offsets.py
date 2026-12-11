"""Make `pio run -t upload` flash to the offsets in partitions.csv.

The Arduino core hard-codes boot_app0.bin at 0xe000 and the platform puts the app at
0x10000 (the default table). Our A/B table has otadata at 0x10000 and ota_0 at 0x20000,
so the stock upload overwrites otadata with the app, erases the last NVS page at 0xe000,
and the board then finds no bootable app. This post-script rewrites both offsets from
partitions.csv. (Flashed by hand on node 2, 2026-12-09, before this existed.)
"""
Import("env")  # noqa: F821  (SCons)
import os


def _offsets(path):
    out = {}
    with open(path) as f:
        for line in f:
            line = line.split("#", 1)[0].strip()
            if not line:
                continue
            name, _typ, sub, off = [c.strip() for c in line.split(",")[:4]]
            out[sub] = hex(int(off, 0))
            out[name] = hex(int(off, 0))
    return out


part = os.path.join(env.subst("$PROJECT_DIR"), env.GetProjectOption("board_build.partitions"))
offs = _offsets(part)
app, otadata = offs["ota_0"], offs["ota"]

env.Replace(ESP32_APP_OFFSET=app)
flags = list(env.get("UPLOADERFLAGS", []))
flags = [otadata if str(f).lower() == "0xe000" else f for f in flags]
env.Replace(UPLOADERFLAGS=flags)
env.Replace(FLASH_EXTRA_IMAGES=[(otadata if o.lower() == "0xe000" else o, p)
                                for o, p in env.get("FLASH_EXTRA_IMAGES", [])])
print(f"ota offsets: app {app}, boot_app0/otadata {otadata} (from {os.path.basename(part)})")
