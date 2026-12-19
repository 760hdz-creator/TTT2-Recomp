"""Validate the exported lounge GLB without Blender: markers, scale, winding, normals, tangents, collision, reachability.

python tools/lounge_blender/validate_lounge.py <file.glb>
Exit code 0 only when every check passes.
"""
import json
import math
import struct
import sys
from collections import deque
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import layout as L

S = np.diag([1.0, 1.0, -1.0, 1.0])          # glTF (right-handed, -Z forward) <-> game (left-handed, +Z forward)
COMPONENT = {5120: "i1", 5121: "u1", 5122: "<i2", 5123: "<u2", 5125: "<u4", 5126: "<f4"}
WIDTH = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}


class Glb:
    def __init__(self, path):
        data = Path(path).read_bytes()
        magic, version, length = struct.unpack_from("<4sII", data, 0)
        assert magic == b"glTF" and version == 2 and length == len(data), "not a GLB 2 file"
        offset, self.json, self.bin = 12, None, b""
        while offset < length:
            size, kind = struct.unpack_from("<I4s", data, offset)
            chunk = data[offset + 8:offset + 8 + size]
            if kind == b"JSON":
                self.json = json.loads(chunk)
            elif kind == b"BIN\0":
                self.bin = chunk
            offset += 8 + size
        self.world = {}
        for scene in self.json["scenes"]:
            for root in scene["nodes"]:
                self._walk(root, np.eye(4))

    def _walk(self, index, parent):
        node = self.json["nodes"][index]
        if "matrix" in node:
            local = np.array(node["matrix"], dtype=float).reshape(4, 4).T
        else:
            t, r, s = node.get("translation", [0, 0, 0]), node.get("rotation", [0, 0, 0, 1]), node.get("scale", [1, 1, 1])
            x, y, z, w = r
            rot = np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                            [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                            [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])
            local = np.eye(4)
            local[:3, :3] = rot * np.array(s)
            local[:3, 3] = t
        world = parent @ local
        self.world[index] = world
        for child in node.get("children", []):
            self._walk(child, world)

    def accessor(self, index):
        a = self.json["accessors"][index]
        view = self.json["bufferViews"][a["bufferView"]]
        dtype, width = np.dtype(COMPONENT[a["componentType"]]), WIDTH[a["type"]]
        start = view.get("byteOffset", 0) + a.get("byteOffset", 0)
        stride = view.get("byteStride", 0)
        if stride and stride != dtype.itemsize * width:
            raw = np.frombuffer(self.bin, dtype=np.uint8, count=stride * (a["count"] - 1) + dtype.itemsize * width, offset=start)
            rows = np.lib.stride_tricks.as_strided(raw, (a["count"], dtype.itemsize * width), (stride, 1))
            return np.frombuffer(rows.tobytes(), dtype=dtype).reshape(a["count"], width)
        return np.frombuffer(self.bin, dtype=dtype, count=a["count"] * width, offset=start).reshape(a["count"], width)


def game(matrix):
    return S @ matrix @ S


class Level:
    """The walk rules of lounge_level.h, in Python."""
    radius, height, step_up = 0.35, 1.7, 0.5

    def __init__(self):
        self.walk, self.blockers = [], []

    def add(self, name, m):
        axes = [m[:3, i] for i in range(3)]
        half = [float(np.linalg.norm(a)) for a in axes]
        ax, ay, az = (a / h for a, h in zip(axes, half))
        if name.startswith("WALK_"):
            self.walk.append((m[:3, 3], half, ax, ay, az, name))
        else:
            self.blockers.append((m[:3, 3], half, math.atan2(az[0], az[2]), name))

    def ground(self, x, z, feet):
        best = None
        for center, half, ax, ay, az, _ in self.walk:
            if ay[1] < 0.3:
                continue
            top = center + ay * half[1]
            y = top[1] - (ay[0] * (x - top[0]) + ay[2] * (z - top[2])) / ay[1]
            d = np.array([x, y, z]) - center
            if abs(d @ ax) > half[0] or abs(d @ az) > half[2] or y > feet + self.step_up:
                continue
            if best is None or y > best:
                best = y
        return best

    def blocked(self, x, y, z):
        for center, half, yaw, _ in self.blockers:
            if y + self.step_up >= center[1] + half[1] or y + self.height <= center[1] - half[1]:
                continue
            s, c = math.sin(yaw), math.cos(yaw)
            dx, dz = x - center[0], z - center[2]
            ox = max(abs(dx * c - dz * s) - half[0], 0.0)
            oz = max(abs(dx * s + dz * c) - half[2], 0.0)
            if ox * ox + oz * oz < self.radius ** 2:
                return True
        return False

    def flood(self, start, cell=0.25):
        """Every grid cell a player can walk to from start: {(ix, iz): height}."""
        seen = {(round(start[0] / cell), round(start[2] / cell)): start[1]}
        queue = deque(seen)
        while queue:
            ix, iz = queue.popleft()
            y = seen[(ix, iz)]
            for dx, dz in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                key = (ix + dx, iz + dz)
                if key in seen:
                    continue
                # the game moves in pieces of at most 0.15 m: take the same two half steps
                mx, mz = (ix + dx / 2) * cell, (iz + dz / 2) * cell
                mid = self.ground(mx, mz, y)
                if mid is None or self.blocked(mx, mid, mz):
                    continue
                g = self.ground(key[0] * cell, key[1] * cell, mid)
                if g is None or self.blocked(key[0] * cell, g, key[1] * cell):
                    continue
                seen[key] = g
                queue.append(key)
        return seen


