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


if __name__ == '__main__':
    unittest.main()
