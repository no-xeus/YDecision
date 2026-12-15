# People and rig

Keep identity recognizable after a change of shell, job or clothing. Full_Character_Design.pdf pp. 3–5 proposes a neutral 180 cm study with a 24 cm head, shoulders 1.8–2.2 head heights across, crotch near 90 cm and knees near 130 cm from the crown. Use 7.5–8 heads as a starting range. Check bare feet to crown, front and profile, relaxed wrists near crotch and fingertips near mid-thigh. Vary lean, athletic, muscular, slender, broad, stocky, heavy and older bodies independently of occupation and reconstruction. Sculpt facial asymmetry, varied fat and muscle distribution, realistic hands, feet and age changes.

## Existing development asset

The enclosed white, black and red figure is the Full replacement preset in src/look.cpp. The cached front render shows a dark enclosed visor, segmented plates, exposed ribbed actuators and red panels. The preset name does not settle who is inside. models/body.py assembles shell, dark joints, red markings, visor, rubber, muscle and metal surfaces. models/person.py adds fitted human parts. The shared body.mesh revision 1 header records 297 part records, 38 mechanical links, 1,757,786 vertices, 9,169,140 indices and four tones. Figure merges compatible adjacent ranges. Packed vertices carry weights, surface and color. Shader material branches add wear and fabric response.

The 22 runtime bones in moves.h and parent indices in moves.bin form these chains on both sides.

- Pelvis → Spine1 → Spine2 → Spine3 → Neck → Head
- Spine3 → ClavicleL/R → UpperArmL/R → LowerArmL/R → HandL/R
- Pelvis → ThighL/R → CalfL/R → FootL/R → BallL/R

Authoring uses Root, spine_01 and side suffixes such as hand_l. Finger joints exist in skeleton.json beyond the runtime chains. Keep rest transforms, recording order and link anchors aligned. Movement uses 30 Hz recordings with runtime matching, contact correction and procedural poses. Hand targets use wrist, finger direction and hand back. Pack, guards and clothing use slots and bone weights. No general equipment socket catalogue was identified. Sim uses a 1.8 m capsule of radius 0.3 m and 1.68 m eyes. Cosmetic stature does not resize it.

The rig can prototype a chassis, alternative limb shells, materials and garments. A fitted human face on machinery already works. Continuous artificial skin across actuators needs deformation and seam trials. Preserve the original and test variants against walking, sitting, reaching and both views. See [customization](CharacterCustomization.md).
