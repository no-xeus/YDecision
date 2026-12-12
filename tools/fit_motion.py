"""Fits recorded people to the avatar's skeleton and writes assets/motion/moves.bin for the motion search.

    python3 tools/fit_motion.py ~/Projects/mocap

Every clip is also stored mirrored. The frame of reference of a pose is the root: below the pelvis, +Z the way he faces.
"""
import json
import os
import struct
import sys

import numpy as np

from bvh import Bvh, about, between, inv, mul, turn, unit

FPS = 30
AHEAD = (0.2, 0.4, 0.7)       # seconds of the way ahead that are compared
BONES = ["pelvis", "spine_01", "spine_02", "spine_03", "neck_01", "head",
         "clavicle_l", "upperarm_l", "lowerarm_l", "hand_l", "clavicle_r", "upperarm_r", "lowerarm_r", "hand_r",
         "thigh_l", "calf_l", "foot_l", "ball_l", "thigh_r", "calf_r", "foot_r", "ball_r"]
MIRROR = [BONES.index(b[:-2] + {"_l": "_r", "_r": "_l"}[b[-2:]]) if b[-2:] in ("_l", "_r") else i for i, b in enumerate(BONES)]
STYLE = dict(pelvis="Hips", spine_01="Chest", spine_02="Chest2", spine_03="Chest4", neck_01="Neck", head="Head",
             clavicle="Collar", upperarm="Shoulder", lowerarm="Elbow", hand="Wrist",
             thigh="Hip", calf="Knee", foot="Ankle", ball="Toe")
CMU = dict(pelvis="Hips", spine_01="LowerBack", spine_02="Spine", spine_03="Spine1", neck_01="Neck1", head="Head",
           clavicle="Shoulder", upperarm="Arm", lowerarm="ForeArm", hand="Hand",
           thigh="UpLeg", calf="Leg", foot="Foot", ball="ToeBase")
SWING = {"upperarm": "lowerarm", "lowerarm": "hand", "hand": None, "thigh": "calf", "calf": "foot"}  # bone: the next one
WALK, CROUCH = 1, 2

# file: (from, to) in seconds, kind
NEUTRAL = {"FW": (6, 120), "BW": (7, 70), "SW": (6, 80), "FR": (6, 70), "BR": (6, 50), "SR": (6, 50), "TR1": (6, 110), "ID": (11, 25)}
CROUCHED = {"FW": (8, 60), "BW": (8, 40), "SW": (9, 50), "FR": (7, 50), "TR1": (9, 60), "ID": (10, 20)}
CMU_CLIPS = ["02_01", "02_03", "07_01"] + ["09_%02d" % i for i in range(1, 13)] + ["16_%02d" % i for i in (8, *range(11, 59))] \
    + ["35_01"] + ["35_%02d" % i for i in range(17, 27)]


def avatar(path):
    """Rest of each bone in the avatar's own space, out of the glb."""
    raw = open(path, "rb").read()
    size = struct.unpack("<I", raw[12:16])[0]
    nodes = json.loads(raw[20:20 + size])["nodes"]
    rot, pos, up = {}, {}, {}

    def walk(i, q, p, parent):
        n = nodes[i]
        x, y, z, w = n.get("rotation", (0, 0, 0, 1))
        p = p + turn(q, np.array(n.get("translation", (0, 0, 0)), float))
        q = mul(q, np.array([w, x, y, z], float))
        rot[n["name"]], pos[n["name"]], up[n["name"]] = q, p, parent
        for c in n.get("children", ()):
            walk(c, q, p, n["name"])
    below = {c for n in nodes for c in n.get("children", ())}
    for i in range(len(nodes)):
        if i not in below:
            walk(i, np.array([1.0, 0, 0, 0]), np.zeros(3), None)
    return rot, pos, up


