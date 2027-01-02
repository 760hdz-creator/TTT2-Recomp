// Bakes motion clips of Mesh2Motion (github.com/Mesh2Motion/mesh2motion-app, animations CC0) into lounge_clips.h:
// the angles of the avatar's joints over a step cycle or a loop, and how a foot moves through its step. The numbers
// are turns away from a T pose, so they fit every fighter; no bone length of the clips' own figure is kept.
//
// node port/tools/lounge_clips/bake_clips.mjs <Mesh2Motion folder, with node_modules>
import fs from 'node:fs';
import {fileURLToPath} from 'node:url';
import {load, qmul, qinv, qrot, qarc, unit, sub} from './clip.mjs';

// raise: added to the hips' height (the clips' figure walks with bent knees). upright: degrees taken out of the chest's
// lean; the arms and the head keep their directions. look: degrees the head (the neck half of it) is lifted.
// duty: the part of the clip's cycle that is read as the foot on the floor; GaitOf() must have about the same.
// apart: the feet's distance, against the fighter's own hips.
const Steps = {
    kWalk: {clip: 'walk-relaxed', duty: .58, raise: .016, upright: 0, look: 0, apart: .8},
    kWalkFemale: {clip: 'walk-female', duty: .58, raise: -.012, upright: 0, look: 0, apart: .5},
    kRun: {clip: 'sprint', duty: .2, raise: 0, upright: 30, look: 28, apart: .8},
    kRunFemale: {clip: 'run-female', duty: .21, raise: 0, upright: 6, look: 14, apart: .55},
};
// facing: how much of the hips' turn to one side is taken out of the whole body; the head's own turn is taken out
// with any. rise: added to the hips.
const Loops = {
    kIdle: {clip: 'idle-a', upright: 9, facing: .6, rise: -.036},
    kIdleFemale: {clip: 'idle-subtle', upright: 5, facing: .6, rise: -.024},
    kSit: {clip: 'sitting-idle', upright: 10, facing: 1, rise: 0},
};

// The emotes that play a clip, by lounge_anim.h's Emote names; the others keep their formulas there. The legs and the
// hips keep the stance; the clip gives the body above them. arms: 1 the right one, 2 the left, 3 both (the other keeps
// the stance's: the greeting's left hand is on the hip). loop: the clip repeats `loop` times; 0: it plays once.
// curl: degrees the fingers curl (-1: as they are).
const Emotes = {
    Wave: {clip: 'greeting', arms: 1, loop: 0, upright: 0, curl: 8},
    Bow: {clip: 'bow', arms: 3, loop: 0, upright: 0, curl: -1},
    Cheer: {clip: 'cheer-two-arms', arms: 3, loop: 2, upright: 0, curl: 70},
    Clap: {clip: 'clapping', arms: 3, loop: 3, upright: 0, curl: 6},
    Dance: {clip: 'dance-arm-pump', arms: 3, loop: 6, upright: 0, curl: 60},
    Salute: {clip: 'salute', arms: 1, loop: 0, upright: 0, curl: 4},
    Flex: {clip: 'victory-fist-pump', arms: 3, loop: 0, upright: 0, curl: 85},
    Nod: {clip: 'head-nod', arms: 0, loop: 2, upright: 0, curl: -1},
    ShakeHead: {clip: 'reject', arms: 3, loop: 0, upright: 0, curl: 6},
};
const EmoteFps = 12;

const [repo] = process.argv.slice(2);
if (!repo) { console.error('usage: bake_clips.mjs <Mesh2Motion folder>'); process.exit(2); }
const Fps = 24, Frames = 32, Foot = 16, Upper = 14;
// lounge_anim.h's joints: [clip joint, parent in this list]; null: does not turn. Limbs also name the joint at their
// far end and where it lies in a T pose, so that a rest pose that is not quite a T pose is taken out.
const right = [1, 0, 0], left = [-1, 0, 0], low = [0, -1, 0];
const Joints = [[null, -1], ['spine_02', 0], ['spine_03', 1], ['pelvis', 0], ['neck_01', 2], ['head', 4],
    ['clavicle_r', 2], ['upperarm_r', 6, 'lowerarm_r', right], ['lowerarm_r', 7, 'hand_r', right], ['hand_r', 8, 'middle_01_r', right],
    ['clavicle_l', 2], ['upperarm_l', 10, 'lowerarm_l', left], ['lowerarm_l', 11, 'hand_l', left], ['hand_l', 12, 'middle_01_l', left],
    ['thigh_r', 3, 'calf_r', low], ['calf_r', 14, 'foot_r', low], ['foot_r', 15], [null, -1],
    ['thigh_l', 3, 'calf_l', low], ['calf_l', 18, 'foot_l', low], ['foot_l', 19], [null, -1]];
