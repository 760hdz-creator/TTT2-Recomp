"""A Tekken 8 costume's skeletal meshes -> one skinned model in TTT2 space, the dict convert/model.py's
load_tekken7_model makes of a Tekken 7 costume (the TTT2 side of model.convert takes either).

* Each part (body, face, hair: the _msl meshes) is read with tekken8.mesh, its joints renamed with names.canonical
  (Tekken 7's names, a name of its own for every joint), the skeletons merged by name (model.merge_skeletons: the
  face mesh's joints first, as the definition's merge order says).
* Parts bound to another rig than the first part's are re-bound to it first (rebind): Azucena's body and hair
  extras are bound to a rig of her own proportions (hips 3 cm, head 4.3 cm higher, the control joints Top / Trans /
  Rot anywhere), her face and hair to the standard one; Tekken 8 skins each mesh over its own bind, but merged by
  name every disagreeing joint of the body became a copy the re-pose did not turn (her arms stayed in the A-pose
  on T-pose bones). The standard rig is the one her animations are retargeted from (anim.load_skeleton).
* The simulation proxies (the cloth solver's copies, mesh.SIM_MATERIALS) are left out, as the Tekken 7 loader
  leaves out a cloth's simulation copy.
* Coordinates as for Tekken 7 (same units and axes: centimetres, Z up, facing +Y, left +X): Y and Z swapped,
  centimetres -> millimetres by way of float32 metres; the swap is a reflection, so the bitangent sign flips and
  triangles turn round.
* The bind pose stays Tekken 8's: an A-pose (upper arms 45 degrees down, forearms 15 degrees forward, legs 6
  degrees out); skeleton.repose turns it into the donor's T-pose before skeleton.build. bones['follow'] tells it
  which joints turn with a limb other than their parent's (names.follow), as (merged bone, share) or None.
* Tekken 8 may draw the fighter in a "proportion pose" (PRB_CH_<code>_msl: Reina taller by 2.5-2.9 cm, her head
  1.071 times larger); whether the game applies it is not known, so it is not applied: the mesh as it is bound.

Written for this project from the files themselves (no third-party code).
"""
import re
from types import SimpleNamespace

import numpy as np

from .. import InputError
from ..convert import model as convert_model
from ..tekken7 import mesh as t7mesh
from . import bake, material as t8material, mesh as t8mesh, names, staticmesh, zen


class WornItem:
    """A costume's static mesh worn rigidly on the head (Victor's glasses) with a skeletal mesh's interface, so that it
    is merged, decimated and drawn as one part of the costume. Tekken 8 models it in the body's axes about the joint
    (its offset slot's rotation only undoes the joint's own; Victor's lenses come 3 cm in front of his eyes, his temples
    reach his ears), so the joint's bind position and the slot's scale place it."""
    JOINT = 'Head'

    def __init__(self, store, path, scale=1.0, ref=None):
        self.mesh = staticmesh.StaticMesh(store, path)
        self.name = self.mesh.name
        self.scale = scale
        self.materials = [{'material': ref_, 'slot': None} for ref_ in self.mesh.materials]
        self.props = {}
        self.skeleton = dict(ref) if ref is not None else None
        n = len(self.mesh.positions)
        self.lods = [SimpleNamespace(num_vertices=n, sections=[
            SimpleNamespace(material_index=slot, cloth_mapping=0, cloth_asset=None, base_vertex=0, num_vertices=n)
            for slot, _ in self.mesh.triangles()])]

    def material_name(self, index):
        ref = self.materials[index]['material'] if 0 <= index < len(self.materials) else None
        return zen.short_name(ref) if ref else 'None'

    def geometry(self, lod_index=0):
        g = t7mesh.global_matrices(self.skeleton['pose'], self.skeleton['parents'])
        at = self.skeleton['names'].index(self.JOINT)
        sm = self.mesh
        n = len(sm.positions)
        joints = np.zeros((n, 1), np.int32)
        joints[:] = at
        return {'positions': (sm.positions * self.scale + g[at][:3, 3]).astype(np.float32),
                'normals': sm.normals.astype(np.float32), 'tangents': sm.tangents.astype(np.float32), 'uvs': sm.uvs,
                'joints': joints, 'weights': np.ones((n, 1), np.float32),
                'triangles': [t for _, t in sm.triangles()]}


