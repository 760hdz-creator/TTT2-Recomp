"""Shared Blender helpers for the lounge generators. Every position argument is in game coordinates
(metres, X right, Y up, +Z north); Blender (x, y, z) = game (x, z, y) and a game yaw is Blender rotation -yaw about Z."""
import json
import math
import sys
import traceback
from pathlib import Path

import bmesh
import bpy
from mathutils import Matrix, Vector

_meshes = {}
_materials = {}
# metres per repeat of each texture set: the same table as generate_textures.SURFACES (Blender's Python has no PIL)
SURFACE_TILE = {"flagstone": 4.0, "pavers": 3.2, "stone": 2.4, "plaster": 2.0, "wood": 1.2, "lacquer": 1.6, "roof": 1.6, "metal": 0.8, "grass": 1.5}


def args():
    """Arguments after `--` as a dict: --key value."""
    argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    return {argv[i].lstrip("-"): argv[i + 1] for i in range(0, len(argv) - 1, 2)}


def run(done_file, work):
    """Run `work()` and always leave a completion file, so the caller can tell success, failure and a hang apart."""
    result = {"ok": False}
    try:
        result.update(work() or {})
        result["ok"] = True
    except Exception:  # the completion file is the only channel back to the runner
        result["error"] = traceback.format_exc()
        traceback.print_exc()
    path = Path(done_file)
    path.with_suffix(".tmp").write_text(json.dumps(result, indent=1), encoding="utf-8")
    path.with_suffix(".tmp").replace(path)
    return result


def B(x, y, z):
    return Vector((x, z, y))


def reset():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    _meshes.clear()
    _materials.clear()
    bpy.context.scene.unit_settings.system = "METRIC"


def collection(name):
    found = bpy.data.collections.get(name)
    if not found:
        found = bpy.data.collections.new(name)
        bpy.context.scene.collection.children.link(found)
    return found


def material(name, color, emissive=None, strength=0.0, roughness=0.8, metallic=0.0, image=None, surface=None, tile=None,
             reflect=False):
    """surface names a texture set of generate_textures.py; it goes into the glTF material's extras with the metres per
    repeat. The game projects the set in world space, so Blender's own previews stay flat-coloured."""
    if name in _materials:
        return _materials[name]
    mat = bpy.data.materials.new(name)
    if surface:
        mat["surface"] = surface
        mat["tile"] = float(tile if tile else SURFACE_TILE[surface])
    if reflect:
        mat["reflect"] = 1.0            # a level floor at y = 0: the game mirrors the scene in its wet patches
    mat.use_nodes = True
    bsdf = next(n for n in mat.node_tree.nodes if n.type == "BSDF_PRINCIPLED")
    bsdf.inputs["Base Color"].default_value = (*color, 1.0)
    bsdf.inputs["Roughness"].default_value = roughness
    bsdf.inputs["Metallic"].default_value = metallic
    if emissive:
        bsdf.inputs["Emission Color"].default_value = (*emissive, 1.0)
        bsdf.inputs["Emission Strength"].default_value = strength
    if image:
        tex = mat.node_tree.nodes.new("ShaderNodeTexImage")
        tex.image = image
        mat.node_tree.links.new(tex.outputs["Color"], bsdf.inputs["Base Color"])
    mat.diffuse_color = (*color, 1.0)
    _materials[name] = mat
    return mat


def _finish(name, bm, mat):
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    bmesh.ops.triangulate(bm, faces=bm.faces)
    mesh = bpy.data.meshes.new(name)
    bm.to_mesh(mesh)
    bm.free()
    mesh.materials.append(mat)
    _meshes[name] = mesh
    return mesh


def box_mesh(name, mat, sx, sy, sz, bottom=True):
    """A box sx wide (X), sy tall (Y), sz deep (Z); its origin at the centre of the bottom face unless bottom=False."""
    if name in _meshes:
        return _meshes[name]
    bm = bmesh.new()
    bmesh.ops.create_cube(bm, size=1.0)
    bmesh.ops.scale(bm, vec=(sx, sz, sy), verts=bm.verts)
    if bottom:
        bmesh.ops.translate(bm, vec=(0, 0, sy / 2), verts=bm.verts)
    return _finish(name, bm, mat)


