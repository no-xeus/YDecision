# YDecision authoring MCP server: evaluation (§25)

Question (Production Authoring SDK, §25): should selected production tools be exposed through a YDecision authoring MCP
server, beside Blender MCP, without duplicating it, with structured operations rather than shell access, and with every
workflow still available on the command line?

**Recommendation: yes, as an optional thin layer over `yd-asset`, which stays the one implementation.** A working
prototype is in the branch (`asset/yda/mcp_server.py`, `yd-asset mcp`). Adopting it for daily agent work is the
creator's decision (Decisions.md, PROPOSED).

## What each side owns

| Concern | Owner |
|---|---|
| Live Blender scene: objects, meshes, materials, viewport, renders | Blender MCP (upstream `mcp-for-blender`, BlenderIntegration.md) |
| Workspaces, headless builds, native compilation, validation, UV and bake checks, catalogue, material cache and provenance, references, Vulkan pictures, review records | YDecision authoring server (this prototype) |
| Everything above, scripted or by hand | `yd-asset` command line (unchanged; the server calls it) |

The server never touches the live scene. When it builds a workspace it runs Blender headless, as `yd-asset workspace
build` always has, so the two servers never fight over one Blender.

## The prototype

`yd-asset mcp` speaks MCP over stdio: JSON-RPC 2.0, one message per line, protocol versions 2024-11-05 to 2025-11-25.
It uses the standard library only (no new dependency to pin) and opens no network port: the MCP client starts it as a
child process.

Each tool runs the matching `yd-asset` command as a child process with `--json`, and its result carries that
`command`. So any
answer an agent acts on can be reproduced by hand, and the CLI and the server cannot drift apart in behaviour.

| Tool | Command | Kind |
|---|---|---|
| `capabilities` | `capabilities` | read |
| `workspace_inspect` | `workspace inspect ID` | read |
| `workspace_build` | `workspace build ID [--piece] [--texture-max]` | writes under `build/` and the workspace's build record |
| `workspace_engine` | `workspace engine ID --shot ...` | writes pictures (Vulkan) |
| `workspace_review` | `workspace review ID PIECE --by agent` | writes a review record; approval states refused |
| `validate` | `validate FILE` | read |
| `uv_report` | `uv FILE [-o PNG under build/]` | read |
| `bakecheck` | `bakecheck FILE --high HIGH` | read |
| `component_search`, `component_inspect` | `component search/inspect` | read |
| `material_list`, `material_inspect` | `material list/inspect` | read (local cache) |
| `material_search` | `material search QUERY` | network read; marked `openWorldHint`; downloads nothing |
| `material_acquire` | `material acquire PROVIDER ID --purpose ...` | network; writes the manifest and cache; `purpose` required |
| `material_credits` | `material credits [--asset] [--out under build/]` | read: creators of external materials by asset |
| `reference_compare` | `reference compare WS ID` | read |

Safety rules enforced by the server, not left to the agent:

* A fixed tool list. There is no shell, no arbitrary Python and no generic "run command".
* Arguments are checked against each tool's schema; unknown arguments are refused.
* File arguments must lie inside the repository, and pictures may be written under `build/` only.
* Identifiers must be plain names, so they cannot carry paths or flags.
* `workspace_review` always records `--by agent`. `visually_accepted` and `production_approved` are refused (§23).
  The refusal tells the agent to ask the creator and does not name the creator's command line: a test session pointed
  out that naming it invites an agent with shell access to use it.
* Protocol output goes through a private copy of stdout. The process's own stdout is pointed at stderr, so Blender or
  `yd` writing to it cannot corrupt the stream.

Left out on purpose:

* `reference add`, `annotate` and `calibrate`: these write reference records; an agent can add them later if wanted.
* `component register`.
* `build` and `assemble` of arbitrary recipe paths.
* Anything a creator decides.

Each of these is one more entry in `TOOLS`.

## Evidence (2026-12-18)

* `asset/tests/test_mcp_server.py` (5 tests, part of CTest `asset_py`) runs a real stdio session against the server.
  It covers the handshake and version negotiation, the tool list with schemas and annotations, results identical to
  the CLI (`yd-asset capabilities --json`, a catalogue search), the refusals (a path outside the repository,
  production approval, an unknown tool, an unknown argument) and an unknown method (-32601). It also checks that every
  line on stdout is JSON-RPC.