class HeldItem:
    """An item of its own rig that Tekken 8 hangs on a joint of the fighter's (a BaseItem's SourceMuscleRigMesh: Nina's
    gun, in each hand's L_Have / R_Have) with a skeletal mesh's interface: a part of the costume bound to that joint, its
    own root at the joint. Its own joints (the gun's slide, hammer and shell, which its clips move) stay at their bind."""

    def __init__(self, store, path, joint, ref):
        self.mesh = t8mesh.SkeletalMesh(store, path)
        self.joint = joint
        self.skeleton = dict(ref)

    def __getattr__(self, name):
        return getattr(self.mesh, name)

    def geometry(self, lod_index=0):
        geo = dict(self.mesh.geometry(lod_index))
        at = self.skeleton['names'].index(self.joint)
        g = t7mesh.global_matrices(self.skeleton['pose'], self.skeleton['parents'])[at].astype(np.float64)
        turn = g[:3, :3] / np.linalg.norm(g[:3, :3], axis=0)
        n = len(geo['positions'])
        geo['positions'] = (geo['positions'].astype(np.float64) @ g[:3, :3].T + g[:3, 3]).astype(np.float32)
        geo['normals'] = (geo['normals'][:, :3].astype(np.float64) @ turn.T).astype(np.float32)
        geo['tangents'] = np.concatenate([(geo['tangents'][:, :3].astype(np.float64) @ turn.T).astype(np.float32),
                                          geo['tangents'][:, 3:]], 1)
        geo['joints'] = np.full((n, 1), at, np.int32)
        geo['weights'] = np.ones((n, 1), np.float32)
        return geo


def _weighted(geo):
    return set(np.unique(geo['joints'][geo['weights'] > 0]).tolist())


def _near(m):
    """A bind change too small to matter (convert/model.merge_skeletons's test: 0.05 cm, 1e-3)."""
    return np.abs(m[:3, 3]).max() < 0.05 and np.abs(m[:3, :3] - np.eye(3)).max() < 1e-3


def rebind(skel, geo, ref, always=False):
    """A part bound to another rig than ref (a skeleton dict: names, parents, pose) -> (its skeleton with ref's joint
    poses, its geometry moved with them: each vertex by its joints' changes of bind, blended by its weights; normals
    and tangents turned), or (skel, geo) as they are when every joint skinned agrees. A joint ref lacks (or under
    another parent) keeps its place under its parent."""
    g = t7mesh.global_matrices(skel['pose'], skel['parents'])
    rg = t7mesh.global_matrices(ref['pose'], ref['parents'])
    at = {nm.lower(): i for i, nm in enumerate(ref['names'])}
    new = np.empty_like(g)
    for i, nm in enumerate(skel['names']):
        p, j = skel['parents'][i], at.get(nm.lower())
        same_parent = j is not None and ((p < 0 and ref['parents'][j] < 0) or (
            p >= 0 and ref['parents'][j] >= 0 and ref['names'][ref['parents'][j]].lower() == skel['names'][p].lower()))
        new[i] = rg[j] if same_parent else (new[p] @ np.linalg.inv(g[p]) @ g[i] if p >= 0 else g[i])
    change = new @ np.linalg.inv(g)
    if not always and all(_near(change[i]) for i in _weighted(geo)):
        return skel, geo
    w = geo['weights'].astype(np.float64)
    w = w / np.maximum(w.sum(1, keepdims=True), 1e-12)
    blend = np.einsum('vk,vkij->vij', w, change[geo['joints']])
    out = dict(geo)
    out['positions'] = (np.einsum('vij,vj->vi', blend[:, :3, :3], geo['positions'].astype(np.float64))
                        + blend[:, :3, 3]).astype(np.float32)

    def turned(d):
        t = np.einsum('vij,vj->vi', blend[:, :3, :3], d.astype(np.float64))
        return (t / np.maximum(np.linalg.norm(t, axis=1, keepdims=True), 1e-12)).astype(np.float32)
    out['normals'] = turned(geo['normals'][:, :3])
    out['tangents'] = np.concatenate([turned(geo['tangents'][:, :3]), geo['tangents'][:, 3:]], 1)
    pose = np.array([t7mesh.matrix_to_pose(np.linalg.inv(new[p]) @ new[i] if p >= 0 else new[i])
                     for i, p in enumerate(skel['parents'])], np.float32)
    return dict(skel, pose=pose), out


