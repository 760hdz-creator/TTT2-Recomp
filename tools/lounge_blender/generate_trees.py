"""Trees for the temple courtyard, built from arithmetic: a trunk that forks into limbs and twigs, and a crown of
small cut-out cards (blossom sprays, pine boughs) whose pictures are drawn here too. Nothing is loaded from a file."""
import math
import random

import bmesh
import bpy
import numpy as np
from mathutils import Vector

import common as c

SIZE = 256                                                    # texels a side of a card's picture


# ---- pictures ---------------------------------------------------------------------------------------------------
def _image(name, colour, alpha):
    """A packed RGBA image from colour (n, n, 3) and alpha (n, n), row 0 at the top. Where nothing is drawn the colour
    is the picture's mean, so the cut-out's edge does not darken when the texture is filtered."""
    if name in bpy.data.images:
        return bpy.data.images[name]
    mean = (colour * alpha[..., None]).sum((0, 1)) / max(alpha.sum(), 1e-6)
    rgb = colour * alpha[..., None] + mean * (1 - alpha[..., None])
    solid = np.clip(alpha * 1.6, 0, 1)                         # a mip level keeps more of a thin needle
    pixels = np.dstack([rgb, solid])[::-1].astype(np.float32)
    image = bpy.data.images.new(name, SIZE, SIZE, alpha=True)
    image.pixels.foreach_set(pixels.ravel())
    image.pack()
    return image


def _grid():
    y, x = np.mgrid[0:SIZE, 0:SIZE]
    return (x + 0.5) / SIZE, (y + 0.5) / SIZE


def _stroke(colour, alpha, a, b, width, tint):
    """A line from a to b (unit square), `width` texels wide, painted over what is there."""
    x0, x1 = max(int((min(a[0], b[0])) * SIZE - width - 2), 0), min(int((max(a[0], b[0])) * SIZE + width + 3), SIZE)
    y0, y1 = max(int((min(a[1], b[1])) * SIZE - width - 2), 0), min(int((max(a[1], b[1])) * SIZE + width + 3), SIZE)
    if x0 >= x1 or y0 >= y1:
        return
    y, x = np.mgrid[y0:y1, x0:x1]
    px, py = (x + 0.5) / SIZE - a[0], (y + 0.5) / SIZE - a[1]
    dx, dy = b[0] - a[0], b[1] - a[1]
    along = np.clip((px * dx + py * dy) / max(dx * dx + dy * dy, 1e-9), 0, 1)
    far = np.hypot(px - along * dx, py - along * dy) * SIZE
    cover = np.clip(width * 0.5 + 0.5 - far, 0, 1)
    colour[y0:y1, x0:x1] = colour[y0:y1, x0:x1] * (1 - cover[..., None]) + np.asarray(tint) * cover[..., None]
    alpha[y0:y1, x0:x1] = np.maximum(alpha[y0:y1, x0:x1], cover)


def blossom_image(name, seed, petal, heart):
    """A spray of five-petalled flowers on a few twigs."""
    rng = random.Random(seed)
    x, y = _grid()
    colour, alpha = np.zeros((SIZE, SIZE, 3)), np.zeros((SIZE, SIZE))
    for _ in range(4):                                         # twigs from the middle
        a, reach = rng.random() * math.tau, 0.25 + 0.2 * rng.random()
        _stroke(colour, alpha, (0.5, 0.5), (0.5 + reach * math.cos(a), 0.5 + reach * math.sin(a)), 2.2, (0.16, 0.09, 0.07))
    for _ in range(46):
        r, a = 0.43 * math.sqrt(rng.random()), rng.random() * math.tau
        cx, cy, size, turn = 0.5 + r * math.cos(a), 0.5 + r * math.sin(a), 0.045 + 0.04 * rng.random(), rng.random() * math.tau
        dx, dy = x - cx, y - cy
        far, angle = np.hypot(dx, dy), np.arctan2(dy, dx) - turn
        edge = size * (0.5 + 0.5 * np.abs(np.cos(2.5 * angle)) ** 0.7)
        cover = np.clip((edge - far) * SIZE / 1.5, 0, 1)
        mix = np.clip(far / size, 0, 1)[..., None]
        shade = 0.86 + 0.14 * rng.random()
        tint = (np.asarray(heart) * (1 - mix) + np.asarray(petal) * mix) * shade
        tint = np.where((far < size * 0.16)[..., None], np.asarray((0.78, 0.25, 0.38)), tint)
        colour = colour * (1 - cover[..., None]) + tint * cover[..., None]
        alpha = np.maximum(alpha, cover)
    return _image(name, colour, alpha)


