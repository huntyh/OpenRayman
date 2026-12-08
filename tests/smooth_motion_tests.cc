// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.

#include "test_util.h"

#include <openrayman/actor.h>
#include <openrayman/animation.h>
#include <openrayman/game_data.h>
#include <openrayman/memory_image.h>
#include <openrayman/game/animation_player.h>
#include <openrayman/game/live_memory.h>
#include <openrayman/game/smooth_motion.h>
#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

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

namespace
{
	// Minimal writable memory image holding one actor's 3D data, one state, and one animation ref.
	struct test_anim_memory
	{
		openrayman::memory_image image;
		live_memory live{ image };
		std::uint32_t data = 0;
		std::uint32_t state_addr = 0;
		std::uint32_t ref_addr = 0;

		test_anim_memory(std::uint16_t frames, std::uint8_t rate, bool self_loop)
		{
			data = live.allocate(0x200);
			state_addr = live.allocate(0x40);
			ref_addr = live.allocate(0x20);
			live.write<std::uint32_t>(data + data_3d::current_state, state_addr);
			live.write<std::uint32_t>(data + data_3d::next_state, state_addr);
			live.write<std::uint8_t>(data + data_3d::playback_rate, rate);
			live.write<std::uint32_t>(state_addr + state::animation, ref_addr);
			live.write<std::uint32_t>(state_addr + state::after, self_loop ? state_addr : 0u);
			live.write<std::uint8_t>(state_addr + state::rate, rate);
			live.write<std::uint16_t>(ref_addr, frames);
		}
	};

	openrayman::animation_bank cyclic_bank(std::uint16_t frames)
	{
		openrayman::animation_bank bank;
		openrayman::animation a;
		a.frames = frames;
		a.speed = 30;
		a.channels = 1;
		bank.animations.push_back(a);
		bank.frames.resize(frames);
		bank.channels.push_back({});
		bank.channels[0].vector = 1; // zero pivot
		bank.ntto_choices.push_back(0);
		bank.objects.push_back({ 0, 0 });
		bank.quaternions = { { 0, 0, 0, 1 } };
		bank.vectors = { { 1, 1, 1 }, { 0, 0, 0 } };
		// Smooth triangle wave 0 -> 1 -> 0 across `frames`, last keyframe at frames - 1 without 0x200.
		const std::uint16_t mid = frames / 2;
		bank.vectors.push_back({ 1.0f, 0.0f, 0.0f });
		bank.vectors.push_back({ 1.0f / float(frames - mid), 0.0f, 0.0f });
		openrayman::animation_keyframe k0, km, ke;
		k0.frame = 0; k0.position_vector = 1; k0.pivot_position = { 0, 0, 0 };
		km.frame = mid; km.position_vector = 2; km.pivot_position = { 1.0f, 0, 0 };
		ke.frame = std::uint16_t(frames - 1); ke.flags = 0x80;
		ke.position_vector = 3; ke.pivot_position = { 1.0f / float(frames - mid), 0, 0 };
		bank.keyframes = { k0, km, ke };
		bank.frame_keys.resize(frames);
		for(std::uint16_t f = 0; f < frames; ++f)
			bank.frame_keys[f] = f < mid ? 0u : (f < frames - 1 ? 1u : 2u);
		return bank;
	}
}

TEST_CASE("smooth_actor_frame flows continuous loops across the wrap without freezing or snapping")
{
	const auto bank = cyclic_bank(46);
	CHECK(continuous_loop_animation(bank, 0));

	test_anim_memory mem(46, 40, true);
	std::optional<double> prev_frame;
	std::optional<float> prev_x;
	int wrapped_draws = 0;
	int wraps = 0;
	// Step 90 ticks (alternating 16/17/17 ms like 60 Hz) and sample 5 sub-tick draws per tick (~300 Hz).
	constexpr std::uint32_t tick_ms[3] = { 16, 17, 17 };
	for(int tick = 0; tick < 90; ++tick)
	{
		play_animation(mem.live, mem.data, tick_ms[tick % 3]);
		for(int sub = 0; sub < 5; ++sub)
		{
			const double clock = (double(sub) + 0.5) / 5.0 / 60.0;
			const auto s = smooth_actor_frame(mem.live, mem.data, bank, 0, true, clock, prev_frame);
			REQUIRE(s.frame >= 0.0);
			REQUIRE(s.frame < 46.0);
			if(s.frame > 45.0)
			{
				CHECK(s.wrap_last_frame);
				wrapped_draws++;
			}
			if(prev_frame)
			{
				const bool wrapped = s.frame + 23.0 < *prev_frame;
				if(wrapped)
					wraps++;
				else
					// Allow only the sub-millisecond integer-tick jitter (~0.03 frames), never a full-frame snap back.
					CHECK(s.frame >= *prev_frame - 0.05);
			}
			const float x = openrayman::pose(bank, 0, s.frame, 0, s.wrap_last_frame)[0].local.m[0][3];
			if(prev_x && tick >= 60 && tick <= 75)
			{
				// Across the loop boundary: never frozen (0 move) and never a multi-frame jump.
				// (At the exact wrap f=0 the triangle wave reverses direction, so check > 0.0002f.)
				const float dx = std::abs(x - *prev_x);
				CHECK(dx > 0.0002f);
				CHECK(dx < 0.015f);
			}
			prev_frame = s.frame;
			prev_x = x;
		}
	}
	CHECK(wraps >= 1);
	CHECK(wrapped_draws >= 5);

	// Sub-tick overshoot before reached_end clamps just below total instead of prematurely wrapping.
	mem.live.write<std::uint8_t>(mem.data + data_3d::reached_end, 0);
	mem.live.write<std::uint32_t>(mem.data + data_3d::elapsed, 1134);
	const auto over = smooth_actor_frame(mem.live, mem.data, bank, 0, true, 0.0165, 45.95);
	CHECK(over.frame < 46.0);
	CHECK(over.frame > 45.99);
	CHECK(over.wrap_last_frame);
}