def boxes_mesh(name, mat, boxes):
    """Several boxes as one mesh: each (sx, sy, sz, x, y, z), the size and the centre of its bottom face."""
    if name in _meshes:
        return _meshes[name]
    bm = bmesh.new()
    for sx, sy, sz, x, y, z in boxes:
        made = bmesh.ops.create_cube(bm, size=1.0)["verts"]
        bmesh.ops.scale(bm, vec=(sx, sz, sy), verts=made)
        bmesh.ops.translate(bm, vec=B(x, y + sy / 2, z), verts=made)
    return _finish(name, bm, mat)


def profile_mesh(name, mat, outline, width):
    """A flat shape cut from a board `width` thick (X): `outline` is its edge as (z, y) points in order."""
    if name in _meshes:
        return _meshes[name]
    bm = bmesh.new()
    left = [bm.verts.new(B(-width / 2, y, z)) for z, y in outline]
    right = [bm.verts.new(B(width / 2, y, z)) for z, y in outline]
    bm.faces.new(left)
    bm.faces.new(right[::-1])
    for k in range(len(outline)):
        n = (k + 1) % len(outline)
        bm.faces.new((left[n], left[k], right[k], right[n]))
    return _finish(name, bm, mat)


def disc_mesh(name, mat, radius, depth, segments=16, front_radius=None):
    """A disc facing +Z (a speaker, a dial), centred on its origin; front_radius narrows or widens its front."""
    if name in _meshes:
        return _meshes[name]
    bm = bmesh.new()
    bmesh.ops.create_cone(bm, cap_ends=True, segments=segments, radius1=radius,
                          radius2=radius if front_radius is None else front_radius, depth=depth)
    bmesh.ops.rotate(bm, cent=(0, 0, 0), matrix=Matrix.Rotation(-math.pi / 2, 3, "X"), verts=bm.verts)
    return _finish(name, bm, mat)


def laid_flat(name, upright):
    """A copy of a mesh that stands in the X/Y plane, laid on the ground: its top to the north (+Z), its front up."""
    if name in _meshes:
        return _meshes[name]
    mesh = upright.copy()
    mesh.name = name
    for v in mesh.vertices:                 # Blender: (x, y, z) = game (x, z, y)
        v.co = (v.co.x, v.co.z, -v.co.y)
    mesh.update()
    _meshes[name] = mesh
    return mesh


def art_mesh(name, mat, width, height, down=False, flat=False):
    """A flat picture facing +Z, centred on its origin, the whole image across it; down=True turns the image a quarter
    so that a wide one runs down a tall picture (its left end at the top). flat=True: lying on the ground instead,
    facing up, the image's top to the north (+Z)."""
    if name in _meshes:
        return _meshes[name]
    bm = bmesh.new()
    uv = bm.loops.layers.uv.new("UVMap")
    corners = ((-width / 2, -height / 2), (width / 2, -height / 2), (width / 2, height / 2), (-width / 2, height / 2))
    # seen from its front the game's X runs to the left, so the image is laid on from the right
    coords = ((1, 1), (1, 0), (0, 0), (0, 1)) if down else ((1, 0), (0, 0), (0, 1), (1, 1))
    if flat:                                # seen from above with north up, X runs to the right
        coords = ((0, 0), (1, 0), (1, 1), (0, 1))
    verts = [bm.verts.new(B(x, 0, y) if flat else B(x, y, 0)) for x, y in corners]
    pairs = list(zip(verts, coords))
    front = Vector(B(0, 1, 0) if flat else B(0, 0, 1))
    if (verts[1].co - verts[0].co).cross(verts[3].co - verts[0].co).dot(front) < 0:
        pairs.reverse()
    face = bm.faces.new([v for v, _ in pairs])
    for loop, (_, coord) in zip(face.loops, pairs):
        loop[uv].uv = coord
    bmesh.ops.triangulate(bm, faces=bm.faces)
    mesh = bpy.data.meshes.new(name)
    bm.to_mesh(mesh)
    bm.free()
    mesh.materials.append(mat)
    _meshes[name] = mesh
    return mesh


