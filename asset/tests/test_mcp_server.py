"""The authoring MCP server (yda.mcp_server) over a real stdio pipe: handshake, tools, results, refusals."""
import json, os, subprocess, sys, unittest

HERE = os.path.dirname(os.path.abspath(__file__))
TOOL = os.path.join(HERE, '..', 'yd-asset')


def session(*msgs):
    lines = '\n'.join(json.dumps(m) for m in msgs) + '\n'
    p = subprocess.run([sys.executable, '-B', TOOL, 'mcp'], input=lines, capture_output=True, text=True, timeout=600)
    out = [json.loads(l) for l in p.stdout.splitlines() if l.strip()]   # every stdout line must be JSON-RPC
    return {m.get('id'): m for m in out}


INIT = {"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "test", "version": "0"}}}
READY = {"jsonrpc": "2.0", "method": "notifications/initialized"}


def call(i, name, **args): return {"jsonrpc": "2.0", "id": i, "method": "tools/call", "params": {"name": name, "arguments": args}}


class Server(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.r = session(INIT, READY, {"jsonrpc": "2.0", "id": 2, "method": "tools/list"},
                        call(3, 'capabilities'), call(4, 'validate', file='/etc/passwd'),
                        call(5, 'workspace_review', id='industrial_door', piece='door_leaf', state='production_approved'),
                        call(6, 'component_search', query='toggle switch', limit=2), call(7, 'no_such_tool'),
                        call(8, 'validate', file='asset/tests/fixture.json', extra=1),
                        {"jsonrpc": "2.0", "id": 9, "method": "resources/list"})

    def test_handshake(self):
        r = self.r[1]['result']
        self.assertEqual(r['protocolVersion'], '2025-06-18')
        self.assertIn('tools', r['capabilities'])
        self.assertNotIn(None, self.r)                       # the notification got no answer

    def test_tools_listed_with_schemas(self):
        tools = {t['name']: t for t in self.r[2]['result']['tools']}
        for n in ('validate', 'uv_report', 'bakecheck', 'workspace_build', 'component_search', 'workspace_review'):
            self.assertIn(n, tools)
            self.assertEqual(tools[n]['inputSchema']['type'], 'object')
        self.assertTrue(tools['material_search']['annotations']['openWorldHint'])
        self.assertTrue(tools['validate']['annotations']['readOnlyHint'])
        self.assertFalse(any('shell' in n or 'python' in n or 'exec' in n for n in tools))

    def test_results_are_the_cli(self):
        sc = self.r[3]['result']['structuredContent']
        self.assertEqual(sc['command'], 'yd-asset capabilities --json')
        self.assertIn('operations', json.dumps(sc['result']))
        s = self.r[6]['result']
        self.assertFalse(s['isError'], s)
        self.assertEqual(s['structuredContent']['command'], 'yd-asset component search toggle switch --limit 2 --json')
        self.assertTrue(s['structuredContent']['result']['result'])        # the catalogue answered

    def test_refusals(self):
        for i, word in ((4, 'outside the repository'), (5, 'creator decision'), (7, 'unknown tool'), (8, 'unknown arguments')):
            r = self.r[i]['result']
            self.assertTrue(r['isError']); self.assertIn(word, r['content'][0]['text'])

    def test_unknown_method(self):
        self.assertEqual(self.r[9]['error']['code'], -32601)



class LongCalls(unittest.TestCase):
    """Concurrency, progress and cancellation, in-process with a stand-in for a slow build (mcp_server._child)."""
    FAKE = r'''
import os, sys, time, json
open(sys.argv[1], 'w').write(str(os.getpid()))
lines, pause = int(sys.argv[2]), float(sys.argv[3])
for k in range(lines):
    print('step %d of %d' % (k + 1, lines), file=sys.stderr, flush=True); time.sleep(pause)
time.sleep(float(sys.argv[4]))
print(json.dumps({"ok": True, "steps": lines}))
'''

    def setUp(self):
        sys.path.insert(0, os.path.join(HERE, '..'))
        import tempfile, threading
        from yda import mcp_server as S
        self.S, self.tmp = S, tempfile.TemporaryDirectory()
        self.fake = os.path.join(self.tmp.name, 'fake.py'); open(self.fake, 'w').write(self.FAKE)
        self.saved = (S._child, dict(S.TOOLS), S.HEARTBEAT_S)
        S.TOOLS['slow'] = ('test', S._s({"lines": INT_S, "pause": NUM_S, "quiet": NUM_S, "pidfile": STR_S}, ['pidfile']),
                           lambda a: [a['pidfile'], str(a.get('lines', 3)), str(a.get('pause', 0.2)), str(a.get('quiet', 0))], S.RO)
        S._child = lambda argv: [sys.executable, '-B', self.fake] + [x for x in argv if x != '--json']
        S.HEARTBEAT_S = 0.3
        r, w = os.pipe(); self.w = os.fdopen(w, 'w'); inp = os.fdopen(r)
        self.lines, self.lock = [], threading.Lock()
        test = self

        class Out:
            def write(self, s):
                with test.lock: test.lines.extend(json.loads(x) for x in s.splitlines() if x.strip())
            def flush(self): pass
        self.th = threading.Thread(target=S.serve, args=(inp, Out()), daemon=True); self.th.start()

    def tearDown(self):
        S = self.S; S._child, tools, S.HEARTBEAT_S = self.saved[0], self.saved[1], self.saved[2]
        S.TOOLS.clear(); S.TOOLS.update(tools)
        try: self.w.close()
        except OSError: pass
        self.th.join(10); self.tmp.cleanup()

    def send(self, m): self.w.write(json.dumps(m) + '\n'); self.w.flush()

    def wait_for(self, pred, timeout=20):
        import time
        t0 = time.time()
        while time.time() - t0 < timeout:
            with self.lock:
                got = [m for m in self.lines if pred(m)]
            if got: return got
            time.sleep(0.05)
        return []

    def slow(self, i, token=None, **a):
        m = call(i, 'slow', pidfile=os.path.join(self.tmp.name, 'pid%d' % i), **a)
        if token: m['params']['_meta'] = {"progressToken": token}
        return m

    def test_ping_answered_during_a_long_call_with_progress(self):
        self.send(self.slow(10, token='t', lines=4, pause=0.3))
        self.send({"jsonrpc": "2.0", "id": 11, "method": "ping"})
        self.assertTrue(self.wait_for(lambda m: m.get('id') == 10))
        order = [m.get('id') for m in self.lines if m.get('id') in (10, 11)]
        self.assertEqual(order, [11, 10])                          # the ping did not wait for the build
        prog = [m['params'] for m in self.lines if m.get('method') == 'notifications/progress']
        self.assertGreaterEqual(len(prog), 4)
        self.assertTrue(all(p['progressToken'] == 't' for p in prog))
        self.assertEqual([p['progress'] for p in prog], sorted(set(p['progress'] for p in prog)))   # increasing
        self.assertIn('step 4 of 4', [p['message'] for p in prog])
        res = next(m for m in self.lines if m.get('id') == 10)['result']['structuredContent']
        self.assertEqual(res['result'], {"ok": True, "steps": 4})

    def test_heartbeat_while_silent(self):
        self.send(self.slow(20, token='h', lines=0, quiet=1.2))
        self.assertTrue(self.wait_for(lambda m: m.get('id') == 20))
        msgs = [m['params']['message'] for m in self.lines if m.get('method') == 'notifications/progress']
        self.assertTrue(any('running' in x for x in msgs), msgs)

    def test_no_progress_without_token(self):
        self.send(self.slow(30, lines=3, pause=0.05))
        self.assertTrue(self.wait_for(lambda m: m.get('id') == 30))
        self.assertFalse([m for m in self.lines if m.get('method') == 'notifications/progress'])

    def test_cancel_stops_the_child(self):
        import time
        self.send(self.slow(40, token='c', lines=1, pause=0.1, quiet=60))
        self.assertTrue(self.wait_for(lambda m: m.get('method') == 'notifications/progress'))
        pid = int(open(os.path.join(self.tmp.name, 'pid40')).read())
        self.send({"jsonrpc": "2.0", "method": "notifications/cancelled", "params": {"requestId": 40, "reason": "test"}})
        t0 = time.time()
        while time.time() - t0 < 10:
            try: os.kill(pid, 0); time.sleep(0.1)
            except ProcessLookupError: break
        with self.assertRaises(ProcessLookupError): os.kill(pid, 0)
        self.send({"jsonrpc": "2.0", "id": 41, "method": "ping"})
        self.assertTrue(self.wait_for(lambda m: m.get('id') == 41))
        self.assertFalse([m for m in self.lines if m.get('id') == 40])   # a cancelled request gets no answer


INT_S, NUM_S, STR_S = {"type": "integer"}, {"type": "number"}, {"type": "string"}


if __name__ == '__main__':
    unittest.main()
