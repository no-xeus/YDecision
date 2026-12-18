# YD (working name)

A planet, its moon and a sun, from space down to the ground without a break. C++20 and Vulkan, no game engine.
So far: flying freely, walking on planet and moon, things that fall, roll and stack, a
ship to fly, land and walk about in, air, clouds and shadows of mountains, customizable people with recorded steps, and residents on both worlds. The Godot version is on the branch `main`.

    cmake -B build && cmake --build build -j
    ./build/yd                          # fly
    ctest --test-dir build              # checks, no graphics card needed
    ./build/yd --shots <folder>         # pictures of all places, no window
    ./build/yd --studio <folder> [--rig studio|overcast|indoor|night]   # old and scanned head side by side, see Documentation/Portrait.md
    ./build/yd --descent <folder>       # flies from space to the ground and measures it
    ./build/yd --asset-bench <folder>   # the benchmark assets: against their previews, close up, by the thousand
    ./build/yd --asset-stream <folder>  # hundreds of distinct assets streamed past (build them with `yd-asset family`)
    ./build/yd --asset-assembly <x.yds> <folder>   # an assembly (`cmake --build build --target assemblies`) on the ground
    ./build/yd --asset-diverse <folder> # distinct assets against instances, mesh shadows against boxes; `asset/yd-asset inspect <folder>`
    ./build/yd --shots <folder> --only combined   # the benchmark assets in the eight weather scenes, with frame-time tails
    ./build/yd --craft-bench <folder> [--craft-only <ship>]   # the four SDK benchmark ships in the engine: captures and timings

Needs clang or gcc, CMake, glslc and SDL3; the other libraries are fetched at the versions in `CMakeLists.txt`.
`--validate` checks every Vulkan call and needs the package `Vulkan-ValidationLayers`.

F changes between flying and walking. WASD move, Shift faster, Space jumps. Click holds the mouse, then throws a ball; the right
button throws a crate. B piles up crates, C clears, 1-8 places, F1 figures, F11 full screen, Esc frees the mouse, then quits.
F7 lays out the four benchmark assets in front of you (`cmake --build build --target assets` first; `--assets <folder>`
reads them from elsewhere), and F8 cycles their debug views: lit, albedo, normals, LODs, materials, texture levels.
Flying: Space / Ctrl up and down, Q E roll, wheel sets the speed, which also follows the height above the ground.

M opens the map: pick planet or moon, a place, ground, air or orbit, and how to arrive; the ship comes with all that is in it. Places can be
kept there under a name (`places.txt`, in `~/.local/share/yd/` on Linux). J calls the ship (places 4, 6, 7 and 8 bring it along);
aboard it turns an overturned ship upright.
E uses what is in reach: ramp, inner door, pilot's seat; or picks up what is light enough for hands, and puts it down.
T shows ship or person from outside; holding Alt on foot looks round the person from all sides.
On foot, press T for an outside view, F1 for the panel and Esc to free the mouse. Open **Who you are**.
A preset replaces the whole outfit. Changing the face preserves hair and complexion. Link left and right for paired edits. Dye the jacket, trousers and wrap separately or use Original to restore the fabric.
Undo switches between the last two saved looks. Changes save automatically to `person.txt` alongside `places.txt`.

Run `./build/yd --shots build/wardrobe --only wardrobe --size 640x720` to compare all ten presets from the front,
side and back and in portrait. The console lists the numbered PNGs. Use `--only "wardrobe front"` for front views alone.
See the [character and population plan](CHARACTER_PLAN.md) for the next milestones.
G draws the gravity gun: left holds and lets go, right throws or pushes, the wheel moves it nearer or further, R and the mouse turn it.
In the seat: WASD, Space and Ctrl push, the mouse is a stick that stays where it is put, Q E roll, wheel sets the top speed, X stands up,
I engines, C assist, G legs, O ramp, T view from outside, Alt look round, K breaks a thruster and mends it.

