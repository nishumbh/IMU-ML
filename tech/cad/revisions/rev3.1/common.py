"""Shared parameters and component envelopes for the S3 knee pods.

Units: millimetres. Pod-local frame used by every pod file:
  X  = across the leg, along the strap length (circumferential)   pod length 62
  Y  = along the leg axis, across the strap width                  pod width  58
  Z  = outward, from the magnet face (z = 0 at the bottom) up to the lid top

Design (rev 3, ESP32-C3-Zero board, swappable battery):
  * Board: Waveshare ESP32-C3-Zero (all kit boards are C3-Zeros, confirmed on the
    bench). It has no mounting holes, so it snaps into a cradle: no screws at all.
    The smaller board leaves the cell as the size limit: the pod is 62 mm long
    (was 80 mm with the LOLIN S3 Mini, 88 mm with the onboard charger).
  * No charger on board. The 1S LiPo is removed through a slot in the +Y wall,
    closed by a snap-in battery door, and charged in an external charger. The
    lid does not need to come off to change the battery.
  * The lid snaps on: cantilever tabs on the lid catch in pockets in the walls.
  * Strap bars on both X ends (watch-lug style) take a 38 mm band.

Every envelope below is a deliberate over-estimate or a datasheet-style figure.
Anything not confirmed on the real part is marked VERIFY. Measure every marked
figure with calipers before printing; then edit this file and run build_all.py.
Snap fits depend on the printer and material: print one body and lid as a test
first, then tune SNAP_BUMP and BAT_DOOR_INTERFERENCE.
"""

# ---------------------------------------------------------------- process ----
FIT = 0.2             # fit clearance added to every pocket / cavity (mm)
# Size margin for parts not yet measured: added on top of FIT to the board, cell,
# IMU and SD envelopes, so small datasheet-vs-real differences still fit.
MARGIN = 0.5          # per side, in X and Y
MARGIN_Z = 0.4        # on heights
WALL = 2.0            # wall thickness (>= 1.6 mm, i.e. 2 perimeters of 0.4 mm)
FLOOR = 3.2           # floor thickness: 1.6 mm under the 1.6 mm magnet pocket
LID_T = 4.8           # lid plate thickness (2.5 mm IMU pocket, 2.3 mm skin, 0.6 mm engraving)
MIN_WALL = 1.6

# Comfort: no sharp edges against the leg or the band.
CORNER_R = 4.0        # outer vertical corner radius, body and lid
CAVITY_R = CORNER_R - WALL   # inner corner radius, keeps the 2 mm wall at the corners
LID_TOP_R = 1.5       # chamfer on the lid top edge (printed face-down, so a chamfer not a fillet)
BOTTOM_CHAMFER = 1.2  # skin-side bottom edge (a chamfer prints cleanly on the bed)
BAR_CHAMFER = 0.8     # long edges of the strap bars

# ------------------------------------------------------------ interior -------
INT_X = 58.0          # cavity length, X: cell 50.5 + snap tabs and clearance (was 76 with the S3 board)
INT_Y = 54.0          # cavity width, Y
CAV_Z_TOP = 15.8      # underside of lid (cavity ceiling); LiPo top 15.6 + 0.2
OUT_X = INT_X + 2 * WALL     # 80
OUT_Y = INT_Y + 2 * WALL     # 58
OUT_Z = CAV_Z_TOP + LID_T    # total pod height above the magnet face

# ------------------------------------------------------------ components -----
# Waveshare ESP32-C3-Zero. The S3_* names are kept from rev 2 for the board envelope.
# Waveshare gives the outline only as a drawing; 23.5 x 18 mm is the commonly listed
# size. VERIFY length, width, PCB thickness and USB-C height with calipers.
# Castellated pads, no mounting holes: the board sits in a cradle (BOARD_CRADLE_*).
# The board sits against the -X wall so its USB-C port (assumed on the -X short
# edge, VERIFY) reaches the -X wall opening for programming.
S3_L, S3_W, S3_T = 23.5 + 2 * MARGIN, 18.0 + 2 * MARGIN, 1.2   # 24.5 x 19 envelope; PCB 1.0-1.2 (VERIFY)
S3_KEEP_TOP = 3.4     # USB-C plus parts above the board (VERIFY)
S3_KEEP_BOT = 0.0     # bottom side has no parts when used without headers (VERIFY)
BOARD_BOTTOM_Z = FLOOR + 3.0  # board underside on a 3 mm pedestal (6.2)
BOARD_CENTER = (-INT_X / 2 + S3_L / 2 + 0.5, 0.0)   # -16.65: 0.5 mm from the -X wall

