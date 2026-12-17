#version 450
// The grass cards' depth prepass with the bend (runtime/grass_bend.c puts it in place of the game's translated
// vertex shader). Inputs and outputs are the game's: 0 texture coordinates, 1 the corner, 2 the card's place; out 0
// the coordinates.
#extension GL_GOOGLE_include_directive : require
#include "grass_bend.glsl"

invariant gl_Position;

layout(location = 0) in vec4 i_uv;
layout(location = 1) in vec4 i_1;
layout(location = 2) in vec4 i_2;
layout(location = 0) out vec4 o_uv;

void main() {
    gl_PointSize = sb.point_size;
    gl_Position = gb_clip(gb_world(i_2, i_1, i_uv.y));
    o_uv = vec4(i_uv.xy, 0.0, 1.0);
}
