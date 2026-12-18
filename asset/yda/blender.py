"""yda.blender: Blender as a service for what NumPy does badly: booleans, true bevels and high-to-low bakes.

find() -> Blender or None     looks for $YD_BLENDER, then `blender` on the PATH
Blender.process(m, ops, cutters=()) -> Mesh     ops: {"bevel": width m, "segments": 2, "angle": 30}; cutters are meshes
                                               taken away (models/kit.py cut). UVs are dropped; the part's uv mode redoes them.
Blender.bake(R, high, size) -> {"normal": (S,S,3) tangent space, "ao": (S,S)}
    Cycles bakes object-space normals from the high-poly mesh, which are turned into tangent space here with the
    same per-texel frame the engine's vertex tangents give (yda.bake.surface_maps), so the shading matches exactly.
A recipe part uses it with "blender": {"bevel": 0.004, "cut": [part, ...]}; "detail": "high" parts and "high"
overrides feed the bake. Without Blender, builds still work: those parts are skipped and the build says so.
"""
import json, os, shutil, subprocess, tempfile
import numpy as np
from .mesh import Mesh
from . import bake as B

RUN = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'blender', 'run.py')


class Blender:
    def __init__(self, exe): self.exe = exe

    def _job(self, kind, arrays, **opts):
        with tempfile.TemporaryDirectory(prefix='yda-blender-') as t:
            src, dst, job = (os.path.join(t, n) for n in ('in.npz', 'out.npz', 'job.json'))
            np.savez(src, **arrays)
            with open(job, 'w') as f: json.dump(dict(kind=kind, input=src, output=dst, **opts), f)
            r = subprocess.run([self.exe, '-b', '--factory-startup', '--python-exit-code', '1', '-P', RUN, '--', job],
                               capture_output=True, text=True)
            if r.returncode != 0 or not os.path.exists(dst):
                raise RuntimeError('Blender %s failed:\n%s' % (kind, (r.stdout + r.stderr)[-2000:]))
            with np.load(dst) as d: return {k: d[k] for k in d.files}

    def job(self, kind, arrays, **opts):
        """A job whose result is a file of its own (opts output_file): convert, image."""
        with tempfile.TemporaryDirectory(prefix='yda-blender-') as t:
            src, job = os.path.join(t, 'in.npz'), os.path.join(t, 'job.json')
            np.savez(src, **arrays)
            with open(job, 'w') as f: json.dump(dict(kind=kind, input=src, output=os.path.join(t, 'out.npz'), **opts), f)
            r = subprocess.run([self.exe, '-b', '--factory-startup', '--python-exit-code', '1', '-P', RUN, '--', job], capture_output=True, text=True)
            if r.returncode != 0 or not os.path.exists(opts['output_file']):
                raise RuntimeError('Blender %s failed:\n%s' % (kind, (r.stdout + r.stderr)[-2000:]))

    def version(self):
        r = subprocess.run([self.exe, '--version'], capture_output=True, text=True)
        return (r.stdout.splitlines() or ['unknown'])[0].strip()

    def process(self, m, ops, cutters=()):
        a = dict(P=m.P, T=m.T, cuts=len(cutters))
        for i, c in enumerate(cutters): a['cut%d_P' % i], a['cut%d_T' % i] = c.P, c.T
        out = self._job('process', a, **{k: v for k, v in ops.items() if k != 'cut'})
        return Mesh(out['P'], out['T'], mat=m.mat[0] if len(m.mat) else 0, smooth=float(m.smooth[0]) if len(m.smooth) else 35.0)

    def bake(self, R, high, size, samples=32, log=print):
        from .lod import surface_distance
        rng = np.random.default_rng(0)
        pts = high.P[rng.choice(len(high.P), min(2000, len(high.P)), replace=False)]
        dev = float(np.percentile(surface_distance(pts, R['P'], R['I'].astype(np.int64)), 99.5))
        extrusion = float(np.clip(dev * 1.5, 0.002, 0.08))
        log('  blender bake %d px, %d high triangles, cage %.1f mm' % (size, len(high.T), extrusion * 1000))
        # the high-poly's own shading: corners split where faces meet beyond its smoothing angle, as the CPU bake
        # (yda.transfer.Source) does. Without them Cycles smooths every edge and a hard-edged source bakes leaning
        from .mesh import corner_normals
        hN = corner_normals(high).reshape(-1, 3)
        out = self._job('bake', dict(P=R['P'], I=R['I'].astype(np.int64), UV0=R['UV0'], N=R['N'], hP=high.P, hT=high.T, hN=hN),
                        size=size, extrusion=extrusion, samples=samples)
        maps = B.surface_maps(R, size)
        n = out['normal']
        good = maps['mask'] & (np.linalg.norm(n, axis=-1) > 0.5)
        ts = np.stack([(n * maps['T']).sum(-1), (n * maps['B']).sum(-1), (n * maps['N']).sum(-1)], -1)
        ts = np.where(good[..., None] & (ts[..., 2:3] > 0.05), ts, [0, 0, 1.0])
        ts /= np.linalg.norm(ts, axis=-1, keepdims=True)
        ao = np.where(good & (out['ao'] > 0), np.clip(out['ao'], 0, 1), 1.0)
        return dict(normal=ts, ao=ao, coverage=float(good.sum() / max(maps['mask'].sum(), 1)))


def find():
    exe = os.environ.get('YD_BLENDER') or shutil.which('blender')
    return Blender(exe) if exe and os.path.exists(exe) else None
