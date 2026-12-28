#include <openrayman/game/particles.h>

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <vector>

using openrayman::game::particles;

TEST_CASE("particles: portal segments persist and deduplicate either endpoint order")
{
	particles p;
	const particles::vec3 a{1, 2, 3}, b{4, 5, 6}, c{7, 8, 9};
	p.start(163, a, b, 42, 1, 0);
	p.start(163, b, a, 42, 1, 1);
	REQUIRE(p.all().size() == 1);
	CHECK(particles::is_segment(p.all()[0]));
	CHECK(p.all()[0].position == a);
	CHECK(p.all()[0].end == b);
	p.start(163, b, c, 42, 1, 1);
	p.update(10, 1);
	p.set_paused(true);
	p.set_paused(false);
	CHECK(p.all().size() == 2);
}

TEST_CASE("particles: screen rectangle lasts one tick and keeps its coordinates and opacity")
{
	particles p;
	p.start(110, {14, 80.6f, 0}, {94, 92.4f, 0}, 0x1234, 180, 1);
	p.update(1, 0.016);
	REQUIRE(p.screen_rectangles().size() == 1);
	CHECK(p.screen_rectangles()[0].first[0] == doctest::Approx(14));
	CHECK(p.screen_rectangles()[0].second[1] == doctest::Approx(92.4));
	CHECK(p.screen_rectangles()[0].alpha == doctest::Approx(180));
	CHECK(p.all().empty());
	p.begin_tick();
	p.update(1.016, 0.016);
	CHECK(p.screen_rectangles().empty());
}

TEST_CASE("particles: one-draw rectangle expires across a paused clock rewind")
{
	particles p;
	p.begin_tick();
	p.start(110, {0, 0, 0}, {100, 100, 0}, 1, 254, 3);
	p.update(0.05, 0.016); // No resumes the clock after submitting this cover.
	REQUIRE(p.screen_rectangles().size() == 1);
	p.begin_tick();
	p.update(0.066, 0.016);
	CHECK(p.screen_rectangles().empty());
	// A paused clock need not advance for a one-draw rectangle to be retired.
	p.start(110, {0, 0, 0}, {100, 100, 0}, 1, 254, 0.066);
	p.begin_tick();
	p.update(0.066, 0.016);
	CHECK(p.screen_rectangles().empty());
}

TEST_CASE("particles: the actor that draws a gauge is the HUD's")
{
	// Ours (docs/formats/text.md): gauges are edge HUD, and so is what their actor draws.
	particles p;
	p.start(120, {12, 8.5f, 60}, {16.6f, 11.5f, 200}, 0xBBBB, 0, 1, 0x4400);
	p.start(125, {2, 4, 0}, {11, 15.5f, 200}, 0x1234, 0, 1, 0x4400); // Rayman's face
	p.start(125, {4, 80, 0}, {14, 95, 192}, 0x1234, 5, 1, 0x4200);   // Murfy's portrait
	CHECK(p.draws_gauge(0x4400));
	CHECK_FALSE(p.draws_gauge(0x4200));
	CHECK_FALSE(p.draws_gauge(0));
	REQUIRE(p.screen_images().size() == 2);
	CHECK(p.screen_images()[0].owner == 0x4400);
	CHECK(p.screen_images()[1].owner == 0x4200);
	for(const auto& piece : p.screen_bar_images()) CHECK(piece.edge);
	// A hidden gauge still names its actor.
	p.start(120, {12, 8.5f, 60}, {16.6f, 11.5f, 0}, 0xBBBB, 0, 1, 0x4400);
	CHECK(p.draws_gauge(0x4400));
}

TEST_CASE("particles: screen images use the script slot and opacity")
{
	particles p;
	p.start(125, {4, 80, 0}, {14, 95, 192}, 0x1234, 5, 1);
	p.update(1, 0.016);
	REQUIRE(p.screen_images().size() == 1);
	CHECK(p.screen_images()[0].slot == 5);
	CHECK(p.screen_images()[0].second[2] == doctest::Approx(192));
	p.update(2, 0.016);
	CHECK(p.screen_images().size() == 1);
	p.start(125, {4, 80, 0}, {14, 95, 0}, 0x1234, 5, 1);
	CHECK(p.screen_images().empty());
}


