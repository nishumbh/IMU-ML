"""Shared parameters and component envelopes for the knee pods.

Units: millimetres. Pod-local frame used by every pod file:
  X  = across the leg, along the strap length (circumferential)   pod length 66
  Y  = along the leg axis, across the strap width                  pod width  60
  Z  = outward, from the magnet face (z = 0 at the bottom) up to the lid top

Design (rev 6: rev 5 with the PKCELL LP552035 cell and a parking spot for its plug). Earlier revisions are frozen, with
their own sources and exports, in tech/cad/revisions/<rev>/.
  * Every module (ESP32-C3-Zero, GY-521, microSD) has its header pins soldered on,
    pointing DOWN. Each module sits on a central pedestal, inset from the pin rows,
    over a wiring bay deep enough for the pins plus the wire joints at their tips.
    Corner guides outside each board's outline locate it; the pins and the wires
    hang down between them.
  * An internal deck (separate print, internal_deck.py) sits on support posts in
    the middle of the pod, keyed by pegs. Its underside sits just above the tallest
    module part, so it stops every module lifting off its pedestal. The battery
    slides on its top between guide rails and against a stop rib. Wire slots by the
    door let the battery lead pass down to the bay.
  * The button sits in a holder against its wall. The slide switch has no holder
    (rev 5): it is glued to the floor and -Y wall behind its lever slot.
  * The IMU moved from the lid pocket to the bay (its pins would have hung into the
    battery). The lid is now a plain 3 mm plate with the snap tabs and the arrow.
  * USB-C opening raised with the board (was z 6.8-11.8 in rev 3.1).
  * No screws: board, IMU and SD on foam tape or a dot of hot glue on their
    pedestals; snap lid; snap battery door; cells charge in an external charger.

Every envelope below is a deliberate over-estimate or a datasheet-style figure.
Anything not confirmed on the real part is marked VERIFY. Measure every marked
figure with calipers before printing; then edit this file and run build_all.py.
Snap fits depend on the printer and material: print one body and lid as a test
first, then tune SNAP_BUMP and BAT_DOOR_INTERFERENCE.
"""

REVISION = "rev6"

# ---------------------------------------------------------------- process ----
FIT = 0.2             # fit clearance added to every pocket / cavity (mm)
# Size margin for parts not yet measured: added on top of FIT to the board, cell,
# IMU and SD envelopes, so small datasheet-vs-real differences still fit.
MARGIN = 0.5          # per side, in X and Y
MARGIN_Z = 0.4        # on heights
WALL = 2.0            # wall thickness (>= 1.6 mm, i.e. 2 perimeters of 0.4 mm)
FLOOR = 3.2           # floor thickness: 1.6 mm under the 1.6 mm magnet pocket
LID_T = 3.0           # lid plate (rev 3.1: 4.8 with the IMU pocket; IMU now in the bay)
MIN_WALL = 1.6

# Comfort: no sharp edges against the leg or the band.
CORNER_R = 4.0        # outer vertical corner radius, body and lid
CAVITY_R = CORNER_R - WALL   # inner corner radius, keeps the 2 mm wall at the corners
LID_TOP_R = 1.5       # chamfer on the lid top edge (printed face-down, so a chamfer not a fillet)
BOTTOM_CHAMFER = 1.2  # skin-side bottom edge (a chamfer prints cleanly on the bed)
BAR_CHAMFER = 0.8     # long edges of the strap bars

