# Missions and dialogue

Keep linear main progression alongside optional work, exploration and independent planet or station activities. The current dispatch is a usable migration fixture.

|dispatch.txt|Meaning|Next contact|
|---|---|---|
|0|Available|planet-01 offers the seal|
|1|Seal in transit|rail-01 signs the receipt|
|2|Receipt in transit|planet-01 records completion|
|3|Complete|Repeat dialogue only|

The object exists as dialogue state. Actor IDs are stable but lines, objective text and transitions live in Residents. Saving uses temporary replacement. A failed write warns and leaves the session ahead of disk.

Proposed extraction separates definition ID, prerequisites, ordered and optional objectives, actor and location references, completion events and failure or recovery rules from per-save progress. Translate legacy stages explicitly. A contact emits an event by ID even if its scene was reloaded. Do not hold resident pointers across unloads. Test wrong order, repeated talk, optional detours, interrupted saves, relaunch at every stage, destination changes and missing contacts. Keep exploration available throughout.
