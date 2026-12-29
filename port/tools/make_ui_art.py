# The pictures of the installer and the launcher (port/src/ui/art) from their full-size originals in one folder: arena,
# bag, logo and mark (the 8gram Labs sign) .png. Original art made for this port, nothing from the game. The two logos
# are printed on the bag here: bent around it, shaded by its leather, rubbed off a little.
#     python port/tools/make_ui_art.py <folder with the originals>
import os
import sys

import numpy as np
from PIL import Image, ImageFilter

SRC = sys.argv[1]
OUT = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "src", "ui", "art")
os.makedirs(OUT, exist_ok=True)


def load(name):
    im = Image.open(os.path.join(SRC, name + ".png")).convert("RGBA")
    return im if name == "arena" else im.crop(im.getchannel("A").point(lambda a: 255 if a > 24 else 0).getbbox())


def save(im, name, high):
    im.resize((round(im.width * high / im.height), high), Image.LANCZOS).save(os.path.join(OUT, name + ".png"), optimize=True)


def stamp(bag, art, wide, middle, strength):
    """Prints `art`, `wide` pixels across when flat, on the bag with its middle at height `middle`."""
    px = np.asarray(bag, np.float32).copy()
    h, w = px.shape[:2]
    art = art.resize((wide, round(art.height * wide / art.width)), Image.LANCZOS)
    a = np.asarray(art, np.float32)
    radius, cx = w / 2, w / 2
    top = middle - a.shape[0] // 2
    dx = np.arange(w) - cx + .5
    flat = np.arcsin(np.clip(dx / radius, -1, 1)) * radius + wide / 2          # where on the flat print this column looks
    sag = (1 - np.cos(np.arcsin(np.clip(dx / radius, -1, 1)))) * -14           # the bag's bands bend like this
    light = np.asarray(bag.convert("L"), np.float32)
    soft = np.asarray(bag.convert("L").filter(ImageFilter.GaussianBlur(14)), np.float32)
    rng = np.random.default_rng(8)
    grain = np.asarray(Image.fromarray((rng.random((h // 2, w // 2)) * 255).astype("uint8")).resize((w, h), Image.BICUBIC), np.float32) / 255
    for x in range(w):
        u = int(round(flat[x]))
        if not 0 <= u < wide:
            continue
        rows = np.arange(a.shape[0])
        y = np.clip((rows + top + sag[x]).astype(int), 0, h - 1)
        crease = np.clip(1 + (light[y, x] - soft[y, x]) / 42, .35, 1.7)
        side = .42 + .58 * np.sqrt(max(0, 1 - (dx[x] / radius) ** 2))
        rubbed = np.clip((grain[y, x] - .02) * 7, .72, 1) * np.where(light[y, x] - soft[y, x] > 34, .45, 1)
        k = (a[rows, u, 3] / 255 * strength * rubbed)[:, None]
        px[y, x, :3] = px[y, x, :3] * (1 - k) + np.clip(a[rows, u, :3] * .98 * (crease * side)[:, None], 0, 255) * k
    return Image.fromarray(px.clip(0, 255).astype("uint8"), "RGBA")


load("arena").convert("RGB").save(os.path.join(OUT, "arena.jpg"), quality=90, optimize=True)
logo, bag = load("logo"), load("bag")
save(logo, "logo", 300)
bag = stamp(bag, logo, int(bag.width * 1.12), int(bag.height * .485), .96)
bag = stamp(bag, load("mark"), int(bag.width * .62), int(bag.height * .715), .94)
save(bag, "bag", 1400)
