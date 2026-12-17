"""yda.library.materials: acquired PBR material sets, their manifests and their normalised texels.

A manifest (schema ydmat/1) is committed at asset/library/materials/<id>.json. It records where the material came
from and exactly which bytes were used; the bytes are in the store (yda.library.store), keyed by sha256.

  {"schema": "ydmat/1", "id": "ph_blue_metal_plate", "provider": "polyhaven", "provider_id": "blue_metal_plate",
   "title": ..., "source_url": ..., "licence": "CC0-1.0", "terms": ..., "acquired": "2026-12-17", "resolution": "1k",
   "coverage_m": [2.5, 2.5], "coverage_origin": "provider" | "assigned" | "unknown",
   "channels": {"albedo": {"file", "url", "sha256", "bytes", "md5", "colour": "srgb", "size_px", "bits"}, ...},
   "archive": {...} (ambientCG: the zip as downloaded), "normal": "gl" | "dx" (which convention the set ships in),
   "defaults": {"metal": {"value": 0.0, "origin": "..."}}, "history": [{"step", "date", ...}], "tags": [...],
   "purpose": "what it was acquired for"}

acquire(provider, id, resolution, purpose, out_dir) -> manifest    download (or reuse the store), hash, write the manifest
load(id) -> manifest      from YD_MATERIALS (os.pathsep list) and asset/library/materials
verify(manifest) -> [problem]   provenance and bytes: an empty list means distribution-ready
texels(manifest) -> dict(albedo (h,w,3) linear, normal (h,w,3) OpenGL convention, rough, metal, ao, height, opacity)
    Every channel is present: absent maps take the manifest's `defaults` (or DEFAULTS), and `made` names what was
    defaulted, so nothing is silently invented. Colour maps are decoded from sRGB; data maps are read as stored.
    Normal maps are unpacked (2c - 1), turned to OpenGL (+y = up the picture) if the set ships DirectX, renormalised.
    The result is cached in the store under the source hashes and PROCESSOR.

Coordinates of a set: column c, row r of the picture is (s, t) = ((c + 0.5) / w, 1 - (r + 0.5) / h) of one tile, so +t
is up the picture, as OpenGL normal maps assume.
"""
import datetime, io, json, os, tempfile, zipfile
import numpy as np
from . import net, providers, store
from .. import png

SCHEMA = 'ydmat/1'
PROCESSOR = 'texels/1'
HERE = os.path.dirname(os.path.abspath(__file__))
REPO_MATERIALS = os.path.normpath(os.path.join(HERE, '..', '..', 'library', 'materials'))
DEFAULTS = {'normal': ([0, 0, 1], 'flat: the set has no normal map'), 'rough': (0.6, 'mid roughness: the set has no roughness map'),
            'metal': (0.0, 'dielectric: the set has no metal map'), 'ao': (1.0, 'unoccluded: the set has no AO map'),
            'height': (0.5, 'flat: the set has no height map'), 'opacity': (1.0, 'opaque: the set has no opacity map')}


def _today(): return datetime.date.today().isoformat()


def local_id(provider, pid):
    base = ''.join(ch if ch.isalnum() else '_' for ch in pid.lower()).strip('_')
    return {'polyhaven': 'ph_', 'ambientcg': 'acg_', 'fixture': 'fx_'}.get(provider, provider[:3] + '_') + base


def search(query, provider=None, category=None, limit=8):
    """-> {"results": [...], "errors": {provider: message}}. A provider that is down does not stop the others."""
    out, errors = [], {}
    for name in ([provider] if provider else providers.PROVIDERS):
        try:
            out += providers.get(name).search(query, category=category, limit=limit)
        except (net.NetError, ValueError, KeyError) as e:
            errors[name] = str(e)
    out.sort(key=lambda c: -c.get('score', 0))
    for c in out: c['local_id'] = local_id(c['provider'], c['id']); c['cached'] = find(c['local_id']) is not None
    return dict(results=out, errors=errors)