TEST_CASE("particles: a gauge fills from its left with kind 50's track behind the rest")
{
	// Node 44's health bar: track material from kind 50, then the bar in slot 0, 60 percent full.
	particles p;
	p.start(50, {0, 0, 0}, {0, 0, 0}, 0xAAAA, 0, 1);
	p.start(120, {12, 8.5f, 60}, {16.6f, 11.5f, 200}, 0xBBBB, 0, 1);
	auto images = p.screen_bar_images();
	REQUIRE(images.size() == 2);
	CHECK(images[0].material == 0xBBBB);
	CHECK(images[0].first[0] == doctest::Approx(12));
	CHECK(images[0].second[0] == doctest::Approx(12 + 4.6f * 0.6f));
	CHECK(images[0].second[2] == doctest::Approx(200));
	CHECK(images[1].material == 0xAAAA);
	CHECK(images[1].second[0] == doctest::Approx(16.6f));
	// Full: no track; the same slot replaces the bar; opacity 0 hides it.
	p.start(120, {12, 8.5f, 100}, {16.6f, 11.5f, 200}, 0xBBBB, 0, 1);
	CHECK(p.screen_bar_images().size() == 1);
	p.start(120, {12, 8.5f, 100}, {16.6f, 11.5f, 0}, 0xBBBB, 0, 1);
	CHECK(p.screen_bar_images().empty());
}

TEST_CASE("particles: kinds 170/171 lay out the tiled logo in six columns of three")
{
	// Jail_10's Rayman 2 logo: 18 tiles, then the corners (15, 20)-(85, 60) and an opacity.
	particles p;
	for(int i = 0; i < 18; i++)
		p.start(170, {0, 0, 0}, {0, 0, 0}, 0x1000u + std::uint32_t(i), float(i), 1);
	CHECK(p.screen_tile_images().empty()); // no opacity yet
	p.start(171, {15, 20, 0}, {85, 60, 0}, 0, 128, 1);
	auto tiles = p.screen_tile_images();
	REQUIRE(tiles.size() == 18);
	// Tile 4 is column 1, row 1 (logo_11).
	const auto& t = tiles[4];
	CHECK(t.material == 0x1004);
	CHECK(t.first[0] == doctest::Approx(15 + 70.0f / 6));
	CHECK(t.first[1] == doctest::Approx(20 + 40.0f / 3));
	CHECK(t.second[0] == doctest::Approx(15 + 2 * 70.0f / 6));
	CHECK(t.second[2] == doctest::Approx(128));
	CHECK(!t.edge);
	p.start(171, {15, 20, 0}, {85, 60, 0}, 0, 0, 1);
	CHECK(p.screen_tile_images().empty());
}

TEST_CASE("particles: a breaking cage's golden sparks and smoke")
{
	particles p;
	p.start(45, {0, 0, 0}, {0, 0, 0}, 0x1234, 2, 1);
	REQUIRE(p.all().size() == 9);
	for(const auto& spark : p.all())
	{
		CHECK(spark.flags == 0x2501);
		CHECK(std::abs(spark.motion[0]) <= 4);
		CHECK(spark.motion[2] >= -0.4f);
		CHECK(spark.motion[2] <= 12);
		CHECK(spark.size >= 0.32f);
		CHECK(spark.size <= 1.6f);
	}
	p.start(5, {0, 0, 0}, {0, 0, 0}, 0x1234, 1, 1);
	REQUIRE(p.all().size() == 13);
	CHECK(p.all()[9].flags == 0x1103);
	CHECK(p.all()[9].position[2] == doctest::Approx(1.4f));
	CHECK(p.all()[10].height == doctest::Approx(0.6f));
	for(std::size_t i = 9; i < 13; ++i)
	{
		CHECK(p.all()[i].draw_value >= 0.7f);
		CHECK(p.all()[i].draw_value <= 2.0f);
	}
}

