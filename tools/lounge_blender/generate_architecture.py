"""Temple courtyard blockout: floor, walls, stage, curved steps, temple, screen, gate, stairs and props."""
import math

import bpy

import common as c
import layout as L

STONE, STONE_DARK = (0.23, 0.26, 0.33), (0.13, 0.15, 0.20)
LACQUER, ROOF, GOLD, WOOD = (0.50, 0.04, 0.045), (0.06, 0.09, 0.13), (0.83, 0.62, 0.22), (0.20, 0.12, 0.08)
BLOSSOM, FOLIAGE, WARM = (0.93, 0.45, 0.62), (0.07, 0.17, 0.13), (1.0, 0.62, 0.28)


def materials():
    return {
        "floor": c.material("M_floor", (0.13, 0.14, 0.19), roughness=0.55, surface="flagstone", reflect=True),
        "stone": c.material("M_stone", STONE, roughness=0.85, surface="stone"),
        "stone_dark": c.material("M_stone_dark", STONE_DARK, roughness=0.9, surface="plaster"),
        "lacquer": c.material("M_lacquer", LACQUER, roughness=0.35, surface="lacquer"),
        "roof": c.material("M_roof", ROOF, roughness=0.5, surface="roof"),
        "gold": c.material("M_gold", GOLD, roughness=0.3, metallic=1.0, surface="metal"),
        "wood": c.material("M_wood", WOOD, roughness=0.7, surface="wood"),
        "blossom": c.material("M_blossom", BLOSSOM, emissive=(1.0, 0.30, 0.55), strength=0.22, roughness=0.9),
        "neon_red": c.material("M_neon_red", (0.2, 0.02, 0.03), emissive=(1.0, 0.07, 0.12), strength=5.0),
        "neon_cyan": c.material("M_neon_cyan", (0.02, 0.15, 0.2), emissive=(0.1, 0.85, 1.0), strength=3.5),
        "panel": c.material("M_bank_panel", (0.06, 0.065, 0.09), roughness=0.35, metallic=0.6, surface="metal", tile=1.6),
        "paper": c.material("M_paper_lantern", (0.9, 0.4, 0.2), emissive=(1.0, 0.42, 0.14), strength=4.0),
        "blossom_deep": c.material("M_blossom_deep", (0.80, 0.26, 0.48), emissive=(1.0, 0.25, 0.5), strength=0.18, roughness=0.9),
        "petal": c.material("M_petal", (0.95, 0.5, 0.66), emissive=(1.0, 0.35, 0.55), strength=0.25, roughness=0.8),
        "pine": c.material("M_pine", (0.035, 0.10, 0.085), roughness=0.95),
        "foliage": c.material("M_foliage", FOLIAGE, roughness=0.95),
        "banner": c.material("M_banner", (0.58, 0.035, 0.055), emissive=(1.0, 0.05, 0.08), strength=0.12, roughness=0.8),
        "lantern": c.material("M_lantern", (0.9, 0.5, 0.25), emissive=WARM, strength=3.0),
        "fire": c.material("M_fire", (1.0, 0.45, 0.1), emissive=(1.0, 0.42, 0.1), strength=7.0),
        "featured": c.material("M_featured", (0.02, 0.03, 0.05), emissive=(0.05, 0.11, 0.22), strength=0.45, roughness=0.2),
    }