class Fit:
    def __init__(self, glb):
        rot, pos, up = avatar(glb)
        self.rest = np.array([rot[b] for b in BONES])
        self.place = np.array([pos[b] for b in BONES])
        self.parents = [BONES.index(up[b]) if up[b] in BONES else -1 for b in BONES]
        self.offsets = np.array([turn(inv(self.rest[p]), self.place[i] - self.place[p]) if p >= 0 else self.place[i]
                                 for i, p in enumerate(self.parents)])
        self.leg = np.linalg.norm(self.place[15] - self.place[14]) + np.linalg.norm(self.place[16] - self.place[15])
        self.tips = {s: pos["middle_01_" + s] for s in "lr"}

    def names(self, table, cmu):
        out = []
        for b in BONES:
            if b in table:
                out.append(table[b])
            else:
                out.append({"l": "Left", "r": "Right"}[b[-1]] + table[b[:-2]])
        return out

    def take(self, clip, table, start=0.0, stop=1e9):
        """World rotations of our bones and the pelvis' place, at FPS."""
        rot, pos = clip.world()
        at = [clip.names.index(n) for n in self.names(table, False)]
        src = np.zeros((len(clip.names), 3))
        for j, p in enumerate(clip.parents):
            src[j] = clip.offsets[j] + (src[p] if p >= 0 else 0)
        leg = np.linalg.norm(clip.offsets[at[15]]) + np.linalg.norm(clip.offsets[at[16]])
        size = self.leg / leg
        turned = np.zeros((len(rot), len(BONES), 4))
        for i, b in enumerate(BONES):
            base, side = (b[:-2], b[-1]) if b[-2:] in ("_l", "_r") else (b, "")
            swing = np.array([1.0, 0, 0, 0])
            if base in SWING:
                if SWING[base]:
                    k = BONES.index(SWING[base] + "_" + side)
                    ours, theirs = self.place[k] - self.place[i], src[at[k]] - src[at[i]]
                else:   # hands go on the way their forearm goes
                    ours, theirs = self.tips[side] - self.place[i], src[at[i]] - src[at[i - 1]]
                swing = between(ours, theirs)
            turned[:, i] = mul(rot[:, at[i]], mul(swing, self.rest[i]))
        # What the markers say about toes is mostly noise: a third of it, on the foot
        none = np.array([1.0, 0, 0, 0])
        for foot in (16, 20):
            stiff = mul(turned[:, foot], mul(inv(self.rest[foot]), self.rest[foot + 1]))
            bent = mul(inv(stiff), turned[:, foot + 1])
            bent = np.where(bent[:, :1] < 0, -bent, bent)
            turned[:, foot + 1] = mul(stiff, unit(none + (bent - none) * 0.3))
        # pelvis: from the middle between the hip joints, which both skeletons have
        hips = (pos[:, at[14]] + pos[:, at[18]]) / 2 * size
        middle = (self.place[14] + self.place[18]) / 2 - self.place[0]
        pelvis = hips - turn(mul(turned[:, 0], inv(self.rest[0])), middle)
        # to our frame rate
        count = len(rot)
        times = np.arange(max(start, 0), min(stop, (count - 1) * clip.dt), 1 / FPS) / clip.dt
        lo = np.minimum(times.astype(int), count - 2)
        part = (times - lo)[:, None]
        a, b = turned[lo], turned[lo + 1]
        b = np.where(np.sum(a * b, -1, keepdims=True) < 0, -b, b)
        return unit(a + (b - a) * part[..., None]), pelvis[lo] * (1 - part) + pelvis[lo + 1] * part

    def forward(self, rot, pelvis):
        pos = np.zeros(rot.shape[:2] + (3,))
        for i, p in enumerate(self.parents):
            pos[:, i] = pelvis if p < 0 else pos[:, p] + turn(rot[:, p], self.offsets[i])
        return pos

    def mirrored(self, rot, pelvis):
        flip = np.array([1.0, 1, -1, -1])
        away = mul(rot, inv(self.rest))[:, MIRROR] * flip
        return mul(away, self.rest), pelvis * np.array([-1.0, 1, 1])


def smooth(x, seconds):
    """Gaussian, with the ends carried on along their own slope."""
    s = seconds * FPS
    n = int(3 * s) + 1
    k = np.exp(-0.5 * (np.arange(-n, n + 1) / s) ** 2)
    k /= k.sum()
    m = max(1, min(3, len(x) - 1))
    first, last = (x[m] - x[0]) / m, (x[-1] - x[-1 - m]) / m
    steps = np.arange(1, n + 1)[:, None]
    full = np.concatenate([x[0] - first * steps[::-1], x, x[-1] + last * steps])
    return np.stack([np.convolve(full[:, i], k, "valid") for i in range(x.shape[1])], 1)


def speed_of(x):
    return np.gradient(x, 1 / FPS, axis=0)


