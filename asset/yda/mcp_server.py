"""yda.mcp_server: a YDecision authoring MCP server (prototype, Documentation/AuthoringMCP.md). Optional.

    python3 -B asset/yd-asset mcp          (stdio; an MCP client starts it, nothing listens on the network)

Exposes a fixed list of structured authoring operations as MCP tools. Each tool is the existing `yd-asset` command run
in-process with --json, so the CLI stays the one implementation and every result can be reproduced on the command line
(each result carries the equivalent `command`). It does not touch the live Blender scene (Blender MCP does that), runs
no shell and no arbitrary Python, accepts file arguments only inside the repository, and records reviews only as the
agent: production approval stays the creator's (`--by creator` on the command line).

Standard library only. JSON-RPC 2.0, one message per line; MCP protocol versions 2024-11-05 to 2025-11-25.
"""
import contextlib, io, json, os, sys, time

REPO = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
VERSIONS = ('2024-11-05', '2025-03-26', '2025-06-18', '2025-11-25')
NAME, VERSION = 'yd-authoring', '0.1.0'


class Refused(ValueError):
    pass


def _path(p, must_exist=True):
    full = os.path.realpath(os.path.join(REPO, p) if not os.path.isabs(p) else p)
    if os.path.commonpath([full, REPO]) != REPO: raise Refused('path outside the repository: %s' % p)
    if must_exist and not os.path.exists(full): raise Refused('no such file: %s' % p)
    return full


def _id(v):
    v = str(v)
    if not v.replace('_', '').replace('-', '').isalnum(): raise Refused('not an identifier: %r' % v)
    return v


def _s(schema_props, required=()):
    return {"type": "object", "properties": schema_props, "required": list(required), "additionalProperties": False}


STR, NUM, INT = {"type": "string"}, {"type": "number"}, {"type": "integer"}
RO = dict(readOnlyHint=True, destructiveHint=False, openWorldHint=False)
WRITES = dict(readOnlyHint=False, destructiveHint=False, idempotentHint=True, openWorldHint=False)


def _opt(argv, flag, v, conv=str):
    if v is not None: argv += [flag, str(conv(v))]
    return argv


# name: (description, input schema, argv builder, annotations)
TOOLS = {
    'capabilities': ('Every authoring operation, its arguments, units and schema versions.',
                     _s({}), lambda a: ['capabilities'], RO),
    'workspace_inspect': ('A workspace: scripts, pieces, materials, scale constraints, references, review states, last build.',
                          _s({"id": STR}, ['id']), lambda a: ['workspace', 'inspect', _id(a['id'])], RO),
    'workspace_build': ('Rebuild a workspace headless (Blender in the background) and compile changed pieces to .yda (incremental).',
                        _s({"id": STR, "piece": STR, "texture_max": INT}, ['id']),
                        lambda a: _opt(_opt(['workspace', 'build', _id(a['id'])], '--piece', a.get('piece') and _id(a['piece'])), '--texture-max', a.get('texture_max'), int), WRITES),
    'workspace_engine': ('Vulkan pictures of a workspace\'s built pieces in the game renderer. shot: NAME:EX,EY,EZ:AX,AY,AZ (ship axes, metres).',
                         _s({"id": STR, "shot": {"type": "array", "items": STR}, "lift": NUM}, ['id', 'shot']),
                         lambda a: _opt(['workspace', 'engine', _id(a['id'])] + sum([['--shot', s] for s in a['shot']], []), '--lift', a.get('lift'), float), WRITES),
    'workspace_review': ('Record an agent review of a piece (gate A-G, state up to visual_review_required). Production approval is the creator\'s and is refused here.',
                         _s({"id": STR, "piece": STR, "gate": STR, "state": STR, "notes": STR}, ['id', 'piece']),
                         lambda a: _review(a), WRITES),
    'validate': ('Re-run every check on a built .yda: geometry, UVs, tangents, textures, LODs, collision.',
                 _s({"file": STR}, ['file']), lambda a: ['validate', _path(a['file'])], RO),
    'uv_report': ('UV facts of a built .yda per material: texel density, stretch, charts, padding, tangent frames; optional layout PNG (under build/).',
                  _s({"file": STR, "picture": STR}, ['file']),
                  lambda a: ['uv', _path(a['file'])] + (['-o', _out_path(a['picture'])] if a.get('picture') else []), RO),
    'bakecheck': ('What a compiled normal map draws against its high-poly source: angle error, inverted, missed, bleeding.',
                  _s({"file": STR, "high": STR, "samples": INT}, ['file', 'high']),
                  lambda a: _opt(['bakecheck', _path(a['file']), '--high', _path(a['high'])], '--samples', a.get('samples'), int), RO),
    'component_search': ('Search the component catalogue by words and metadata (no paths needed).',
                         _s({"query": STR, "category": STR, "max_size": NUM, "min_size": NUM, "interface": STR, "limit": INT}),
                         lambda a: _opt(_opt(_opt(_opt(_opt(['component', 'search'] + ([a['query']] if a.get('query') else []), '--category', a.get('category')),
                                   '--max-size', a.get('max_size'), float), '--min-size', a.get('min_size'), float), '--interface', a.get('interface')), '--limit', a.get('limit'), int), RO),
    'component_inspect': ('One catalogue component: dimensions, materials, sockets, triangles, provenance.',
                          _s({"id": STR}, ['id']), lambda a: ['component', 'inspect', _id(a['id'])], RO),
    'material_list': ('Acquired external materials (local cache): provider, licence, channels, coverage.',
                      _s({}), lambda a: ['material', 'list'], RO),
    'material_inspect': ('Provenance and channels of one acquired material.',
                         _s({"id": STR}, ['id']), lambda a: ['material', 'inspect', _id(a['id'])], RO),
    'material_search': ('Search Poly Haven or ambientCG for candidate materials (network; nothing is downloaded).',
                        _s({"query": STR, "provider": {"type": "string", "enum": ["polyhaven", "ambientcg"]}, "limit": INT}, ['query']),
                        lambda a: _opt(_opt(['material', 'search', a['query']], '--provider', a.get('provider')), '--limit', a.get('limit'), int),
                        dict(readOnlyHint=True, destructiveHint=False, openWorldHint=True)),
    'reference_compare': ('Landmark errors (metres) and region silhouette IoU of a workspace capture against a calibrated reference.',
                          _s({"workspace": STR, "id": STR}, ['workspace', 'id']),
                          lambda a: ['reference', 'compare', _id(a['workspace']), _id(a['id'])], RO),
}
APPROVAL_STATES = ('visually_accepted', 'production_approved')


