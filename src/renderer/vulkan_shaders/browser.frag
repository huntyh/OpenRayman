// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#version 450
#extension GL_GOOGLE_include_directive : require
#include "coordinates.glsl"
#include "parameters.glsl"

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 o_color;
layout(set = 0, binding = 0) uniform sampler2D u_texture;
void main()
{
    vec2 cell = floor(opengl_window_position(gl_FragCoord.xy, params.extent.y) / 8.0);
    vec3 background = mix(vec3(0.30), vec3(0.42), mod(cell.x + cell.y, 2.0));
    vec4 texel = texture(u_texture, v_uv);
    o_color = vec4(mix(background, texel.rgb, texel.a), 1.0);
}
