// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#version 450
#extension GL_GOOGLE_include_directive : require
#include "coordinates.glsl"
#include "parameters.glsl"

layout(constant_id = 0) const bool dialog = false;
layout(location = 0) in vec2 position;
layout(location = 1) in vec4 colour;
layout(location = 2) in vec2 uv;
layout(location = 0) out vec2 v_uv;
layout(location = 1) out vec4 v_colour;
void main()
{
    vec2 clip = dialog ? position / vec2(320.0, 240.0) : position / params.extent * 2.0;
    gl_Position = vulkan_clip(vec4(clip.x - 1.0, 1.0 - clip.y, 0.0, 1.0));
    v_colour = dialog ? clamp(colour, 0.0, 1.0) : colour;
    v_uv = uv;
}