## Where things live

- `src/world`: bodies in metres and doubles, the sun at the origin. `Body::height` is the only source of terrain.
- `src/terrain`: the ground as six quadtrees of patches, made by worker threads; knows nothing about Vulkan.
- `src/camera`: flying, and not going through the ground.
- `src/sim`: gravity, things, the person. Jolt does the collisions, 120 steps a second.
- `src/ship`: shape, thrusters, wings and flight computer of the ship; knows nothing about Jolt or Vulkan. `src/sim` moves it.
- `src/moves`: recorded steps, searched for the one that fits best. `src/figure`: the person's whole body, from those and the place of the hands.
  `src/suit` draws it. `src/figure` only follows `src/sim` and never moves the person.
- `src/travel`: places, level ground, jumping there. `src/menu`: the map.
- `src/gpu`: device, window, memory. `src/renderer`: what is drawn, in which order. `shaders/`: how it looks.
- `src/sky`: what the card works out beside the triangles: air, shadows of mountains, clouds, exposure. `src/stones`: loose stones.
- `asset/`: the asset authoring tools (recipes in, `.yda` out) and `asset/runtime/`, the reader and streaming rules the game
  uses. `src/assets` streams and draws `.yda` files, `src/proxy` gives them Jolt collision, `src/yard` lays out the benchmarks.
  `asset/yd-asset ops` lists what a recipe can say; parts can import OBJ, glTF, FBX or .blend files, and
  `asset/yd-asset assemble` lays components out by sockets. See Documentation/AssetAuthoring.md.
- `src/craft/`, `craft/`, `tools/yd_craft.cpp`: the spacecraft SDK (CPU, no Vulkan): ship definitions, systems, flight,
  joints, damage, the ship compiler and plan pictures; `src/craft_jolt` puts a compiled interior in Jolt. `./build/yd-craft`
  with no arguments lists its commands (create, search, validate, inspect, compile, view, render, simulate, benchmark);
  `tools/craft_blender.py` builds a reference scene to model against. See Documentation/SpacecraftSDK.md.

## Rules that keep it precise

- Places are `dvec3`. Only differences from the camera become floats, just before they go to the card.
- Patches keep their vertices relative to their own centre.
- Jolt counts from an origin that follows the person, and stands them on the same triangles one sees.
- In space, 60 km and more above all ground, that origin flies along, so at 3 km/s only speeds against each other count.
- What is further than 60 km from the person waits without moving until they are back.
- Depth runs from 1 near to 0 at infinity.

## Gravity

`World::gravity`: GM / r2 of planet (9.81 m/s2 at its radius) and moon (1.62), on everything at every step, so orbits work. The sun's
pull is left out, since planet and moon do not move around it. `World::air`: 1.225 kg/m3 at the planet's
radius, thinner with height, none above 100 km and none on the moon. It slows everything that moves through it.
Shadows of things are exact, worked out per pixel for the nearest 48 (`shaders/light.glsl`); those of ship and ground are below.

## Light

- Air (`shaders/air.glsl`): three tables per body, made once at the start, then a march along every ray. It works from the ground, from space and from the moon.
- Shadows of mountains (`shaders/relief.*`): six maps around the camera, from 4 km across to most of the globe, one made per frame at most.
  Planet and moon do not turn, so a map stays good until one leaves it. `relief.comp` repeats `Body::height` on the card: **change both together**.
- Clouds (`shaders/clouds.*`): looked through at half size, settled over several frames. They shade the ground and can be flown through.
- Exposure (`shaders/meter.comp`) follows the brighter part of the picture; the slider under F1 comes on top.
- Open **F1 → Camera color** and free the mouse with Esc. Grade strength blends from the original film curve to the graded image. Warmth, saturation and shadow recovery adjust the image before the interface is drawn. Reset color restores the launch settings. These controls are session-only.
- Loose stones are decorative. They fade around site approaches. The repair yard and lunar post use marked slabs, the rail settlement has compacted wheel tracks and the transit district uses staggered paving. Each surface follows the existing terrain and collision height. The local axes come from `src/sites.cpp` and the materials from `shaders/terrain.frag`.

