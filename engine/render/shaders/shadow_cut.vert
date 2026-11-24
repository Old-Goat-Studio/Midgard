// SPDX-License-Identifier: Apache-2.0
// The shadow pass for cut-out materials (leaves, grass: glTF's alpha MASK): positions into one
// cascade of the sun's shadow map, with their uv for shadow_cut.frag.
#version 450

layout(push_constant) uniform Push {
    mat4 model_light;  // model, then the cascade's light view and projection
    vec4 cut;          // x: the material's alpha cutoff, y: its base colour's alpha
} pc;

layout(location = 0) in vec3 in_position;
layout(location = 2) in vec2 in_uv;

layout(location = 0) out vec2 v_uv;

void main() {
    v_uv = in_uv;
    gl_Position = pc.model_light * vec4(in_position, 1.0);
}
