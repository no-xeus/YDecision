"""yda.library.credits: who made the external materials each asset uses, for deciding where credits go.

credit(manifest) -> dict: material, provider, page, licence, authors, author_source, publisher, credit_required,
  suggested_line. Authors are what the provider's API names (Poly Haven: `authors`); ambientCG names no individual
  author (its API has no such field; the site publishes every asset as ambientCG), so authors is empty and
  author_source says so. Nothing is guessed. CC0 asks for no credit; both providers say credit is appreciated.
by_asset(repo) -> dict(assets={asset: [use, ...]}, materials={id: credit + used_by}, unknown=[...]):
  uses come from built .yda files (META materials[].source, written by builds since this module) and from recipes
  (`materials.<name>.source`): source recipes under asset/, workspace recipes under build/workspaces/*/recipes, and
  workspace definitions not yet built. A source id without a manifest is listed in `unknown`: unknown provenance,
  never distribution-ready.
"""
import glob, json, os
from . import materials as L

PUBLISHER = {'polyhaven': 'Poly Haven', 'ambientcg': 'ambientCG'}
# Wording suggested by the providers' licence pages (ambientCG: docs.ambientcg.com/license, "Giving credit").
LINE = {'ambientcg': 'Created using {title} from ambientCG.com, licensed under the Creative Commons CC0 1.0 Universal License.',
        'polyhaven': '{title} by {authors}, Poly Haven (polyhaven.com), CC0 1.0.'}


def credit(m):
    prov = m.get('provider')
    authors = list(m.get('authors') or [])
    title = m.get('title') or m.get('id')
    src = 'provider API' if authors else ('none named: %s publishes as itself' % PUBLISHER.get(prov, prov) if prov == 'ambientcg'
                                         else 'none recorded in the manifest')
    line = LINE.get(prov, '{title} ({page})').format(title=title, authors=', '.join(authors) or PUBLISHER.get(prov, prov), page=m.get('source_url'))
    return dict(material=m.get('id'), title=title, provider=prov, publisher=PUBLISHER.get(prov, prov), page=m.get('source_url'),
                licence=m.get('licence'), authors=authors, author_source=src,
                credit_required=m.get('licence') not in ('CC0-1.0', 'CC0'), suggested_line=line, acquired=m.get('acquired'),
                purpose=m.get('purpose'))


def _sources(materials):
    for name, s in (materials or {}).items():
        spec = s.get('spec', s) if isinstance(s, dict) else None
        if isinstance(spec, dict) and spec.get('source'): yield name, spec['source']


def by_asset(repo):
    uses = {}                        # asset -> {(material name, source): origin}

    def add(asset, name, src, origin):
        uses.setdefault(asset, {}).setdefault((name, src), origin)
    for f in glob.glob(os.path.join(repo, 'build', '**', '*.yda'), recursive=True):
        try:
            from .. import export
            meta = export.meta_of(f)
        except Exception: continue
        for m in meta.get('materials', []):
            if m.get('source'): add(meta['id'], m['name'], m['source'], os.path.relpath(f, repo))
    recipes = glob.glob(os.path.join(repo, 'asset', '**', '*.json'), recursive=True) + glob.glob(os.path.join(repo, 'build', 'workspaces', '*', 'recipes', '*.json'))
    built_ws = set()
    for f in recipes:
        if os.sep + 'library' + os.sep + 'materials' + os.sep in f: continue
        try: r = json.load(open(f))
        except (OSError, ValueError): continue
        if not isinstance(r, dict): continue
        if 'pieces' in r and 'materials' in r and f.endswith('workspace.json'): continue     # handled below
        if isinstance(r.get('materials'), dict) and r.get('id'):
            for name, src in _sources(r['materials']): add(r['id'], name, src, os.path.relpath(f, repo))
            if '/build/workspaces/' in f: built_ws.add(f.split('/build/workspaces/')[1].split('/')[0])
    for f in glob.glob(os.path.join(repo, 'asset', 'workspaces', '*', 'workspace.json')):
        try: w = json.load(open(f))
        except (OSError, ValueError): continue
        ws = os.path.basename(os.path.dirname(f))
        if ws in built_ws: continue
        for name, src in _sources(w.get('materials')): add('%s (workspace, not built)' % ws, name, src, os.path.relpath(f, repo))
    assets, mats, unknown = {}, {}, []
    for asset in sorted(uses):
        for (name, src), origin in sorted(uses[asset].items()):
            try: c = credit(L.load(src))
            except ValueError:
                unknown.append(dict(asset=asset, material=name, source=src, origin=origin)); continue
            assets.setdefault(asset, []).append(dict(used_as=name, material=src, origin=origin))
            mats.setdefault(src, dict(c, used_by=[]))['used_by'].append(asset)
    for m in mats.values(): m['used_by'] = sorted(set(m['used_by']))
    return dict(assets=assets, materials=mats, unknown=unknown)


def markdown(rep):
    """A review sheet: per asset its external materials and their creators, then each material once with its line."""
    out = ['# External material credits by asset', '',
           'Generated by `yd-asset material credits`. Where the credits go is the creator\'s decision; CC0 requires none.', '']
    for asset, us in rep['assets'].items():
        out.append('## %s' % asset)
        for u in us:
            c = rep['materials'][u['material']]
            who = ', '.join(c['authors']) if c['authors'] else '(%s)' % c['author_source']
            out.append('* `%s` uses **%s** (%s): %s; %s; %s' % (u['used_as'], c['title'], c['publisher'], who, c['licence'], c['page']))
        out.append('')
    out += ['## Materials', '']
    for mid, c in sorted(rep['materials'].items()):
        out.append('* **%s** `%s`: %s Used by %s.' % (c['title'], mid, c['suggested_line'], ', '.join(c['used_by'])))
    if rep['unknown']:
        out += ['', '## Unknown provenance (not distribution-ready)', '']
        out += ['* %s: `%s` names `%s`, which has no manifest (%s)' % (u['asset'], u['material'], u['source'], u['origin']) for u in rep['unknown']]
    return '\n'.join(out) + '\n'