def tree(coll, m, name, x, y, z, height=2.6, crown=1.6):
    c.place(name + ".trunk", c.cylinder_mesh("tree_trunk_%.1f" % height, m["wood"], 0.28, height, 8, 0.16), (x, y, z), coll=coll)
    for i, (bx, by, bz, lean) in enumerate(((0.5, 0.75, 0.3, 0.9), (-0.55, 0.7, -0.2, 0.8), (0.1, 0.8, -0.6, 0.7))):   # boughs
        c.place("%s.bough%d" % (name, i), c.cylinder_mesh("tree_bough", m["wood"], 0.1, 1.0, 6, 0.05),
                (x + bx * 0.3, y + height * by, z + bz * 0.3), math.atan2(bx, bz), coll=coll, scale=(1, crown * lean, 1))
    clumps = ((0, 0.3, 0, 1.0), (0.9, -0.2, 0.5, 0.72), (-0.8, -0.1, -0.6, 0.78), (0.2, 0.5, -0.9, 0.6),
              (-0.6, 0.35, 0.75, 0.62), (0.95, 0.25, -0.5, 0.55), (-1.15, -0.3, 0.1, 0.5), (0.3, -0.35, 1.0, 0.52), (0.1, 0.85, 0.1, 0.55))
    for i, (dx, dy, dz, s) in enumerate(clumps):
        mesh = c.sphere_mesh("tree_crown_deep", m["blossom_deep"], 1.0, 0.75) if i % 3 == 1 else c.sphere_mesh("tree_crown", m["blossom"], 1.0, 0.75)
        c.place("%s.crown%d" % (name, i), mesh,
                (x + dx * crown, y + height + dy * crown, z + dz * crown), i * 1.1, coll=coll, scale=(crown * s,) * 3)
    c.marker("FX_petals_" + name, (x, y + height + 0.5, z), coll=c.collection("markers"), rate=6.0, radius=crown * 1.6)


def pine(coll, m, name, x, y, z, height):
    c.place(name + ".trunk", c.cylinder_mesh("pine_trunk", m["wood"], 0.22, 1.0, 8, 0.1), (x, y, z), coll=coll, scale=(1, height * 0.55, 1))
    for i in range(5):                                         # tiers, wide and low first
        k = i / 4
        width = height * (0.26 - 0.17 * k)
        c.place("%s.tier%d" % (name, i), c.cylinder_mesh("pine_tier", m["pine"], 1.0, 1.0, 9, 0.04),
                (x, y + height * (0.2 + 0.62 * k * 0.95), z), i * 0.7, coll=coll, scale=(width, height * 0.25, width))


def lantern(coll, m, name, x, y, z):
    c.place(name + ".post", c.cylinder_mesh("lantern_post", m["stone_dark"], 0.11, 2.1, 8), (x, y, z), coll=coll)
    c.place(name + ".lamp", c.box_mesh("lantern_lamp", m["lantern"], 0.46, 0.56, 0.46), (x, y + 2.1, z), coll=coll)
    c.place(name + ".cap", c.roof_mesh("lantern_cap", m["roof"], 0.9, 0.9, 0.3, 0.06), (x, y + 2.66, z), coll=coll)
    c.marker("LIGHT_" + name, (x, y + 2.4, z), coll=c.collection("markers"), color=WARM, intensity=18.0, radius=9.0)


def banner(coll, m, name, x, y, z, height, cloth_w, cloth_h):
    c.place(name + ".post", c.cylinder_mesh("banner_post_%.1f" % height, m["wood"], 0.12, height, 8), (x, y, z), coll=coll)
    c.place(name + ".arm", c.box_mesh("banner_arm_%.1f" % cloth_w, m["gold"], cloth_w + 0.3, 0.1, 0.1), (x, y + height - 0.35, z - 0.15), coll=coll)
    c.place(name + ".cloth", c.box_mesh("banner_cloth_%.1f" % cloth_h, m["banner"], cloth_w, cloth_h, 0.05),
            (x, y + height - 0.4 - cloth_h, z - 0.15), coll=coll)
    # an own crest (diamond and bars), no script and nothing from a game
    c.place(name + ".crest", c.emblem_mesh("banner_crest_%.1f" % cloth_w, m["gold"], cloth_w * 0.62, 0.09),
            (x, y + height - 0.4 - cloth_h * 0.42, z - 0.15), coll=coll)
    c.place(name + ".weight", c.box_mesh("banner_weight_%.1f" % cloth_w, m["gold"], cloth_w + 0.12, 0.09, 0.1),
            (x, y + height - 0.44 - cloth_h, z - 0.15), coll=coll)


