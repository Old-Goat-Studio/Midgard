// SPDX-License-Identifier: Apache-2.0
// The shadow pass for cut-out materials: only the points the colour pass draws cast a shadow (a
// leaf's shape, not its card's square).
#version 450

layout(push_constant) uniform Push {
    mat4 model_light;
    vec4 cut;  // x: the material's alpha cutoff, y: its base colour's alpha
} pc;

layout(set = 0, binding = 0) uniform sampler2D base_color_map;  // the material's (set 1 elsewhere)

layout(location = 0) in vec2 v_uv;

void main() {
    if (texture(base_color_map, v_uv).a * pc.cut.y < pc.cut.x) discard;
}
