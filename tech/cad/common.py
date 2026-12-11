"""Shared parameters and component envelopes for the knee pods.

Units: millimetres. Pod-local frame used by every pod file:
  X  = across the leg, along the strap length (circumferential)   pod length 42
  Y  = along the leg axis, across the strap width                  pod width  55.4
  Z  = outward, from the magnet face (z = 0 at the bottom) up to the lid top

Design (rev 8: rev 7 trimmed to what was built by hand, see the photos of the rev 7 print).
Rev 8.1: rev 8 with the USB-C opening in the -X wall moved 3 mm toward the wall centre (+Y).
  * Stack: the ESP32-C3-Zero on top, the GY-521 IMU loose on the floor under it, a
    header gap (STACK_GAP) between the two PCBs for the wire joints. No posts and no
    pedestal: the ESP rests on a small L-shaped ledge on the -X and -Y walls (it sits
    in that corner, USB-C at -X). The ESP has no headers; wires go to its pads.
  * Battery: PKCELL LP552035 flat on the floor right beside the stack (+Y side), long
    side along X. Its plug lies on the floor on the +X side of the stack.
  * Switch: SS12D00 at the top of the +X wall, beside the ESP's free end. Its lever
    leaves through a notch open at the wall's rim; the switch drops in from the top,
    sits on a small ledge, and the lid closes over it. The plug lies below it.
  * Lid: a plain snap-on plate with four snap tabs (two on the +X/-X walls, two on the
    +Y wall) and a 3 mm window over the ESP's RGB LED.
  * USB-C of the ESP reaches out through the -X wall (opening centred on the connector).
  * Both pods use this one body and one lid. The shank stubs import the same builder.

What changed from rev 7 (42 x 55.9 x 24.6):
  * Footprint 42 x 55.9 -> 42 x 48.9: the switch's floor band is gone and the battery
    sits right beside the stack. Height same.
  * Removed: the four ESP posts and the IMU pedestal.
  * Added: an L-shaped ESP ledge on the -X/-Y walls, the switch notch and its ledge at
    the top of the +X wall. The -Y snap tabs moved to the +Y wall.

Every envelope below is a deliberate over-estimate or a datasheet-style figure.
Anything not confirmed on the real part is marked VERIFY. Measure every marked
figure with calipers before printing; then edit this file and run build_all.py.
Snap fits depend on the printer and material: print one body and lid as a test
first, then tune SNAP_BUMP.
"""

REVISION = "rev8.1"

# ---------------------------------------------------------------- process ----
FIT = 0.2             # fit clearance added to every pocket / cavity (mm)
# Size margin for parts not yet measured: added on top of FIT to the board and cell
# envelopes, so small datasheet-vs-real differences still fit.
MARGIN = 0.5          # per side, in X and Y
MARGIN_Z = 0.4        # on heights
WALL = 2.0            # wall thickness (>= 1.6 mm, i.e. 2 perimeters of 0.4 mm)
FLOOR = 3.2           # floor thickness: 1.6 mm under the 1.6 mm magnet pocket
LID_T = 3.0           # lid plate
MIN_WALL = 1.6

# Comfort: no sharp edges against the leg or the band.
CORNER_R = 4.0        # outer vertical corner radius, body and lid
CAVITY_R = CORNER_R - WALL   # inner corner radius, keeps the 2 mm wall at the corners
LID_TOP_R = 1.5       # chamfer on the lid top edge (printed face-down, so a chamfer not a fillet)
BOTTOM_CHAMFER = 1.5  # skin-side bottom edge, first leg (prints on the bed)
BOTTOM_CHAMFER_V = 1.2  # second leg: steeper than 45 deg from vertical, no overhang
LID_TOP_V = 1.2       # lid top edge, second leg (face-down print: steeper than 45 deg)
BAR_CHAMFER = 0.8     # long edges of the strap bars

# ------------------------------------------------------------ components -----
# Waveshare ESP32-C3-Zero: 23.5 x 18 x 1.2 mm PCB (VERIFY). USB-C on the -X short
# edge, header pins along both long edges (along X). Envelope 24.5 x 19.
S3_L, S3_W, S3_T = 23.5 + 2 * MARGIN, 18.0 + 2 * MARGIN, 1.2
S3_LED = (-8.0, 5.0)  # RGB LED position on the board, from its centre (VERIFY)
ESP_PIN_DOWN = 6.0    # pin tip below the ESP PCB underside, if headers are fitted (VERIFY)
# Rev 8: the built pod has no headers on the ESP (wires soldered to its castellated
# pads from the top), so its edges can rest on a wall ledge.
ESP_HEADERS = False
MOD_KEEP_TOP = 3.4    # parts above a PCB top (USB-C 3.2 tall) (VERIFY)