TEST_CASE("particles: line dots share a phase and retain the script's fractional count")
{
	particles p;
	p.update(0.02, 0.02);
	p.start(21, { 1, 2, 3 }, { 6, 2, 3 }, 123, 2.5f, 0.02);
	REQUIRE(p.all().size() == 3);
	CHECK(p.all()[0].position == particles::vec3{ 1, 2, 3 });
	CHECK(p.all()[1].position == particles::vec3{ 3, 2, 3 });
	CHECK(p.all()[2].position == particles::vec3{ 5, 2, 3 });
	CHECK(p.all()[0].alpha == 400);
	CHECK(p.all()[0].size == doctest::Approx(0.7));
	p.start(21, { 1, 2, 3 }, { 6, 2, 3 }, 123, 2.5f, 0.02);
	REQUIRE(p.all().size() == 6);
	CHECK(p.all()[3].position[0] == doctest::Approx(1 + 2 * 6.123456 * 0.02));
	p.update(0.18, 0.16);
	CHECK(p.all().empty());
}

TEST_CASE("particles: dust shares its clock and the ring sends particles outward")
{
	particles p;
	p.start(10, {1, 2, 3}, {4, 5, 6}, 1, 5, 1, 10);
	p.start(10, {}, {}, 2, 5, 1.09, 11);
	REQUIRE(p.all().size() == 1);
	CHECK(p.all()[0].flags == 0x1605);
	CHECK(p.all()[0].motion == particles::vec3{});
	p.update(1.1, 0.1);
	CHECK(p.all()[0].position[2] == doctest::Approx(2.965));
	CHECK(p.all()[0].size == doctest::Approx(0.38));
	p.start(10, {}, {}, 2, 5, 1.1, 11);
	p.start(11, {1, 2, 3}, {2, 4.9f, 0}, 3, 4, 1.1);
	REQUIRE(p.all().size() == 6);
	CHECK(p.all()[2].position == particles::vec3{3, 2, 3});
	CHECK(p.all()[2].motion == particles::vec3{2, 0, 1.53f});
	CHECK(p.all()[2].flags == 0x3303);
	CHECK(p.all()[2].draw_value >= 0.2f);
	CHECK(p.all()[2].draw_value <= 3.0f);
}

TEST_CASE("particles: direction, fast flashes and crossed ribbon retain their draw inputs")
{
	particles p;
	p.start(20, {}, {0.001f, 0, 0}, 1, 2, 1);
	CHECK(p.all().empty());
	p.start(20, {3, 4, 5}, {0, 0, 7}, 1, 2, 1);
	p.start(47, {}, {}, 2, 3, 1);
	p.start(48, {}, {}, 3, 8, 1);
	p.start(48, {}, {}, 4, 9, 1);
	p.start(157, {}, {}, 5, 10, 1);
	p.start(51, {1, 2, 3}, {4, 5, 6}, 6, 0, 1);
	REQUIRE(p.all().size() == 6);
	CHECK(p.all()[0].flags == 0x20005400);
	CHECK(p.all()[0].motion == particles::vec3{0, 0, 1});
	CHECK(p.all()[1].flags == 0x6400);
	CHECK(p.all()[1].size == 3);
	CHECK(p.all()[2].flags == 0x10003400);
	CHECK(p.all()[2].size == doctest::Approx(0.4));
	CHECK(p.all()[3].flags == 0x10002400);
	CHECK(p.all()[3].size == doctest::Approx(6.3));
	CHECK(p.all()[4].flags == 0x10006000);
	CHECK(p.all()[4].size == 10);
	CHECK(p.all()[5].flags == 0x50005000);
	CHECK(p.all()[5].position == particles::vec3{1, 2, 3});
	CHECK(p.all()[5].end == particles::vec3{4, 5, 6});
	p.update(1.12, 0.12);
	REQUIRE(p.all().size() == 4);
	CHECK(p.all()[0].position == particles::vec3{3, 4, 5});
}

