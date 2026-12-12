# YD (working name)

Third-person parkour in a dense city. Godot 4.7, Jolt physics, 120 ticks a second.
So far: movement, parkour and camera with a plain capsule in a greybox block.

    godot --path .                                                         # play
    godot --headless --fixed-fps 120 --path . res://tests/run.tscn         # checks
    godot --path . --disable-vsync res://tests/look.tscn -- <folder>       # pictures and frame rate

WASD run, Shift walk, R restart, F1 tuning, Esc frees the mouse. Gamepads are mapped too.

- Space: jump, or vault / get onto / climb what is ahead. Held: climb on without hanging, and run along walls.
- Space again on a wall, or beside one in the air: kick off it.
- Hanging: A / D along the edge, Space up, Space while pushing away jumps off, Ctrl lets go.
- Ctrl or C: slide at a run, else crouch. Just before a hard landing: roll. Crouching off an edge: hang from it.
- In the air, pushing towards an edge catches it.

## Where things live

`intent.gd` (what is asked) -> `motor.gd` (where the body is) -> what is drawn. Only the motor moves the body.

- `scripts/player/intent.gd`: wishes and remembered presses. Player, enemies and tests all fill the same thing.
- `scripts/player/motor.gd`: running, jumping, sliding, stairs.
- `scripts/player/traversal.gd`: vaults, climbs, hanging, walls, beams. Reads the bare geometry; levels need no markers.
- `scripts/player/motor_tuning.gd`: every number of the feel. "Save as defaults" under F1 writes `tuning/motor.tres`.
- `scripts/player/follow_camera.gd`: the camera.
- `scripts/player/stand_in.gd`: the capsule, until there is a body.
- `scripts/greybox.gd`: the block. The comment at the top says where what is.
- `native/`: C++ part, empty for now; the motion search goes there.

## Building the C++ part

Needed once after cloning (`git clone --recursive`):

    cd native && python3 -m venv .venv && .venv/bin/pip install scons
    .venv/bin/scons target=template_debug        # and template_release for an exported game

## Avatar

Made by `tools/make_avatar.py` from MPFB / MakeHuman system assets (CC0, no credit needed): 1.80 m, 53 bones, each garment
an object of its own. Numbers and clothes are at the top of the script; it writes `assets/avatar/avatar.glb`.
The downloads are kept in `~/Projects/avatar/packs`; `~/Projects/avatar/blender.sh` is Blender with the numpy it needs.

    ~/Projects/avatar/blender.sh --background --python tools/make_avatar.py
    godot --path . res://tests/avatar_look.tscn -- <folder>                # pictures of him

## Next

The body with motion matching, mistakes and falls, events, the city block.