def pine_image(name, seed):
    """A bough seen from above: a twig up the middle with side twigs, all set with needles."""
    rng = random.Random(seed)
    colour, alpha = np.zeros((SIZE, SIZE, 3)), np.zeros((SIZE, SIZE))

    def needles(a, b, count, length):
        dx, dy = b[0] - a[0], b[1] - a[1]
        heading = math.atan2(dy, dx)
        for k in range(count):
            t = (k + rng.random()) / count
            at = (a[0] + dx * t, a[1] + dy * t)
            lean = heading + rng.choice((-1, 1)) * math.radians(22 + 40 * rng.random())
            reach = length * (0.65 + 0.5 * rng.random()) * (1 - 0.35 * t)
            green = 0.75 + 0.5 * rng.random()
            _stroke(colour, alpha, at, (at[0] + reach * math.cos(lean), at[1] + reach * math.sin(lean)), 2.3,
                    (0.07 * green, 0.21 * green, 0.12 * green))
        _stroke(colour, alpha, a, b, 2.4, (0.17, 0.11, 0.08))

    for k in range(7):                                         # side twigs, lower ones longer
        t = 0.12 + 0.11 * k
        side = -1 if k % 2 else 1
        reach = 0.34 * (1 - 0.55 * t)
        base = (0.5, 0.98 - 0.93 * t)
        needles(base, (0.5 + side * reach, base[1] - reach * 0.75), 70, 0.13)
    needles((0.5, 0.98), (0.5, 0.06), 170, 0.17)
    return _image(name, colour, alpha)


def card_material(name, image, emissive=None, strength=0.0):
    """A cut-out, seen from both sides: the picture's alpha, rounded, is the glTF mask."""
    fresh = name not in bpy.data.materials
    mat = c.material(name, (1.0, 1.0, 1.0), emissive=emissive, strength=strength, roughness=0.9, image=image)
    if fresh:
        nodes, links = mat.node_tree.nodes, mat.node_tree.links
        bsdf = next(n for n in nodes if n.type == "BSDF_PRINCIPLED")
        tex = next(n for n in nodes if n.type == "TEX_IMAGE")
        cut = nodes.new("ShaderNodeMath")
        cut.operation = "ROUND"
        links.new(tex.outputs["Alpha"], cut.inputs[0])
        links.new(cut.outputs[0], bsdf.inputs["Alpha"])
        mat.use_backface_culling = False
        if hasattr(mat, "blend_method"):
            mat.blend_method = "CLIP"
    return mat


def materials(m):
    """Adds the tree materials to the level's set."""
    m["bark"] = c.material("M_bark", (0.17, 0.11, 0.09), roughness=0.9, surface="wood", tile=0.9)
    m["spray"] = card_material("M_blossom_spray", blossom_image("blossom_spray", 3, (1.0, 0.80, 0.88), (0.97, 0.58, 0.74)),
                               emissive=(1.0, 0.35, 0.55), strength=0.10)
    m["spray_deep"] = card_material("M_blossom_spray_deep", blossom_image("blossom_spray_deep", 4, (0.96, 0.58, 0.73), (0.86, 0.34, 0.54)),
                                    emissive=(1.0, 0.28, 0.5), strength=0.08)
    m["needles"] = card_material("M_pine_bough", pine_image("pine_bough", 5))
    return m


