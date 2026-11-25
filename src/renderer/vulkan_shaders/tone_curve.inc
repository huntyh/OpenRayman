// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
// Shared by the output shader and the C++ tests. Exposure is fixed at 0 EV.
// The shoulder has slope 1 at the knee and approaches white as luminance increases.
float tone_map_luminance(float luminance)
{
    const float knee = 0.8f;
    const float range = 1.0f - knee;
    if (luminance <= knee)
        return luminance;
    return 1.0f - range * range / (range + (luminance - knee));
}
