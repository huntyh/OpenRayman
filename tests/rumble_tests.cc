#include <openrayman/game/rumble.h>
#include <doctest/doctest.h>
#include <cmath>
#include <vector>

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
	// Health back (a red Lum) doesn't rumble (user, 2026-12-01).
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

TEST_CASE("Cutscene rumble cues match the map, the actor and the sound")
{
	auto moment = [](std::string_view level, int node, std::uint32_t event) {
		auto e = cutscene_rumble(level, node, event);
		return e ? int(e->moment) : -1;
	};
	CHECK(moment("Jail_20", 12, 0x014A0000) == int(rumble_moment::imbue));
	CHECK(moment("jail_20", 12, 0x014A0000) == int(rumble_moment::imbue));
	CHECK(moment("Jail_20", 9, 0x00E10000) == int(rumble_moment::impact));
	CHECK(moment("Learn_10", 38, 0x00650000) == int(rumble_moment::impact));
	// Bast_22: Ly's gift to Rayman hums, then pulses as it enters him; the same sounds from the
	// lock controller (node 31) earlier stay quiet.
	CHECK(moment("Bast_22", 33, 0x01480001) == int(rumble_moment::swirl));
	CHECK(moment("Bast_22", 33, 0x01470000) == int(rumble_moment::imbue));
	CHECK(moment("Bast_22", 31, 0x01480001) == -1);
	// The same BOING from another Jail_20 actor (node 5, an earlier scene) stays quiet,
	// as do the cues' sounds on other maps.
	CHECK(moment("Jail_20", 5, 0x00E10000) == -1);
	CHECK(moment("Learn_30", 38, 0x00650000) == -1);
	CHECK(moment("Jail_20", 12, 0x014A0002) == int(rumble_moment::swirl));
	CHECK(moment("Jail_20", 12, 0x014A0001) == -1); // the loop's stop event
	// The absorb takes over from the swirl's hum.
	CHECK(rumble_priority(rumble_moment::imbue) > rumble_priority(rumble_moment::swirl));
	CHECK(scaled_rumble(rumble_moment::swirl, 10).low < scaled_rumble(rumble_moment::imbue, 10).low);
	CHECK(scaled_rumble(rumble_moment::imbue, 10).milliseconds == 1500);
	CHECK(scaled_rumble(rumble_moment::impact, 10).milliseconds == 260);
}

TEST_CASE("The slide pulse is light, short and gives way to everything else")
{
	const auto slide = scaled_rumble(rumble_moment::slide, 10);
	CHECK(slide.milliseconds <= 120);
	CHECK(slide.low < scaled_rumble(rumble_moment::hit, 10).low);
	// Light, but not too light to feel at the default 50% (the user's first slide, 2026-11-28).
	for(auto light : {rumble_moment::slide, rumble_moment::portal, rumble_moment::swirl})
	{
		CHECK(scaled_rumble(light, 5).low >= 12000);
		CHECK(scaled_rumble(light, 5).milliseconds >= 100);
	}
	CHECK(slide_pulse_ticks >= 20);
	for(auto other : {rumble_moment::hit, rumble_moment::death, rumble_moment::landing, rumble_moment::cage, rumble_moment::imbue, rumble_moment::impact})
		CHECK(rumble_priority(rumble_moment::slide) < rumble_priority(other));
}

TEST_CASE("Portals pulse softly as Rayman shrinks into one and as he is back to full size")
{
	auto with_scale = [](float scale) { rumble_sample s{12, false, 7, 1}; s.scale = scale; return s; };
	auto moment = [](rumble_sample before, rumble_sample after) {
		auto e = detect_rumble(before, after, 0);
		return e ? int(e->moment) : -1;
	};
	const int portal = int(rumble_moment::portal);
	CHECK(moment(with_scale(1), with_scale(0.994f)) == portal); // a portal starts taking him in
	CHECK(moment(with_scale(0.9f), with_scale(0.8f)) == -1);     // still shrinking
	CHECK(moment(with_scale(1), with_scale(0.01f)) == -1);       // a level opening in a portal
	CHECK(moment(with_scale(0.95f), with_scale(1)) == portal);   // let out
	CHECK(moment(with_scale(1), with_scale(1)) == -1);
	// Leaning on a vine: the longest row stays near 1 (0.9994..1.0002 in the user's Learn_31 recording).
	CHECK(moment(with_scale(1), with_scale(0.9994f)) == -1);
	CHECK(moment(with_scale(0.9994f), with_scale(1.0002f)) == -1);
	// Death's shrink (behaviour 23) stays the death's.
	auto dying = with_scale(0.9f); dying.dying = true;
	CHECK(moment(with_scale(1), dying) == int(rumble_moment::death));
	CHECK(moment(dying, with_scale(1)) == -1);
	CHECK(scaled_rumble(rumble_moment::portal, 10).low < scaled_rumble(rumble_moment::hit, 10).low);

	CHECK(hall_rumble("Mapmonde", 28, 4));
	CHECK(hall_rumble("mapmonde", 28, 5));
	CHECK_FALSE(hall_rumble("Mapmonde", 28, 1));
	CHECK_FALSE(hall_rumble("Mapmonde", 27, 4));
	CHECK_FALSE(hall_rumble("Learn_10", 28, 4));
}

