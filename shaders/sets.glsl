// What the card keeps between drawings. All shaders share these.
layout(set = 0, binding = 0) uniform sampler2D scene_tex;
layout(set = 0, binding = 1) uniform sampler2D depth_tex;
layout(set = 0, binding = 2) uniform sampler2DArray sun_tex;      // what is left of sunlight: across direction, up height
layout(set = 0, binding = 3) uniform sampler2DArray again_tex;    // light scattered more than once
layout(set = 0, binding = 4) uniform sampler2DArray dome_tex;     // light of the whole sky on level ground
layout(set = 0, binding = 5) uniform sampler2DArray high_tex;     // heights of the ground around, see relief.glsl
layout(set = 0, binding = 6) uniform sampler2DArray shade_tex;    // how high its shadow reaches, and how soft it is
layout(set = 0, binding = 7) uniform sampler3D puff_tex;          // noise for clouds
layout(set = 0, binding = 8) uniform sampler2D cloud_tex;         // clouds: light, and share of what is behind that still shows
layout(set = 0, binding = 9) uniform sampler2D cloud_old_tex;     // the same of the last frame
layout(set = 0, binding = 10) uniform sampler2D cloud_far_tex;    // how far they are
layout(set = 0, binding = 11) uniform sampler2D cloud_old_far_tex;
layout(set = 0, binding = 12) uniform sampler2D ship_tex;         // the ship seen from the sun, see ship.glsl
layout(set = 0, binding = 13) uniform sampler2D suit_tex;         // the person, the same way
layout(set = 0, binding = 14) uniform sampler2D props_tex;        // the assets near the camera, the same way (src/assets.h)
layout(set = 0, binding = 15) uniform sampler2D grass_tex;       // Poly Haven, filtered linear RGB times coverage
layout(set = 0, binding = 16) uniform sampler2D head_tex;        // the scanned head alone, seen from the sun, finer
layout(set = 0, binding = 17) uniform sampler2D hair_tex;        // the nearest of its hairs, the same way
layout(set = 0, binding = 18) uniform sampler2D face_color;      // portrait.bin: the face, then the back of the head
layout(set = 0, binding = 19) uniform sampler2D face_normal;
layout(set = 0, binding = 20) uniform sampler2D face_stuff;      // roughness, light in pores, lips
layout(set = 0, binding = 21) uniform sampler2D back_color;
layout(set = 0, binding = 22) uniform sampler2D back_normal;
layout(set = 0, binding = 23) uniform sampler2D back_stuff;
layout(set = 0, binding = 24) uniform sampler2D eye_color;       // linear colour, relief of the iris
