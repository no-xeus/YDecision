# Shared customization

Look is the editable description for player and residents. Its 32 slots refer to baked kinds. The text format uses stable place names, a tab and a kind or numeric values. Unknown names retain fallback values. Save the selected Look, never the temporary visibility result. Preserve case, existing names, RGB display values, alpha as dye strength and defaults for missing fields. CRLF names now work alongside LF.

Look::now resolves helmet, pack, headwear, implant, scarf, hair and seated restrictions. BodyFile::hides applies garment coverage. Pose::visible applies the same part filter to both views and keeps the full shadow. The eye pass omits the helmet, face, hair, headwear, implant and scarf. Keep the shared body until visual evidence justifies another mesh. Tests compare all ten presets in four air and seat combinations, including both hands. This checks submission eligibility, not clipping.

## Proposed creator flow

1. Save a baseline. Edit build, proportions, facial structure, skin, age, eyes, hair, facial hair and personal marks independently. Preview walk, turn and seat.
2. Select [reconstruction](Cybernetics.md) per side. Linking should be explicit. Preserve the opposite sleeve, face and colors when changing a forearm.
3. Preview [layers](Clothing.md), finish, color, condition, scars and tattoos. Explain conflicts locally and offer compatible cuffs. Show covered details before committing.
4. Compare a hand interaction in both views and reopen the saved description on a resident. Add optional named fields with migration fixtures before expanding slots. Audit 32-bit coverage masks separately from slot count. Reuse shared geometry and per-pose parameters.

## Implemented controls

F1 → Who you are → Facial detail exposes jaw width, cheek volume, nose projection, chin length, iris lightness, brow thickness, hair lightness and freckles. The optional features and finishing rows each store four values clamped to [-1, 1]. Older descriptions inherit missing values from the supplied fallback. Preserve the order of existing builds when extending BUILD_SHAPES. Slender, Stocky and Heavy expand the set to eight. Chest, abdomen and hip shaping applies to clothing too.

Four source heads still constrain identity. Inspect eyes in shade, hair at the silhouette and jaw motion in profile before accepting a new preset. The portrait shader adds procedural detail over existing vertex colors. Close-up skin, corneal depth and hair density remain areas for improvement.
