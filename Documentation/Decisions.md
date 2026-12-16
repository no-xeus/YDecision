# Decision register · 2026-12-14

|Status|Decision or question|Basis and consequence|
|---|---|---|
|CONFIRMED|One solar system, three inhabited planets, one complete world first|Keep current prototype labels provisional and exploration independent of story progress.|
|CONFIRMED|Both cameras represent one character. Broad reconstruction is commonplace.|Avoid inferring traits, vacuum tolerance or bonuses from visible parts.|
|CONFIRMED|IPF, IPFF and their two display colors|See Federation_IPFF.md.|
|CONFIRMED|Playable orbital maps, one elevator and faster station jumps|Schedule after the surface loop.|
|IMPLEMENTED|Custom C++20/Vulkan runtime, shared rig, named Look saves and resident dispatch|Preserve existing data and motion order.|
|IMPLEMENTED|Bound camera boom, guard degenerate headings, share draw visibility and palette, read CRLF names|CPU checks pass. Updated accessory bake awaits review.|
|PROPOSED|Repair yard to rail acceptance route and stable destination and objective IDs|Exercise the current delivery before introducing other mission types.|
|PROPOSED|Guide cast, gesture studies, fit measurements and three-arc shoulder motif|Visual tests only. Existing artwork does not lock the emblem.|
|UNDECIDED|Enclosed prototype identity, reconstruction biology and consciousness transfer|Leave narrative interpretation open.|
|UNDECIDED|Emblem, ideology, hierarchy, conflicts, station gravity and failed dispatch retry policy|Resolve before relying on them in authored content or save behavior.|
|DEFERRED|Planet and station architecture, additional world production and complex cloth|Wait for first-world and fit evidence.|
|DEPRECATED|The suit.mesh filename in the old motion header comment|The current build embeds body.mesh. No asset removed.|
|CONFIRMED|Interplanetary autopilot continues during cabin walks, sleep, repairs and passenger interactions|Creator-confirmed existing gameplay. See Spacecraft.md for checkout coverage.|
|CONFIRMED|Role-specific silhouettes, tangible cabins and state-driven instruments|Retain clear controls, readable HUD and consistent interior and exterior geometry.|
|IMPLEMENTED|Six existing display surfaces read live ship state|Display data only. No change to flight control or save formats.|
|PROPOSED|Current instrument arrangement, finishes and future seal and upholstery work|Dimensions, manufacturer identity and manual simulation depth remain open.|
|IMPLEMENTED|Generate fitted clothing and head refinements in the build tree|Preserve the authored mesh and rig. Use the original mesh when Python or NumPy is unavailable.|
|IMPLEMENTED|Shared facial parameters and eight body builds|Keep new fields optional for older player and resident descriptions.|
|IMPLEMENTED|Scanned benchmark head beside the generated ones, opt-in per Look (`portrait	scan`)|Old saves and all existing faces unchanged. Real person's likeness under CC BY 3.0: benchmark only. See Portrait.md.|
|IMPLEMENTED|Compressed textures with mips, strand hair and four studio light rigs|BC7/BC5 and anisotropy now required of the device. Studio rig 0 is the old probe.|
|PROPOSED|Own identities from FaceKit modes on the same textures, scanned or licensed assets for further characters, garments built as garments|Needs decisions on identity, likeness and budget before replacing generated residents.|
|IMPLEMENTED|Asset authoring framework in asset/: JSON recipes to validated `.yda` files with LODs, PBR textures, collision, metadata and previews, plus a standalone C++ reader|No runtime, shader or save change. NumPy required, Blender optional. CTest adds asset_fixture, asset, asset_py and asset_blender. See AssetAuthoring.md.|
|IMPLEMENTED|`.yda` in the game: hardened reader, src/assets streams groups coarse to fine within a VRAM budget and draws them in one indirect call per pipeline, src/proxy gives them Jolt bodies, F7 lays out the four benchmarks|Requested on feature/asset-authoring. Own descriptor set 2 beside the shared push block; Thing kind 7 is an asset's shadow box. No save, ship, figure, terrain or destruction change. CTest adds asset_damage, asset_stream and proxy. See AssetAuthoring.md.|
|PROPOSED|Move props and kit architecture in the first playable world to `.yda`|The path exists; what to author and where it stands is a content decision.|
|PROPOSED|Class budgets (hero/prop/kit/scatter texel density and triangle counts) as the art bar for environment assets|Project targets in the spirit of the visual goal, not measured from another game. Confirm before authoring content at scale.|
|UNDECIDED|Migrating models/ship.mesh and clothing to `.yda` (UVs, textures)|Would change formats the ship, figure and suit code read. Keep the existing paths until decided.|
|IMPLEMENTED|Asset identity by full content (BLAKE2b-128 digests in META, checked per group on read), shared texture cost charged once, descriptor sets recycled, dormant heads let go, arena relocation|A6.1 on feature/asset-authoring. Files before tool 1.1 stay readable and never share. `--asset-stream` exercises 388 distinct assets. No save, ship, figure, terrain or destruction change.|
|IMPLEMENTED|Asset imports (OBJ/MTL, glTF/GLB, and FBX, .blend and others through Blender), imported PBR materials and high-poly sources transferred per texel, content-addressed stage cache, assemblies of reusable components (`.yds` manifests with stable keys)|A6.2 on feature/asset-authoring. Recipes without these features build as before. Files from before tool 1.1 read and validate with a CONTENT warning. In the game, `place_assembly` and `--asset-assembly` use assemblies; F7 is unchanged.|
|PROPOSED|Use assemblies for first-world architecture and ship exteriors; give Fixed a scale|Examples exist (hull_section, spine, depot). What to author is a content decision. Scaled instances get no collision today.|
|IMPLEMENTED|Assets throw shadows from their meshes within a 64 m sun shadow map around the camera, received by every lit surface; box shadows (kind 7) remain beyond it and for sky occlusion|A6.3 on feature/asset-authoring. New binding 14 and frame fields; push block unchanged. 0.06–0.14 ms on the card in measured scenes. `yd-asset inspect` and SSIM and edge measures in `compare`; `--asset-diverse`.|
|PROPOSED|More than 256 distinct textured assets in one view (raise SETS), and shadow cascades beyond 64 m|Measured limit: with 384 distinct in view, 128 wait. Both change shared layouts or passes, so decide with the first-world content.|
