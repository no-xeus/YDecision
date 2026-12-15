# Transportation

Walking, running, free-camera travel, a boardable ship and direct Spot travel exist. The debug chart can bypass travel constraints. Keep it usable for development.

Proposed route checks resolve origin and destination IDs, required capability, availability, duration and safe exit. Reuse Spot for physical approaches. Resolve independent maps through an arrival anchor when implemented. Preserve actor identity, mission stage and return location through failure. Only commit departure once the arrival can load.

|Mode|Required boundary|
|---|---|
|Ground vehicle|Surface contact, cabin entry and clear dismount|
|Atmospheric aircraft|Air operations within its supported envelope|
|Orbital craft|Explicit ascent and station approach capability|
|Interplanetary craft|Independent transfer between planets|
|Station jump|Eligible terminals and substantially shorter travel than conventional transfer|

Test that an atmospheric-only vehicle cannot accept a planetary transfer. Preserve hands, sleeves, seat clearance and camera alignment across control changes. See [spaceports](Spaceports.md).

## Inhabited journeys

[Spacecraft.md](Spacecraft.md) records the creator-confirmed interplanetary experience and the subset verified here. Route time, maintenance and passenger state must survive leaving the helm. Give locomotion and flight separate input ownership. Keep local flight assist distinct from route autopilot and station jump service. The latter remains faster than independent flight.