# Board cradle: a pedestal under the board and a rim round its +X, +Y and -Y edges
# (the -X edge faces the wall). The rim locates the board; double-sided foam tape on
# the pedestal (or a dot of hot glue) holds it. No clip lips: the C3-Zero's castellated
# pads run along its edges and carry the soldered wires, so a lip would sit on them.
BOARD_CRADLE_RIM = 1.6        # rim wall thickness (2 perimeters minimum)
BOARD_CRADLE_LIP = 0.0        # no clip lips (see above)
BOARD_CRADLE_LIP_L = 0.0
BOARD_TAPE_T = 0.0            # set to the foam tape thickness to lift the board (VERIFY)
BOARD_PEDESTAL_INSET = 1.0    # pedestal is this much smaller than the board each side

# USB-C access opening in the -X wall (programming only; batteries charge outside).
USB_OPEN_W = 11.0     # along Y
USB_OPEN_Z = (6.8, 11.8)
USB_OPEN_Y = 0.0

# GY-521 MPU6050 breakout: about 21 x 16 mm. Lives in a pocket in the lid.
# VERIFY size with calipers (pin headers add height).
MPU_L, MPU_W, MPU_H = 21.0 + 2 * MARGIN, 16.0 + 2 * MARGIN, 2.5
MPU_POCKET_DEPTH = 2.5  # pocket into the lid underside; sensor sits flush

# 503035 LiPo, nominal 50 x 35 x 3.5 mm. Envelope takes a 4.0 mm max thickness.
# VERIFY: some 503035 cells are 3.8-4.2 mm thick; calipers the actual cell. The
# cell's JST lead needs a little slack inside the pod so the cell can slide out
# about 30 mm before it is unplugged; keep the lead at least 60 mm long (VERIFY).
LIPO_L, LIPO_W, LIPO_T = 50.5 + MARGIN, 35.5 + MARGIN, 4.0 + MARGIN_Z   # 51 x 36 x 4.4
LIPO_CENTER = (0.0, 0.0)
LIPO_Z = 11.2         # LiPo underside: board top 6.2+1.2, parts to +3.4 = 10.8, +0.4

# ------------------------------------------------------ battery door ---------
# The cell slides out through the +Y wall along +Y. The slot spans the cell's X
# range plus clearance, from LIPO_Z - 0.2 up to the lid underside.
BAT_SLOT_W = LIPO_L + 0.5                     # 51.0 along X
BAT_SLOT_X = LIPO_CENTER[0]
BAT_SLOT_Z = (LIPO_Z - 0.2, CAV_Z_TOP)       # 11.0 .. 15.4
# Door: a plug that fills the slot, a 1 mm flange outside the wall, a keeper block
# that pushes the cell against the stop posts, and a pull lip on the flange.
BAT_DOOR_CLEAR = 0.2          # plug is this much smaller than the slot each side
BAT_DOOR_INTERFERENCE = 0.2   # snap bumps on the plug ends overlap the slot by this (VERIFY by test)
BAT_DOOR_FLANGE_T = 1.2
BAT_DOOR_FLANGE_MARGIN = 1.5  # flange overlap past the slot on each side
BAT_KEEPER_W = 20.0           # keeper block width along X
# Fingernail notch in the +Y wall outer face, just under the door flange.
BAT_NOTCH_W = 16.0            # along X
BAT_NOTCH_DEPTH = 0.8         # into the wall from the outer face (leaves 1.2 mm locally)
BAT_NOTCH_H = 1.8             # along Z, ending at the flange bottom
# Stop posts on the -Y side of the cell: the cell slides in until it touches them.
BAT_STOP_D = 3.0
BAT_STOP_TOP = 13.0
BAT_STOP_XS = (-21.0, -2.0)