NECK_NEAR = 3.0                 # cm: a body's skin this near the face's neck rim belongs to the seam
NECK_SHARED = 0.02              # cm: a rim vertex with a skin vertex this near shares the seam
NECK_OFF = 0.1                  # cm: the rim's median distance from the skin from which the two do not meet
NECK_CRACK = 1.0                # cm: a rim vertex this near the skin's new edge is put on it


def _open_loops(positions, triangles):
    """The open edges of triangles (n, 3), vertices welded by place -> [vertex numbers of each loop] (one vertex a
    place), widest first."""
    place = {}
    weld = np.array([place.setdefault(tuple(v), len(place)) for v in np.round(positions, 2).tolist()])
    first = np.full(len(place), -1, np.int64)
    first[weld[::-1]] = np.arange(len(weld))[::-1]
    t = weld[triangles]
    edges = np.sort(np.concatenate([t[:, [0, 1]], t[:, [1, 2]], t[:, [2, 0]]]), 1)
    edges = edges[edges[:, 0] != edges[:, 1]]
    edges, count = np.unique(edges, axis=0, return_counts=True)
    link = {}
    for x, y in edges[count == 1].tolist():
        link.setdefault(x, []).append(y)
        link.setdefault(y, []).append(x)
    loops, seen = [], set()
    for start in link:
        if start in seen:
            continue
        todo, loop = [start], []
        while todo:
            u = todo.pop()
            if u not in seen:
                seen.add(u)
                loop.append(u)
                todo += link[u]
        loops.append(first[loop])
    return sorted(loops, key=lambda l: -np.ptp(positions[l], axis=0).max())


