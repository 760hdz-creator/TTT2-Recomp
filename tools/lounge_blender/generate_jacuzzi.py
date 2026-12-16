"""The hot pool on the east side of the courtyard: a round stone tub with a wooden rim and a step around it, lit from
under the water, with steam over it and four places (MOB_ markers) where the game's mobs sit (lounge_mobs.h).
The water and the steam are cards and a disc: the game draws them moving (materials with extras water / steam)."""
import math

import common as c
import layout as L


def build():
    coll = c.collection("architecture")
    mark = c.collection("markers")
    x, z = L.JACUZZI
    r_in, r_out, wall, water = L.JACUZZI_R_IN, L.JACUZZI_R_OUT, L.JACUZZI_WALL, L.JACUZZI_WATER
    stone = c.material("M_pool_stone", (0.30, 0.29, 0.33), roughness=0.8, surface="stone", tile=1.6)
    tile = c.material("M_pool_tile", (0.05, 0.22, 0.26), roughness=0.35, emissive=(0.05, 0.5, 0.55), strength=0.6)
    wood = c.material("M_pool_wood", (0.24, 0.13, 0.08), roughness=0.55, surface="wood")
    gold = c.material("M_pool_gold", (0.83, 0.62, 0.22), roughness=0.3, metallic=1.0, surface="metal")
    lamp = c.material("M_pool_lamp", (0.3, 0.9, 0.9), emissive=(0.2, 0.95, 1.0), strength=5.0)
    water_mat = c.material("M_pool_water", (0.05, 0.40, 0.45), roughness=0.1)
    water_mat["water"] = 1.0
    steam = c.material("M_pool_steam", (0.85, 0.9, 0.95), roughness=1.0)
    steam["steam"] = 1.0
    steam.use_backface_culling = False

    c.place("pool.step", c.sector_mesh("pool_step", stone, r_out, r_out + 0.55, math.pi, 0.26, 40), (x, 0, z), coll=coll)
    c.place("pool.wall", c.sector_mesh("pool_wall", stone, r_in, r_out, math.pi, wall, 40), (x, 0, z), coll=coll)
    c.place("pool.rim", c.sector_mesh("pool_rim", wood, r_in - 0.06, r_out + 0.08, math.pi, 0.06, 40), (x, wall, z), coll=coll)
    c.place("pool.band", c.sector_mesh("pool_band", gold, r_out, r_out + 0.02, math.pi, 0.05, 40), (x, wall - 0.14, z), coll=coll)
    c.place("pool.floor", c.cylinder_mesh("pool_floor", tile, r_in + 0.02, L.JACUZZI_FLOOR, 40), (x, 0, z), coll=coll)
    c.place("pool.lining", c.sector_mesh("pool_lining", tile, r_in - 0.01, r_in + 0.005, math.pi, wall - 0.02, 40), (x, 0, z), coll=coll)
    c.place("pool.water", c.cylinder_mesh("pool_water", water_mat, r_in, 0.004, 40), (x, water, z), coll=coll)
    for k in range(8):                                         # lamps under the water, around the wall
        a = math.tau * (k + 0.5) / 8
        c.place("pool.lamp%d" % k, c.sphere_mesh("pool_lamp", lamp, 0.07), (x + (r_in - 0.06) * math.sin(a), 0.26, z + (r_in - 0.06) * math.cos(a)), coll=coll)
    for k in range(3):
        c.place("pool.steam%d" % k, c.art_mesh("pool_steam", steam, r_in * 2.1, 2.6), (x, water + 1.3, z), k * math.pi / 3, coll=coll)
    c.marker("LIGHT_pool", (x, water + 0.5, z), coll=mark, color=(0.25, 0.9, 1.0), intensity=14.0, radius=7.0)
    # a towel rack and two stools beside it
    c.place("pool.rack", c.boxes_mesh("pool_rack", wood, [(0.06, 1.1, 0.06, -0.55, 0, 0), (0.06, 1.1, 0.06, 0.55, 0, 0),
                                                          (1.2, 0.05, 0.05, 0, 1.05, 0), (1.2, 0.05, 0.05, 0, 0.6, 0)]),
            (x - 0.4, 0, z - r_out - 1.05), coll=coll)
    towel = c.material("M_pool_towel", (0.85, 0.83, 0.78), roughness=0.95)
    c.place("pool.towels", c.boxes_mesh("pool_towels", towel, [(0.42, 0.5, 0.09, -0.25, 0.57, 0), (0.36, 0.42, 0.09, 0.28, 0.65, 0)]),
            (x - 0.4, 0, z - r_out - 1.05), coll=coll)
    # the mobs: on the floor against the wall, facing the middle
    for i in range(L.JACUZZI_MOBS):
        a = math.tau * (i + 0.5) / L.JACUZZI_MOBS
        c.marker("MOB_%d" % (i + 1), (x + L.JACUZZI_SEAT_R * math.sin(a), L.JACUZZI_FLOOR, z + L.JACUZZI_SEAT_R * math.cos(a)), a + math.pi, mark)