# ------------------------------------------------------------ wiring bay -----
# Standard 2.54 mm male header soldered from the top: 2.5 mm plastic spacer plus a
# 6.0 mm pin under the PCB = 8.5 mm (VERIFY on the real headers). Wires are soldered
# to the pin tips and bent sideways, which takes WIRE_CLEAR more. Dupont female
# connectors on the pins need about 17 mm instead: raise HEADER_BELOW if you use them.
HEADER_BELOW = 8.5
WIRE_CLEAR = 1.0
MOD_BOTTOM_Z = FLOOR + HEADER_BELOW + WIRE_CLEAR     # 12.7: underside of every module PCB
MOD_PCB_T = 1.6       # thickest module PCB (GY-521, SD); C3-Zero is 1.2 (S3_T)
MOD_KEEP_TOP = 3.4    # parts and pin stubs above a module PCB (USB-C 3.2 tall)
PIN_ROW_W = 2.54      # header row width, one row along an edge
PED_INSET = 3.5       # pedestal inset from each module edge: clears the pin rows
GUIDE_T = 1.2         # corner guide wall
GUIDE_LEG = 3.0       # corner guide leg along each board edge
GUIDE_ABOVE = 1.0     # guide top above the PCB top

# ------------------------------------------------------------ internal deck --
DECK_GAP = 0.4        # module top keep-out to deck underside (captures the modules)
DECK_Z0 = MOD_BOTTOM_Z + MOD_PCB_T + MOD_KEEP_TOP + DECK_GAP   # 18.1 deck underside
DECK_T = 2.0
DECK_Z1 = DECK_Z0 + DECK_T                            # 20.1 deck top: battery slides on it
DECK_CLEAR = 1.0      # deck outline to cavity wall, each side
DECK_POST_D = 5.0     # support posts from the floor to the deck
DECK_PEG_D = 2.4      # locating peg on each post top, into a hole in the deck
DECK_PEG_H = 1.4
# Posts: kept clear of every module, guide and holder (asserted in assembly.py).
# Three of them stand under the middle of the deck, under the battery.
DECK_POSTS = [(-24.0, 17.0), (-24.0, -17.0), (-0.8, 14.0), (-3.5, -16.0),
              (15.0, -1.1), (24.0, -1.1), (27.0, 25.0)]
# Battery guides on the deck top: rails along both X edges of the cell, a stop rib
# on its -Y edge. The door keeper pushes the cell against the stop rib.
RAIL_T = 1.2
RAIL_H = 1.6
# Wire slots through the deck, beside the door keeper (battery lead and slack).
WIRE_SLOTS = [(-19.0, 23.0), (18.0, 23.0)]     # centres
WIRE_SLOT = (10.0, 4.0)                          # X, Y size

# ------------------------------------------------------------ interior -------
INT_X = 62.0          # cavity length, X (rev 3.1: 58; +4 for wiring)
INT_Y = 56.0          # cavity width, Y (rev 3.1: 54)
OUT_X = INT_X + 2 * WALL     # 66
OUT_Y = INT_Y + 2 * WALL     # 60

# ------------------------------------------------------------ components -----
# Waveshare ESP32-C3-Zero. The S3_* names are kept from rev 2 for the board envelope.
# 23.5 x 18 mm is the commonly listed size. VERIFY length, width, PCB thickness and
# USB-C height with calipers. Pins down into the bay; USB-C on the -X short edge
# (VERIFY), against the -X wall opening.
S3_L, S3_W, S3_T = 23.5 + 2 * MARGIN, 18.0 + 2 * MARGIN, 1.2   # 24.5 x 19 envelope
S3_KEEP_TOP = MOD_KEEP_TOP
BOARD_BOTTOM_Z = MOD_BOTTOM_Z
BOARD_CENTER = (-INT_X / 2 + S3_L / 2 + 0.5, 0.0)   # 0.5 mm from the -X wall
# C3-Zero pin rows run along both long (Y) edges.
BOARD_PIN_EDGES = ("+y", "-y")

# USB-C access opening in the -X wall, centred on the receptacle (1.6 above the PCB top).
USB_OPEN_W = 11.0     # along Y
USB_OPEN_H = 5.5
_usb_zc = BOARD_BOTTOM_Z + S3_T + 1.6
USB_OPEN_Z = (_usb_zc - USB_OPEN_H / 2, _usb_zc + USB_OPEN_H / 2)   # 12.75 .. 18.25
USB_OPEN_Y = 0.0

