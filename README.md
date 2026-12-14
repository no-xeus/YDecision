# YD (working name)

A planet, its moon and a sun, from space down to the ground without a break. C++20 and Vulkan, no game engine.
So far: flying freely, walking on planet and moon, things that fall, roll and stack, a
ship to fly, land and walk about in, air, clouds and shadows of mountains, a person with a mechanical body and recorded steps. The Godot version is on the branch `main`.

    cmake -B build && cmake --build build -j
    ./build/yd                          # fly
    ctest --test-dir build              # checks, no graphics card needed
    ./build/yd --shots <folder>         # pictures of all places, no window
    ./build/yd --descent <folder>       # flies from space to the ground and measures it

Needs clang or gcc, CMake, glslc and SDL3; the other libraries are fetched at the versions in `CMakeLists.txt`.
`--validate` checks every Vulkan call and needs the package `Vulkan-ValidationLayers`.

F changes between flying and walking. WASD move, Shift faster, Space jumps. Click holds the mouse, then throws a ball; the right
button throws a crate. B piles up crates, C clears, 1-6 places, F1 figures, F11 full screen, Esc frees the mouse, then quits.
Flying: Space / Ctrl up and down, Q E roll, wheel sets the speed, which also follows the height above the ground.

M opens the map: pick planet or moon, a place, ground, air or orbit, and how to arrive; the ship comes with all that is in it. Places can be
kept there under a name (`places.txt`, in `~/.local/share/yd/` on Linux). J calls the ship (places 4 and 6 bring it along);
aboard it turns an overturned ship upright.
E uses what is in reach: ramp, inner door, pilot's seat; or picks up what is light enough for hands, and puts it down.
T shows ship or person from outside; holding Alt on foot looks round the person from all sides.
F1 and a free mouse (Esc): other forearms and shins, with or without backpack.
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
- Stones are only to look at: nothing bumps into them.

## The ship

Sixteen thrusters, each with a place, a direction and a most it can push; the wings, fins and sides push by speed, air and angle, and stall.
The computer turns what the pilot asks into thrust, as far as the thrusters reach. Too heavy, it stays on the ground; the moon lets it carry more.
Without assist the stick goes straight to the thrusters. Parked, the engines stay off until someone sits down.
What one sees is `models/ship.mesh`, built by `models/ship.py` (`blender -b --factory-startup -P models/ship.py`, then build again; Blender is only
needed to change it). What one bumps into are the boxes in `src/ship.cpp`: **change both together**. `src/hull` draws it and its shadow
(a map of 1 cm per point seen from the sun), `shaders/ship.*` hold paint, metal, glass and screens. The screens show no real figures yet.
Inside is a second Jolt world in the axes of the ship, with its own 9.81 m/s2. People and things change worlds at the ramp.
Not there yet: damage, fuel, cabin air.

## The person

A machine of composite shells, pistons and artificial muscle. `models/body.py` builds `models/body.mesh` round the skeleton in `models/skeleton.json`,
22 bones (run it like `ship.py`; both use `models/kit.py`). It is made of parts, each for one place (`Slot` in `src/figure.h`): helmet, torso, waist, each
forearm and so on. **Another part for a place is another piece in `body.py`**: `'Shin:guarded'` fits where `'Shin'` does, and the game finds it by itself.
Pistons and muscles are links between points on two bones (`link` in `body.py`). `src/figure` works out where each lies: barrels and rods slide
in each other, muscles get thick when they are short. At most 78 links, since a vertex names its bone in 8 bits.
`models/moves.bin` holds 34 minutes of recorded people fitted to that skeleton (Git LFS; made by `tools/fit_motion.py` on the branch `main`, see
`CREDITS.md`). Ten times a second the moment is sought that best goes on from the pose towards where one walks. Feet that are down stay
where they are, on the real ground below them. In the air, without weight and in the seat the body has poses of its own. Hands go to the sticks, the
gun's grip or the sides of what is carried. With one's own eyes one sees the body without its helmet. In the seat the pack is left away.
The shadow is a map of 2.4 mm per point.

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