def art_material(tag=None):
    """M_game_art / M_game_art_<tag>: a cut-out whose picture is empty in the level file, so nothing of it is seen.
    The game puts a picture of the player's own install in its place when that has been cut out (avatars.py --art:
    game_art.png, game_art_<tag>.png). No game picture is ever in the level file."""
    name = "M_game_art" + ("_" + tag if tag else "")
    if name in _materials:
        return _materials[name]
    image = bpy.data.images.new(name[2:], 4, 4, alpha=True)
    image.pixels = [0.0] * (4 * 4 * 4)
    image.pack()
    mat = material(name, (0.7, 0.7, 0.7), roughness=0.6, image=image)
    mat["glow"] = 0.2                   # lit from within, like a printed light box: it reads in the shade too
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


def crest_material():
    """The cabinets' own crests: gold, and left out by the game when it has the player's logo (art_material)."""
    return material("M_crest", (0.83, 0.62, 0.22), roughness=0.3, metallic=1.0, surface="metal")


ART_ASPECT = 2.8        # the title logo, wide to tall


def plane_mesh(name, mat, sx, sz, cells=8):
    """A horizontal grid facing up, sx by sz, centred on its origin."""
    if name in _meshes:
        return _meshes[name]
    bm = bmesh.new()
    nx, nz = max(1, round(sx / cells)), max(1, round(sz / cells))
    grid = [[bm.verts.new(B(-sx / 2 + sx * i / nx, 0, -sz / 2 + sz * j / nz)) for i in range(nx + 1)] for j in range(nz + 1)]
    for j in range(nz):
        for i in range(nx):
            bm.faces.new((grid[j][i], grid[j + 1][i], grid[j + 1][i + 1], grid[j][i + 1]))
    mesh = _finish(name, bm, mat)
    if mesh.polygons[0].normal.z < 0:
        mesh.flip_normals()
    return mesh


def cylinder_mesh(name, mat, radius, height, segments=16, top_radius=None):
    if name in _meshes:
        return _meshes[name]
    bm = bmesh.new()
    bmesh.ops.create_cone(bm, cap_ends=True, segments=segments, radius1=radius,
                          radius2=radius if top_radius is None else top_radius, depth=height)
    bmesh.ops.translate(bm, vec=(0, 0, height / 2), verts=bm.verts)
    return _finish(name, bm, mat)


def lathe(bm, profile, segments, at=(0.0, 0.0, 0.0), turn=0.0):
    """Adds a turned shape to bm: `profile` is (radius, height) from the bottom up, around the vertical through `at`
    (game axes). A radius of 0 is a point; an open end with a radius is closed by a flat cap."""
    rings = []
    for radius, height in profile:
        if radius <= 1e-6:
            rings.append([bm.verts.new(B(at[0], at[1] + height, at[2]))])
        else:
            rings.append([bm.verts.new(B(at[0] + radius * math.cos(turn + math.tau * k / segments), at[1] + height,
                                         at[2] + radius * math.sin(turn + math.tau * k / segments))) for k in range(segments)])
    for low, high in zip(rings, rings[1:]):
        for k in range(segments):
            j = (k + 1) % segments
            if len(low) == 1 and len(high) == 1:
                continue
            if len(low) == 1:
                bm.faces.new([low[0], high[j], high[k]])
            elif len(high) == 1:
                bm.faces.new([low[k], low[j], high[0]])
            else:
                bm.faces.new([low[k], low[j], high[j], high[k]])
    for ring in (rings[0], rings[-1]):
        if len(ring) > 1:
            bm.faces.new(ring)


def box(bm, size, at):
    """Adds a box to bm: `size` (x, y, z), `at` the centre of its bottom face (game axes)."""
    made = bmesh.ops.create_cube(bm, size=1.0)["verts"]
    bmesh.ops.scale(bm, vec=(size[0], size[2], size[1]), verts=made)
    bmesh.ops.translate(bm, vec=B(at[0], at[1] + size[1] / 2, at[2]), verts=made)


def built_mesh(name, mat, build):
    """A mesh of several closed pieces: build(bm) adds them (lathe, box)."""
    if name in _meshes:
        return _meshes[name]
    bm = bmesh.new()
    build(bm)
    return _finish(name, bm, mat)


def sphere_mesh(name, mat, radius, squash=1.0):
    if name in _meshes:
        return _meshes[name]
    bm = bmesh.new()
    bmesh.ops.create_icosphere(bm, subdivisions=2, radius=radius)
    bmesh.ops.scale(bm, vec=(1, 1, squash), verts=bm.verts)
    return _finish(name, bm, mat)