def describe(fit, rot, pelvis):
    """Pose relative to the root, and what the search compares."""
    pos = fit.forward(rot, pelvis)
    # A foot is down when it stands still, next to how fast he goes. The floor runs through those moments: all of
    # this was recorded on flat ground, but the recordings drift by up to a hand.
    count = len(pos)
    going = np.linalg.norm(speed_of(smooth(pelvis, 0.12))[:, [0, 2]], axis=1)
    down = np.zeros((count, 2), bool)
    seen = np.full((count, 2), np.nan)
    for s, (ankle, ball) in enumerate(((16, 17), (20, 21))):
        sole = np.minimum(pos[:, ball, 1], pos[:, ankle, 1] - (fit.place[16, 1] - fit.place[17, 1]))
        still = np.linalg.norm(speed_of(pos[:, ball]), axis=1) < 0.35 + 0.23 * going
        near = np.array([sole[i] - sole[max(0, i - 10):i + 11].min() for i in range(count)]) < 0.07
        down[:, s] = still & near
        seen[:, s] = np.where(down[:, s], sole, np.nan)
    touch = down.any(1)
    if touch.any():
        at = np.flatnonzero(touch)
        ground = np.interp(np.arange(count), at, np.nanmin(seen[at], axis=1))
    else:
        ground = np.full(count, np.percentile(pos[:, [17, 21], 1], 5))
    ground = (smooth(ground[:, None], 0.05) - fit.place[17, 1]) * np.array([0.0, 1, 0])
    pelvis = pelvis - ground
    pos = pos - ground[:, None]
    # Sprinting, a foot is down for two or three pictures only: count the ones beside them.
    wide = down.copy()
    wide[1:] |= down[:-1]
    wide[:-1] |= down[1:]
    down = np.where(going[:, None] > 4.0, wide, down)
    front = turn(mul(rot[:, 0], inv(fit.rest[0])), np.array([0.0, 0, 1]))
    front[:, 1] = 0
    front = unit(smooth(unit(front), 0.2))
    root = smooth(pelvis, 0.12) * np.array([1.0, 0, 1])
    yaw = np.arctan2(front[:, 0], front[:, 2])
    back = about([0, 1, 0], -yaw)
    n = len(rot)

    def local(v, f=slice(None)):
        return turn(back[f], v)
    feats = []
    speed = speed_of(root)
    for t in AHEAD:
        k = int(round(t * FPS))
        j = np.minimum(np.arange(n) + k, n - 1)
        over = (np.arange(n) + k - j)[:, None] / FPS      # past the end he goes straight on
        feats.append(local(root[j] + speed[j] * over - root)[:, [0, 2]])
    for t in AHEAD:
        j = np.minimum(np.arange(n) + int(round(t * FPS)), n - 1)
        feats.append(local(front[j])[:, [0, 2]])
    for b in (16, 20):
        feats.append(local(pos[:, b] - root))
    for b in (16, 20):
        feats.append(local(speed_of(pos[:, b])))
    feats.append(local(speed_of(smooth(pelvis, 0.05))))
    turned = mul(back[:, None], rot)
    joints = np.zeros_like(turned)
    for i, p in enumerate(fit.parents):
        joints[:, i] = turned[:, i] if p < 0 else mul(inv(turned[:, p]), turned[:, i])
    return dict(joints=joints, pelvis=local(pelvis - root), speed=local(speed)[:, [0, 2]],
                spin=np.gradient(np.unwrap(yaw), 1 / FPS), down=down, feats=np.concatenate(feats, 1))


def looped(fit, rot, pelvis, times=6):
    """Steady running out of a short clip: its best whole cycle, over and over."""
    pos = fit.forward(rot, pelvis)
    pose = np.concatenate([(pos - pelvis[:, None]).reshape(len(pos), -1), speed_of((pos - pelvis[:, None]).reshape(len(pos), -1)) * 0.1], 1)
    going = np.linalg.norm(speed_of(smooth(pelvis, 0.1))[:, [0, 2]], axis=1)
    quick = 0.9 * np.percentile(going, 85)
    best = min(((np.linalg.norm(pose[a] - pose[b]), a, b) for a in range(1, len(pos) - 12) for b in range(a + 14, min(a + 28, len(pos) - 1)) if going[a:b].min() > quick), default=None)
    if best is None:
        return None
    err, a, b = best
    n = b - a
    ramp = (np.arange(n) / n)[:, None]
    one_p = pelvis[a:b].copy()
    by = (pelvis[b] - pelvis[a]) * np.array([1.0, 0, 1])
    one_p[:, 1:2] -= ramp * (pelvis[b, 1] - pelvis[a, 1])
    end, first = rot[b], rot[a]
    fix = mul(first, inv(end))
    fix = np.where(fix[:, :1] < 0, -fix, fix)
    none = np.array([1.0, 0, 0, 0])
    one_r = unit(mul(unit(none + (fix - none) * ramp[..., None]), rot[a:b]))
    out_r = np.concatenate([one_r] * times)
    out_p = np.concatenate([one_p + by * i for i in range(times)])
    return out_r, out_p, err, n / FPS, np.linalg.norm(by) / (n / FPS)