# GY-521 MPU6050 breakout: 21 x 16 x 1.6 mm, 8-pin header on one long edge (VERIFY).
# Envelope 22 x 17, turned so its long side runs along Y and its pins on the -X edge.
MPU_L, MPU_W, MPU_H = 21.0 + 2 * MARGIN, 16.0 + 2 * MARGIN, 1.6
IMU_PIN_UP = 2.5      # pin tip above the IMU PCB top (VERIFY)
IMU_PIN_EDGE = "-x"   # IMU header edge (VERIFY the IMU's X axis before the arrow is cut)

# ------------------------------------------------------------ wiring stack ---
# Standard 2.54 mm male header: 2.5 mm plastic under the IMU (it sits on its pedestal),
# pins up through the board. Between the two PCBs the gap holds both pin rows and the
# wire joints: STACK_GAP = 8.5 (header, as in rev 6) + 1.0 (wire clearance).
HEADER_SPACER = 2.5   # plastic under the IMU, sits on the floor pedestal (VERIFY)
HEADER_BELOW = 8.5    # rev 6 header allowance (2.5 plastic + 6 pin)
WIRE_CLEAR = 1.0
STACK_GAP = HEADER_BELOW + WIRE_CLEAR   # 9.5: IMU PCB top to ESP PCB underside
PIN_ROW_W = 2.54      # header row width, one row along an edge

# Stack heights (z = 0 magnet face)
IMU_Z0 = FLOOR + HEADER_SPACER                   # 5.7: IMU underside
IMU_TOP = IMU_Z0 + MPU_H                         # 7.3
ESP_Z0 = IMU_TOP + STACK_GAP                     # 16.8: ESP underside (BOARD_BOTTOM_Z)
ESP_TOP = ESP_Z0 + S3_T                          # 18.0
BOARD_BOTTOM_Z = ESP_Z0

# ---------------------------------------------------------------- planform ---
# Cavity: X = battery length + clearance. Y = stack + gap + battery (rev 8: the switch
# moved up to the +Y wall top, so its floor band is gone).
LIPO_L, LIPO_W, LIPO_T = 36.0 + MARGIN, 20.0 + 2 * MARGIN, 5.5 + MARGIN_Z   # 36.5 x 21 x 5.9
INT_X = LIPO_L + 2 * 0.75                       # 38.0
SW_L, SW_D, SW_H = 12.0, 6.0, 6.0               # switch: length (along Y), depth (X), height (VERIFY)
STACK_GAP_Y = 1.0                               # clearance between stack and battery
# The +0.5 keeps the battery's corners clear of the 2 mm cavity corner radius.
INT_Y = FIT + MPU_L + STACK_GAP_Y + LIPO_W + FIT + 0.5   # 44.9
OUT_X = INT_X + 2 * WALL                        # 42.0
OUT_Y = INT_Y + 2 * WALL                        # 48.9

# Y bands, from the -Y wall: stack, battery.
STACK_Y0 = -INT_Y / 2 + FIT                     # -22.25
STACK_Y1 = STACK_Y0 + MPU_L                     # -0.25 (IMU is the longest stack part along Y)
BAT_Y0 = STACK_Y1 + STACK_GAP_Y                 # 0.75
# Stack: the ESP sits in the -X/-Y corner, 0.8 mm off both walls (USB-C end at -X).
ESP_WALL_GAP = 0.8    # ESP edge to the -X and -Y walls (clears the 2 mm corner radius)
STACK_CX = -INT_X / 2 + ESP_WALL_GAP + S3_L / 2  # -5.95
STACK_CY = STACK_Y0 + MPU_L / 2                 # -11.25 (IMU centre)
ESP_CY = -INT_Y / 2 + ESP_WALL_GAP + S3_W / 2   # -12.15
BOARD_CENTER = (STACK_CX, ESP_CY)
IMU_CENTER = (STACK_CX, STACK_CY)

# ESP ledge (rev 8, replaces the posts and the IMU pedestal): an L-shaped shelf on the
# -X and -Y walls, top at the ESP underside, under the ESP's USB end and its -Y edge.
# A steep chamfer under it, so it prints without support. The IMU lies loose on the
# floor (on its header plastic) under the ESP; hot glue or foam tape holds both.
LEDGE_W = 2.0         # from the inner wall (the board overlaps it by 1.2 mm)
LEDGE_T = 1.2         # flat part, before the chamfer under it
LEDGE_DROP = 1.5      # chamfer height / ledge width: 34 deg from vertical, prints unsupported

