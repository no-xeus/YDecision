# Visual acceptance

A technically valid asset is not a good-looking one. Tools say what they can measure; people (or an agent that has looked
at the pictures) say whether it looks right; the creator approves production.

## States

| State | Set by | Means |
|---|---|---|
| `unreviewed` | default | Nothing checked |
| `work_in_progress` | tools, people | Known not finished, or a native build failed |
| `technically_validated` | tools (`workspace build`) | `yda.build` checks pass (warnings allowed) and no placeholder materials |
| `visual_review_required` | people, agents | Ready to be looked at; pictures attached |
| `visually_accepted` | a person, or an agent that inspected the images | Looks right at the distances that matter; never with placeholder materials; never by a tool |
| `production_approved` | the creator only (`--by creator`) | Ships |

Tools move a piece only among the first three. A failed native build after visual review sends it back to
`work_in_progress` with a note. `yd-asset workspace review` keeps every decision with time, author, notes and evidence
files in `workspace.json`.

## Gates

| Gate | Question | Evidence |
|---|---|---|
| A · Scale | Right size against the body and the references? | `workspace figure` (eye, reach), `analyse --dimensions`, reference landmark errors in metres |
| B · Primary form | Silhouette and big masses right from all sides? | orthographic clay and silhouette captures; `reference compare` IoU per region |
| C · Secondary geometry | Panel lines, transitions, chines, frames read correctly? | three-quarter clay, zebra and curvature captures |
| D · Close-up geometry | Edges, fasteners, seals hold up at arm's length? | `--focus` captures at 0.2–0.5 m spans, wireframe |
| E · Materials | Materials physically plausible and right for the part? | material captures, albedo/roughness/metallic modes, Vulkan captures |
| F · Native integration | `.yda` builds, streams, shades and shadows in the engine as in Blender? | `yd-asset build` report, Vulkan captures (`--asset-assembly`, `--craft-inspect`) |
| G · Functional integration | Joints, controls, sockets, damage regions work in the game? | engine checks of the bound systems |

## What each renderer can show

* **Blender studio** (`ydb.studio`): geometry truth: clay, zebra, curvature, silhouettes with recorded cameras. Its
  materials are Blender's, not the engine's.
* **CPU sheet** (`yd-asset views`): the compiled `.yda`, colour and roughness at up to 512 px, **vertex normals only**: normal
  maps, quilting, weave relief and glazing texture do not show. Good for layout, albedo and scale, not for gate E.
* **Vulkan** (`./build/yd --asset-assembly MANIFEST OUT`, `--craft-inspect`): the real shading. Its assembly camera is fixed
  (an overview and one eye view near the first instance); close material judgement needs a nearer camera (open item).

Gate E needs Vulkan pictures. Report Vulkan, art and performance results separately.
