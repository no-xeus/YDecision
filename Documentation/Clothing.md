# Clothing

Target independent fitted base, inner shirt, lower garment, intermediate layer, jacket, draped outerwear, protective layer, gloves and footwear, headwear, then bags and accessories. Current top, paired sleeves, trousers, paired legs, wrap, footwear and accessories support selected combinations. Shoes share foot choices. Long fabric follows bones.

Use contemporary, oversized, technical, nomadic, repaired, industrial, corporate, ceremonial and pressurized garments. Offer open and closed fronts, hood positions, rolled sleeves, asymmetric drape and altered cuffs. A repeated patch should stay on the same fabric through wearing states. Distinguish new, maintained, used, weathered, damaged, repaired and salvaged surfaces. Store lasting repairs separately from transient rain or dust.

Proposed fit gate from guide pp. 7 and 12: exchange two looks between broad and slender bodies. Inspect shoulder, wrist, waist and hip seams in standing, seated, crouched and overhead reaches. Compare both views. Check cape versus seat, hood versus hair and fitted cuffs versus exposed joints. Measure draw cost and resolve coverage before adding simulated cloth.

## Fitting pass and measurements, 2026-12-15

models/fit.py generates a separate mesh with tucked waists, fitted inner necklines, adjusted straps, cap, cuffs and drape. Keep the original mesh and skeleton unchanged. The pose and vertex stages add arm and leg clearance. This remains a skinned approximation. Inspect wraps around bent elbows in motion and check seated hips before sign-off.

Run `cmake --build build --target check_fit` with fitting enabled, Python, NumPy and Blender. tools/fit_poses.cpp exports settled poses and tools/check_fit.py counts intersecting triangle pairs with Blender. Each row aggregates one sample per preset across ten presets. Entries show original → fitted.

|Pose|Top vs trousers|Body including hands vs trousers|Body vs harness|
|---|---:|---:|---:|
|Idle|13990 → 988|12039 → 1278|1533 → 8|
|Running|12975 → 992|4532 → 3219|1309 → 152|
|Seated|15754 → 4678|763 → 547|0 → 0|

Topology differs and hidden seams count. These numbers measure geometric contacts only. They exclude wrap, hair, headwear and upper sleeve fit. The seated sample lacks a cockpit reach target. Review rendered motion, seat controls and first-person views separately. The diagnostic reports counts without a pass threshold.
