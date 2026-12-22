// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
// Shared by the HDR output shader and the C++ tests.
// The composed picture holds the game's own encoded values, where 1 is the menus' white and
// overlapping glows go above it. Returns light, in multiples of that white. Up to 1 this is the
// sRGB curve, what Windows does with a normal picture on an HDR screen; above it goes on in a
// straight line at the slope the curve ends with, so glows get brighter without running away.
float hdr_linear(float value)
{
    if (value <= 0.04045f)
        return value / 12.92f;
    if (value <= 1.0f)
        return pow((value + 0.055f) / 1.055f, 2.4f);
    return 1.0f + (value - 1.0f) * 2.4f / 1.055f;
}

// Light above white bends toward the brightest the screen shows (headroom, in multiples of white).
float hdr_shoulder(float light, float headroom)
{
    const float range = headroom - 1.0f;
    if (light <= 1.0f)
        return light;
    if (range <= 0.0f)
        return 1.0f;
    return headroom - range * range / (range + (light - 1.0f));
}

// SMPTE ST 2084 for HDR10; 1 is 10000 nits.
float hdr_pq(float light)
{
    const float power = pow(light, 0.1593017578125f);
    return pow((0.8359375f + 18.8515625f * power) / (1.0f + 18.6875f * power), 78.84375f);
}