# ---- shapes (game axes: x right, y up, z forward) -----------------------------------------------------------------
def _tube(bm, points, radii, sides):
    """A bent, tapering tube through `points`, closed at its far end."""
    rings, side = [], None
    for i, p in enumerate(points):
        along = (points[min(i + 1, len(points) - 1)] - points[max(i - 1, 0)]).normalized()
        if side is not None:
            side = side - along * side.dot(along)
        if side is None or side.length < 1e-6:
            side = along.orthogonal()
        side = side.normalized()
        other = along.cross(side)
        rings.append([bm.verts.new(c.B(*(p + (side * math.cos(a) + other * math.sin(a)) * radii[i])))
                      for a in (math.tau * k / sides for k in range(sides))])
    for low, high in zip(rings, rings[1:]):
        for k in range(sides):
            bm.faces.new((low[k], low[(k + 1) % sides], high[(k + 1) % sides], high[k]))
    bm.faces.new(rings[-1])


def _limb(bm, rng, start, heading, length, radius, depth, tips, bend=0.22, lift=0.10, sides=7):
    """One limb and everything that grows on it. `tips` collects (point, direction, depth) where foliage goes."""
    steps = 4 if depth else 3
    points, radii, at, way = [start], [radius], start.copy(), heading.normalized()
    for k in range(steps):
        wander = Vector((rng.uniform(-1, 1), rng.uniform(-0.4, 0.6), rng.uniform(-1, 1))) * bend
        way = (way + wander + Vector((0, lift, 0))).normalized()
        at = at + way * (length / steps)
        points.append(at.copy())
        radii.append(radius * (1 - 0.42 * (k + 1) / steps))
    _tube(bm, points, radii, max(sides - (2 - min(depth, 2)), 4))
    tips.append((points[-1], way, depth))
    if depth < 2:
        tips.append((points[-2], way, depth + 1))
    if depth == 0:
        return
    for k in range(rng.choice((2, 3)) if depth > 1 else 2):
        around = rng.random() * math.tau
        out = Vector((math.cos(around), 0, math.sin(around)))
        out = (out - way * out.dot(way))
        if out.length < 1e-3:
            out = way.orthogonal()
        spread = math.radians(rng.uniform(28, 52))
        child = (way * math.cos(spread) + out.normalized() * math.sin(spread)).normalized()
        origin = points[-1] if k else points[-2]
        _limb(bm, rng, origin.copy(), child, length * rng.uniform(0.62, 0.78), radii[-1 if k else -2] * 0.72, depth - 1, tips, bend, lift, sides)


def _card(bm, uv, centre, across, up, facing):
    """A square card; its front (the side the light is worked out for) faces `facing`."""
    corners = [centre - across - up, centre + across - up, centre + across + up, centre - across + up]
    coords = [(0, 0), (1, 0), (1, 1), (0, 1)]
    verts = [bm.verts.new(c.B(*p)) for p in corners]
    normal = (verts[1].co - verts[0].co).cross(verts[3].co - verts[0].co)
    if normal.dot(c.B(*facing)) < 0:
        verts.reverse()
        coords.reverse()
    face = bm.faces.new(verts)
    for loop, coord in zip(face.loops, coords):
        loop[uv].uv = coord


def _cards_mesh(name, bm, mat):
    bmesh.ops.triangulate(bm, faces=bm.faces)
    mesh = bpy.data.meshes.new(name)
    bm.to_mesh(mesh)
    bm.free()
    mesh.materials.append(mat)
    return mesh


def _random_axes(rng, normal):
    normal = normal.normalized()
    across = normal.orthogonal().normalized()
    turn = rng.random() * math.tau
    other = normal.cross(across)
    return across * math.cos(turn) + other * math.sin(turn), other * math.cos(turn) - across * math.sin(turn)


_made = {}