const Degrees = 180 / Math.PI;

const euler = q => {                                          // as lounge_anim.h EulerOf: Rx * Ry * Rz, degrees
    const [x, y, z] = [[1, 0, 0], [0, 1, 0], [0, 0, 1]].map(v => qrot(q, v));    // the matrix's columns
    return [Math.atan2(-z[1], z[2]) * Degrees, Math.asin(Math.max(-1, Math.min(1, z[0]))) * Degrees, Math.atan2(-y[0], x[0]) * Degrees];
};
const aboutY = degrees => [0, Math.sin(degrees / 2 / Degrees), 0, Math.cos(degrees / 2 / Degrees)];
const aboutX = degrees => [Math.sin(degrees / 2 / Degrees), 0, 0, Math.cos(degrees / 2 / Degrees)];
const fix = (v, n) => { const s = v.toFixed(n); return Number(s) === 0 ? '0' : s.replace(/^(-?)0\./, '$1.') + (s.includes('.') ? 'f' : ''); };
const list = (v, n) => '{' + v.map(x => fix(x, n)).join(', ') + '}';
const rows = angles => angles.map(a => '        {' + a.map(v => list(v, 1)).join(', ') + '},').join('\n');

async function open(name) {
    const clip = await load(repo, name), {rest} = clip;
    // the last key is one frame short of the first one again: the gap is filled with a straight line
    const period = clip.seconds + 1 / Fps;
    const mix = (a, b, u) => a.map((v, i) => v + (b[i] - v) * u);
    const at = phase => {
        const t = (phase - Math.floor(phase)) * period;
        if (t <= clip.seconds) return clip.pose(t);
        const a = clip.pose(clip.seconds), b = clip.pose(0), u = (t - clip.seconds) * Fps;
        return Object.fromEntries(Object.keys(a).map(j => {
            const sign = a[j].q.reduce((d, v, i) => d + v * b[j].q[i], 0) < 0 ? -1 : 1;
            return [j, {q: unit(mix(a[j].q, b[j].q.map(v => v * sign), u)), p: mix(a[j].p, b[j].p, u)}];
        }));
    };
    const turn = (pose, j) => qmul(pose[j].q, qinv(rest[j].q));   // a joint's turn away from the rest pose
    // `count` joints at Frames moments from `start`, and the hips to the right and up
    const sample = (start, count, upright, facing = 0, lift = 0, phases = null) => {
        const angles = [], hips = [];
        const hipsAhead = qrot(turn(at(start), 'pelvis'), [0, 0, 1]), back = aboutY(-facing * Math.atan2(hipsAhead[0], hipsAhead[2]) * Degrees);
        const gaze = qrot(turn(at(start), 'head'), [0, 0, 1]), look = aboutY(facing ? -Math.atan2(gaze[0], gaze[2]) * Degrees : 0);
        for (const phase of phases ?? Array.from({length: Frames}, (_, f) => start + f / Frames)) {
            const p = at(phase);
            const world = Joints.map(([j, , far, along]) => {
                if (!j) return [0, 0, 0, 1];
                const q = qmul(j === 'head' ? look : back, turn(p, j));
                if (j === 'spine_02' || j === 'spine_03') return qmul(aboutX(j === 'spine_02' ? -upright / 2 : -upright), q);
                if (j === 'head' || j === 'neck_01') return qmul(aboutX(j === 'head' ? -lift : -lift / 2), q);
                return far ? qmul(q, qarc(along, unit(sub(rest[far].p, rest[j].p)))) : q;
            });
            angles.push(Joints.slice(0, count).map(([j, up], i) => {
                // a foot only says which way it points: lounge_anim.h puts it flat on the floor
                if (j?.startsWith('foot')) { const a = qrot(world[i], [0, 0, 1]); return [0, Math.atan2(a[0], a[2]) * Degrees, 0]; }
                return euler(up < 0 ? world[i] : qmul(qinv(world[up]), world[i]));
            }));
            hips.push([0, 1].map(k => (p.pelvis.p[k] - rest.pelvis.p[k]) / rest.thigh_r.p[1]));
        }
        return {angles, hips};
    };
    // no angle may jump from one frame to the next: the game goes the straight way between them
    const smooth = angles => angles.forEach((frame, f) => frame.forEach((a, j) => a.forEach((v, k) => {
        const jump = Math.abs(angles[(f + 1) % Frames][j][k] - v);
        if (jump > 40) throw new Error(`${name}: joint ${Joints[j][0]} axis ${k} jumps ${jump.toFixed(0)} degrees at frame ${f}`);
    })));
    return {rest, period, at, turn, sample, smooth};
}

