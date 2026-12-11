"""Shank pod body: the same tray as the thigh pod (rev 7 has one body for both pods)."""
from thigh_pod_body import build_body

if __name__ == "__main__":
    print(build_body(False).bounding_box().size)
