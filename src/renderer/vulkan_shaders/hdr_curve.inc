// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
// Shared by the HDR output shader and the C++ tests.
// The composed picture holds the game's own encoded values, where 1 is the menus' white and
// overlapping glows go above it. Returns light, in multiples of that white. Up to 1 this is the
// plain 2.2 curve of the monitors the game was made for. The sRGB curve Windows uses for normal
// windows on an HDR screen lifts near-black up to 9 times, which washed the dark levels out (user,
// 2026-12-22). Above 1 it goes on in a straight line at the slope the curve ends with, so glows
// get brighter without running away.
float hdr_linear(float value)
{
    if (value <= 0.0f)
        return 0.0f;
    if (value <= 1.0f)
        return pow(value, 2.2f);
    return 1.0f + (value - 1.0f) * 2.2f;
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

// How far to move a colour from its grey: 1 leaves it, 2 doubles its distance. Going up, a colour
// nears the strongest the screen can make (its weakest part at 0) without reaching it, so colours
// that are strong already, skin among them, move less and keep their detail.
float hdr_colour_amount(float strength, float least, float grey)
{
    const float extra = strength - 1.0f;
    if (extra <= 0.0f || grey <= least)
        return strength;
    const float room = least / (grey - least);
    return 1.0f + extra * room / (extra + room);
}

// SMPTE ST 2084 for HDR10; 1 is 10000 nits.
float hdr_pq(float light)
{
    const float power = pow(light, 0.1593017578125f);
    return pow((0.8359375f + 18.8515625f * power) / (1.0f + 18.6875f * power), 78.84375f);
}