def pavilion(coll, m, name, cx, zc, back):
    """A roofed cabinet bank: `back` is +1 when the back wall is north of the cabinets."""
    c.place(name + ".wall", c.box_mesh("bank_wall", m["panel"], 15.6, 3.4, 0.3), (cx, 0, zc + back * 1.9), coll=coll)
    for i, dx in enumerate(L.BANK_POSTS):
        c.place("%s.post%d" % (name, i), c.cylinder_mesh("bank_post", m["lacquer"], 0.18, 3.4, 10), (cx + dx, 0, zc - back * L.BANK_POST_FRONT), coll=coll)
    c.place(name + ".beam", c.box_mesh("bank_beam", m["gold"], 15.8, 0.22, 0.26), (cx, 3.18, zc - back * L.BANK_POST_FRONT), coll=coll)
    c.place(name + ".roof", c.roof_mesh("bank_roof", m["roof"], 17.2, 5.8, 1.4), (cx, 3.4, zc - back * 0.1), coll=coll)
    # neon along the eaves and at the foot of the platform, paper lanterns under the roof
    front = zc - back * L.BANK_POST_FRONT
    c.place(name + ".neon_red", c.box_mesh("bank_neon", m["neon_red"], 15.8, 0.06, 0.06), (cx, 3.05, front - back * 0.16), coll=coll)
    c.place(name + ".neon_cyan", c.box_mesh("bank_neon_c", m["neon_cyan"], 15.8, 0.05, 0.05), (cx, 3.44, front - back * 0.16), coll=coll)
    c.place(name + ".neon_floor", c.box_mesh("bank_neon_floor", m["neon_red"], 15.6, 0.04, 0.08), (cx, 0.0, front - back * 0.5), coll=coll)
    for i, dx in enumerate((-6.0, -3.0, 0.0, 3.0, 6.0)):
        c.place("%s.paper%d" % (name, i), c.cylinder_mesh("paper_lantern", m["paper"], 0.17, 0.42, 10), (cx + dx, 2.5, front - back * 0.05), coll=coll)
    # light under the roof, where the sun does not reach. "fill" in the name: no fixture, so the game draws no glow
    c.marker("LIGHT_fill_" + name, (cx, 2.75, zc - back * 1.2), coll=c.collection("markers"), color=(1.0, 0.82, 0.62), intensity=16.0, radius=12.0)