def sector_mesh(name, mat, r_in, r_out, half_angle, height, segments=24):
    """A ring sector around the origin, opening towards -Z (south), from the floor up to `height`."""
    if name in _meshes:
        return _meshes[name]
    bm = bmesh.new()
    rings = []
    for i in range(segments + 1):
        a = -half_angle + 2 * half_angle * i / segments
        s, c = math.sin(a), -math.cos(a)                       # game x, z
        rings.append([bm.verts.new(B(r * s, y, r * c)) for r in (r_in, r_out) for y in (0.0, height)])
    for a, b in zip(rings, rings[1:]):
        bm.faces.new((a[1], a[3], b[3], b[1]))                 # top
        bm.faces.new((a[0], b[0], b[2], a[2]))                 # bottom
        bm.faces.new((a[2], b[2], b[3], a[3]))                 # outer riser
        bm.faces.new((a[0], a[1], b[1], b[0]))                 # inner
    for ring in (rings[0], rings[-1]):
        bm.faces.new((ring[0], ring[2], ring[3], ring[1]))     # ends
    return _finish(name, bm, mat)


def roof_mesh(name, mat, sx, sz, rise, eave=0.25):
    """A hipped roof: sx by sz at the eaves, rising `rise` to a ridge along X, with a concave slope and corners that
    turn up. `eave` is the thickness of its edge. Origin at the eave centre, on the underside."""
    if name in _meshes:
        return _meshes[name]
    bm = bmesh.new()
    hx, hz = sx / 2, sz / 2
    ridge = max(hx - hz * 0.9, hx * 0.15)
    nx, nz = 24, 12
    lift = 0.2 * rise

    def under(x, z):                                           # the underside: level, the corners lifted
        return lift * (abs(x) / hx) ** 5 * (abs(z) / hz) ** 5

    def over(x, z):
        t = min(1 - abs(z) / hz, (hx - abs(x)) / (hx - ridge))
        return under(x, z) + eave + rise * max(0.0, min(1.0, t)) ** 1.7

    top, bottom = [], []
    for j in range(nz + 1):
        z = -hz + sz * j / nz
        xs = [-hx + sx * i / nx for i in range(nx + 1)]
        top.append([bm.verts.new(B(x, over(x, z), z)) for x in xs])
        bottom.append([bm.verts.new(B(x, under(x, z), z)) for x in xs])
    for j in range(nz):
        for i in range(nx):
            bm.faces.new((top[j][i], top[j + 1][i], top[j + 1][i + 1], top[j][i + 1]))
            bm.faces.new((bottom[j][i], bottom[j][i + 1], bottom[j + 1][i + 1], bottom[j + 1][i]))
    for i in range(nx):
        bm.faces.new((bottom[0][i], top[0][i], top[0][i + 1], bottom[0][i + 1]))
        bm.faces.new((bottom[nz][i], bottom[nz][i + 1], top[nz][i + 1], top[nz][i]))
    for j in range(nz):
        bm.faces.new((bottom[j][0], bottom[j + 1][0], top[j + 1][0], top[j][0]))
        bm.faces.new((bottom[j][nx], top[j][nx], top[j + 1][nx], bottom[j + 1][nx]))
    mesh = _finish(name, bm, mat)
    for poly in mesh.polygons:                                 # the slope is one curved surface; edge and underside stay flat
        poly.use_smooth = poly.normal.z > 0.2
    return mesh


def emblem_mesh(name, mat, size, depth):
    """A crest for banners, upright in the X/Y plane and centred on its origin: a diamond outline, a small diamond
    inside it and a bar above and below. `depth` is its thickness along Z."""
    if name in _meshes:
        return _meshes[name]
    bm = bmesh.new()

    def bar(length, thick, x, y, angle):
        made = bmesh.ops.create_cube(bm, size=1.0)["verts"]
        bmesh.ops.scale(bm, vec=(length, depth, thick), verts=made)
        bmesh.ops.rotate(bm, cent=(0, 0, 0), matrix=Matrix.Rotation(angle, 3, "Y"), verts=made)
        bmesh.ops.translate(bm, vec=(x, 0, y), verts=made)

    r, t = size * 0.5, size * 0.09
    side = r * math.sqrt(2)
    for sx_, sy_ in ((1, 1), (1, -1), (-1, 1), (-1, -1)):
        bar(side + t, t, sx_ * r / 2, sy_ * r / 2, math.pi / 4 * sx_ * sy_)
    bar(size * 0.26, size * 0.26, 0, 0, math.pi / 4)
    for sy_ in (-1, 1):
        bar(size * 0.9, t, 0, sy_ * size * 0.78, 0)
    return _finish(name, bm, mat)


