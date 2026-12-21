# City benchmark — Old Town quarter
18 December 2026. PROPOSED design contract, not implementation evidence. Read alongside the Planet Identity Report (18 Dec), WorldBuilding.md, VisualDirection.md, WorldEngine.md, Decisions.md, AssetAuthoring.md and Architecture.md. One finished quarter of the capital's Old Town sets the quality bar, the rules and the numbers that every later environment is checked against. Fidelity target: The Last of Us Part II up close, at planetary scale, with no loading screens. Original YDecision content only; reference boards are studies.

## Status of inputs
|Status|Input|
|---|---|
|CREATOR-CONFIRMED|Capital with an upper city and a historically evolved Old Town; Old Town is not sealed: parts sank below newer ground, some areas still see the sky. Persistent cloud, pollution, frequent rain and storms, rare direct sun. 20-hour rotation, long nights. Dense, unequal population; workshops, repair, trade, dampness, vegetation in exposed sections. Persistent damage and gradual repair.|
|CREATOR ANSWER, 18 Dec|Site is coastal or a harbour. The planet has been settled for centuries, so the stone fabric is local and old, not imported. The structure overhead is the upper city: housing, civic, commerce, parks, layered transport.|
|PROPOSAL, not canon|Federation-Capital-02: river town, later flood works, 6.4 km study area, 440 m initial district.|
|CREATOR-CONFIRMED, 18 Dec|The capital is a harbour city. The harbour opens the city to a military base and shows global trade.|
|CREATOR-CONFIRMED, 18 Dec|The harbour sits on an **estuary**: a river town at the mouth, flood works against both river floods and storm surges. This keeps the Capital-02 history.|
|CREATOR-CONFIRMED, 18 Dec|Building tradition reads as **Eastern European**: a local tradition of this planet, not a copy of Earth places.|
|CREATOR-CONFIRMED, 18 Dec|History includes **war, pollution, poverty and abandonment**.|
|CREATOR-CONFIRMED, 18 Dec|**Social geography.** Below (Old Town): poor residents, criminals and the middle class. Upper city: rich corporations and the upper middle class.|
|CREATOR-CONFIRMED, 18 Dec|The **commercial port and the naval base are accessible** to the player. The naval base is a mission hub and a trading hub; access to its areas follows missions and trade.|
|CREATOR-CONFIRMED, 18 Dec|**Most city life is indoors** because the weather is constantly bad: rain, storms, damp, moss. This is the city's defining local trait.|
|CREATOR-CONFIRMED, 18 Dec|**Naval base contents:** a murder case mission; a **hidden player safehouse**; parking; trading; a hotel. Proposed access: parking, trading and the hotel are open to visitors; the murder investigation opens restricted areas of the base as it progresses.|
|CREATOR-CONFIRMED, 18 Dec|**Safehouses.** About 15 hidden safehouses exist, at the naval base and elsewhere in the city. For now the player gains them through missions for the mob; discovery by exploring may come later. Each holds the basics: a bed, a kitchen and storage.|
|OPEN, 18 Dec|Who fought the war, and when, is still unknown. The eras below stay proposals.|
|OPEN|Planet name, gravity, tilt, star, calendar, faction borders, regional architecture vocabulary, balance values. Keep them configurable.|

## What the climate means for the city
- **Water everywhere.** Most hours are wet or damp. Gutters, downpipes, drip edges, rain staining below cornices and sills, puddles where paving has settled, awnings and arcades over every market frontage. Steep slate or metal roofs.
- **Soot and repair.** Pollution blackens upper stone and sheltered faces; cleaned or rebuilt patches read lighter. Moss and algae on shaded, wet faces, ground floors and under the upper city.
- **Clear days are rare.** Persistent bad weather is a creator rule for this region (19 Dec): low cloud, drizzle, rain and storms most days, a clear sky a handful of times a year. Every look-development review starts from overcast and wet.
- **Light is rarely the sun.** The default look is overcast sky light blocked by buildings and the upper city, warm practical lamps, wet reflections and haze. Direct sun through a gap is a rare weather event, not the baseline. Long nights make practical lighting a primary look, not a variant.
- **Storms leave marks.** Flood lines on walls, sandbags, raised doorsteps, storm shutters, debris after a storm, salt bloom near the harbour.