# microSD SPI breakout, about 25 x 15 mm. Card slot faces the -Y wall. Thigh only.
# VERIFY: slot height and whether the module has a 3.3 V level shifter.
SD_L, SD_W, SD_H = 25.0 + 2 * MARGIN, 15.0 + 2 * MARGIN, 4.0 + MARGIN_Z
SD_CENTER = (14.0, -17.5)

# SS12D00 slide switch: about 12 x 5 x 6 mm body, lever sticks out 1-2 mm.
# Lever points -Y through the -Y wall (the +Y wall carries the battery slot). VERIFY.
SW_L, SW_W, SW_H = 12.0, 5.0, 7.0
SW_CENTER = (-11.0, -24.0)  # body sits against the -Y wall
SW_LEVER_SLOT = (6.0, 4.0)  # width along X, height in Z

# 6x6 mm tactile button, 4.5 mm body height (VERIFY stem height and cap).
# Thigh only. Cap faces the +Y wall, below the battery slot, with a Ø6.5 hole.
BTN_L, BTN_W, BTN_H = 6.0, 6.0, 4.5
BTN_CENTER = (-3.0, 23.5)
BTN_HOLE_D = 6.5

# RGB LED light pipe: 1.0 mm clear PETG rod in a Ø1.3 bore through the -X end wall.
LED_PIPE_D = 1.3
LED_PIPE_Z = 9.0
LED_PIPE_Y = -10.0

# ----------------------------------------------------------- LiPo support ----
# Four Ø5 pillars from the floor carry the LiPo over the board; the cell slides on them.
# Placed clear of the board, the microSD module and the switch.
LIPO_PILLARS = [(-21.0, -14.0), (-21.0, 14.0), (-2.0, -14.0), (20.0, 14.0)]
PILLAR_D = 5.0

# ------------------------------------------------------------- snap lid ------
# Cantilever tabs hang from the lid underside just inside the walls. Each has an
# outward bump that clicks into a rectangular pocket cut through the wall. To open,
# press the bump in through the pocket with a fingernail or a small screwdriver.
SNAP_T = 1.2          # tab thickness (flex direction); 3 perimeters at 0.4 mm
SNAP_W = 8.0          # tab width along the wall
SNAP_L = 3.5          # tab length below the lid underside
SNAP_BUMP = 0.8       # bump height (outward); engages the pocket by SNAP_BUMP - 0.2 (VERIFY by test)
SNAP_BUMP_Z = (13.2, 14.2)
SNAP_POCKET_Z = (13.0, 14.4)
SNAP_POCKET_W = SNAP_W + 0.4
# (x, y, normal) of each tab; normal is the outward wall direction. The +Y tab sits
# outside the battery slot's X range so the cell can slide past it.
# The battery slot spans almost the whole +Y wall, so there is no +Y tab: the X tabs
# sit towards +Y to hold that edge, and two tabs hold the -Y edge.
SNAP_TABS = [
    (+(INT_X / 2 - FIT - SNAP_T / 2), 12.0, "+x"),
    (-(INT_X / 2 - FIT - SNAP_T / 2), 12.0, "-x"),
    (-12.0, -(INT_Y / 2 - FIT - SNAP_T / 2), "-y"),
    (12.0, -(INT_Y / 2 - FIT - SNAP_T / 2), "-y"),
]

# ----------------------------------------------------------- strap bars ------
# Watch-lug style bar on each X end. The band loops round the bar through the gap
# between the bar and the end wall. Bars sit on the print bed (z = 0), so they print
# without support.
STRAP_W = 38.0              # 38 mm hook-and-loop elastic, about 2 x 60 cm
STRAP_GAP = 3.0             # gap between end wall and bar, X (band thickness plus slack; VERIFY)
STRAP_BAR_T = 3.0           # bar section, X and Z
STRAP_POST_W = 3.0          # posts joining bar to wall, along Y
STRAP_INNER = STRAP_W + 2.0 # clear width between the posts, Y (40)