TEST_CASE("particles: anchored drift and rising mist use a limited secondary pool")
{
	particles p;
	p.start(50, {10, 20, 30}, {2, 2, 2}, 1, 0, 1);
	p.start(52, {2, 2, 2}, {1, 1, 1}, 2, 0, 1);
	REQUIRE(p.all().size() == 1);
	CHECK(p.all()[0].flags == 0x90003);
	CHECK(p.all()[0].position[0] >= 5);
	CHECK(p.all()[0].position[0] <= 13);
	CHECK(p.all()[0].motion[0] >= 9.8f);
	CHECK(p.all()[0].motion[0] <= 10.2f);
	p.start(67, {}, {0, 0, 1}, 3, 2, 1, 1);
	p.start(67, {}, {}, 3, 2, 1.04, 2);
	REQUIRE(p.all().size() == 2);
	CHECK(p.all()[1].flags == 0xA700B);
	CHECK(p.all()[1].position[2] >= -2);
	CHECK(p.all()[1].position[2] <= 0);
	CHECK(p.all()[1].alpha == 5);
	CHECK(p.all()[1].size >= 0.2f);
	CHECK(p.all()[1].size <= 0.3f);
	for(std::size_t i = 0; i < particles::secondary_capacity; ++i)
		p.start(52, {}, {}, 2, 0, 1.04);
	CHECK(p.all().size() == particles::secondary_capacity);
	p.update(2.2, 0);
	p.start(52, {}, {}, 2, 0, 2.2);
	CHECK(p.all().size() == 2);
}

TEST_CASE("particles: small bursts, credits motes and smoke keep their original ranges")
{
	particles p;
	p.start(68, {}, {}, 1, 2, 1);
	REQUIRE(p.all().size() == 6);
	CHECK(p.all()[0].flags == 0x3005);
	CHECK(p.all()[0].size >= 0.05f);
	CHECK(p.all()[0].size <= 0.12f);
	p.start(105, {}, {0.5f, 20, 0}, 2, 2.9f, 1);
	p.start(155, {}, {1.5f, 20, 0}, 3, 2.9f, 1);
	p.start(156, {}, {}, 4, 2, 1);
	p.start(42, {}, {}, 5, 2, 1);
	p.start(158, {}, {0, 2, 0}, 6, 1, 1);
	REQUIRE(p.all().size() == 22);
	CHECK(p.all()[6].flags == 0x3E10);
	CHECK(p.all()[6].size == 0.5f);
	CHECK(p.all()[9].flags == 0x5003);
	CHECK(p.all()[9].size == 1.5f);
	CHECK(p.all()[12].life == 2);
	CHECK(p.all()[12].draw_value == doctest::Approx(1.0 / 3.0));
	CHECK(p.all()[13].draw_value >= 0.7f);
	CHECK(p.all()[13].draw_value <= 1.8f);
	CHECK(p.all()[13].motion[2] >= 1);
	CHECK(p.all()[13].motion[2] <= 2);
	for(std::size_t i = 14; i < 22; ++i)
	{
		const auto& puff = p.all()[i];
		CHECK(puff.flags == 0x2103);
		CHECK(puff.position[1] >= 0);
		CHECK(puff.position[1] <= 0.6f);
		CHECK(std::abs(puff.motion[1] / 2 - puff.life) <= 1.5f);
		CHECK(puff.draw_value >= 0.2f);
		CHECK(puff.draw_value <= 3.0f);
	}
}

TEST_CASE("particles: screen picture depth controls overlap without changing opacity")
{
	particles p;
	p.start(125, {}, {100, 100, 230}, 1, 20, 1);
	p.start(125, {}, {100, 100, 120}, 2, 0, 1);
	p.start(120, {0, 0, 100}, {100, 100, 180}, 3, 0, 1);
	p.start(170, {}, {}, 4, 0, 1);
	p.start(171, {}, {100, 100, 0}, 0, 240, 1);
	const auto images = p.screen_draw_images(false);
	REQUIRE(images.size() == 4);
	CHECK(images[0].material == 3);
	CHECK(images[1].material == 4);
	CHECK(images[2].material == 2);
	CHECK(images[3].material == 1);
	CHECK(images[3].second[2] == 230);
	const auto paused = p.screen_draw_images(true);
	REQUIRE(paused.size() == 2);
	CHECK(paused.back().slot == 20);
}

TEST_CASE("particles: rising specks come at most every 0.05 s and fade out in about 2.2 s")
{
	particles p;
	const particles::vec3 camera{ 10, 20, 30 }, forward{ 0, -1, 0 };
	double now = 0;
	// The scripts ask every tick for a second: 20 specks, not 60.
	for(int tick = 0; tick < 60; tick++, now += 1.0 / 60)
	{
		p.start(28, camera, forward, 0x1234, 0.5f, now);
		p.update(now, 1.0 / 60);
	}
	CHECK(p.all().size() == 20);
	for(const auto& speck : p.all())
	{
		CHECK(speck.material == 0x1234);
		CHECK(speck.size >= 0.1f);
		CHECK(speck.size <= 0.125f);
		CHECK(speck.motion[2] >= 2.5f);
	}
	// Without new ones, the last speck is gone 2.2 s after it started.
	for(int tick = 0; tick < 140; tick++, now += 1.0 / 60)
		p.update(now, 1.0 / 60);
	CHECK(p.all().empty());
}

