// First draft of these tests written by the local model, then reviewed.

#include "../src/renderer/marsh_layers.h"
#include "../src/renderer/marsh_paths.h"
#include <openrayman/animation.h>
#include <openrayman/actor.h>
#include <openrayman/game/pose_improvements.h>
#include <openrayman/game_data.h>
#include <openrayman/level_header.h>
#include <openrayman/memory_image.h>
#include <openrayman/scene.h>

#include "test_util.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <limits>

using namespace openrayman;

static animation_bank two_keyframe_bank();

static void check_identity(const std::array<float, 9>& m)
{
	for(int i = 0; i < 9; i++)
		CHECK(m[i] == doctest::Approx(i % 4 == 0 ? 1.0f : 0.0f));
}

TEST_CASE("pose: interpolated position follows the rotating channel pivot")
{
	animation_bank bank = two_keyframe_bank();
	bank.vectors.push_back({ 1, 0, 0 });
	bank.channels[0].vector = 3;
	bank.keyframes[0].pivot_position = { 1, 0, 0 };
	bank.keyframes[1].pivot_position = { 1, 0, 0 };
	const auto part = pose(bank, 0, 1)[0].local;
	// The pivot stays at (1, 0), so the part's origin moves as it turns.
	CHECK(part.m[0][3] + part.m[0][0] == doctest::Approx(1.0f));
	CHECK(part.m[1][3] + part.m[1][0] == doctest::Approx(0.0f).epsilon(1e-6));
	bank.keyframes[0].flags |= 0x8;
	const auto held = pose(bank, 0, 1)[0].local;
	CHECK(held.m[0][3] == doctest::Approx(0.0f));
	CHECK(held.m[1][3] == doctest::Approx(0.0f));
}

TEST_CASE("quaternion_to_matrix: identity, also unnormalized and zero")
{
	check_identity(quaternion_to_matrix(0, 0, 0, 1));
	check_identity(quaternion_to_matrix(0, 0, 0, 3));
	check_identity(quaternion_to_matrix(0, 0, 0, 0));
}

TEST_CASE("quaternion_to_matrix: 90 degrees about Z turns X into Y")
{
	const float half = 3.14159265f / 4;
	const auto m = quaternion_to_matrix(0, 0, std::sin(half), std::cos(half));
	CHECK(m[0] == doctest::Approx(0.0f).epsilon(1e-6));
	CHECK(m[3] == doctest::Approx(1.0f));
	CHECK(m[6] == doctest::Approx(0.0f).epsilon(1e-6));
}

// One animation of four frames with one channel and keyframes at frames 0 and 2: it moves from
// the origin to x = 4 and turns 90 degrees about Z, then holds still after its last keyframe.
static animation_bank two_keyframe_bank()
{
	animation_bank bank;
	animation a;
	a.frames = 4;
	a.channels = 1;
	bank.animations.push_back(a);
	bank.frames.resize(4);
	bank.channels.push_back({});
	bank.channels[0].vector = 1; // zero pivot
	bank.ntto_choices.push_back(0);
	bank.objects.push_back({ 0, 5 });
	bank.frame_keys = { 0, 0, 1, 1 };
	bank.vectors = { { 1, 1, 1 }, { 0, 0, 0 }, { 4, 0, 0 } };
	const float half = 3.14159265f / 4;
	// The second rotation is stored as -q, which is the same rotation: blending must take the short way.
	bank.quaternions = { { 0, 0, 0, 1 }, { 0, 0, -std::sin(half), -std::cos(half) } };
	animation_keyframe first, last;
	first.position_vector = 1;
	last.frame = 2;
	last.flags = 0x80;
	last.quaternion = 1;
	last.position_vector = 2;
	last.pivot_position = { 4, 0, 0 };
	bank.keyframes = { first, last };
	return bank;
}

TEST_CASE("pose: morphs match channel and whole frame")
{
	auto bank = two_keyframe_bank();
	bank.channels[0].id = 12;
	bank.animations[0].morphs = 2;
	bank.morphs = { { 16, 42, 12, 1, 0 }, { 9, 100, 12, 2, 0 } };
	CHECK_FALSE(pose(bank, 0, 0.9)[0].morph);
	auto blended = pose(bank, 0, 1.9)[0];
	REQUIRE(blended.morph);
	CHECK(blended.morph->target == 16);
	CHECK(blended.morph->amount == 42);
	CHECK(pose(bank, 0, 2)[0].morph->target == 9);
	CHECK_FALSE(pose(bank, 0, 3)[0].morph);
	actor_set::entry actor;
	actor.animation = 0;
	actor.meshes.resize(17);
	actor.scales.resize(17);
	actor.meshes[5] = 3;
	actor.meshes[9] = 4;
	actor.meshes[16] = 7;
	std::vector<posed_part> parts;
	pose_actor(actor, bank, 1, parts);
	REQUIRE(parts.size() == 1);
	CHECK(parts[0].mesh == 3);
	CHECK(parts[0].morph_mesh == 7);
	CHECK(parts[0].morph_amount == 42);
	parts.clear();
	pose_actor(actor, bank, 2, parts);
	REQUIRE(parts.size() == 1);
	CHECK(parts[0].mesh == 4);
	CHECK_FALSE(parts[0].morph_mesh);
}

