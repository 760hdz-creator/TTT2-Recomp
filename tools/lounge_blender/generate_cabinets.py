"""The 20 cabinets (linked duplicates: one mesh per part) with their CAB_ and SEAT_ markers."""
import common as c
import layout as L


def build():
    coll = c.collection("cabinets")
    mark = c.collection("markers")
    body = c.material("M_cab_body", (0.07, 0.08, 0.11), roughness=0.4, surface="metal", tile=1.6)
    trim = c.material("M_cab_trim", (0.36, 0.035, 0.05), roughness=0.35, surface="lacquer")
    screen = c.material("M_cab_screen", (0.02, 0.03, 0.05), emissive=(0.15, 0.55, 0.35), strength=2.0, roughness=0.2)
    marquee = c.material("M_cab_marquee", (0.1, 0.1, 0.1), emissive=(0.15, 0.55, 0.35), strength=4.0)
    panel = c.material("M_cab_panel", (0.035, 0.04, 0.06), roughness=0.3, metallic=0.7, surface="metal", tile=1.6)
    neon_red = c.material("M_neon_red", (0.2, 0.02, 0.03), emissive=(1.0, 0.07, 0.12), strength=5.0)
    neon_cyan = c.material("M_neon_cyan", (0.02, 0.15, 0.2), emissive=(0.1, 0.85, 1.0), strength=3.5)
    stool = c.material("M_stool", (0.20, 0.12, 0.08), roughness=0.6, surface="wood")
    parts = (  # name, mesh, local position (x, y, z): the cabinet's front is its local +Z
        ("body", c.box_mesh("cab_body", body, 1.2, 1.9, 0.9), (0, 0, 0)),
        ("deck", c.box_mesh("cab_deck", trim, 1.2, 0.14, 0.5), (0, 0.82, 0.62)),
        ("screen", c.box_mesh("cab_screen", screen, 0.96, 0.66, 0.06), (0, 1.05, 0.46)),
        ("marquee", c.box_mesh("cab_marquee", marquee, 1.2, 0.26, 0.1), (0, 1.74, 0.46)),
        ("neon_l", c.box_mesh("cab_neon_side", neon_red, 0.035, 1.72, 0.035), (-0.63, 0.0, 0.5)),
        ("neon_r", c.box_mesh("cab_neon_side", neon_red, 0.035, 1.72, 0.035), (0.63, 0.0, 0.5)),
        # side cheeks proud of the body, a dark rim round the glass
        ("side_l", c.box_mesh("cab_side", panel, 0.06, 2.04, 0.98), (-0.63, 0.0, 0.0)),
        ("side_r", c.box_mesh("cab_side", panel, 0.06, 2.04, 0.98), (0.63, 0.0, 0.0)),
        ("bezel", c.box_mesh("cab_bezel", panel, 1.1, 0.8, 0.04), (0, 0.98, 0.455)),
        ("grille", c.box_mesh("cab_grille", panel, 0.9, 0.16, 0.03), (0, 0.5, 0.455)),
        ("neon_top", c.box_mesh("cab_neon_top", neon_cyan, 1.24, 0.035, 0.035), (0, 2.0, 0.46)),
        ("neon_deck", c.box_mesh("cab_neon_deck", neon_red, 1.2, 0.03, 0.03), (0, 0.8, 0.875)),
    )
    # two sets of controls on the deck, one in front of each seat: a stick with a ball top and three buttons
    stick = c.cylinder_mesh("cab_stick", panel, 0.014, 0.09, 6)
    ball = c.sphere_mesh("cab_ball", neon_red, 0.04)
    button = c.cylinder_mesh("cab_button", neon_cyan, 0.032, 0.018, 8)
    controls = []
    for tag, ox in (("a", -0.45), ("b", 0.45)):
        controls.append(("stick_" + tag, stick, (ox - 0.14, 0.96, 0.64)))
        controls.append(("ball_" + tag, ball, (ox - 0.14, 1.07, 0.64)))
        for k in range(3):
            controls.append(("button_%s%d" % (tag, k), button, (ox + 0.0 + 0.085 * k, 0.96, 0.62 + 0.03 * (k == 1))))
    parts = parts + tuple(controls)
    stool_mesh = c.cylinder_mesh("cab_stool", stool, 0.22, L.SEAT_Y - 0.05, 12)
    for i in range(20):
        x, y, z, yaw = L.cabinet(i)
        root = c.marker("CAB_%02d" % (i + 1), (x, y, z), yaw, mark)
        for name, mesh, local in parts:
            obj = c.place("cab%02d.%s" % (i + 1, name), mesh, local, coll=coll)
            obj.parent = root
        for slot in range(2):
            sx, sy, sz, syaw = L.seat(i, slot)
            c.marker("SEAT_%02d_%s" % (i + 1, "AB"[slot]), (sx, sy, sz), syaw, mark)
            c.place("stool%02d%s" % (i + 1, "AB"[slot]), stool_mesh, (sx, 0, sz), coll=coll)
    for i in range(6):
        x, y, z, yaw = L.bench(i)
        c.marker("BENCH_%d" % (i + 1), (x, y, z), yaw, mark)
