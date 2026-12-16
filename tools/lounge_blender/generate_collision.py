"""Collision for the temple courtyard: COL_ blocker boxes and WALK_ walk surfaces (cube empties, scale = half extent)."""
import math

import common as c
import layout as L


def cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def unit(v):
    n = math.sqrt(sum(x * x for x in v))
    return tuple(x / n for x in v)


def ramp(name, coll, top_center, up_slope, half_x, half_len, thick=0.05):
    """A walk ramp whose top face is centred at top_center and rises along up_slope (a game-space vector)."""
    az = unit(up_slope)
    horizontal = unit((az[0], 0, az[2]))
    h = math.hypot(az[0], az[2])
    ay = unit((-horizontal[0] * az[1], h, -horizontal[2] * az[1]))
    ax = cross(ay, az)
    center = tuple(top_center[i] - ay[i] * thick for i in range(3))
    c.volume(name, center, (half_x, thick, half_len), coll=coll, axes=(ax, ay, az))


def flat(name, coll, x0, x1, z0, z1, top, thick=0.25):
    c.volume(name, ((x0 + x1) / 2, top - thick, (z0 + z1) / 2), ((x1 - x0) / 2, thick, (z1 - z0) / 2), coll=coll)


def block(name, coll, x0, x1, y0, y1, z0, z1, yaw=0.0):
    c.volume(name, ((x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2), ((x1 - x0) / 2, (y1 - y0) / 2, (z1 - z0) / 2), yaw, coll)


def build():
    coll = c.collection("collision")
    # walk surfaces
    flat("WALK_floor", coll, -L.WALL_X, L.WALL_X, L.STAIR_Z0, L.WALL_NORTH, 0)
    flat("WALK_south_w", coll, -L.WALL_X, -L.STAIR_HALF_X, L.WALL_SOUTH, L.STAIR_Z0, 0)
    flat("WALK_south_e", coll, L.STAIR_HALF_X, L.WALL_X, L.WALL_SOUTH, L.STAIR_Z0, 0)
    flat("WALK_stage", coll, -L.STAGE_HALF_X, L.STAGE_HALF_X, L.STAGE_Z0, L.TEMPLE_Z0, L.STAGE_Y)
    slabs = 8
    tip = L.STEP_CENTER_Z - L.STEP_R_IN
    for k in range(slabs):
        z0 = tip + (L.STAGE_Z0 - tip) * k / slabs
        z1 = tip + (L.STAGE_Z0 - tip) * (k + 1) / slabs
        w = math.sqrt(max(L.STEP_R_IN ** 2 - (L.STEP_CENTER_Z - z1) ** 2, 0.0))
        flat("WALK_terrace_%d" % k, coll, -w, w, z0, L.STAGE_Z0 + 0.1, L.STAGE_Y)
        # solid below: nobody walks in under the terrace from the courtyard floor
        block("COL_terrace_%d" % k, coll, -w, w, 0, L.STAGE_Y, z0, L.STAGE_Z0 + 0.1)
    # the curved steps: ramps through the middle of each tread
    tread = (L.STEP_R_OUT - L.STEP_R_IN) / L.STEP_COUNT
    slope = L.STEP_RISE / tread
    segments = 12
    run = L.STEP_R_OUT - L.STEP_R_IN
    for k in range(segments):
        a = -L.STEP_HALF_ANGLE + 2 * L.STEP_HALF_ANGLE * (k + 0.5) / segments
        out = (math.sin(a), 0.0, -math.cos(a))
        # A segment's inner edge is a chord: at its corners it stops short of the terrace's arc. The ramp therefore
        # runs 0.3 m under the terrace (and 0.1 m out over the floor), or a player taking short steps finds only the
        # courtyard floor in that sliver and drops through the terrace.
        inner, outer = 0.3, 0.1
        r = (L.STEP_R_OUT + L.STEP_R_IN) / 2 + (outer - inner) / 2
        length = run + inner + outer
        top = (r * out[0], L.STEP_RISE / 2 + slope * run / 2 + slope * (inner - outer) / 2, L.STEP_CENTER_Z + r * out[2])
        half_x = (L.STEP_R_OUT + outer) * math.tan(L.STEP_HALF_ANGLE / segments) + 0.05
        ramp("WALK_steps_%02d" % k, coll, top, (-out[0], slope, -out[2]), half_x, math.hypot(length, slope * length) / 2)
    # the stairs out of the south gate
    stair_run = L.STAIR_Z0 - L.STAIR_Z1
    stair_slope = L.STAIR_DROP / stair_run
    half_rise = L.STAIR_DROP / L.STAIR_STEPS / 2
    ramp("WALK_stairs", coll, (0, -L.STAIR_DROP / 2 - half_rise, (L.STAIR_Z0 + L.STAIR_Z1) / 2), (0, stair_slope, 1),
         L.STAIR_HALF_X, math.hypot(stair_run, L.STAIR_DROP) / 2)
    flat("WALK_landing", coll, -L.STAIR_HALF_X, L.STAIR_HALF_X, L.LANDING_Z, L.STAIR_Z1, -L.STAIR_DROP)

    # blockers
    top = L.WALL_H + 3
    block("COL_stage", coll, -L.STAGE_HALF_X, L.STAGE_HALF_X, 0, L.STAGE_Y, L.STAGE_Z0, L.TEMPLE_Z0)
    block("COL_wall_w", coll, -L.WALL_X - 1, -L.WALL_X, -3, top, L.LANDING_Z, L.WALL_NORTH + 1)
    block("COL_wall_e", coll, L.WALL_X, L.WALL_X + 1, -3, top, L.LANDING_Z, L.WALL_NORTH + 1)
    block("COL_wall_n", coll, -L.WALL_X, L.WALL_X, -3, top, L.WALL_NORTH, L.WALL_NORTH + 1)
    block("COL_wall_sw", coll, -L.WALL_X, -L.STAIR_HALF_X, -3, top, L.WALL_SOUTH - 1, L.WALL_SOUTH)
    block("COL_wall_se", coll, L.STAIR_HALF_X, L.WALL_X, -3, top, L.WALL_SOUTH - 1, L.WALL_SOUTH)
    block("COL_well_w", coll, -L.STAIR_HALF_X - 1, -L.STAIR_HALF_X, -3, top, L.LANDING_Z, L.WALL_SOUTH)
    block("COL_well_e", coll, L.STAIR_HALF_X, L.STAIR_HALF_X + 1, -3, top, L.LANDING_Z, L.WALL_SOUTH)
    block("COL_gate_door", coll, -L.STAIR_HALF_X - 1, L.STAIR_HALF_X + 1, -3, top, L.LANDING_Z - 1, L.LANDING_Z)
    for side, tag in ((-1, "w"), (1, "e")):
        x0, x1 = sorted((side * L.STAIR_HALF_X, side * (L.STAIR_HALF_X + 0.5)))
        block("COL_gate_rail_" + tag, coll, x0, x1, -2, 1.0, L.WALL_SOUTH, L.STAIR_Z0)
        block("COL_gate_post_" + tag, coll, side * 3.7 - 0.3, side * 3.7 + 0.3, 0, 5.6, L.STAIR_Z0 - 0.7, L.STAIR_Z0 - 0.1)
    block("COL_temple", coll, -L.TEMPLE_HALF_X - 0.5, L.TEMPLE_HALF_X + 0.5, 0, 20, L.TEMPLE_Z0 - 0.9, L.WALL_NORTH)
    block("COL_screen", coll, -L.SCREEN_W / 2 - 0.5, L.SCREEN_W / 2 + 0.5, L.STAGE_Y, 9, L.SCREEN[2] - 0.15, L.TEMPLE_Z0)
    for i, (x, z) in enumerate(L.BRAZIERS):
        block("COL_brazier_%d" % i, coll, x - 0.5, x + 0.5, L.STAGE_Y, L.STAGE_Y + 2.2, z - 0.5, z + 0.5)
    for i, (x, z) in enumerate(L.LIONS):
        block("COL_lion_%d" % i, coll, x - 0.55, x + 0.55, L.STAGE_Y, L.STAGE_Y + 3.0, z - 0.75, z + 0.75)
    for i, (x, z) in enumerate(L.NORTH_BANNERS + L.SOUTH_BANNERS):
        y = L.STAGE_Y if i < 2 else 0
        block("COL_banner_%d" % i, coll, x - 0.15, x + 0.15, y, y + 6, z - 0.15, z + 0.15)
    for i, (x, z, yaw) in enumerate(L.GARDEN_BENCHES):
        block("COL_garden_bench_%d" % i, coll, x - 1.05, x + 1.05, 0, 1.0, z - 0.4, z + 0.4)
    jx, jz = L.JACUZZI
    reach = L.JACUZZI_R_OUT + 0.55
    block("COL_pool", coll, jx - reach, jx + reach, 0, 1.4, jz - reach, jz + reach)
    block("COL_pool_rack", coll, jx - 1.1, jx + 0.3, 0, 1.2, jz - L.JACUZZI_R_OUT - 1.25, jz - L.JACUZZI_R_OUT - 0.85)
    for i, (x, z) in enumerate(L.LANTERNS):
        block("COL_lantern_%d" % i, coll, x - 0.2, x + 0.2, 0, 2.9, z - 0.2, z + 0.2)
    for i, (x, z) in enumerate(L.SIDE_TREES):
        block("COL_ring_%d" % i, coll, x - 1.0, x + 1.0, 0, 3.5, z - 1.0, z + 1.0)
    octagon = L.ISLAND_R * math.cos(math.pi / 8)
    for i, (x, z) in enumerate(L.ISLANDS):
        for j, yaw in enumerate((0.0, math.pi / 4)):
            c.volume("COL_island_%d_%d" % (i, j), (x, 2.5, z), (octagon, 2.5, octagon), yaw, coll)
    for i in range(20):
        x, _, z, yaw = L.cabinet(i)
        c.volume("COL_cabinet_%02d" % (i + 1), (x, 1.0, z + math.cos(yaw) * 0.1), (0.62, 1.0, 0.58), yaw, coll)
    for tag, cx, zc, back in (("nw", -23, L.NORTH_Z, 1), ("ne", 23, L.NORTH_Z, 1), ("sw", -23, L.SOUTH_Z, -1), ("se", 23, L.SOUTH_Z, -1)):
        zw = zc + back * 1.9
        block("COL_bank_wall_" + tag, coll, cx - 7.8, cx + 7.8, 0, 3.4, zw - 0.15, zw + 0.15)
        for j, dx in enumerate(L.BANK_POSTS):
            zp = zc - back * L.BANK_POST_FRONT
            block("COL_bank_post_%s_%d" % (tag, j), coll, cx + dx - 0.18, cx + dx + 0.18, 0, 3.4, zp - 0.18, zp + 0.18)
        zr = zc - back * 0.1
        block("COL_bank_roof_" + tag, coll, cx - 8.6, cx + 8.6, 3.3, 5.0, zr - 2.9, zr + 2.9)
    for side, tag in ((-1, "w"), (1, "e")):
        x0, x1 = sorted((side * 16.6, side * 31.6))
        block("COL_bed_n_" + tag, coll, x0, x1, 0, 4, 13.35, 23.65)
        x0, x1 = sorted((side * 9.15, side * 31.65))
        block("COL_bed_s_" + tag, coll, x0, x1, 0, 3, -19.65, -14.35)
        x0, x1 = sorted((side * (L.BENCH_X - 0.25), side * (L.BENCH_X + 0.6)))
        block("COL_bench_" + tag, coll, x0, x1, 0, 1.0, L.BENCH_Z[0] - 0.75, L.BENCH_Z[-1] + 0.75)