TEST_CASE("pose: world channel placements preserve axes and carry hidden parents' children")
{
	auto bank = two_keyframe_bank();
	bank.animations[0].channels = 3;
	bank.channels[0].id = 12; // child comes before its parent in the array
	for(std::int16_t id : { 21, 37 })
	{
		auto channel = bank.channels[0];
		channel.id = id;
		bank.channels.push_back(channel);
	}
	bank.hierarchies = { {12, 21}, {21, 37} };
	for(auto& frame : bank.frames) frame.hierarchy_count = 2;
	actor_set::entry actor;
	actor.animation = 0;
	actor.world.m[0][3] = 100;
	actor.meshes.resize(6); actor.scales.resize(6); actor.meshes[5] = 0;
	std::vector<posed_part> normal, placed;
	pose_actor(actor, bank, 1, normal);
	pose_actor(actor, bank, 1, placed, {{21, {10, 20, 30}}});
	REQUIRE(normal.size() == 3); REQUIRE(placed.size() == 3);
	for(int axis = 0; axis < 3; ++axis)
	{
		CHECK(placed[1].world.m[axis][3] == doctest::Approx(vec3{10, 20, 30}[axis]));
		CHECK(placed[0].world.m[axis][3] - placed[1].world.m[axis][3] ==
			doctest::Approx(normal[0].world.m[axis][3] - normal[1].world.m[axis][3]));
		for(int column = 0; column < 3; ++column)
			CHECK(placed[0].world.m[axis][column] == doctest::Approx(normal[0].world.m[axis][column]));
	}
	// A child override is absolute even when its parent was also moved.
	placed.clear();
	pose_actor(actor, bank, 1, placed, {{21, {10, 20, 30}}, {12, {-4, -5, -6}}});
	CHECK(placed[0].world.m[0][3] == doctest::Approx(-4));
	// Hide the parent's object only; it must still carry the child.
	bank.objects.push_back({2, 5}); bank.ntto_choices.push_back(1); bank.channels[1].ntto = 1;
	placed.clear();
	pose_actor(actor, bank, 1, placed, {{21, {10, 20, 30}}});
	REQUIRE(placed.size() == 2);
	CHECK(placed[0].world.m[0][3] == doctest::Approx(10 + normal[0].world.m[0][3] - normal[1].world.m[0][3]));
}

TEST_CASE("pose: parent changes hold local keys, including loop blends")
{
	auto bank = two_keyframe_bank();
	bank.animations[0].channels = 3;
	bank.channels[0].id = 12;
	// Parent ids deliberately differ from their channel indices.
	for(std::int16_t id : { 21, 37 })
	{
		auto parent = bank.channels[0];
		parent.id = id;
		parent.frame_keys = static_cast<std::uint32_t>(bank.frame_keys.size());
		bank.frame_keys.insert(bank.frame_keys.end(), 4, 2);
		bank.channels.push_back(parent);
	}
	bank.keyframes.push_back(bank.keyframes[0]);
	bank.keyframes[2].flags = 0x80;
	bank.hierarchies = { { 12, 21 }, { 12, 37 } };
	for(std::size_t f = 0; f < bank.frames.size(); f++)
	{
		bank.frames[f].hierarchy_count = 1;
		bank.frames[f].hierarchy_start = f < 2 ? 0 : 1;
	}
	bank.vectors.push_back({ 2, 3, 4 });
	bank.keyframes[1].scale_vector = 3;
	bank.keyframes[0].ease = 1;
	bank.keyframes[1].ease = 8192;
	const auto first = pose(bank, 0, 0)[0];
	const auto last = pose(bank, 0, 2)[0];
	auto check_local = [](const affine& actual, const affine& expected) {
		for(int r = 0; r < 3; r++)
			for(int c = 0; c < 4; c++)
				CHECK(actual.m[r][c] == doctest::Approx(expected.m[r][c]));
	};

	SUBCASE("head to hand: position, rotation and scale switch with the parent")
	{
		for(double frame : { 0.5, 1.0, 1.5, 1.99 })
		{
			const auto held = pose(bank, 0, frame)[0];
			CHECK(held.parent == std::optional<std::size_t>(1));
			check_local(held.local, first.local);
		}
		CHECK(last.parent == std::optional<std::size_t>(2));
		CHECK(last.local.m[0][3] == doctest::Approx(4.0f));
		CHECK(last.local.uniform_scale() > first.local.uniform_scale());
		CHECK(std::abs(last.local.m[1][0]) > 1.0f);
	}
	SUBCASE("root to parent also holds")
	{
		bank.frames[0].hierarchy_count = bank.frames[1].hierarchy_count = 0;
		const auto held = pose(bank, 0, 1.5)[0];
		CHECK_FALSE(held.parent);
		check_local(held.local, first.local);
	}
	SUBCASE("different hierarchy records with the same parent still interpolate and ease")
	{
		bank.hierarchies[1][1] = 21;
		CHECK(pose(bank, 0, 1)[0].local.m[0][3] == doctest::Approx(1.0f));
	}
	SUBCASE("0x200 cannot blend back into another parent's space")
	{
		bank.keyframes[1].flags |= 0x200;
		check_local(pose(bank, 0, 3.5)[0].local, last.local);
	}
	SUBCASE("seam glide cannot blend back into another parent's space")
	{
		check_local(pose(bank, 0, 3.5, 2)[0].local, last.local);
		bank.keyframes[1].flags |= 0x200;
		check_local(pose(bank, 0, 3.5, 2)[0].local, last.local);
		CHECK(pose(bank, 0, 4, 2)[0].parent == first.parent);
		check_local(pose(bank, 0, 4, 2)[0].local, first.local);
	}
}