def neck_seam(face, body, mesh, tag, log=print, face_mesh=None):
    """A body whose bare neck does not end on the face's neck rim, joined to it. Tekken 8's bodies share the rim with
    the face vertex for vertex; Jin's Demon dogi and hooded jacket are bound to another rig (Neck 4.9 cm higher, Head
    2.7), and moved to his own their neck skin ends up to 1.4 cm inside the rim and short of it at the nape: an open
    ring round the base of his neck, his head seeming to float. The skin's vertices that lie under the face's neck (over
    the rim, inside it) and its open edge within NECK_NEAR of the rim are moved to the nearest rim vertex, with its
    normal and its skin weights (face_mesh: the face's mesh, for its joints' names; a vertex at the rim's place but
    weighted otherwise leaves it in every pose but the bind's: a hairline open at the side of the neck): the skin ends
    on the rim. The skin has fewer vertices round the neck than the rim, so a rim vertex none came
    to is put on the skin's new edge (under NECK_CRACK from it: a sliver open at the nape otherwise).
    -> (the face's geometry, the body's): as they are when the seam is shared or no skin is near."""
    skin = [t for i, t in enumerate(body['triangles'])
            if re.search('skin', mesh.material_name(mesh.lods[0].sections[i].material_index), re.I)]
    fp = face['positions'].astype(np.float64)
    loops = [l for l in _open_loops(fp, np.concatenate(face['triangles'])) if np.ptp(fp[l], axis=0).max() > 8.0]
    if not skin or not loops:
        return face, body
    rim = min(loops, key=lambda l: fp[l][:, 2].mean())          # (the lowest wide loop: the neck's)
    rp = fp[rim]
    bp = body['positions'].astype(np.float64)
    used = np.unique(np.concatenate(skin))
    gap = np.linalg.norm(bp[used][:, None] - rp[None], axis=2)      # (skin vertex, rim vertex)
    if (gap.min(0) < NECK_SHARED).mean() > 0.9 or gap.min() > NECK_NEAR:
        return face, body
    # how far the rim is from the skin's surface: a skin of another mesh density lying on the rim needs nothing
    near = used[gap.min(1) < 2 * NECK_NEAR]
    if np.median(np.linalg.norm(bp[near][:, None] - rp[None], axis=2).min(0)) < NECK_OFF:
        return face, body
    centre = rp[:, :2].mean(0)
    angle = lambda q: np.arctan2(q[:, 1] - centre[1], q[:, 0] - centre[0])
    order = np.argsort(angle(rp))
    ring = np.concatenate([angle(rp)[order] - 2 * np.pi, angle(rp)[order], angle(rp)[order] + 2 * np.pi])
    height = lambda q: np.interp(angle(q), ring, np.tile(rp[order, 2], 3))
    radius = lambda q: np.interp(angle(q), ring, np.tile(np.linalg.norm(rp[order, :2] - centre, axis=1), 3))
    q = bp[used]
    under = (q[:, 2] > height(q)) & (np.linalg.norm(q[:, :2] - centre, axis=1) < radius(q) + 1.5)
    edge = np.zeros(len(bp), bool)
    for loop in _open_loops(bp, np.concatenate(skin)):
        edge[loop] = True
    # (a welded place stands for every vertex at it)
    place = {}
    weld = np.array([place.setdefault(tuple(v), len(place)) for v in np.round(bp[used], 2).tolist()])
    at_edge = np.zeros(len(place), bool)
    at_edge[weld[edge[used]]] = True
    move = under | (at_edge[weld] & (gap.min(1) < NECK_NEAR))
    if not move.any():
        return face, body
    to = rim[gap[move].argmin(1)]
    out = dict(body)
    out['positions'] = body['positions'].copy()
    out['normals'] = body['normals'].copy()
    out['positions'][used[move]] = face['positions'][to]
    out['normals'][used[move], :3] = face['normals'][to, :3]
    if face_mesh is not None:
        names = mesh.skeleton['names']
        index = np.array([names.index(n) if n in names else -1 for n in face_mesh.skeleton['names']])
        fj, fw = index[face['joints'][to]], face['weights'][to].astype(np.float32)
        known = ((fj >= 0) | (fw <= 0)).all(1)              # (every joint that holds it is one of the body's)
        width = max(fj.shape[1], body['joints'].shape[1])
        wide = lambda x, k: np.concatenate([x, np.zeros((len(x), k - x.shape[1]), x.dtype)], 1)
        out['joints'], out['weights'] = wide(body['joints'], width), wide(body['weights'], width)
        out['joints'][used[move][known]] = wide(np.where(fw > 0, fj, 0).astype(body['joints'].dtype), width)[known]
        out['weights'][used[move][known]] = wide(fw.astype(body['weights'].dtype), width)[known]
    # the skin's edges along the rim now, and the rim vertices between their ends
    now = np.full(len(bp), -1, np.int64)
    now[used[move]] = to
    t = now[np.concatenate(skin)]
    sides = np.concatenate([t[:, [0, 1]], t[:, [1, 2]], t[:, [2, 0]]])
    sides = np.unique(np.sort(sides[(sides >= 0).all(1) & (sides[:, 0] != sides[:, 1])], 1), axis=0)
    closed = 0
    if len(sides):
        a, b = fp[sides[:, 0]], fp[sides[:, 1]]
        ab = b - a
        new_face = face['positions'].copy()
        joints, weights = face['joints'].copy(), face['weights'].copy()
        for v in np.setdiff1d(rim, to):
            along = np.clip(((fp[v] - a) * ab).sum(1) / np.maximum((ab * ab).sum(1), 1e-12), 0.0, 1.0)
            on = a + ab * along[:, None]
            k = np.linalg.norm(on - fp[v], axis=1).argmin()
            if np.linalg.norm(on[k] - fp[v]) < NECK_CRACK:
                here = np.abs(fp - fp[v]).max(1) < 0.005                  # (every face vertex at that place)
                new_face[here] = on[k]
                # held as the edge it lies on is, at that point of it: it stays on the edge in every pose
                mix = {}
                for end, share in ((sides[k, 0], 1.0 - along[k]), (sides[k, 1], along[k])):
                    for j, w in zip(face['joints'][end].tolist(), face['weights'][end].tolist()):
                        if w > 0 and share > 0:
                            mix[j] = mix.get(j, 0.0) + w * share
                top = sorted(mix.items(), key=lambda x: -x[1])[:joints.shape[1]]
                total = sum(w for _, w in top)
                joints[here], weights[here] = 0, 0
                for n, (j, w) in enumerate(top):
                    joints[here, n], weights[here, n] = j, w / total
                closed += 1
        face = dict(face, positions=new_face, joints=joints, weights=weights)
    log('  %s: its neck skin did not end on the face\'s neck rim (%.1f cm from it at most): %d vertices moved to the rim '
        '(%d that lay under the face\'s neck, %.1f cm at most), %d rim vertices put on the skin\'s edge' % (
            tag, float(gap.min(0).max()), int(move.sum()), int(under.sum()), float(gap[move].min(1).max()), closed))
    return face, out


