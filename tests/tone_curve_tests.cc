// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#include <doctest/doctest.h>
#include <limits>

namespace
{
#include <renderer/vulkan_shaders/tone_curve.inc>
}

TEST_CASE("Vulkan tone curve leaves black and values below the knee alone")
{
	CHECK(tone_map_luminance(0.0f) == 0.0f);
	CHECK(tone_map_luminance(0.1f) == 0.1f);
	CHECK(tone_map_luminance(0.5f) == 0.5f);
	CHECK(tone_map_luminance(0.8f) == 0.8f);
}

TEST_CASE("Vulkan tone curve rolls highlights toward white without exceeding it")
{
	CHECK(tone_map_luminance(0.9f) < 0.9f);
	CHECK(tone_map_luminance(2.0f) > tone_map_luminance(1.0f));
	CHECK(tone_map_luminance(10.0f) < 1.0f);
	float previous = 0.0f;
	for (int i = 1; i <= 1000; ++i)
	{
		const float mapped = tone_map_luminance(float(i) / 100.0f);
		CHECK(mapped >= previous);
		CHECK(mapped <= 1.0f);
		previous = mapped;
	}
	CHECK(tone_map_luminance(std::numeric_limits<float>::max()) <= 1.0f);
}