TEST_CASE("pose_actor: a self-loop holds its ending until an authored wrap")
{
	// A script can switch a self-looping landing state to idle at the end. Blending into
	// its opening pose early briefly replays the landing (Jail_20 stand-in, card 97).
	animation_bank bank = two_keyframe_bank();
	actor_set::entry actor;
	actor.animation = 0;
	actor.loops = true;
	actor.meshes.resize(6);
	actor.scales.resize(6);
	actor.meshes[5] = 0;
	auto x_at = [&](double frame) {
		std::vector<posed_part> parts;
		pose_actor(actor, bank, frame, parts);
		REQUIRE(parts.size() == 1);
		return parts[0].world.m[0][3];
	};
	CHECK(x_at(3.5) == doctest::Approx(4.0f));
	CHECK(x_at(3.99) == doctest::Approx(4.0f));
	CHECK(x_at(4.0) == doctest::Approx(0.0f));
	bank.keyframes[1].flags |= 0x200;
	CHECK(x_at(3.5) == doctest::Approx(1.0f));
}

TEST_CASE("pose: blends between keyframes, holds after the last, loops back when flagged, eases")
{
	animation_bank bank = two_keyframe_bank();
	auto x_at = [&](double frame) {
		auto channels = pose(bank, 0, frame);
		REQUIRE(channels.size() == 1);
		CHECK(channels[0].object == std::optional<std::uint16_t>(std::uint16_t(5)));
		return channels[0].local.m[0][3];
	};
	CHECK(x_at(0) == doctest::Approx(0.0f));
	CHECK(x_at(0.5) == doctest::Approx(1.0f));
	CHECK(x_at(1) == doctest::Approx(2.0f));
	CHECK(x_at(2) == doctest::Approx(4.0f));
	CHECK(x_at(3.5) == doctest::Approx(4.0f)); // after the last keyframe: held
	CHECK(x_at(4.5) == doctest::Approx(1.0f)); // wraps around
	CHECK(x_at(-0.5) == doctest::Approx(4.0f));

	// Flag 0x200 on the last keyframe: frames 2..4 blend back to the first.
	bank.keyframes[1].flags = 0x280;
	CHECK(x_at(3) == doctest::Approx(2.0f));
	CHECK(x_at(3.5) == doctest::Approx(1.0f));

	// Easing towards the second keyframe: t = 0.5 becomes 0.5 * (1 + 1 * -0.5) = 0.25.
	bank.keyframes[0].ease = 1; // the current key enables the next key's easing
	bank.keyframes[1].ease = 8192;
	CHECK(x_at(1) == doctest::Approx(1.0f));
	bank.keyframes[1].flags = 0x80;
	bank.keyframes[1].ease = 0;
	bank.keyframes[0].ease = 0;

	// Our loop seam glide: over the last quarter (frame 3..4) it slides from the held x = 4 into the
	// first frame's x = 0; halfway (smoothstep 0.5) is x = 2.
	CHECK(pose(bank, 0, 3.5, 2)[0].local.m[0][3] == doctest::Approx(2.0f));
	CHECK(pose(bank, 0, 2.5, 2)[0].local.m[0][3] == doctest::Approx(4.0f));
	// The glide blends final positions: a held x of 4 × multiplier 2 = 8 is halfway at 4, not at
	// (4 → 0) × (2 → 1) = 3.
	bank.keyframes[1].position_multiplier = 2;
	CHECK(pose(bank, 0, 2.5, 2)[0].local.m[0][3] == doctest::Approx(8.0f));
	CHECK(pose(bank, 0, 3.5, 2)[0].local.m[0][3] == doctest::Approx(4.0f));
	bank.keyframes[1].position_multiplier = 1;

	// Halfway through the turn: 45 degrees, not the long way round.
	auto halfway = pose(bank, 0, 1);
	CHECK(std::abs(halfway[0].local.m[0][0]) == doctest::Approx(std::sqrt(0.5f)));
	CHECK(std::abs(halfway[0].local.m[1][0]) == doctest::Approx(std::sqrt(0.5f)));
}