## The ship

Sixteen thrusters, each with a place, a direction and a most it can push; the wings, fins and sides push by speed, air and angle, and stall.
The computer turns what the pilot asks into thrust, as far as the thrusters reach. Too heavy, it stays on the ground; the moon lets it carry more.
Without assist the stick goes straight to the thrusters. Parked, the engines stay off until someone sits down.
What one sees is `models/ship.mesh`, built by `models/ship.py` (`blender -b --factory-startup -P models/ship.py`, then build again; Blender is only
needed to change it). What one bumps into are the boxes in `src/ship.cpp`: **change both together**. `src/hull` draws it and its shadow
(a map of 1 cm per point seen from the sun), `shaders/ship.*` hold paint, metal, glass and screens. The screens show live speed, terrain clearance, flight assist, engine switch, gear and inner door state. See Documentation/Spacecraft.md.
Inside is a second Jolt world in the axes of the ship, with its own 9.81 m/s2. People and things change worlds at the ramp.
Not there yet: damage, fuel, cabin air.

### SDK benchmark ships (Spacecraft SDK S6b/S9/S10)

Beside the legacy craft, which is unchanged, the info window's "Benchmark spacecraft (SDK)" section spawns any of the four test vessels:
`test_aircraft` (12 m), `test_tug` (22 m), `bench_hybrid_40` (40 m) and `bench_capital_400` (400 m). Each goes on the ground beside you
or in orbit with you at the helm, and can be saved to, or resumed from, its own `craft/<id>.state.json` in the pref folder. One SDK ship
exists at a time. What you see is **benchmark geometry** built by `tools/craft_assets.py` with yd-asset (`cmake --build build --target craft_assets`):
boxes for rooms, plating, stand-ins and parts that show scale, layout and streaming. It is not production art.
On foot: E on an exterior door opens it. Airlocks cycle; other sealed doors ask for a second E before they equalise. E in the open door boards
or leaves; E on a seat, helm or bed sits or sleeps; E on a part switches it on or off. R on a worn part replaces it, and R on a damaged region
patches and reconnects it; both take ship time. K is a test hit on the wall in front of you.
At the helm: W S throttle, mouse pitch and yaw, A D yaw, Q E roll, C assist, F flaps, G artificial gravity, J jump (moon and back), T outside view, X stand up.
The instruments read the ship's own state.
SDK ships hit trees: a trunk stops a light ship and a heavy one fells it (the ecology remembers the felled tree). From the ground beside a
small ship, E, R and K work on hull-mounted parts and damage too.

## The person

The F1 editor has eight builds and a torso length adjustment of up to 6.5 cm either way. Width changes affect the clothing
and body together. Height changes are visual, with fixed camera height, collisions and leg length. The seat uses the original
spine length. Helmets hide headwear, scarves and temple inserts. The seat stows wraps and the hip harness.

`models/body.py` runs `models/wardrobe.py` after baking the base cloth and lighting. To iterate on the later cuts, set
`YD_BASE_MESH` to an absolute output path such as `$PWD/build/base-body.mesh` when running Blender. Then use
`python3 models/wardrobe.py build/base-body.mesh models/body.mesh` with NumPy and rebuild. Keep the unextended input separate.

