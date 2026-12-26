"""Grass for the garden beds of the temple courtyard, built from arithmetic: tufts of small cut-out cards whose
pictures (blades, seed heads, a few flowers) are drawn here. Nothing is loaded from a file.

A bed's top keeps its flat face (the "grass" texture set of generate_textures.py); the tufts stand on it. Every card
is seen from both sides and its normals lean up, so that a tuft takes the light of the ground it stands on instead of
one bright and one dark side."""
import math
import random

import bmesh
import bpy
import numpy as np

import common as c
import generate_trees as T

SIZE = T.SIZE


def _blade(colour, alpha, rng, x, reach, lean, width, base, tip):
    """One blade from the bottom edge: three pieces that bend over more and more, thinner and lighter upwards."""
    at, heading = (x, 1.0), -math.pi / 2 + lean
    for k in range(4):
        t = (k + 1) / 4
        step = reach / 4
        to = (at[0] + step * math.cos(heading), at[1] + step * math.sin(heading))
        tint = tuple(b + (p - b) * t ** 0.8 for b, p in zip(base, tip))
        T._stroke(colour, alpha, at, to, width * (1 - 0.72 * t) + 0.9, tint)
        at, heading = to, heading + lean * (0.5 + 0.5 * t)


def grass_image(name, seed, blades, height, spread, seeds=0):
    """A tuft: `blades` blades up to `height` of the card, fanned out by up to `spread` radians. The back ones are
    drawn first and darker. `seeds`: how many stalks carry a seed head."""
    rng = random.Random(seed)
    colour, alpha = np.zeros((SIZE, SIZE, 3)), np.zeros((SIZE, SIZE))
    for k in range(blades):
        depth = k / max(blades - 1, 1)                         # 0 at the back
        x = 0.5 + (rng.random() - 0.5) * 0.74 * (0.55 + 0.45 * rng.random())
        lean = (x - 0.5) * 1.6 * spread + (rng.random() - 0.5) * spread * 0.9
        reach = height * (0.45 + 0.55 * rng.random()) * (0.75 + 0.25 * depth)
        green = (0.55 + 0.45 * depth) * (0.8 + 0.4 * rng.random())
        yellow = rng.random() * 0.35
        base = (0.035 * green, 0.10 * green, 0.045 * green)
        tip = ((0.16 + 0.16 * yellow) * green, (0.40 + 0.06 * yellow) * green, 0.13 * green)
        _blade(colour, alpha, rng, x, reach, lean, 3.4 + 1.6 * rng.random(), base, tip)
    for _ in range(seeds):                                     # a thin stalk with a head of grains
        x, lean = 0.5 + (rng.random() - 0.5) * 0.5, (rng.random() - 0.5) * 0.35
        top = (x + 0.9 * height * math.sin(lean), 1.0 - 0.93 * height * math.cos(lean))
        T._stroke(colour, alpha, (x, 1.0), top, 1.6, (0.20, 0.30, 0.12))
        for g in range(9):
            t = g / 8
            at = (top[0] + (x - top[0]) * 0.16 * t, top[1] + (1.0 - top[1]) * 0.16 * t)
            side = (-1 if g % 2 else 1) * 0.012
            T._stroke(colour, alpha, at, (at[0] + side, at[1] - 0.012), 3.0, (0.52, 0.44, 0.20))
    return T._image(name, colour, alpha)


def flower_image(name, seed, petals):
    """Low leaves and a few thin stems, each with a small flower of five petals. `petals`: the colours to draw from."""
    rng = random.Random(seed)
    colour, alpha = np.zeros((SIZE, SIZE, 3)), np.zeros((SIZE, SIZE))
    for _ in range(16):
        x = 0.5 + (rng.random() - 0.5) * 0.6
        _blade(colour, alpha, rng, x, 0.22 + 0.2 * rng.random(), (x - 0.5) * 2.4 + (rng.random() - 0.5) * 0.6, 4.5,
               (0.03, 0.09, 0.04), (0.13, 0.33, 0.12))
    y, x = np.mgrid[0:SIZE, 0:SIZE]
    gx, gy = (x + 0.5) / SIZE, (y + 0.5) / SIZE
    for _ in range(7):
        bx, lean = 0.5 + (rng.random() - 0.5) * 0.5, (rng.random() - 0.5) * 0.5
        reach = 0.45 + 0.4 * rng.random()
        top = (bx + reach * math.sin(lean), 1.0 - reach * math.cos(lean))
        T._stroke(colour, alpha, (bx, 1.0), top, 1.5, (0.10, 0.26, 0.10))
        petal, size, turn = rng.choice(petals), 0.045 + 0.02 * rng.random(), rng.random() * math.tau
        dx, dy = gx - top[0], gy - top[1]
        far, angle = np.hypot(dx, dy), np.arctan2(dy, dx) - turn
        edge = size * (0.45 + 0.55 * np.abs(np.cos(2.5 * angle)) ** 0.6)
        cover = np.clip((edge - far) * SIZE / 1.5, 0, 1)
        tint = np.where((far < size * 0.22)[..., None], np.asarray((0.95, 0.72, 0.15)), np.asarray(petal) * (0.85 + 0.15 * rng.random()))
        colour = colour * (1 - cover[..., None]) + tint * cover[..., None]
        alpha = np.maximum(alpha, cover)
    return T._image(name, colour, alpha)


