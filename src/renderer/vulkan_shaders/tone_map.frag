// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#version 450
#extension GL_GOOGLE_include_directive : require
#include "tone_curve.inc"

// Set when the pipeline is made: the SDR one compiles without the branch.
layout(constant_id = 0) const bool to_hdr_screen = false;
layout(set = 0, binding = 0) uniform sampler2D scene;
layout(location = 0) out vec4 colour;

void main()
{
    vec4 pixel = texelFetch(scene, ivec2(gl_FragCoord.xy), 0);
    // Scene shaders still produce the original authored RGB values in this experiment.
    // Many overlapping additive sprites can overflow half floats to +Inf; Inf * 0 would be a NaN (black).
    vec3 rgb = clamp(pixel.rgb, vec3(0.0), vec3(65504.0));
    // Going to an HDR screen: the glows stay as bright as they are, hdr_output.frag fits them to it.
    if (to_hdr_screen)
    {
        colour = vec4(rgb, pixel.a);
        return;
    }
    float luminance = dot(rgb, vec3(0.2126, 0.7152, 0.0722));
    float mapped = tone_map_luminance(luminance);
    if (luminance > 0.0)
        rgb *= mapped / luminance;
    float peak = max(rgb.r, max(rgb.g, rgb.b));
    if (peak > 1.0)
        rgb = mix(vec3(mapped), rgb, (1.0 - mapped) / (peak - mapped));
    colour = vec4(rgb, pixel.a);
}
