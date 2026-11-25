// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#version 450
layout(location = 0) in vec2 v_uv;
layout(location = 1) in vec4 v_colour;
layout(location = 0) out vec4 o_color;
layout(set = 0, binding = 0) uniform sampler2D image;
void main() { o_color = texture(image, v_uv) * v_colour; }
