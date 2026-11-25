// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#version 450
#extension GL_GOOGLE_include_directive : require
#include "coordinates.glsl"
#include "parameters.glsl"

layout(constant_id = 0) const bool browser = false;
layout(location = 0) out vec2 v_uv;
void main()
{
    vec2 corner = vec2(float(gl_VertexIndex & 1), float(gl_VertexIndex >> 1));
    v_uv = vec2(corner.x, 1.0 - corner.y);
    vec2 clip = mix(params.rect.xy, params.rect.zw, corner);
    if (browser)
    {
        // GL includes the bottom edge at exact pixel centres. Snap the Vulkan edges to
        // pixel boundaries to cover the same rows, while interpolating the original UVs.
        vec2 edges = (1.0 - params.rect.wy) * (params.extent.y * 0.5);
        float edge = mix(edges.x, edges.y, v_uv.y);
        // Allow for float error when converting a half-pixel tie from clip space.
        float raster_edge = roundEven(edge * 256.0) / 256.0;
        if (fract(raster_edge) == 0.5)
        {
            float snapped = ceil(raster_edge);
            clip.y = 1.0 - snapped * (2.0 / params.extent.y);
            v_uv.y = (snapped - edges.x) / (edges.y - edges.x);
        }
    }
    gl_Position = vulkan_clip(vec4(clip, 0.0, 1.0));
}
