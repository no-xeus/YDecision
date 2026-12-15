# Spacecraft · 2026-12-14

The ship is an inhabited moving location. The creator confirms existing interplanetary autopilot with walking, sleeping, component repair and passenger interaction during travel. Preserve those features and travel continuity. The following evidence describes the available checkout.

## Scope and flight ownership

The active engine branch builds one ship from models/ship.mesh through CMake and src/hull.cpp. No alternate ship selector was found. The working tree includes Spacecraft/CODEX.md and twelve reference WebPs. The available main branch lists Godot greybox and player scenes. Searches of the working sources, main and origin/engine did not locate the full interplanetary activity implementation. Reconcile with the content revision containing those features before considering replacements.

- src/main.cpp routes seated movement through Sim::fly and walking through Sim::want. X stands, T switches perspective and Alt permits looking around. flight_display retains the existing HUD. hands_for supplies seated hand targets. Check the original hand positions with organic, mechanical and bulky sleeves before moving a control.
- src/sim.cpp uses Sim::board, Impl::sit and Impl::stand_up with ship::SEAT, SEAT_EYES and SEAT_EXIT. Standing clears pilot commands. Sim::in_reach offers seat, door and ramp. The independent Jolt room keeps occupants anchored at 9.81 m/s². move_doors drives moving collision and checks obstruction.
- Sim::advance uses 120 Hz steps. ship::Computer::step in src/ship.cpp receives a null pilot away from the helm. With assist active it can maintain velocity and attitude or hold position. This is the verified capability. No route clock, sleep time skip or arrival event was located. src/travel.cpp travel moves directly to a Spot and disables assist on orbital insertion.
- The K diagnostic changes thruster availability. That does not verify a repair interaction. Residents::facing excludes aboard interactions. No passenger dialogue, mid-route save or repair persistence path was located. Retain the distinction between local craft, independent interplanetary craft and faster station jumps. See [Spaceports.md](Spaceports.md) for the playable stations and low-atmosphere elevator. Architecture remains deferred.

## Visual review in priority order

The rankings below use the mesh, authoring code and shader inspection. Runtime visual acceptance remains open.

1. **Pilot.** Studies 9 and 10 show hand clearance against a bright window, tactile controls and layered navigation glass. The existing desk has switch banks and three tilted screens with black surrounds. The previous shader repeated animated waves and random bars. This pass replaces them with amber labels, cyan values and a dark inset edge on the existing glass. Leave the central view unobstructed. Next inspect glare, trim and cockpit reflections.
2. **Cabin entrance.** Studies 222816 and 222834 emphasize walk-in scale, clipped cables, padded seating and open aisles. Study 223158 extends that scale to numbered maintenance bays. The current ship has a partition, benches, studded deck, seats and overhead strips. In models/ship.py stage a separate bake adding a second rubber seal around the window openings, restrained fasteners to screen() surrounds and cable clips above the partition. Preserve seat exit, doorway and ramp sweep. Check clearance against src/ship.cpp hull() before promotion.
3. **Chase.** Studies 222848 and 222921 inform parked proportions and human scale. Use 222857 for lateral pods and glazing, 222907 for blended panels and paired rear masses, 222914 for the long profile and contrasting underside. The current broad utility craft already has distinct outboard masses. Keep large paint fields quiet and concentrate wear at landing supports and service edges. Use 223059 for future family resemblance through structural spines and deck intervals. Study 223224 establishes approach scale without fixing orbital architecture.

All twelve local studies were inspected. Use original markings and photoreal surfaces. No reference images enter the build. Proposed warm ivory panels, graphite recesses and tobacco upholstery are subject to grade review. Federation craft use [the official palette](Federation_IPFF.md). Civilian identities, manufacturer names, dimensions and manual simulation detail remain open.

## Rendering contract

Hull::update places the body, ramp, door, four struts and four feet. Glass has a separate pass. shaders/ship.frag handles painted plates, metal, floor studs, seat seams, engine glow and reflected sky. shaders/light.glsl cabin approximates four warm light sources with partition attenuation. These approximations still need daylight and orbital comparison.

Sim::ship_now snapshots the engine and assist switches alongside existing physical data. src/instruments.h encodes six read-only displays as 60 scan lines. Hull copies 240 additional bytes per frame into the existing Ship buffer. shaders/common.glsl mirrors the layout. instrument in shaders/ship.frag uses the local axes from models/ship.py. Recheck those coordinates if the screens move. No new texture, draw call, control binding or save field is required.

|Surface|Reading|
|---|---|
|Left and right front|Speed magnitude and nonnegative terrain clearance. Units switch to km/s or km at large values.|
|Center|ASST indicates flight assist only.|
|Side consoles|Engine switch and actual gear extension state.|
|Partition|Actual door position, including partial travel.|

Route progress and autopilot indications need an authoritative route source. Never infer them from assist or elapsed render time.

## Regression evidence

Fresh in-memory Sim instances in tests/ship_test.cpp use the embedded ship. No player saves were touched. CMake build and all six suites passed in 10.33 s of CTest time.

|Brief case|Result and limit|
|---|---|
|1. Leave helm|Moving-deck subset passed. At 3 km initial height the assisted ship continues after standing, and the player walks 4.94 m into the hold. Route progress and passengers untested.|
|2. Repair|Untested. Thruster fault coverage is separate. SDL input exclusivity needs a live session.|
|3. Sleep and arrival|Untested. Verify elapsed time, exactly one arrival and restored input on the matching revision.|
|4. Return|CPU test passed for stand, switch readback, reseat and renewed forward thrust. Scan line order, unit conversion and intermediate mechanism states passed. Live perspective transitions and hand clipping untested.|
|5. Reload and jump|Untested. Direct Spot travel cannot demonstrate either feature.|
|6. Lighting|CPU setup passed at approximately 901 m and 150,013 m. Both baseline and updated capture attempts reported no Vulkan 1.3 graphics card. No visual or GPU performance result.|

On Vulkan hardware run the following to capture three matched camera pairs with the enclosed preset. Existing shot indices are preserved.

    ./build/yd --shots build/flight-deck --only "flight deck" --size 1600x900

Compare instrument readability, hand clearance, partition access, glazing alignment and GPU timings. Use the existing pilot and sticks shots for additional character comparison. Repeat manually with bulky clothing and verify the HUD remains readable during bright-to-dark adaptation.
