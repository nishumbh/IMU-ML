"""Shared parameters and component envelopes for the knee pods.

Units: millimetres. Pod-local frame used by every pod file:
  X  = across the leg, along the strap length (circumferential)   pod length 42
  Y  = along the leg axis, across the strap width                  pod width  55.4
  Z  = outward, from the magnet face (z = 0 at the bottom) up to the lid top

Design (rev 7: a small pod, the parts stacked and wired by hand).
  * Stack: the ESP32-C3-Zero on top, the GY-521 IMU underneath, a header gap
    (STACK_GAP) between the two PCBs for the wire joints. The IMU sits on a
    floor pedestal. The ESP has no pedestal: it rests on four printed posts at its
    corners (the IMU is narrower than the ESP, so the posts stand clear of it).
    Every pin and wire lives in the gap, nothing is held in it except the posts.
  * Battery: PKCELL LP552035 lies flat on the floor beside the stack, long side
    along the stack's long edge (X). Its plug lies on the floor between the stack
    and the battery, on the +X side of the stack, reachable from the open top.
  * Switch: SS12D00 on the floor in front of the stack, in the middle of the stack
    (X), its lever out through the -Y wall.
  * Lid: a plain snap-on plate with four snap tabs and a 3 mm window over the ESP's
    RGB LED. The battery is changed by lifting the lid; there is no battery door,
    no internal deck, no SD card, no button and no light pipe.
  * USB-C of the ESP reaches out through the -X wall (opening centred on the
    connector).
  * Both pods use this one body and one lid. The shank stubs import the same
    builder.

What changed from rev 6 (66 x 60 x 29.2):
  * Footprint 66 x 60 -> 42 x 55.4. Height 29.2 -> 24.6 (see the notes in
    PRINT_NOTES.md: two stacked boards with a header gap set the height).
  * Removed: internal deck and its posts, battery door and keeper, wire slots,
    microSD bay and card opening, button holder and button, light pipe.
  * Added: four ESP posts, a window over the RGB LED, battery and switch on the floor.
  * Strap plate: same concept and magnet positions. Its saddle follows the new
    footprint automatically. Hook-and-loop strap bars kept (they fit).

Every envelope below is a deliberate over-estimate or a datasheet-style figure.
Anything not confirmed on the real part is marked VERIFY. Measure every marked
figure with calipers before printing; then edit this file and run build_all.py.
Snap fits depend on the printer and material: print one body and lid as a test
first, then tune SNAP_BUMP.
"""

REVISION = "rev7"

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
ESP_PIN_DOWN = 6.0    # pin tip below the ESP PCB underside (VERIFY)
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
PED_INSET = 3.5       # pedestal inset from each IMU edge: clears the pin row

# Stack heights (z = 0 magnet face)
IMU_Z0 = FLOOR + HEADER_SPACER                   # 5.7: IMU underside
IMU_TOP = IMU_Z0 + MPU_H                         # 7.3
ESP_Z0 = IMU_TOP + STACK_GAP                     # 16.8: ESP underside (BOARD_BOTTOM_Z)
ESP_TOP = ESP_Z0 + S3_T                          # 18.0
BOARD_BOTTOM_Z = ESP_Z0

# ---------------------------------------------------------------- planform ---
# Cavity: X = battery length + clearance. Y = switch + gap + stack + gap + battery.
LIPO_L, LIPO_W, LIPO_T = 36.0 + MARGIN, 20.0 + 2 * MARGIN, 5.5 + MARGIN_Z   # 36.5 x 21 x 5.9
INT_X = LIPO_L + 2 * 0.75                       # 38.0
SW_L, SW_D, SW_H = 12.0, 6.0, 6.0               # switch: X length, Y depth, Z height (VERIFY)
STACK_GAP_Y = 1.0                               # clearance between the Y bands
# The +0.5 keeps the battery's corners clear of the 2 mm cavity corner radius.
INT_Y = FIT + SW_D + STACK_GAP_Y + MPU_L + STACK_GAP_Y + LIPO_W + FIT + 0.5   # 51.9
OUT_X = INT_X + 2 * WALL                        # 42.0
OUT_Y = INT_Y + 2 * WALL                        # 55.4

# Y bands, from the -Y wall: switch, stack, battery.
SW_Y0 = -INT_Y / 2 + FIT
STACK_Y0 = SW_Y0 + SW_D + STACK_GAP_Y           # -18.5
STACK_Y1 = STACK_Y0 + MPU_L                     # 3.5 (IMU is the longest stack part along Y)
BAT_Y0 = STACK_Y1 + STACK_GAP_Y                 # 4.5
# Stack centre: the ESP's -X end sits 0.5 mm from the -X wall (USB-C end).
STACK_CX = -INT_X / 2 + 0.5 + S3_L / 2          # -6.25
STACK_CY = STACK_Y0 + MPU_L / 2                 # -7.5
BOARD_CENTER = (STACK_CX, STACK_CY)
IMU_CENTER = (STACK_CX, STACK_CY)

