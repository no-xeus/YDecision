# YD (working name)

A planet, its moon and a sun, from space down to the ground without a break. C++20 and Vulkan, no game engine.
So far: flying freely, walking on planet and moon, things that fall, roll and stack. The Godot version is on the branch `main`.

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

## Where things live

- `src/world`: bodies in metres and doubles, the sun at the origin. `Body::height` is the only source of terrain.
- `src/terrain`: the ground as six quadtrees of patches, made by worker threads; knows nothing about Vulkan.
- `src/camera`: flying, and not going through the ground.
- `src/sim`: gravity, things, the person. Jolt does the collisions, 120 steps a second.
- `src/gpu`: device, window, memory. `src/renderer`: what is drawn, in which order. `shaders/`: how it looks.

## Rules that keep it precise

- Places are `dvec3`. Only differences from the camera become floats, just before they go to the card.
- Patches keep their vertices relative to their own centre.
- Jolt counts from an origin that follows the person, and stands them on the same triangles one sees.
- Depth runs from 1 near to 0 at infinity.

## Gravity

`World::gravity`: GM / r2 of planet (9.81 m/s2 at its radius) and moon (1.62), on everything at every step, so orbits work. The sun's
pull is left out, since planet and moon do not move around it. There is no air yet, so nothing slows a fall.
Shadows of things are exact, worked out per pixel for the nearest 64 (`shaders/light.glsl`); the ground throws none yet.

## Sizes

Planet 1000 km radius, moon 250 km at 40 000 km, sun 70 000 km at 15 million km: about a tenth of real distances.

## Next

3. A box for a ship: fly, land, walk inside while it moves.
4. Gravity gun. 5. Air, clouds, finer ground, light. 6. The real ship, suit, motion, sound.