def section_uvs(materials, m, geo):
    """A mesh's texture coordinates (n, 2): UV0, but a section whose material lays its colour out along another set
    ('Use UV1 for BaseColor': Miary Zo's tail, a strip along its length in UV1, its UV0 the dissolve's layout) takes
    that set (bake.uv_set). materials: tekken8.material.Materials."""
    uv = geo['uvs'][:, 0].copy()
    for si, s in enumerate(m.lods[0].sections):
        ref = m.materials[s.material_index]['material'] if 0 <= s.material_index < len(m.materials) else None
        if not ref or geo['uvs'].shape[1] < 2:
            continue
        try:
            k = bake.uv_set(materials.effective(ref), 'BaseColor')
        except (KeyError, ValueError, InputError):       # (a material it cannot read: UV0, as before)
            continue
        if 0 < k < geo['uvs'].shape[1]:
            used = np.unique(geo['triangles'][si])
            uv[used] = geo['uvs'][used, k]
    return uv


_rests = {}
MIRROR_Q, MIRROR_T = np.array([-1.0, 1.0, -1.0, 1.0]), np.array([1.0, -1.0, 1.0])     # (a rotation, a place: Y mirrored)


def use_rest(store, rest):
    """Joints of the fighter's (rest_pose's answer) whose bind is a clip's pose, for load_model on that store."""
    _rests[id(store)] = rest


def rest_pose(bank_path, category, index, frame=0):
    """{Tekken 8 joint name: (rotation x y z w or None, translation (cm) or None)} of a clip of the fighter's own
    animation bank (key list `category`, its `index`-th key) at `frame`: the joints it moves, as their bind (a
    definition's TEKKEN8['rest_clip']: Angel Jin's wings, bound spread 3 m high, rest folded down his back as list-3
    clip 0 has them; the body's clips never move them). A clip's joints are the mesh's mirrored in Y (snakes8.D: the
    wing roots' place, (19.8, 19, 6) cm in the mesh, is (19.8, -19, 6) in the clip): taken back, so the folded wings
    hang behind him (61 to 13 cm back, 34 to 187 cm up), not in front."""
    from . import anmbin, panm
    bank = anmbin.Bank(bank_path)
    try:
        keys = bank.key_lists[category]
        blob = bank.blob(category, keys[index]) if index < len(keys) else None
        if blob is None:
            raise InputError('the animation bank %s has no clip %d in its list %d: dump the fighter again'
                             % (bank_path, index, category))
        a = panm.Animation(blob)
        f = min(frame, a.frames - 1)
        return {n: (np.asarray(j.rotation[f], np.float64) * MIRROR_Q if j.stored_rotation else None,
                    np.asarray(j.translation[f], np.float64) * MIRROR_T if j.stored_translation else None)
                for n, j in a.joints().items()}
    finally:
        bank.close()


def rested(store, m, geo, source, log=print):
    """Part m (geometry geo, Tekken 8 joint names `source`) re-bound in the rest pose use_rest gave the store, if any
    (a body-rig summon's mesh too: convert/prefabs8.py BodyRig)."""
    rest = _rests.get(id(store))
    return _rested(m, geo, source, rest, log) if rest else geo


