// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.

#include <openrayman/game/smooth_motion.h>
#include <doctest/doctest.h>

#include <cmath>
#include <limits>

using openrayman::affine;
using namespace openrayman::game;

namespace
{
	constexpr float pi = 3.14159265358979323846f;

	affine make_placement(float x, float y, float z, float yaw_rad = 0.0f,
		float sx = 1.0f, float sy = 1.0f, float sz = 1.0f)
	{
		const float c = std::cos(yaw_rad), s = std::sin(yaw_rad);
		affine a;
		a.m[0][0] = c * sx;  a.m[0][1] = -s * sy; a.m[0][2] = 0.0f; a.m[0][3] = x;
		a.m[1][0] = s * sx;  a.m[1][1] =  c * sy; a.m[1][2] = 0.0f; a.m[1][3] = y;
		a.m[2][0] = 0.0f;    a.m[2][1] = 0.0f;    a.m[2][2] = sz;   a.m[2][3] = z;
		return a;
	}

	float column_length(const affine& a, int c)
	{
		return std::sqrt(a.m[0][c] * a.m[0][c] + a.m[1][c] * a.m[1][c] + a.m[2][c] * a.m[2][c]);
	}
}

TEST_CASE("blend_placement interpolates position linearly and honours endpoints")
{
	const affine from = make_placement(1.0f, -1.0f, 3.0f);
	const affine to = make_placement(3.0f, 1.0f, 4.0f); // distance 3.0 < default_smooth_snap_distance

	CHECK(blend_placement(from, to, 0.0f) == from);
	CHECK(blend_placement(from, to, -0.5f) == from);
	CHECK(blend_placement(from, to, 1.0f) == to);
	CHECK(blend_placement(from, to, 1.5f) == to);
	CHECK(blend_placement(from, to, std::numeric_limits<float>::quiet_NaN()) == to);

	const affine quarter = blend_placement(from, to, 0.25f);
	CHECK(quarter.m[0][3] == doctest::Approx(1.5f));
	CHECK(quarter.m[1][3] == doctest::Approx(-0.5f));
	CHECK(quarter.m[2][3] == doctest::Approx(3.25f));

	const affine mid = blend_placement(from, to, 0.5f);
	CHECK(mid.m[0][3] == doctest::Approx(2.0f));
	CHECK(mid.m[1][3] == doctest::Approx(0.0f));
	CHECK(mid.m[2][3] == doctest::Approx(3.5f));
}

TEST_CASE("blend_placement blends rotation along shortest arc while preserving per-axis scale")
{
	const affine from = make_placement(0.0f, 0.0f, 0.0f, 0.0f, 2.0f, 3.0f, 4.0f);
	const affine to = make_placement(1.0f, 0.0f, 0.0f, pi * 0.5f, 2.0f, 3.0f, 4.0f);

	const affine mid = blend_placement(from, to, 0.5f);
	const float c45 = std::cos(pi * 0.25f), s45 = std::sin(pi * 0.25f);
	CHECK(column_length(mid, 0) == doctest::Approx(2.0f).epsilon(1e-5f));
	CHECK(column_length(mid, 1) == doctest::Approx(3.0f).epsilon(1e-5f));
	CHECK(column_length(mid, 2) == doctest::Approx(4.0f).epsilon(1e-5f));
	CHECK(mid.m[0][0] == doctest::Approx(c45 * 2.0f).epsilon(1e-5f));
	CHECK(mid.m[1][0] == doctest::Approx(s45 * 2.0f).epsilon(1e-5f));
	CHECK(mid.m[0][1] == doctest::Approx(-s45 * 3.0f).epsilon(1e-5f));
	CHECK(mid.m[1][1] == doctest::Approx(c45 * 3.0f).epsilon(1e-5f));
	CHECK(mid.m[2][2] == doctest::Approx(4.0f).epsilon(1e-5f));

	// Scale changes interpolate linearly alongside rotation.
	const affine scaled_to = make_placement(0.0f, 0.0f, 0.0f, pi * 0.5f, 4.0f, 9.0f, 2.0f);
	const affine scaled_mid = blend_placement(from, scaled_to, 0.5f);
	CHECK(column_length(scaled_mid, 0) == doctest::Approx(3.0f).epsilon(1e-5f));
	CHECK(column_length(scaled_mid, 1) == doctest::Approx(6.0f).epsilon(1e-5f));
	CHECK(column_length(scaled_mid, 2) == doctest::Approx(3.0f).epsilon(1e-5f));

	// Crossing the +/-pi wrap takes the short 20-degree arc through pi, not 340 degrees through 0.
	const affine a = make_placement(0, 0, 0, pi * 170.0f / 180.0f);
	const affine b = make_placement(0, 0, 0, -pi * 170.0f / 180.0f);
	const affine across = blend_placement(a, b, 0.5f);
	CHECK(across.m[0][0] == doctest::Approx(-1.0f).epsilon(1e-5f));
	CHECK(across.m[1][0] == doctest::Approx(0.0f).epsilon(1e-5f));
}

