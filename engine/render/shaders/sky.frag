// SPDX-License-Identifier: Apache-2.0
// The sky along each pixel's view direction, with fog in front of it (render/atmosphere.h).
#version 450
#extension GL_GOOGLE_include_directive : require

#include "frame.glsl"
#include "atmosphere.glsl"

// The moons' pictures (the environment's moon_textures material: its first four maps).
layout(set = 1, binding = 0) uniform sampler2D moon_map0;
layout(set = 1, binding = 1) uniform sampler2D moon_map1;
layout(set = 1, binding = 2) uniform sampler2D moon_map2;
layout(set = 1, binding = 3) uniform sampler2D moon_map3;

layout(location = 0) in vec2 v_ndc;

vec4 moon_picture(int i, vec2 uv) {
    if (i == 0) return texture(moon_map0, uv);
    if (i == 1) return texture(moon_map1, uv);
    if (i == 2) return texture(moon_map2, uv);
    return texture(moon_map3, uv);
}

// The moons over the sky (and its stars): each a round picture facing the camera, its sun-side
// lit (its phase), its dark side a faint grey, hiding what's behind it where the sky is dark
// (by day only its lit side shows, pale, as the Moon does).
vec3 apply_moons(vec3 color, vec3 d) {
    const vec3 sun = normalize(frame.sky_sun.xyz);
    const float dark = 1.0 - clamp(dot(color, vec3(0.2126, 0.7152, 0.0722)) * 4.0, 0.0, 1.0);
    for (int i = 0; i < 4; ++i) {
        const float s = frame.moon_dir[i].w;
        if (s <= 0.0) continue;
        const vec3 m = normalize(frame.moon_dir[i].xyz);
        if (dot(d, m) <= sqrt(max(1.0 - s * s, 0.0)) - 1e-4) continue;
        // Across the disc: "up" on it towards the sky's up as seen, so pictures stand upright.
        vec3 right = cross(m, frame.up.xyz);
        if (dot(right, right) < 1e-6) right = cross(m, vec3(1.0, 0.0, 0.0));
        right = normalize(right);
        const vec3 above = cross(right, m);
        const vec2 xy = vec2(dot(d, right), dot(d, above)) / s;
        const float r2 = dot(xy, xy);
        if (r2 >= 1.0) continue;
        const float edge = 1.0 - smoothstep(0.96, 1.0, r2);  // (a soft rim)
        // The ball's surface here, facing back along the view; lit where it faces the sun.
        const vec3 n = right * xy.x + above * xy.y - m * sqrt(1.0 - r2);
        const float light = smoothstep(-0.05, 0.12, dot(n, sun));
        vec3 albedo = vec3(0.78, 0.77, 0.74);
        float cover = 1.0;
        if (frame.moon_look[i].y > 0.5) {
            const vec4 p = moon_picture(i, vec2(xy.x, -xy.y) * 0.5 + 0.5);
            albedo = p.rgb;
            cover = p.a;
        }
        const float a = edge * cover;
        const vec3 lit = albedo * (light * frame.moon_look[i].x * 1.6 + 0.025);
        color = color * (1.0 - a * dark) + lit * a;
    }
    return color;
}
layout(location = 0) out vec4 out_color;

void main() {
    // The view direction: this pixel on the near plane, relative to the camera.
    const vec4 p = frame.inverse_view_proj * vec4(v_ndc, 0.0, 1.0);
    const vec3 d = normalize(p.xyz / p.w);
    // The sky behind clouds and haze; the stars and moons over it, also behind the clouds,
    // but showing through the haze more than the sky does (bright points in the dark).
    const vec3 sky = sky_radiance(d);
    const vec3 plain = apply_clouds(sky, d);
    const vec3 night = apply_clouds(apply_moons(apply_stars(sky, d), d), d);
    const vec3 offset = d * frame.fog_params.w;
    const float through = exp(-0.2 * max(fog_depth(offset), 0.0));
    out_color = vec4(apply_fog(plain, offset) + (night - plain) * through, 1.0);
}