TEST_CASE("smooth_actor_frame holds non-continuous self-loops on reached_end without flashing frame 0")
{
	// One-shot animation saved on a self-looping state (like Jail_20's anim 412, card #97):
	// big discontinuity between the last frame and frame 0.
	openrayman::animation_bank bank;
	openrayman::animation a;
	a.frames = 4;
	a.speed = 30;
	a.channels = 1;
	bank.animations.push_back(a);
	bank.frames.resize(4);
	bank.channels.push_back({});
	bank.channels[0].vector = 1;
	bank.ntto_choices.push_back(0);
	bank.objects.push_back({ 0, 0 });
	bank.quaternions = { { 0, 0, 0, 1 } };
	bank.vectors = { { 1, 1, 1 }, { 0, 0, 0 }, { 4, 0, 0 } };
	openrayman::animation_keyframe k0, k2;
	k0.frame = 0; k0.position_vector = 1; k0.pivot_position = { 0, 0, 0 };
	k2.frame = 2; k2.flags = 0x80; k2.position_vector = 2; k2.pivot_position = { 4, 0, 0 };
	bank.keyframes = { k0, k2 };
	bank.frame_keys = { 0, 0, 1, 1 };

	CHECK_FALSE(continuous_loop_animation(bank, 0));

	test_anim_memory mem(4, 30, true);
	mem.live.write<std::uint8_t>(mem.data + data_3d::reached_end, 1);
	mem.live.write<std::uint16_t>(mem.data + data_3d::frame, 3);
	mem.live.write<std::uint32_t>(mem.data + data_3d::elapsed, 134);
	const auto held = smooth_actor_frame(mem.live, mem.data, bank, 0, true, 0.008, 3.85);
	CHECK_FALSE(held.wrap_last_frame);
	CHECK(held.frame == doctest::Approx(3.85));
	CHECK(openrayman::pose(bank, 0, held.frame, 0, held.wrap_last_frame)[0].local.m[0][3] == doctest::Approx(4.0f));
}

