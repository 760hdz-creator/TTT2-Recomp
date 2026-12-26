"""The 20 cabinets (linked duplicates: one mesh per part) with their CAB_ and SEAT_ markers.

A cabinet's front is its local +Z. The body stays a 1.2 x 1.9 x 0.9 m box (the game's collision and the seats are laid
out for it); everything else is dressed onto it: shaped side panels, a hooded marquee, a framed and recessed screen,
a control deck with two sets of controls, speakers, vents, a coin door, a kick plate and feet."""
import math

import common as c
import layout as L

# the side panel's edge as (z, y): foot, front, the deck's nose, the screen recess, the hood, the sloped back
SIDE = ((-0.49, 0.0), (0.49, 0.0), (0.49, 0.66), (0.90, 0.76), (0.90, 0.93), (0.52, 1.0), (0.50, 1.66), (0.66, 1.74),
        (0.66, 2.06), (-0.26, 2.06), (-0.49, 1.78))


def build():
    coll = c.collection("cabinets")
    mark = c.collection("markers")
    body = c.material("M_cab_body", (0.07, 0.08, 0.11), roughness=0.4, surface="metal", tile=1.6)
    trim = c.material("M_cab_trim", (0.36, 0.035, 0.05), roughness=0.35, surface="lacquer")
    screen = c.material("M_cab_screen", (0.02, 0.03, 0.05), emissive=(0.15, 0.55, 0.35), strength=2.0, roughness=0.2)
    marquee = c.material("M_cab_marquee", (0.1, 0.1, 0.1), emissive=(0.15, 0.55, 0.35), strength=4.0)
    panel = c.material("M_cab_panel", (0.035, 0.04, 0.06), roughness=0.3, metallic=0.7, surface="metal", tile=1.6)
    gold = c.material("M_cab_gold", (0.83, 0.62, 0.22), roughness=0.3, metallic=1.0, surface="metal")
    dark = c.material("M_cab_dark", (0.012, 0.013, 0.018), roughness=0.6)
    lamp = c.material("M_cab_lamp", (0.9, 0.85, 0.7), emissive=(1.0, 0.9, 0.65), strength=3.0)
    neon_red = c.material("M_neon_red", (0.2, 0.02, 0.03), emissive=(1.0, 0.07, 0.12), strength=5.0)
    neon_cyan = c.material("M_neon_cyan", (0.02, 0.15, 0.2), emissive=(0.1, 0.85, 1.0), strength=3.5)
    wood = c.material("M_stool", (0.20, 0.12, 0.08), roughness=0.6, surface="wood")
    seat = c.material("M_stool_seat", (0.30, 0.03, 0.045), roughness=0.5, surface="lacquer")

    side = c.profile_mesh("cab_side", panel, SIDE, 0.06)
    inlay = c.profile_mesh("cab_side_inlay", trim, [(z * 0.72 - 0.05, 0.25 + y * 0.6) for z, y in SIDE], 0.012)
    crest = c.emblem_mesh("cab_crest", c.crest_material(), 0.34, 0.012)
    art = c.art_mesh("cab_art", c.art_material(), 1.04, 1.04 / c.ART_ASPECT)
    parts = [  # name, mesh, local position (x, y, z), yaw
        ("body", c.box_mesh("cab_body", body, 1.2, 1.9, 0.9), (0, 0, 0), 0),
        ("deck", c.box_mesh("cab_deck", trim, 1.2, 0.14, 0.5), (0, 0.82, 0.62), 0),
        ("screen", c.box_mesh("cab_screen", screen, 0.96, 0.66, 0.06), (0, 1.05, 0.46), 0),
        ("marquee", c.box_mesh("cab_marquee", marquee, 1.2, 0.26, 0.1), (0, 1.74, 0.46), 0),
        ("neon_l", c.box_mesh("cab_neon_side", neon_red, 0.035, 1.72, 0.035), (-0.63, 0.0, 0.5), 0),
        ("neon_r", c.box_mesh("cab_neon_side", neon_red, 0.035, 1.72, 0.035), (0.63, 0.0, 0.5), 0),
        ("side_l", side, (-0.63, 0.0, 0.0), 0),
        ("side_r", side, (0.63, 0.0, 0.0), 0),
        ("inlay_l", inlay, (-0.664, 0.0, 0.0), 0),
        ("inlay_r", inlay, (0.664, 0.0, 0.0), 0),
        ("crest_l", crest, (-0.674, 1.12, -0.02), math.pi / 2),
        ("crest_r", crest, (0.674, 1.12, -0.02), math.pi / 2),
        # the player's game art over the inlay, facing out (seen only when the game has it: common.art_material)
        ("art_l", art, (-0.672, 1.2, 0.0), -math.pi / 2),
        ("art_r", art, (0.672, 1.2, 0.0), math.pi / 2),
        # the glass sits back in a frame; a dark plate behind it
        ("bezel", c.box_mesh("cab_bezel", panel, 1.1, 0.8, 0.04), (0, 0.98, 0.455), 0),
        ("frame", c.boxes_mesh("cab_frame", dark, [(0.06, 0.74, 0.07, -0.51, 1.01, 0.50), (0.06, 0.74, 0.07, 0.51, 1.01, 0.50),
                                                   (1.08, 0.04, 0.07, 0, 1.01, 0.50), (1.08, 0.03, 0.07, 0, 1.71, 0.50)]), (0, 0, 0), 0),
        ("frame_edge", c.boxes_mesh("cab_frame_edge", gold, [(0.012, 0.70, 0.012, -0.476, 1.05, 0.535), (0.012, 0.70, 0.012, 0.476, 1.05, 0.535),
                                                             (0.964, 0.012, 0.012, 0, 1.05, 0.535), (0.964, 0.012, 0.012, 0, 1.70, 0.535)]), (0, 0, 0), 0),
        # the hood over the marquee, its rails and two small lamps under it
        ("hood", c.boxes_mesh("cab_hood", panel, [(1.2, 0.05, 0.24, 0, 2.0, 0.55), (1.2, 0.03, 0.2, 0, 1.71, 0.53)]), (0, 0, 0), 0),
        ("rails", c.boxes_mesh("cab_rails", gold, [(1.2, 0.018, 0.018, 0, 1.742, 0.515), (1.2, 0.018, 0.018, 0, 1.98, 0.515)]), (0, 0, 0), 0),
        ("lamps", c.boxes_mesh("cab_lamps", lamp, [(0.16, 0.015, 0.05, -0.36, 1.985, 0.6), (0.16, 0.015, 0.05, 0.36, 1.985, 0.6)]), (0, 0, 0), 0),
        ("neon_top", c.box_mesh("cab_neon_top", neon_cyan, 1.24, 0.035, 0.035), (0, 2.05, 0.66), 0),
        ("neon_deck", c.box_mesh("cab_neon_deck", neon_red, 1.2, 0.03, 0.03), (0, 0.8, 0.875), 0),
        # the deck: a dark plate the controls stand on, a gold nose rail, an apron under it
        ("deck_plate", c.box_mesh("cab_deck_plate", dark, 1.12, 0.008, 0.40), (0, 0.96, 0.64), 0),
        ("deck_rail", c.box_mesh("cab_deck_rail", gold, 1.2, 0.02, 0.02), (0, 0.95, 0.872), 0),
        ("apron", c.box_mesh("cab_apron", panel, 1.2, 0.12, 0.03), (0, 0.70, 0.455), 0),
        # the front below the deck: speakers, vent slats, the coin door, a kick plate; feet under the corners
        ("speaker_l", c.disc_mesh("cab_speaker", dark, 0.085, 0.02, 14, 0.06), (-0.40, 0.56, 0.455), 0),
        ("speaker_r", c.disc_mesh("cab_speaker", dark, 0.085, 0.02, 14, 0.06), (0.40, 0.56, 0.455), 0),
        ("speaker_ring_l", c.disc_mesh("cab_speaker_ring", gold, 0.10, 0.008, 14), (-0.40, 0.56, 0.452), 0),
        ("speaker_ring_r", c.disc_mesh("cab_speaker_ring", gold, 0.10, 0.008, 14), (0.40, 0.56, 0.452), 0),
        ("vent", c.boxes_mesh("cab_vent", dark, [(0.42, 0.016, 0.02, 0, 0.50 + 0.034 * k, 0.455) for k in range(5)]), (0, 0, 0), 0),
        ("door", c.boxes_mesh("cab_door", panel, [(0.40, 0.30, 0.02, 0, 0.12, 0.455), (0.36, 0.012, 0.012, 0, 0.13, 0.468),
                                                  (0.36, 0.012, 0.012, 0, 0.40, 0.468), (0.012, 0.28, 0.012, -0.186, 0.13, 0.468),
                                                  (0.012, 0.28, 0.012, 0.186, 0.13, 0.468)]), (0, 0, 0), 0),
        ("coins", c.boxes_mesh("cab_coins", neon_red, [(0.05, 0.075, 0.012, -0.08, 0.25, 0.47), (0.05, 0.075, 0.012, 0.08, 0.25, 0.47)]), (0, 0, 0), 0),
        ("lock", c.disc_mesh("cab_lock", gold, 0.016, 0.012, 8), (0, 0.18, 0.47), 0),
        ("kick", c.box_mesh("cab_kick", gold, 1.2, 0.05, 0.016), (0, 0.02, 0.455), 0),
        ("feet", c.boxes_mesh("cab_feet", dark, [(0.1, 0.03, 0.1, sx * 0.5, -0.0, sz * 0.36) for sx in (-1, 1) for sz in (-1, 1)]), (0, 0, 0), 0),
        ("back", c.boxes_mesh("cab_back", dark, [(0.5, 0.016, 0.014, 0, 1.2 + 0.05 * k, -0.455) for k in range(6)]), (0, 0, 0), 0),
    ]
    # two sets of controls on the deck, one in front of each seat: a stick with a ball top on a washer, six buttons
    # in two rows on dark rims, and a start button
    stick = c.cylinder_mesh("cab_stick", panel, 0.014, 0.09, 6)
    ball = c.sphere_mesh("cab_ball", neon_red, 0.04)
    washer = c.cylinder_mesh("cab_washer", panel, 0.05, 0.012, 12)
    button = c.cylinder_mesh("cab_button", neon_cyan, 0.03, 0.022, 10)
    button_low = c.cylinder_mesh("cab_button_low", neon_red, 0.03, 0.022, 10)
    rim = c.cylinder_mesh("cab_button_rim", panel, 0.04, 0.012, 10)
    start = c.cylinder_mesh("cab_start", lamp, 0.018, 0.016, 8)
    for tag, ox in (("a", -0.45), ("b", 0.45)):
        parts.append(("washer_" + tag, washer, (ox - 0.14, 0.966, 0.64), 0))
        parts.append(("stick_" + tag, stick, (ox - 0.14, 0.966, 0.64), 0))
        parts.append(("ball_" + tag, ball, (ox - 0.14, 1.076, 0.64), 0))
        for k in range(3):
            for row, (mesh, dz) in enumerate(((button, 0.0), (button_low, 0.09))):
                at = (ox + 0.0 + 0.085 * k, 0.966, 0.60 + dz + 0.03 * (k == 1))
                parts.append(("rim_%s%d%d" % (tag, row, k), rim, at, 0))
                parts.append(("button_%s%d%d" % (tag, row, k), mesh, at, 0))
        parts.append(("start_" + tag, start, (ox + 0.085, 0.966, 0.50), 0))
    # a stool: a padded seat on a column with a foot ring and a wide base
    stool = (("seat", c.cylinder_mesh("stool_seat", seat, 0.2, 0.08, 14, 0.215), L.SEAT_Y - 0.13),
             ("pad", c.cylinder_mesh("stool_pad", wood, 0.17, 0.03, 14), L.SEAT_Y - 0.16),
             ("column", c.cylinder_mesh("stool_column", panel, 0.035, L.SEAT_Y - 0.18, 8), 0.02),
             ("ring", c.cylinder_mesh("stool_ring", gold, 0.15, 0.018, 14), 0.2),
             ("base", c.cylinder_mesh("stool_base", panel, 0.2, 0.03, 14, 0.12), 0.0))
    for i in range(20):
        x, y, z, yaw = L.cabinet(i)
        root = c.marker("CAB_%02d" % (i + 1), (x, y, z), yaw, mark)
        for name, mesh, local, turn in parts:
            obj = c.place("cab%02d.%s" % (i + 1, name), mesh, local, turn, coll=coll)
            obj.parent = root
        for slot in range(2):
            sx, sy, sz, syaw = L.seat(i, slot)
            c.marker("SEAT_%02d_%s" % (i + 1, "AB"[slot]), (sx, sy, sz), syaw, mark)
            for name, mesh, height in stool:
                c.place("stool%02d%s.%s" % (i + 1, "AB"[slot], name), mesh, (sx, height, sz), coll=coll)
    for i in range(L.BENCHES):
        x, y, z, yaw = L.bench(i)
        c.marker("BENCH_%d" % (i + 1), (x, y, z), yaw, mark)
    return len(parts), len({mesh.name for _, mesh, _, _ in parts})