async function step(id, {clip: name, duty, raise, upright, look, apart}) {
    const {rest, period, at, turn, sample, smooth} = await open(name);
    // the right foot: how high its sole is (the lower of heel and ball), how it is pitched, where it is
    const heelRest = [rest.foot_r.p[0], 0, rest.foot_r.p[2] - .05];
    const foot = phase => {
        const p = at(phase), q = turn(p, 'foot_r'), ahead = qrot(q, [0, 0, 1]), up = qrot(q, [0, 1, 0]);
        const heel = qrot(q, sub(heelRest, rest.foot_r.p)).map((v, i) => v + p.foot_r.p[i]);
        return {z: p.ball_r.p[2], low: Math.min(heel[1], p.ball_r.p[1] - rest.ball_r.p[1]), pitch: Math.atan2(-ahead[1], up[1]) * Degrees};
    };
    // it is on the floor while its ball goes back at the pace of the floor and is low
    const N = 480, track = Array.from({length: N}, (_, i) => foot(i / N));
    const floor = Math.min(...track.map(f => f.low)), peak = Math.max(...track.map(f => f.low)) - floor;
    const speed = track.map((f, i) => (track[(i + N - 1) % N].z - track[(i + 1) % N].z) * N / 2);
    const back = speed.filter((v, i) => v > 0 && track[i].low < floor + peak * .35).sort((a, b) => a - b), pace = back[back.length >> 1];
    const down = speed.map((v, i) => v > pace * .6 && track[i].low < floor + peak * .35);
    let best = [0, 0];
    for (let i = 0; i < N; ++i) if (down[i] && !down[(i + N - 1) % N]) {
        let n = 0; while (n < N && down[(i + n) % N]) ++n;
        if (n > best[1]) best = [i, n];
    }
    const start = best[0] / N;
    const {angles, hips} = sample(start, Upper, upright, 0, look);
    smooth(angles);
    // Both sides alike: each side becomes the mean of itself and the other one half a cycle on, mirrored. A clip that
    // is a little different left and right reads as a limp when it repeats.
    const other = j => j >= 10 ? j - 4 : j >= 6 ? j + 4 : j, half = f => (f + Frames / 2) % Frames;
    const even = angles.map((frame, f) => frame.map((a, j) => a.map((v, k) => (v + angles[half(f)][other(j)][k] * (k ? -1 : 1)) / 2)));
    const evenHips = hips.map((h, f) => [(h[0] - hips[half(f)][0]) / 2, (h[1] + hips[half(f)][1]) / 2 + raise]);

    const stance = Array.from({length: Foot + 1}, (_, i) => foot(start + duty * i / Foot).pitch);
    const swing = Array.from({length: Foot + 1}, (_, i) => foot(start + duty + (1 - duty) * i / Foot));
    const from = swing[0].z, to = swing[Foot].z;
    const ends = i => Math.min(1, i / 3, (Foot - i) / 3);         // the lift starts and ends on the floor
    console.log(`${id} ${name}: ${period.toFixed(3)} s, lands at ${start.toFixed(3)}, on the floor ${(best[1] / N).toFixed(3)}, pace ${(pace / period).toFixed(2)} m/s, lift ${peak.toFixed(3)} m, pitch ${Math.min(...stance).toFixed(0)}..${Math.max(...stance, ...swing.map(s => s.pitch)).toFixed(0)}, hips ${Math.min(...evenHips.map(h => h[1])).toFixed(3)}..${Math.max(...evenHips.map(h => h[1])).toFixed(3)}, sway ${Math.max(...evenHips.map(h => h[0])).toFixed(3)}`);
    return `inline constexpr StepClip ${id} = {   // "${name}"
    {
${rows(even)}
    },
    {${evenHips.map(h => list(h, 4)).join(', ')}},
    ${list(stance, 1)},
    ${list(swing.map(s => s.pitch), 1)},
    ${list(swing.map((s, i) => i === 0 ? 0 : i === Foot ? 1 : Math.min(1.1, Math.max(-.15, (s.z - from) / (to - from)))), 3)},
    ${list(swing.map((s, i) => Math.min(1, Math.max(0, s.low - floor) / peak * ends(i))), 3)},
    ${fix(apart, 2)},
};
`;
}