def blossom_meshes(m, height, crown):
    """(wood, light sprays, deep sprays) of a blossom tree: the trunk forks at about half its height, the limbs reach
    out and up into a wide crown of radius ~1.3 * crown around the height `height`."""
    key = ("blossom", round(height, 2), round(crown, 2))
    if key in _made:
        return _made[key]
    rng = random.Random(int(height * 100) * 7 + int(crown * 100))
    wood, tips = bmesh.new(), []
    fork = height * rng.uniform(0.42, 0.52)
    lean = Vector((rng.uniform(-0.12, 0.12), 1, rng.uniform(-0.12, 0.12)))
    points, radii, at = [Vector((0, -0.15, 0))], [0.30], Vector((0, -0.15, 0))
    for k in range(4):                                         # the trunk: a flare at the foot, a slight lean
        at = at + (lean + Vector((rng.uniform(-0.1, 0.1), 0, rng.uniform(-0.1, 0.1)))).normalized() * ((fork + 0.15) / 4)
        points.append(at.copy())
        radii.append((0.21, 0.19, 0.175, 0.16)[k])
    _tube(wood, points, radii, 9)
    count = 4
    start = rng.random() * math.tau
    for k in range(count):
        a = start + math.tau * k / count + rng.uniform(-0.3, 0.3)
        heading = Vector((math.cos(a), rng.uniform(0.55, 0.95), math.sin(a)))
        _limb(wood, rng, points[-1 - (k % 2)].copy(), heading, crown * rng.uniform(0.85, 1.05), 0.115, 2, tips)
    wood_mesh = c._finish("blossom_wood_%.1f_%.1f" % (height, crown), wood, m["bark"])
    centre = Vector((0, height, 0))
    sprays = [bmesh.new(), bmesh.new()]
    layers = [bm.loops.layers.uv.new("UVMap") for bm in sprays]
    for point, way, depth in tips:
        for _ in range((11, 6, 3)[min(depth, 2)]):
            reach = crown * (0.36 if depth == 0 else 0.26)
            at = point + Vector((rng.uniform(-1, 1), rng.uniform(-0.6, 0.8), rng.uniform(-1, 1))) * reach
            outward = (at - centre)
            outward = outward.normalized() if outward.length > 1e-3 else Vector((0, 1, 0))
            facing = (outward + Vector((rng.uniform(-0.7, 0.7), rng.uniform(0.1, 0.9), rng.uniform(-0.7, 0.7)))).normalized()
            across, up = _random_axes(rng, facing)
            size = crown * rng.uniform(0.17, 0.27)
            which = 1 if rng.random() < 0.3 else 0
            _card(sprays[which], layers[which], at, across * size, up * size, facing)
    made = (wood_mesh, _cards_mesh("blossom_sprays_%.1f_%.1f" % (height, crown), sprays[0], m["spray"]),
            _cards_mesh("blossom_sprays_deep_%.1f_%.1f" % (height, crown), sprays[1], m["spray_deep"]))
    _made[key] = made
    return made


