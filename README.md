# YD (working name)

A planet, its moon and a sun, from space down to the ground without a break. C++20 and Vulkan, no game engine.
So far: step 1, a camera that flies freely over bare ground. The Godot version is on the branch `main`.

    cmake -B build && cmake --build build -j
    ./build/yd                          # fly
    ctest --test-dir build              # checks, no graphics card needed
    ./build/yd --shots <folder>         # pictures of the six places, no window
    ./build/yd --descent <folder>       # flies from space to the ground and measures it

Needs clang or gcc, CMake, glslc and SDL3; the other libraries are fetched at the versions in `CMakeLists.txt`.
`--validate` checks every Vulkan call and needs the package `Vulkan-ValidationLayers`.

Click to look, WASD / Space / Ctrl fly, Q E roll, Shift faster, wheel sets the speed, 1-6 places, F1 figures, F11 full screen,
Esc frees the mouse, then quits. Speed follows the height above the ground.

## Where things live

- `src/world`: bodies in metres and doubles, the sun at the origin. `Body::height` is the only source of terrain.
- `src/terrain`: the ground as six quadtrees of patches, made by worker threads; knows nothing about Vulkan.
- `src/camera`: flying, and not going through the ground.
- `src/gpu`: device, window, memory. `src/renderer`: what is drawn, in which order. `shaders/`: how it looks.

## Rules that keep it precise

- Places are `dvec3`. Only differences from the camera become floats, just before they go to the card.
- Patches keep their vertices relative to their own centre.
- Depth runs from 1 near to 0 at infinity.

## Sizes

Planet 1000 km radius, moon 250 km at 40 000 km, sun 70 000 km at 15 million km: about a tenth of real distances.

## Next

2. Gravity, falling things, walking on planet and moon. 3. A box for a ship: fly, land, walk inside while it moves.
4. Gravity gun. 5. Air, clouds, finer ground, light. 6. The real ship, suit, motion, sound.
