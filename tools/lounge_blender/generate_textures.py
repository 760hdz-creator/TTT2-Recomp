"""Procedural, tileable PBR texture sets for the temple courtyard. Original work: every pixel is computed here.

    python tools/lounge_blender/generate_textures.py <output folder>

Each surface gets three 512x512 PNG files:
    <surface>_albedo.png   sRGB detail colour, multiplied by the material's base colour (so it stays near white)
    <surface>_normal.png   tangent-space normal, x right, y down the image, z out
    <surface>_orm.png      R ambient occlusion, G roughness (0.5 = the material's own value), B wetness (standing water)

The renderer projects them in world space (triplanar), `tile` metres to a repeat, so no mesh needs texture coordinates.
Everything wraps: noise is filtered in the frequency domain and every pattern has a whole number of periods.
"""
import sys
from pathlib import Path

import numpy as np
from PIL import Image

SIZE = 512
# name -> metres per repeat; the generator and the Blender materials read this table
SURFACES = {"flagstone": 4.0, "pavers": 3.2, "stone": 2.4, "plaster": 2.0, "wood": 1.2, "lacquer": 1.6, "roof": 1.6, "metal": 0.8, "grass": 1.5}


def noise(seed, beta=2.0, stretch=(1.0, 1.0)):
    """Periodic 1/f^beta noise in 0..1. stretch > 1 along an axis draws the features out along it."""
    rng = np.random.default_rng(seed)
    spectrum = np.fft.rfft2(rng.standard_normal((SIZE, SIZE)))
    fy = np.fft.fftfreq(SIZE)[:, None] * stretch[0]
    fx = np.fft.rfftfreq(SIZE)[None, :] * stretch[1]
    f = np.sqrt(fx * fx + fy * fy)
    f[0, 0] = 1.0
    out = np.fft.irfft2(spectrum / f ** beta, s=(SIZE, SIZE))
    out -= out.min()
    return out / out.max()


def grid():
    v, u = np.mgrid[0:SIZE, 0:SIZE] / SIZE
    return u, v


def cells(u, v, cols, rows, joint, stagger=0.0, seed=1):
    """A course of blocks. Returns (height 0 in the joint..1 on the face, a random 0..1 per block)."""
    row = np.floor(v * rows).astype(int)
    shifted = u * cols + stagger * (row % 2)
    col = np.floor(shifted).astype(int) % cols
    fu, fv = shifted - np.floor(shifted), v * rows - row
    edge = np.minimum(np.minimum(fu, 1 - fu) * (rows / cols if rows > cols else 1.0), np.minimum(fv, 1 - fv))
    face = np.clip(edge / joint, 0.0, 1.0)
    face = face * face * (3 - 2 * face)
    tone = np.random.default_rng(seed).random((rows, cols))[row % rows, col]
    return face, tone


def slabs(count, seed, joint):
    """Irregular flagstones: cells around scattered points, measured squarely so the slabs come out as rough rectangles
    of different sizes. Wraps. Returns (0 in the joint..1 on the face, a random 0..1 per slab, a second one)."""
    rng = np.random.default_rng(seed)
    points = rng.random((count, 2))
    aspect = 0.75 + 0.7 * rng.random(count)                   # each slab longer one way
    u, v = grid()
    first = np.full((SIZE, SIZE), 9.0)
    second = np.full((SIZE, SIZE), 9.0)
    owner = np.zeros((SIZE, SIZE), dtype=int)
    for k in range(count):
        du = np.abs(u - points[k, 0]); du = np.minimum(du, 1 - du)
        dv = np.abs(v - points[k, 1]); dv = np.minimum(dv, 1 - dv)
        d = np.maximum(du * aspect[k], dv / aspect[k]) * 0.75 + np.hypot(du, dv) * 0.25
        closer = d < first
        second = np.where(closer, first, np.minimum(second, d))
        owner = np.where(closer, k, owner)
        first = np.where(closer, d, first)
    face = np.clip((second - first) / joint, 0.0, 1.0)
    face = face * face * (3 - 2 * face)
    return face, rng.random(count)[owner], rng.random(count)[owner]


