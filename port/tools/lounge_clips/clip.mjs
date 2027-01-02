// Reads one Mesh2Motion clip (a GLB with EXT_meshopt_compression) and gives its skeleton's world rotations and
// positions at any time, in the lounge avatar's space: metres, x to the right, y up, z ahead (glTF's x mirrored).
import fs from 'node:fs';
import path from 'node:path';
import {pathToFileURL} from 'node:url';

export const qmul = (a, b) => [a[3]*b[0]+a[0]*b[3]+a[1]*b[2]-a[2]*b[1], a[3]*b[1]-a[0]*b[2]+a[1]*b[3]+a[2]*b[0],
    a[3]*b[2]+a[0]*b[1]-a[1]*b[0]+a[2]*b[3], a[3]*b[3]-a[0]*b[0]-a[1]*b[1]-a[2]*b[2]];
export const qinv = q => [-q[0], -q[1], -q[2], q[3]];
export const unit = v => { const l = Math.hypot(...v); return v.map(c => c / l); };
export const qrot = (q, v) => qmul(qmul(q, [...v, 0]), qinv(q)).slice(0, 3);
export const qarc = (a, b) => unit([a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0], 1 + a[0]*b[0]+a[1]*b[1]+a[2]*b[2]]);
export const sub = (a, b) => a.map((v, i) => v - b[i]);

export async function load(repo, name) {
    const {MeshoptDecoder} = await import(pathToFileURL(path.join(repo, 'node_modules/three/examples/jsm/libs/meshopt_decoder.module.js')));
    await MeshoptDecoder.ready;
    const file = fs.readFileSync(path.join(repo, 'static/assets/human/animations', name + '.glb'));
    const jsonLength = file.readUInt32LE(12), doc = JSON.parse(file.subarray(20, 20 + jsonLength)), bin = file.subarray(28 + jsonLength);
    const views = new Map();
    const view = i => {
        if (!views.has(i)) {
            const v = doc.bufferViews[i], e = v.extensions?.EXT_meshopt_compression;
            if (!e) views.set(i, {data: bin.subarray(v.byteOffset ?? 0, (v.byteOffset ?? 0) + v.byteLength), stride: v.byteStride});
            else {
                const data = new Uint8Array(e.count * e.byteStride);
                MeshoptDecoder.decodeGltfBuffer(data, e.count, e.byteStride, bin.subarray(e.byteOffset ?? 0, (e.byteOffset ?? 0) + e.byteLength), e.mode, e.filter);
                views.set(i, {data: Buffer.from(data.buffer), stride: e.byteStride});
            }
        }
        return views.get(i);
    };
    const read = i => {
        const a = doc.accessors[i], n = {SCALAR: 1, VEC3: 3, VEC4: 4}[a.type], size = a.componentType === 5126 ? 4 : 2;
        if (a.componentType !== 5126 && !(a.componentType === 5122 && a.normalized)) throw new Error('accessor type ' + a.componentType);
        const v = view(a.bufferView), stride = v.stride ?? n * size, data = Buffer.from(v.data);
        return Array.from({length: a.count}, (_, k) => Array.from({length: n}, (_, c) => {
            const at = (a.byteOffset ?? 0) + k * stride + c * size;
            return size === 4 ? data.readFloatLE(at) : Math.max(data.readInt16LE(at) / 32767, -1);
        }));
    };
    const parent = new Array(doc.nodes.length).fill(-1);
    doc.nodes.forEach((n, i) => (n.children ?? []).forEach(c => { parent[c] = i; }));
    const index = Object.fromEntries(doc.nodes.map((n, i) => [n.name, i]));
    const tracks = doc.nodes.map(() => ({}));
    let seconds = 0;
    for (const c of doc.animations[0].channels) {
        const s = doc.animations[0].samplers[c.sampler], times = read(s.input).map(t => t[0]);
        seconds = Math.max(seconds, times.at(-1));
        tracks[c.target.node][c.target.path] = {times, values: read(s.output), step: s.interpolation === 'STEP'};
    }
    const at = (track, t, rotation) => {
        const {times, values, step} = track;
        let k = times.findLastIndex(x => x <= t + 1e-6);
        if (k < 0) return values[0];
        if (step || k === times.length - 1) return values[k];
        const u = (t - times[k]) / (times[k + 1] - times[k]), a = values[k], b = values[k + 1];
        const sign = rotation && a.reduce((d, v, i) => d + v * b[i], 0) < 0 ? -1 : 1;
        const mixed = a.map((v, i) => v + (b[i] * sign - v) * u);
        return rotation ? unit(mixed) : mixed;
    };
    // t = null: the rest pose
    const pose = t => {
        const world = [];
        const solve = i => {
            if (world[i]) return world[i];
            const n = doc.nodes[i], tr = tracks[i];
            const q = unit(t !== null && tr.rotation ? at(tr.rotation, t, true) : n.rotation ?? [0, 0, 0, 1]);
            const p = t !== null && tr.translation ? at(tr.translation, t) : n.translation ?? [0, 0, 0];
            if (parent[i] < 0) return world[i] = {q, p};
            const up = solve(parent[i]);
            return world[i] = {q: unit(qmul(up.q, q)), p: qrot(up.q, p).map((v, k) => v + up.p[k])};
        };
        return Object.fromEntries(Object.entries(index).map(([name, i]) => {
            const {q, p} = solve(i);
            return [name, {q: [q[0], -q[1], -q[2], q[3]], p: [-p[0], p[1], p[2]]}];   // mirrored in x
        }));
    };
    return {name, seconds, rest: pose(null), pose};
}
