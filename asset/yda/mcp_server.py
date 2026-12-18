"""yda.mcp_server: a YDecision authoring MCP server (prototype, Documentation/AuthoringMCP.md). Optional.

    python3 -B asset/yd-asset mcp          (stdio; an MCP client starts it, nothing listens on the network)

Exposes a fixed list of structured authoring operations as MCP tools. Each tool is the existing `yd-asset` command run
as a child process with --json, so the CLI stays the one implementation and every result can be reproduced on the command line
(each result carries the equivalent `command`). It does not touch the live Blender scene (Blender MCP does that), runs
no shell and no arbitrary Python, accepts file arguments only inside the repository, and records reviews only as the
agent: production approval stays the creator's (`--by creator` on the command line).

Calls run concurrently, each in its own child process (its own process group, so a cancel also stops Blender and yd):
the session keeps answering while a build runs. A call whose request carries `_meta.progressToken` gets
`notifications/progress` for every log line of the command (YD_PROGRESS) and a heartbeat every HEARTBEAT_S seconds;
`notifications/cancelled` stops the child and the call is not answered (as the protocol asks).

Standard library only. JSON-RPC 2.0, one message per line; MCP protocol versions 2024-11-05 to 2025-11-25.
"""
import json, os, signal, subprocess, sys, threading, time

REPO = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
VERSIONS = ('2024-11-05', '2025-03-26', '2025-06-18', '2025-11-25')
NAME, VERSION = 'yd-authoring', '0.2.0'
TOOL = os.path.join(REPO, 'asset', 'yd-asset')
HEARTBEAT_S = 5.0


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
    'material_acquire': ('Download one Poly Haven or ambientCG material into the local library (asset/library/materials): files hashed, '
                         'licence, creators and purpose recorded. Network. purpose: what it is for (kept in the manifest and the credits).',
                         _s({"provider": {"type": "string", "enum": ["polyhaven", "ambientcg"]}, "id": STR, "purpose": STR, "resolution": STR,
                             "coverage": STR}, ['provider', 'id', 'purpose']),
                         lambda a: _acquire(a), dict(readOnlyHint=False, destructiveHint=False, idempotentHint=True, openWorldHint=True)),
    'material_credits': ('Creators of the external materials, by asset (built files and recipes), with suggested credit lines; '
                         'unknown sources are errors. Optional review sheet (Markdown) under build/.',
                         _s({"asset": STR, "sheet": STR}),
                         lambda a: _opt(['material', 'credits'], '--asset', a.get('asset')) + (['--out', _out_path(a['sheet'])] if a.get('sheet') else []), RO),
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


def _acquire(a):
    if not str(a['purpose']).strip(): raise Refused('purpose is required: say what the material is for')
    argv = ['material', 'acquire', _id(a['provider']), _id(a['id']), '--purpose', str(a['purpose'])]
    _opt(argv, '--resolution', a.get('resolution') and _id(a['resolution']))
    _opt(argv, '--coverage', a.get('coverage'))
    return argv


def _review(a):
    st = a.get('state')
    if st in APPROVAL_STATES: raise Refused('%s is a creator decision: ask the creator; agents record up to visual_review_required' % st)
    argv = ['workspace', 'review', _id(a['id']), _id(a['piece']), '--by', 'agent']
    for flag, k in (('--gate', 'gate'), ('--state', 'state'), ('--notes', 'notes')):
        _opt(argv, flag, a.get(k))
    return argv


class Cancelled(Exception):
    pass


def _child(argv):
    """The command line of one call (a hook for tests)."""
    return [sys.executable, '-B', TOOL] + argv


def check(name, args):
    """Validate a call and give its yd-asset arguments (raises Refused)."""
    if name not in TOOLS: raise Refused('unknown tool %r' % name)
    desc, schema, build, _ = TOOLS[name]
    extra = set(args) - set(schema['properties'])
    if extra: raise Refused('unknown arguments: %s' % ', '.join(sorted(extra)))
    missing = [k for k in schema['required'] if k not in args]
    if missing: raise Refused('missing arguments: %s' % ', '.join(missing))
    return build(args) + ['--json']