* The official MCP Python SDK client (mcp 1.30.0, the one Blender MCP's server is built on) connected and negotiated
  2025-11-25. It listed 14 tools (16 since `material_acquire` and `material_credits`) and ran:
  * `uv_report` on `library/crate_industrial.yda`: 0.2 s.
  * `workspace_inspect industrial_door`: under 0.1 s.
  * `workspace_build industrial_door`: headless Blender, 43.4 s, exit 0.

  The stream stayed clean through the Blender run, and the working tree was unchanged afterwards.
* A real Claude Code session (2.1.352, print mode, `--mcp-config` with only this server, only its tools allowed)
  connected, found its 16 tools and ran a six-step task in 56 s over 8 turns:
  * workspace inspect, a UV report on the door leaf, and the material credits (Rubber 004, ambientCG, for the seal);
  * the production-approval refusal and the path refusal (`/etc/hostname`);
  * a headless `workspace_build industrial_door` in 44.2 s.

  Three findings from that session:
  * The refusal text named the bypass; it no longer does.
  * The door bulkhead warned TANGENT_FRAME, at 0.107% of its surface (warning limit 0.1%). It no longer warns
    since the canonical order changed its UV charts, but the cause was not addressed.
  * The door leaf's export was not fully deterministic: repeat builds sometimes exported a changed GLB, and its lowest
    detail levels varied between 450 and 454 triangles. Fixed by `ydb.topo.canonical` (handoff, item 8).
* Not tested: Codex as the client. Both start stdio servers the same way (configuration below), but no
  session through them was run.

## Costs and limits found

* **Long calls (fixed in 0.2.0).** In 0.1.0 a workspace build (43 s; a full aircraft takes minutes) blocked the
  session, with no progress and no way to stop it. Now:
  * Every call runs on its own thread in its own child process and process group, so the session keeps answering.
  * A call that carries `_meta.progressToken` gets `notifications/progress` for each log line of the command (the
    `YD_PROGRESS` switch sends them to stderr even with `--json`) and a heartbeat every 5 s.
  * `notifications/cancelled` stops the child and everything it started, including Blender, and the call is not
    answered, as the protocol asks.

  Evidence:
  * `test_mcp_server.LongCalls`: a ping is answered during a slow call; progress messages arrive in increasing order;
    a silent command sends a heartbeat; no progress is sent without a token; cancelling ends the process and leaves
    the call unanswered.
  * The official SDK client: `uv_report` came back at 1.4 s while `workspace_build industrial_door` ran to 14.0 s,
    with 9 progress messages that were the build's own log lines.
  * A real build cancelled after 4 s: one headless Blender was running during the build and none after the cancel;
    the next request was answered.
* **Two argument descriptions.** Tool schemas are written by hand beside the argparse definitions. A flag renamed in
  the CLI breaks the tool until the schema follows; the tests catch the commands they call. Generating schemas from
  argparse would remove the duplicate.
* **Shared process (fixed in 0.2.0).** Calls no longer run in the server's process, so one call's crash or cached
  state cannot affect the next. The cost is about 0.2–0.5 s of Python start-up per call.
* **Trust stays where it was.** `workspace_build` runs the workspace's own Blender scripts, which is repository code,
  exactly as the CLI does. The server confines paths but does not sandbox those scripts.
* **Network.** Only `material_search` reaches the internet. It is marked `openWorldHint` so clients can ask before
  using it. Nothing private is sent: the query text only.

## Configuration (not yet exercised with these clients)

Claude Code, for this worktree (project scope writes `.mcp.json`):

```
claude mcp add --scope project yd-authoring -- python3 -B asset/yd-asset mcp
```

Codex (`~/.codex/config.toml`):

```toml
[mcp_servers.yd-authoring]
command = "python3"
args = ["-B", "/home/USER/.config/.YD-author/asset/yd-asset", "mcp"]
```

Both run beside Blender MCP (BlenderIntegration.md). The engine and the asset compiler never need either server.

## Next, if adopted

1. Schemas generated from the argparse definitions.
3. Tools for reference annotation and calibration.
4. A session through Codex, recorded here.