async function loop(id, {clip: name, upright, facing, rise}) {
    const {period, sample, smooth} = await open(name);
    const {angles, hips} = sample(0, Joints.length, upright, facing);
    smooth(angles);
    const mean = k => hips.reduce((s, h) => s + h[k], 0) / Frames;
    console.log(`${id} ${name}: ${period.toFixed(3)} s, hips ${mean(0).toFixed(3)} ${mean(1).toFixed(3)}`);
    return `inline constexpr LoopClip ${id} = {   // "${name}"
    ${fix(period, 3)}, ${fix(mean(0), 4)}, ${fix(mean(1) + rise, 4)},
    {
${rows(angles)}
    },
};
`;
}

// An emote: the joints above the legs at EmoteFps, from the clip's start to its end (a loop's last frame is its first
// again); the hips against where they are at the start.
async function emote(id, {clip: name, arms, loop: times, upright, curl}) {
    const {period, sample} = await open(name);
    const seconds = times ? period : period - 1 / Fps, count = Math.round(seconds * EmoteFps) + 1;
    const phases = Array.from({length: count}, (_, f) => f / (count - 1) * seconds / period);
    const {angles, hips} = sample(0, Upper, upright, 1, 0, phases);
    const moved = hips.map(h => [h[0] - hips[0][0], h[1] - hips[0][1]]);
    console.log(`${id} ${name}: ${seconds.toFixed(3)} s, ${count} frames, plays ${(seconds * (times || 1)).toFixed(1)} s`);
    return `inline constexpr float k${id}Angles[${count}][UpperJoints][3] = {   // "${name}"
${rows(angles).replace(/^    /gm, '')}
};
inline constexpr float k${id}Hips[${count}][2] = {${moved.map(h => list(h, 4)).join(', ')}};
inline constexpr EmoteClip k${id} = {${fix(seconds, 3)}, ${count}, ${times}, ${arms}, ${fix(curl, 0)}, k${id}Angles, k${id}Hips};
`;
}

let text = `// Generated by port/tools/lounge_clips/bake_clips.mjs: do not edit.
// The avatars' motions, from Mesh2Motion (github.com/Mesh2Motion/mesh2motion-app); its animations are CC0.
#pragma once
namespace lounge_clips {
constexpr int Frames = ${Frames}, UpperJoints = ${Upper}, AllJoints = ${Joints.length}, FootSteps = ${Foot};
// One step cycle; the right foot lands at frame 0.
struct StepClip {
    float angles[Frames][UpperJoints][3];   // degrees as lounge_anim::Angles, for the joints HARA .. TE_L
    float hips[Frames][2];                  // to the right and up, as fractions of the hip height
    float stancePitch[FootSteps + 1];       // a foot's pitch (+ heel up) from landing to leaving the floor
    float swingPitch[FootSteps + 1];        // and from there to landing again
    float swingAhead[FootSteps + 1];        // 0..1: how far the swinging foot has come (it goes a little past both ends)
    float swingLift[FootSteps + 1];         // 0..1: its height over the floor
    float apart;                            // the feet's distance from the middle, against the bind pose
};
// A pose that breathes, repeated every \`seconds\`. A foot's only angle is the way it points (about Y).
struct LoopClip {
    float seconds, hipX, rise;              // the hips, as fractions of the hip height
    float angles[Frames][AllJoints][3];
};
// An emote played once or \`loops\` times over: \`frames\` poses of the joints HARA .. TE_L from its start to its end, and
// the hips against the start (to the right and up, fractions of the hip height). arms: 1 the right arm is the clip's,
// 2 the left one. curl: the fingers' (-1: left alone).
struct EmoteClip {
    float seconds; int frames, loops, arms; float curl;
    const float (*angles)[UpperJoints][3];
    const float (*hips)[2];
    constexpr float Plays() const { return seconds * (loops ? loops : 1); }
};
`;
for (const [id, s] of Object.entries(Steps)) text += await step(id, s);
for (const [id, s] of Object.entries(Loops)) text += await loop(id, s);
for (const [id, s] of Object.entries(Emotes)) text += await emote(id, s);
fs.writeFileSync(fileURLToPath(new URL('../../src/runtime/kernel/lounge_clips.h', import.meta.url)), text + '} // namespace lounge_clips\n');
