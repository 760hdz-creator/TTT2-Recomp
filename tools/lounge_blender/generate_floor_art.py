"""The picture in the middle of the courtyard floor: a lacquer and gold medallion drawn here with numpy (a rising-sun
burst of sixteen rays inside toothed and knotted rings), no outside file or picture. Over its middle lies the lounge's
own crest; where the game has the player's logo (common.art_material) that lies there instead."""
import math

import bpy
import numpy as np

import common as c
import generate_trees as T

SIZE = 1024
GOLD, GOLD_DEEP = (0.86, 0.62, 0.20), (0.45, 0.27, 0.07)
RED, RED_DEEP, DARK = (0.62, 0.05, 0.06), (0.24, 0.02, 0.03), (0.035, 0.03, 0.045)


def _band(r, low, high, soft):
    """1 between low and high (in r), fading over `soft` at both edges."""
    return np.clip((r - low) / soft, 0, 1) * np.clip((high - r) / soft, 0, 1)


def image():
    if "floor_medallion" in bpy.data.images:
        return bpy.data.images["floor_medallion"]
    y, x = np.mgrid[0:SIZE, 0:SIZE]
    px, py = (x + 0.5) / SIZE * 2 - 1, 1 - (y + 0.5) / SIZE * 2          # -1..1, up is the picture's top
    r, a = np.hypot(px, py), np.arctan2(px, py)                          # angle from the top, clockwise
    soft = 2.5 / SIZE
    colour = np.empty((SIZE, SIZE, 3))
    colour[:] = DARK

    def paint(mask, tint):
        colour[:] = colour * (1 - mask[..., None]) + np.asarray(tint) * mask[..., None]

    # the burst: sixteen rays that widen outward, red on dark, each with a gold edge
    rays = 16
    phase = (a / math.tau * rays) % 1.0
    across = np.abs(phase - 0.5) * 2                                     # 0 in a ray's middle, 1 between rays
    field = _band(r, 0.50, 0.84, soft)
    paint(field * np.clip((0.56 - across) * r * 60, 0, 1), RED)
    paint(field * np.clip((0.56 - across) * r * 60, 0, 1) * np.clip((r - 0.5) / 0.34, 0, 1)[...] * 0.55, RED_DEEP)
    paint(field * _band(across, 0.53, 0.62, 0.02), GOLD)
    # rings: the rim, a toothed ring pointing inward, a ring of knots, the middle's frame
    paint(_band(r, 0.955, 1.01, soft), GOLD)
    paint(_band(r, 0.925, 0.945, soft), GOLD_DEEP)
    teeth = 48
    tooth = np.abs((a / math.tau * teeth) % 1.0 - 0.5) * 2               # 0 at a tooth's point
    paint(_band(r, 0.845, 0.925, soft) * np.clip(((r - 0.845) / 0.08 - tooth) * 14, 0, 1), GOLD)
    paint(_band(r, 0.838, 0.852, soft), GOLD)
    knots = 32
    ka = (np.round(a / math.tau * knots) / knots) * math.tau
    paint(np.clip((0.017 - np.hypot(px - 0.475 * np.sin(ka), py - 0.475 * np.cos(ka))) / soft, 0, 1), GOLD)
    paint(_band(r, 0.497, 0.512, soft), GOLD)
    paint(_band(r, 0.428, 0.446, soft), GOLD)
    # the middle: dark lacquer with a faint red glow and an eight-pointed star in thin gold lines
    paint(np.clip((0.428 - r) / soft, 0, 1) * np.clip(1 - r / 0.43, 0, 1) * 0.5, RED_DEEP)
    for turn in (0.0, math.pi / 4):
        qx = px * math.cos(turn) - py * math.sin(turn)
        qy = px * math.sin(turn) + py * math.cos(turn)
        square = np.maximum(np.abs(qx), np.abs(qy))
        paint(_band(square, 0.285, 0.297, soft) * np.clip((0.428 - r) / soft, 0, 1), GOLD_DEEP)
    alpha = np.clip((1.0 - r) / soft, 0, 1)
    pixels = np.dstack([colour, alpha])[::-1].astype(np.float32)
    made = bpy.data.images.new("floor_medallion", SIZE, SIZE, alpha=True)
    made.pixels.foreach_set(pixels.ravel())
    made.pack()
    return made


def build(coll, radius, y):
    """The medallion `radius` metres across its half, lying at height y, its top to the north (+Z)."""
    picture = T.card_material("M_floor_medallion", image())
    picture["glow"] = 0.12
    c.place("medallion.picture", c.art_mesh("medallion_picture", picture, radius * 2, radius * 2, flat=True), (0, y, 0), coll=coll)
    c.place("medallion.crest", c.laid_flat("medallion_crest", c.emblem_mesh("medallion_crest_up", c.crest_material(), radius * 0.36, 0.03)),
            (0, y + 0.02, 0), coll=coll)
    wide = radius * 0.8
    c.place("medallion.art", c.art_mesh("medallion_art", c.art_material(), wide, wide / c.ART_ASPECT, flat=True), (0, y + 0.045, 0), coll=coll)