def _out_path(p):
    full = _path(p, must_exist=False)
    if os.path.commonpath([full, os.path.join(REPO, 'build')]) != os.path.join(REPO, 'build'):
        raise Refused('pictures are written under build/ only')
    return full


def _review(a):
    st = a.get('state')
    if st in APPROVAL_STATES: raise Refused('%s is a creator decision: yd-asset workspace review ... --by creator' % st)
    argv = ['workspace', 'review', _id(a['id']), _id(a['piece']), '--by', 'agent']
    for flag, k in (('--gate', 'gate'), ('--state', 'state'), ('--notes', 'notes')):
        _opt(argv, flag, a.get(k))
    return argv


def call(name, args):
    """Run one tool -> (structured result dict, is_error)."""
    if name not in TOOLS: raise Refused('unknown tool %r' % name)
    desc, schema, build, _ = TOOLS[name]
    extra = set(args) - set(schema['properties'])
    if extra: raise Refused('unknown arguments: %s' % ', '.join(sorted(extra)))
    missing = [k for k in schema['required'] if k not in args]
    if missing: raise Refused('missing arguments: %s' % ', '.join(missing))
    argv = build(args) + ['--json']
    from .__main__ import main
    out, err = io.StringIO(), io.StringIO()
    t0 = time.time()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
        try: status = main(argv)
        except SystemExit as e: status = e.code if isinstance(e.code, int) else 2
    text = out.getvalue().strip()
    try: result = json.loads(text) if text else None
    except ValueError: result = None
    shown = ['yd-asset'] + [os.path.relpath(x, REPO) if isinstance(x, str) and x.startswith(REPO + os.sep) else x for x in argv]
    res = dict(command=' '.join(shown), exit_status=status or 0, seconds=round(time.time() - t0, 2),
               result=result if result is not None else text, log=err.getvalue()[-4000:] or None)
    return res, (status or 0) >= 2


def _reply(out, mid, result=None, error=None):
    msg = dict(jsonrpc='2.0', id=mid)
    if error is not None: msg['error'] = error
    else: msg['result'] = result
    out.write(json.dumps(msg) + '\n'); out.flush()


def handle(msg, out):
    mid, method, params = msg.get('id'), msg.get('method'), msg.get('params') or {}
    if mid is None: return                                   # notifications (initialized, cancelled): nothing to answer
    if method == 'initialize':
        want = params.get('protocolVersion')
        return _reply(out, mid, dict(protocolVersion=want if want in VERSIONS else VERSIONS[-1], capabilities=dict(tools=dict(listChanged=False)),
                                     serverInfo=dict(name=NAME, version=VERSION),
                                     instructions='YDecision authoring: workspaces, validation, UV and bake checks, catalogue, materials, '
                                                  'Vulkan pictures. The live Blender scene is Blender MCP\'s; production approval is the creator\'s.'))
    if method == 'ping': return _reply(out, mid, {})
    if method == 'tools/list':
        return _reply(out, mid, dict(tools=[dict(name=n, description=d, inputSchema=s, annotations=an) for n, (d, s, _, an) in TOOLS.items()]))
    if method == 'tools/call':
        try:
            res, bad = call(params.get('name'), params.get('arguments') or {})
        except Refused as e:
            return _reply(out, mid, dict(content=[dict(type='text', text='refused: %s' % e)], isError=True))
        except Exception as e:      # a tool failure is a result the agent can read, not a protocol error
            return _reply(out, mid, dict(content=[dict(type='text', text='%s: %s' % (type(e).__name__, e))], isError=True))
        return _reply(out, mid, dict(content=[dict(type='text', text=json.dumps(res))], structuredContent=res, isError=bad))
    return _reply(out, mid, error=dict(code=-32601, message='method not found: %s' % method))


def serve(inp=None, out=None):
    if out is None:
        out = os.fdopen(os.dup(1), 'w')      # the protocol's own copy of stdout ...
        os.dup2(2, 1)                        # ... and anything else written to fd 1 (Blender, yd) goes to stderr
        sys.stdout = sys.stderr
    inp = inp or sys.stdin
    for line in inp:
        line = line.strip()
        if not line: continue
        try: msg = json.loads(line)
        except ValueError:
            _reply(out, None, error=dict(code=-32700, message='parse error')); continue
        handle(msg, out)
    return 0
