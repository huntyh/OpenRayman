// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#version 450
#extension GL_GOOGLE_include_directive : require
#include "hdr_curve.inc"
#include "parameters.glsl"

layout(set = 0, binding = 0) uniform sampler2D composed;
layout(location = 0) out vec4 colour;

// rect: white's level (1 is 80 nits, as scRGB counts), the screen's headroom above white, and
// 1 for HDR10 instead of scRGB; w is 1 for rich colours.
void main()
{
    vec3 value = clamp(texelFetch(composed, ivec2(gl_FragCoord.xy), 0).rgb, vec3(0.0), vec3(65504.0));
    vec3 light = vec3(hdr_linear(value.r), hdr_linear(value.g), hdr_linear(value.b));
    // By the strongest channel, so a glow keeps its colour as it nears the screen's limit.
    float peak = max(light.r, max(light.g, light.b));
    if (peak > 1.0)
        light *= hdr_shoulder(peak, params.rect.y) / peak;
    light *= params.rect.x;
    // Rich colours: read the game's RGB as DCI-P3, about what a wide-gamut screen does with it in
    // normal mode, where Windows doesn't correct colours. White and greys don't change. scRGB holds
    // the colours outside its own primaries as negative values.
    if (params.rect.w > 0.5)
    {
        const mat3 p3_to_bt709 = mat3(1.224940, -0.042057, -0.019638, -0.224940, 1.042057, -0.078636, -0.000000, 0.000000, 1.098274);
        light = p3_to_bt709 * light;
    }
    if (params.rect.z > 0.5)
    {
        const mat3 bt2020 = mat3(0.627404, 0.069097, 0.016391, 0.329283, 0.919540, 0.088013, 0.043313, 0.011362, 0.895595);
        light = clamp(bt2020 * light * 80.0 / 10000.0, vec3(0.0), vec3(1.0));
        light = vec3(hdr_pq(light.r), hdr_pq(light.g), hdr_pq(light.b));
    }
    colour = vec4(light, 1.0);
}
