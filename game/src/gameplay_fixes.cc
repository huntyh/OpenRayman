// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#include <openrayman/game/gameplay_fixes.h>
#include <openrayman/game/animation_player.h>
#include <openrayman/brain.h>
#include <openrayman/input.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <set>
#include <optional>
#include <random>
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
			float rest_depth; // how much deeper than the level's own spot it waits: wholly in the ground
			float wake_depth; // and from where it rises at its own speed: its head just under the floor
		};

		constexpr rising_chicken_spec ski_10_rising_chickens[] = {
			{ 33, { 57.54f, 108.87f, -7.63f }, 4.5f, 2.6f, 1.1f }, // floor at start: -5.56 -> -3.06
			{ 34, { 81.96f, 108.56f,  0.52f }, 2.0f, 5.5f, 4.0f }, // floor at start: -0.02 -> +2.48
		};

		// They wait in the ground (user, 2026-12-25). The game hides them until the camera is 26 units
		// away, where they fade in and start; drawn from afar (Visual improvements, card 245) they stood
		// there switched off, 33 half out of the floor and 34 on it. So they wait `rest_depth` deeper,
		// out of sight and out of the shots' way, and a shot that reaches one all the same is forgotten:
		// it used to wait in the collision event and kill the chicken the moment it woke. Awake, one
		// comes up quickly to `wake_depth` and from there at its own speed, and the distance pause no
		// longer applies: backing off while it rose made it vanish.
		constexpr float chicken_hurry = 0.15f; // extra units per tick below wake_depth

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
			std::uint32_t resting_behaviour = 0;
			std::uint32_t launch_behaviour = 0;
			std::uint32_t chase_behaviour = 0;
			std::uint32_t resting_state = 0; // the stiff pose the level saved it in (the family's state 11)
			std::uint32_t rising_state = 0; // the family's state 3, what Chase_10's chickens rise in
			std::uint32_t attack_state = 0; // the family's state 1, what they attack in (through state 2)
			float start_z = 0;
			float fallback_rise = 0;
			float wake_z = 0;
		};

		float distance_sq(const affine& placed, const std::array<float, 3>& expected)
		{
			const float dx = placed.m[0][3] - expected[0];
			const float dy = placed.m[1][3] - expected[1];
			const float dz = placed.m[2][3] - expected[2];
			return dx * dx + dy * dy + dz * dz;
		}

		constexpr std::uint32_t behaviour_stride = 0x0C;
		constexpr std::uint32_t script_node_stride = 8;

		// An actor's normal intelligence and its AI model's behaviours and macros, 0 where a pointer
		// is missing.
		struct mind_view
		{
			std::uint32_t normal = 0, behaviours = 0, macros = 0;
			std::uint8_t behaviour_count = 0, macro_count = 0;
		};

		mind_view read_mind(const live_memory& m, std::uint32_t actor)
		{
			auto word = [&](std::uint32_t at) { return at && m.contains(at, 4) ? m.u32(at) : 0u; };
			mind_view out;
			const std::uint32_t mind = actor ? word(word(actor + 0x0C)) : 0;
			const std::uint32_t model = word(mind);
			if(!model || !m.contains(mind, 8) || !m.contains(model, 0x10))
				return out;
			out.normal = m.u32(mind + 4);
			auto list = [&](std::uint32_t at, std::uint32_t& array, std::uint8_t& count) {
				if(!at || !m.contains(at, 5)) return;
				array = m.u32(at);
				count = m.u8(at + 4);
			};
			list(m.u32(model), out.behaviours, out.behaviour_count);
			list(m.u32(model + 0x0C), out.macros, out.macro_count);
			return out;
		}

		// The address of the first node of `type` whose word `matches`, in a script (its first word
		// points to the nodes); 0 when there is none.
		template <typename Matches>
		std::uint32_t find_script_node(const live_memory& m, std::uint32_t script, node_type type, Matches matches)
		{
			if(!script || !m.contains(script, 4))
				return 0;
			std::uint32_t at = m.u32(script);
			for(int i = 0; i < 2000 && m.contains(at, script_node_stride); ++i, at += script_node_stride)
			{
				const std::uint8_t found = m.u8(at + 7);
				if(found == std::uint8_t(node_type::end))
					return 0;
				if(found == std::uint8_t(type) && matches(m.u32(at)))
					return at;
			}
			return 0;
		}

		// The bonus race (Bonux; user, 2026-12-24). Node 5 leads it: behaviour 1 shows the title,
		// 2 the three pages of instructions, 3 is the race, 4 offers another try, 10 waits for the
		// start of another try. Node 8 is the running Globox.
		constexpr std::size_t bonus_leader_node = 5, bonus_runner_node = 8;
		constexpr std::uint8_t bonus_leader_behaviours = 14, bonus_runner_behaviours = 7;
		constexpr std::uint32_t bonus_page_variable = 10;
		constexpr std::int32_t bonus_last_page = 2;
		constexpr std::uint32_t bonus_page_done = 1u << 27; // custom bit 28: the page has faded out

		// Runner macro 0 answers an alternate Left/Right press with speed += (20 - speed) x 0.022, up
		// to 11, and loses 0.003 a millisecond. The rival runs at 9, so keeping up took over 12
		// presses a second. Three times as much per press makes that about 4.
		constexpr float bonus_press_gain = 0.022f, bonus_easier_press_gain = 0.066f;

		void ease_bonus_presses(interpreter& vm, std::uint32_t runner)
		{
			live_memory& m = vm.memory();
			const mind_view mind = read_mind(m, vm.actor_of(runner));
			if(mind.behaviour_count != bonus_runner_behaviours || !mind.macro_count || !mind.macros || !m.contains(mind.macros, 8))
				return;
			const std::uint32_t gain = find_script_node(m, m.u32(mind.macros), node_type::real,
				[](std::uint32_t word) { return std::bit_cast<float>(word) == bonus_press_gain; });
			if(gain)
				m.write<float>(gain, bonus_easier_press_gain);
		}

		void fix_bonus_buttons(interpreter& vm, std::uint32_t leader)
		{
			const live_memory& m = vm.memory();
			const mind_view mind = read_mind(m, vm.actor_of(leader));
			if(mind.behaviour_count != bonus_leader_behaviours || !mind.normal || !mind.behaviours
				|| !m.contains(mind.behaviours, bonus_leader_behaviours * behaviour_stride))
				return;
			// Its instructions are dialogue pages, but turned by action 27, which has the pad's A as jump.
			vm.pages_take_jump = false;
			// The title tests action 11 (Space, the pad's B) first; the actions lie in one array.
			const std::uint32_t title_rules = m.u32(mind.behaviours + 1 * behaviour_stride);
			const std::uint32_t tested = find_script_node(m, title_rules, node_type::input, [](std::uint32_t) { return true; });
			if(!tested)
				return;
			const std::uint32_t first_action = m.u32(tested) - 11 * input_action_size;
			auto action = [first_action](std::uint32_t index) { return first_action + index * input_action_size; };
			if(!m.contains(action(0), 28 * input_action_size))
				return;

			vm.on_input_condition = [previous = std::move(vm.on_input_condition), &vm, leader, mind, action, title_left = std::optional<std::uint32_t>{}]
				(std::uint32_t self, unsigned condition, std::uint32_t asked) mutable -> std::optional<bool>
			{
				auto otherwise = [&]() -> std::optional<bool> {
					return previous ? previous(self, condition, asked) : std::nullopt;
				};
				if(self != leader || !vm.memory().contains(mind.normal + 8, 4))
					return otherwise();
				live_memory& mem = vm.memory();
				auto held = [&](std::uint32_t index) { return mem.read<std::int32_t>(action(index) + 0x0C); };
				// 27: Enter, Left, Right and the pad's A and B; 11: Space and the pad's B.
				const bool any_pressed = held(27) == 1 || held(11) == 1;
				const std::uint32_t current = mem.u32(mind.normal + 8);
				auto in = [&](std::uint32_t behaviour) { return current == mind.behaviours + behaviour * behaviour_stride; };
				if(in(1) && condition == 45 && asked == action(11))
				{
					if(any_pressed) title_left = vm.clock();
					return any_pressed;
				}
				if(in(2) && condition == 44 && asked == action(27))
				{
					// The game starts the race on a button that is merely held, so the press that left
					// the title skipped the instructions too. A new press turns the page; on the last
					// one it starts the race.
					// Behaviour 2 already runs in the tick that left the title: that press is spent.
					if(!any_pressed || title_left == vm.clock())
						return false;
					if(vm.get_variable(self, bonus_page_variable).as_int() >= bonus_last_page)
						return true;
					const std::uint32_t actor = vm.actor_of(self);
					if(const std::uint32_t standard = actor ? mem.u32(actor + 4) : 0)
						mem.write<std::uint32_t>(standard + 0x24, mem.u32(standard + 0x24) | bonus_page_done);
					return false;
				}
				// "Press Enter to restart the race" shows as A on a pad, but only B (in actions 9 and
				// 11) did it. Action 10 has the pad's A.
				if(in(4) && condition == 45 && asked == action(9))
					return held(9) == 1 || held(10) == 1;
				if(in(10) && condition == 44 && asked == action(11))
					return held(11) > 0 || held(27) > 0;
				return otherwise();
			};

			// Another try restarts the level with Globox alive, and only a restart after a death empties
			// the text slots (0x4032A0 -> 0x45FFA0 -> 0x465A20): the pause menu's "Try again" and "The
			// Hall of Doors" (0, 1) and the last race's time (24..26) stayed on screen. Behaviour 0
			// runs once as the level starts.
			vm.on_think = [previous = std::move(vm.on_think), &vm, leader, mind](std::uint32_t self) {
				if(previous)
					previous(self);
				const live_memory& mem = vm.memory();
				if(self == leader && mem.contains(mind.normal + 8, 4) && mem.u32(mind.normal + 8) == mind.behaviours)
					for(const std::size_t slot : { 0, 1, 24, 25, 26 })
						vm.screen_text().remove(slot);
			};
		}
	}

	namespace
	{
		// Ski_10's six small fishes (nodes 12 to 17) jump in one looping animation (297, 37 frames at
		// 30/s); their script turns them once and stops, so nothing splashes. With Visual improvements each
		// makes a small splash where its body crosses the surface, up and down (user, 2026-12-24).
		// Also ours: every jump came out and landed at the same spot, all six in step. Now, between
		// two jumps, under water, each moves a little around its own spot, turns, and waits up to
		// two seconds. It keeps clear of the lily pads and Rayman's cage.
		void add_fish_splashes(interpreter& vm, const scene& tree)
		{
			constexpr std::size_t first_fish = 12, last_fish = 17;
			constexpr std::uint16_t jump_animation = 297;
			// The drawn water under all six. Its collision is an ordinary floor, not flagged as water,
			// so water_at doesn't know it.
			constexpr float pond = -28.867f;
			const live_memory& m = vm.memory();
			auto word = [&m](std::uint32_t at) { return at && m.contains(at, 4) ? m.u32(at) : 0u; };
			auto jumps = [&](std::uint32_t so) {
				const std::uint32_t data = word(vm.actor_of(so)), state = data ? word(data + 4) : 0;
				const std::uint32_t animation = state ? word(state + 4) : 0;
				return animation && m.contains(animation + 0x18, 2) && m.read<std::uint16_t>(animation + 0x18) == jump_animation;
			};
			// How far each may stray, by the room around it (dock poles, nets).
			constexpr std::array<float, 6> roams{ 1.5f, 1.3f, 0.8f, 0.8f, 1.3f, 1.3f };
			constexpr int settled = 4; // its script turns it at random in its first tick
			struct fish
			{
				std::array<float, 3> at{};
				std::uint32_t clock = 0;
				int seen = 0; // ticks since the level (re)started, up to settled
				affine home;
				float roam = 0;
				bool moved = false;
				std::uint16_t frame = 0;
				std::uint32_t wait = 0; // ms left under water before the next jump
			};
			std::map<std::uint32_t, fish> fishes;
			for(std::size_t node = first_fish; node <= last_fish && node < tree.nodes().size(); ++node)
				if(const std::uint32_t so = tree.node(node).at.address(); jumps(so))
					if(const auto placed = global_placement(m, so))
					{
						fishes[so].home = *placed;
						fishes[so].roam = roams[node - first_fish];
					}
			if(fishes.empty())
				return;
			// A new place under water for the next jump. Of up to 40 tries the first with a clear path
			// in the air is taken, else the clearest.
			auto somewhere_near = [random = std::minstd_rand(297)](const fish& f) mutable {
				struct circle { float x, y, radius; };
				constexpr std::array<circle, 4> obstacles{ { { -27.57f, 16.74f, 4.7f }, { -15.88f, 2.45f, 5.07f }, // lily pads
					{ 8.71f, -32.06f, 3.27f }, // Rayman's cage
					{ -36.13f, 5.26f, 0.5f } } }; // the slanting post by node 14
				// The body above the water, from where it comes out to where it falls in (animation 297).
				constexpr std::array<std::array<float, 2>, 4> path{ { { 1.02f, 0.28f }, { 0.89f, 0.28f }, { 0.62f, 0.30f }, { 0.31f, 0.21f } } };
				constexpr float body = 0.4f;
				std::uniform_real_distribution<float> unit(0.0f, 1.0f);
				affine best = f.home;
				float best_room = -1e9f;
				for(int attempt = 0; attempt < 40 && best_room < body; ++attempt)
				{
					const float turn = unit(random) * 6.2831853f, way = unit(random) * 6.2831853f;
					const float distance = f.roam * std::sqrt(unit(random));
					const float c = std::cos(turn), s = std::sin(turn);
					affine at = f.home;
					for(int column = 0; column < 3; ++column)
					{
						at.m[0][column] = c * f.home.m[0][column] - s * f.home.m[1][column];
						at.m[1][column] = s * f.home.m[0][column] + c * f.home.m[1][column];
					}
					at.m[0][3] += distance * std::cos(way);
					at.m[1][3] += distance * std::sin(way);
					float room = 1e9f;
					for(const auto& p : path)
						for(const circle& o : obstacles)
							room = std::min(room, std::hypot(at.m[0][0] * p[0] + at.m[0][1] * p[1] + at.m[0][3] - o.x,
								at.m[1][0] * p[0] + at.m[1][1] * p[1] + at.m[1][3] - o.y) - o.radius);
					if(room > best_room)
					{
						best_room = room;
						best = at;
					}
				}
				return std::pair{ best, std::uint32_t(unit(random) * 2000) };
			};
			vm.on_animated = [previous = std::move(vm.on_animated), &vm, fishes = std::move(fishes), somewhere_near](std::uint32_t self) mutable {
				if(previous)
					previous(self);
				const auto found = fishes.find(self);
				if(found == fishes.end())
					return;
				live_memory& memory = vm.memory();
				const std::uint32_t data = memory.u32(vm.actor_of(self));
				if(!data)
					return;
				{
					fish& f = found->second;
					const std::uint16_t frame = memory.read<std::uint16_t>(data + data_3d::frame);
					// The loop has started over: deep under water, nobody sees it move. At the level's
					// start it may be anywhere in its loop, and goes to the beginning.
					if(f.clock && vm.clock() < f.clock)
						f.seen = 0;
					if(f.seen < settled)
						++f.seen;
					const bool first = f.seen == settled - 1;
					if(first || (frame <= 2 && f.seen == settled && frame < f.frame))
					{
						f.wait = 0;
						if(vm.particles().richer_water)
						{
							const auto [place, wait] = somewhere_near(f);
							set_global_placement(memory, self, place);
							f.wait = std::max(wait, 1u);
							f.moved = true;
						}
						else if(f.moved)
						{
							set_global_placement(memory, self, f.home);
							f.moved = false;
						}
					}
					if(f.wait)
					{
						f.wait -= std::min(f.wait, vm.frame_ms());
						memory.write<std::uint32_t>(data + data_3d::elapsed, 0);
						memory.write<std::uint16_t>(data + data_3d::frame, 0);
					}
					f.frame = memory.read<std::uint16_t>(data + data_3d::frame);
				}
				if(!vm.particles().richer_water)
					return;
				const auto parts = vm.posed_channels(self);
				if(parts.empty())
					return;
				fish& f = found->second;
				const affine& body = parts.front().world;
				const std::array<float, 3> now{ body.m[0][3], body.m[1][3], body.m[2][3] };
				const std::array<float, 3> before = f.at;
				const std::uint32_t clock = vm.clock();
				// Only between two ticks in a row: not after a restart or a pause.
				const bool follows = f.clock && clock >= f.clock && clock - f.clock <= 100;
				f.at = now;
				f.clock = clock;
				// Nor before it has its own spot: the level may start in the middle of a jump, which a fish
				// ended with a splash on a lily pad or at the cage.
				if(!follows || f.seen < settled)
					return;
				if((before[2] < pond) == (now[2] < pond))
					return;
				vm.particles().small_splash({ now[0], now[1], pond + 0.02f }, clock / 1000.0);
			};
		}
	}

	namespace
	{
		// Falling off Ssssam (Ski_10, Ski_60). While he is towed the player is the rider actor, and
		// Rayman himself waits as a passenger: behaviour 10, his variable 9 at 100. The rider's
		// behaviour 10 gives him back (procedures 83 and 67: behaviour 9, variable 8 = 2, "fall"). But
		// reflexes run before behaviours, so for one more tick the passenger's reflex answers, and a
		// hit in that tick (a piranha biting twice) sends him back to being a passenger, of a tow
		// that is over: he hung there for good (user, 2026-12-25). Ours: he falls after all.
		void add_tow_fall(interpreter& vm)
		{
			constexpr std::uint32_t behaviour_size = 0x0C, fall = 9, passenger = 10;
			constexpr std::uint32_t kind_variable = 8, stance_variable = 9;
			constexpr int falling = 2, towed = 100; // Ssssam puts 9 in the kind when a ride begins
			const std::uint32_t rayman = vm.main_actor();
			vm.on_think = [previous = std::move(vm.on_think), &vm, rayman](std::uint32_t self) {
				if(previous)
					previous(self);
				if(self != rayman || vm.main_actor() != rayman)
					return;
				const live_memory& m = vm.memory();
				auto word = [&m](std::uint32_t at) { return at && m.contains(at, 4) ? m.u32(at) : 0u; };
				const std::uint32_t actor = vm.actor_of(rayman), brain = actor ? word(actor + 0x0C) : 0;
				const std::uint32_t mind = word(brain), model = word(mind), normal = mind ? word(mind + 4) : 0;
				const std::uint32_t behaviours = word(model), array = word(behaviours);
				if(!normal || !array || !m.contains(behaviours + 4, 1) || m.u8(behaviours + 4) <= passenger)
					return;
				if(word(normal + 8) == array + passenger * behaviour_size &&
					vm.get_variable(rayman, stance_variable).as_int() == towed && vm.get_variable(rayman, kind_variable).as_int() == falling)
					vm.change_behaviour(normal, array + fall * behaviour_size, true);
			};
		}

		// The Hall of Doors' little scenes (the bombs, the walking shell...). Each has a plate at its door
		// (one shared script), whose first act is to switch its scene off; it switches it on while the
		// player stands there. But the scenes are saved switched on, and one in another sector than its
		// plate can wake without it: on loading a save at Rodeo_10's door a bomb flew off that nobody had
		// started (user, 2026-12-25). Ours: a scene whose plate hasn't run, or sleeps, is off.
		void hold_hall_scenes(interpreter& vm, const scene& tree)
		{
			constexpr std::size_t plate_node = 44; // any of them, for their script
			const live_memory& m = vm.memory();
			auto word = [&m](std::uint32_t at) { return at && m.contains(at, 4) ? m.u32(at) : 0u; };
			auto mind_of = [&vm, word](std::uint32_t so) {
				const std::uint32_t actor = vm.actor_of(so), brain = actor ? word(actor + 0x0C) : 0;
				return word(brain);
			};
			if(tree.nodes().size() <= plate_node)
				return;
			const std::uint32_t script = word(mind_of(tree.node(plate_node).at.address()));
			std::map<std::uint32_t, std::uint32_t> plates; // scene -> its plate
			if(script)
				for(const scene_node& n : tree.nodes())
					if(const std::uint32_t so = n.at.address(); n.type == super_object_type::actor && word(mind_of(so)) == script)
						if(const std::uint32_t shown = vm.super_object_of(vm.get_variable(so, 0).words[0]))
							plates[shown] = so;
			// As procedure 85 does.
			auto switch_off = [&vm](std::uint32_t so) {
				live_memory& memory = vm.memory();
				const std::uint32_t actor = vm.actor_of(so), standard = actor && memory.contains(actor + 4, 4) ? memory.u32(actor + 4) : 0;
				if(!standard || !(memory.u8(standard + 0x29) & 0x2))
					return;
				memory.write<std::uint8_t>(standard + 0x29, memory.u8(standard + 0x29) & ~0x7);
				rearm_animation_events(memory, actor);
			};
			// Before the first tick, whose animations would already start the propellers' sound.
			for(const auto& [shown, plate] : plates)
				switch_off(shown);
			vm.on_think = [previous = std::move(vm.on_think), &vm, plates = std::move(plates), mind_of, switch_off](std::uint32_t self) {
				if(previous)
					previous(self);
				const auto found = plates.find(self);
				if(found == plates.end())
					return;
				const live_memory& memory = vm.memory();
				auto read = [&memory](std::uint32_t at) { return at && memory.contains(at, 4) ? memory.u32(at) : 0u; };
				const std::uint32_t mind = mind_of(found->second), normal = mind ? read(mind + 4) : 0;
				const bool started = normal && read(normal + 8) != read(read(read(mind)));
				if(!started || !vm.active(found->second))
					switch_off(self);
			};
		}

		// The Hall's walking shell (node 37, Rodeo_10's door) runs past the camera and is switched off
		// within 4 units of its goal: out of sight at 4:3, but in plain view on a wide screen. Ours, with
		// Visual improvements: it blows up there, as shells do, with the Hall bombs' own explosion (the
		// user's idea, 2026-12-25).
		void add_shell_blast(interpreter& vm, const scene& tree)
		{
			constexpr std::size_t shell_node = 37, bomb_node = 42;
			constexpr std::uint32_t goal_variable = 2, blast_sound = 0x00500000;
			constexpr std::uint8_t material_type = 32;
			constexpr float goal_reach = 4.0f, middle = 0.9f; // the shell stands on its position
			// The bomb's five effects (procedure 503): kind and size; their materials are in its script.
			static constexpr std::array<std::pair<int, float>, 5> effects{ { { 45, 1.0f }, { 45, 1.0f }, { 46, 0.3f }, { 49, 2.0f }, { 47, 5.0f } } };
			if(tree.nodes().size() <= bomb_node)
				return;
			const live_memory& m = vm.memory();
			auto word = [&m](std::uint32_t at) { return at && m.contains(at, 4) ? m.u32(at) : 0u; };
			const std::uint32_t shell = tree.node(shell_node).at.address(), bomb = tree.node(bomb_node).at.address();
			auto behaviours_of = [&](std::uint32_t so) {
				const std::uint32_t actor = vm.actor_of(so);
				return actor ? word(word(word(word(word(actor + 0x0C))))) : 0u;
			};
			// The bomb's behaviour 1, second rule: nodes of 8 bytes, the last one at indent 0.
			const std::uint32_t second = behaviours_of(bomb) ? word(word(behaviours_of(bomb) + 0x0C) + 4) : 0;
			std::vector<std::uint32_t> materials;
			for(std::uint32_t at = second; at && m.contains(at, 8) && m.u8(at + 6) != 0; at += 8)
				if(m.u8(at + 7) == material_type)
					materials.push_back(m.u32(at));
			const std::uint32_t running = behaviours_of(shell);
			if(materials.size() != effects.size() || !running)
				return;
			vm.on_think = [previous = std::move(vm.on_think), &vm, shell, running, materials = std::move(materials), ran = false](std::uint32_t self) mutable {
				if(previous)
					previous(self);
				if(self != shell || !vm.visual_improvements || !vm.active(shell))
					return;
				live_memory& memory = vm.memory();
				auto read = [&memory](std::uint32_t at) { return at && memory.contains(at, 4) ? memory.u32(at) : 0u; };
				const std::uint32_t actor = vm.actor_of(shell), normal = read(read(read(actor + 0x0C)) + 4), standard = read(actor + 4);
				const std::uint32_t goal = vm.get_variable(shell, goal_variable).words[0];
				const auto placed = global_placement(memory, shell);
				if(!standard || !normal || read(normal + 8) != running || !placed || !goal || !memory.contains(goal, 0x14))
					return;
				const vec3 at{ placed->m[0][3], placed->m[1][3], placed->m[2][3] };
				if(std::hypot(memory.f32(goal) - at[0], memory.f32(goal + 4) - at[1], memory.f32(goal + 8) - at[2]) >= goal_reach)
				{
					ran = true;
					return;
				}
				// On the next visit it is switched on at its goal, before its script takes it back to the start.
				if(!std::exchange(ran, false))
					return;
				for(std::size_t i = 0; i < effects.size(); ++i)
					vm.particles().start(effects[i].first, { at[0], at[1], at[2] + middle }, { 0, 0, 0 }, materials[i], effects[i].second, vm.clock() / 1000.0, shell);
				vm.play_sound(blast_sound, shell, 115, -1);
				// Its own script would do this up to 16 ticks later.
				memory.write<std::uint8_t>(standard + 0x29, memory.u8(standard + 0x29) & ~0x7);
				rearm_animation_events(memory, actor);
			};
		}

		// Ly_10's finish. Its director (node 42, behaviour 3) switches on the "well done" page (its
		// variable 1) only if Ly, who runs the course with him, has arrived. If she hasn't, it fetches
		// her but forgets the page, and waits for the page's end for good in behaviour 6. Ours: the
		// page comes either way (user, 2026-12-25, put next to the finish without her).
		void add_finish_page(interpreter& vm, const scene& tree)
		{
			constexpr std::size_t director_node = 42;
			constexpr std::uint32_t behaviour_size = 0x0C, waiting = 6, page_variable = 1;
			if(tree.nodes().size() <= director_node)
				return;
			const std::uint32_t director = tree.node(director_node).at.address();
			vm.on_think = [previous = std::move(vm.on_think), &vm, director](std::uint32_t self) {
				if(previous)
					previous(self);
				if(self != director)
					return;
				live_memory& m = vm.memory();
				auto word = [&m](std::uint32_t at) { return at && m.contains(at, 4) ? m.u32(at) : 0u; };
				const std::uint32_t actor = vm.actor_of(director), brain = actor ? word(actor + 0x0C) : 0;
				const std::uint32_t mind = word(brain), normal = mind ? word(mind + 4) : 0;
				const std::uint32_t array = word(word(word(mind)));
				if(!normal || !array || word(normal + 8) != array + waiting * behaviour_size)
					return;
				const std::uint32_t page = vm.super_object_of(vm.get_variable(director, page_variable).words[0]);
				const std::uint32_t standard = page ? word(vm.actor_of(page) + 4) : 0;
				if(!standard || vm.active(page) || vm.removed(page))
					return;
				// As procedure 84 does.
				m.write<std::uint8_t>(standard + 0x29, m.u8(standard + 0x29) | 0x6);
				vm.restore(page);
				if(std::ranges::find(vm.run_order, page) == vm.run_order.end())
					vm.run_order.push_back(page);
			};
		}

		// Ski_10's swinging axe (node 29) has no script: it is scenery, and the water-ski rider (node
		// 24) goes straight through it. Ours: the blade knocks him back. It reports a wall contact just
		// before he thinks, so his own script answers as it does to a bump into a wall (macro 2: thrown
		// back with a hop, then skiing on). No damage, no restart (user, 2026-12-24).
		void add_axe_hit(interpreter& vm, const scene& tree)
		{
			constexpr std::size_t rider_node = 24, axe_node = 29;
			constexpr std::uint16_t swing_animation = 344;
			constexpr std::int16_t axe_part = 8; // hangs from its hinge along its own -Z, swings about its Y
			// The blade: the lower half of a disc, flat across Y (measured on its mesh).
			constexpr float blade_centre = -11.1f, blade_radius = 4.8f;
			constexpr float reach = 0.35f, half_thickness = 0.7f; // with the rider's body
			constexpr std::uint32_t pause = 2000; // ms before it can hit again
			constexpr std::uint32_t wall_slot = 8 + 2 * 0x28, wall_bit = 0x4;
			if(tree.nodes().size() <= axe_node)
				return;
			const std::uint32_t rider = tree.node(rider_node).at.address(), axe = tree.node(axe_node).at.address();
			vm.on_think = [previous = std::move(vm.on_think), &vm, rider, axe, last_hit = std::optional<std::uint32_t>(),
				before = std::optional<std::array<float, 2>>()](std::uint32_t self) mutable {
				if(previous)
					previous(self);
				if(self != rider || vm.main_actor() != rider || !vm.active(axe) || vm.removed(axe))
					return;
				live_memory& m = vm.memory();
				auto word = [&m](std::uint32_t at) { return at && m.contains(at, 4) ? m.u32(at) : 0u; };
				const std::uint32_t data = word(vm.actor_of(axe)), state = data ? word(data + 4) : 0;
				const std::uint32_t animation = state ? word(state + 4) : 0;
				if(!animation || !m.contains(animation + 0x18, 2) || m.read<std::uint16_t>(animation + 0x18) != swing_animation)
					return;
				const auto part = vm.posed_part(axe, axe_part);
				const auto placed = global_placement(m, rider);
				if(!part || !placed)
					return;
				const auto to_blade = part->world.inverse();
				if(!to_blade)
					return;
				// Which way the blade goes, from the tick before: it throws him that way.
				const auto low = part->world.apply({ 0, 0, blade_centre - blade_radius });
				const std::array<float, 2> now{ low[0], low[1] }, was = before.value_or(now);
				before = now;
				const std::uint32_t clock = vm.clock();
				if(last_hit && clock >= *last_hit && clock - *last_hit < pause)
					return;
				bool touched = false;
				for(const float height : { 0.2f, 1.0f, 1.8f })
				{
					const auto p = to_blade->apply({ placed->m[0][3], placed->m[1][3], placed->m[2][3] + height });
					touched |= std::abs(p[1]) < half_thickness && p[2] < blade_centre + reach &&
						std::hypot(p[0], p[2] - blade_centre) < blade_radius + reach;
				}
				if(!touched)
					return;
				const std::uint32_t dynamics = word(vm.actor_of(rider) + 8), base = word(dynamics);
				const std::uint32_t report = base ? word(base + 0x150) : 0;
				if(!report || !m.contains(report + wall_slot, 0x28))
					return;
				last_hit = clock;
				std::array<float, 2> away{ now[0] - was[0], now[1] - was[1] };
				float length = std::hypot(away[0], away[1]);
				if(length < 1e-4f)
				{
					away = { part->world.m[0][0], part->world.m[1][0] };
					length = std::max(std::hypot(away[0], away[1]), 1e-4f);
				}
				m.write<std::uint32_t>(report + 4, m.u32(report + 4) | wall_bit);
				m.write<float>(report + wall_slot + 4, away[0] / length);
				m.write<float>(report + wall_slot + 8, away[1] / length);
				m.write<float>(report + wall_slot + 0xC, 0.0f);
				m.write<float>(report + wall_slot + 0x10, placed->m[0][3]);
				m.write<float>(report + wall_slot + 0x14, placed->m[1][3]);
				m.write<float>(report + wall_slot + 0x18, placed->m[2][3] + 1.0f);
				// No material: a wall of kind 0x800 would make him crash for good.
				m.write<std::uint32_t>(report + wall_slot + 0x20, 0);
			};
		}
	}

	// The walking shell (Rodeo_10, Rodeo_40, Rodeo_60, Ile_10) runs on after Rayman jumps off, and takes
	// him again when he is within 1 unit of it 0.5 s after the jump. He keeps its speed, so with a held
	// button he comes down on it. Ours: the half second starts when he lands (user, 2026-12-26).
	static void let_rayman_off_the_shell(interpreter& vm, const scene& tree)
	{
		constexpr std::uint32_t timer_variable = 23, behaviour_size = 0x0C;
		constexpr std::uint32_t running_alone = 6; // the shell's behaviour after the jump
		static constexpr std::array<std::uint32_t, 5> airborne{ 2, 3, 4, 9, 26 }; // Rayman's: falls, jumps, the hover
		constexpr std::uint32_t take_off = 10; // ticks he may need to get into one of them
		const live_memory& m = vm.memory();
		auto word = [&m](std::uint32_t at) { return at && m.contains(at, 4) ? m.u32(at) : 0u; };
		auto mind_of = [&vm, word](std::uint32_t so) {
			const std::uint32_t actor = vm.actor_of(so);
			return word(actor ? word(actor + 0x0C) : 0);
		};
		auto behaviour = [word, mind_of](std::uint32_t so) {
			const std::uint32_t mind = mind_of(so), normal = mind ? word(mind + 4) : 0, first = word(word(word(mind)));
			return normal && first ? (word(normal + 8) - first) / behaviour_size : ~0u;
		};
		// By its script: 21 behaviours, 3 reflexes, 46 variables.
		auto count = [&m](std::uint32_t list, std::uint32_t at) { return list && m.contains(list, at + 1) ? m.u8(list + at) : 0; };
		struct ride { bool on = false; std::optional<std::uint32_t> left; };
		std::map<std::uint32_t, ride> shells;
		for(const scene_node& n : tree.nodes())
			if(n.type == super_object_type::actor)
				if(const std::uint32_t model = word(mind_of(n.at.address())); model && count(word(model), 4) == 21 &&
					count(word(model + 4), 4) == 3 && count(word(model + 8), 0x0C) == 46)
					shells[n.at.address()];
		if(shells.empty())
			return;
		vm.on_think = [previous = std::move(vm.on_think), &vm, shells = std::move(shells), behaviour, rayman = vm.main_actor()](std::uint32_t self) mutable {
			if(previous)
				previous(self);
			const auto found = shells.find(self);
			if(found == shells.end())
				return;
			ride& r = found->second;
			if(vm.main_actor() == self)
			{
				r = { true, std::nullopt };
				return;
			}
			if(r.on)
				r = { false, vm.frame_number() };
			if(!r.left)
				return;
			const std::uint32_t doing = behaviour(rayman), since = vm.frame_number() - *r.left; // wraps after a restart: over
			if(behaviour(self) != running_alone || (since > take_off && std::ranges::find(airborne, doing) == airborne.end()))
				r.left.reset();
			else
				vm.set_variable(self, timer_variable, value::integer(std::int32_t(vm.clock())));
		};
	}

	// The hills' cages (Rodeo_10, Rodeo_40, Rodeo_60) release Lums that circle where the cage hung until
	// Rayman is within the cage's own range (variable 6: 10 to 35), and a shot breaks a cage from farther:
	// they stayed out of reach (user, 2026-12-26). Ours: a cage he breaks sends them to him from anywhere
	// he can hit it. The first behaviour, which puts back Lums left from an earlier visit, keeps the range.
	static void widen_cage_range(interpreter& vm, const scene& tree)
	{
		constexpr std::uint32_t range_variable = 6;
		constexpr float range = 100.0f;
		const live_memory& m = vm.memory();
		auto word = [&m](std::uint32_t at) { return at && m.contains(at, 4) ? m.u32(at) : 0u; };
		auto mind_of = [&vm, word](std::uint32_t so) {
			const std::uint32_t actor = vm.actor_of(so);
			return word(actor ? word(actor + 0x0C) : 0);
		};
		// By its script: 8 behaviours, no reflexes, 9 variables.
		auto count = [&m](std::uint32_t list, std::uint32_t at) { return list && m.contains(list, at + 1) ? m.u8(list + at) : 0; };
		std::set<std::uint32_t> cages;
		for(const scene_node& n : tree.nodes())
			if(n.type == super_object_type::actor)
				if(const std::uint32_t model = word(mind_of(n.at.address())); model && count(word(model), 4) == 8 &&
					count(word(model + 4), 4) == 0 && count(word(model + 8), 0x0C) == 9)
					cages.insert(n.at.address());
		if(cages.empty())
			return;
		vm.on_think = [previous = std::move(vm.on_think), &vm, cages = std::move(cages), word, mind_of](std::uint32_t self) {
			if(previous)
				previous(self);
			if(!cages.contains(self))
				return;
			const std::uint32_t mind = mind_of(self), normal = mind ? word(mind + 4) : 0;
			if(normal && word(normal + 8) != word(word(word(mind))))
				vm.set_variable(self, range_variable, value::real(range));
		};
	}

	// Rodeo_40's way out to Clark (node 94, asking for rodeo_40$02) runs the script every level exit has:
	// a stand-in of Rayman walks on, then the next level's load clears the stage. This one stays in the
	// level, so nothing cleared it: the stand-in ran on the spot for Clark's whole talk, its footsteps to be
	// heard, and the exit took the scene's bars away, which brought the health gauge back (user,
	// 2026-12-26). Ours: past the jump the stand-in and the exit go, as with a load, and the bars stay.
	static void clear_exit_after_jump(interpreter& vm, const scene& tree)
	{
		constexpr std::size_t exit_node = 94, bars_node = 19;
		constexpr std::uint32_t target_variable = 5, stand_in_variable = 12, bars_in = 58, bars_out = 59;
		constexpr std::int32_t second_entrance = 62;
		if(tree.nodes().size() <= exit_node)
			return;
		const std::uint32_t exit = tree.node(exit_node).at.address(), bars = tree.node(bars_node).at.address();
		vm.on_same_level_entrance = [&vm, exit, bars] {
			if(!vm.visual_improvements || vm.get_variable(exit, target_variable).as_int() != second_entrance)
				return;
			const std::uint32_t stand_in = vm.get_variable(exit, stand_in_variable).words[0];
			if(vm.super_object_of(stand_in))
				vm.remove_script_actor(exit, stand_in);
			vm.set_variable(bars, bars_out, value::integer(0));
			vm.set_variable(bars, bars_in, value::integer(1));
			// Its script ends here, before its last rule asks for the bars to go.
			vm.remove_script_actor(exit, vm.actor_of(exit));
		};
	}

	// The drilling pirate (one script in Bast_20, Learn_31, Learn_40, Plum_00, Water_10, Whale_00 and
	// GLob_20). Coming up out of the ground (behaviour 4) he starts a puff of dust, procedure 503 kind 5,
	// before the animation; going down (behaviour 2) he only plays his. Ours: the same puff where his body
	// dives into the ground (user, 2026-12-27).
	static void add_drill_dust(interpreter& vm, const scene& tree)
	{
		constexpr std::uint32_t behaviour_size = 0x0C, node_size = 8;
		constexpr std::uint8_t behaviour_count = 17, down_behaviour = 2, up_behaviour = 4;
		constexpr std::uint32_t change_state = 1, effect_procedure = 503, puff = 5;
		// His body is back at its standing height, on the way down, at frame 49 of the 57.
		constexpr std::uint16_t dive_frames = 57, ground_frame = 49;
		constexpr std::int16_t body_part = 4; // the channel the others hang from
		const live_memory& m = vm.memory();
		auto word = [&m](std::uint32_t at) { return at && m.contains(at, 4) ? m.u32(at) : 0u; };
		// Every node of a behaviour's rules, in order (a script ends with a node at indent 0).
		auto nodes_of = [&](std::uint32_t behaviour) {
			std::vector<std::pair<std::uint8_t, std::uint32_t>> nodes; // type, parameter
			const std::uint32_t rules = word(behaviour);
			const unsigned count = rules ? m.u8(behaviour + 8) : 0;
			for(unsigned rule = 0; rule < count; ++rule)
				for(std::uint32_t at = word(rules + rule * 4); at && m.contains(at, node_size) && m.u8(at + 6) != 0; at += node_size)
					nodes.emplace_back(m.u8(at + 7), m.u32(at));
			return nodes;
		};
		// The states a script changes to and waits for (meta-action 1).
		auto awaited_states = [&](const auto& nodes) {
			std::vector<std::uint32_t> states;
			for(std::size_t i = 0; i + 1 < nodes.size(); ++i)
				if(nodes[i] == std::pair{ std::uint8_t(node_type::meta_action), change_state } && nodes[i + 1].first == std::uint8_t(node_type::state))
					states.push_back(nodes[i + 1].second);
			return states;
		};
		struct driller { std::uint32_t down = 0, material = 0; bool puffed = false; };
		std::map<std::uint32_t, driller> drillers;
		for(const scene_node& n : tree.nodes())
		{
			if(n.type != super_object_type::actor)
				continue;
			const std::uint32_t so = n.at.address();
			const mind_view mind = read_mind(m, vm.actor_of(so));
			if(!mind.behaviours || mind.behaviour_count != behaviour_count)
				continue;
			const auto down_nodes = nodes_of(mind.behaviours + down_behaviour * behaviour_size);
			const auto up_nodes = nodes_of(mind.behaviours + up_behaviour * behaviour_size);
			const auto up = awaited_states(up_nodes);
			if(up.size() != 1)
				continue;
			driller found;
			for(std::size_t i = 0; i + 1 < up_nodes.size() && !found.material; ++i)
				if(up_nodes[i] == std::pair{ std::uint8_t(node_type::procedure), effect_procedure } && up_nodes[i + 1].second == puff)
					for(std::size_t k = i + 2; k < up_nodes.size() && !found.material; ++k)
						if(up_nodes[k].first == std::uint8_t(node_type::game_material))
							found.material = up_nodes[k].second;
			for(const std::uint32_t state : awaited_states(down_nodes))
				if(const std::uint32_t reference = word(state + 4); state != up[0] && reference && m.contains(reference, 2) && m.read<std::uint16_t>(reference) == dive_frames)
					found.down = state;
			if(found.material && found.down)
				drillers[so] = found;
		}
		if(drillers.empty())
			return;
		vm.on_think = [previous = std::move(vm.on_think), &vm, drillers = std::move(drillers)](std::uint32_t self) mutable {
			if(previous)
				previous(self);
			const auto found = drillers.find(self);
			if(found == drillers.end())
				return;
			const live_memory& memory = vm.memory();
			const std::uint32_t actor = vm.actor_of(self), data = actor ? memory.u32(actor) : 0;
			if(!data || !memory.contains(data, 0x76))
				return;
			driller& d = found->second;
			if(memory.u32(data + 4) != d.down || memory.read<std::uint16_t>(data + 0x74) < ground_frame)
			{
				d.puffed = false;
				return;
			}
			if(std::exchange(d.puffed, true) || !vm.visual_improvements)
				return;
			// The dive carries his body 3.3 units to one side of his position, always the same one from
			// where he faces, so the puff goes where the body is, on the floor there.
			const auto placed = global_placement(memory, self);
			const auto body = vm.posed_part(self, body_part);
			if(!placed || !body)
				return;
			const float x = body->world.m[0][3], y = body->world.m[1][3], z = placed->m[2][3];
			const auto floor = vm.world().floor_at(x, y, z + 2, z - 2);
			vm.particles().start(puff, { x, y, floor ? floor->height : z }, { 0, 0, 0 }, d.material, 0, vm.clock() / 1000.0, self);
		};
	}

	void install_gameplay_fixes(interpreter& vm, const scene& tree, std::string_view level)
	{
		let_rayman_off_the_shell(vm, tree);
		add_drill_dust(vm, tree);
		if(same_level(level, "Rodeo_40"))
			clear_exit_after_jump(vm, tree);
		if(same_level(level, "Rodeo_10") || same_level(level, "Rodeo_40") || same_level(level, "Rodeo_60"))
			widen_cage_range(vm, tree);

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

		if(same_level(level, "Bonux") && tree.nodes().size() > bonus_runner_node)
		{
			ease_bonus_presses(vm, tree.node(bonus_runner_node).at.address());
			fix_bonus_buttons(vm, tree.node(bonus_leader_node).at.address());
			return;
		}

		if(same_level(level, "Mapmonde"))
		{
			hold_hall_scenes(vm, tree);
			add_shell_blast(vm, tree);
		}
		if(same_level(level, "Ly_10"))
			add_finish_page(vm, tree);
		if(same_level(level, "Ski_10") || same_level(level, "Ski_60"))
			add_tow_fall(vm);
		if(!same_level(level, "Ski_10"))
			return;
		add_fish_splashes(vm, tree);
		add_axe_hit(vm, tree);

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
				behaviour_array,
				behaviour_array + 1 * behaviour_size,
				behaviour_array + 2 * behaviour_size,
				resting_state,
				rising_state,
				attack_state,
				placed->m[2][3],
				spec.fallback_rise,
				placed->m[2][3] - spec.wake_depth,
			});
			affine buried = *placed;
			buried.m[2][3] -= spec.rest_depth;
			set_global_placement(vm.memory(), so, buried);
		}

		if(targets.empty())
			return;

		// Runs even while the chicken is paused, so also right after a restart put it back.
		vm.before_think = [prev = std::move(vm.before_think), &vm, targets](std::uint32_t self) {
			for(const rising_chicken_target& c : targets)
			{
				if(c.super_object != self)
					continue;
				live_memory& mem = vm.memory();
				if(!mem.contains(c.normal + 0x08, 4) || mem.u32(c.normal + 0x08) != c.resting_behaviour)
				{
					vm.keep_far_pause.erase(self);
					break;
				}
				vm.keep_far_pause.insert(self);
				if(has_collision_event(mem, vm, self))
					mem.write<std::uint8_t>(mem.u32(vm.actor_of(self) + actor_collision_offset) + collision_event_priority_offset, 0);
				break;
			}
			return prev && prev(self);
		};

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
				auto placed = global_placement(mem, self);
				if(!placed)
					return;
				if(placed->m[2][3] < c.wake_z)
				{
					placed->m[2][3] = std::min(placed->m[2][3] + chicken_hurry, c.wake_z);
					set_global_placement(vm.memory(), self, *placed);
					return;
				}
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