def materials(m):
    """Adds the grass materials to the level's set."""
    m["grass"] = T.card_material("M_grass_tuft", grass_image("grass_tuft", 21, 64, 0.82, 0.55))
    m["grass_tall"] = T.card_material("M_grass_tall", grass_image("grass_tall", 22, 30, 0.96, 0.30, seeds=7))
    m["flowers"] = T.card_material("M_grass_flowers", flower_image("grass_flowers", 23, ((0.96, 0.95, 0.90), (0.98, 0.72, 0.84), (0.80, 0.74, 0.98))),
                                   emissive=(1.0, 0.8, 0.9), strength=0.05)
    return m


_made = {}


def _lean_normals(mesh):
    """Every corner's normal: mostly up, a little towards its card's front (a normal must stay on its face's side)."""
    up = c.B(0, 1, 0)
    normals = []
    for poly in mesh.polygons:
        n = (up * 0.88 + poly.normal * 0.47).normalized()
        normals.extend([n] * poly.loop_total)
    if hasattr(mesh, "use_auto_smooth"):                       # Blender before 4.1
        mesh.use_auto_smooth = True
    mesh.normals_split_custom_set(normals)


def _tufts(name, mat, places, rng, width, height, cards=2):
    """`places`: (x, z) on the bed's top. One tuft is `cards` upright cards through its middle."""
    bm = bmesh.new()
    uv = bm.loops.layers.uv.new("UVMap")
    for x, z in places:
        w, h = width * (0.7 + 0.6 * rng.random()), height * (0.65 + 0.7 * rng.random())
        turn = rng.random() * math.tau
        for k in range(cards):
            a = turn + math.pi * k / cards + (rng.random() - 0.5) * 0.5
            across = c.Vector((math.cos(a), 0, math.sin(a))) * (w / 2)
            tilt = c.Vector((-math.sin(a), 0, math.cos(a))) * (h * 0.16 * (rng.random() - 0.5))
            up = c.Vector((0, h / 2, 0)) + tilt
            centre = c.Vector((x, h / 2 - 0.03, z)) + tilt
            T._card(bm, uv, centre, across, up, (-math.sin(a), 0.2, math.cos(a)))
    mesh = T._cards_mesh(name, bm, mat)
    _lean_normals(mesh)
    return mesh


def _cover(key, m, inside, x0, x1, z0, z1, seed):
    """The three tuft meshes of one bed shape: points drawn in the box, kept where `inside` says."""
    if key in _made:
        return _made[key]
    rng = random.Random(seed)
    area = (x1 - x0) * (z1 - z0)

    def places(per_metre):
        out = []
        for _ in range(int(area * per_metre)):
            x, z = x0 + (x1 - x0) * rng.random(), z0 + (z1 - z0) * rng.random()
            if inside(x, z):
                out.append((x, z))
        return out

    made = (_tufts("grass_%s" % key, m["grass"], places(15.0), rng, 0.66, 0.38),
            _tufts("grass_tall_%s" % key, m["grass_tall"], places(1.3), rng, 0.55, 0.78),
            _tufts("grass_flowers_%s" % key, m["flowers"], places(0.55), rng, 0.42, 0.40))
    _made[key] = made
    return made


def _place(coll, name, meshes, x, top, z):
    for part, mesh in zip(("tufts", "tall", "flowers"), meshes):
        c.place("%s.%s" % (name, part), mesh, (x, top, z), coll=coll)


def cover_box(coll, m, name, key, x, top, z, sx, sz, seed, margin=0.12):
    """Grass over a bed sx by sz whose top face is at height `top`, centred on (x, z)."""
    hx, hz = sx / 2 - margin, sz / 2 - margin
    _place(coll, name, _cover(key, m, lambda px, pz: True, -hx, hx, -hz, hz, seed), x, top, z)


def cover_disc(coll, m, name, key, x, top, z, radius, seed, margin=0.1):
    r = radius - margin
    _place(coll, name, _cover(key, m, lambda px, pz: px * px + pz * pz < r * r, -r, r, -r, r, seed), x, top, z)