TEST_CASE("The mushroom bounce rumbles from its own sound, small, scaled by how loud it is heard")
{
	
	const auto bounce = sound_rumble(0x00DF0000, 1.0f);
	REQUIRE(bounce);
	CHECK(bounce->moment == rumble_moment::bounce);
	// Other sounds (Rayman's own jump sample under its own event, Lums...) don't rumble.
	CHECK_FALSE(sound_rumble(0x0000004E, 1.0f));
	CHECK_FALSE(sound_rumble(0x00DF0001, 1.0f));
	CHECK_FALSE(sound_rumble(0x00DF0000, 0.0f));
	// Felt at the default 50%: light moments stay around 12000+ for 100 ms or longer.
	const auto half = scaled_rumble(rumble_moment::bounce, 5, 1.0f);
	CHECK(half.low >= 12000); CHECK(half.milliseconds >= 100);
	// Smaller than an impact, and it outranks the landing pulse that fires a tick earlier.
	CHECK(half.low < scaled_rumble(rumble_moment::impact, 5).low);
	CHECK(rumble_priority(rumble_moment::bounce) > rumble_priority(rumble_moment::landing));
	// Heard more quietly, felt more softly.
	// Right under Rayman: full strength.
	CHECK(sound_rumble(0x00DF0000, 1.0f, 1.5f)->intensity == doctest::Approx(1.0f));
}

TEST_CASE("Bast_20's opening drop ends in a small thud, once, when the fall stops")
{
	REQUIRE(landing_cue_nodes("Bast_20").size() == 1);
	CHECK(landing_cue_nodes("Bast_20")[0] == 114);
	CHECK(landing_cue_nodes("Learn_10").empty());
	// The user's recording: about 0.5 units a tick just before it stops at z -62.4 (tick 86).
	const auto thud = landing_cue("bast_20", 114, 0.49f, 0.0f);
	REQUIRE(thud);
	CHECK(thud->moment == rumble_moment::thud);
	CHECK_FALSE(landing_cue("Bast_20", 114, 0.49f, 0.53f)); // still falling
	CHECK_FALSE(landing_cue("Bast_20", 114, 0.0f, 0.0f));   // standing: no second thud
	CHECK_FALSE(landing_cue("Bast_20", 114, 0.02f, 0.0f));  // the slow settle after it
	CHECK_FALSE(landing_cue("Bast_20", 113, 0.49f, 0.0f));
	// Small: felt at 50%, lighter than an impact.
	const auto half = scaled_rumble(rumble_moment::thud, 5);
	CHECK(half.low >= 12000);
	CHECK(half.low < scaled_rumble(rumble_moment::impact, 5).low);
}

TEST_CASE("Explosions rumble from terrexpl.wav's own event, softer when farther")
{
	const auto blast = sound_rumble(0x00920000, 0.913f, 11.1f); // the nearest barrel in the user's recording
	REQUIRE(blast);
	CHECK(blast->moment == rumble_moment::explosion);
	CHECK_FALSE(sound_rumble(0x004A0000, 1.0f)); // the far-off cycle's mispact1 isn't one
	const auto near = scaled_rumble(rumble_moment::explosion, 5, blast->intensity);
	const auto far = scaled_rumble(rumble_moment::explosion, 5, sound_rumble(0x00920000, 0.835f, 15.2f)->intensity);
	// By distance, not the sound's gentle falloff: 11 vs 15 units must feel different (user, 2026-12-01).
	CHECK(blast->intensity == doctest::Approx((27.0f - 11.1f) / 24.0f));
	CHECK(sound_rumble(0x00920000, 1.0f, 2.0f)->intensity == doctest::Approx(1.0f));
	CHECK(sound_rumble(0x00920000, 1.0f, 15.0f)->intensity == doctest::Approx(0.5f));
	CHECK_FALSE(sound_rumble(0x00920000, 0.3f, 30.0f)); // too far: nothing
	CHECK_FALSE(sound_rumble(0x00920000, 0.0f, 5.0f));  // not heard: nothing
	CHECK(near.low > far.low);
	CHECK(near.low > scaled_rumble(rumble_moment::bounce, 5).low);
	CHECK(scaled_rumble(rumble_moment::explosion, 5).low < scaled_rumble(rumble_moment::death, 5).low);
}