TEST_CASE("particles: a twinkle glides into its point and vanishes")
{
	particles p;
	p.start(23, { 1, 2, 3 }, { 0, 1, 0 }, 0x1234, 4.5f, 0);
	REQUIRE(p.all().size() == 1);
	double now = 0;
	for(int tick = 0; tick < 60 && !p.all().empty(); tick++)
		p.update(now += 1.0 / 60, 1.0 / 60);
	CHECK(p.all().empty());
}

TEST_CASE("barrel trail emits and moves eight fading sprites")
{
	particles p;
	p.start(15, { 1, 2, 3 }, { 0, 1, 0 }, 123, 4, 0);
	REQUIRE(p.all().size() == 8);
	const auto first = p.all()[0];
	CHECK(first.type == 9);
	CHECK(first.material == 123);
	CHECK(first.motion[1] >= 2);
	CHECK(first.motion[1] <= 8.8f);
	p.update(0.1, 0.1);
	REQUIRE(p.all().size() == 8);
	CHECK(p.all()[0].motion[0] == doctest::Approx(-0.16));
	CHECK(p.all()[0].position[1] > first.position[1]);
	CHECK(p.all()[0].alpha < first.alpha);
}

TEST_CASE("particles: landing in water while running rings first, the wake follows")
{
	particles p;
	p.richer_water = true;
	double now = 0;
	auto count = [&](std::uint32_t flags) {
		return std::ranges::count_if(p.all(), [&](const auto& particle) { return particle.flags == flags; });
	};
	particles::vec3 at{ 0, 0, 0 };
	// Rayman lands running at 8 units a second: the splash (kind 39), then the scripts ask for a
	// ripple every tick.
	p.start(39, at, { 0, 0.8f, 0 }, 0x56, 0, now, 7);
	for(int tick = 0; tick < 18; tick++, now += 1.0 / 60, at[0] += 8.0f / 60)
		p.start(7, at, { 200, 0, 1 }, 0x55, 0, now, 7);
	CHECK(count(0x10003300) >= 1); // the round ring
	CHECK(count(0x30002003) == 0); // no wake yet
	for(int tick = 0; tick < 42; tick++, now += 1.0 / 60, at[0] += 8.0f / 60)
		p.start(7, at, { 200, 0, 1 }, 0x55, 0, now, 7);
	CHECK(count(0x30002003) > 0);  // swimming on: the V
}

TEST_CASE("particles: wading leaves foot splashes, left and right in turn; swimming doesn't")
{
	auto run = [](bool grounded) {
		particles p;
		p.richer_water = true;
		double now = 0;
		particles::vec3 at{ 0, 0, 0 };
		// One second at 8 units a second, past the landing's first 0.4 s.
		for(int tick = 0; tick < 60; tick++, now += 1.0 / 60, at[0] += 8.0f / 60)
			p.start(7, at, { 200, 0, 1 }, 0x55, 0, now, 7, grounded);
		std::vector<float> sides;
		for(const auto& particle : p.all())
			if(particle.flags == 0x10002100)
				sides.push_back(particle.position[1]);
		return sides;
	};
	CHECK(run(false).empty());
	const auto sides = run(true);
	REQUIRE(sides.size() >= 3);  // about 0.6 s of wading at 0.9 units a step
	for(std::size_t i = 1; i < sides.size(); i++)
		CHECK(sides[i] * sides[i - 1] < 0);
}

