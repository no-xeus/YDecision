"""yda.library.store: a content-addressed store for downloaded and processed bytes.

root()                      $YD_LIBRARY, or ~/.cache/yd/library
put_file(path) -> sha256    copies the file in (atomically) unless the same content is there
put_bytes(b) -> sha256
path(sha) -> str            where a blob lives; has(sha) -> bool
processed(key) / put_processed(key, arrays)   normalised texture sets (.npz), keyed by source hashes and processor version
usage() -> dict             bytes and counts, for `yd-asset material cache`

Blobs are stored as blobs/ab/abcdef...; nothing is ever rewritten in place, so an original download stays byte for byte
what the provider served. Deleting the store loses only what can be fetched again from the manifests.
"""
import hashlib, os, shutil, tempfile
import numpy as np


def root():
    return os.environ.get('YD_LIBRARY') or os.path.join(os.path.expanduser('~'), '.cache', 'yd', 'library')


def _blob(sha): return os.path.join(root(), 'blobs', sha[:2], sha)


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for b in iter(lambda: f.read(1 << 20), b''): h.update(b)
    return h.hexdigest()


def has(sha): return os.path.exists(_blob(sha))
def path(sha): return _blob(sha)


def put_file(src):
    sha = sha256_file(src)
    dst = _blob(sha)
    if not os.path.exists(dst):
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        fd, tmp = tempfile.mkstemp(dir=os.path.dirname(dst))
        os.close(fd)
        shutil.copyfile(src, tmp)
        os.replace(tmp, dst)
        os.chmod(dst, 0o444)
    return sha


def put_bytes(b):
    sha = hashlib.sha256(b).hexdigest()
    dst = _blob(sha)
    if not os.path.exists(dst):
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        fd, tmp = tempfile.mkstemp(dir=os.path.dirname(dst))
        with os.fdopen(fd, 'wb') as f: f.write(b)
        os.replace(tmp, dst)
        os.chmod(dst, 0o444)
    return sha


def _proc(key): return os.path.join(root(), 'processed', key[:2], key + '.npz')


def processed(key):
    p = _proc(key)
    if not os.path.exists(p): return None
    try:
        with np.load(p) as d: return {k: d[k] for k in d.files}
    except Exception:
        return None        # a damaged or partial file is recomputed


def put_processed(key, arrays):
    p = _proc(key)
    os.makedirs(os.path.dirname(p), exist_ok=True)
    fd, tmp = tempfile.mkstemp(dir=os.path.dirname(p), suffix='.npz')
    os.close(fd)
    np.savez(tmp, **arrays)
    os.replace(tmp, p)


def usage():
    out = {}
    for kind in ('blobs', 'processed', 'previews'):
        n = b = 0
        for d, _, fs in os.walk(os.path.join(root(), kind)):
            for f in fs:
                n += 1; b += os.path.getsize(os.path.join(d, f))
        out[kind] = dict(files=n, bytes=b)
    out['root'] = root()
    return out
