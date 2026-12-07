"""Internal deck (rev 4): the middle layer of the pod, one per pod.

A 2 mm plate that drops into the body onto the support posts, keyed by the post
pegs. It does three jobs:
  * Its underside sits DECK_GAP above the tallest part on every module, so the
    board, IMU and SD module cannot lift off their pedestals (they are captured
    between pedestal and deck even if the tape lets go).
  * Its top carries the battery: rails along both X edges of the cell and a stop
    rib on its -Y edge. The battery door keeper pushes the cell onto the stop rib.
  * Two wire slots by the door let the battery lead and its slack pass down to the
    wiring bay.

Fit order: wire and seat the modules, drop the deck on its pegs, slide the cell in,
press the door in, snap the lid on. The lid underside sits just over the cell, so
the deck cannot come off its pegs with the lid on.

Print: bottom face on the bed (rails up), no supports.
"""
import build123d as bd
import common as C


def _box(size, center):
    return bd.Box(size[0], size[1], size[2]).moved(bd.Pos(*center))


def build_deck() -> bd.Part:
    z0, t = C.DECK_Z0, C.DECK_T
    dx = C.INT_X - 2 * C.DECK_CLEAR
    dy = C.INT_Y - 2 * C.DECK_CLEAR
    deck = _box((dx, dy, t), (0, 0, z0 + t / 2))
    deck = bd.fillet(deck.edges().filter_by(bd.Axis.Z), radius=max(C.CAVITY_R - C.DECK_CLEAR, 0.6))

    # Peg holes (through), one per support post.
    for x, y in C.DECK_POSTS:
        deck = deck - bd.Cylinder(C.DECK_PEG_D / 2 + C.FIT, t + 1.0).moved(
            bd.Pos(x, y, z0 + t / 2))

    # Wire slots beside the door keeper.
    for x, y in C.WIRE_SLOTS:
        slot = bd.SlotOverall(C.WIRE_SLOT[0], C.WIRE_SLOT[1])
        deck = deck - bd.extrude(slot, t + 1.0).moved(bd.Pos(x, y, z0 - 0.5))

    # Battery rails along both X edges of the cell, and the stop rib on its -Y edge.
    lx, ly = C.LIPO_CENTER
    z1 = z0 + t
    hzc = z1 + C.RAIL_H / 2 - 0.25
    hh = C.RAIL_H + 0.5                         # 0.5 mm into the deck so it fuses
    y_stop = ly - C.LIPO_W / 2 - C.FIT          # cell's -Y edge
    y_end = ly + C.LIPO_W / 2                   # rails stop at the cell's +Y edge
    rail_len = y_end - (y_stop - C.RAIL_T)
    for s in (1, -1):
        rx = lx + s * (C.LIPO_L / 2 + C.FIT + C.RAIL_T / 2)
        deck = deck + _box((C.RAIL_T, rail_len, hh), (rx, (y_end + y_stop - C.RAIL_T) / 2, hzc))
    deck = deck + _box((C.STOP_RIB_W, C.RAIL_T, hh), (lx, y_stop - C.RAIL_T / 2, hzc))

    deck.label = "internal_deck"
    deck.color = "#8f8f2f"
    return deck


if __name__ == "__main__":
    print(build_deck().bounding_box().size)
