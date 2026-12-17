"""yda.library.providers: external PBR material sources behind one interface.

Provider.search(query, category=None, limit=12) -> [Candidate dict]
    provider, id, title, tags, categories, coverage_m [w, h] or None (unknown), maps (channel names), resolutions,
    preview (URL of a small square picture), page, licence, terms
Provider.files(id, resolution) -> [{channel, url, size, md5, colour}]   PNG only, one file per channel
Provider.info(id) -> Candidate

Channels are the pipeline's names: albedo, normal_gl, normal_dx, rough, metal, ao, height, opacity, emission, arm (packed
AO / rough / metal). `colour` is 'srgb' for albedo and emission, 'linear' for everything else.

Semantic queries ("matte aerospace coating") are matched by Poly Haven's own semantic search where it has one, and
for ambientCG by trying the whole phrase, then its words one at a time and ranking what comes back by how many of
the query's words (and their synonyms) are in the title and tags. Results are deterministic for a given response.

`fixture` reads a local folder (asset/tests/library/<id>/) laid out like a provider, so tests never need the network.
"""
import json, os, re
from . import net

CC0 = 'CC0-1.0'
TERMS = {
    'polyhaven': 'Assets CC0. API terms (github.com/Poly-Haven/Public-API ToS.md): free for any use; unique User-Agent '
                 'required; no scraping or bulk mirroring; software that uses the live API credits Poly Haven to its users.',
    'ambientcg': 'Assets CC0 1.0 (docs.ambientcg.com/license). API v3 is read-only; no separate API terms were found '
                 '(checked 2026-12-17).',
    'fixture': 'Test data written for this repository.',
}

SYNONYMS = {
    'aerospace': ['painted', 'metal', 'plate', 'panel'], 'coating': ['painted', 'paint'], 'matte': ['rough', 'painted'],
    'titanium': ['metal', 'brushed'], 'brushed': ['brushed', 'metal'], 'worn': ['scratched', 'worn', 'damaged'],
    'nylon': ['fabric', 'woven'], 'woven': ['fabric', 'woven', 'cloth'], 'webbing': ['fabric', 'woven'],
    'rubber': ['rubber'], 'seal': ['rubber'], 'seals': ['rubber'], 'carbon': ['carbon', 'fibre', 'fiber'],
    'insulation': ['fabric', 'quilted', 'foam', 'padded'], 'galvanized': ['metal', 'galvanized', 'zinc'],
    'concrete': ['concrete'], 'soil': ['ground', 'dirt', 'soil'], 'bark': ['bark', 'tree'], 'upholstery': ['fabric', 'leather'],
}


def _words(s): return [w for w in re.split(r'[^a-z0-9]+', s.lower()) if len(w) > 1]


def score(query, title, tags, categories=()):
    """Share of the query's words found (directly or by synonym) in title, tags and categories, 0..1."""
    words = _words(query)
    if not words: return 0.0
    have = set(_words(title)) | {w for t in tags for w in _words(t)} | {w for c in categories for w in _words(c)}
    hit = sum(1.0 if w in have else 0.5 if any(s in have for s in SYNONYMS.get(w, ())) else 0.0 for w in words)
    return hit / len(words)


class PolyHaven:
    name = 'polyhaven'
    API = 'https://api.polyhaven.com'
    MAPS = {'Diffuse': 'albedo', 'nor_gl': 'normal_gl', 'nor_dx': 'normal_dx', 'Rough': 'rough', 'Metal': 'metal',
            'AO': 'ao', 'Displacement': 'height', 'arm': 'arm', 'Opacity': 'opacity', 'Emission': 'emission'}

    def _cand(self, slug, d):
        dims = d.get('dimensions')
        return dict(provider=self.name, id=slug, title=d.get('name', slug), tags=d.get('tags', []),
                    categories=d.get('categories', []), coverage_m=[dims[0] / 1000, dims[1] / 1000] if dims else None,
                    maps=None, resolutions=None, preview='https://cdn.polyhaven.com/asset_img/thumbs/%s.png?width=256&height=256' % slug,
                    page='https://polyhaven.com/a/' + slug, licence=CC0, terms=TERMS[self.name],
                    max_resolution=d.get('max_resolution'), authors=sorted(d.get('authors', {})))

    def search(self, query, category=None, limit=12):
        q = net.urllib.parse.quote(query)
        try:
            hits = net.get_json('%s/search?q=%s&t=textures' % (self.API, q)).get('results', [])
            slugs = [h['slug'] for h in hits]
        except net.NetError as e:
            if e.code == 'OFFLINE': raise
            slugs = None
        everything = net.get_json('%s/assets?t=textures%s' % (self.API, '&categories=' + net.urllib.parse.quote(category) if category else ''))
        if slugs is None:      # semantic search unavailable: rank the listing by words
            slugs = sorted(everything, key=lambda s: -score(query, everything[s].get('name', s), everything[s].get('tags', []), everything[s].get('categories', [])))
        out = [self._cand(s, everything[s]) for s in slugs if s in everything]
        for c in out: c['score'] = round(score(query, c['title'], c['tags'], c['categories']), 3)
        return out[:limit]

    def info(self, id):
        return self._cand(id, net.get_json('%s/info/%s' % (self.API, id)))

    def files(self, id, resolution='1k'):
        tree = net.get_json('%s/files/%s' % (self.API, id))
        out = []
        for src, ch in self.MAPS.items():
            if src not in tree: continue
            res = tree[src].get(resolution)
            if res is None: raise ValueError('%s has no %s at %s; it has %s' % (id, src, resolution, ', '.join(sorted(tree[src]))))
            f = res.get('png')
            if f is None: continue
            out.append(dict(channel=ch, url=f['url'], size=f.get('size'), md5=f.get('md5'),
                            colour='srgb' if ch in ('albedo', 'emission') else 'linear'))
        return out


