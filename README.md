# YD (working name)

Third-person parkour in a dense city. Godot 4.7, Jolt physics, 120 ticks a second.
So far: movement, parkour and camera in a greybox block, and a man who runs with recorded motion.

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
- `scripts/player/avatar.gd`: the man: asks for the recorded motion that fits, poses for parkour (`POSES`, temporary), clothes on and off.
- `scripts/greybox.gd`: the block. The comment at the top says where what is.
- `native/`: `MotionPlayer` in C++: finds the best moment, changes over, stretches steps, keeps planted feet still.

## Building the C++ part

Needed once after cloning (`git clone --recursive`):

    cd native && python3 -m venv .venv && .venv/bin/pip install scons
    .venv/bin/scons target=template_debug        # and template_release for an exported game

## Avatar

Made by `tools/make_avatar.py` from MPFB / MakeHuman system assets (CC0, no credit needed): 1.80 m, 53 bones, each garment
an object of its own. Numbers and clothes are at the top of the script; it writes `assets/avatar/avatar.glb`.
Needs the MPFB add-on with the system asset pack (both kept in `~/Projects/avatar/packs`) and, on Void, `python3-numpy`.

    blender --background --python tools/make_avatar.py
    godot --path . res://tests/avatar_look.tscn -- <folder>                # pictures of him

## Motion

`tools/fit_motion.py` fits 100STYLE and CMU recordings to his skeleton and writes `assets/motion/moves.bin`. Clips are chosen at the
top and bottom of it. Run it again after changing his height or limbs. `moves.bin` has to be named in the export filter.

    python3 tools/fit_motion.py ~/Projects/mocap
    godot --headless --fixed-fps 120 --path . res://tests/motion_report.tscn     # which recordings are used, sliding feet
    godot --fixed-fps 60 --path . res://tests/run_look.tscn -- <folder> [name]   # film strips from the side
    godot --path . res://tests/course_look.tscn -- <folder>                      # the course through the game's camera

How close the search keeps to the way ahead against the pose: `GROUPS` in `native/src/motion_player.cpp`.

## Next

Feet and hands on real edges, parkour moves with motion of their own, mistakes and falls, events, the city block.