# GY-521 MPU6050 breakout: about 21 x 16 mm, 8-pin header along one long edge.
# Now in the bay (both pods), pins down. VERIFY size and which edge carries the pins.
MPU_L, MPU_W, MPU_H = 21.0 + 2 * MARGIN, 16.0 + 2 * MARGIN, MOD_PCB_T
IMU_CENTER = (16.0, 12.0)
IMU_PIN_EDGES = ("-y",)

# PKCELL LP552035 350 mAh LiPo: 5.5 x 20 x 35 mm (PKCELL table); one listing says
# 5.2 x 19.6 x 36, so the length uses 36. Long side along Y, lead end towards the
# +Y door, so the plug comes out first. VERIFY thickness with calipers. Keep the lead
# long so the cell slides out about 30 mm before it is unplugged (VERIFY).
LIPO_L, LIPO_W, LIPO_T = 20.0 + 2 * MARGIN, 36.0 + MARGIN, 5.5 + MARGIN_Z   # 21 x 36.5 x 5.9
LIPO_CENTER = (0.0, 0.0)
LIPO_Z = DECK_Z1      # the cell lies on the deck
STOP_RIB_W = LIPO_L + 2 * (FIT + RAIL_T)   # along X, joins the two rails
CAV_Z_TOP = LIPO_Z + LIPO_T + 0.2   # 26.2: underside of lid (cavity ceiling)
OUT_Z = CAV_Z_TOP + LID_T            # 29.2 total pod height above the magnet face

# ------------------------------------------------------ battery door ---------
BAT_SLOT_W = 51.5            # along X: wide enough for the cell and its plug side by side
BAT_SLOT_X = LIPO_CENTER[0]
BAT_SLOT_Z = (LIPO_Z - 0.2, CAV_Z_TOP)
BAT_DOOR_CLEAR = 0.2          # plug is this much smaller than the slot each side
BAT_DOOR_INTERFERENCE = 0.2   # snap bumps on the plug ends overlap the slot by this (VERIFY by test)
BAT_DOOR_FLANGE_T = 1.2
BAT_DOOR_FLANGE_MARGIN = 1.5  # flange overlap past the slot on each side
BAT_KEEPER_W = 20.0           # keeper block width along X
BAT_KEEPER_GAP = 8.0          # gap in the middle of the keeper for the cell's lead
BAT_NOTCH_W = 16.0            # fingernail notch, along X
BAT_NOTCH_DEPTH = 0.8         # into the wall from the outer face (leaves 1.2 mm locally)
BAT_NOTCH_H = 1.8             # along Z, ending at the flange bottom

# DFRobot MicroSD card module V1.0 (DFR0229): 20 x 28 mm (DFRobot wiki). Thigh only.
# Long side along X; card slot on the +X short edge, facing the +X wall; pins along the
# -X short edge, pointing down. VERIFY slot edge, pin edge and height on the real board.
SD_L, SD_W, SD_H = 28.0 + 2 * MARGIN, 20.0 + 2 * MARGIN, MOD_PCB_T
SD_CENTER = (INT_X / 2 - SD_L / 2 - 0.3, -INT_Y / 2 + FIT + GUIDE_T + SD_W / 2)
SD_PIN_EDGES = ("-x",)
SD_OPEN_W = 16.0
SD_OPEN_Z = (MOD_BOTTOM_Z + MOD_PCB_T - 0.8, MOD_BOTTOM_Z + MOD_PCB_T + 3.7)

# SS12D00 slide switch: about 12 x 5 x 7 mm envelope, lever through the -Y wall, legs
# pointing +Y into the cavity. Glued in place, no holder. VERIFY.
SW_L, SW_W, SW_H = 12.0, 5.0, 7.0
SW_CENTER = (-17.0, -INT_Y / 2 + SW_W / 2 + 0.3)
SW_LEVER_SLOT = (6.0, 4.0)  # width along X, height in Z
HOLDER_T = 1.6              # button holder walls