TEST_CASE("pose: wrap_last smoothly interpolates the final fractional frame into frame 0")
{
	// 4-frame cyclic animation (0 -> 1 -> 2 -> 1 -> 0) whose last keyframe sits at frame 3
	// without flag 0x200 and with hold flags 0x08/0x02, as Fix/level loops store them.
	animation_bank bank;
	animation a;
	a.frames = 4;
	a.channels = 1;
	bank.animations.push_back(a);
	bank.frames.resize(4);
	bank.channels.push_back({});
	bank.channels[0].vector = 1; // zero pivot
	bank.ntto_choices.push_back(0);
	bank.objects.push_back({ 0, 5 });
	bank.frame_keys = { 0, 0, 1, 2 };
	bank.vectors = { { 1, 1, 1 }, { 0, 0, 0 }, { 2, 0, 0 }, { 1, 0, 0 } };
	bank.quaternions = { { 0, 0, 0, 1 } };
	animation_keyframe k0, k2, k3;
	k0.frame = 0; k0.position_vector = 1; k0.pivot_position = { 0, 0, 0 };
	k2.frame = 2; k2.position_vector = 2; k2.pivot_position = { 2, 0, 0 };
	k3.frame = 3; k3.flags = 0x80 | 0x08 | 0x02; k3.position_vector = 3; k3.pivot_position = { 1, 0, 0 };
	bank.keyframes = { k0, k2, k3 };

	// Default (wrap_last = false): holds frame 3 across (3, 4), matching the original game.
	CHECK(pose(bank, 0, 3.0)[0].local.m[0][3] == doctest::Approx(1.0f));
	CHECK(pose(bank, 0, 3.5)[0].local.m[0][3] == doctest::Approx(1.0f));
	CHECK(pose(bank, 0, 3.9)[0].local.m[0][3] == doctest::Approx(1.0f));

	// With wrap_last = true: integer frame 3 is unchanged, while (3, 4) blends smoothly to frame 0.
	CHECK(pose(bank, 0, 3.0, 0, true)[0].local.m[0][3] == doctest::Approx(1.0f));
	CHECK(pose(bank, 0, 3.25, 0, true)[0].local.m[0][3] == doctest::Approx(0.75f));
	CHECK(pose(bank, 0, 3.5, 0, true)[0].local.m[0][3] == doctest::Approx(0.5f));
	CHECK(pose(bank, 0, 3.9, 0, true)[0].local.m[0][3] == doctest::Approx(0.1f));

	// pose_actor honours actor_set::entry::wrap_last_frame.
	actor_set::entry actor;
	actor.animation = 0;
	actor.loops = true;
	actor.wrap_last_frame = true;
	actor.meshes.resize(6);
	actor.scales.resize(6);
	actor.meshes[5] = 0;
	std::vector<posed_part> parts;
	pose_actor(actor, bank, 3.5, parts);
	REQUIRE(parts.size() == 1);
	CHECK(parts[0].world.m[0][3] == doctest::Approx(0.5f));

	// Parent change between frame 3 and frame 0 still holds safely.
	bank.animations[0].channels = 2;
	bank.channels[0].id = 12;
	auto parent = bank.channels[0];
	parent.id = 21;
	parent.frame_keys = 4;
	bank.frame_keys.insert(bank.frame_keys.end(), 4, 0);
	bank.channels.push_back(parent);
	bank.hierarchies = { { 12, 21 } };
	bank.frames[3].hierarchy_count = 1;
	bank.frames[3].hierarchy_start = 0;
	CHECK(pose(bank, 0, 3.5, 0, true)[0].local.m[0][3] == doctest::Approx(1.0f));
}

