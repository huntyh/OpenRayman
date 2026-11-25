#include <openrayman/game/rumble.h>
#include <doctest/doctest.h>

using namespace openrayman::game;

TEST_CASE("Rumble patterns scale both motors without changing duration")
{
	CHECK(scaled_rumble(rumble_moment::hit, 10).milliseconds == 150);
	CHECK(scaled_rumble(rumble_moment::death, 10).milliseconds == 600);
	CHECK(scaled_rumble(rumble_moment::cage, 10).milliseconds == 300);
	CHECK(scaled_rumble(rumble_moment::landing, 10).milliseconds == 120);
	CHECK(scaled_rumble(rumble_moment::hit, 0).low == 0);
	CHECK(scaled_rumble(rumble_moment::hit, 5).low == 27500);
	CHECK(scaled_rumble(rumble_moment::hit, 5).high == 22500);
	CHECK(scaled_rumble(rumble_moment::hit, 20).low == 55000);
	CHECK(scaled_rumble(rumble_moment::landing, 5, 0.5f).low == 4500);
}

TEST_CASE("Rumble detects changes and gives death precedence")
{
	const rumble_sample healthy{12, false, 7, 1};
	CHECK_FALSE(detect_rumble(healthy, healthy, 0));
	CHECK_FALSE(detect_rumble(healthy, {13, false, 7, 1}, 0));
	CHECK_FALSE(detect_rumble({12, false, 7, 0}, healthy, 0)); // chapter initialized
	CHECK_FALSE(detect_rumble(healthy, {12, false, 7, 0}, 0)); // counter reset
	// Health that can't be read (-1) is neither a death nor a hit, either way round.
	CHECK_FALSE(detect_rumble(healthy, {-1, false, 7, 1}, 0));
	CHECK_FALSE(detect_rumble({-1, false, 7, 1}, healthy, 0));

	auto moment = [](rumble_sample before, rumble_sample after, float speed = 0.0f) {
		auto event = detect_rumble(before, after, speed);
		REQUIRE(event);
		return event->moment;
	};
	CHECK(moment(healthy, {10, false, 7, 1}) == rumble_moment::hit);
	CHECK(moment(healthy, {12, false, 8, 2}) == rumble_moment::cage);
	CHECK(moment(healthy, {0, false, 7, 1}) == rumble_moment::death);
	CHECK(moment(healthy, {10, true, 8, 2}, 30) == rumble_moment::death);
	CHECK_FALSE(detect_rumble({10, true, 7, 1}, {0, true, 7, 1}, 0));
	CHECK_FALSE(detect_rumble({0, false, 7, 1}, {0, true, 7, 1}, 0)); // already pulsed at zero HP
	CHECK_FALSE(detect_rumble({0, true, 7, 1}, healthy, 0)); // respawn
}

TEST_CASE("Landing rumble only starts above the downward speed threshold")
{
	CHECK(landing_intensity(-20) == 0);
	CHECK(landing_intensity(landing_threshold) == 0);
	CHECK(landing_intensity(landing_threshold + 6) == doctest::Approx(0.5f));
	CHECK(landing_intensity(landing_threshold + 12) == 1);
	const rumble_sample healthy{12, false, 7, 1};
	CHECK_FALSE(detect_rumble(healthy, healthy, landing_threshold));
	const auto event = detect_rumble(healthy, healthy, landing_threshold + 6);
	REQUIRE(event);
	CHECK(event->moment == rumble_moment::landing);
	CHECK(event->intensity == doctest::Approx(0.5f));
}
