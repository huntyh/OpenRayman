#pragma once

#include <openrayman/game/interpreter.h>
#include <openrayman/game/live_memory.h>
#include <openrayman/scene.h>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace openrayman::game
{
	// The hand-over shortcut for levels that have not yet had their intro implemented. Learn_10:
	// he crash-lands in the woods, looks for Globox and lands here in
	// behaviour 1 (the real game, tools/r2live.py, 2026-10-31); on a revisit node 4 teleports him to
	// the same spot (waypoint 0d/01 +0x46C7C).
	//
	// The intro is directed by an actor of the level (Learn_10: node 38, one of six actors sharing a
	// "scripted walk" model, 0d/01 +0x11BEC). While the flag holder (its var2, here the director
	// itself) has custom bit 28 and Rayman isn't in the portal arrival (a revisit), the director
	// hides Rayman, switches his brain off (custom bits 14 and 17) and lets a stand-in (node 40)
	// walk the scene to a waypoint; when the scene ends it clears that bit and takes itself out of
	// the world. The shortcut does the same. (Before 7defa8b its var3, a type-9
	// variable, didn't read back as Rayman, so the scene never took hold of him.)
	struct first_visit_hand_over
	{
		const char* level;
		float x, y, z, front_x, front_y; // where Rayman stands and which way he looks
		std::size_t director;            // the node directing the intro
		std::size_t scene_flag_holder;   // the actor whose custom bit 28 says the scene runs
	};

	inline constexpr first_visit_hand_over first_visit_hand_overs[] = {
		{ "Learn_10", 30.292f, 295.230f, -7.295f, -0.883f, 0.469f, 38, 38 },
	};

	// The story bits a start stands in for (a new game logged with `r2live.py --story-only`,
	// 2026-11-01). A new game sets 1089 at the end of the pirate ship level and 1091 at Learn_10's
	// hand-over, at the spot above (node 4 runs an intro effect until it is set). Finishing Learn_10
	// (jumping into the exit gate) sets 1133. A revisit has every bit that playthrough set in
	// Learn_10 (840 and 841, 1092, 1175 to 1177, 1396 to 1400 on the way): without 1089 and 1091
	// its director keeps the intro's full-screen cover up, and without the others the tutorial
	// cage hangs over the open trapdoor again (user, 2026-11-02).
	inline constexpr std::uint32_t first_visit_story_bits[] = { 1089, 1091 };
	// Recorded at Learn_10's load, before the director sets 1091.
	inline constexpr std::uint32_t intro_story_bits[] = { 1027, 1028, 1059, 1060, 1089 };
	inline bool learn_10_opening(std::string_view level)
	{
		return std::ranges::equal(level, std::string_view("Learn_10"),
			[](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); });
	}
	inline bool story_has(std::span<const std::uint32_t> words, std::uint32_t bit)
	{
		return bit && (bit - 1) / 32 < words.size() && (words[(bit - 1) / 32] & (1u << ((bit - 1) % 32)));
	}

	inline void initialize_level_cage_counter(interpreter& vm, const level_header& header, std::string_view level)
	{
		// The Fairy Glade chapter: its five levels all count their cages into the same var 5
		// (Learn_30, Learn_31, Bast_20, Bast_22, Learn_60; Bast_20 showed 0/0, user 2026-11-28).
		auto is = [&](std::string_view name) {
			return std::ranges::equal(level, name, [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); });
		};
		if(!(is("Learn_30") || is("Learn_31") || is("Bast_20") || is("Bast_22") || is("Learn_60")) || header.fix_actors.size() < 3)
			return;
		const auto global = vm.super_object_of(header.fix_actors[2].address());
		if(!global) return;
		// Mapmonde portal node 8 supplies these transient values when entering the Fairy Glade.
		// The save registry keeps the story bits, so restore the count from them on level load.
		constexpr int first = 842, last = 848;
		const auto words = vm.story_words(std::span{&global, 1});
		int freed = 0;
		for(int bit = first; bit <= last; ++bit)
			freed += story_has(words, bit);
		vm.set_variable(global, 4, value::integer(last - first + 1));
		vm.set_variable(global, 5, value::integer(freed));
	}
	// The Hall of Doors (Mapmonde): each door (node 7's model, also 8..26 and the rest) counts its
	// level's Lums and cages into vars 12 and 13 once every door has reported in (Hall controller
	// node 5, var7 = 22), from the story bits var3..var4 and var5..var6 (function 249, inclusive;
	// 0 when the two ends are equal). The text actor (node 90) waits for the same moment, but it
	// wakes as a moving actor at the head of the run order, so on that tick it printed the entry
	// door's counters before the door filled them: 0/5 and 0/2 at the Woods of Light after a load
	// (user, 2026-11-28). The same counts are written here before the first tick; the door's own
	// rule then writes the same values again.
	inline void initialize_hall_door_counts(interpreter& vm, const level_header& header, const scene& tree, std::string_view level)
	{
		if(!std::ranges::equal(level, std::string_view("Mapmonde"),
			[](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); }) || tree.nodes().size() <= 7)
			return;
		const live_memory& m = vm.memory();
		auto model_of = [&](std::uint32_t self) -> std::uint32_t {
			const auto actor = vm.actor_of(self);
			const auto brain = actor && m.contains(actor + 0x0C, 4) ? m.u32(actor + 0x0C) : 0;
			const auto mind = brain && m.contains(brain, 4) ? m.u32(brain) : 0;
			return mind && m.contains(mind, 4) ? m.u32(mind) : 0;
		};
		const auto door_model = model_of(tree.node(7).at.address());
		if(!door_model || header.fix_actors.size() < 3) return;
		const auto global = vm.super_object_of(header.fix_actors[2].address());
		if(!global) return;
		const auto words = vm.story_words(std::span{&global, 1});
		// As the door's rule: 0 when the two ends are equal (condition 5 before function 249),
		// else function 249's count from `from` up to `to` (none when `from` is past `to`).
		auto count = [&](const value& from, const value& to) {
			const int a = from.as_int(), b = to.as_int();
			if(a == b) return 0;
			int n = 0;
			for(int bit = std::max(a, 1); bit <= b; ++bit)
				n += story_has(words, std::uint32_t(bit));
			return n;
		};
		for(auto self : vm.actors())
			if(model_of(self) == door_model)
			{
				vm.set_variable(self, 12, value::integer(count(vm.get_variable(self, 3), vm.get_variable(self, 4))));
				vm.set_variable(self, 13, value::integer(count(vm.get_variable(self, 5), vm.get_variable(self, 6))));
			}
	}

	inline constexpr std::uint32_t revisit_story_bits[] = {
		840, 841, 1089, 1091, 1092, 1133, 1175, 1176, 1177, 1396, 1397, 1398, 1399, 1400,
	};

	// The bits a start in this level stands in for. The pirate ship (Jail_10, Jail_20) comes before
	// any of them: a new game sets 1089 only when Jail_20's cell scene hands Rayman over (r2record,
	// 90.9 s), and the scene's director lets Enter skip it only once 1089 (or 1188) is set. With the
	// Learn_10 bits preset there, Enter skipped the scene and lost Rayman and Globox (user, 2026-11-07).
	// The pirate ship (Jail_10, Jail_20) has no revisit in the game: whatever the start, it starts as
	// a new game. A "revisit" start there preset 1089, so Enter skipped the pirate dragging Globox
	// off and the music sequence after it broke (user, 2026-11-08).
	inline bool only_new_game(std::string_view level)
	{
		auto is = [&](std::string_view name) {
			return std::ranges::equal(level, name, [](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); });
		};
		return is("Jail_10") || is("Jail_20");
	}

	inline bool start_as_new_game(std::string_view level, std::optional<std::string_view> mode = std::nullopt)
	{
		return only_new_game(level) || (mode ? *mode == "new" || *mode == "intro" : learn_10_opening(level));
	}

	inline std::span<const std::uint32_t> start_story_bits(std::string_view level, bool new_game)
	{
		auto is = [&](std::string_view name) {
			return std::ranges::equal(level, name, [](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); });
		};
		if(only_new_game(level))
			return {};
		return new_game ? std::span<const std::uint32_t>(first_visit_story_bits) : std::span<const std::uint32_t>(revisit_story_bits);
	}

	// Temporary completed-level snapshot until saves are read. These are scene node numbers, not
	// save-file IDs. It approximates the requested finished scene; the full save/load mechanism
	// for its other actors is not yet established. Lum bits 1396..1400 and cage bits 840/841
	// describe what was collected. In particular node 69
	// freezes node 70 before its Lum script can see bit 1399. Node 62 removes cage 53 in its
	// reflex after its bit 28 is set, but its completed-level startup removes the director first.
	// The kids' director (node 3) is not here: only node 4's rule (story bits 1133 and 1095) takes
	// it out, so with only Learn_10 cleared the kids' scene replays, as in the game (card 78).
	inline constexpr std::size_t learn_10_revisit_absent[] = {
		11, 12, 13, 36, 53, 56, 57, 58, 59, 60, 61, 70, 71,
	};

	inline void apply_revisit_state(interpreter& vm, const scene& tree, std::string_view level)
	{
		if(!std::ranges::equal(level, std::string_view("Learn_10"),
			[](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); }))
			return;
		for(std::size_t node : learn_10_revisit_absent)
			if(node < tree.nodes().size())
			{
				const auto so = tree.node(node).at.address();
				const auto actor = vm.actor_of(so);
				auto& memory = vm.memory();
				const auto standard = actor ? memory.u32(actor + 4) : 0;
				if(standard && memory.contains(standard, 0x2a))
				{
					// 0x406220 marks a removed placed actor with bit 0 and clears bit 2.
					// Type 5 is inactive too; other types retain bit 1.
					auto flags = std::uint8_t((memory.u8(standard + 0x29) | 1) & ~4);
					flags = std::uint8_t(memory.u32(standard + 0x14) == 5 ? flags & ~2 : flags | 2);
					memory.write<std::uint8_t>(standard + 0x29, flags);
				}
				vm.remove(so);
				// These host-side snapshot removals stand in for completed scripts/saves.
				// Low standard types may otherwise wake on fresh sector entry (0x40B4C0).
				if(standard && memory.read<std::int32_t>(standard + 0x14) < 2)
					memory.write<std::uint8_t>(standard + 0x29, memory.u8(standard + 0x29) & ~2);
			}
	}

	// Writes a super object's transform: position, then its X, Y and Z axes (twice: rotation and the
	// combined matrix).
	inline void write_transform(live_memory& m, std::uint32_t super_object, const float (&at)[3], const float (&axes)[9])
	{
		std::uint32_t t = m.u32(super_object + 0x24);
		for(std::uint32_t k = 0; k < 3; k++)
			m.write<float>(t + 4 + k * 4, at[k]);
		for(std::uint32_t k = 0; k < 9; k++)
		{
			m.write<float>(t + 0x10 + k * 4, axes[k]);
			m.write<float>(t + 0x34 + k * 4, axes[k]);
		}
		// An identity or position-only transform (1, 2) ignores its rows: make it a rotation.
		if(const auto type = m.u32(t); type == 1 || type == 2)
			m.write<std::uint32_t>(t, 3);
	}

	// Puts the main actor (`rayman`, a super object) where the level's intro leaves him, the game's
	// camera (`camera`, 0 for none) behind him as the intro ends, and ends the intro's director.
	// Returns false for levels without a known hand-over.
	inline bool apply_first_visit_hand_over(live_memory& m, interpreter& vm, const scene& tree, std::string_view level, std::uint32_t rayman, std::uint32_t camera = 0)
	{
		for(const first_visit_hand_over& h : first_visit_hand_overs)
		{
			if(!std::ranges::equal(level, std::string_view(h.level), [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); }))
				continue;
			// His -Y axis is his front.
			write_transform(m, rayman, { h.x, h.y, h.z }, { -h.front_y, h.front_x, 0, -h.front_x, -h.front_y, 0, 0, 0, 1 });
			// The camera 6 units behind him and 2.5 up, looking along his front (its -Y looks): its
			// scripts and mechanics take it from there.
			if(camera)
				write_transform(m, camera, { h.x - 6 * h.front_x, h.y - 6 * h.front_y, h.z + 2.5f },
					{ -h.front_y, h.front_x, 0, -h.front_x, -h.front_y, 0, 0, 0, 1 });
			// The scene is over: the director's own ending (its behaviour 1: custom bit 28 of the
			// flag holder cleared, then procedure 139 on itself).
			if(h.director < tree.nodes().size())
				vm.remove(tree.node(h.director).at.address());
			if(h.scene_flag_holder < tree.nodes().size() && tree.node(h.scene_flag_holder).data)
			{
				std::uint32_t actor = tree.node(h.scene_flag_holder).data->address();
				std::uint32_t standard = m.contains(actor + 4, 4) ? m.u32(actor + 4) : 0;
				if(standard && m.contains(standard + 0x24, 4))
					m.write<std::uint32_t>(standard + 0x24, m.u32(standard + 0x24) & ~(1u << 27));
			}
			return true;
		}
		return false;
	}
}