def scatter_mesh(name, mat, count, radius, seed, size=0.09):
    """Fallen petals: `count` small quads lying flat within `radius` of the origin, denser towards the middle."""
    if name in _meshes:
        return _meshes[name]
    import random
    rng = random.Random(seed)
    bm = bmesh.new()
    for _ in range(count):
        r, a, turn = radius * rng.random() ** 0.7, rng.random() * math.tau, rng.random() * math.tau
        w, d = size * (0.7 + 0.6 * rng.random()), size * (0.4 + 0.3 * rng.random())
        cx, cz = r * math.cos(a), r * math.sin(a)
        ux, uz, vx, vz = math.cos(turn) * w, math.sin(turn) * w, -math.sin(turn) * d, math.cos(turn) * d
        bm.faces.new([bm.verts.new(B(cx + ux * i + vx * j, 0, cz + uz * i + vz * j)) for i, j in ((-.5, -.5), (.5, -.5), (.5, .5), (-.5, .5))])
    mesh = _finish(name, bm, mat)
    if any(poly.normal.z < 0 for poly in mesh.polygons):       # separate quads: turn each one up
        bm = bmesh.new()
        bm.from_mesh(mesh)
        bmesh.ops.reverse_faces(bm, faces=[f for f in bm.faces if f.normal.z < 0])
        bm.to_mesh(mesh)
        bm.free()
    return mesh


def planar_uv(mesh, metres_per_tile):
    """UVs from the mesh's own X/Y (game X/Z): use for a floor that is placed without rotation or scale."""
    layer = mesh.uv_layers.new(name="UVMap")
    for loop in mesh.loops:
        v = mesh.vertices[loop.vertex_index].co
        layer.data[loop.index].uv = (v.x / metres_per_tile, v.y / metres_per_tile)


def place(name, mesh, pos, yaw=0.0, coll=None, scale=None):
    obj = bpy.data.objects.new(name, mesh)
    obj.location = B(*pos)
    obj.rotation_euler = (0, 0, -yaw)
    if scale:
        obj.scale = (scale[0], scale[2], scale[1])
    (coll or bpy.context.scene.collection).objects.link(obj)
    return obj


def marker(name, pos, yaw=0.0, coll=None, **extras):
    """An empty whose local +Y (game +Z) is its forward direction."""
    obj = bpy.data.objects.new(name, None)
    obj.empty_display_type = "SINGLE_ARROW"
    obj.empty_display_size = 0.6
    obj.location = B(*pos)
    obj.rotation_euler = (0, 0, -yaw)
    for key, value in extras.items():
        obj[key] = value
    (coll or bpy.context.scene.collection).objects.link(obj)
    return obj


def look_marker(name, pos, target, coll=None, **extras):
    """A marker whose forward (local +Y) points from pos to target, with no roll."""
    obj = marker(name, pos, 0.0, coll, **extras)
    forward = (B(*target) - B(*pos)).normalized()
    obj.rotation_euler = forward.to_track_quat("Y", "Z").to_euler()
    return obj


def volume(name, center, half, yaw=0.0, coll=None, axes=None):
    """A cube empty; its scale is the half extent (X, Y, Z in game axes). axes: optional game-space (ax, ay, az)."""
    obj = bpy.data.objects.new(name, None)
    obj.empty_display_type = "CUBE"
    obj.empty_display_size = 1.0
    if axes:
        ax, ay, az = (B(*a).normalized() for a in axes)
        rot = Matrix((ax, az, ay)).transposed()            # columns: Blender local X, Y, Z
        if rot.determinant() < 0:
            raise ValueError(name + ": axes must be right-handed in Blender space")
        obj.matrix_world = Matrix.Translation(B(*center)) @ rot.to_4x4()
    else:
        obj.location = B(*center)
        obj.rotation_euler = (0, 0, -yaw)
    obj.scale = (half[0], half[2], half[1])
    (coll or bpy.context.scene.collection).objects.link(obj)
    return obj