# Battery: flat on the floor, long side along X, right beside the stack.
LIPO_CENTER = (0.0, BAT_Y0 + LIPO_W / 2)
LIPO_Z = FLOOR
CAV_Z_TOP = ESP_TOP + MOD_KEEP_TOP + 0.2        # 21.6: underside of the lid
OUT_Z = CAV_Z_TOP + LID_T                       # 24.6 total pod height above the magnet face

# JST-PH plug (mated, lying flat): on the floor beside the stack on the +X side.
PLUG_L, PLUG_W, PLUG_H = 6.5, 12.0, 5.0         # X, Y, Z (VERIFY)
PLUG_CENTER = (10.25, STACK_Y0 + 2.0 + PLUG_W / 2)

# Switch (rev 8): up at the top of the +X wall, beside the ESP's free end, long side
# along Y (it stays out of the battery's lift-out path). It drops in from the top,
# lever out through a notch open at the wall's rim; it sits on a small ledge and the
# lid closes over it. The battery plug lies on the floor below it.
SW_Z0 = CAV_Z_TOP - SW_H                        # 15.6: switch underside
SW_CENTER = (INT_X / 2 - FIT - SW_D / 2, STACK_Y0 + 1.0 + SW_L / 2)   # (15.8, -15.25)
SW_LEVER_SLOT = (6.0, 4.0)  # notch width along X, depth from the rim (lever at mid-height)
SW_LEDGE_W = 2.0            # shelf under the switch, from the +X inner wall

# USB-C access opening in the -X wall, centred on the receptacle (on the ESP top).
USB_OPEN_W = 11.0     # along Y
USB_OPEN_Z = (ESP_TOP - 0.6, ESP_TOP + 3.2)     # 17.4 .. 21.2 (VERIFY)
USB_OPEN_SHIFT = 3.0  # rev 8.1: opening moved 3 mm toward the wall centre (+Y) to meet the built ESP
USB_OPEN_Y = ESP_CY + USB_OPEN_SHIFT            # -9.15

# RGB LED window in the lid, over the ESP LED.
LED_WIN_D = 3.0
LED_WIN = (STACK_CX + S3_LED[0], ESP_CY + S3_LED[1])

# ------------------------------------------------------------- snap lid ------
SNAP_T = 1.2          # tab thickness (flex direction); 3 perimeters at 0.4 mm
SNAP_W = 8.0          # tab width along the wall
SNAP_L = 3.5          # tab length below the lid underside
SNAP_BUMP = 0.8       # bump height (outward); engages the pocket (VERIFY by test)
SNAP_BUMP_Z = (CAV_Z_TOP - 2.6, CAV_Z_TOP - 1.6)
SNAP_POCKET_Z = (CAV_Z_TOP - 2.8, CAV_Z_TOP - 1.4)
SNAP_POCKET_W = SNAP_W + 0.4
SNAP_TABS = [
    (+(INT_X / 2 - FIT - SNAP_T / 2), 12.0, "+x"),
    (-(INT_X / 2 - FIT - SNAP_T / 2), 12.0, "-x"),
    (-12.0, +(INT_Y / 2 - FIT - SNAP_T / 2), "+y"),   # rev 8: on the +Y wall, the
    (12.0, +(INT_Y / 2 - FIT - SNAP_T / 2), "+y"),    # ESP now runs along the -Y wall
]

# ----------------------------------------------------------- strap bars ------
STRAP_W = 38.0              # 38 mm hook-and-loop elastic, about 2 x 60 cm
STRAP_GAP = 3.0             # gap between end wall and bar, X (band thickness plus slack; VERIFY)
STRAP_BAR_T = 3.0           # bar section, X and Z
STRAP_POST_W = 3.0          # posts joining bar to wall, along Y
STRAP_INNER = STRAP_W + 2.0 # clear width between the posts, Y (40)

# ------------------------------------------------------- magnets / plate ------
MAG_POS = [(0.0, -16.0), (0.0, 0.0), (0.0, 16.0)]   # 3 along the long (Y) edge
POD_MAG_D, POD_MAG_T = 6.2, 1.5
POD_MAG_POCKET = 1.6
PLATE_MAG_D, PLATE_MAG_T = 6.2, 1.0
PLATE_MAG_POCKET = 1.1

PLATE_T = 3.0
PLATE_W = 60.0        # width along Y (strap sits in the 38 mm band); pod is 55.4 wide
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


