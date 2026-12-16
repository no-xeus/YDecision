# Decision register · 2026-12-14

|Status|Decision or question|Basis and consequence|
|---|---|---|
|CONFIRMED|One solar system, three inhabited planets, one complete world first|Keep current prototype labels provisional and exploration independent of story progress.|
|CONFIRMED|Both cameras represent one character. Broad reconstruction is commonplace.|Avoid inferring traits, vacuum tolerance or bonuses from visible parts.|
|CONFIRMED|IPF, IPFF and their two display colors|See Federation_IPFF.md.|
|CONFIRMED|Playable orbital maps, one elevator and faster station jumps|Schedule after the surface loop.|
|IMPLEMENTED|Custom C++20/Vulkan runtime, shared rig, named Look saves and resident dispatch|Preserve existing data and motion order.|
|IMPLEMENTED|Bound camera boom, guard degenerate headings, share draw visibility and palette, read CRLF names|CPU checks pass. Updated accessory bake awaits review.|
|PROPOSED|Repair yard to rail acceptance route and stable destination and objective IDs|Exercise the current delivery before introducing other mission types.|
|PROPOSED|Guide cast, gesture studies, fit measurements and three-arc shoulder motif|Visual tests only. Existing artwork does not lock the emblem.|
|UNDECIDED|Enclosed prototype identity, reconstruction biology and consciousness transfer|Leave narrative interpretation open.|
|UNDECIDED|Emblem, ideology, hierarchy, conflicts, station gravity and failed dispatch retry policy|Resolve before relying on them in authored content or save behavior.|
|DEFERRED|Planet and station architecture, additional world production and complex cloth|Wait for first-world and fit evidence.|
|DEPRECATED|The suit.mesh filename in the old motion header comment|The current build embeds body.mesh. No asset removed.|
|CONFIRMED|Interplanetary autopilot continues during cabin walks, sleep, repairs and passenger interactions|Creator-confirmed existing gameplay. See Spacecraft.md for checkout coverage.|
|CONFIRMED|Role-specific silhouettes, tangible cabins and state-driven instruments|Retain clear controls, readable HUD and consistent interior and exterior geometry.|
|IMPLEMENTED|Six existing display surfaces read live ship state|Display data only. No change to flight control or save formats.|
|PROPOSED|Current instrument arrangement, finishes and future seal and upholstery work|Dimensions, manufacturer identity and manual simulation depth remain open.|
|IMPLEMENTED|Generate fitted clothing and head refinements in the build tree|Preserve the authored mesh and rig. Use the original mesh when Python or NumPy is unavailable.|
|IMPLEMENTED|Shared facial parameters and eight body builds|Keep new fields optional for older player and resident descriptions.|
|IMPLEMENTED|Scanned benchmark head beside the generated ones, opt-in per Look (`portrait	scan`)|Old saves and all existing faces unchanged. Real person's likeness under CC BY 3.0: benchmark only. See Portrait.md.|
|IMPLEMENTED|Compressed textures with mips, strand hair and four studio light rigs|BC7/BC5 and anisotropy now required of the device. Studio rig 0 is the old probe.|
|PROPOSED|Own identities from FaceKit modes on the same textures, scanned or licensed assets for further characters, garments built as garments|Needs decisions on identity, likeness and budget before replacing generated residents.|

|CONFIRMED|First planet: 30–35k km circumference, 20-hour rotation, extreme seasons, terraforming, finite resources, recoverable extinction and six-month post-conflict recovery|See WorldEngine.md for requirements and unresolved parameters.|
|IMPLEMENTED|P0 · GPU Flora, indirect capacity checks and fixed ecology views|See CodebaseAudit.md for measured limits.|
|IMPLEMENTED|P1 · Opt-in radius and body-local solar lighting trials|Legacy catalogue and lighting remain default. No migration.|
|IMPLEMENTED|P2 · Sparse regional soil archive and bounded hourly updates|Separate ecology.txt with planetary microseconds and acceleration.|
|IMPLEMENTED|P3 · Moisture-sensitive woody communities and persistent vegetation edits|Trial controls on foot. Terrain stride and biome IDs unchanged.|
|PROPOSED|Y-axis lighting preset, nutrient and pollution response scales, one-rotation recruitment trial|Experimental parameters only. No calendar or structural recovery rule implied.|
|IMPLEMENTED|P4 · Weather runs on the planetary clock. Ecology archive v4 includes regional water and mobile pollutants. Weather::water owns the body-local depth and current query.|866 shared nodes, bounded hourly updates and fixed drainage. Keep earlier soil supplements separate from mobile loads. See CodebaseAudit.md for validation and limits.|
|PROPOSED|Seed 73, 160 rotations per year, 0.46 rad seasonal tilt, 0.65 m tide amplitude, stage and oxygen response curves|Trial inputs only. No calendar, geography or migration decision.|
|IMPLEMENTED|P5 · Regional animal biomass, vegetation, groundwater withdrawals and ore on the Weather grid|YDREG 5 retains regional flows and extinction and restoration history. P6 callers receive actual yields. Global reintroduction requires a viable refuge.|
|PROPOSED|Grazer, predator and marine fish as representative populations, tonnes of biomass and ore, m³ of groundwater, 20-hour cohort updates, 10 kg viability and 2% founder release|Trial balancing values in src/fauna.cpp. No canonical species names, reserve sizes or economic conversion rates established.|
|IMPLEMENTED|P6 · Civilisation updates land settlements every 20 planetary hours after Weather and fauna. YDREG 6 persists regional accounts, damage and the pump outcome.|Dispatch stages 2 and 3 enqueue one successful repair at the next world hour. Catch-up honors that timestamp. Existing stages retain their meaning.|
|PROPOSED|Two unnamed interests compete for ore. Industry and civil works use tonnes of ore input. Food uses tonnes and water uses m³. One month is one twelfth of Weather's saved year for recovery trials.|Population, faction geography, agricultural and industrial rates, trade buffers and the 160-rotation year are balancing fixtures. No lore or definitive calendar established.|
|IMPLEMENTED|P7 · Accepted disturbances use body-local directions, planetary hours and an ordered event sequence. The regional economy owns reconstruction. YDREG 7 stores site history.|The same damaged mesh supplies terrain drawing and Jolt. Roads and entrances retain their authored routes. After repair a graded depression, changed cover and remnants identify the site.|
|PROPOSED|First-world trial uses 12 m impact footprints, eight visible repair stages, 1,024 permanent sites, one reserved pump outcome and 256 transient traffic stamps.|Keep counts, first and last hours and crash counts at each permanent site. At capacity, decline an additional distinct site atomically. These limits, spill quantities and hard-landing speed are implementation parameters pending playtesting.|