TEST_CASE("blend_placement preserves reflections and handles degenerate scale safely")
{
	const affine mirrored_from = make_placement(0, 0, 0, 0.0f, 1.0f, 1.0f, -2.0f);
	const affine mirrored_to = make_placement(0, 0, 0, pi * 0.5f, 1.0f, 1.0f, -2.0f);
	const affine mirrored_mid = blend_placement(mirrored_from, mirrored_to, 0.5f);
	CHECK(mirrored_mid.m[2][2] == doctest::Approx(-2.0f).epsilon(1e-5f));
	CHECK(column_length(mirrored_mid, 0) == doctest::Approx(1.0f).epsilon(1e-5f));

	// Handedness flip snaps cleanly instead of collapsing through zero.
	const affine unmirrored = make_placement(0, 0, 0, 0.0f, 1.0f, 1.0f, 2.0f);
	CHECK(blend_placement(mirrored_from, unmirrored, 0.5f) == unmirrored);

	// Scaling up from zero falls back cleanly without NaNs.
	const affine zero_scale = make_placement(0, 0, 0, 0.0f, 0.0f, 0.0f, 0.0f);
	const affine full_scale = make_placement(1, 2, 3, 0.0f, 1.0f, 1.0f, 1.0f);
	const affine growing = blend_placement(zero_scale, full_scale, 0.5f);
	CHECK(growing.m[0][0] == doctest::Approx(0.5f));
	CHECK(growing.m[0][3] == doctest::Approx(0.5f));
	CHECK(growing.m[1][3] == doctest::Approx(1.0f));
	CHECK(growing.m[2][3] == doctest::Approx(1.5f));
}

TEST_CASE("blend_placement snaps on large jumps and sharp camera cuts")
{
	const affine from = make_placement(0.0f, 0.0f, 0.0f);
	const affine near_move = make_placement(3.5f, 0.0f, 0.0f);
	const affine teleport = make_placement(10.0f, 0.0f, 0.0f);

	CHECK_FALSE(placement_jumped(from, near_move));
	CHECK(placement_jumped(from, teleport));
	CHECK(blend_placement(from, near_move, 0.5f).m[0][3] == doctest::Approx(1.75f));
	CHECK(blend_placement(from, teleport, 0.0f) == teleport);
	CHECK(blend_placement(from, teleport, 0.5f) == teleport);
	CHECK(blend_placement(from, teleport, 1.0f) == teleport);

	// Sharp camera direction cut detection (> 45 degrees on forward -Y column).
	CHECK_FALSE(camera_turned_sharply(make_placement(0, 0, 0, 0.0f), make_placement(0, 0, 0, 0.2f)));
	CHECK(camera_turned_sharply(make_placement(0, 0, 0, 0.0f), make_placement(0, 0, 0, pi * 0.5f)));
}

TEST_CASE("placement_snapshot snaps on creation, reset and forced snap")
{
	placement_snapshot snap;
	const affine p0 = make_placement(0.0f, 0.0f, 0.0f);
	const affine p1 = make_placement(2.0f, 0.0f, 0.0f);
	const affine p2 = make_placement(3.0f, 0.0f, 0.0f);

	snap.advance(p0);
	CHECK(snap.blended(0.5f) == p0);

	snap.advance(p1);
	CHECK(snap.blended(0.5f).m[0][3] == doctest::Approx(1.0f));

	snap.advance(p2, true); // forced snap (e.g. camera cut or checkpoint return)
	CHECK(snap.blended(0.25f) == p2);

	snap.reset();
	snap.advance(p0); // newly reappeared actor snaps
	CHECK(snap.blended(0.5f) == p0);
}