def _rested(m, geo, source, rest, log):
    """Part m (geometry geo, Tekken 8 joint names `source`) re-bound with rest's joints in their rest pose."""
    pose = np.array(m.skeleton['pose'], np.float64)
    moved = [i for i, n in enumerate(source) if n in rest]
    if not moved:
        return geo
    for i in moved:
        q, t = rest[source[i]]
        if q is not None:
            pose[i, 0:4] = q / max(np.linalg.norm(q), 1e-12)
        if t is not None:
            pose[i, 4:7] = t
    skel, out = rebind(m.skeleton, geo, dict(m.skeleton, pose=pose))
    if out is not geo:
        log('  %s: %d joints bound in their rest pose (vertices moved %.1f cm at most)' % (
            m.name, len(moved), float(np.abs(out['positions'] - geo['positions']).max())))
        m.skeleton = dict(skel, names=m.skeleton['names'])
    return out


SUNK = 15.0                     # cm: a mesh whose vertices lie this far under its own Head joint, on average


def unsunk(store, m, geo, path, log=print):
    """Jack-8's face is modelled on the standard rig (its vertices 153 to 185 cm up, round a Head joint at 168) but its
    mesh names his own rig (Head at 202.9), which Tekken 8 skins it over: drawn as bound it lay 35 cm low, inside his
    chest, under a visor and hair that are modelled on his rig. Every other fighter's face lies 2 to 4 cm over its
    Head joint. Such a mesh (SUNK under its Head joint) is moved as one piece from the standard rig's Head joint, which
    its _faceneck_ mesh names, to its own; any other is returned as it is."""
    head = names.canonical('Head')
    if head not in m.skeleton['names'] or '_fac_' not in path:
        return geo
    g = t7mesh.global_matrices(m.skeleton['pose'], m.skeleton['parents'])
    if float(geo['positions'][:, 2].mean()) - float(g[m.skeleton['names'].index(head)][2, 3]) > -SUNK:
        return geo
    try:
        standard = t8mesh.SkeletalMesh(store, path.replace('_fac_', '_fac_faceneck_')).skeleton
    except (KeyError, OSError, ValueError):
        return geo
    standard = dict(standard, names=[names.canonical(n) for n in standard['names']])
    if head not in standard['names']:
        return geo
    was = t7mesh.global_matrices(standard['pose'], standard['parents'])[standard['names'].index(head)]
    move = g[m.skeleton['names'].index(head)] @ np.linalg.inv(was)      # as one piece, with its Head joint: moved joint
    moved = dict(geo)                                                   # by joint its neck stretched 35 cm to his chest

    def turned(d):
        t = d.astype(np.float64) @ move[:3, :3].T
        return (t / np.maximum(np.linalg.norm(t, axis=1, keepdims=True), 1e-12)).astype(np.float32)
    moved['positions'] = (geo['positions'].astype(np.float64) @ move[:3, :3].T + move[:3, 3]).astype(np.float32)
    moved['normals'] = turned(geo['normals'][:, :3])
    moved['tangents'] = np.concatenate([turned(geo['tangents'][:, :3]), geo['tangents'][:, 3:]], 1)
    log('  %s: modelled on the standard rig, under its own Head joint: moved to its own rig (%.1f cm at most)' % (
        m.name, float(np.abs(moved['positions'] - geo['positions']).max())))
    m.unsunk = True
    return moved


