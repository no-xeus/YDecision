"""Compare two native fixed-clock geometry runs. Requires ffmpeg and NumPy."""
import json
from pathlib import Path
import struct
import subprocess
import sys

import numpy as np


def read_image(path):
    with path.open('rb') as f:
        header = f.read(24)
    if struct.unpack('>2I', header[16:]) != (2560, 1440):
        raise ValueError(f'Expected native 1440p in {path}')
    data = subprocess.check_output(['ffmpeg', '-loglevel', 'error', '-i', str(path),
                                    '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-'])
    return np.frombuffer(data, np.uint8).astype(np.int16).reshape(1440, 2560, 3)


def sample(path):
    frames = [json.loads(line) for line in path.read_text().splitlines()][-64:]
    if len(frames) != 64 or any(frame['missing'] for frame in frames):
        raise ValueError(f'Incomplete run in {path}')
    camera = [(x['eye'], x['rotation'], x['fov']) for x in frames]
    counts = [(x['plants'], x['patches']) for x in frames]
    def times(key):
        return [round(sorted(x[key] for x in frames)[round(p*63)], 4) for p in (.50, .95, .99)]
    return camera, counts, dict(cpu_ms=times('cpu_ms'), gpu_ms=times('gpu_ms'))


def compare(before, after, *sites):
    result = {}
    for scene in sites or ('forest', 'canyon', 'recovery'):
        for index in range(5):
            name = f'geometry-{scene}-{index}'
            a, b = [root / (name+'.jsonl') for root in (before, after)]
            camera, counts, reference = sample(a)
            other, trial_counts, trial = sample(b)
            if camera != other or counts != trial_counts:
                raise ValueError(f'Camera or visible populations changed in {name}')
            delta = np.abs(read_image(a.with_suffix('.png')) - read_image(b.with_suffix('.png')))
            result[name] = dict(before=reference, after=trial, plants=counts[-1][0], patches=counts[-1][1],
                                mean_abs_rgb8=round(float(delta.mean()), 6),
                                max_abs_rgb8=int(delta.max()), pixels_over_5=int((delta.max(axis=2)>5).sum()))
    return result


if __name__ == '__main__':
    print(json.dumps(compare(Path(sys.argv[1]), Path(sys.argv[2]), *sys.argv[3:]), indent=2))
