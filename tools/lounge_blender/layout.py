"""Temple courtyard layout: the single source of truth for the generator and the validator. No bpy here.

Game coordinates: metres, left-handed, X right, Y up, +Z forward (north, towards the featured screen).
yaw = atan2(forward.x, forward.z). Blender (x, y, z) = game (x, z, y).

The numbers come from references/lounge_blueprint_candidate.png at 19 px = 1 m:
x = (px - 668) / 19, z = (520 - py) / 19.
"""
import math

CABINET_PITCH = 3.0
NORTH_Z, SOUTH_Z = 10.4, -11.5
WEST_X0, EAST_X0 = -29.0, 17.0
SEAT_SIDE, SEAT_FRONT, SEAT_Y = 0.45, 1.1, 0.55
# Pavilion posts stand between cabinets, clear of where a player stands up from a seat.
BANK_POSTS, BANK_POST_FRONT = (-7.6, -1.5, 1.5, 7.6), 2.6
WALL_X, WALL_SOUTH, WALL_NORTH, WALL_H = 32.0, -20.0, 24.0, 4.5
MEDALLION_R = 6.8
SPAWN = (0.0, 0.0, -15.0)

# The stage the screen and temple stand on, and the curved steps in front of it.
STAGE_Y, STAGE_HALF_X, STAGE_Z0 = 1.2, 15.5, 12.5
STEP_CENTER_Z, STEP_R_OUT, STEP_R_IN = 16.86, 10.36, 6.36       # outer edge reaches z 6.5, the terrace z 10.5
STEP_HALF_ANGLE = math.asin(9.4 / STEP_R_OUT)
STEP_COUNT, STEP_RISE = 5, 0.2                                    # 5 treads, 6 risers of 0.2 m
SCREEN = (0.0, 5.0, 16.6)
SCREEN_W, SCREEN_H = 13.0, 5.6
TEMPLE_Z0, TEMPLE_HALF_X, TEMPLE_H = 17.4, 12.0, 9.0

# The south gate: stairs go down and out of the courtyard.
STAIR_HALF_X, STAIR_Z0, STAIR_Z1, STAIR_DROP, STAIR_STEPS = 3.0, -17.0, -21.0, 1.6, 8
LANDING_Z = -23.5

ISLANDS = [(-13.2, -2.1), (13.2, -2.1)]
ISLAND_R = 2.9
BENCH_X, BENCH_Z, BENCH_Y = 25.0, (-3.5, -2.0, -0.6), 0.5
BRAZIERS = [(-9.2, 15.3), (9.2, 15.3)]
LIONS = [(-14.9, 14.7), (14.9, 14.7)]
NORTH_BANNERS = [(-13.7, 16.5), (13.7, 16.5)]     # clear of the temple (half width 12.0) and its corner columns
SOUTH_BANNERS = [(-7.3, -10.5), (7.3, -10.5)]
# The hot pool on the east side, between the long bench and the north-east cabinets: its middle, the wall's inner and
# outer radius and height, the water's and the floor's height, and where the mobs sit (generate_jacuzzi.py).
JACUZZI = (26.6, 4.0)
JACUZZI_R_IN, JACUZZI_R_OUT, JACUZZI_WALL, JACUZZI_WATER, JACUZZI_FLOOR = 1.75, 2.05, 0.64, 0.47, 0.08
JACUZZI_SEAT_R, JACUZZI_MOBS = 1.36, 4
# garden benches (x, z, yaw: 0 faces north, pi south), 2 m long: by each island, before the south beds, under the stage
GARDEN_BENCHES = [(s * x, z, yaw) for s in (-1, 1) for x, z, yaw in
                  ((13.2, 1.7, 0.0), (13.2, -5.9, math.pi), (12.6, -13.7, 0.0), (12.9, 11.9, math.pi))]
# blossom trees in stone rings behind the benches, pines in the garden beds (x, z, height)
SIDE_TREES = [(-30.9, 3.0), (30.9, 3.0), (-30.9, -7.2), (30.9, -7.2)]      # against the wall: clear of the walk to cabinets 01, 06, 15, 20
PINES = [(30.3, 22.4, 9.5), (24.3, 22.8, 11.0), (17.9, 22.2, 8.5), (30.8, -18.4, 7.5), (11.6, -18.6, 6.5)]      # mirrored in x
LANTERNS = [(-10.4, -10.5), (10.4, -10.5), (-5.2, -13.8), (5.2, -13.8), (-16.1, -1.3), (16.1, -1.3),
            (-12.2, 7.6), (12.2, 7.6)]


def cabinet(i):
    """Pose of cabinet i (0-based): (x, y, z, yaw). 01-05 north-west, 06-10 south-west, 11-15 north-east, 16-20 south-east."""
    north = (i // 5) % 2 == 0
    x = (WEST_X0 if i < 10 else EAST_X0) + (i % 5) * CABINET_PITCH
    return (x, 0.0, NORTH_Z if north else SOUTH_Z, math.pi if north else 0.0)


def seat(i, slot):
    """Seat of cabinet i: slot 0 (A) at x - 0.45, slot 1 (B) at x + 0.45, on the courtyard side, facing the cabinet."""
    x, _, z, yaw = cabinet(i)
    front = math.cos(yaw) * SEAT_FRONT
    return (x + (-SEAT_SIDE if slot == 0 else SEAT_SIDE), SEAT_Y, z + front, yaw + math.pi)


def bench(i):
    """Bench seats 0-2 on the west side, 3-5 on the east, facing the courtyard."""
    west = i < 3
    return (-BENCH_X if west else BENCH_X, BENCH_Y, BENCH_Z[i % 3], math.pi / 2 if west else -math.pi / 2)


CAMERAS = {  # name: (position, target)
    "top_down": ((0.0, 70.0, 1.9), (0.0, 0.0, 2.0)),
    "spawn_view": ((0.0, 1.7, -16.5), (0.0, 3.2, 10.0)),
    "center_courtyard": ((0.0, 3.0, -4.0), (0.0, 3.6, 16.0)),
    "cabinet_view": ((-18.0, 2.2, 2.5), (-24.0, 1.0, 10.4)),
    "featured_screen": ((0.0, 3.4, 5.0), (0.0, 4.8, 16.6)),
    "aerial_overview": ((26.0, 30.0, -40.0), (0.0, 0.0, 1.0)),
}
PREVIEWS = ["01_top_down", "02_spawn_view", "03_center_courtyard", "04_cabinet_view", "05_featured_screen",
            "06_aerial_overview"]