def call(name, args, progress=None, cancel=None):
    """Run one tool in a child process -> (structured result dict, is_error). progress(message) is called for each log
    line and every HEARTBEAT_S seconds; cancel is a threading.Event that stops the child (raises Cancelled)."""
    argv = check(name, args)
    env = dict(os.environ, YD_PROGRESS='1', PYTHONDONTWRITEBYTECODE='1')
    t0 = time.time()
    p = subprocess.Popen(_child(argv), cwd=REPO, env=env, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                         stderr=subprocess.PIPE, text=True, start_new_session=True)
    tail, last = [], [time.time()]

    def read_err():
        for line in p.stderr:
            line = line.rstrip()
            if not line: continue
            tail.append(line); del tail[:-60]
            last[0] = time.time()
            if progress: progress(line[:300])
    out = []
    te = threading.Thread(target=read_err, daemon=True); te.start()
    to = threading.Thread(target=lambda: out.append(p.stdout.read()), daemon=True); to.start()
    while p.poll() is None:
        if cancel is not None and cancel.wait(0.2):
            try: os.killpg(p.pid, signal.SIGTERM)
            except ProcessLookupError: pass
            try: p.wait(10)
            except subprocess.TimeoutExpired: os.killpg(p.pid, signal.SIGKILL); p.wait()
            raise Cancelled(name)
        if cancel is None: time.sleep(0.2)
        if progress and time.time() - last[0] >= HEARTBEAT_S:
            last[0] = time.time(); progress('%s running, %.0f s' % (name, time.time() - t0))
    to.join(); te.join(5)
    text = (out[0] if out else '').strip()
    try: result = json.loads(text) if text else None
    except ValueError: result = None
    status = p.returncode
    shown = ['yd-asset'] + [os.path.relpath(x, REPO) if isinstance(x, str) and x.startswith(REPO + os.sep) else x for x in argv]
    res = dict(command=' '.join(shown), exit_status=status, seconds=round(time.time() - t0, 2),
               result=result if result is not None else text, log='\n'.join(tail)[-4000:] or None)
    return res, status >= 2 or status < 0


class Session:
    """One client: replies and notifications go through one lock; each tools/call runs on its own thread."""
    def __init__(self, out):
        self.out, self.lock, self.running = out, threading.Lock(), {}

    def send(self, msg):
        with self.lock:
            self.out.write(json.dumps(msg) + '\n'); self.out.flush()

    def reply(self, mid, result=None, error=None):
        msg = dict(jsonrpc='2.0', id=mid)
        if error is not None: msg['error'] = error
        else: msg['result'] = result
        self.send(msg)

    def _run(self, mid, params, cancel):
        token = (params.get('_meta') or {}).get('progressToken')
        n = [0]
        def progress(message):
            if token is None: return
            n[0] += 1
            self.send(dict(jsonrpc='2.0', method='notifications/progress', params=dict(progressToken=token, progress=n[0], message=message)))
        try:
            res, bad = call(params.get('name'), params.get('arguments') or {}, progress, cancel)
            self.reply(mid, dict(content=[dict(type='text', text=json.dumps(res))], structuredContent=res, isError=bad))
        except Cancelled:
            pass                                   # a cancelled request is not answered
        except Refused as e:
            self.reply(mid, dict(content=[dict(type='text', text='refused: %s' % e)], isError=True))
        except Exception as e:                     # a tool failure is a result the agent can read, not a protocol error
            self.reply(mid, dict(content=[dict(type='text', text='%s: %s' % (type(e).__name__, e))], isError=True))
        finally:
            self.running.pop(mid, None)

    def handle(self, msg):
        mid, method, params = msg.get('id'), msg.get('method'), msg.get('params') or {}
        if method == 'notifications/cancelled':
            ev = self.running.get(params.get('requestId'))
            if ev is not None: ev.set()
            return
        if mid is None: return                    # other notifications (initialized): nothing to answer
        if method == 'initialize':
            want = params.get('protocolVersion')
            return self.reply(mid, dict(protocolVersion=want if want in VERSIONS else VERSIONS[-1], capabilities=dict(tools=dict(listChanged=False)),
                                        serverInfo=dict(name=NAME, version=VERSION),
                                        instructions='YDecision authoring: workspaces, validation, UV and bake checks, catalogue, materials, '
                                                     'Vulkan pictures. Long tools report progress when given a progressToken and can be cancelled. '
                                                     'The live Blender scene is Blender MCP\'s; production approval is the creator\'s.'))
        if method == 'ping': return self.reply(mid, {})
        if method == 'tools/list':
            return self.reply(mid, dict(tools=[dict(name=n, description=d, inputSchema=s, annotations=an) for n, (d, s, _, an) in TOOLS.items()]))
        if method == 'tools/call':
            ev = threading.Event(); self.running[mid] = ev
            threading.Thread(target=self._run, args=(mid, params, ev), daemon=True).start()
            return
        return self.reply(mid, error=dict(code=-32601, message='method not found: %s' % method))

    def wait(self, timeout=None):
        t0 = time.time()
        while self.running and (timeout is None or time.time() - t0 < timeout): time.sleep(0.05)


def serve(inp=None, out=None):
    if out is None:
        out = os.fdopen(os.dup(1), 'w')      # the protocol's own copy of stdout ...
        os.dup2(2, 1)                        # ... and anything else written to fd 1 goes to stderr
        sys.stdout = sys.stderr
    sess = Session(out)
    for line in (inp or sys.stdin):
        line = line.strip()
        if not line: continue
        try: msg = json.loads(line)
        except ValueError:
            sess.reply(None, error=dict(code=-32700, message='parse error')); continue
        sess.handle(msg)
    sess.wait()                              # input closed: let running calls answer before leaving
    return 0