## Building tradition — Eastern European in character
Study references only: Baltic and Polish port cities, Prague, Budapest, Lviv, Odessa. Take their logic, not their buildings.
- **Harbour and merchant core:** brick warehouses and stepped or tall gables on the quays, narrow deep houses, a market square with arcades and a town hall tower.
- **Old residential blocks:** stuccoed façades in ochre, cream, green and faded pastel over brick, steep tiled or metal roofs with dormers, courtyard houses entered through a gate passage, open-access galleries running round the courtyards.
- **Ornament by era:** heavy baroque on churches and palaces; flowing ironwork, tiles and curved plaster on the industrial-era boulevards.
- **Mass-housing era:** prefabricated concrete panel blocks, repeated balconies later enclosed by residents, wide avenues and monumental squares laid over cleared ruins.
- **Wear specific to this tradition:** stucco falling away to show brick, soot on pastel, rusted gutters, patched panels, satellite dishes, enclosed balconies in every material.
Invent a few details of this planet's own (roof profile, window proportion, a local stone colour from the T2 rock under the capital) so the city is not read as an Earth city.

## An indoor city
Constant bad weather turned the city inward over the centuries. This is what makes it of this planet rather than of Earth.
- **Passages.** Block interiors are linked by covered passages through ground floors and courtyards, so people cross whole districts without going outside. Each era adds its own: vaulted stone passages, glass-roofed arcades of the industrial age, concrete underpasses of the mass-housing era, sealed corridors of the upper city.
- **Roofed courtyards.** Courtyards with galleries are glazed over and become shared rooms: workshops, cafés, laundry, markets.
- **Bridges and tunnels.** Enclosed bridges join buildings across streets at upper floors; cellars and the sunken old level join underground. Rising ground made many old streets into tunnels already.
- **Covered markets.** Market halls of iron and glass; under the upper city, markets fill the dry space beneath the deck.
- **Weather lobbies.** Double doors, vestibules and drainage grates at every entrance; covered stairs; awnings and canopies everywhere outside.
- **Outside is for passing through.** Open streets are wet, mossy, streaked and quiet; life is behind steamed windows. Moss, algae and lichen cover north faces, roofs, steps, courtyard floors and abandoned rooms.
- **Generator rule.** Each plot records its passages, courtyard roof, bridges and cellar links per era. The street graph has an indoor layer that is connected, with entrances, and navigable by residents and the player.

## Social geography
- **Upper city:** corporate headquarters and the upper middle class. Clean, bright, parks, private security, controlled access down.
- **Old Town, uncovered and near work:** the middle class. Port workers, naval and IPFF staff, shopkeepers, clerks, maintained mass-housing blocks and repaired old houses.
- **Old Town, covered or sunken:** the poor, and criminal networks where light, police and infrastructure are thinnest. Informal markets, squats in abandoned buildings, smuggling routes to the port.
- The boundaries are physical: lifts and stairs to the upper city with checkpoints, the line where the deck's shadow begins, the fence of the naval base. Players can cross all of them.

## Growth model — a city with a history, not blocks
A seeded offline generator runs the city through eras. Each era reads the previous plan and edits it. Deterministic for a given seed and inputs.

**Era 0 — reason to exist.** From terrain, river, coast and existing rail: a crossing point and a sheltered anchorage. Quay road along the shore, lanes climbing to dry ground.

**Streets before buildings.** Old routes are least-cost paths over slope between the core, crossings, gates and neighbouring settlements. Curves and irregular junctions come from the terrain, not from noise. Blocks are what remains between streets.

**Plots, not blocks.** Blocks split into narrow, deep plots along their frontage. Frontage width and height follow land value (distance to core, street rank, harbour access). Buildings hold the street line; courtyards and back extensions fill the rear.

**Per-era operations.** Expand at the edge (demand from Civilisation population and capacity). Densify (add storeys, fill courtyards). Rebuild old valuable plots in the era's style. Cut planned avenues through the old fabric, leaving wedge plots and exposed party walls. Reclaim land from the sea; the old shoreline survives as a curved street or an inland quay wall. Dams, canals, quays, flood works and reclaimed land are city edits to the natural ground from TerrainFormation.md, recorded per era, never baked into the terrain. Decay where access or light is lost.