TEST_CASE("particles: running again after standing in the water is not a landing")
{
	particles p;
	p.richer_water = true;
	double now = 0;
	auto count = [&](std::uint32_t flags) {
		return std::ranges::count_if(p.all(), [&](const auto& particle) { return particle.flags == flags; });
	};
	particles::vec3 at{ 0, 0, 0 };
	for(int tick = 0; tick < 60; tick++, now += 1.0 / 60, at[0] += 8.0f / 60)
		p.start(7, at, { 200, 0, 1 }, 0x55, 0, now, 7, true);
	// Standing still for 3 s makes no ripples; the old ones fade.
	now += 3;
	p.update(now, 3);
	REQUIRE(count(0x10003300) == 0);
	for(int tick = 0; tick < 18; tick++, now += 1.0 / 60, at[0] += 8.0f / 60)
		p.start(7, at, { 200, 0, 1 }, 0x55, 0, now, 7, true);
	CHECK(count(0x10003300) == 0); // no big landing ring
	CHECK(count(0x30002003) > 0);  // the wake goes on
}

TEST_CASE("particles: splash without kind 39 (kind 7 + kind 60) rings on take-off and landing")
{
	particles p;
	p.richer_water = true;
	auto count = [&](std::uint32_t flags) {
		return std::ranges::count_if(p.all(), [&](const auto& particle) { return particle.flags == flags; });
	};
	// Take-off at t = 0: kind 7 then kind 60 without kind 39.
	p.start(7, { 121.0f, 56.3f, -55.85f }, { 255, 0, 1 }, 0x55, 0, 0.0, 32);
	p.start(60, { 121.0f, 56.3f, -55.85f }, { 0, 0, 0 }, 0x56, 0, 0.0, 32);
	CHECK(count(0x10003300) == 1);
	CHECK(count(0x30002003) == 0);

	// Landing 1.63 s later (past the 1 s fresh window): must also make a round ring.
	p.update(1.63, 1.63);
	REQUIRE(count(0x10003300) == 0);
	p.start(7, { 134.0f, 58.1f, -55.85f }, { 255, 0, 1 }, 0x55, 0, 1.63, 32);
	p.start(60, { 134.0f, 58.1f, -55.85f }, { 0, 0, 0 }, 0x56, 0, 1.63, 32);
	CHECK(count(0x10003300) == 1);
	CHECK(count(0x30002003) == 0);

	// Short hop (0.6 s later across 8 units horizontally): still a round ring, not a V wake.
	p.update(2.23, 0.6);
	const auto rings_before = count(0x10003300);
	p.start(7, { 142.0f, 58.1f, -55.85f }, { 255, 0, 1 }, 0x55, 0, 2.23, 32);
	p.start(60, { 142.0f, 58.1f, -55.85f }, { 0, 0, 0 }, 0x56, 0, 2.23, 32);
	CHECK(count(0x10003300) == rings_before + 1);
	CHECK(count(0x30002003) == 0);

	// Rayman landing (kind 39 + kind 7 + kind 60) still makes one ring on that tick, not two.
	const auto before_rayman = count(0x10003300);
	p.start(39, { 0, 0, 0 }, { 0, 0.8f, 0 }, 0x54, 0, 5.0, 7);
	p.start(7, { 0, 0, 0 }, { 200, 0, 1 }, 0x55, 0, 5.0, 7);
	p.start(60, { 0, 0, 0 }, { 0, 0, 0 }, 0x56, 0, 5.0, 7);
	CHECK(count(0x10003300) == before_rayman + 1);
}

TEST_CASE("particles: slide streaks lie on the slope they are given, and level without one")
{
	const particles::vec3 point{ 10, 20, 30 }, along{ 0, -1, 0 };
	particles level, slope;
	level.start(8, point, along, 1, 0, 1.0);
	REQUIRE(level.all().size() == 2);
	for(const auto& p : level.all())
	{
		CHECK(p.position[2] == doctest::Approx(30.2f));
		CHECK(p.ground[2] == 1.0f);
	}
	// Like Water_20's steepest ice.
	const particles::vec3 ground{ -0.571f, 0.114f, 0.813f };
	slope.start(8, point, along, 1, 0, 1.0, 0, false, ground);
	REQUIRE(slope.all().size() == 2);
	for(const auto& p : slope.all())
	{
		// Each keeps the same height over the slope, on either side of him.
		const float over = (p.position[0] - 10) * ground[0] + (p.position[1] - 20) * ground[1] + (p.position[2] - 30) * ground[2];
		CHECK(over == doctest::Approx(0.2f * ground[2]));
		CHECK(p.ground == ground);
	}
	CHECK(std::abs(slope.all()[0].position[2] - slope.all()[1].position[2]) > 0.3f);
}
