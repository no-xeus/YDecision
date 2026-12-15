"""Bake 1k Radiance pictures into the surroundings of the character studio (RIGS in src/suit.h, in that order). All CC0:
studio_small_09, kloofendal_overcast_puresky, small_empty_room_1 and dikhololo_night from https://polyhaven.com.
Usage: python tools/studio_probe.py models/studio.bin studio_small_09.hdr kloofendal_overcast_puresky.hdr small_empty_room_1.hdr dikhololo_night.hdr
Requires FFmpeg and NumPy only for rebaking.
"""
import subprocess
import sys
import numpy as np

# Mean light of each. The first is also made neutral; the others keep some of their colour.
LEVELS = [(.28, 1.), (.46, .8), (.17, .55), (.030, .7)]


def layers_of(path, level, neutral):
    raw = subprocess.check_output(['ffmpeg', '-loglevel', 'error', '-i', path,
                                   '-pix_fmt', 'gbrpf32le', '-f', 'rawvideo', '-'])
    rgb = np.frombuffer(raw, '<f4').reshape(3, 512, 1024)[[2, 0, 1]].transpose(1, 2, 0)
    assert np.isfinite(rgb).all() and rgb.min() >= 0
    image = rgb.reshape(64, 8, 128, 8, 3).mean((1, 3)).reshape(-1, 3)
    y, x = np.indices((64, 128), dtype=np.float32).reshape(2, -1)
    theta, phi = (y + .5)*np.pi/64, ((x + .5)/64-1)*np.pi
    area = np.sin(theta)
    direction = np.stack([area*np.sin(phi), np.cos(theta), area*np.cos(phi)], axis=1)
    mean = np.average(image, 0, weights=area)
    image = image * level / (mean*neutral + mean.mean()*(1-neutral))
    layers = [image]
    # Prefilter GGX for V=N, then a cosine-weighted diffuse layer.
    for rough in range(1, 7):
        blocks = []
        for block in np.split(direction, 32):
            nl = np.clip(block @ direction.T, 0, 1)
            w = nl * area
            if rough < 6:
                w /= (1 + .5*(nl+1)*((rough/5)**4-1))**2
            blocks.append((w @ image) / w.sum(1, keepdims=True))
        layers.append(np.vstack(blocks))
    # Linear tangent normals for the jacket weave. Keep this data out of the color transform.
    u, v = x*np.pi/8, y*np.pi/8
    normal = np.stack([-.16*np.cos(u)*np.sin(v), -.16*np.sin(u)*np.cos(v), np.ones_like(u)], 1)
    normal /= np.linalg.norm(normal, axis=1, keepdims=True)
    return np.array(layers + [normal*.5+.5], dtype='<f4').tobytes()


with open(sys.argv[1], 'wb') as out:
    for path, (level, neutral) in zip(sys.argv[2:], LEVELS, strict=True):
        out.write(layers_of(path, level, neutral))