# ------------------------------------------------------- magnets / plate ------
# Pod magnets: 3 x Ø6 x 1.5 mm N52, pocket Ø6.2 x 1.6 deep, opening at the magnet face.
# Plate magnets: 3 x Ø6 x 1.0 mm N52, pocket Ø6.2 x 1.1 deep from the outer face.
# Both sets sit on the centre column X = 0, Y = -16, 0, +16.
MAG_POS = [(0.0, -16.0), (0.0, 0.0), (0.0, 16.0)]
POD_MAG_D, POD_MAG_T = 6.2, 1.5
POD_MAG_POCKET = 1.6
PLATE_MAG_D, PLATE_MAG_T = 6.2, 1.0
PLATE_MAG_POCKET = 1.1

# Strap plate (TPU 95A), optional: the pod can be worn on the strap bars alone.
# Curvature set per limb: R is the inner radius, the leg surface under the strap.
# Thigh and shank differ. VERIFY both with a tape measure.
PLATE_T = 3.0
PLATE_W = 60.0        # width along Y (strap sits in the 38 mm band)
PLATE_CHORD = 90.0    # length along X measured as chord
PLATE_SLOT_X = 40.0   # slot centre, |X|
PLATE_SLOT_W = 5.0    # slot width in X (two layers of strap)
PLATE_SLOT_L = 40.0   # slot length in Y, for the 38 mm strap
R_THIGH = 80.0        # VERIFY: thigh radius at the strap (about 50 cm circumference)
R_SHANK = 65.0        # VERIFY: shank radius at the strap (about 41 cm circumference)

# --------------------------------------------------------- lid features ------
IMU_POCKET_XY = (14.0, 0.0)   # IMU pocket on the lid underside
AXIS_ARROW_LEN = 14.0
AXIS_ARROW_W = 3.0
AXIS_ARROW_H = 0.6            # engraved depth into the lid top (printed face-down)


def fit_size(length: float, width: float) -> tuple[float, float]:
    """Pocket size: component envelope plus the fit clearance on each side."""
    return length + FIT, width + FIT


# Stack-up and layout sanity (fails at import if the layers stop fitting).
assert LIPO_Z >= BOARD_BOTTOM_Z + S3_T + S3_KEEP_TOP, "LiPo sits on the board components"
assert CAV_Z_TOP >= LIPO_Z + LIPO_T, "LiPo does not fit under the lid"
assert LID_T - MPU_POCKET_DEPTH - AXIS_ARROW_H >= MIN_WALL, "lid skin under arrow too thin"
assert LIPO_CENTER[0] - LIPO_L / 2 > -INT_X / 2 + SNAP_T + SNAP_BUMP, "cell hits the -X snap tab"
assert LIPO_CENTER[0] + LIPO_L / 2 < INT_X / 2 - SNAP_T - SNAP_BUMP, "cell hits the +X snap tab"
assert BAT_SLOT_X - BAT_SLOT_W / 2 > -INT_X / 2, "battery slot runs into the -X wall"
assert BAT_SLOT_X + BAT_SLOT_W / 2 < INT_X / 2, "battery slot runs into the +X wall"
assert CAV_Z_TOP - SNAP_L >= BOARD_BOTTOM_Z + S3_T + S3_KEEP_TOP, "snap tabs reach the board parts"
assert SD_CENTER[0] + SD_L / 2 < INT_X / 2, "SD module outside the cavity"

# ---------------------------------------------------- printed supports -------
# Break-away fins under the strap plate wings (the plate prints saddle top down, so
# the curved wings overhang). Fins run along Y; each fin top stops one layer below
# the wing, like a slicer support's top Z distance.
SUPPORT_Z_GAP = 0.2       # one 0.2 mm layer between fin top and wing
SUPPORT_XY_GAP = 0.5      # clearance to the saddle's vertical side face
SUPPORT_FIN_T = 0.8       # two 0.4 mm lines
SUPPORT_PITCH = 2.0       # fin spacing along X (1.2 mm unsupported between fins)
SUPPORT_BASE_T = 0.6      # base sheet tying the fins together, on the bed