def normal_from(height, strength):
    dx = (np.roll(height, -1, axis=1) - np.roll(height, 1, axis=1)) * 0.5 * SIZE
    dy = (np.roll(height, -1, axis=0) - np.roll(height, 1, axis=0)) * 0.5 * SIZE
    n = np.stack([-dx * strength, -dy * strength, np.ones_like(height)], axis=-1)
    return n / np.linalg.norm(n, axis=-1, keepdims=True)


def occlusion(height, amount):
    """Darkens what lies below its surroundings: the height minus a wrapped blur of itself."""
    spectrum = np.fft.rfft2(height)
    fy = np.fft.fftfreq(SIZE)[:, None]
    fx = np.fft.rfftfreq(SIZE)[None, :]
    blurred = np.fft.irfft2(spectrum * np.exp(-(fx * fx + fy * fy) * (SIZE * 0.035) ** 2 * 20), s=(SIZE, SIZE))
    return np.clip(1.0 + (height - blurred) * amount, 0.0, 1.0)


def build(name):
    """Returns (albedo rgb 0..1, height, bump strength, roughness 0..1 with 0.5 neutral, occlusion amount[, wetness])."""
    u, v = grid()
    fine, broad = noise(11, 1.6), noise(12, 2.6)
    if name == "flagstone":
        face, tone, level = slabs(30, 4, 0.022)
        cracks = noise(14, 1.1)
        height = face * (0.55 + 0.25 * level + 0.2 * fine) + 0.10 * broad - 0.06 * (cracks > 0.8)
        shade = (0.55 + 0.40 * tone + 0.18 * (fine - 0.5) + 0.12 * (broad - 0.5)) * (0.45 + 0.55 * face)
        warm = np.array([1.0, 0.93, 0.86]) * tone[..., None] + np.array([0.86, 0.92, 1.0]) * (1 - tone[..., None])
        albedo = shade[..., None] * warm
        rough = 0.62 + 0.14 * (1 - tone) + 0.2 * (1 - face) + 0.16 * (fine - 0.5)
        # water lies in the joints, on the low slabs and in broad hollows
        pool = np.clip((0.62 - (0.5 * broad + 0.3 * level + 0.2 * noise(15, 2.2))) * 5.0, 0.0, 1.0)
        # a few shallow puddles and damp joints; the faces of the slabs are dry
        pool = np.clip((0.40 - (0.5 * broad + 0.3 * level + 0.2 * noise(15, 2.2))) * 5.0, 0.0, 1.0)
        wet = np.clip(np.maximum(pool * 0.40, (1 - face) * 0.14), 0.0, 1.0)
        return albedo, height, 0.06, rough, 2.2, wet
    if name == "pavers":
        face, tone = cells(u, v, 4, 4, 0.028, seed=3)
        height = face * (0.82 + 0.18 * fine) + 0.05 * broad
        shade = (0.62 + 0.34 * tone + 0.16 * (fine - 0.5) + 0.10 * (broad - 0.5)) * (0.62 + 0.38 * face)
        albedo = shade[..., None] * np.array([0.97, 0.99, 1.0]) + 0.05 * (broad[..., None] - 0.5) * np.array([1.0, 0.6, 0.2])
        rough = 0.40 + 0.22 * tone + 0.25 * (1 - face) + 0.20 * (broad - 0.5)      # worn faces are a little glossy
        return albedo, height, 0.055, rough, 2.2
    if name == "stone":
        face, tone = cells(u, v, 3, 6, 0.06, stagger=0.5, seed=5)
        chips = noise(13, 1.2)
        height = face * (0.75 + 0.25 * fine) + 0.08 * broad - 0.10 * (chips > 0.72)
        shade = (0.68 + 0.28 * tone + 0.16 * (fine - 0.5)) * (0.55 + 0.45 * face)
        albedo = shade[..., None] * np.array([1.0, 0.99, 0.96]) + 0.06 * (broad[..., None] - 0.5)
        rough = 0.58 + 0.2 * (1 - face) + 0.1 * (chips - 0.5)
        return albedo, height, 0.07, rough, 2.0
    if name == "plaster":
        height = 0.6 * broad + 0.4 * fine
        albedo = (0.86 + 0.14 * (broad - 0.5) + 0.08 * (fine - 0.5))[..., None] * np.ones(3)
        return albedo, height, 0.02, 0.6 + 0.15 * (fine - 0.5), 0.8
    if name in ("wood", "lacquer"):
        grain = noise(21, 1.9, stretch=(0.06, 1.0))                                 # long along v: vertical on a post
        rings = 0.5 + 0.5 * np.sin((u * 6 + 1.6 * grain) * 2 * np.pi)
        planks, tone = cells(u, v, 4, 1, 0.03, seed=9)
        if name == "wood":
            height = 0.55 * grain + 0.25 * rings + 0.2 * planks
            shade = (0.72 + 0.2 * rings * grain + 0.14 * tone) * (0.55 + 0.45 * planks)
            albedo = shade[..., None] * np.array([1.0, 0.96, 0.9])
            return albedo, height, 0.035, 0.55 + 0.2 * (grain - 0.5), 1.4
        height = 0.7 * broad + 0.3 * grain                                          # lacquer: smooth, faint grain under it
        albedo = (0.90 + 0.10 * (grain - 0.5) + 0.06 * (broad - 0.5))[..., None] * np.ones(3)
        return albedo, height, 0.008, 0.44 + 0.18 * (fine - 0.5), 0.4
    if name == "roof":
        rows, cols = 4, 8
        ridge = np.abs(np.sin(u * cols * np.pi))                                    # half-round tiles running down v
        lap = (v * rows) % 1.0                                                      # each course overlaps the next
        height = 0.7 * ridge ** 0.7 + 0.3 * lap + 0.04 * fine
        shade = 0.62 + 0.28 * ridge + 0.10 * lap + 0.08 * (fine - 0.5)
        albedo = shade[..., None] * np.array([0.95, 0.98, 1.0])
        return albedo, height, 0.05, 0.42 + 0.2 * (1 - ridge) + 0.1 * (fine - 0.5), 2.0
    if name == "grass":
        # a mown bed seen from above: short blades as fine streaks that run every way, clumps, a little bare earth
        streak = sum(noise(41 + k, 1.2, stretch=s) for k, s in enumerate(((1.0, 0.07), (0.07, 1.0), (0.45, 0.2), (0.2, 0.45)))) / 4
        clump, bare = noise(45, 2.4), np.clip((noise(46, 2.0) - 0.72) * 6.0, 0.0, 1.0)
        height = 0.6 * streak + 0.3 * clump + 0.1 * fine - 0.25 * bare
        shade = 0.62 + 0.55 * (streak - 0.5) + 0.36 * (clump - 0.5) + 0.12 * (fine - 0.5)
        green = shade[..., None] * (np.array([0.86, 1.0, 0.80]) + (clump[..., None] - 0.5) * np.array([0.5, 0.0, -0.2]))
        albedo = green * (1 - bare[..., None]) + np.array([0.75, 0.62, 0.50]) * (0.5 + 0.3 * fine[..., None]) * bare[..., None]
        return albedo, height, 0.05, 0.66 + 0.2 * (streak - 0.5), 1.6
    if name == "metal":
        brushed = noise(31, 1.3, stretch=(1.0, 0.03))
        height = 0.7 * brushed + 0.3 * broad
        albedo = (0.90 + 0.10 * (brushed - 0.5) + 0.08 * (broad - 0.5))[..., None] * np.ones(3)
        return albedo, height, 0.012, 0.46 + 0.3 * (brushed - 0.5) + 0.15 * (broad - 0.5), 0.5
    raise ValueError(name)


def save(path, array):
    Image.fromarray((np.clip(array, 0.0, 1.0) * 255 + 0.5).astype(np.uint8), "RGB").save(path, optimize=True)


def generate(folder):
    folder = Path(folder)
    folder.mkdir(parents=True, exist_ok=True)
    for name in SURFACES:
        albedo, height, strength, rough, ao, *rest = build(name)
        wet = rest[0] if rest else np.zeros_like(height)
        height = (height - height.min()) / max(float(height.max() - height.min()), 1e-6)
        save(folder / (name + "_albedo.png"), albedo ** (1 / 2.2))                 # stored sRGB
        save(folder / (name + "_normal.png"), normal_from(height, strength) * 0.5 + 0.5)
        orm = np.stack([occlusion(height, ao), np.clip(rough, 0.0, 1.0), wet], axis=-1)
        save(folder / (name + "_orm.png"), orm)
    return len(SURFACES)


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    print("wrote %d texture sets to %s" % (generate(sys.argv[1]), sys.argv[1]))
