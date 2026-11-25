// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
// Convert OpenGL homogeneous clip coordinates for a positive-height Vulkan viewport.
vec4 vulkan_clip(vec4 position)
{
    return vec4(position.x, -position.y, (position.z + position.w) * 0.5, position.w);
}

vec2 opengl_window_position(vec2 position, float height)
{
    return vec2(position.x, height - position.y);
}