def main():
    mocap = os.path.expanduser(sys.argv[1])
    here = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    fit = Fit(os.path.join(here, "assets/avatar/avatar.glb"))
    clips = []

    def add(name, rot, pelvis, kind):
        if len(rot) < 15:
            return
        for side, (r, p) in (("", (rot, pelvis)), ("_m", fit.mirrored(rot, pelvis))):
            clips.append((name + side, kind, describe(fit, r, p)))
    for style, parts, kind in (("Neutral", NEUTRAL, WALK), ("Crouched", CROUCHED, CROUCH)):
        for part, (start, stop) in parts.items():
            clip = Bvh(os.path.join(mocap, "100STYLE/100STYLE", style, "%s_%s.bvh" % (style, part)))
            add("%s_%s" % (style, part), *fit.take(clip, STYLE, start, stop), kind)
    for name in CMU_CLIPS + EXTRA:
        path = os.path.join(mocap, "CMU", name + ".bvh")
        rot, pelvis = fit.take(Bvh(path), CMU, 0.05)
        add(name, rot, pelvis, WALK)
        if name in LOOPS:
            got = looped(fit, rot[LOOPS[name][0]:LOOPS[name][1]], pelvis[LOOPS[name][0]:LOOPS[name][1]])
            if got and got[2] > 0.6:
                print("loop %s: no clean cycle" % name)
            elif got:
                print("loop %s: error %.2f, %.2f s, %.2f m/s" % (name, *got[2:]))
                add(name + "_loop", got[0], got[1], WALK)

    # Standing is for the idle clips: elsewhere people stand waiting for the starting sign.
    for name, kind, d in clips:
        v = np.linalg.norm(d["speed"], axis=1)
        soon = np.array([v[i:i + 10].max() for i in range(len(v))])
        d["kind"] = np.where((soon < 0.25) & ("_ID" not in name), 0, kind).astype(np.int32)

    whole = {k: np.concatenate([c[2][k] for c in clips]) for k in clips[0][2]}
    n = len(whole["spin"])
    lengths = [len(c[2]["spin"]) for c in clips]
    ends = np.repeat(np.cumsum(lengths), lengths).astype(np.int32)
    to = os.path.join(here, "assets/motion")
    os.makedirs(to, exist_ok=True)
    with open(os.path.join(to, "moves.bin"), "wb") as f:
        f.write(struct.pack("<8i", 0x45564F4D, 1, n, len(BONES), whole["feats"].shape[1], FPS, 0, 0))
        f.write(np.array(fit.parents, np.int32).tobytes())
        f.write(fit.offsets.astype(np.float32).tobytes())
        f.write(np.roll(whole["joints"], -1, -1).astype(np.float32).clip(-1, 1).__mul__(32767).astype(np.int16).tobytes())  # x y z w
        f.write(whole["pelvis"].astype(np.float32).tobytes())
        f.write(whole["speed"].astype(np.float32).tobytes())
        f.write(whole["spin"].astype(np.float32).tobytes())
        f.write(whole["down"].astype(np.int32).tobytes())
        f.write(ends.tobytes())
        f.write(whole["kind"].tobytes())
        f.write(whole["feats"].astype(np.float32).tobytes())
    at, rows = 0, []
    for (name, kind, d), length in zip(clips, lengths):
        rows.append({"name": name, "first": at, "frames": length})
        at += length
    json.dump({"bones": BONES, "fps": FPS, "ahead": AHEAD, "clips": rows}, open(os.path.join(to, "moves.json"), "w"), indent=0)
    print("%d clips, %d frames, %.0f s, %.1f MB" % (len(clips), n, n / FPS, os.path.getsize(os.path.join(to, "moves.bin")) / 1e6))
    print("feet down %.0f%% of the time; ankle height standing %.3f" % (100 * whole["down"].mean(), fit.place[16, 1]))


# cuts, stops and sprints; and the steadiest runs, made endless (frames used)
EXTRA = ["102_%02d" % i for i in (1, 2, 3, 4, 8, 16, 17, 33)] \
    + ["139_10", "139_11", "139_12", "139_13", "141_02", "141_03", "141_34", "143_02", "143_03", "143_04", "143_42"] \
    + ["104_%02d" % i for i in (6, 8, 9, 10, 53, 54, 55, 56, 57)]
LOOPS = {"02_03": (0, 99), "16_35": (0, 99), "09_01": (0, 99), "35_26": (0, 99), "16_46": (0, 99), "16_48": (0, 99),
         "141_02": (0, 99), "141_03": (0, 999), "143_02": (0, 999), "143_03": (0, 999), "141_34": (0, 999),
         "143_42": (0, 999), "139_10": (0, 999)}

if __name__ == "__main__":
    main()