TEST_CASE("animation_loop_seams and pose_channels close per-channel local drift without stalling continuous channels")
{
	// 10-frame loop with 2 channels:
	// - ch 0 (continuous body): cyclic x = 0 -> 2 -> 0 across 10 frames (last key at f=9, x=0.4).
	// - ch 1 (drifting head, child of ch 0): 2 keys f=0 (0 deg) and f=9 (4 deg about Z), drifting
	//   0.44 deg/frame then snapping -4 deg back at the loop wrap.
	animation_bank bank;
	animation a;
	a.frames = 10;
	a.channels = 2;
	bank.animations.push_back(a);
	bank.frames.resize(10);
	for(auto& f : bank.frames) { f.hierarchy_count = 1; f.hierarchy_start = 0; }
	bank.hierarchies = { { 1, 0 } };
	bank.ntto_choices = { 0 };
	bank.objects = { { 0, 0 } };
	bank.vectors = { { 1, 1, 1 }, { 0, 0, 0 }, { 2, 0, 0 }, { 0.4f, 0, 0 } };
	const float half_angle = 4.0f * 3.14159265f / 180.0f * 0.5f;
	bank.quaternions = {
		{ 0, 0, 0, 1 },
		{ 0, 0, std::sin(half_angle), std::cos(half_angle) }
	};
	// Channel 0 keyframes: k0 (f0, x=0), k1 (f5, x=2), k2 (f9, x=0.4, last)
	animation_keyframe c0_0, c0_5, c0_9;
	c0_0.frame = 0; c0_0.position_vector = 1; c0_0.pivot_position = { 0, 0, 0 };
	c0_5.frame = 5; c0_5.position_vector = 2; c0_5.pivot_position = { 2, 0, 0 };
	c0_9.frame = 9; c0_9.flags = 0x80; c0_9.position_vector = 3; c0_9.pivot_position = { 0.4f, 0, 0 };
	// Channel 1 keyframes: k3 (f0, 0 deg), k4 (f9, 4 deg, last)
	animation_keyframe c1_0, c1_9;
	c1_0.frame = 0; c1_0.position_vector = 1; c1_0.quaternion = 0;
	c1_9.frame = 9; c1_9.flags = 0x80; c1_9.position_vector = 1; c1_9.quaternion = 1;
	bank.keyframes = { c0_0, c0_5, c0_9, c1_0, c1_9 };

	animation_channel ch0, ch1;
	ch0.id = 0; ch0.vector = 1; ch0.frame_keys = 0; ch0.keyframe = 0;
	ch1.id = 1; ch1.vector = 1; ch1.frame_keys = 10; ch1.keyframe = 3;
	bank.channels = { ch0, ch1 };
	bank.frame_keys.resize(20);
	for(std::size_t f = 0; f < 10; ++f)
	{
		bank.frame_keys[f] = f < 5 ? 0u : (f < 9 ? 1u : 2u);
		bank.frame_keys[10 + f] = f < 9 ? 3u : 4u;
	}

	const auto seams = animation_loop_seams(bank, 0);
	REQUIRE(seams.size() == 1);
	CHECK(seams[0].id == 1);

	actor_set::entry actor;
	actor.animation = std::uint16_t(0);
	actor.loops = true;
	actor.loop_seams = seams;

	// Pass 1 on (9, 10) with wrap_last_frame: ch 0 wraps smoothly (x=0.2 at 9.5), while ch 1 holds end_local.
	actor.wrap_last_frame = true;
	actor.close_loop_seams = false;
	const auto end_pose = pose_channels(actor, bank, 9.0);
	const auto mid_wrap = pose_channels(actor, bank, 9.5);
	CHECK(mid_wrap[0].world.m[0][3] == doctest::Approx(0.2f));
	CHECK(mid_wrap[1].sample.local.m[0][1] == doctest::Approx(end_pose[1].sample.local.m[0][1]));

	// Pass 2 after wrap (close_loop_seams = true): at f=0 ch 1 matches end_local with zero jump.
	actor.wrap_last_frame = false;
	actor.close_loop_seams = true;
	const auto after_wrap = pose_channels(actor, bank, 0.0);
	CHECK(after_wrap[0].world.m[0][3] == doctest::Approx(0.0f));
	for(int r = 0; r < 3; ++r)
		for(int c = 0; c < 4; ++c)
			CHECK(after_wrap[1].sample.local.m[r][c] == doctest::Approx(end_pose[1].sample.local.m[r][c]));
}

