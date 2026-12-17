// Shared by the grass card vertex shaders (grass_bend_*.vert), which runtime/grass_bend.c puts in place of the game's
// translated ones. Every pass that draws a card must compute the same position bit for bit (the color pass tests
// against the depth prepass), so the position comes from this one function in all of them, with `precise` math.
//
// The game's card shader: world position = input 2 (the card's place, per instance) + input 1 (the corner, per vertex),
// then the view projection in c3 rows 7..10 and the packed depth from row 23. The corners are not a shape around the
// card's foot: an earlier pass writes them per (type, bucket) each frame, facing the camera and with the game's own
// sway, so the height of a vertex comes from its texture coordinate instead (input 0: v 1 at the foot, 0 at the tip;
// the cards' own shape is about 0.9 m tall, which GB_CARD_HEIGHT takes for all of them).
#define GB_CARD_HEIGHT 0.9

layout(set = 0, binding = 0, std140) uniform support_buffer {
    layout(offset = 1392) float point_size;
    layout(offset = 1424) vec4 gb_push;       // x: movers, y: largest lean (radians), z: height band (m), w: push width (m)
    layout(offset = 1440) vec4 gb_mover[8];   // xyz: a mover's feet, w: its body's radius on the ground (m)
    layout(offset = 1568) vec4 gb_trail_n;    // x: path pieces in gb_trail, yzw: a circle around them all (x, z, radius)
    layout(offset = 1584) vec4 gb_trail[192]; // two a piece: its ends (x, z, x, z); then its height, the mover's body
                                              // radius (m) and how bent the grass still is at each end (0..1)
} sb;

layout(set = 0, binding = 1, std140) uniform vp_c3 {
    vec4 c[4096];
} c3;

// How much a mover dy above or below the card still bends it: less over the last half meter of the height band.
float gb_level(float dy) { return 1.0 - smoothstep(sb.gb_push.z - 0.5, sb.gb_push.z, abs(dy)); }

vec3 gb_bend(vec3 base, float tip) {
    float h = tip * GB_CARD_HEIGHT;   // the vertex's height over the card's foot: the foot stays put
    precise vec3 off = vec3(0.0);   // everything below that leads to it is precise too
    // Movers: the card leans away from the nearest one, the full lean inside its body (0 m for a person) and fading
    // over the push width beyond it, so a big creature flattens a visible ring around itself, not only under its belly
    float lean = 0.0;
    vec2 away = vec2(0.0);
    int n = int(sb.gb_push.x);
    for (int i = 0; i < 8; i++) {
        if (i >= n) break;
        vec4 m = sb.gb_mover[i];
        vec2 d = base.xz - m.xz;
        float dist = length(d);
        if (dist >= m.w + sb.gb_push.w || abs(base.y - m.y) > sb.gb_push.z) continue;
        float f = (1.0 - smoothstep(m.w, m.w + sb.gb_push.w, dist)) * gb_level(base.y - m.y);
        if (f > lean) lean = f, away = dist > 0.001 ? d / dist : vec2(1.0, 0.0);
    }
    // Trail: the paths movers took, in straight pieces; the grass along each stays bent away from the path and rises
    // again as it ages (runtime/grass_bend.c). Cards outside the circle around all of them skip the list.
    int nt = distance(base.xz, sb.gb_trail_n.yz) < sb.gb_trail_n.w ? int(sb.gb_trail_n.x) : 0;
    for (int i = 0; i < 96; i++) {
        if (i >= nt) break;
        vec4 e = sb.gb_trail[2 * i], k = sb.gb_trail[2 * i + 1];
        vec2 path = e.zw - e.xy, from = base.xz - e.xy;
        float along01 = clamp(dot(from, path) / max(dot(path, path), 1e-6), 0.0, 1.0);
        vec2 d = from - path * along01;
        float dist = length(d);
        if (dist >= k.y + sb.gb_push.w || abs(base.y - k.x) > sb.gb_push.z) continue;
        float f = mix(k.z, k.w, along01) * (1.0 - smoothstep(k.y, k.y + sb.gb_push.w, dist)) * gb_level(base.y - k.x);
        if (f > lean) lean = f, away = dist > 0.001 ? d / dist : vec2(1.0, 0.0);
    }
    float a = lean * sb.gb_push.y;
    off.xz = away * (h * sin(a));
    off.y = h * (cos(a) - 1.0);
    return off;
}

// place: the card's world position (input 2, per instance); corner: this vertex's offset (input 1, per vertex);
// v: the texture's v (1 at the card's foot, 0 at its tip).
vec3 gb_world(vec4 place, vec4 corner, float v) {
    precise vec3 p = place.xyz + corner.xyz;   // the game's own sum
    if (sb.gb_push.x < 0.5 && sb.gb_trail_n.x < 0.5) return p;   // no movers or trail: the game's position exactly
    precise vec3 q = p + gb_bend(place.xyz, clamp(1.0 - v, 0.0, 1.0));
    return q;
}

vec4 gb_clip(vec3 p) {
    precise vec4 r;
    r.x = fma(p.z, c3.c[7].z, fma(p.y, c3.c[7].y, p.x * c3.c[7].x)) + c3.c[7].w;
    r.y = fma(p.z, c3.c[8].z, fma(p.y, c3.c[8].y, p.x * c3.c[8].x)) + c3.c[8].w;
    r.z = fma(p.z, c3.c[9].z, fma(p.y, c3.c[9].y, p.x * c3.c[9].x)) + c3.c[9].w;
    r.w = fma(p.z, c3.c[10].z, fma(p.y, c3.c[10].y, p.x * c3.c[10].x)) + c3.c[10].w;
    return r;
}