**Proposed eras** (names, order and durations need approval):
1. River crossing and harbour village.
2. Walled merchant town: brick warehouses, gabled houses, the arcaded market square.
3. Baroque age: churches, palaces, courtyard houses.
4. Industrial age: rail, docks, factories, tenements with galleries, boulevards cut through the old fabric.
5. War: bombardment and fighting. Whole blocks ruined, rubble left in place or spread to raise the ground, partial rebuilding.
6. Mass housing and heavy industry: panel blocks and avenues on cleared ruins; pollution of air, river and harbour.
7. Decline: industry closes, people leave, buildings are abandoned, poverty and crime spread.
8. Upper city: corporate deck on pylons; the commercial port and naval base move out to reclaimed land.

**Rising ground.** Flood deposits, war rubble and deliberate raising after floods lift street level era by era. War rubble is the largest single cause. Old ground floors become basements, doors sit half below the pavement, squares sink, stairs lead down to the old level. Each plot stores a ground height per era. This is how parts of Old Town became underground without being roofed over.

**The harbour moves out.** The old harbour beside the core becomes too shallow and too small. A deep-water commercial port is built on reclaimed land further out, with cranes, container stacks, bulk terminals, rail yards and warehouses, and a link to orbital freight. A naval and IPFF base takes its own protected stretch of coast with breakwaters, dry docks and restricted perimeter, in Federation navy and titanium silver. The old harbour stays as Old Town's waterfront: fishing, ferries, small traders, a fish market, repair yards, sunken and abandoned quays. Port and base employment feed Old Town's workshops and lodgings; restricted zones and checkpoints shape which old routes stay open.

**Last era — the upper city.** Its own engineering logic: span lengths and a pylon grid that ignore the old street pattern. Pylon footprints demolish plots. Coverage is local, not total; light wells, open squares and uncovered streets remain. Below it, plots lose light and value and turn to markets, workshops, services and informal additions: lifts, stairs, cables, pipes.

**Damage and repair.** Conflicts, crashes, storms and collapses write into plot history (P7 site history). Repair takes ordinary planetary months; scars, infill and newer material remain.

**Plan file (`.ydcity`, name provisional).** Street graph with rank and era; plots with polygon, frontage, era of founding and each rebuild, style, storeys, ground height per era, damage and repair; upper city footprints and pylons; light wells. Façades are assembled from kit components with `yd-asset assemble` sockets: storey, bay, shopfront, cornice, roof, dormer, balcony, additions. Plot age and history drive weathering amounts on the existing wear, grime, moss and rust layers.

**Terrain.** The ground comes from [TerrainFormation.md](TerrainFormation.md); the capital region is refined there (G6) before the city generator runs. `Body::height` stays the only terrain source. The generator flattens and grades the ground under the city to the current street level. Sunken streets, basements, under-deck spaces and the upper city are assets with proxy collision. This is also the first test of the local overhangs and caves asked for in the Planet Identity Report.

## The benchmark quarter
About 150 × 200 m of a generated plan, finished by hand. Contents:
- One market street on the old level with tram tracks, partly under the upper city, opening to a light well.
- One square that still sees the sky.
- One sunken route: stairs down from the raised level to half-buried doors and an old street.
- Five to eight façades from at least three eras (merchant gables, stucco courtyard houses, one panel block), one partly collapsed by war with an exposed party wall, one abandoned and squatted.
- One courtyard with galleries, entered through a gate passage and roofed with glass.
- One indoor route that crosses the whole quarter: passage, roofed courtyard, a market hall, an enclosed bridge over the street and stairs down to the sunken old level. Most of the benchmark's time on foot should be indoors.
- One upper-city pylon with a public lift reaching the upper city.
- The old harbour quay at the end of the market street, with fishing boats and ferries. Beyond it, at distance, the commercial port's cranes and ships and the naval base's warships and breakwater: the view that tells the player this city trades with the world and is defended. Port and base are accessible districts of the game, reached on foot, by road and by air. In this benchmark they are silhouette and lights only; each gets its own benchmark later.
- Workshop, stall and residential interiors that can be entered.
- One hidden mob safehouse, given by a mob mission: behind an abandoned flat, a cellar on the sunken level or a sealed room off a passage. Bed, kitchen, storage. Its entrance stays hidden in the art (a door behind shelving, a cellar hatch under a stall), and the mission shows the way.
- Residents doing ordinary work, using the existing Look and residents systems.

Weather and time states: overcast wet day, heavy rain, night with practicals, storm, rare sun through a gap.