# ------------------------------------------------- layout sanity (asserts) ---
# Fails at import if the layers stop fitting.
assert LID_T - AXIS_ARROW_H >= MIN_WALL, "lid skin under arrow too thin"
assert STACK_GAP - ESP_PIN_DOWN - IMU_PIN_UP >= 0.9, "no room for wire joints between the pin tips"
assert WALL >= MIN_WALL, "wall too thin"
# Stack and battery stay inside the cavity.
assert STACK_CX - S3_L / 2 >= -INT_X / 2 + 0.4, "ESP runs into the -X wall"
assert STACK_CX + S3_L / 2 <= INT_X / 2, "ESP runs into the +X wall"
assert LIPO_CENTER[0] - LIPO_L / 2 > -INT_X / 2 + 0.5 and LIPO_CENTER[0] + LIPO_L / 2 < INT_X / 2 - 0.5, \
    "battery runs into the X walls"
assert LIPO_CENTER[1] - LIPO_W / 2 >= STACK_Y1 + STACK_GAP_Y - 1e-9, "battery runs into the stack"
assert LIPO_CENTER[1] + LIPO_W / 2 <= INT_Y / 2, "battery runs into the +Y wall"
# Switch at the top of the +X wall: beside the ESP, out of the battery band, over the plug.
assert SW_CENTER[0] - SW_D / 2 > STACK_CX + S3_L / 2 + 0.5, "switch hits the ESP"
assert SW_CENTER[1] + SW_L / 2 < BAT_Y0 - 0.5, "switch is over the battery"
assert SW_Z0 - LEDGE_T - LEDGE_DROP * SW_LEDGE_W > PLUG_H + FLOOR + 1.0, "switch ledge reaches the plug"
# Battery plug on the floor, clear of the stack and of the battery.
assert PLUG_CENTER[0] - PLUG_L / 2 > STACK_CX + S3_L / 2, "plug sits on the stack"
assert PLUG_CENTER[0] + PLUG_L / 2 < INT_X / 2 - 0.5, "plug runs into the +X wall"
assert PLUG_CENTER[1] + PLUG_W / 2 < BAT_Y0, "plug runs into the battery"
# ESP ledge: the ESP must be header-free to sit on it, and the board must overlap it.
assert not ESP_HEADERS, "an ESP with headers needs posts, not a wall ledge"
assert LEDGE_W - ESP_WALL_GAP >= 1.0, "ESP overlaps the ledge by less than 1 mm"
assert ESP_Z0 - LEDGE_T - LEDGE_DROP * LEDGE_W > IMU_TOP + IMU_PIN_UP, "ESP ledge reaches the IMU pins"
assert ESP_CY - S3_W / 2 >= -INT_Y / 2 + 0.4 and ESP_CY + S3_W / 2 <= STACK_Y1 + STACK_GAP_Y, \
    "ESP leaves the stack band"
# USB opening stays under the lid and beside the connector.
assert USB_OPEN_Z[1] < CAV_Z_TOP - 0.3, "USB opening reaches the lid"
# LED window clear of the axis arrow (arrow runs along X over the IMU, width AXIS_ARROW_W).
assert abs(LED_WIN[1] - STACK_CY) - LED_WIN_D / 2 > AXIS_ARROW_W / 2 + 0.5, "LED window hits the arrow"
# Snap tabs hang well above the battery; X tabs clear of the ESP and the switch.
assert SNAP_TABS and CAV_Z_TOP - SNAP_L > LIPO_Z + LIPO_T + 2.0, "snap tabs reach the parts"
for _x, _y, _n in SNAP_TABS:   # +Y tabs clear of the switch, X tabs clear of the ESP
    if _n[1] == "x":
        assert _y - SNAP_W / 2 > max(ESP_CY + S3_W / 2, SW_CENTER[1] + SW_L / 2) + 0.5, \
            "snap tab hits the ESP or the switch"

# ---------------------------------------------------- printed supports -------
# Break-away fins under the strap plate wings (the plate prints saddle top down, so
# the curved wings overhang). The pod body and lid need no supports; only the plate.
SUPPORT_Z_GAP = 0.2       # one 0.2 mm layer between fin top and wing
SUPPORT_XY_GAP = 0.5      # clearance to the saddle's vertical side face
SUPPORT_FIN_T = 0.8       # two 0.4 mm lines
SUPPORT_PITCH = 2.0       # fin spacing along X (1.2 mm unsupported between fins)
SUPPORT_BASE_T = 0.6      # base sheet tying the fins together, on the bed
