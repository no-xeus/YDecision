# YD (working name)

Third-person parkour in a dense city. Godot 4.7, Jolt physics, 120 ticks a second.
So far: movement and camera with a plain capsule in a greybox block.

    godot --path .                                                         # play
    godot --headless --fixed-fps 120 --path . res://tests/run.tscn         # checks
    godot --path . --disable-vsync res://tests/look.tscn -- <folder>       # pictures and frame rate

WASD run, Space jump, Ctrl or C slide / crouch, Shift walk, R restart, F1 tuning, Esc frees the mouse. Gamepads work too.

## Where things live

`intent.gd` (what is asked) -> `motor.gd` (where the body is) -> what is drawn. Only the motor moves the body.

- `scripts/player/intent.gd`: wishes and remembered presses. Player, enemies and tests all fill the same thing.
- `scripts/player/motor.gd`: running, jumping, sliding, stairs.
- `scripts/player/motor_tuning.gd`: every number of the feel. "Save as defaults" under F1 writes `tuning/motor.tres`.
- `scripts/player/follow_camera.gd`: the camera.
- `scripts/player/stand_in.gd`: the capsule, until there is a body.
- `scripts/greybox.gd`: the block. The comment at the top says where what is.
- `native/`: C++ part, empty for now; the motion search goes there.

## Building the C++ part

Needed once after cloning (`git clone --recursive`):

    cd native && python3 -m venv .venv && .venv/bin/pip install scons
    .venv/bin/scons target=template_debug        # and template_release for an exported game

## Next

Traversal (vault, hang, wall-run), then the body with motion matching, mistakes and falls, events, the city block.