## City generator (C1, implemented)
`src/city/`, `yd-city build --region capital_region.ydr [--seed N] [--size M] [--cell M] [--out FOLDER] [--pictures W]`; CTest `city`. Default a 4,096 m square of 2 m cells centred on the founding; about 3 seconds.

What it does, era by era (the eras stay proposals until the war is decided):
- **Ground and water:** the region's 50 m ground with street-scale bumps; the estuary from the region's sea; rivers drawn from the region's river cells to the cells they drain to, 4.5 √Q m wide.
- **Founding:** dry ground 2.5–15 m above the water on the bank by the tidal head, with land around it and the river close by; the harbour is the nearest estuary water.
- **Streets:** cheapest paths on an 8 m grid, with slope squared, wet low ground and water costing more, and existing streets cheap so they are reused; the grid's zigzags pulled straight where the straight way is as cheap, then rounded. Each era extends the roads out of town (up the valley, down the shore, inland, over the bridge) to its new reach (260, 520, 780, 1,150, 1,550 m) and scatters points over its new ring, each joined to the nearest street and, seven times in ten, to a second one so the streets form a web. The first bridge crosses the narrowest water near the founding; later pieces of street that reach nothing are joined by the cheapest way, bridging water if they must.
- **Plots:** seeds along the street fronts a plot's width apart (6–12 m near the centre, wider outside, by era), each growing back to 34–42 m deep; built fronts 13 m deep (18 m tenements, 30 m warehouses), yards behind; panel blocks as slabs set back from their lots.
- **Era 2** adds quays along the estuary and the wall ring; **era 3** rebuilds a third of the valuable old plots as baroque; **era 4** turns the wall into a ring boulevard, cuts straight boulevards from the bridge to the gates and a railway up the valley to a station, rebuilds as tenements, and after the great flood raises the low town's ground by 2.6 m, leaving some old lanes at their old level as sunken lanes; **era 5** is the war: 9–14 blasts on the bridge, harbour, station and centre, plots destroyed, rubble raising ground 2.6 m on plots and 1.1 m on streets; **era 6** clears large ruins into panel estates on an avenue grid along the river's axis, in some sectors of the new outer ring too, rebuilds about half the smaller ruins as infill and leaves the rest; **era 7** abandons about one plot in eight, more on low ground and among ruins; **era 8** lays the upper city's deck on its own grid (the river's axis turned 18°) over the core, 160 m spans, pylons at the grid's corners (never in water, a light well or a main street; a pylon takes its 22 m square out of a plot), and seven light wells 35–70 m across.
- **Indoors:** passages through old blocks over 3,500 m², front to farthest front (six in ten, nine in ten under the deck); roofed courtyards in small era-4-and-later plots (a third, more under the deck); up to 80 enclosed bridges over streets under 12 m wide.
- **Cuts and leftovers:** a street cut through a plot leaves pieces that become plots of their own if over 40 m²; back land cut off from every street joins the plot in front; sunken lanes get stairs where they meet raised streets, or are filled in if they meet none.

Output: `city.ydcity` (version 1: seed, n, cell, origin in the region; fields ground, natural, plot, street, street_era, water, deck, indoor, sunken, built_era) and `city.json` (summary, every plot with era, style, storeys, area, frontage, front, ground when founded and now, rebuilds and flags; passages, bridges, stairs, pylons, light wells, war damage centres, digest). Pictures: city_plan, city_upper, city_ground, city_eras.

