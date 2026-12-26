// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#include <doctest/doctest.h>
#include <cmath>
#include <limits>

namespace
{
using std::pow;
#include <renderer/vulkan_shaders/tone_curve.inc>
#include <renderer/vulkan_shaders/hdr_curve.inc>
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

TEST_CASE("HDR colour strength: 100% changes nothing, more never leaves the screen's range")
{
	const float grey = 0.4f, skin = 0.15f, pale = 0.35f; // skin's and a pale colour's weakest part
	CHECK(hdr_colour_amount(1.0f, skin, grey) == 1.0f);
	CHECK(hdr_colour_amount(0.5f, skin, grey) == 0.5f);
	CHECK(hdr_colour_amount(1.3f, skin, grey) > 1.1f);
	CHECK(hdr_colour_amount(1.3f, skin, grey) < hdr_colour_amount(1.3f, pale, grey));
	CHECK(hdr_colour_amount(1.3f, pale, grey) < 1.3f);
	CHECK(hdr_colour_amount(2.0f, 0.0f, grey) == 1.0f); // already as strong as can be
	CHECK(hdr_colour_amount(2.0f, 0.0f, 0.0f) == 2.0f); // black and grey: nothing to move, and a number
	CHECK(hdr_colour_amount(2.0f, grey, grey) == 2.0f);
	float previous = 0.0f; // detail stays: a weaker part that was larger stays larger
	for(int i = 1; i < 40; i++)
	{
		const float least = float(i) / 100.0f, moved = grey + (least - grey) * hdr_colour_amount(2.0f, least, grey);
		CHECK(moved > previous);
		previous = moved;
	}
}

TEST_CASE("HDR output keeps the normal picture and lets glows rise to the screen's peak")
{
	CHECK(hdr_linear(0.0f) == 0.0f);
	CHECK(hdr_linear(0.5f) == doctest::Approx(0.21764f)); // 2.2
	CHECK(hdr_linear(5.0f / 255.0f) < 0.0002f); // near-black stays dark (sRGB: 0.0015)
	CHECK(hdr_linear(1.0f) == doctest::Approx(1.0f));
	CHECK(hdr_linear(1.001f) - 1.0f == doctest::Approx(1.0f - hdr_linear(0.999f)).epsilon(0.02)); // no kink at white
	CHECK(hdr_shoulder(0.7f, 4.0f) == 0.7f);
	CHECK(hdr_shoulder(1.0f, 4.0f) == 1.0f);
	CHECK(hdr_shoulder(5.0f, 1.0f) == 1.0f); // a screen with nothing above white
	float previous = 1.0f;
	for(int i = 101; i < 4000; ++i)
	{
		const float mapped = hdr_shoulder(float(i) / 100.0f, 4.0f);
		CHECK(mapped > previous);
		CHECK(mapped < 4.0f);
		previous = mapped;
	}
	CHECK(hdr_pq(0.0f) == doctest::Approx(0.0f).epsilon(0.001));
	CHECK(hdr_pq(0.01f) == doctest::Approx(0.5081f).epsilon(0.001)); // 100 nits
	CHECK(hdr_pq(1.0f) == doctest::Approx(1.0f).epsilon(0.001));
}
