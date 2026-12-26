// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#include <doctest/doctest.h>
#include <renderer/screen_colours.h>

using namespace openrayman;

TEST_CASE("HDR colours: a screen's own primaries become BT.709")
{
	const auto same = to_bt709(bt709_primaries);
	for(int r = 0; r < 3; r++)
		for(int c = 0; c < 3; c++)
			CHECK(same[r][c] == doctest::Approx(r == c ? 1.0 : 0.0).epsilon(1e-6));

	const auto p3 = to_bt709(p3_primaries); // the published DCI-P3 (D65) to BT.709 matrix
	CHECK(p3[0][0] == doctest::Approx(1.22494).epsilon(1e-4));
	CHECK(p3[0][1] == doctest::Approx(-0.22494).epsilon(1e-4));
	CHECK(p3[1][0] == doctest::Approx(-0.042057).epsilon(1e-3));
	CHECK(p3[2][1] == doctest::Approx(-0.078636).epsilon(1e-3));
	CHECK(p3[2][2] == doctest::Approx(1.098274).epsilon(1e-4));

	const screen_primaries oled{{0.6885f, 0.3105f}, {0.2412f, 0.7129f}, {0.1484f, 0.0371f}};
	const auto wide = to_bt709(oled);
	for(const auto& row : wide) // greys stay grey
		CHECK(row[0] + row[1] + row[2] == doctest::Approx(1.0).epsilon(1e-6));
	CHECK(wide[0][0] > p3[0][0]); // richer red than DCI-P3
}

TEST_CASE("HDR colours: values no screen can have are refused")
{
	CHECK(believable(bt709_primaries));
	CHECK(believable(p3_primaries));
	CHECK(believable({{0.708f, 0.292f}, {0.170f, 0.797f}, {0.131f, 0.046f}})); // BT.2020
	CHECK_FALSE(believable({}));
	CHECK_FALSE(believable({{0.3127f, 0.329f}, {0.3127f, 0.329f}, {0.3127f, 0.329f}}));
	CHECK_FALSE(believable({{0.70f, 0.29f}, {0.60f, 0.39f}, {0.05f, 0.05f}})); // white lies outside
	CHECK_FALSE(believable({p3_primaries.green, p3_primaries.red, p3_primaries.blue})); // swapped
}