# 6x6 mm tactile button, plunger along +Y through the +Y wall, below the battery slot.
# Thigh only. BTN_H is the body depth along Y. VERIFY stem height and cap; a 6x6x9
# long-stem button reaches through the 2 mm wall.
BTN_L, BTN_W, BTN_H = 6.0, 6.0, 4.5
BTN_CENTER = (-17.0, INT_Y / 2 - BTN_H / 2)   # (x, y of body centre)
BTN_Z = 8.0                                   # plunger axis height
BTN_HOLE_D = 6.5

# RGB LED light pipe: 1.0 mm clear rod in a Ø1.3 bore through the -X end wall,
# level with the LED just above the board.
LED_PIPE_D = 1.3
LED_PIPE_Z = BOARD_BOTTOM_Z + S3_T + 1.0
LED_PIPE_Y = -8.0      # rev 4 had -6.0, which broke into the USB-C opening

# ------------------------------------------------------------- snap lid ------
SNAP_T = 1.2          # tab thickness (flex direction); 3 perimeters at 0.4 mm
SNAP_W = 8.0          # tab width along the wall
SNAP_L = 3.5          # tab length below the lid underside
SNAP_BUMP = 0.8       # bump height (outward); engages the pocket by SNAP_BUMP - 0.2 (VERIFY by test)
SNAP_BUMP_Z = (CAV_Z_TOP - 2.6, CAV_Z_TOP - 1.6)
SNAP_POCKET_Z = (CAV_Z_TOP - 2.8, CAV_Z_TOP - 1.4)
SNAP_POCKET_W = SNAP_W + 0.4
SNAP_TABS = [
    (+(INT_X / 2 - FIT - SNAP_T / 2), 12.0, "+x"),
    (-(INT_X / 2 - FIT - SNAP_T / 2), 12.0, "-x"),
    (-12.0, -(INT_Y / 2 - FIT - SNAP_T / 2), "-y"),
    (12.0, -(INT_Y / 2 - FIT - SNAP_T / 2), "-y"),
]

# ----------------------------------------------------------- strap bars ------
STRAP_W = 38.0              # 38 mm hook-and-loop elastic, about 2 x 60 cm
STRAP_GAP = 3.0             # gap between end wall and bar, X (band thickness plus slack; VERIFY)
STRAP_BAR_T = 3.0           # bar section, X and Z
STRAP_POST_W = 3.0          # posts joining bar to wall, along Y
STRAP_INNER = STRAP_W + 2.0 # clear width between the posts, Y (40)

# ------------------------------------------------------- magnets / plate ------
MAG_POS = [(0.0, -16.0), (0.0, 0.0), (0.0, 16.0)]
POD_MAG_D, POD_MAG_T = 6.2, 1.5
POD_MAG_POCKET = 1.6
PLATE_MAG_D, PLATE_MAG_T = 6.2, 1.0
PLATE_MAG_POCKET = 1.1

PLATE_T = 3.0
PLATE_W = 60.0        # width along Y (strap sits in the 38 mm band)
PLATE_CHORD = 90.0    # length along X measured as chord
PLATE_SLOT_X = 40.0   # slot centre, |X|
PLATE_SLOT_W = 5.0    # slot width in X (two layers of strap)
PLATE_SLOT_L = 40.0   # slot length in Y, for the 38 mm strap
R_THIGH = 80.0        # VERIFY: thigh radius at the strap (about 50 cm circumference)
R_SHANK = 65.0        # VERIFY: shank radius at the strap (about 41 cm circumference)

# --------------------------------------------------------- lid features ------
AXIS_ARROW_LEN = 14.0
AXIS_ARROW_W = 3.0
AXIS_ARROW_H = 0.6            # engraved depth into the lid top, over the IMU


def fit_size(length: float, width: float) -> tuple[float, float]:
    """Pocket size: component envelope plus the fit clearance on each side."""
    return length + FIT, width + FIT