# ESP support posts: four 3 x 3 mm posts from the floor, under the ESP's ends and
# between its pin rows (pins sit at |y - cy| 7 to 9.5 mm). Clear of the IMU (its
# X range ends 0.75 mm short of each post).
POST_W = 3.0
POST_X = (-INT_X / 2 + 0.5 + POST_W / 2, STACK_CX + S3_L / 2 - POST_W / 2)  # -17.0, 4.5
POST_Y = (STACK_CY - 4.5, STACK_CY + 4.5)

# Battery: flat on the floor, long side along X, in the band beyond the stack.
LIPO_CENTER = (0.0, BAT_Y0 + LIPO_W / 2)
LIPO_Z = FLOOR
CAV_Z_TOP = ESP_TOP + MOD_KEEP_TOP + 0.2        # 21.6: underside of the lid
OUT_Z = CAV_Z_TOP + LID_T                       # 24.6 total pod height above the magnet face

# JST-PH plug (mated, lying flat): on the floor beside the stack on the +X side.
PLUG_L, PLUG_W, PLUG_H = 6.5, 12.0, 5.0         # X, Y, Z (VERIFY)
PLUG_CENTER = (10.25, STACK_Y0 + 2.0 + PLUG_W / 2)

# Switch: centred on the stack's middle (X), lever out through the -Y wall.
SW_CENTER = (STACK_CX, SW_Y0 + SW_D / 2)
SW_LEVER_SLOT = (6.0, 4.0)  # width along X, height in Z

# USB-C access opening in the -X wall, centred on the receptacle (on the ESP top).
USB_OPEN_W = 11.0     # along Y
USB_OPEN_Z = (ESP_TOP - 0.6, ESP_TOP + 3.2)     # 17.4 .. 21.2 (VERIFY)
USB_OPEN_Y = STACK_CY

# RGB LED window in the lid, over the ESP LED.
LED_WIN_D = 3.0
LED_WIN = (STACK_CX + S3_LED[0], STACK_CY + S3_LED[1])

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
assert SW_Y0 >= -INT_Y / 2 and SW_Y0 + SW_D <= STACK_Y0 - STACK_GAP_Y + 1e-9, \
    "switch runs into the stack"
assert SW_CENTER[0] - SW_L / 2 > -INT_X / 2 and SW_CENTER[0] + SW_L / 2 < INT_X / 2, "switch outside the cavity"
assert SW_H < ESP_Z0 - FLOOR, "switch reaches the ESP"
# Battery plug on the floor, clear of the stack and of the battery.
assert PLUG_CENTER[0] - PLUG_L / 2 > STACK_CX + S3_L / 2, "plug sits on the stack"
assert PLUG_CENTER[0] + PLUG_L / 2 < INT_X / 2 - 0.5, "plug runs into the +X wall"
assert PLUG_CENTER[1] + PLUG_W / 2 < BAT_Y0, "plug runs into the battery"
# ESP posts: under the ESP, outside the IMU footprint, between the pin rows.
_imu_x0, _imu_x1 = IMU_CENTER[0] - MPU_W / 2, IMU_CENTER[0] + MPU_W / 2
for _px in POST_X:
    assert _px - POST_W / 2 >= -INT_X / 2 + 0.4, "post runs into the -X wall"
    assert _px - POST_W / 2 >= STACK_CX - S3_L / 2 and _px + POST_W / 2 <= STACK_CX + S3_L / 2, \
        "post is not under the ESP"
    assert _px + POST_W / 2 < _imu_x0 - 0.5 or _px - POST_W / 2 > _imu_x1 + 0.5, \
        "post runs into the IMU"
for _py in POST_Y:
    assert abs(_py - STACK_CY) + POST_W / 2 <= S3_W / 2 - PIN_ROW_W, "post runs into an ESP pin row"
# IMU pedestal stays off the posts.
assert PED_INSET * 2 < MPU_W and PED_INSET * 2 < MPU_L, "IMU pedestal too wide"
# USB opening stays under the lid and beside the connector.
assert USB_OPEN_Z[1] < CAV_Z_TOP - 0.3, "USB opening reaches the lid"
# LED window clear of the axis arrow (arrow runs along X over the IMU, width AXIS_ARROW_W).
assert abs(LED_WIN[1] - STACK_CY) - LED_WIN_D / 2 > AXIS_ARROW_W / 2 + 0.5, "LED window hits the arrow"
# Snap tabs hang well above the battery and the switch.
assert SNAP_TABS and CAV_Z_TOP - SNAP_L > max(LIPO_Z + LIPO_T, SW_H + FLOOR) + 2.0, "snap tabs reach the parts"

# ---------------------------------------------------- printed supports -------
# Break-away fins under the strap plate wings (the plate prints saddle top down, so
# the curved wings overhang). The pod body and lid need no supports; only the plate.
SUPPORT_Z_GAP = 0.2       # one 0.2 mm layer between fin top and wing
SUPPORT_XY_GAP = 0.5      # clearance to the saddle's vertical side face
SUPPORT_FIN_T = 0.8       # two 0.4 mm lines
SUPPORT_PITCH = 2.0       # fin spacing along X (1.2 mm unsupported between fins)
SUPPORT_BASE_T = 0.6      # base sheet tying the fins together, on the bed