def build():
    m = materials()
    coll = c.collection("architecture")
    mark = c.collection("markers")

    # the floor is its top face only: planar UVs have no tangent on a vertical side
    floor = c.plane_mesh("floor_main", m["floor"], 2 * L.WALL_X, L.WALL_NORTH - L.STAIR_Z0)
    c.planar_uv(floor, 2.0)
    c.place("floor.main", floor, (0, 0, (L.WALL_NORTH + L.STAIR_Z0) / 2), coll=coll)
    strip = c.plane_mesh("floor_strip", m["floor"], L.WALL_X - L.STAIR_HALF_X, L.STAIR_Z0 - L.WALL_SOUTH)
    c.planar_uv(strip, 2.0)
    for side in (-1, 1):
        c.place("floor.south%+d" % side, strip, (side * (L.WALL_X + L.STAIR_HALF_X) / 2, 0, (L.STAIR_Z0 + L.WALL_SOUTH) / 2), coll=coll)

    c.place("medallion.ring", c.cylinder_mesh("medallion_ring", m["gold"], L.MEDALLION_R + 0.25, 0.02, 64), (0, 0, 0), coll=coll)
    c.place("medallion.disc", c.cylinder_mesh("medallion_disc", m["stone_dark"], L.MEDALLION_R, 0.035, 64), (0, 0, 0), coll=coll)
    c.place("medallion.inner", c.cylinder_mesh("medallion_inner", m["gold"], 4.3, 0.045, 48), (0, 0, 0), coll=coll)
    c.place("medallion.core", c.cylinder_mesh("medallion_core", m["stone"], 4.1, 0.055, 48), (0, 0, 0), coll=coll)

    # outer walls
    depth = L.WALL_NORTH - L.WALL_SOUTH
    side_wall = c.box_mesh("wall_side", m["stone"], 0.6, L.WALL_H, depth + 1.2)
    side_cap = c.roof_mesh("wall_side_cap", m["roof"], 1.2, depth + 1.8, 0.4, 0.1)
    for side in (-1, 1):
        c.place("wall.side%+d" % side, side_wall, (side * (L.WALL_X + 0.3), 0, (L.WALL_NORTH + L.WALL_SOUTH) / 2), coll=coll)
        c.place("wall.side%+d.cap" % side, side_cap, (side * (L.WALL_X + 0.3), L.WALL_H, (L.WALL_NORTH + L.WALL_SOUTH) / 2), coll=coll)
    c.place("wall.north", c.box_mesh("wall_north", m["stone"], 2 * L.WALL_X, L.WALL_H, 0.6), (0, 0, L.WALL_NORTH + 0.3), coll=coll)
    south_len = L.WALL_X - L.STAIR_HALF_X - 0.55
    for side in (-1, 1):
        x = side * (L.STAIR_HALF_X + 0.55 + south_len / 2)
        c.place("wall.south%+d" % side, c.box_mesh("wall_south", m["stone"], south_len, L.WALL_H, 0.6), (x, 0, L.WALL_SOUTH - 0.3), coll=coll)
        c.place("wall.south%+d.cap" % side, c.box_mesh("wall_south_cap", m["roof"], south_len, 0.3, 1.2), (x, L.WALL_H, L.WALL_SOUTH - 0.3), coll=coll)

    # stage, terrace and the curved steps of the watch zone
    stage_depth = L.WALL_NORTH - L.STAGE_Z0
    c.place("stage", c.box_mesh("stage", m["stone"], 2 * L.STAGE_HALF_X, L.STAGE_Y, stage_depth), (0, 0, L.STAGE_Z0 + stage_depth / 2), coll=coll)
    c.place("stage.trim", c.box_mesh("stage_trim", m["gold"], 2 * L.STAGE_HALF_X + 0.1, 0.08, 0.1), (0, L.STAGE_Y - 0.08, L.STAGE_Z0 - 0.02), coll=coll)
    for side in (-1, 1):                                      # the terrace's bulge leaves the straight edge free outside the steps
        c.place("stage.neon%+d" % side, c.box_mesh("stage_neon", m["neon_red"], 5.6, 0.05, 0.05), (side * 12.6, L.STAGE_Y - 0.2, L.STAGE_Z0 - 0.04), coll=coll)
    for i in range(9):
        c.place("temple.paper%d" % i, c.cylinder_mesh("paper_lantern_big", m["paper"], 0.26, 0.6, 10),
                (-12.0 + 3.0 * i, L.STAGE_Y + L.TEMPLE_H - 0.9, L.TEMPLE_Z0 - 0.75), coll=coll)
    c.place("terrace", c.cylinder_mesh("terrace", m["stone"], L.STEP_R_IN, L.STAGE_Y, 64), (0, 0, L.STEP_CENTER_Z), coll=coll)
    tread = (L.STEP_R_OUT - L.STEP_R_IN) / L.STEP_COUNT
    for k in range(L.STEP_COUNT):
        mesh = c.sector_mesh("watch_step_%d" % k, m["stone_dark" if k % 2 else "stone"], L.STEP_R_OUT - tread * (k + 1),
                             L.STEP_R_OUT - tread * k, L.STEP_HALF_ANGLE, L.STEP_RISE * (k + 1), 32)
        c.place("watch.step%d" % k, mesh, (0, 0, L.STEP_CENTER_Z), coll=coll)

    # temple and the featured screen
    tz = (L.TEMPLE_Z0 + L.WALL_NORTH - 0.2) / 2
    td = L.WALL_NORTH - 0.2 - L.TEMPLE_Z0
    c.place("temple.body", c.box_mesh("temple_body", m["lacquer"], 2 * L.TEMPLE_HALF_X, L.TEMPLE_H, td), (0, L.STAGE_Y, tz), coll=coll)
    c.place("temple.beam", c.box_mesh("temple_beam", m["gold"], 2 * L.TEMPLE_HALF_X + 1.0, 0.4, td + 0.6), (0, L.STAGE_Y + L.TEMPLE_H, tz), coll=coll)
    c.place("temple.roof", c.roof_mesh("temple_roof", m["roof"], 31.0, 11.5, 2.6, 0.35), (0, L.STAGE_Y + L.TEMPLE_H + 0.4, tz - 0.6), coll=coll)
    c.place("temple.upper", c.box_mesh("temple_upper", m["lacquer"], 13.0, 2.4, 4.0), (0, L.STAGE_Y + L.TEMPLE_H + 2.4, tz), coll=coll)
    c.place("temple.upper.roof", c.roof_mesh("temple_upper_roof", m["roof"], 18.0, 7.5, 2.2, 0.3), (0, L.STAGE_Y + L.TEMPLE_H + 4.8, tz - 0.3), coll=coll)
    # a third, small tier, ridge bars, and a lantern hanging from each corner of the main roof
    top = L.STAGE_Y + L.TEMPLE_H + 4.8
    c.place("temple.crown", c.box_mesh("temple_crown", m["lacquer"], 6.0, 1.9, 2.6), (0, top + 1.4, tz), coll=coll)
    c.place("temple.crown.roof", c.roof_mesh("temple_crown_roof", m["roof"], 9.6, 5.0, 1.3, 0.22), (0, top + 3.3, tz - 0.15), coll=coll)
    c.place("temple.ridge", c.box_mesh("temple_ridge", m["gold"], 4.4, 0.16, 0.2), (0, top + 3.3 + 0.22 + 1.3 - 0.06, tz - 0.15), coll=coll)
    for side in (-1, 1):
        c.place("temple.corner%+d" % side, c.cylinder_mesh("paper_lantern_big", m["paper"], 0.26, 0.6, 10),
                (side * 14.9, L.STAGE_Y + L.TEMPLE_H - 0.5, tz - 0.6 - 5.3), coll=coll)
    for i, x in enumerate((-11.6, -7.3, 7.3, 11.6)):
        c.place("temple.column%d" % i, c.cylinder_mesh("temple_column", m["lacquer"], 0.38, L.TEMPLE_H, 12), (x, L.STAGE_Y, L.TEMPLE_Z0 - 0.45), coll=coll)
    sx, sy, sz = L.SCREEN
    c.place("screen.plinth", c.box_mesh("screen_plinth", m["stone_dark"], L.SCREEN_W + 1.0, sy - L.SCREEN_H / 2 - 0.3 - L.STAGE_Y, 0.8),
            (sx, L.STAGE_Y, sz + 0.25), coll=coll)
    c.place("screen.frame", c.box_mesh("screen_frame", m["gold"], L.SCREEN_W + 0.6, L.SCREEN_H + 0.6, 0.3), (sx, sy - L.SCREEN_H / 2 - 0.3, sz + 0.25), coll=coll)
    c.place("screen.featured", c.box_mesh("screen_panel", m["featured"], L.SCREEN_W, L.SCREEN_H, 0.1), (sx, sy - L.SCREEN_H / 2, sz + 0.06), coll=coll)
    c.marker("SCREEN_featured", L.SCREEN, math.pi, mark, width=L.SCREEN_W, height=L.SCREEN_H)

    for i, (x, z) in enumerate(L.BRAZIERS):
        name = "brazier_%s" % "LR"[i]
        c.place(name + ".base", c.box_mesh("brazier_base", m["stone_dark"], 0.9, 1.0, 0.9), (x, L.STAGE_Y, z), coll=coll)
        c.place(name + ".bowl", c.cylinder_mesh("brazier_bowl", m["gold"], 0.45, 0.4, 12, 0.7), (x, L.STAGE_Y + 1.0, z), coll=coll)
        c.place(name + ".fire", c.sphere_mesh("brazier_fire", m["fire"], 0.42, 1.25), (x, L.STAGE_Y + 1.65, z), coll=coll)
        c.marker("FX_ember_" + "LR"[i], (x, L.STAGE_Y + 1.7, z), coll=mark, rate=24.0, radius=0.5)
        c.marker("LIGHT_" + name, (x, L.STAGE_Y + 2.0, z), coll=mark, color=(1.0, 0.45, 0.15), intensity=60.0, radius=16.0)
    for i, (x, z) in enumerate(L.LIONS):
        name = "lion_%s" % "LR"[i]
        c.place(name + ".base", c.box_mesh("lion_base", m["stone_dark"], 1.1, 1.0, 1.5), (x, L.STAGE_Y, z), coll=coll)
        c.place(name + ".body", c.sphere_mesh("lion_body", m["stone"], 0.62, 1.15), (x, L.STAGE_Y + 1.65, z), coll=coll)
        c.place(name + ".head", c.sphere_mesh("lion_head", m["stone"], 0.4), (x, L.STAGE_Y + 2.45, z - 0.3), coll=coll)
        c.place(name + ".mane", c.sphere_mesh("lion_head", m["stone"], 0.4), (x, L.STAGE_Y + 2.38, z - 0.12), coll=coll, scale=(1.3, 1.25, 1.0))
        c.place(name + ".muzzle", c.sphere_mesh("lion_head", m["stone"], 0.4), (x, L.STAGE_Y + 2.36, z - 0.62), coll=coll, scale=(0.5, 0.4, 0.5))
        c.place(name + ".chest", c.sphere_mesh("lion_head", m["stone"], 0.4), (x, L.STAGE_Y + 1.75, z - 0.42), coll=coll, scale=(1.1, 1.3, 0.9))
        for k, dx in enumerate((-0.26, 0.26)):
            c.place("%s.leg%d" % (name, k), c.cylinder_mesh("lion_leg", m["stone"], 0.13, 1.0, 8, 0.11), (x + dx, L.STAGE_Y + 1.0, z - 0.52), coll=coll)
            c.place("%s.paw%d" % (name, k), c.sphere_mesh("lion_head", m["stone"], 0.4), (x + dx, L.STAGE_Y + 1.08, z - 0.6), coll=coll, scale=(0.42, 0.3, 0.55))
            c.place("%s.ear%d" % (name, k), c.sphere_mesh("lion_head", m["stone"], 0.4), (x + dx, L.STAGE_Y + 2.84, z - 0.22), coll=coll, scale=(0.28, 0.3, 0.2))
    for i, (x, z) in enumerate(L.NORTH_BANNERS):
        banner(coll, m, "banner_north_%s" % "LR"[i], x, L.STAGE_Y, z, 7.6, 1.6, 5.4)
    for i, (x, z) in enumerate(L.SOUTH_BANNERS):
        banner(coll, m, "banner_south_%s" % "LR"[i], x, 0, z, 5.6, 1.4, 3.8)
    for i, (x, z) in enumerate(L.LANTERNS):
        lantern(coll, m, "lantern_%d" % i, x, 0, z)

    # garden islands with a blossom tree each
    for i, (x, z) in enumerate(L.ISLANDS):
        c.place("island%d.wall" % i, c.cylinder_mesh("island_wall", m["stone_dark"], L.ISLAND_R, 0.5, 24), (x, 0, z), coll=coll)
        c.place("island%d.soil" % i, c.cylinder_mesh("island_soil", m["foliage"], L.ISLAND_R - 0.3, 0.58, 24), (x, 0, z), coll=coll)
        tree(coll, m, "island%d" % i, x, 0.55, z, 2.8, 1.9)

    for i, (x, z) in enumerate(L.SIDE_TREES):
        c.place("ring%d.wall" % i, c.cylinder_mesh("ring_wall", m["stone_dark"], 1.1, 0.4, 16), (x, 0, z), coll=coll)
        c.place("ring%d.soil" % i, c.cylinder_mesh("ring_soil", m["foliage"], 0.9, 0.46, 16), (x, 0, z), coll=coll)
        tree(coll, m, "side%d" % i, x, 0.44, z, 2.9, 1.7)
    # petals on the ground under every tree and drifted across the yard
    petals = c.scatter_mesh("petal_patch", m["petal"], 150, 5.6, 11)
    drift = c.scatter_mesh("petal_drift", m["petal"], 60, 4.0, 12)
    for i, (x, z) in enumerate(L.ISLANDS):
        c.place("petals.tree%d" % i, petals, (x, 0.012, z), i * 1.3, coll=coll)
    for i, (x, z) in enumerate(L.SIDE_TREES):                 # the smaller patch: the wall is 2.4 m away
        c.place("petals.side%d" % i, drift, (x - math.copysign(1.2, x), 0.012, z), i * 1.7, coll=coll)
    for i, (x, z) in enumerate(((-7.5, -9.0), (8.2, -7.6), (-19.0, 3.2), (19.5, 2.4), (-9.0, 8.6), (9.4, 8.9), (0.5, -12.5), (-21.0, -6.0), (21.5, -5.4))):
        c.place("petals.drift%d" % i, drift, (x, 0.012, z), i * 0.9, coll=coll)

    # cabinet banks, garden beds behind them
    for name, cx, zc, back in (("bank_nw", -23, L.NORTH_Z, 1), ("bank_ne", 23, L.NORTH_Z, 1),
                               ("bank_sw", -23, L.SOUTH_Z, -1), ("bank_se", 23, L.SOUTH_Z, -1)):
        pavilion(coll, m, name, cx, zc, back)
    for i, range_ in enumerate(("01-05", "06-10", "11-15", "16-20")):
        x, _, z, yaw = L.cabinet((1, 6, 11, 16)[i] - 1 + 2)
        c.marker("LABEL_" + range_, (x, 2.75, z + math.cos(yaw) * 2.4), yaw, mark)
    bed_n = c.box_mesh("bed_north", m["foliage"], 15.0, 0.6, 10.3)
    bed_s = c.box_mesh("bed_south", m["foliage"], 22.5, 0.5, 5.3)
    for side in (-1, 1):
        c.place("bed.north%+d" % side, bed_n, (side * 24.1, 0, 18.5), coll=coll)
        c.place("bed.south%+d" % side, bed_s, (side * 20.4, 0, -17.0), coll=coll)
        tree(coll, m, "garden_n%+d_a" % side, side * 21.0, 0.6, 18.0, 3.4, 2.2)
        tree(coll, m, "garden_n%+d_b" % side, side * 27.5, 0.6, 20.0, 2.6, 1.7)
        tree(coll, m, "garden_s%+d" % side, side * 26.0, 0.5, -17.2, 2.4, 1.5)
        tree(coll, m, "garden_s%+d_b" % side, side * 18.5, 0.5, -17.4, 2.8, 1.8)
        for i, (px, pz, ph) in enumerate(L.PINES):
            pine(coll, m, "pine%+d_%d" % (side, i), side * px, 0.6 if pz > 0 else 0.5, pz, ph)

    # benches
    for side in (-1, 1):
        zc = (L.BENCH_Z[0] + L.BENCH_Z[-1]) / 2
        c.place("bench%+d.seat" % side, c.box_mesh("bench_seat", m["wood"], 0.7, 0.45, 4.4), (side * (L.BENCH_X + 0.1), 0, zc), coll=coll)
        c.place("bench%+d.back" % side, c.box_mesh("bench_back", m["wood"], 0.12, 0.55, 4.4), (side * (L.BENCH_X + 0.5), 0.45, zc), coll=coll)

    # south gate and the stairs out
    for side in (-1, 1):
        c.place("gate.post%+d" % side, c.cylinder_mesh("gate_post", m["lacquer"], 0.3, 5.6, 12), (side * 3.7, 0, L.STAIR_Z0 - 0.4), coll=coll)
        c.place("gate.rail%+d" % side, c.box_mesh("gate_rail", m["stone_dark"], 0.5, 1.0, L.STAIR_Z0 - L.WALL_SOUTH),
                (side * (L.STAIR_HALF_X + 0.25), 0, (L.STAIR_Z0 + L.WALL_SOUTH) / 2), coll=coll)
        c.place("gate.well%+d" % side, c.box_mesh("gate_well", m["stone"], 0.6, L.WALL_H + L.STAIR_DROP + 0.2, L.WALL_SOUTH - L.LANDING_Z + 0.6),
                (side * (L.STAIR_HALF_X + 0.3), -L.STAIR_DROP - 0.2, (L.WALL_SOUTH + L.LANDING_Z - 0.6) / 2), coll=coll)
    c.place("gate.lintel", c.box_mesh("gate_lintel", m["lacquer"], 9.2, 0.45, 0.5), (0, 4.6, L.STAIR_Z0 - 0.4), coll=coll)
    c.place("gate.top", c.roof_mesh("gate_top", m["roof"], 11.0, 1.6, 0.7, 0.15), (0, 5.45, L.STAIR_Z0 - 0.4), coll=coll)
    run = (L.STAIR_Z0 - L.STAIR_Z1) / L.STAIR_STEPS
    rise = L.STAIR_DROP / L.STAIR_STEPS
    for k in range(L.STAIR_STEPS):
        height = L.STAIR_DROP + 0.2 - rise * (k + 1)
        c.place("stairs.step%d" % k, c.box_mesh("stair_step_%d" % k, m["stone_dark" if k % 2 else "stone"], 2 * L.STAIR_HALF_X, height, run),
                (0, -L.STAIR_DROP - 0.2, L.STAIR_Z0 - run * (k + 0.5)), coll=coll)
    c.place("stairs.landing", c.box_mesh("stair_landing", m["stone"], 2 * L.STAIR_HALF_X, 0.2, L.STAIR_Z1 - L.LANDING_Z),
            (0, -L.STAIR_DROP - 0.2, (L.STAIR_Z1 + L.LANDING_Z) / 2), coll=coll)
    c.place("gate.door", c.box_mesh("gate_door", m["lacquer"], 2 * L.STAIR_HALF_X, L.WALL_H + L.STAIR_DROP, 0.4), (0, -L.STAIR_DROP, L.LANDING_Z - 0.2), coll=coll)
    c.place("gate.door.trim", c.box_mesh("gate_door_trim", m["gold"], 2 * L.STAIR_HALF_X, 0.15, 0.46), (0, 1.6, L.LANDING_Z - 0.2), coll=coll)

    c.marker("SPAWN_main", L.SPAWN, 0.0, mark)
    for name, (pos, target) in L.CAMERAS.items():
        c.look_marker("CAM_" + name, pos, target, mark, fov=55.0)
    c.look_marker("SUN_main", (34, 20, 30), (0, 0, 0), mark, color=(1.0, 0.48, 0.26), intensity=2.0)     # low, behind the temple's east end