def pine_meshes(m, height):
    """(wood, boughs) of a pine: a tapering trunk with a slight bend, whorls of branches that shorten towards the top
    and droop a little, each carrying flat boughs of needles."""
    key = ("pine", round(height, 2))
    if key in _made:
        return _made[key]
    rng = random.Random(int(height * 100) * 13)
    wood, boughs = bmesh.new(), bmesh.new()
    uv = boughs.loops.layers.uv.new("UVMap")
    steps, points, radii, at = 8, [Vector((0, -0.15, 0))], [height * 0.034], Vector((0, -0.15, 0))
    drift = Vector((rng.uniform(-1, 1), 0, rng.uniform(-1, 1))) * 0.05
    for k in range(steps):
        at = at + (Vector((0, 1, 0)) + drift * math.sin((k + 1) * 0.9)).normalized() * ((height + 0.15) / steps)
        points.append(at.copy())
        radii.append(height * 0.028 * (1 - (k + 1) / steps) + 0.02)
    _tube(wood, points, radii, 9)

    def trunk_at(y):
        t = min(max((y + 0.15) / (height + 0.15), 0), 1) * steps
        i = min(int(t), steps - 1)
        return points[i].lerp(points[i + 1], t - i)

    whorls = max(int(height * 1.6), 9)
    for w in range(whorls):
        k = w / (whorls - 1)
        y = height * (0.24 + 0.72 * k)
        reach = height * (0.19 * (1 - k) ** 0.8 + 0.035)
        start = rng.random() * math.tau
        count = 7 if k < 0.7 else 5
        for b in range(count):
            a = start + math.tau * b / count + rng.uniform(-0.25, 0.25)
            out = Vector((math.cos(a), 0, math.sin(a)))
            length = reach * rng.uniform(0.75, 1.1)
            root = trunk_at(y + rng.uniform(-0.12, 0.12))
            droop = -0.18 + 0.30 * k                           # low branches sag, high ones reach up
            mid = root + (out + Vector((0, droop, 0))) * (length * 0.55)
            tip = root + (out + Vector((0, droop * 0.5 + 0.10, 0))) * length
            thick = max(0.012 * length + 0.012, 0.016)
            _tube(wood, [root, mid, tip], [thick * 1.6, thick, thick * 0.5], 4)
            side = Vector((-out.z, 0, out.x))
            for t, scale in ((0.40, 0.95), (0.72, 0.85), (1.02, 0.7)):
                centre = root.lerp(tip, t) if t <= 1 else tip + (tip - mid).normalized() * (length * 0.05)
                run = (tip - root).normalized()
                half = length * scale * 0.5
                tilt = rng.uniform(-0.35, 0.35)
                across = (side * math.cos(tilt) + Vector((0, 1, 0)) * math.sin(tilt)) * half
                _card(boughs, uv, centre, across, run * half, Vector((0, 1, 0)))
            for turn in (-0.75, 0.75):                         # side boughs off the middle of the branch
                way = ((tip - root).normalized() * math.cos(turn) + side * math.sin(turn)).normalized()
                half = length * 0.3
                _card(boughs, uv, root.lerp(tip, 0.45) + way * half, Vector((-way.z, 0, way.x)) * half, way * half, Vector((0, 1, 0)))
            # one bough on edge, so the branch is not a sheet from the side
            _card(boughs, uv, root.lerp(tip, 0.7), Vector((0, 1, 0)) * (length * 0.2), (tip - root).normalized() * (length * 0.3), side)
    top = points[-1]
    for k in range(5):                                         # the leader
        a = math.tau * k / 5
        side = Vector((math.cos(a), 0, math.sin(a)))
        _card(boughs, uv, top + Vector((0, height * 0.012, 0)), side * (height * 0.03), Vector((0, 1, 0)) * (height * 0.035), Vector((-side.z, 0, side.x)))
    made = (c._finish("pine_wood_%.1f" % height, wood, m["bark"]), _cards_mesh("pine_boughs_%.1f" % height, boughs, m["needles"]))
    _made[key] = made
    return made


def tree(coll, m, name, x, y, z, height=2.6, crown=1.6):
    wood, light, deep = blossom_meshes(m, height, crown)
    yaw = (sum(map(ord, name)) % 628) / 100.0                  # the same every run (hash() is not)
    for part, mesh in (("wood", wood), ("sprays", light), ("sprays_deep", deep)):
        c.place("%s.%s" % (name, part), mesh, (x, y, z), yaw, coll=coll)
    c.marker("FX_petals_" + name, (x, y + height + 0.5, z), coll=c.collection("markers"), rate=6.0, radius=crown * 1.6)


def pine(coll, m, name, x, y, z, height):
    wood, boughs = pine_meshes(m, height)
    yaw = (sum(map(ord, name)) % 628) / 100.0
    c.place(name + ".wood", wood, (x, y, z), yaw, coll=coll)
    c.place(name + ".boughs", boughs, (x, y, z), yaw, coll=coll)
