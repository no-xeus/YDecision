# Blender integration

Blender is an optional authoring backend. The engine, `yd-asset build` and CTest work without it; tests that need it skip
when no Blender is found (`YD_BLENDER` or `blender` on the PATH). Nothing in an automated build starts an interactive
Blender.

Two ways in, one set of modules (`asset/blender/ydb`):

* **Headless**: `yd-asset workspace build|capture|analyse|figure` runs
  `blender -b --factory-startup --python-exit-code 1 -P asset/blender/author.py -- JOB.json`. The scene is rebuilt from the
  workspace scripts every time, so a result never depends on what was open.
* **Live (MCP)**: an agent drives the user's own Blender through the upstream Blender MCP server. In each
  `execute_blender_code` call: `import sys; sys.path.insert(0, '<repo>/asset/blender'); import ydb` (names do not persist
  between calls), then `ws = ydb.workspace.open('<repo>/asset/workspaces/<id>')`. The live workspace gets its own scene
  `ydws.<id>`; the user's other scenes are left alone. Keep an edit with `ydb.workspace.op(ws, 'name', code, note=...)`: it
  writes `scripts/NNN_name.py`, adds it to `workspace.json` and journals what changed. Edits not kept as a script are lost
  at the next rebuild, by design.

## Tested versions

| | Version |
|---|---|
| Blender | 5.0.0 |
| MCP server | `mcp-for-blender` 2.6.7 (PyPI, GPL-3.0-or-later), run with `uvx` |
| Add-on | `blender_mcp.py` 2.9 (protocol 22), in `~/.config/blender/5.0/scripts/addons/` |
| glTF I/O | Khronos glTF Blender I/O 5.0.21 (bundled) |

## Setup

Claude Code: the repository's `.mcp.json` defines the `blender` server pinned to 2.6.7 with telemetry and update checks
off and the connection on localhost. Claude Code asks once before using a project server. A user-level entry (in
`~/.claude.json` on this machine: `uvx mcp-for-blender`, **unpinned, no environment**) takes the same name; change it
to the pinned form below or remove it so that the project entry is the one used:

```json
"blender": {"type": "stdio", "command": "uvx", "args": ["mcp-for-blender==2.6.7"],
            "env": {"BLENDER_HOST": "localhost", "BLENDER_PORT": "9876", "DISABLE_TELEMETRY": "true",
                    "BLENDER_MCP_DISABLE_TELEMETRY": "true", "BLENDERMCP_NO_UPDATE_CHECK": "1"}}
```

Codex: the same command and environment in `~/.codex/config.toml`:

```toml
[mcp_servers.blender]
command = "uvx"
args = ["mcp-for-blender==2.6.7"]
env = { BLENDER_HOST = "localhost", BLENDER_PORT = "9876", DISABLE_TELEMETRY = "true", BLENDER_MCP_DISABLE_TELEMETRY = "true", BLENDERMCP_NO_UPDATE_CHECK = "1" }
```

In Blender: enable the add-on, open the sidebar tab, start the server. Leave Poly Haven, Sketchfab, Poly Pizza and the
generators off: materials come through `yd-asset material` (manifests, hashes, licences), not through the add-on.

## Security

* The add-on listens on localhost; remote connections need its `allow_remote_connections` preference, which stays off.
  Do not forward port 9876.
* `execute_blender_code` runs arbitrary Python in Blender with the user's rights. It is a local tool for the person at the
  machine. `BLENDER_MCP_SAFE_MODE=1` restricts it to an AST allowlist, which also blocks `ydb` (imports); use it when an
  untrusted prompt could reach the agent.
* Telemetry: switched off with the server tool `disable_telemetry` (done 2026-12-17) and the environment above. The
  server still reports minimal anonymous usage counts by its own description; screenshots are not uploaded (`look` returns
  images to the conversation only). Cloud renders and generators cost money and send the scene out: never without asking.
* Private references and project assets are not sent to external services. Reference pictures stay where they are;
  workspaces store their hash, not the picture.

## What a script can rely on

Names injected into workspace scripts: `bpy, bmesh, np, ydb, ws, piece(name), material(name, colour, rough, metal),
landmark(name, ship_xyz), socket(name, ship_xyz, forward), ship(x, y, z)` (ship to Blender). Objects belong in
`piece.<name>` collections. `yd_detail='high'` objects export as the piece's high-poly bake source.

Known Blender behaviour the modules work round (each found while building them):

* `bmesh.ops.extrude_face_region` keeps the original faces: delete them with context `FACES` (not `FACES_ONLY`, which leaves wire edges).
* `bmesh.ops.inset_region` skips a region's outline where it is an open mesh edge unless `use_boundary=True`.
* New vertices from an extrude have no normal until `bm.normal_update()`.
* Object matrices and evaluated meshes are stale until `view_layer.update()`.
* Face order in an exported GLB can change between runs of the same script; compare geometry (`ydb.workspace.glb_digest`), not bytes.
* EEVEE renders headless in 5.0; Standard view transform keeps clay values readable (about 0.5 sRGB under the studio lights).