Characters combine living and mechanical parts. To regenerate the living parts, install MPFB and its system asset pack,
then run `blender -b -P models/person.py` before rebuilding the body mesh. `models/body.py` builds `models/body.mesh` round the skeleton in `models/skeleton.json`,
22 bones (run it like `ship.py`; both use `models/kit.py`). It is made of parts, each for one place (`Slot` in `src/look.h`): helmet, torso, waist, each
forearm and so on. **Another part for a place is another piece in `body.py`**: `'Shin:guarded'` fits where `'Shin'` does, and the game finds it by itself.
Pistons and muscles are links between points on two bones (`link` in `body.py`). `src/figure` works out where each lies: barrels and rods slide
in each other, muscles get thick when they are short. At most 78 links, since a vertex names its bone in 8 bits.
`models/moves.bin` holds 34 minutes of recorded people fitted to that skeleton (Git LFS; made by `tools/fit_motion.py` on the branch `main`, see
`CREDITS.md`). Ten times a second the moment is sought that best goes on from the pose towards where one walks. Feet that are down stay
where they are, on the real ground below them. In the air, without weight and in the seat the body has poses of its own. Hands go to the sticks, the
gun's grip or the sides of what is carried. With one's own eyes one sees the body without its helmet. In the seat the pack is left away.
The 2048-pixel shadow map covers the visible group.

## Residents and dispatch

| Key | Destination | Residents |
|---|---|---|
| 4 | Repair yard | Ship technician and lift mechanic |
| 6 | Lunar post | Federation officer and full replacement |
| 7 | Rail settlement | Itinerant grower and pathfinder |
| 8 | Transit district | Commuter and courier |

Walk within 2.8 metres, face a resident and press **V**. Start at the technician on **4**, take the pump seal to the
grower on **7**, then return the signed receipt to the technician. The seal and receipt are tracked through dialogue.
The next stop appears at the bottom of the screen and progress saves in `dispatch.txt` beside `person.txt`.

Each location has one stationary resident and one walking a loop. The walker pauses for the player. Routes are authored
for the original layout and do not reroute around movable objects. Site geometry loads within 140 metres and residents
within 65 metres. The site boxes and resident capsules participate in local physics while a player is present.

Open F1, free the mouse with Esc and expand a nearby role. Changes preview on that character. **Save outfit** writes a
separate `resident-<id>.txt` beside the player's preferences. **Revert** restores the last save. **Default outfit** previews
the original preset. The numbered IDs belong to the site, so changing clothes never changes a resident's identity.

`src/residents.cpp` places residents relative to landing cameras. Each has a Figure and playback state. Recorded motion,
geometry and a group shadow map are shared. Run `./build/yd --validate --shots build/scene-check --only residents --size 960x640`
for all four sites in three views. Use `--only "site overview"` for architecture. Use `--only crowd` for one, three and twelve characters at the same camera position.

## Holding things

Hands push with up to 700 N, the gun with 6000 N: 610 kg on the planet, 3.7 t on the moon. What is heavier stays down. Things held
still hit walls and take weight. Whoever floats is pushed back as hard, so a heavy block pulls the person instead.

## Another planet

One line in `src/world.cpp`: place, radius, gravity, air (`Air` in `src/world.h`: density, colours, haze, clouds; the defaults are the Earth's).
Ground, physics, sky and map follow from the list. The shape and colour of the ground is still by `Kind`.

## Sizes

Planet 1000 km radius, moon 250 km at 40 000 km, sun 70 000 km at 15 million km: about a tenth of real distances.

## Next

6. Sound, and a ship in the style of the body: moving parts, analog controls that show real values.

### Character fitting

F1 → Who you are → Facial detail edits the shared appearance. The default build uses Python 3 and NumPy when available to generate fitted.mesh from the original mesh. Configure with `-DYD_FIT_WARDROBE=OFF` to skip this step. With Blender also available, run `cmake --build build --target check_fit` for the [pose diagnostics](Documentation/Clothing.md).


### Grass sources

The build embeds `models/grass/grass.bin` from Git LFS. No downloads during play. To reproduce the pack separately, run
`python3 -B models/grass/pack.py build/grass-sources build/grass-preview.bin --fetch`
with NumPy and ffmpeg. Omit `--fetch` to reuse the verified local cache. See [sources and habitat checks](Documentation/PlanetaryGeometry.md#grass-assets) and [credits](CREDITS.md).