TEST_CASE("pose_improvements: stretches an attached part only when needed and leaves other levels alone")
{
	animation_bank bank;
	animation a;
	a.frames = 2;
	a.channels = 2;
	bank.animations.push_back(a);
	bank.frames.resize(2);
	bank.objects = { { 0, 0 }, { 0, 1 } };
	bank.ntto_choices = { 0, 1 };
	bank.quaternions = { { 0, 0, 0, 1 } };
	bank.vectors = {
		{ 0, 0, 0 },        // 0: pivot
		{ 0, 0, -3.0f },    // 1: cap pos
		{ 1, 1, 1 },        // 2: unit scale
		{ 0, 0, -7.0f },    // 3: stretch base pos
		{ 1.1f, 1.1f, 0.6f }, // 4: compressed scale (rim reaches -7 + 5*0.6 = -4.0 < -3.0)
		{ 0.9f, 0.9f, 1.2f }, // 5: stretched scale (rim reaches -7 + 5*1.2 = -1.0 > -3.0)
	};
	animation_channel cap_ch;
	cap_ch.id = 0; cap_ch.vector = 0; cap_ch.ntto = 0; cap_ch.frame_keys = 0; cap_ch.keyframe = 0;
	animation_channel stretch_ch;
	stretch_ch.id = 2; stretch_ch.vector = 0; stretch_ch.ntto = 1; stretch_ch.frame_keys = 2; stretch_ch.keyframe = 1;
	bank.channels = { cap_ch, stretch_ch };
	bank.frame_keys = { 0, 0, 1, 2 };

	animation_keyframe k_cap;
	k_cap.frame = 0; k_cap.flags = 0xF7; k_cap.position_vector = 1; k_cap.scale_vector = 2;
	animation_keyframe k_short;
	k_short.frame = 0; k_short.flags = 0x33; k_short.position_vector = 3; k_short.scale_vector = 4;
	animation_keyframe k_tall;
	k_tall.frame = 1; k_tall.flags = 0xB7; k_tall.position_vector = 3; k_tall.scale_vector = 5;
	bank.keyframes = { k_cap, k_short, k_tall };

	actor_set::entry actor;
	actor.animation = 0;
	const game::attached_part_fix table[] = { { "Learn_30", 0, 2, 0, 5.0f, 0.05f } };

	// Compressed frame: Z scale raised from 0.6 to (-3.0 + 0.05 - (-7.0)) / 5.0 = 0.81; X/Y kept.
	const auto compressed = game::improved_channel_scales("learn_30", actor, bank, 0.0, {}, table);
	REQUIRE(compressed.contains(2));
	CHECK(compressed.at(2)[0] == doctest::Approx(1.1f));
	CHECK(compressed.at(2)[1] == doctest::Approx(1.1f));
	CHECK(compressed.at(2)[2] == doctest::Approx(0.81f));

	// Already tall enough: untouched.
	CHECK(game::improved_channel_scales("Learn_30", actor, bank, 1.0, {}, table).empty());
	// Other level: untouched.
	CHECK(game::improved_channel_scales("Learn_10", actor, bank, 0.0, {}, table).empty());
	// Existing script scale override: preserved.
	const channel_positions scripted = { { 2, { 2.0f, 2.0f, 0.5f } } };
	const auto kept = game::improved_channel_scales("Learn_30", actor, bank, 0.0, scripted, table);
	CHECK(kept.at(2)[2] == doctest::Approx(0.5f));
}