def paths():
    extra = [p for p in os.environ.get('YD_MATERIALS', '').split(os.pathsep) if p]
    return extra + [REPO_MATERIALS]


def find(id):
    for d in paths():
        p = os.path.join(d, id + '.json')
        if os.path.exists(p): return p
    return None


def load(id):
    p = find(id)
    if p is None:
        raise ValueError('material %r has no manifest in %s; acquire it first (yd-asset material acquire)' % (id, ', '.join(paths())))
    with open(p) as f: m = json.load(f)
    if m.get('schema') != SCHEMA: raise ValueError('%s: schema %r, expected %s' % (p, m.get('schema'), SCHEMA))
    m['_path'] = p
    return m


def _png_info(path):
    with open(path, 'rb') as f: head = f.read(33)
    if head[:8] != b'\x89PNG\r\n\x1a\n': return None
    w, h = int.from_bytes(head[16:20], 'big'), int.from_bytes(head[20:24], 'big')
    return dict(size_px=[w, h], bits=head[24])


def acquire(provider, pid, resolution=None, purpose='', out_dir=None, coverage_m=None, log=print):
    prov = providers.get(provider)
    info = prov.info(pid)
    res = resolution or {'polyhaven': '1k', 'ambientcg': '1K', 'fixture': 'fixture'}[provider]
    files = prov.files(pid, res)
    mid = local_id(provider, pid)
    channels, archive = {}, None
    with tempfile.TemporaryDirectory(prefix='ydmat-') as tmp:
        for f in files:
            name = os.path.basename(net.urllib.parse.urlparse(f['url']).path) or (f['channel'] + '.bin')
            if 'file=' in f['url']: name = f['url'].split('file=')[-1]
            dst = os.path.join(tmp, name)
            net.download(f['url'], dst, size=f.get('size'), md5=f.get('md5'))
            sha = store.put_file(dst)
            log('  %-10s %8.1f KiB  %s' % (f['channel'], os.path.getsize(dst) / 1024, sha[:12]))
            entry = dict(file=name, url=f['url'], sha256=sha, bytes=os.path.getsize(dst), md5=f.get('md5'))
            if f.get('archive'):
                archive = entry
                with zipfile.ZipFile(dst) as z:
                    for member in sorted(z.namelist()):
                        ch = providers.AmbientCG.channel_of(member)
                        if not ch: continue
                        data = z.read(member)
                        msha = store.put_bytes(data)
                        tmpf = os.path.join(tmp, os.path.basename(member))
                        with open(tmpf, 'wb') as g: g.write(data)
                        channels[ch] = dict(file=member, from_archive=name, sha256=msha, bytes=len(data),
                                            colour='srgb' if ch in ('albedo', 'emission') else 'linear', **(_png_info(tmpf) or {}))
            else:
                entry.update(colour=f['colour'], **(_png_info(dst) or {}))
                channels[f['channel']] = entry
    if not channels: raise ValueError('%s %s: no PNG maps at %s' % (provider, pid, res))
    normal = 'gl' if 'normal_gl' in channels else 'dx' if 'normal_dx' in channels else None
    if 'normal_gl' in channels: channels.pop('normal_dx', None)      # keep one convention; the GL file is used
    cov = coverage_m or info.get('coverage_m')
    m = dict(schema=SCHEMA, id=mid, provider=provider, provider_id=pid, title=info['title'], source_url=info.get('page'),
             licence=info.get('licence'), terms=info.get('terms'), authors=info.get('authors'), acquired=_today(), resolution=res,
             coverage_m=cov, coverage_origin='assigned' if coverage_m else ('provider' if cov else 'unknown'),
             channels=channels, normal=normal, tags=info.get('tags', []), categories=info.get('categories', []), purpose=purpose,
             defaults={k: dict(value=v[0], origin=v[1]) for k, v in DEFAULTS.items() if k not in channels and not
                       (k == 'normal' and normal) and not (k in ('rough', 'metal', 'ao') and 'arm' in channels)},
             history=[dict(step='download', date=_today(), tool='yd-asset material acquire', resolution=res)])
    if archive: m['archive'] = archive
    if out_dir is not False:
        d = out_dir or REPO_MATERIALS
        os.makedirs(d, exist_ok=True)
        p = os.path.join(d, mid + '.json')
        with open(p, 'w') as f: json.dump(m, f, indent=1, sort_keys=True); f.write('\n')
        m['_path'] = p
    return m