class AmbientCG:
    name = 'ambientcg'
    API = 'https://ambientcg.com/api/v3/assets'
    INCLUDE = 'title,tags,dimensions,maps,thumbnails,downloads,url'
    MAPS = {'Color': 'albedo', 'NormalGL': 'normal_gl', 'NormalDX': 'normal_dx', 'Roughness': 'rough', 'Metalness': 'metal',
            'AmbientOcclusion': 'ao', 'Displacement': 'height', 'Opacity': 'opacity', 'Emission': 'emission'}

    def _cand(self, a):
        d = a.get('dimensions') or {}
        cov = [d['width'] / 100, d['height'] / 100] if d.get('width') and d.get('height') else None    # ambientCG gives cm
        res = sorted({x['attributes'].split('-')[0] for x in a.get('downloads', []) if x['attributes'].endswith('PNG')})
        return dict(provider=self.name, id=a['id'], title=a.get('title', a['id']), tags=a.get('tags', []), categories=[],
                    coverage_m=cov, maps=a.get('maps'), resolutions=res, preview=(a.get('thumbnails') or {}).get('256-PNG'),
                    page=a.get('url', 'https://ambientcg.com/a/' + a['id']), licence=CC0, terms=TERMS[self.name])

    def _query(self, **params):
        q = '&'.join('%s=%s' % (k, net.urllib.parse.quote(str(v))) for k, v in params.items())
        return net.get_json('%s?%s&include=%s' % (self.API, q, self.INCLUDE)).get('assets', [])

    def search(self, query, category=None, limit=12):
        seen = {}
        for a in self._query(type='material', q=query, limit=limit):
            seen.setdefault(a['id'], a)
        if len(seen) < limit:
            for w in _words(query) + [s for w in _words(query) for s in SYNONYMS.get(w, ())]:
                for a in self._query(type='material', q=w, limit=limit):
                    seen.setdefault(a['id'], a)
                if len(seen) >= 4 * limit: break
        out = [self._cand(a) for a in seen.values()]
        for c in out: c['score'] = round(score(query, c['title'], c['tags']), 3)
        out.sort(key=lambda c: (-c['score'], c['id']))
        return out[:limit]

    def info(self, id):
        got = self._query(id=id)
        if not got: raise ValueError('ambientCG has no asset %r' % id)
        return self._cand(got[0])

    def files(self, id, resolution='1K'):
        """ambientCG ships a zip per resolution; the zip is the original and is kept whole, its maps are listed."""
        got = self._query(id=id)
        if not got: raise ValueError('ambientCG has no asset %r' % id)
        want = '%s-PNG' % resolution.upper()
        for d in got[0].get('downloads', []):
            if d['attributes'] == want:
                return [dict(channel='zip', url=d['url'], size=d.get('size'), md5=None, colour=None, archive=True)]
        raise ValueError('%s has no %s download; it has %s' % (id, want, ', '.join(x['attributes'] for x in got[0].get('downloads', []))))

    @classmethod
    def channel_of(cls, member):
        """Map name of a file inside an ambientCG zip (Fabric030_1K-PNG_NormalGL.png) -> channel or None."""
        m = re.search(r'_([A-Za-z]+)\.png$', member)
        return cls.MAPS.get(m.group(1)) if m else None


class Fixture:
    """A folder of folders, each with candidate.json ({title, tags, coverage_m, ...}) and <channel>.png files."""
    name = 'fixture'

    def __init__(self, root=None):
        self.root = root or os.environ.get('YD_FIXTURE_LIBRARY') or os.path.join(os.path.dirname(__file__), '..', '..', 'tests', 'library')

    def _cand(self, id):
        with open(os.path.join(self.root, id, 'candidate.json')) as f: d = json.load(f)
        maps = sorted(os.path.splitext(f)[0] for f in os.listdir(os.path.join(self.root, id)) if f.endswith('.png'))
        return dict(provider=self.name, id=id, title=d.get('title', id), tags=d.get('tags', []), categories=d.get('categories', []),
                    coverage_m=d.get('coverage_m'), maps=maps, resolutions=['fixture'], preview=None, page=None,
                    licence=d.get('licence', CC0), terms=TERMS[self.name])

    def search(self, query, category=None, limit=12):
        out = [self._cand(i) for i in sorted(os.listdir(self.root)) if os.path.isdir(os.path.join(self.root, i))]
        for c in out: c['score'] = round(score(query, c['title'], c['tags'], c['categories']), 3)
        out = [c for c in out if c['score'] > 0 and (not category or category in c['categories'])]
        out.sort(key=lambda c: (-c['score'], c['id']))
        return out[:limit]

    def info(self, id): return self._cand(id)

    def files(self, id, resolution=None):
        d = os.path.join(self.root, id)
        return [dict(channel=os.path.splitext(f)[0], url='file://' + os.path.abspath(os.path.join(d, f)), size=os.path.getsize(os.path.join(d, f)),
                     md5=None, colour='srgb' if f.startswith(('albedo', 'emission')) else 'linear')
                for f in sorted(os.listdir(d)) if f.endswith('.png')]


def get(name):
    try:
        return {'polyhaven': PolyHaven, 'ambientcg': AmbientCG, 'fixture': Fixture}[name]()
    except KeyError:
        raise ValueError('unknown provider %r; one of polyhaven, ambientcg, fixture' % name)


PROVIDERS = ('polyhaven', 'ambientcg')