TEST_CASE("Catching a purple Lum tugs once, not while hanging or letting go")
{
	rumble_sample free{12, false, 7, 1}, hanging = free;
	hanging.grabbing = true;
	auto grab = detect_rumble(free, hanging, 0);
	REQUIRE(grab);
	CHECK(grab->moment == rumble_moment::grab);
	CHECK_FALSE(detect_rumble(hanging, hanging, 0));
	CHECK_FALSE(detect_rumble(hanging, free, 0));
	// A hit as he grabs still reads as the hit.
	rumble_sample hurt = hanging;
	hurt.health = 10;
	CHECK(detect_rumble(free, hurt, 0)->moment == rumble_moment::hit);
	const auto tug = scaled_rumble(rumble_moment::grab, 10);
	CHECK(tug.milliseconds >= 100); // short enough to feel like a tug, long enough to feel at all
	CHECK(rumble_priority(rumble_moment::grab) > rumble_priority(rumble_moment::landing));
}

TEST_CASE("The purple Lum swing pulses softly at the bottom of each arc, harder when faster")
{
	swing_track track;
	auto at = [](float x, float z) { rumble_sample s{12, false, 7, 1}; s.grabbing = true; s.position[0] = x; s.position[2] = z; return s; };
	// Down the arc for 30 ticks, then up: one pulse as it turns, none on the way down or up.
	std::vector<float> pulses;
	float x = 0, z = 0;
	for(int t = 0; t < 60; t++)
	{
		const float nx = x + 0.15f, nz = z + (t < 30 ? -0.05f : 0.05f);
		if(auto p = swing_pulse(track, at(x, z), at(nx, nz))) { CHECK(p->moment == rumble_moment::swing); pulses.push_back(p->intensity); }
		x = nx; z = nz;
	}
	REQUIRE(pulses.size() == 1);
	CHECK(pulses[0] == doctest::Approx(std::sqrt(0.15f * 0.15f + 0.05f * 0.05f) * 60 / swing_full_speed));
	// A slow swing still pulses, at the floor; letting go resets the rhythm.
	swing_track slow;
	swing_pulse(slow, at(0, 0), at(0.01f, -0.01f));
	for(int t = 0; t < swing_pulse_gap; t++) swing_pulse(slow, at(0, 0), at(0.01f, -0.01f));
	auto p = swing_pulse(slow, at(0, 0), at(0.01f, 0.0f));
	REQUIRE(p);
	CHECK(p->intensity == doctest::Approx(0.35f));
	rumble_sample free = at(0, 0); free.grabbing = false;
	CHECK_FALSE(swing_pulse(slow, at(0, 0), free));
	CHECK_FALSE(slow.started);
	CHECK(rumble_priority(rumble_moment::swing) < rumble_priority(rumble_moment::grab));
}

TEST_CASE("catching a thrown-up barrel taps once")
{
	using namespace openrayman::game;
	rumble_sample holding{}; holding.health = 10;
	rumble_sample caught = holding; caught.catching = true;
	auto e = detect_rumble(holding, caught, 0);
	REQUIRE(e);
	CHECK(e->moment == rumble_moment::barrel_catch);
	CHECK_FALSE(detect_rumble(caught, caught, 0)); // only as the catch starts
	CHECK(rumble_priority(rumble_moment::barrel_catch) < rumble_priority(rumble_moment::hit));
	const auto tap = scaled_rumble(rumble_moment::barrel_catch, 10, 1);
	CHECK(tap.milliseconds <= 120);
}

TEST_CASE("Ssssam's tow drones softly while he pulls the rider")
{
	CHECK(on_tow("Ski_60", 23, 0.0));
	CHECK(on_tow("ski_10", 24, 0.034)); // the script sprays every other frame
	CHECK_FALSE(on_tow("Ski_60", 23, 0.5)); // in the air
	CHECK_FALSE(on_tow("Ski_60", 23, -1.0)); // no spray yet
	CHECK_FALSE(on_tow("Ski_60", 24, 0.0)); // Ssssam himself
	CHECK_FALSE(on_tow("Learn_10", 23, 0.0));
	// The low motor only, softer than the slide's taps, and every other moment may interrupt it.
	const auto tow = scaled_rumble(rumble_moment::tow, 5);
	CHECK(tow.low > 0);
	CHECK(tow.low < scaled_rumble(rumble_moment::slide, 5).low);
	CHECK(tow.high == 0);
	CHECK(rumble_priority(rumble_moment::tow) <= rumble_priority(rumble_moment::landing));
}