TEST_CASE("Learn_31 vine hang animation 30 wraps smoothly across sub-tick draws (#214)")
{
	const auto dir = real_game_dir();
	if(!dir)
		return;
	const auto game = openrayman::game_data::locate(*dir);
	REQUIRE(game);

	{
		const auto files = openrayman::load_level_files(*game, "Learn_31");
		const auto bank = openrayman::read_animation_bank(files);
		REQUIRE(bank.animations.size() > 30);
		REQUIRE(bank.animations[30].frames == 46);
		CHECK(continuous_loop_animation(bank, 30));

		// Animation 30's head (ch 8) and right hand (ch 3) have authored 2-keyframe scale_axes
		// drift across frames 0..45 that must be closed per-channel without stalling the body.
		const auto seams = openrayman::animation_loop_seams(bank, 30);
		CHECK(seams.size() == 2);
		CHECK(std::ranges::any_of(seams, [](const auto& s) { return s.id == 8; }));
		CHECK(std::ranges::any_of(seams, [](const auto& s) { return s.id == 3; }));

		auto max_axis_deg = [](const affine& a, const affine& b) {
			double best = 0.0;
			for(int col = 0; col < 3; ++col)
			{
				double ax = a.m[0][col], ay = a.m[1][col], az = a.m[2][col];
				double bx = b.m[0][col], by = b.m[1][col], bz = b.m[2][col];
				const double la = std::sqrt(ax * ax + ay * ay + az * az);
				const double lb = std::sqrt(bx * bx + by * by + bz * bz);
				ax /= la; ay /= la; az /= la;
				bx /= lb; by /= lb; bz /= lb;
				const double cx = ay * bz - az * by;
				const double cy = az * bx - ax * bz;
				const double cz = ax * by - ay * bx;
				const double angle = std::atan2(std::sqrt(cx * cx + cy * cy + cz * cz), ax * bx + ay * by + az * bz) * 57.295779513;
				best = std::max(best, angle);
			}
			return best;
		};

		// Simulate Rayman's vine-hang state (state 32: anim 30, 46 frames, 40 fps, self-looping)
		// across two full loops at 60 Hz with 5 sub-tick draws per tick (~300 Hz), mirroring
		// main.cc's loop_watch + pose_channels path.
		test_anim_memory mem(46, 40, true);
		openrayman::actor_set::entry actor;
		actor.animation = std::uint16_t(30);
		actor.loops = true;
		actor.loop_seams = seams;
		bool looped = false;
		std::optional<double> prev_frame;
		std::vector<openrayman::posed_channel> prev_pose;
		int boundary_draws = 0;
		double mid_head_rot = 0.0, loop_head_rot = 0.0;
		double mid_ear4_rot = 0.0, loop_ear4_rot = 0.0;
		double mid_ear5_rot = 0.0, loop_ear5_rot = 0.0;
		double mid_ear4_pos = 0.0, loop_ear4_pos = 0.0;
		constexpr std::uint32_t tick_ms[3] = { 16, 17, 17 };
		for(int tick = 0; tick < 160; ++tick)
		{
			play_animation(mem.live, mem.data, tick_ms[tick % 3]);
			for(int sub = 0; sub < 5; ++sub)
			{
				const double clock = (double(sub) + 0.5) / 5.0 / 60.0;
				const auto s = smooth_actor_frame(mem.live, mem.data, bank, 30, true, clock, prev_frame);
				if(prev_frame && s.frame + 23.0 < *prev_frame)
					looped = true;
				actor.wrap_last_frame = s.wrap_last_frame;
				actor.close_loop_seams = looped;
				const auto posed = openrayman::pose_channels(actor, bank, s.frame);
				if(!prev_pose.empty() && prev_frame)
				{
					const bool at_boundary = (*prev_frame >= 44.5 || s.frame <= 1.0);
					const double r8 = max_axis_deg(prev_pose[8].world, posed[8].world);
					const double r4 = max_axis_deg(prev_pose[4].world, posed[4].world);
					const double r5 = max_axis_deg(prev_pose[5].world, posed[5].world);
					const double dx4 = posed[4].world.m[0][3] - prev_pose[4].world.m[0][3];
					const double dy4 = posed[4].world.m[1][3] - prev_pose[4].world.m[1][3];
					const double dz4 = posed[4].world.m[2][3] - prev_pose[4].world.m[2][3];
					const double p4 = std::sqrt(dx4 * dx4 + dy4 * dy4 + dz4 * dz4);
					if(at_boundary)
					{
						loop_head_rot = std::max(loop_head_rot, r8);
						loop_ear4_rot = std::max(loop_ear4_rot, r4);
						loop_ear5_rot = std::max(loop_ear5_rot, r5);
						loop_ear4_pos = std::max(loop_ear4_pos, p4);

						float max_move = 0.0f;
						for(std::size_t c = 0; c < posed.size() && c < prev_pose.size(); ++c)
						{
							const float dx = posed[c].world.m[0][3] - prev_pose[c].world.m[0][3];
							const float dy = posed[c].world.m[1][3] - prev_pose[c].world.m[1][3];
							const float dz = posed[c].world.m[2][3] - prev_pose[c].world.m[2][3];
							max_move = std::max(max_move, std::sqrt(dx * dx + dy * dy + dz * dz));
						}
						// Before #214's wrap_last fix, draws in [45, 46) froze at max_move == 0 for ~25 ms
						// and then teleported 0.0239 units on the first draw after 0.
						CHECK(max_move > 0.0005f);
						CHECK(max_move < 0.006f);
						boundary_draws++;
					}
					else if(s.frame >= 2.0 && s.frame <= 44.0)
					{
						mid_head_rot = std::max(mid_head_rot, r8);
						mid_ear4_rot = std::max(mid_ear4_rot, r4);
						mid_ear5_rot = std::max(mid_ear5_rot, r5);
						mid_ear4_pos = std::max(mid_ear4_pos, p4);
					}
				}
				prev_frame = s.frame;
				prev_pose = posed;
			}
		}
		CHECK(looped);
		CHECK(boundary_draws >= 36);
		// The head's (and ears') per-draw rotation at the loop must be no bigger than mid-animation,
		// and the ears' per-draw translation stays small (before #214's per-channel seam closure,
		// ch 8 jumped ~0.35 deg/draw and ch 4/5 jumped ~0.0035 u/draw across [45, 46)).
		CHECK(mid_head_rot > 0.03);
		CHECK(loop_head_rot <= mid_head_rot);
		CHECK(loop_ear4_rot <= mid_ear4_rot);
		CHECK(loop_ear5_rot <= mid_ear5_rot);
		CHECK(loop_ear4_pos < 0.001);
	}

	// Regression guard: Jail_20's one-shot landing on a self-looping state (anim 412, card #97)
	// and Learn_10's seamed swinging cage (anim 427) are NOT continuous loops.
	{
		const auto files = openrayman::load_level_files(*game, "Jail_20");
		const auto bank = openrayman::read_animation_bank(files);
		REQUIRE(bank.animations.size() > 412);
		CHECK_FALSE(continuous_loop_animation(bank, 412));
	}
	{
		const auto files = openrayman::load_level_files(*game, "Learn_10");
		const auto bank = openrayman::read_animation_bank(files);
		REQUIRE(bank.animations.size() > 427);
		CHECK_FALSE(continuous_loop_animation(bank, 427));
	}
}
