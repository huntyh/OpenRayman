// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#include <openrayman/game/gameplay_fixes.h>
#include <openrayman/game/animation_player.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace openrayman::game
{
	namespace
	{
		bool same_level(std::string_view a, std::string_view b)
		{
			return std::ranges::equal(a, b, [](unsigned char x, unsigned char y) {
				return std::tolower(x) == std::tolower(y);
			});
		}

		// Ski_10's two side-tunnel zombie chickens (card #235, nodes 33 and 34):
		// All five zombie chickens (nodes 25, 26, 27, 33, 34) share one AI model (3 behaviours,
		// 0 reflexes, 2 variables). Node 26 starts with var0 = 1 and enters behaviour 2 (chase).
		// Nodes 25 and 27 (river) and 33 and 34 (side tunnel) start with var0 = 0 and enter
		// behaviour 1 after imposing local velocity var1. Unlike the river pair, nodes 33 and 34
		// have upward var1 (1.4 and 2.0 u/s) to emerge from the ground, but behaviour 1 never
		// transitions to behaviour 2 (var0 is only a random cluck-sound timer and var1 is unused
		// after launch), so in the original game they drift upward until their camera far limit
		// pauses them.
		//
		// Once a side-tunnel chicken has risen clear of the ground underneath it by
		// `ground_clearance` units (2.5 above the static floor, well inside the ~6-7 unit tunnel
		// arch), switch its normal intelligence to behaviour 2 via the interpreter's normal
		// behaviour transition so it homes in on Rayman like node 26. Behaviour 0 puts node 26 into
		// its flying state first (procedure_72 state 1, animation 323, a loop) before it enters the
		// chase, and behaviour 2 never sets a state itself, so the switch does the same: without it the
		// chicken chased in its rising state 11 (animation 332) and looked stiff (user, 2026-12-20).
		//
		// Behaviour 2 has no condition_66() hit rule (only behaviour 1 has rule 0d/01 +0x9C90,
		// which switches to death state 9 -> 10, spawns the kind-1 effect and sets custom bits
		// 0x38000 while clearing 0x2000). While a side-tunnel chicken is chasing in behaviour 2,
		// a pending collision event (+0x14 -> +0x65 != 0) switches it back to behaviour 1 right
		// before normal rules run so the original hit rule runs unchanged. River node 26 stays
		// untouched: it lives in the waterski section where Rayman rides behind Ssssam and has
		// no shooting action.
		struct rising_chicken_spec
		{
			std::size_t node;
			std::array<float, 3> start;
			float fallback_rise; // matches floor + 2.5 when vm.world() has no collision loaded
		};

		constexpr rising_chicken_spec ski_10_rising_chickens[] = {
			{ 33, { 57.54f, 108.87f, -7.63f }, 4.5f }, // floor at start: -5.56 -> -3.06
			{ 34, { 81.96f, 108.56f,  0.52f }, 2.0f }, // floor at start: -0.02 -> +2.48
		};

		constexpr float chicken_start_tolerance = 1.0f;
		constexpr float chicken_ground_clearance = 2.5f;
		constexpr float chicken_floor_search = 8.0f;
		constexpr std::uint32_t actor_collision_offset = 0x14;
		constexpr std::uint32_t collision_event_priority_offset = 0x65;

		bool has_collision_event(const live_memory& m, const interpreter& vm, std::uint32_t so)
		{
			const std::uint32_t actor = vm.actor_of(so);
			if(!actor || !m.contains(actor + actor_collision_offset, 4))
				return false;
			const std::uint32_t collision = m.u32(actor + actor_collision_offset);
			return collision && m.contains(collision + collision_event_priority_offset, 1)
				&& m.u8(collision + collision_event_priority_offset) != 0;
		}

		constexpr std::uint32_t animation_frozen = 0x2000; // custom bit 14, standard game +0x24

		struct rising_chicken_target
		{
			std::uint32_t super_object = 0;
			std::uint32_t normal = 0;
			std::uint32_t launch_behaviour = 0;
			std::uint32_t chase_behaviour = 0;
			std::uint32_t resting_state = 0; // the stiff pose the level saved it in (the family's state 11)
			std::uint32_t rising_state = 0; // the family's state 3, what Chase_10's chickens rise in
			std::uint32_t attack_state = 0; // the family's state 1, what they attack in (through state 2)
			float start_z = 0;
			float fallback_rise = 0;
		};

		float distance_sq(const affine& placed, const std::array<float, 3>& expected)
		{
			const float dx = placed.m[0][3] - expected[0];
			const float dy = placed.m[1][3] - expected[1];
			const float dz = placed.m[2][3] - expected[2];
			return dx * dx + dy * dy + dz * dz;
		}
	}

	void install_gameplay_fixes(interpreter& vm, const scene& tree, std::string_view level)
	{
		// The far actors that keep the game's distance pause when Visual improvements lifts it
		// (interpreter::keep_far_pause): they wake as the player arrives and attack. The piranhas that
		// jump along a path (one script in all three levels) switch that pause themselves, off for a
		// jump and on again after landing (procedure 175, bits 0x4C0000), so it is their trigger: awake
		// from afar, Ski_60's first had jumped 65 units down the river when Rayman got there (user,
		// 2026-12-23). Ski_10 also has five zombie chickens (25-27 on the river, 33-34 in the side
		// tunnel; one AI model).
		struct paused_actors { std::string_view level; std::initializer_list<std::size_t> nodes; };
		for(const paused_actors& kept : { paused_actors{ "Ski_10", { 19, 25, 26, 27, 28, 33, 34 } },
			paused_actors{ "Ski_60", { 30, 40 } }, paused_actors{ "Earth_10", { 60 } } })
			if(same_level(level, kept.level))
				for(const std::size_t node : kept.nodes)
					if(node < tree.nodes().size())
						vm.keep_far_pause.insert(tree.node(node).at.address());

		if(!same_level(level, "Ski_10"))
			return;

		const live_memory& m = vm.memory();
		std::vector<rising_chicken_target> targets;
		std::uint32_t shared_model = 0;

		for(const rising_chicken_spec& spec : ski_10_rising_chickens)
		{
			if(spec.node >= tree.nodes().size())
				continue;
			const std::uint32_t so = tree.node(spec.node).at.address();
			const auto placed = global_placement(m, so);
			if(!placed || distance_sq(*placed, spec.start) > chicken_start_tolerance * chicken_start_tolerance)
				continue;

			const std::uint32_t actor = vm.actor_of(so);
			const std::uint32_t brain = actor && m.contains(actor + 0x0C, 4) ? m.u32(actor + 0x0C) : 0;
			const std::uint32_t mind = brain && m.contains(brain, 4) ? m.u32(brain) : 0;
			if(!mind || !m.contains(mind, 8))
				continue;
			const std::uint32_t model = m.u32(mind);
			const std::uint32_t normal = m.u32(mind + 4);
			if(!model || !normal || !m.contains(model, 0x0C) || !m.contains(normal + 0x08, 4))
				continue;
			if(shared_model && model != shared_model)
				continue;

			const std::uint32_t behaviours = m.u32(model);
			if(!behaviours || !m.contains(behaviours, 5) || m.u8(behaviours + 4) != 3)
				continue;
			const std::uint32_t behaviour_array = m.u32(behaviours);
			constexpr std::uint32_t behaviour_size = 0x0C;
			if(!behaviour_array || !m.contains(behaviour_array, 3 * behaviour_size))
				continue;

			const std::uint32_t reflexes = m.u32(model + 4);
			if(reflexes && (!m.contains(reflexes, 5) || m.u8(reflexes + 4) != 0))
				continue;

			const std::uint32_t var_decl = m.u32(model + 8);
			if(!var_decl || !m.contains(var_decl, 0x0D) || m.u8(var_decl + 0x0C) != 2)
				continue;

			try
			{
				const value var0 = vm.get_variable(so, 0);
				const value var1 = vm.get_variable(so, 1);
				if(var0.type != value_type::integer || var0.as_int() != 0)
					continue;
				if(var1.type != value_type::vector || var1.component(2) <= 1.0f)
					continue;
			}
			catch(const std::exception&)
			{
				continue;
			}

			// The family's states 1 and 3: 3D data (actor +0) +0x14 family, family +0x10 first state,
			// +0 next.
			const std::uint32_t data = m.contains(actor, 4) ? m.u32(actor) : 0;
			const std::uint32_t family = data && m.contains(data + 0x14, 4) ? m.u32(data + 0x14) : 0;
			const std::uint32_t first_state = family && m.contains(family + 0x10, 4) ? m.u32(family + 0x10) : 0;
			auto next_state = [&](std::uint32_t state) { return state && m.contains(state, 4) ? m.u32(state) : 0u; };
			const std::uint32_t attack_state = next_state(first_state);
			const std::uint32_t rising_state = next_state(next_state(attack_state));
			const std::uint32_t resting_state = data && m.contains(data + 4, 4) ? m.u32(data + 4) : 0;

			shared_model = model;
			targets.push_back({
				so,
				normal,
				behaviour_array + 1 * behaviour_size,
				behaviour_array + 2 * behaviour_size,
				resting_state,
				rising_state,
				attack_state,
				placed->m[2][3],
				spec.fallback_rise,
			});
		}

		if(targets.empty())
			return;

		vm.on_think = [prev = std::move(vm.on_think), &vm, targets = std::move(targets)](std::uint32_t self) {
			if(prev)
				prev(self);
			for(const rising_chicken_target& c : targets)
			{
				if(c.super_object != self)
					continue;
				const live_memory& mem = vm.memory();
				if(!mem.contains(c.normal + 0x08, 4))
					return;
				const std::uint32_t current = mem.u32(c.normal + 0x08);
				if(current == c.chase_behaviour)
				{
					if(has_collision_event(mem, vm, self))
						vm.change_behaviour(c.normal, c.launch_behaviour, true);
					return;
				}
				if(current != c.launch_behaviour)
					return;
				if(has_collision_event(mem, vm, self))
					return;
				// Rear up from the start of the rise. Only the resting pose is replaced, so a chicken
				// that was shot keeps its death states.
				const std::uint32_t actor = vm.actor_of(self);
				const std::uint32_t data = actor && mem.contains(actor, 4) ? mem.u32(actor) : 0;
				if(data && c.rising_state && mem.contains(data + 4, 4) && mem.u32(data + 4) == c.resting_state)
				{
					// Behaviour 0 freezes the animation (custom bit 14, procedure 175) and only the hit
					// and death rules lift that, so any state would stay on its first frame.
					const std::uint32_t standard = mem.contains(actor + 4, 4) ? mem.u32(actor + 4) : 0;
					if(standard && mem.contains(standard + 0x24, 4))
						vm.memory().write<std::uint32_t>(standard + 0x24, mem.u32(standard + 0x24) & ~animation_frozen);
					change_state(vm.memory(), data, c.rising_state, false, vm.clock(), false, actor);
				}
				const auto placed = global_placement(mem, self);
				if(!placed)
					return;
				const float x = placed->m[0][3];
				const float y = placed->m[1][3];
				const float z = placed->m[2][3];
				float trigger_z = c.start_z + c.fallback_rise;
				if(!vm.world().empty())
				{
					if(const auto floor = vm.world().floor_at(x, y, z + chicken_floor_search, z - chicken_floor_search))
						trigger_z = floor->height + chicken_ground_clearance;
				}
				if(z >= trigger_z)
				{
					if(data && c.attack_state)
						change_state(vm.memory(), data, c.attack_state, false, vm.clock(), false, actor);
					vm.change_behaviour(c.normal, c.chase_behaviour, true);
				}
				return;
			}
		};
	}
}