TEST_CASE("A cutscene's growing rumble: the pillar's energy and Polokus (user, 2026-12-25)")
{
	const auto gathering = cutscene_swell("Water_20", 27, 0x01480001), flowing = cutscene_swell("water_20", 27, 0x00400001);
	REQUIRE(gathering);
	REQUIRE(flowing);
	CHECK(swell_intensity(*gathering, 0) < swell_intensity(*gathering, 250));
	CHECK(swell_intensity(*gathering, 250) < swell_intensity(*gathering, 509));
	CHECK(swell_intensity(*gathering, 509) < swell_intensity(*flowing, 0)); // and on from there
	CHECK(swell_intensity(*flowing, 129) == doctest::Approx(1.0f).epsilon(0.01));
	CHECK(swell_intensity(*flowing, 130) == 0);
	CHECK(gathering->stop == 0x01480000);
	CHECK(cutscene_rumble("Water_20", 27, 0x01510000)->moment == rumble_moment::imbue); // the burst
	CHECK_FALSE(cutscene_swell("Water_20", 28, 0x01480001)); // someone else's
	CHECK_FALSE(cutscene_swell("Bast_22", 33, 0x01480001)); // Ly's gift keeps its own hum
	CHECK(cutscene_swell("poloc_10", 7, 0x00910008));
	CHECK(cutscene_swell("Poloc_30", 12, 0x014B0001));
	// Rayman vanishing and appearing (user, 2026-12-25): a knock, then a rumble that dies away before
	// the pillar slides shut (231 ticks later).
	for(const char* level : { "Water_20", "Poloc_10" })
	{
		CHECK(cutscene_rumble(level, 27, 0x014F0000)->moment == rumble_moment::thud);
		const auto shimmer = cutscene_swell(level, 27, 0x014C0000);
		REQUIRE(shimmer);
		CHECK(swell_intensity(*shimmer, 0) > swell_intensity(*shimmer, 100));
		CHECK(shimmer->ticks < 231);
	}
	// The weakest is still felt at the default strength (50%), and a flash or an impact wins over it.
	CHECK(scaled_rumble(rumble_moment::swell, 10, swell_intensity(*gathering, 509)).low > 25000);
	CHECK(rumble_priority(rumble_moment::swell) < rumble_priority(rumble_moment::imbue));
}

TEST_CASE("Polokus winds the mask into place with a row of clicks (user, 2026-12-25)")
{
	const auto clicks = cutscene_clicks("poloc_10", 0x00910000); // remonte.wav
	REQUIRE(clicks.size() == 8);
	const int length = int(scaled_rumble(rumble_moment::click, 10).milliseconds);
	for(std::size_t i = 1; i < clicks.size(); ++i)
		CHECK((clicks[i] - clicks[i - 1]) * 1000 / 60 > length); // a gap between any two
	CHECK(cutscene_clicks("Poloc_40", 0x00910000).size() == 8);
	CHECK(cutscene_clicks("Poloc_10", 0x00910007).empty()); // another of his sounds
	CHECK(cutscene_clicks("Water_20", 0x00910000).empty());
}

TEST_CASE("a rumble ends when its sound can no longer be heard")
{
	const rumble_swell mask{ 0, 180, 0.25f, 0.5f };
	const auto fitted = within_sound(mask, 2.4f);
	CHECK(fitted.ticks == 144);
	CHECK(swell_intensity(fitted, 143) > 0.49f); // it still grows to its full strength
	CHECK(swell_intensity(fitted, 144) == 0);
	CHECK(within_sound(mask, std::nullopt).ticks == 180); // a loop: until its own stop
	CHECK(within_sound(mask, 9.0f).ticks == 180); // never longer
	CHECK(within_sound(rumble_event{ rumble_moment::imbue }, 0.9f).longest == 900);
	CHECK(within_sound(rumble_event{ rumble_moment::imbue }, 0.02f).longest == shortest_pulse);
	CHECK(within_sound(rumble_event{ rumble_moment::imbue }, std::nullopt).longest == 0);
}
