"""Reads a BVH file. Rotations come out as quaternions (w, x, y, z), one row a frame."""
import numpy as np


def mul(a, b):
    aw, ax, ay, az = np.moveaxis(a, -1, 0)
    bw, bx, by, bz = np.moveaxis(b, -1, 0)
    return np.stack([aw * bw - ax * bx - ay * by - az * bz, aw * bx + ax * bw + ay * bz - az * by,
                     aw * by - ax * bz + ay * bw + az * bx, aw * bz + ax * by - ay * bx + az * bw], -1)


def inv(q):
    return q * np.array([1.0, -1, -1, -1])


def turn(q, v):
    """Turns vectors v by q."""
    u, w = q[..., 1:], q[..., :1]
    t = 2 * np.cross(u, v)
    return v + w * t + np.cross(u, t)


def about(axis, angle):
    angle = np.asarray(angle, dtype=float)[..., None] / 2
    return np.concatenate([np.cos(angle), np.sin(angle) * np.asarray(axis, dtype=float)], -1)


def unit(v):
    return v / np.maximum(np.linalg.norm(v, axis=-1, keepdims=True), 1e-9)


def between(a, b):
    """The shortest turn from direction a to direction b."""
    a, b = unit(np.asarray(a, float)), unit(np.asarray(b, float))
    return unit(np.concatenate([1 + np.sum(a * b, -1, keepdims=True), np.cross(a, b)], -1))


class Bvh:
    def __init__(self, path):
        self.names, self.parents, offsets, channels = [], [], [], []
        stack, end = [], False
        with open(path) as f:
            lines = iter(f)
            for line in lines:
                w = line.split()
                if not w:
                    continue
                if w[0] in ("ROOT", "JOINT"):
                    self.names.append(w[1])
                    self.parents.append(stack[-1] if stack else -1)
                elif w[0] == "End":
                    end = True
                elif w[0] == "{":
                    stack.append(-2 if end else len(self.names) - 1)
                elif w[0] == "}":
                    if stack.pop() == -2:
                        end = False
                elif w[0] == "OFFSET" and not end:
                    offsets.append([float(x) for x in w[1:4]])
                elif w[0] == "CHANNELS":
                    channels.append(w[2:])
                elif w[0] == "Frames:":
                    count = int(w[1])
                elif w[0] == "Frame":
                    self.dt = float(w[2])
                    break
            data = np.array([l.split() for l in lines if l.strip()], dtype=float)[:count]
        self.offsets = np.array(offsets)
        self.local = np.zeros((len(data), len(self.names), 4))
        at = 0
        for j, names in enumerate(channels):
            q = np.tile([1.0, 0, 0, 0], (len(data), 1))
            for c in names:
                value = data[:, at]
                at += 1
                if c.endswith("rotation"):
                    q = mul(q, about(np.eye(3)["XYZ".index(c[0])], np.radians(value)))
                elif j == 0:
                    if c == names[0]:
                        self.root = np.zeros((len(data), 3))
                    self.root[:, "XYZ".index(c[0])] = value
            self.local[:, j] = q

    def world(self):
        """World rotation of every joint, and its place."""
        rot, pos = np.zeros_like(self.local), np.zeros(self.local.shape[:2] + (3,))
        for j, p in enumerate(self.parents):
            if p < 0:
                rot[:, j], pos[:, j] = self.local[:, j], self.root
            else:
                rot[:, j] = mul(rot[:, p], self.local[:, j])
                pos[:, j] = pos[:, p] + turn(rot[:, p], self.offsets[j])
        return rot, pos