def verify(m):
    """Problems that keep a material from being distribution-ready. Empty: provenance known and every byte present."""
    out = []
    for k in ('provider', 'provider_id', 'licence', 'acquired', 'source_url'):
        if not m.get(k) and not (k == 'source_url' and m.get('provider') == 'fixture'): out.append('PROVENANCE: no %s' % k)
    if m.get('licence') not in ('CC0-1.0', 'project'): out.append('LICENCE: %r is not a licence this project distributes' % m.get('licence'))
    for ch, e in m.get('channels', {}).items():
        if not e.get('sha256'): out.append('HASH: %s has no sha256' % ch)
        elif not store.has(e['sha256']): out.append('MISSING: %s (%s) is not in the store; run yd-asset material fetch %s' % (ch, e['sha256'][:12], m['id']))
        elif store.sha256_file(store.path(e['sha256'])) != e['sha256']: out.append('CORRUPT: %s does not match its hash' % ch)
    if m.get('coverage_origin') == 'unknown': out.append('SCALE: physical coverage unknown; give coverage_m (warning, not provenance)')
    return out


def fetch(m, log=print):
    """Bring back every blob a manifest names, by its URL, checking the hash. Offline this only reports."""
    missing = [(ch, e) for ch, e in m['channels'].items() if not store.has(e['sha256'])]
    if not missing: return 0
    if 'archive' in m and not store.has(m['archive']['sha256']):
        with tempfile.TemporaryDirectory() as tmp:
            dst = os.path.join(tmp, m['archive']['file'])
            net.download(m['archive']['url'], dst, size=m['archive'].get('bytes'))
            if store.put_file(dst) != m['archive']['sha256']: raise ValueError('%s: the provider now serves different bytes' % m['id'])
    if 'archive' in m:
        with zipfile.ZipFile(store.path(m['archive']['sha256'])) as z:
            for ch, e in missing: store.put_bytes(z.read(e['file']))
    else:
        with tempfile.TemporaryDirectory() as tmp:
            for ch, e in missing:
                dst = os.path.join(tmp, e['file'])
                net.download(e['url'], dst, size=e.get('bytes'), md5=e.get('md5'))
                if store.put_file(dst) != e['sha256']: raise ValueError('%s %s: the provider now serves different bytes' % (m['id'], ch))
    log('  fetched %d files for %s' % (len(missing), m['id']))
    return len(missing)


def _read(entry):
    a = png.read(store.path(entry['sha256']))
    a = a.astype(np.float32) / (65535.0 if a.dtype == np.uint16 else 255.0)
    return a


def _resize(a, h, w):
    """Box down or nearest up, so every channel shares the albedo's grid."""
    if a.shape[:2] == (h, w): return a
    ys = (np.arange(h) + 0.5) * a.shape[0] / h; xs = (np.arange(w) + 0.5) * a.shape[1] / w
    return a[np.clip(ys.astype(int), 0, a.shape[0] - 1)][:, np.clip(xs.astype(int), 0, a.shape[1] - 1)]