Checks (`city::check`, all passing on seed 2's region for city seeds 1–8 and in CTest): plots only on land and never on a street, each in one piece, each reaching a street or a passage; at least 500 plots; plots founded in eras 1, 2, 3, 4 and 6; one street network holding 97% of street ground; every sunken lane reaches a stair; light wells 95% open; pylons dry and outside wells; some wells, pylons and passages. Deterministic for a seed.

Measured on seed 2's region, city seed 1: about 4,100 plots (1,100 merchant gables, 935 baroque, 1,100 tenements, 460 panel blocks, 270 infill, 250 timber), 1,100 sunken, 200 still ruined, 570 abandoned, 2,100 under the deck, 38 pylons, 7 light wells, 7 passages, 80 enclosed bridges, 119 stairs.

Known limits: streets are paths on an 8 m grid made smooth, so many lanes still meet at odd angles and run in straight segments; plots are cells grown from seeds, not surveyed polygons; buildings are footprints, not volumes; the indoor network is passages, roofed yards and bridges, with no cellar links or deck-level corridors yet; the commercial port and naval base are outside the 4 km square; the population and the timing of eras are not simulated, only reach and order.

## Rendering work it needs
Measured against the current renderer: forward MSAA; ambient light is a sky/ground gradient scaled by open sky; specular reflects the same gradient; exact shadows for the nearest 48 things plus asset shadow maps; lamps only inside the ship; no world reflection probes, decals, volumetric fog or temporal antialiasing.
1. **Indirect light.** Lightmaps for static kit using the uv1 the asset tool already writes, plus a probe volume for dynamic objects and people. Sky occlusion from the upper city and buildings. Baked offline per district, relit by weather and time where possible.
2. **Local lights.** Clustered lights for lamps, shops and windows. A small budget of shadowed lights; light flicker and failures for unreliable infrastructure.
3. **Reflections.** Local reflection captures per zone and screen-space reflections. A wetness and puddle layer on materials driven by Weather rain and exposure.
4. **Volumetric fog and haze**, including light shafts through light wells and lamp halos in rain.
5. **Decals and blended materials** over trim sheets: leaks, soot, posters, grime, moss, flood lines.
6. **Temporal antialiasing** for foliage, laundry, cables and wet specular highlights.
7. **Rain** on surfaces, from gutters and in the air. In the air: DONE (19 Dec, untested on a GPU). `shaders/post.frag` drew rain as a pattern in screen pixels, so it moved with the camera like a filter. It now places drops in the world: a grid of cells that falls with the rain (`Frame.rain_at`, the camera in the rain's own frame modulo 512 m, and `Frame.rain_fall`, the drops' velocity and radius, filled in `Renderer` from Weather's rain rate and wind), traced along each pixel's ray in two layers (0.5 m cells to 18 m, 2 m cells to 90 m), each drop a short streak along its fall that leans with the wind, hidden by anything nearer, drawn at least a pixel wide and as much fainter so distant rain thins. Heavier rain falls in larger, faster drops (5.5–9 m/s); snow drifts at 1.1 m/s and sways. The math was checked by a CPU copy of the shader; on-GPU cost and look still need a capture on the creator's machine. Surfaces (splashes, ripples, wet darkening, drips) remain to do.
8. **Interiors at scale.** A connected indoor city needs visibility by rooms and openings (cells and portals) so interiors and the street cull each other, interior streaming by room, and light leaking correctly through windows and glazed roofs both ways. Weather heard and seen from inside: rain on glass, drips, condensation.

## Gates
**C0 — baseline.** Record current frame times and captures of an existing site in the eight weather scenes. Lock reference camera positions for the quarter.

**C1 — generator.** IMPLEMENTED (19 Dec): see "City generator" below. Eras, streets, plots, rising ground, upper city, damage. Deterministic CPU tests: same seed gives the same plan; plots never overlap; every plot reaches a street; every sunken door reaches a route; light wells keep sky access. Plan pictures per era.

**C2 — greybox.** The quarter from the plan in untextured kit, walkable in both cameras, with proxy collision and resident routes.

**C3 — lighting greybox.** Items 1–4 of the rendering work, in the greybox. Review the five weather and time states. If the greybox does not read well when lit, do not start the art pass.

**C4 — material library.** Calibrated presets for stone, plaster, slate, zinc, painted and rusted steel, concrete, cobbles, timber, glass, wet and dry, in neutral light. Texel density per asset class.

**C5 — kits.** Three trim-sheet families: historic stone, upper-city concrete and steel, reclaimed additions. Façade grammar by sockets.

**C6 — art pass.** Hero street and square to full fidelity: decals, set dressing, vegetation, interiors.

**C7 — life.** Residents, market activity, traffic, rain response, flickering lights, damage and repair states.

**C8 — performance.** Frame p50, p95 and p99, CPU and GPU per pass, VRAM, draw counts and streaming latency, with the quarter seen from foot, ship and orbit with no loading screen.

**C9 — rules for other districts.** Publish the numbers the quarter used: texel densities, material values, light levels per weather state, wear by plot age, density of dressing per metre of street, budgets. Later environments are reviewed against these.

## Open questions for the creator
- The war: who fought it, and when. Until then the eight eras stay proposals.
- What is traded at the base, and who may trade there.
- Which restricted areas the murder case opens, and whether the hotel is part of it.