# Stack-up and layout sanity (fails at import if the layers stop fitting).
assert LID_T - AXIS_ARROW_H >= MIN_WALL, "lid skin under arrow too thin"
assert LIPO_CENTER[0] - LIPO_L / 2 > -INT_X / 2 + SNAP_T + SNAP_BUMP, "cell hits the -X snap tab"
assert LIPO_CENTER[0] + LIPO_L / 2 + FIT + RAIL_T < INT_X / 2 - FIT - SNAP_T, "rail hits the +X snap tab"
assert BAT_SLOT_X + BAT_SLOT_W / 2 < INT_X / 2, "battery slot runs into the X walls"
assert SD_CENTER[0] + SD_L / 2 < INT_X / 2, "SD module outside the cavity"
assert SD_CENTER[1] - SD_OPEN_W / 2 > -OUT_Y / 2 + CORNER_R, "SD opening runs into the corner"
assert USB_OPEN_Z[1] < CAV_Z_TOP - 2.0, "USB opening reaches the lid"
assert BTN_Z + BTN_W / 2 + HOLDER_T < DECK_Z0, "button holder reaches the deck"
assert BTN_Z + BTN_HOLE_D / 2 < BAT_SLOT_Z[0] - BAT_DOOR_FLANGE_MARGIN - BAT_NOTCH_H, \
    "button bore runs into the door notch"
assert abs(LED_PIPE_Y - USB_OPEN_Y) - LED_PIPE_D / 2 - USB_OPEN_W / 2 >= MIN_WALL, \
    "light pipe bore runs into the USB-C opening"
assert FLOOR + SW_H < DECK_Z0, "switch reaches the deck"
# Parked battery plug (mated JST-PH lying flat) on the deck beside the cell, by the door.
PLUG_L, PLUG_W, PLUG_H = 6.5, 12.0, 5.0       # X, Y, Z (VERIFY)
PLUG_CENTER = (LIPO_CENTER[0] + LIPO_L / 2 + 6.0, 20.0)


def _overlap(a0, a1, b0, b1):
    return a0 < b1 and b0 < a1


# No deck peg hole may sit under a battery rail or the stop rib.
_rail_x0 = LIPO_CENTER[0] + LIPO_L / 2 + FIT
_rail_y = (LIPO_CENTER[1] - LIPO_W / 2 - FIT - RAIL_T, LIPO_CENTER[1] + LIPO_W / 2)
_hole_r = DECK_PEG_D / 2 + FIT
for _x, _y in DECK_POSTS:
    for _s in (1, -1):
        _rx = sorted((_s * _rail_x0, _s * (_rail_x0 + RAIL_T)))
        assert not (_overlap(_x - _hole_r, _x + _hole_r, *_rx)
                    and _overlap(_y - _hole_r, _y + _hole_r, *_rail_y)), \
            f"deck peg hole at {(_x, _y)} runs under a battery rail"
    assert not (_overlap(_x - _hole_r, _x + _hole_r, -STOP_RIB_W / 2, STOP_RIB_W / 2)
                and _overlap(_y - _hole_r, _y + _hole_r, _rail_y[0], _rail_y[0] + RAIL_T)), \
        f"deck peg hole at {(_x, _y)} runs under the stop rib"
assert PLUG_CENTER[0] + PLUG_L / 2 < BAT_SLOT_X + BAT_SLOT_W / 2, "plug cannot come out of the slot"
assert 2 * PED_INSET < min(S3_W, MPU_W, SD_W) - 4.0, "pedestals too narrow"

# ---------------------------------------------------- printed supports -------
# Break-away fins under the strap plate wings (the plate prints saddle top down, so
# the curved wings overhang). Fins run along Y; each fin top stops one layer below
# the wing, like a slicer support's top Z distance.
SUPPORT_Z_GAP = 0.2       # one 0.2 mm layer between fin top and wing
SUPPORT_XY_GAP = 0.5      # clearance to the saddle's vertical side face
SUPPORT_FIN_T = 0.8       # two 0.4 mm lines
SUPPORT_PITCH = 2.0       # fin spacing along X (1.2 mm unsupported between fins)
SUPPORT_BASE_T = 0.6      # base sheet tying the fins together, on the bed
