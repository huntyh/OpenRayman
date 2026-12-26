// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#version 450
#extension GL_GOOGLE_include_directive : require
#include "hdr_curve.inc"

// levels: white's level (1 is 80 nits, as scRGB counts), the screen's headroom above white, and
// 1 for HDR10 instead of scRGB; w is the colour strength from the Options.
// colours: the game's RGB, read as the screen's own red, green and blue, to BT.709; by columns.
// Their w: how much of white's brightness each makes.
layout(push_constant) uniform OutputParameters
{
    vec4 levels;
    vec4 colours[3];
} params;
layout(set = 0, binding = 0) uniform sampler2D composed;
layout(location = 0) out vec4 colour;

void main()
{
    vec3 value = clamp(texelFetch(composed, ivec2(gl_FragCoord.xy), 0).rgb, vec3(0.0), vec3(65504.0));
    vec3 light = vec3(hdr_linear(value.r), hdr_linear(value.g), hdr_linear(value.b));
    // Colour strength: away from the grey of the same brightness, on the line through the colour, so
    // neither brightness nor hue moves.
    float grey = dot(light, vec3(params.colours[0].w, params.colours[1].w, params.colours[2].w));
    float least = min(light.r, min(light.g, light.b));
    if (grey > least * 1.0001)
        light = max(vec3(grey) + (light - vec3(grey)) * hdr_colour_amount(params.levels.w, least, grey), vec3(0.0));
    // By the strongest channel, so a glow keeps its colour as it nears the screen's limit.
    float peak = max(light.r, max(light.g, light.b));
    if (peak > 1.0)
        light *= hdr_shoulder(peak, params.levels.y) / peak;
    light *= params.levels.x;
    // With HDR off Windows doesn't correct colours: the screen shows the game's RGB with its own red,
    // green and blue. The same here. White and greys don't change. scRGB holds the colours outside
    // its own primaries as negative values.
    light = mat3(params.colours[0].rgb, params.colours[1].rgb, params.colours[2].rgb) * light;
    if (params.levels.z > 0.5)
    {
        const mat3 bt2020 = mat3(0.627404, 0.069097, 0.016391, 0.329283, 0.919540, 0.088013, 0.043313, 0.011362, 0.895595);
        light = clamp(bt2020 * light * 80.0 / 10000.0, vec3(0.0), vec3(1.0));
        light = vec3(hdr_pq(light.r), hdr_pq(light.g), hdr_pq(light.b));
    }
    colour = vec4(light, 1.0);
}
