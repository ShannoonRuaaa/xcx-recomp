#version 450
// The grass cards' G-buffer pass with the bend (runtime/grass_bend.c puts it in place of the game's translated
// vertex shader). Inputs and outputs are the game's: 0 texture coordinates, 1 the corner, 2 the card's place,
// 3 the tint; out 0 the coordinates, 1 the tint doubled, 2 the clip position with the scene's packed depth in z.
#extension GL_GOOGLE_include_directive : require
#include "grass_bend.glsl"

invariant gl_Position;

layout(location = 0) in vec4 i_uv;
layout(location = 1) in vec4 i_1;
layout(location = 2) in vec4 i_2;
layout(location = 3) in vec4 i_tint;
layout(location = 0) out vec4 o_uv;
layout(location = 1) out vec4 o_tint;
layout(location = 2) out vec4 o_clip;

void main() {
    gl_PointSize = sb.point_size;
    vec4 clip = gb_clip(gb_world(i_2, i_1, i_uv.y));
    gl_Position = clip;
    o_uv = vec4(i_uv.xy, 0.0, 1.0);
    o_tint = vec4(i_tint.xyz * 2.0, 1.0);
    precise float z = (clip.z - c3.c[23].y) * c3.c[23].z;
    o_clip = vec4(clip.xy, z, clip.w);
}
