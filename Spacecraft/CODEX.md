# Codex task • Spacecraft art direction and gameplay continuity

Read the repository instructions and this brief. Carry out the scoped work below in the existing game. This extends the transportation, orbital travel, camera and character sections of the project brief.

## Preserve the existing flight experience

The creator confirms that during interplanetary autopilot the player can leave the pilot seat, walk through the ship, sleep, repair components and interact with passengers. Record these as existing, creator-confirmed features. Report verification in this checkout separately. Trace their implementation before editing. If something is missing, check the selected ship, scene, branch and content availability before proposing replacement code.

The ship is a moving, inhabited location. Preserve travel while the player is away from the helm. Keep interplanetary ships distinct from local vehicles. Orbital stations provide faster jump travel and are explorable destinations with missions and maintenance activities. One has a surface elevator on a low-atmosphere or airless world. Station architecture is deferred.

## Execute in the current repository

1. Read applicable AGENTS.md files, inspect current changes and identify engine, active assets, build and test commands. Find one existing walkable ship with the relevant interactions. Trace the seat, camera, input ownership, cabin movement, autopilot, time progression, passengers, repair state and arrival handling. Record real paths and symbols. Capture a baseline if runnable.
2. Merge this direction into the existing transportation and art documentation. If no equivalent exists, create Documentation/Spacecraft.md. Add a short pointer in the relevant project instructions if useful. Keep reference artwork out of shipping content and version control unless explicitly approved.
3. Compare the chosen ship with the reference index. Rank visible gaps from the pilot seat, cabin entrance and third-person chase camera. Implement a focused visual improvement on that ship using existing assets and conventions. Prefer the largest visible gain. Examples include improving canopy framing, giving instrument housings depth or connecting an existing display to real flight state. Keep clear sightlines and interaction access. Preserve authored meshes and existing saves. If needed artwork or editor access is unavailable, complete the feasible work and give precise asset-level follow-up instructions.
4. Run relevant builds and tests. Add focused regression coverage where supported. Report changed files, before/after evidence, verified behaviors, untested cases and remaining work. Avoid replacing flight simulation, generating a whole fleet or rebuilding station maps for this task.

## Art direction

Render the illustration references in photoreal materials with environmental color grading. Combine recognizable aerospace silhouettes with tactile cabins. Design for three viewing distances.

- At distance, use a distinct outline. Small craft can have an elongated nose, stepped canopy and swept surfaces. Utility craft can carry broad lateral pods. Larger vessels read through a long structural spine, recessed bays and repeated deck intervals. Choose by role.
- At boarding distance, establish scale through the hatch, seat, handrails and landing supports. Concentrate mechanical depth around hinges, docking interfaces and service panels. Leave broad hull surfaces quiet. Show wear at footpaths, handholds and panel edges.
- At arm’s length, use recessed displays, physical switches, labeled groups, visible fasteners, secured cable runs, fabric padding and layered window seals. Distinguish worn matte paint, rubber, brushed metal and glass. Keep the central view clear. Instrument light should read in daylight and darkness. Pair color with symbols or text.
- Tie active indicators to actual state. Show route progress and autopilot status where the pilot can glance at them. Preserve accessible HUD options. Avoid decorative controls that falsely signal an available interaction.
- In first person, check organic and mechanical hands against the controls. In third person, match glazing, seat positions, doors and landing geometry to the interior. Test the transition out of the seat with bulky clothing.
- Use Deep Navy #14253D and Titanium Silver #A4AFBA for Federation identity. Proposed cabin finishes include graphite, warm ivory, tobacco upholstery, amber backlighting and restrained cyan displays. Civilian operators can have distinct colors.

Ship dimensions, manufacturer names, exact instrument layouts and the degree of manual simulation remain proposals. Preserve existing behavior where the brief leaves choices open.

## Reference index

The 12 original images are in References/. Match by the number or final six digits in parentheses. Use them as visual studies. Create original forms and markings.

| Image | Study |
| --- | --- |
| 9 | Gloved hands, overhead switch banks and contrast against a bright exterior |
| 10 | Layered navigation glass, recessed screens and night illumination |
| 222816 | Walk-in cockpit, seat rails, cable clips and wide multi-pane view |
| 222834 | Larger bridge, staggered seating, overhead equipment and clear aisles |
| 222848 | Compact parked footprint and folded silhouette |
| 222857 | Broad lateral pods and angular cockpit glazing |
| 222907 | Blended wing surfaces, pale finish and paired rear masses |
| 222914 | Long profile, contrasting underside and selective markings |
| 222921 | Human scale and alternate parked or airborne poses |
| 223059 | Family resemblance across large hull variants |
| 223158 | Hangar scale, numbered bays and maintenance access |
| 223224 | Orbital scale and approaching traffic. Architecture remains open |

## Regression route

Use an existing test save or a separate test profile. Record the ship and route. Run each supported case and mark pass, fail or untested with evidence.

1. Engage autopilot on a long route. Stand, cross the cabin and interact with a passenger. Confirm route progress continues and movement remains anchored to the deck.
2. Perform an available repair. Check the component state persists after returning to the helm. Ensure one input does not trigger both cockpit and on-foot actions.
3. Sleep in transit. Compare elapsed time, route progress and arrival with the established time rules. Test arrival while away from the seat. Check for duplicate arrival events or lost input.
4. Return to the seat and resume manual control. Switch FPS/TPS and verify camera, character, displays and control ownership. Check for clipping and sudden position jumps.
5. Where supported, save and reload mid-transit away from the helm. Verify position, route and repair state. Check a station jump separately to catch accidental changes to travel modes.
6. Compare the same camera views in bright atmosphere and dark orbit. Check legibility and performance under comparable conditions. Report measured results only.
