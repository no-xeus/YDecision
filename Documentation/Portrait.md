# Portrait: the scanned benchmark head · 2026-12-15

One head made from a licensed scan instead of by rule, drawn by the engine in place of the `Face` and `Hair` slots of any Look
with `scanned` set (the checkbox "scanned head (benchmark)" under Who you are, or `portrait	scan` in a Look file). Body,
clothes, rig, motions and every existing face stay as they were. Saves without the line keep the generated head.

The scan shows a real person, Lee Perry-Smith, who released it under CC BY 3.0. It is a **benchmark of rendering and pipeline
quality, not a game character**: shipping characters need their own identities (see Proposals), and the credit in CREDITS.md
must travel with the game.

## Why the old faces looked artificial

Measured on the existing pipeline (models/person.py → body.mesh → fit.py, shaders/suit.frag, portrait.glsl):

|Cause|Evidence|
|---|---|
|No surface information but one colour per vertex|32-byte vertex without UVs or tangents; no texture file in the pipeline. Pores, brows, iris and stitches are sines and noise in shaders.|
|Polygon count was never the limit|152k triangles per head, 230–315k per hair, 57k for a work top. Smooth MakeHuman shapes carry no anatomy finer than a centimetre.|
|Roughness and albedo are uniform|See the roughness and albedo passes in build/portrait-compare-passes.jpg (top row).|
|Hair is opaque tubes 2–4 mm thick|Reads as plastic strands or a helmet; no transmission, no root-to-tip variation.|
|Eyes are painted spheres|No refraction, no cornea, no lid shadow, no moisture.|
|Clothing is offset body surface|Inflated jacket, pinched pockets: there is no garment construction, only a fitted shell (unchanged by this work).|

The offline render in Cycles of the new asset (models/portrait/, kept in build/portrait) read as a real person before any engine
work, so the old result was limited first by the assets. The engine then needed textures, strands and the shading below.

## Pipeline (models/portrait/, run in this order)

|Step|What|Output (build/portrait)|
|---|---|---|
|fit_scan.py (Blender)|Registers USC-ICT FaceKit topology (26,719 vertices, 100 identity modes) to the scan: landmarks, similarity, PCA, ICP, landmark bend, free fit. Mean residual 0.31 mm on 10,607 points.|fitted.npz|
|bake.py (Blender)|Subdivision, snap to scan (0.25 mm), blink, smile and brow shapes, chart transfer of colour and displacement to a 4096² face chart (0.072 mm/texel) and 2048² head chart, AO, thickness, curvature, eyeballs fitted to the lids, occlusion on the balls.|baked.npz, face.npz, back.npz|
|groom.py (Blender)|Strands grown along a direction field from guides, clumped, waved: 70,000 scalp hairs × 12 points, brows, stubble, fine down, lashes rooted on the visible lid edge.|groom.pkl|
|eye.py|Procedural 2048² eye chart: sclera with vessels, iris with fibres and relief, limbus.|eye.npy|
|pack.py|Into game space (eyes where other heads have them), neck narrowed under the collars, skin weights as `weigh()` in person.py, tangents, BC7 and BC5 compression with all mips (own NumPy encoder), white balance of the photographed albedo to measured fair skin, no stubble on lips.|models/portrait.bin (81 MB, LFS)|

Commands: `blender -b --factory-startup --python-exit-code 1 -P models/portrait/fit_scan.py -- build/sources build/portrait`, the same
for bake.py, then `... groom.py -- build/portrait`, `python3 models/portrait/eye.py build/portrait`,
`python3 models/portrait/pack.py build/portrait models/portrait.bin`. Sources go in build/sources (lpshq/lpshead.zip extracted in x/,
ict/repo). The packed file is checked in; rebaking is needed only to change the asset.

## Engine (src/portrait.*, shaders/face.*, eye.*, hair.*, head.glsl, lit.glsl, probe.glsl)

- Textures with mips uploaded once (`Gpu::make_picture`), BC7 sRGB/BC7/BC5, anisotropic sampling; bindings 16–24 of the shared set.
- Skin: pre-integrated diffusion by curvature with separate red, green and blue normals; shadow edge tinted red; transmission
  through ears and nostrils by the real depth in the head's shadow map; two-lobe GGX with cavity; roughness by region (oily
  T-zone, wet lips) widened by normal variance so it does not sparkle; micro relief below texel size up close.
- Eyes: own sphere with a corneal bulge; refraction into the iris plane; iris that gathers light on the side away from the lamp;
  occlusion by the lids baked per vertex; wet film; gaze and a small inward line of sight.
- Hair: every strand is a camera-facing ribbon expanded in the vertex shader, at least one pixel wide; coverage by stochastic
  sample masks (4× MSAA) uncorrelated between hairs; Marschner-type R/TT/TRT lobes; self-shadowing from a hair depth map;
  fewer, wider hairs with distance; stubble and down dropped when they could not be seen.
- Two extra shadow maps round the nearest scanned head (2048² head and clothes, 1024² hair).
- Blinks and glances (`Figure` → `Pose::mood`, `Pose::gaze`); blink, smile and brow shapes in the vertex shader.
- Not drawn in one's own first-person view; still casts shadows there. Works in world light (mode 9 "sun") and the studio.

## Studio and checks

`./build/yd --studio <folder> [--rig studio|overcast|indoor|night] --size 800x800 --validate` renders the same body with the old
head ("before") and the scan ("after"), with the same camera, light and exposure: front, three-quarter, profile, back, eye, skin,
hairline, mouth, clothing, body, sun, overcast, indoor, night, wireframe, normals, roughness, albedo, shadow, indirect, blink,
smile and glance, running. Rig surroundings are four CC0 Poly Haven HDRIs baked by tools/studio_probe.py into models/studio.bin
(the first rig is the previous probe, unchanged to 1e-7).

Results (RX 9070, RADV, 2026-12-15): all six CTest cases pass; studio and the 118 world shots without validation complaints;
generated characters in world shots look the same as before (pixel differences come from moving clouds).

|800×800 studio, front|Before|After|
|---|---|---|
|GPU ms|2.25|4.71 (1600×900: 2.46 → 4.99)|
|Draw calls for the person|46|64|
|Triangles for the person|1.32 M|2.45 M (86k skin, 27k eyes, rest hair ribbons)|
|Extra memory|–|~69 MB textures, 21 MB shadow maps, 13 MB buffers, resident while the program runs|

Comparison sheets: build/portrait-compare-faces.jpg, -light.jpg, -passes.jpg, -motion.jpg (top row before, bottom after).

## Limitations, honestly

- This is much closer to a photograph than before, but not indistinguishable from one. Weak points: the eye shading has no
  caustic or proper scattering in the sclera, there is a dark gap at the outer eye corners, hair has no multiple scattering
  beyond an approximation and no simulation, no expression set beyond blink, smile and brows, and the lips do not part.
- The head is a fixed identity and a real person's likeness; it fits only the default body proportions; the `features` sliders
  do not affect it.
- Clothing was not rebuilt: the inflated jacket and pinched pockets remain, and the turtleneck opening is wider than any neck.
- The 81 MB asset is embedded in the executable and held in video memory even when nobody wears it.
- No TAA; hair relies on 4× MSAA and noise. LOD is by strand count only; skin has one level.

## Evaluated libraries

fastgltf, meshoptimizer and KTX-Software were not added. The pipeline has one source format (Blender-side Python into a packed
binary), so a glTF loader would duplicate it; meshoptimizer would help for vertex cache order and LODs of further heads; KTX2 with
Basis would replace the NumPy BC7 encoder when many assets need compressing. Worth adding when the second asset arrives.
