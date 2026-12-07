"""Freeze the current CAD revision into tech/cad/revisions/<REVISION>/.

Copies every source (*.py), PRINT_NOTES.md and the whole out/ folder (STEP, STL,
3MF and the numbered print jobs), so any earlier iteration can be printed again or
diffed later. A frozen revision is never overwritten: bump REVISION in common.py
before starting the next iteration.

Run (after build_all.py):  .venv/bin/python tech/cad/freeze_revision.py
"""
import glob
import os
import shutil
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import common as C  # noqa: E402


def main() -> int:
    dest = os.path.join(HERE, "revisions", C.REVISION)
    if os.path.exists(dest):
        print(f"{dest} already exists: bump REVISION in common.py for a new iteration.")
        return 1
    os.makedirs(dest)
    for f in glob.glob(os.path.join(HERE, "*.py")) + [os.path.join(HERE, "PRINT_NOTES.md")]:
        shutil.copy2(f, dest)
    shutil.copytree(os.path.join(HERE, "out"), os.path.join(dest, "out"))
    print(f"froze {C.REVISION} -> {os.path.relpath(dest, os.getcwd())}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