TEST_CASE("Learn_30 bellows: pleats stay attached to top plate with visual improvements on")
{
	const auto dir = real_game_dir();
	if(!dir)
		return;
	const auto data = game_data::locate(*dir);
	REQUIRE(data);
	const level_files files = load_level_files(*data, "Learn_30");
	const level_header header = read_level_header(files);
	const scene tree(files.memory, header);
	const animation_bank bank = read_animation_bank(files);
	const actor_set actors = read_actors(files.memory, tree, bank);

	// Nodes 39 (big right bellow) and 83 (smaller left bellow) both play animation 361.
	auto find_node = [&](std::size_t node) -> const actor_set::entry* {
		for(const auto& a : actors.actors)
			if(a.node == node) return &a;
		return nullptr;
	};
	const auto* right_bellow = find_node(39);
	const auto* left_bellow = find_node(83);
	REQUIRE(right_bellow != nullptr);
	REQUIRE(left_bellow != nullptr);
	REQUIRE(right_bellow->animation == std::optional<std::uint16_t>(361));
	REQUIRE(left_bellow->animation == std::optional<std::uint16_t>(361));
	REQUIRE(right_bellow->meshes.size() > 2);
	REQUIRE(right_bellow->meshes[1].has_value());
	REQUIRE(right_bellow->meshes[2].has_value());

	const geometric_object& pleats = actors.meshes[*right_bellow->meshes[1]];
	const geometric_object& plate = actors.meshes[*right_bellow->meshes[2]];
	REQUIRE(pleats.vertices.size() == 20);
	REQUIRE(plate.vertices.size() == 8);

	// Top plate underside's highest corner (v5, ~-0.054) and top surface (+0.630) in local Z.
	float plate_underside_max = -std::numeric_limits<float>::infinity();
	float plate_top_min = std::numeric_limits<float>::infinity();
	for(const vec3& v : plate.vertices)
	{
		if(v[2] < 0.0f) plate_underside_max = std::max(plate_underside_max, v[2]);
		else plate_top_min = std::min(plate_top_min, v[2]);
	}
	// Pleats' top rim is its highest ring (4 vertices around z ~ 5.065..5.138).
	float pleats_rim_min = std::numeric_limits<float>::infinity();
	float pleats_rim_max = -std::numeric_limits<float>::infinity();
	for(const vec3& v : pleats.vertices)
		if(v[2] > 4.5f)
		{
			pleats_rim_min = std::min(pleats_rim_min, v[2]);
			pleats_rim_max = std::max(pleats_rim_max, v[2]);
		}
	REQUIRE(pleats_rim_min > 5.0f);

	auto det3 = [](const affine& m) {
		return m.m[0][0] * (m.m[1][1] * m.m[2][2] - m.m[1][2] * m.m[2][1])
			 - m.m[0][1] * (m.m[1][0] * m.m[2][2] - m.m[1][2] * m.m[2][0])
			 + m.m[0][2] * (m.m[1][0] * m.m[2][1] - m.m[1][1] * m.m[2][0]);
	};

	// Without visual improvements: positive determinant at every frame, and the original gap
	// appears at frame 0 (top rim below plate underside).
	{
		actor_set::entry local_bellow = *right_bellow;
		local_bellow.world = affine{};
		const auto unfixed = pose_channels(local_bellow, bank, 0.0);
		REQUIRE(unfixed.size() == 2);
		const auto cap = std::ranges::find(unfixed, std::int16_t(0), [](const posed_channel& p) { return p.sample.id; });
		const auto str = std::ranges::find(unfixed, std::int16_t(2), [](const posed_channel& p) { return p.sample.id; });
		REQUIRE(cap != unfixed.end());
		REQUIRE(str != unfixed.end());
		const float rim_z = str->world.apply({ 0, 0, pleats_rim_min })[2];
		const float underside_z = cap->world.apply({ 0, 0, plate_underside_max })[2];
		CHECK(rim_z < underside_z);
	}

	// With visual improvements on: across all 64 integer and half-frame poses of animation 361
	// (and animation 360), every top-rim vertex stays tucked above the plate's highest underside
	// corner and below its top surface, and both parts keep strictly positive determinants.
	for(const std::uint16_t anim : { std::uint16_t(360), std::uint16_t(361) })
	{
		const std::uint16_t frame_count = bank.animations[anim].frames;
		for(const actor_set::entry* src : { right_bellow, left_bellow })
		{
			actor_set::entry actor = *src;
			actor.animation = anim;
			actor.world = affine{}; // inspect in actor-local Z (world is pure rot / uniform scale)
			for(int half = 0; half < frame_count * 2; half++)
			{
				const double f = half * 0.5;
				const auto scales = game::improved_channel_scales("Learn_30", actor, bank, f);
				const auto channels = pose_channels(actor, bank, f, {}, scales);
				REQUIRE(channels.size() == 2);
				const auto cap = std::ranges::find(channels, std::int16_t(0), [](const posed_channel& p) { return p.sample.id; });
				const auto str = std::ranges::find(channels, std::int16_t(2), [](const posed_channel& p) { return p.sample.id; });
				REQUIRE(cap != channels.end());
				REQUIRE(str != channels.end());
				CHECK(det3(cap->world) > 0.0f);
				CHECK(det3(str->world) > 0.0f);

				const float rim_low = str->world.apply({ 0, 0, pleats_rim_min })[2];
				const float rim_high = str->world.apply({ 0, 0, pleats_rim_max })[2];
				const float underside = cap->world.apply({ 0, 0, plate_underside_max })[2];
				const float top = cap->world.apply({ 0, 0, plate_top_min })[2];
				CHECK(rim_low >= underside);
				CHECK(rim_high < top);
			}
		}
	}
}

TEST_CASE("Jail_20's Globox stays undrawn until he is thrown into the cell, but Rayman is drawn")
{
	const auto waiting = game::channels_outside_picture("jail_20", 7, 310, 0);
	CHECK(std::ranges::count(waiting, std::int16_t(6)) == 1);
	CHECK(std::ranges::count(waiting, std::int16_t(43)) == 1); // his shadow
	for(std::int16_t rayman = 23; rayman <= 31; rayman++)
		CHECK(std::ranges::count(waiting, rayman) == 0);
	CHECK(std::ranges::count(waiting, std::int16_t(42)) == 0);
	CHECK_FALSE(game::channels_outside_picture("Jail_20", 7, 310, 61).empty());
	CHECK(game::channels_outside_picture("Jail_20", 7, 310, 62).empty());
	CHECK(game::channels_outside_picture("Jail_20", 7, 308, 0).empty()); // his other animations
	CHECK(game::channels_outside_picture("Jail_20", 8, 310, 0).empty());
	CHECK(game::channels_outside_picture("Jail_10", 7, 310, 0).empty());
}