def load_model(store, parts, merge_order, log=print, worn=None, held=None):
    """The costume's meshes as one skinned mesh in TTT2 space (model.load_tekken7_model's dict).
    store: tekken8.store.Store; parts: [(tag, skeletal mesh path)] in mesh order; merge_order: the tags in
    skeleton-merge order (the face's first: its joints own the face); worn: {tag: size} of the parts that are static
    meshes worn on the head (WornItem), after the others in parts. Returns {'bones': {'names', 'parents', 'world'
    (n, 4, 4) bind matrices, mm, 'follow'}, 'prims': [{'part', 'material', 'pos' (mm), 'nrm', 'tan', 'uv', 'joints'
    (n, 8), 'weights' (n, 8), 'tris'}] (prims share the vertex arrays), 'parts': {tag: {'names', 'parents', 'remap'
    (part bone -> merged bone), 'mesh' (its SkeletalMesh), 'first' (its first vertex in the streams), 'source_names'
    (Tekken 8's joint names)}}}."""
    cm = convert_model
    materials = t8material.Materials(store)
    loaded = []
    worn = worn or {}
    held = held or {}                            # ({tag: joint} of the items hung on a joint: HeldItem, after the others)
    for tag, path in parts:
        if tag in held:
            joint = names.canonical(held[tag])    # (on the rig of the first part that has the joint: a face's has no hands)
            rigs = [x[1].skeleton for x in sorted(loaded, key=lambda x: merge_order.index(x[0]))
                    if x[0] not in worn and x[0] not in held and joint in x[1].skeleton['names']]
            if not rigs:
                raise ValueError('no part of the costume has the joint %s (held item %s)' % (held[tag], path))
            m = HeldItem(store, path, joint, rigs[0])
            loaded.append((tag, m, m.geometry(0), list(m.skeleton['names'])))
            continue
        if tag in worn:                          # (on the first part's rig, which is the costume's)
            m = WornItem(store, path, worn[tag], next(x[1] for x in loaded if x[0] == merge_order[0]).skeleton)
            loaded.append((tag, m, m.geometry(0), list(m.skeleton['names'])))
            continue
        m = t8mesh.SkeletalMesh(store, path)
        source = list(m.skeleton['names'])
        m.skeleton['names'] = [names.canonical(n) for n in source]
        geo = m.geometry(0)
        geo = rested(store, m, geo, source, log)    # (joints bound in a clip's pose: rest_pose)
        geo = unsunk(store, m, geo, path, log)      # (Jack-8's face)
        if geo['weights'].shape[1] > 8:
            raise ValueError('%s: %d skin influences (8 at most)' % (m.name, geo['weights'].shape[1]))
        loaded.append((tag, m, geo, source))
    # parts bound to another rig than the first's: re-bound to it (the meshes keep their own skeletons: cloth.py
    # moves their vertices by the merged bind over the mesh's own)
    rigs, ref = {}, None
    # (Jack-8's face mesh names his spine, neck and head where his body has them, but his shoulders where the standard rig
    # has them, 22 cm lower: with its rig as the costume's, his body's shoulders and arms were re-bound that much down, and
    # his neck stood bare as a long column. Such a face takes the body's rig instead)
    body = next((x for x in loaded if x[0].startswith('bd') and x[0] not in worn and x[0] not in held), None)
    for tag, m, geo, source in sorted(loaded, key=lambda x: merge_order.index(x[0])):
        if ref is None:
            ref = m.skeleton
            if getattr(m, 'unsunk', False) and body is not None and body[1] is not m:
                ref = body[1].skeleton
                # (its vertices stay where unsunk put them: only its joints' bind places become the body's)
                rig, _ = rebind(m.skeleton, geo, ref, always=True)
                log('  %s: its rig has joints where the standard rig has them: it takes %s\'s rig' % (tag, body[0]))
                rigs[tag] = SimpleNamespace(skeleton=rig)
            continue
        rig, rebound = rebind(m.skeleton, geo, ref)
        if rebound is not geo:
            log('  %s: bound to another rig than %s\'s: re-bound to it (vertices moved %.1f cm at most)' % (
                tag, merge_order[0], float(np.abs(rebound['positions'] - geo['positions']).max())))
            rigs[tag] = SimpleNamespace(skeleton=rig)
            loaded[[x[0] for x in loaded].index(tag)] = (tag, m, rebound, source)
    # a bare neck that does not end on the face's neck rim (Jin's Demon dogi): joined to it
    face = next((x for x in loaded if x[0] == 'fac'), None)
    for i, (tag, m, geo, source) in enumerate(loaded):
        if face is not None and tag.startswith('bd') and tag not in worn and tag not in held:
            at = [x[0] for x in loaded].index('fac')
            joined, geo = neck_seam(loaded[at][2], geo, m, tag, log, loaded[at][1])
            loaded[i] = (tag, m, geo, source)
            loaded[at] = loaded[at][:2] + (joined,) + loaded[at][3:]
    by_tag = {tag: (m, geo) for tag, m, geo, _ in loaded}
    merged, remaps = cm.merge_skeletons([(t, rigs.get(t, by_tag[t][0]), _weighted(by_tag[t][1]))
                                         for t in merge_order])
    pos, nrm, tan, uvs, jnt, wts, sections = [], [], [], [], [], [], []
    base, first, left_out, unknown = 0, {}, [], {}
    for tag, m, geo, source in loaded:
        n = len(geo['positions'])
        first[tag] = base
        pos.append(geo['positions'])
        nrm.append(geo['normals'])
        tan.append(geo['tangents'])
        uvs.append(section_uvs(materials, m, geo))
        j, w = remaps[tag][geo['joints']], geo['weights']
        if w.shape[1] < 8:
            pad = 8 - w.shape[1]
            j = np.concatenate([j, np.zeros((n, pad), j.dtype)], 1)
            w = np.concatenate([w, np.zeros((n, pad), w.dtype)], 1)
        jnt.append(j)
        wts.append(w)
        for si, s in enumerate(m.lods[0].sections):
            if s.cloth_mapping:                  # a simulation proxy
                left_out.append('%s %s (%d vertices)' % (tag, m.material_name(s.material_index), s.num_vertices))
                continue
            sections.append((tag, m.material_name(s.material_index), geo['triangles'][si] + base))
        share = np.zeros(len(source))
        np.add.at(share, geo['joints'].reshape(-1), geo['weights'].reshape(-1))
        for i in np.nonzero(share)[0]:
            if names.target(source[i]) is None:
                unknown[source[i]] = unknown.get(source[i], 0.0) + float(share[i])
        base += n
    if left_out:
        log('  Tekken 8 simulation proxies left out: %s' % ', '.join(left_out))
    if unknown:
        log('  Tekken 8 joints without a role (their weights go to their parent\'s bone): %s' % ', '.join(
            '%s %.0f' % (k, v) for k, v in sorted(unknown.items(), key=lambda x: -x[1])))
    p = cm._ue_to_ttt2_points(np.concatenate(pos)).astype(np.float64) * cm.M_TO_MM
    nr = cm._ue_to_ttt2_dirs(np.concatenate(nrm)).astype(np.float32).astype(np.float64)
    tg = np.concatenate(tan).astype(np.float32).copy()
    tg[:, :3] = cm._ue_to_ttt2_dirs(tg[:, :3])
    tg[:, 3] = -tg[:, 3]                         # the axis swap is a reflection: the bitangent sign flips
    uv = np.concatenate(uvs).astype(np.float32).astype(np.float64)
    weights = np.concatenate(wts).astype(np.float32)
    weights = weights / np.maximum(weights.sum(1, keepdims=True), 1e-8)
    joints = np.where(weights > 0, np.concatenate(jnt), 0).astype(np.uint16).astype(np.int64)
    streams = dict(pos=p, nrm=nr, tan=tg.astype(np.float64), uv=uv, joints=joints, weights=weights.astype(np.float64))
    prims = [dict(part=tag, material=mat, tris=tri.astype(np.uint32)[:, [0, 2, 1]].astype(np.int64), **streams)
             for tag, mat, tri in sections]
    g = t7mesh.global_matrices(merged['pose'], merged['parents'])
    ibm = np.linalg.inv(cm._ue_to_ttt2_matrix(g)).astype(np.float32)
    world = np.linalg.inv(ibm.astype(np.float64))
    world[:, :3, 3] *= cm.M_TO_MM
    # which merged bone each joint turns with in the re-pose (names.follow), in the part that has the joint
    follow = [None] * len(merged['names'])
    for tag, m, _, source in loaded:
        index = {nm: i for i, nm in enumerate(source)}
        for i, nm in enumerate(source):
            f = names.follow(nm)
            if f is not None and f[0] in index and follow[remaps[tag][i]] is None:
                follow[remaps[tag][i]] = (int(remaps[tag][index[f[0]]]), float(f[1]))
    skeletons = {tag: dict(names=m.skeleton['names'], parents=m.skeleton['parents'], remap=remaps[tag], mesh=m,
                           first=first[tag], source_names=source)
                 for tag, m, _, source in loaded}
    return {'bones': dict(names=merged['names'], parents=merged['parents'], world=world, follow=follow),
            'prims': prims, 'parts': skeletons}