def main():
    path = sys.argv[1]
    glb = Glb(path)
    nodes = glb.json["nodes"]
    failures, checks = [], 0

    def check(ok, text):
        nonlocal checks
        checks += 1
        if not ok:
            failures.append(text)

    def near(a, b, tolerance=2e-3):
        return all(abs(float(x) - float(y)) <= tolerance for x, y in zip(a, b))

    markers = {}
    for index, node in enumerate(nodes):
        name = node.get("name", "")
        if "mesh" not in node and name.split("_")[0] in ("SPAWN", "CAB", "SEAT", "BENCH", "SCREEN", "CAM", "FX", "COL", "WALK", "LIGHT", "SUN", "LABEL", "MOB"):
            check(name not in markers, "duplicate marker " + name)
            markers[name] = game(glb.world[index])

    def count(prefix):
        return sum(1 for name in markers if name.startswith(prefix))

    for prefix, wanted in (("CAB_", 20), ("SEAT_", 40), ("BENCH_", L.BENCHES), ("SPAWN_", 1), ("SCREEN_", 1)):
        check(count(prefix) == wanted, "%s markers: %d, wanted exactly %d" % (prefix, count(prefix), wanted))
    for name in L.CAMERAS:
        check("CAM_" + name in markers, "missing CAM_" + name)

    def pose(name):
        m = markers[name]
        forward = m[:3, 2] / np.linalg.norm(m[:3, 2])
        return m[:3, 3], forward

    def expect(name, x, y, z, yaw):
        if name not in markers:
            check(False, "missing " + name)
            return
        position, forward = pose(name)
        check(near(position, (x, y, z)), "%s position %s, wanted %s" % (name, np.round(position, 3), (x, y, z)))
        check(near(forward, (math.sin(yaw), 0, math.cos(yaw))), "%s forward %s, wanted yaw %.3f" % (name, np.round(forward, 3), yaw))

    for i in range(20):
        expect("CAB_%02d" % (i + 1), *L.cabinet(i))
        for slot in range(2):
            expect("SEAT_%02d_%s" % (i + 1, "AB"[slot]), *L.seat(i, slot))
    for i in range(L.BENCHES):
        expect("BENCH_%d" % (i + 1), *L.bench(i))
    expect("SPAWN_main", *L.SPAWN, 0.0)
    expect("SCREEN_featured", *L.SCREEN, math.pi)
    # orientation by meaning, independent of the layout table
    if all(n in markers for n in ("CAB_01", "SEAT_01_A", "SEAT_01_B", "SPAWN_main", "SCREEN_featured")):
        for i in range(20):
            cab, forward = pose("CAB_%02d" % (i + 1))
            a, fa = pose("SEAT_%02d_A" % (i + 1))
            b, fb = pose("SEAT_%02d_B" % (i + 1))
            check(((a + b) / 2 - cab) @ forward > 0.5, "CAB_%02d does not face its seats" % (i + 1))
            check((cab - a) @ fa > 0.5 and (cab - b) @ fb > 0.5, "seats of cabinet %02d do not face it" % (i + 1))
            check(a[0] < b[0], "seat A of cabinet %02d must be the one at lower x" % (i + 1))
            if i % 5:
                prev, _ = pose("CAB_%02d" % i)
                check(abs(np.linalg.norm(cab - prev) - L.CABINET_PITCH) < 1e-3, "cabinet pitch at %02d is not 3 m" % (i + 1))
        for i in range(0, L.BENCHES, 2):                 # a garden bench's two seats: side by side, facing the same way
            a, fa = pose("BENCH_%d" % (i + 1))
            b, fb = pose("BENCH_%d" % (i + 2))
            check(fa @ fb > 0.99 and abs((b - a) @ fa) < 1e-3 and abs(np.linalg.norm(b - a) - 2 * L.BENCH_SIDE) < 1e-3,
                  "BENCH_%d and BENCH_%d are not side by side on one bench" % (i + 1, i + 2))
        spawn, spawn_forward = pose("SPAWN_main")
        screen, screen_forward = pose("SCREEN_featured")
        check(spawn_forward[2] > 0.99, "spawn does not face +Z")
        check((spawn - screen) @ screen_forward > 10, "the featured screen does not face the spawn")
        check(abs(markers["SPAWN_main"][1, 1] - 1) < 1e-4, "spawn marker is not upright")

    # meshes: scale, winding, normals, tangents
    low, high = np.full(3, np.inf), np.full(3, -np.inf)
    triangles = vertices = draws = 0
    instances = {}
    for index, node in enumerate(nodes):
        if "mesh" not in node:
            continue
        world = glb.world[index]
        check(np.linalg.det(world[:3, :3]) > 0, "%s has a mirrored transform" % node["name"])
        instances[node["mesh"]] = instances.get(node["mesh"], 0) + 1
        normal_matrix = np.linalg.inv(world[:3, :3]).T
        for prim in glb.json["meshes"][node["mesh"]]["primitives"]:
            attrs = prim["attributes"]
            check(prim.get("mode", 4) == 4 and "indices" in prim and "NORMAL" in attrs, "%s: indexed triangles with normals wanted" % node["name"])
            if "NORMAL" not in attrs or "indices" not in prim:
                continue
            position = glb.accessor(attrs["POSITION"]).astype(float) @ world[:3, :3].T + world[:3, 3]
            raw_normal = glb.accessor(attrs["NORMAL"]).astype(float)
            check(np.allclose(np.linalg.norm(raw_normal, axis=1), 1, atol=1e-3), "%s: normals are not unit length" % node["name"])
            normal = raw_normal @ normal_matrix.T
            tri = glb.accessor(prim["indices"]).astype(np.int64).reshape(-1, 3)
            a, b, c = position[tri[:, 0]], position[tri[:, 1]], position[tri[:, 2]]
            face = np.cross(b - a, c - a)
            area = np.linalg.norm(face, axis=1)
            agree = np.einsum("ij,ij->i", face, normal[tri[:, 0]] + normal[tri[:, 1]] + normal[tri[:, 2]])
            check(bool(np.all(agree[area > 1e-9] > 0)), "%s: %d triangles wound against their normals" % (node["name"], int(np.sum(agree[area > 1e-9] <= 0))))
            # the same triangles as the game loads them: z mirrored, winding reversed, front = clockwise (left-handed cross)
            gp, gn = position * [1, 1, -1], normal * [1, 1, -1]
            ga, gb, gc = gp[tri[:, 0]], gp[tri[:, 2]], gp[tri[:, 1]]
            game_agree = np.einsum("ij,ij->i", np.cross(gb - ga, gc - ga), gn[tri[:, 0]] + gn[tri[:, 1]] + gn[tri[:, 2]])
            check(bool(np.all(game_agree[area > 1e-9] > 0)), "%s: game-space winding disagrees with the normals" % node["name"])
            if "TEXCOORD_0" in attrs:
                check("TANGENT" in attrs, "%s: textured mesh without tangents" % node["name"])
            if "TANGENT" in attrs:
                tangent = glb.accessor(attrs["TANGENT"]).astype(float)
                check(np.allclose(np.linalg.norm(tangent[:, :3], axis=1), 1, atol=1e-3), "%s: tangents are not unit length" % node["name"])
                check(bool(np.all(np.abs(np.abs(tangent[:, 3]) - 1) < 1e-6)), "%s: tangent handedness is not +-1" % node["name"])
                check(bool(np.all(np.abs(np.einsum("ij,ij->i", tangent[:, :3], raw_normal)) < 0.02)), "%s: tangents are not perpendicular to normals" % node["name"])
            gpos = position * [1, 1, -1]
            low, high = np.minimum(low, gpos.min(axis=0)), np.maximum(high, gpos.max(axis=0))
            triangles += len(tri)
            vertices += len(position)
            if node.get("name") == "cab01.body":
                size = gpos.max(axis=0) - gpos.min(axis=0)
                check(near(size, (1.2, 1.9, 0.9), 1e-3), "cab01.body is %s m, wanted 1.2 x 1.9 x 0.9" % np.round(size, 3))
    draws = sum(len(glb.json["meshes"][m]["primitives"]) for m in instances)
    check(low[0] > -34.5 and high[0] < 34.5 and low[2] > -25.5 and high[2] < 26.5 and low[1] > -2.5 and high[1] < 20,
          "world bounds %s .. %s are outside the courtyard" % (np.round(low, 2), np.round(high, 2)))
    check(triangles < 1_500_000 and draws < 300, "over budget: %d triangles, %d instanced draws" % (triangles, draws))
    parts = [n["name"] for n in nodes if "mesh" in n and n.get("name", "").startswith("cab")]
    # generate_cabinets.py: 36 parts of the case and 16 of each of the two sets of controls, on 36 meshes
    check(len(parts) == 1360 and len({n["mesh"] for n in nodes if n.get("name", "").startswith("cab") and "mesh" in n}) == 36,
          "cabinets must be 20 x 68 parts sharing 36 meshes (linked duplicates)")

    # collision and reachability
    level = Level()
    for name, m in markers.items():
        if name.startswith(("WALK_", "COL_")):
            check(np.linalg.det(m[:3, :3]) > 0 and min(np.linalg.norm(m[:3, i]) for i in range(3)) > 1e-3, name + " has a bad scale")
            level.add(name, m)
    check(len(level.walk) > 0 and len(level.blockers) > 0, "no WALK_ or COL_ volumes")
    reached = {}
    if "SPAWN_main" in markers and level.walk:
        spawn = markers["SPAWN_main"][:3, 3]
        g = level.ground(spawn[0], spawn[2], spawn[1])
        check(g is not None and abs(g - spawn[1]) < 1e-3 and not level.blocked(spawn[0], g, spawn[2]), "spawn is not on open floor")
        if g is not None:
            reached = level.flood((spawn[0], g, spawn[2]))

        def reachable(x, z, radius, text, y=None):
            cell = 0.25
            hit = any((x - ix * cell) ** 2 + (z - iz * cell) ** 2 <= radius ** 2 and (y is None or abs(h - y) < 0.05)
                      for (ix, iz), h in reached.items() if abs(ix * cell - x) <= radius and abs(iz * cell - z) <= radius)
            check(hit, text + " cannot be reached on foot from the spawn")

        for i in range(20):
            x, y, z, yaw = L.cabinet(i)
            reachable(x, z, 2.5, "cabinet %02d" % (i + 1))
            for slot in range(2):
                sx, sy, sz, syaw = L.seat(i, slot)
                ux, uz = sx + math.sin(yaw) * 0.8, sz + math.cos(yaw) * 0.8
                g = level.ground(ux, uz, sy + 0.5)
                check(g is not None and not level.blocked(ux, g, uz), "standing up from seat %02d%s lands in a blocker" % (i + 1, "AB"[slot]))
        for i in range(L.BENCHES):
            x, y, z, yaw = L.bench(i)
            reachable(x, z, 1.5, "bench %d" % (i + 1))
            ux, uz = x + math.sin(yaw) * 1.1, z + math.cos(yaw) * 1.1
            g = level.ground(ux, uz, y + 0.5)
            check(g is not None and not level.blocked(ux, g, uz), "standing up from bench %d lands in a blocker" % (i + 1))
        reachable(0, 14.5, 0.5, "the watch terrace", L.STAGE_Y)
        reachable(0, (L.STAIR_Z1 + L.LANDING_Z) / 2, 0.5, "the stair landing", -L.STAIR_DROP)
        reachable(0, 0, 0.5, "the medallion", 0)
        outside = [k for k in reached if abs(k[0] * 0.25) > L.WALL_X or k[1] * 0.25 > L.WALL_NORTH or k[1] * 0.25 < L.LANDING_Z]
        check(not outside, "%d reachable cells lie outside the walls" % len(outside))
        heights = np.array(list(reached.values()))
        check(heights.min() > -L.STAIR_DROP - 0.11 and heights.max() < L.STAGE_Y + 0.01, "walkable heights %.2f .. %.2f are out of range" % (heights.min(), heights.max()))

    print("%s: %d mesh nodes, %d meshes, %d instanced draws, %d triangles, %d vertices, %d materials, %d images" % (
        Path(path).name, sum(1 for n in nodes if "mesh" in n), len(glb.json["meshes"]), draws, triangles, vertices,
        len(glb.json.get("materials", [])), len(glb.json.get("images", []))))
    print("bounds x %.1f..%.1f  y %.1f..%.1f  z %.1f..%.1f; %d walk surfaces, %d blockers, %.0f m2 walkable" % (
        low[0], high[0], low[1], high[1], low[2], high[2], len(level.walk), len(level.blockers), len(reached) * 0.0625))
    for text in failures:
        print("FAIL " + text)
    if failures:
        raise SystemExit("%d of %d lounge checks failed" % (len(failures), checks))
    print("PASS %d lounge level checks" % checks)


if __name__ == "__main__":
    main()