TEST_CASE("marsh backdrop layers multiply back into the picture and leave no copy of the leaves behind them")
{
	// Light 1, a pale far trunk 0.7 (x 20..23) and a dark branch 0.05 across everything (y 14..17).
	marsh::plane picture{ 48, 32, {} };
	for(int y = 0; y < 32; y++)
		for(int x = 0; x < 48; x++)
			picture.at.push_back(y >= 14 && y < 18 ? 0.05f : x >= 20 && x < 24 ? 0.7f : 1.0f);
	const auto texels = marsh::layers(picture);
	REQUIRE(texels.size() == 48u * 32u * 4u);
	auto part = [&](int x, int y, int c) { return texels[(std::size_t(y) * 48 + std::size_t(x)) * 4 + std::size_t(c)] / 255.0f; };
	float worst = 0;
	for(int y = 0; y < 32; y++)
		for(int x = 0; x < 48; x++)
			worst = std::max(worst, std::abs(part(x, y, 0) * part(x, y, 1) * part(x, y, 2) - picture(x, y)));
	CHECK(worst < 0.01f);
	CHECK(part(5, 16, 0) < 0.06f);                          // the branch is in the leaves
	CHECK(part(5, 16, 1) > 0.9f);                           // and gone from the trees
	CHECK(part(5, 16, 2) > 0.95f);                          // and from the glow
	CHECK(part(21, 5, 0) > 0.99f);                          // the trunk is not in the leaves
	CHECK(part(21, 5, 1) == doctest::Approx(0.7f).epsilon(0.02)); // but in the trees
	CHECK(part(21, 5, 2) > 0.95f);                          // and not in the glow
}

TEST_CASE("marsh backdrop panels that don't belong together meet without a line")
{
	marsh::plane picture{ 4, 64, {} };
	for(int y = 0; y < 64; y++) picture.at.insert(picture.at.end(), 4, y < 32 ? 0.2f : 1.0f);
	marsh::join(picture, 32);
	CHECK(picture(1, 31) == doctest::Approx(picture(1, 32)));
	CHECK(picture(1, 10) == doctest::Approx(0.2f)); // away from the join nothing changes
	CHECK(picture(1, 50) == doctest::Approx(1.0f));
}

TEST_CASE("marsh backdrops shift with a camera moving sideways, not with one heading for them")
{
	using marsh::point;
	std::vector<point> path;
	for(int i = -10; i <= 10; i++) path.push_back({ float(i * 30), 0, 0 });
	const point centre{ 0, 120, 0 }, right{ 1, 0, 0 };
	const float usual = marsh::usual_side(path, centre, right);
	CHECK(std::abs(usual) < 0.001f); // the path passes it evenly
	const auto shift = [&](const point& eye) { return marsh::side_shift(centre, right, usual, eye); };
	CHECK(std::abs(shift({ 0, 0, 0 })) < 0.05f);
	CHECK(shift({ 40, 0, 0 }) > 5.0f); // the same way as the camera
	CHECK(shift({ -40, 0, 0 }) == doctest::Approx(-shift({ 40, 0, 0 })));
	CHECK(shift({ 80, -40, 0 }) == doctest::Approx(shift({ 60, 0, 0 }))); // straight for it: it stays put
	for(int x = -400; x <= 400; x += 20) CHECK(std::abs(shift({ float(x), 0, 0 })) <= 25.0f);
	for(const char* level : { "Ski_10", "Ski_60" }) CHECK(marsh::camera_path(level).size() > 10);
	CHECK(marsh::camera_path("Chase_22").empty()); // the Bayou's cards have a place each instead
	REQUIRE(marsh::bayou_viewpoint("Chase_22", 138));
	CHECK(marsh::bayou_viewpoint("Chase_10", 138) == nullptr);
	CHECK(marsh::bayou_viewpoint("Ski_10", 152) == nullptr);
	{
		// A picture 40 wide, 80 ahead of its usual place: in place and whole from there, then along with
		// a camera that steps aside, the glow further than the leaves, and never out of its frame.
		const point c{ 0, 80, 0 }, r{ 1, 0, 0 }, home{ 0, 0, 0 };
		const float at_home = marsh::seen(c, r, home).side;
		CHECK(marsh::bayou_shift(c, r, at_home, 40, home) == doctest::Approx(0));
		CHECK(marsh::bayou_slide(c, r, at_home, 0.25f, home) == doctest::Approx(0));
		const point aside{ 10, 0, 0 };
		const float shift = marsh::bayou_shift(c, r, at_home, 40, aside);
		CHECK(shift > marsh::side_shift(c, r, at_home, aside)); // more than in the Ski levels
		CHECK(shift > 3); CHECK(shift < 10);
		CHECK(marsh::bayou_slide(c, r, at_home, 0.25f, aside) < 0); // samples further left: the glow goes right
		for(float x : { -300.0f, 300.0f })
			CHECK(std::abs(marsh::bayou_shift(c, r, at_home, 40, { x, 60, 0 })) < 13.3f);
	}
}