def texels(m):
    key = store.hashlib.sha256(json.dumps([PROCESSOR, sorted((k, v['sha256']) for k, v in m['channels'].items()), m.get('normal'),
                                           m.get('defaults')], sort_keys=True).encode()).hexdigest()
    got = store.processed(key)
    if got is not None:
        out = {k: v.astype(np.float32) for k, v in got.items() if k != 'made'}
        out['made'] = [str(x) for x in got['made']]
        return out
    for ch, e in m['channels'].items():
        if not store.has(e['sha256']): fetch(m)
    ch = m['channels']
    if 'albedo' not in ch: raise ValueError('%s has no albedo map; a material set needs one' % m['id'])
    from ..texture import linear
    alb = _read(ch['albedo'])
    h, w = alb.shape[:2]
    out = dict(albedo=linear(alb[..., :3] if alb.shape[2] >= 3 else np.repeat(alb[..., :1], 3, 2)).astype(np.float32))
    one = lambda a: _resize(a[..., 0], h, w)
    if 'arm' in ch:
        arm = _resize(_read(ch['arm']), h, w)
        out['ao'], out['rough'], out['metal'] = arm[..., 0], arm[..., 1], arm[..., 2]
    for c in ('rough', 'metal', 'ao', 'height', 'opacity'):
        if c in ch: out[c] = one(_read(ch[c]))
    nk = 'normal_gl' if 'normal_gl' in ch else 'normal_dx' if 'normal_dx' in ch else None
    if nk:
        n = _resize(_read(ch[nk]), h, w)[..., :3] * 2 - 1
        if nk == 'normal_dx': n[..., 1] *= -1
        n /= np.maximum(np.linalg.norm(n, axis=-1, keepdims=True), 1e-6)
        out['normal'] = n
    made = []
    defaults = dict(DEFAULTS); defaults.update({k: (v['value'], v['origin']) for k, v in m.get('defaults', {}).items()})
    for c, (v, why) in defaults.items():
        if c not in out:
            out[c] = np.broadcast_to(np.asarray(v, np.float32), (h, w, 3) if c == 'normal' else (h, w)).copy()
            made.append('%s: %s' % (c, why))
    store.put_processed(key, dict({k: v.astype(np.float16) for k, v in out.items()}, made=np.array(made)))
    out = {k: v.astype(np.float32) for k, v in out.items()}
    out['made'] = made
    return out


def preview(candidates, out_png, tile=192):
    """Thumbnails of candidates ({provider, id, preview}) into the store (previews/) and one contact sheet, in order."""
    from .. import texture
    imgs = []
    os.makedirs(os.path.join(store.root(), 'previews'), exist_ok=True)
    for c in candidates:
        url = c.get('preview')
        if not url: imgs.append(None); continue
        if 'polyhaven.com' in url and 'format=' not in url: url += '&format=png'
        p = os.path.join(store.root(), 'previews', '%s_%s.png' % (c['provider'], c['id']))
        if not os.path.exists(p):
            try: net.download(url, p)
            except net.NetError: imgs.append(None); continue
        try:
            a = png.read(p)[..., :3].astype(np.float32) / 255.0
        except Exception:
            imgs.append(None); continue
        imgs.append(_resize(a, tile, tile))
    cols = min(len(imgs), 6) or 1
    rows = (len(imgs) + cols - 1) // cols
    sheet = np.ones((rows * tile, cols * tile, 3), np.float32)
    for i, a in enumerate(imgs):
        r, c = divmod(i, cols)
        if a is not None: sheet[r * tile:(r + 1) * tile, c * tile:(c + 1) * tile] = a
    texture.png(out_png, sheet)
    return dict(sheet=out_png, order=['%s:%s' % (c['provider'], c['id']) for c in candidates], cols=cols, tile=tile)


def inspect(m):
    """Short facts for a person or an agent: provenance, channels, scale, status."""
    problems = verify(m)
    return dict(id=m['id'], title=m['title'], provider=m['provider'], provider_id=m['provider_id'], licence=m['licence'],
                source_url=m.get('source_url'), acquired=m['acquired'], resolution=m['resolution'],
                coverage_m=m.get('coverage_m'), coverage_origin=m.get('coverage_origin'),
                channels={k: dict(size_px=v.get('size_px'), bits=v.get('bits'), colour=v.get('colour'), sha256=v['sha256'][:16]) for k, v in m['channels'].items()},
                normal=m.get('normal'), defaults=m.get('defaults'), purpose=m.get('purpose'), history=m.get('history'),
                distribution_ready=not [p for p in problems if not p.startswith('SCALE')], problems=problems)
