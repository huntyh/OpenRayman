#include <openrayman/game/handlers.h>
#include <openrayman/game/animation_player.h>
#include <openrayman/game/dialog.h>
#include <openrayman/input.h>

#include <array>
#include <bit>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>

// The conditions, functions and procedures scripts call, each written from what its handler in
// Rayman2.exe does (the address is given with each). Names are ours. See docs/formats/scripts.md.

namespace openrayman::game
{
	namespace
	{
		namespace actor_field
		{
			constexpr std::uint32_t data_3d = 0x00, standard_game = 0x04, dynamics = 0x08, brain = 0x0C, collision = 0x14;
		}
		namespace standard_game_field
		{
			constexpr std::uint32_t hit_points = 0x21, max_hit_points = 0x22, top_hit_points = 0x23; // u8
			constexpr std::uint32_t custom_bits = 0x24; // u32
			constexpr std::uint32_t flags = 0x29;       // u8
		}
		namespace data_3d_field
		{
			constexpr std::uint32_t state = 0x08, family = 0x14; // the state being played
		}
		namespace mind_field
		{
			constexpr std::uint32_t model = 0x00, normal = 0x04, reflex = 0x08, running_normal = 0x10;
		}
		constexpr std::uint32_t intelligence_behaviour = 0x08;
		constexpr std::uint32_t super_object_transform = 0x24; // global: +4 position, +0x10.. axes
		constexpr std::uint32_t collision_event = 0x65;        // u8, in the actor's collision structure

		// A pointer field of a super object's actor, or 0 when there is no such actor (scripts may
		// name actors whose references aren't set while handlers are missing).
		std::uint32_t actor_part(interpreter& vm, std::uint32_t super_object, std::uint32_t field)
		{
			std::uint32_t actor = vm.actor_of(super_object);
			return actor && vm.memory().contains(actor + field, 4) ? vm.memory().u32(actor + field) : 0;
		}

		std::uint32_t mind_of(interpreter& vm, std::uint32_t super_object)
		{
			live_memory& m = vm.memory();
			std::uint32_t actor = vm.actor_of(super_object);
			std::uint32_t brain = actor ? m.u32(actor + actor_field::brain) : 0;
			return brain ? m.u32(brain) : 0;
		}

		// An argument meant as an actor: actors and super objects both name one.
		std::uint32_t actor_value(interpreter& vm, const value& v)
		{
			if(v.type == value_type::super_object)
				return vm.actor_of(v.word());
			return v.word();
		}

		// The super object a value names. Designer variables of the level's actors sometimes hold
		// the super object itself where a script would name the actor, so both are accepted.
		std::uint32_t super_object_value(interpreter& vm, const value& v)
		{
			if(v.type == value_type::super_object)
				return v.word();
			if(vm.actor_of(v.word()))
				return v.word();
			return vm.super_object_of(actor_value(vm, v));
		}

		std::uint32_t next_arg(call& c, value& v)
		{
			c.args = c.vm.eval(c.self, c.args, v);
			return c.args;
		}

		// Procedures 42..47 (0x468B90): a global fog override and one saved snapshot.
		std::uint32_t fog_override(call& c)
		{
			auto& fog = c.vm.fog_override();
			value v;
			switch(c.index)
			{
			case 42:
				next_arg(c, v);
				fog.enabled = v.is_real() ? v.as_int() != 0 : (v.word() & 0xff) != 0;
				break;
			case 43:
				next_arg(c, v);
				for(int i = 0; i < 4; ++i)
					fog.colour[i] = float(std::min(100u, (v.word() >> (i * 8)) & 0xff)) / 100.0f;
				break;
			case 44:
				next_arg(c, v); fog.near = v.as_float();
				next_arg(c, v); fog.far = v.as_float();
				next_arg(c, v); fog.infinite = v.as_float();
				break;
			case 45:
				next_arg(c, v); fog.near_blend = v.as_float();
				next_arg(c, v); fog.far_blend = v.as_float();
				break;
			case 46:
				if(c.vm.saved_fog_override())
				{
					fog = *c.vm.saved_fog_override();
					c.vm.saved_fog_override().reset();
				}
				break;
			case 47:
				if(!c.vm.saved_fog_override()) c.vm.saved_fog_override() = fog;
				break;
			}
			return c.args;
		}

		// 56 (0x472A00), 57 (0x472A80), 58 (0x472BA0): wave globals.
		std::uint32_t wave_settings(call& c)
		{
			value v; next_arg(c, v);
			if(c.index == 56 || c.index == 59)
			{
				c.vm.wave_speed[0] = std::int16_t(v.word());
				next_arg(c, v);
				c.vm.wave_speed[1] = std::int16_t(v.word());
				if(c.index == 59) { next_arg(c, v); c.vm.wave_speed[2] = std::int16_t(v.word()); }
				else c.vm.wave_speed[2] = 0;
			}
			else if(c.index == 57)
				for(int i = 0; i < 3; ++i) c.vm.wave_amplitude[i] = v.component(i) * 0.1f;
			else
			{
				auto n = std::uint8_t(v.word());
				if(n < 64) c.vm.wave_mode = n;
				else if(n == 64) c.vm.wave_flags &= ~1u;
				else if(n == 65) c.vm.wave_flags |= 1u;
				else if(n == 66) c.vm.wave_flags &= ~2u;
				else if(n == 67) c.vm.wave_flags |= 2u;
			}
			return c.args;
		}

		// 60/61 (0x472B00 cases 0x3c/0x3d): raw line-wave words.
		std::uint32_t line_wave(call& c)
		{
			auto& words = c.index == 60 ? c.vm.line_wave_scale : c.vm.line_wave_offset;
			value v; for(auto& word : words) { next_arg(c, v); word = v.word(); }
			return c.args;
		}

		// 407 (0x471780 case 0x197 -> 0x494C10): freeze animation.
		std::uint32_t freeze_animation(call& c)
		{
			auto data = actor_part(c.vm, c.vm.target(c.self, true), actor_field::data_3d);
			if(data) set_playback_rate(c.vm.memory(), data, 0);
			return c.args;
		}

		// 275/277 (0x47B170 cases 0x113/0x115): bitwise XOR and OR.
		std::uint32_t bitwise_puzzle(call& c, value& out)
		{
			value a, b; next_arg(c, a); next_arg(c, b);
			out = value::integer(std::int32_t(c.index == 275 ? a.word() ^ b.word() : a.word() | b.word()));
			return c.args;
		}

		// 273 (0x47AEB0): a copy-protection CD check run from a script, the runtime twin of the
		// startup probes (initialize_native_check, 0x467350). Arguments: a variable holding x86 code
		// (the script has just XOR-decoded it with function 275), a variable with its argument (a
		// path), and a flag; each variable may come as `actor.var` (an operator node). The exe calls
		// that code with a table of file functions (0x467130) and returns its integer; the script
		// then compares it with its var2 and, when they differ, sets the pirate flag (Bast_10 node
		// 82: `actor 8.var63 := 1`). All 8 uses (Bast_10, Cask_30, GLob_10/20/30, Helic_10,
		// Plum_20, Whale_00) have that layout. The GOG release's table answers as the CD would, so
		// the check passes there; we never run the embedded code and give the answer the script
		// expects, as for the startup probes (docs/formats/scripts.md).
		std::uint32_t cd_check(call& c, value& out)
		{
			c.args = c.vm.skip(c.args); // the code variable
			c.args = c.vm.skip(c.args); // the argument variable
			value flag; next_arg(c, flag);
			out = value::integer(c.vm.get_variable(c.self, 2).as_int());
			return c.args;
		}

		// 441/442 (0x4720E0 cases 0x1B9/0x1BA -> 0x423EB0/0x423F60).
		std::uint32_t wave_snapshot(call& c)
		{
			auto& v = c.vm; auto& snapshot = v.saved_wave;
			if(c.index == 441)
			{
				snapshot.speed = v.wave_speed; snapshot.amplitude = v.wave_amplitude;
				snapshot.phase = v.wave_phase; snapshot.extra = v.wave_extra;
				snapshot.extra_word = v.wave_extra_word; snapshot.mode = v.wave_mode; snapshot.flags = v.wave_flags;
			}
			else
			{
				v.wave_speed = snapshot.speed; v.wave_amplitude = snapshot.amplitude;
				v.wave_phase = snapshot.phase; v.wave_extra = snapshot.extra;
				v.wave_extra_word = snapshot.extra_word; v.wave_mode = snapshot.mode; v.wave_flags = snapshot.flags;
			}
			return c.args;
		}

		// 388 (0x470B20 case 0x184 -> 0x426F40): store the low byte as a word.
		std::uint32_t store_level_word(call& c)
		{
			value address, v; next_arg(c, address); next_arg(c, v);
			if(c.vm.memory().contains(address.word(), 4)) c.vm.memory().write<std::uint32_t>(address.word(), v.word() & 0xff);
			return c.args;
		}

		// 83 (0x467970 case 0x53): queue the next main actor.
		std::uint32_t select_main_actor(call& c)
		{
			value v; next_arg(c, v); c.vm.request_main_actor(super_object_value(c.vm, v)); return c.args;
		}

		// 64/65 (0x469520 cases 0x40/0x41): disable/enable an input action.
		std::uint32_t enable_action(call& c)
		{
			value v; next_arg(c, v);
			auto& m = c.vm.memory(); auto action = v.word();
			if(action && m.contains(action, 0x15))
			{
				m.write<std::uint8_t>(action + 0x14, c.index == 65 ? 1 : 0);
				m.write<std::int32_t>(action + 0x0c, -2);
			}
			return c.args;
		}

		// 2 (0x467D90 case 2 -> 0x413680): restore the saved health byte.
		std::uint32_t restore_health(call& c)
		{
			value v; next_arg(c, v); auto& m = c.vm.memory();
			auto actor = actor_value(c.vm, v);
			auto standard = actor && m.contains(actor + 4, 4) ? m.u32(actor + 4) : 0;
			if(standard && m.contains(standard, 0x31)) m.write<std::uint8_t>(standard + 0x21, m.u8(standard + 0x30));
			return c.args;
		}

		// 208 (0x479680 case 0xd0 -> 0x411FC0): actor in contact report slot 3.
		std::uint32_t contact_actor_208(call& c, value& out)
		{
			value v; next_arg(c, v); auto& m = c.vm.memory();
			auto actor = actor_value(c.vm, v);
			auto dyn = actor && m.contains(actor + 8, 4) ? m.u32(actor + 8) : 0;
			auto base = dyn && m.contains(dyn, 4) ? m.u32(dyn) : 0;
			auto report = base && m.contains(base + 0x150, 4) ? m.u32(base + 0x150) : 0;
			auto so = report && m.contains(report + 0xa4, 4) ? m.u32(report + 0xa4) : 0;
			for(int depth = 0; so && depth < 256; ++depth)
			{
				if(!m.contains(so, 0x20)) { so = 0; break; }
				if(m.u32(so) == 2) break;
				so = m.u32(so + 0x1c);
			}
			if(so && (!m.contains(so, 8) || m.u32(so) != 2)) so = 0;
			auto other = so ? m.u32(so + 4) : 0;
			if(so && (!other || !m.contains(other + 4, 4) || !m.u32(other + 4)))
			{
				m.write<std::uint32_t>(report + 0xa4, 0); other = 0;
			}
			out = value::of(value_type::actor, other);
			return c.args;
		}

		// 422/423 (0x471D10 cases 0x1a6/0x1a7 -> 0x451880): channel factors.
		std::uint32_t sound_factor(call& c)
		{
			auto target = c.index == 422 ? c.vm.target(c.self, true) : 0;
			value v; next_arg(c, v); auto amount = std::int32_t(v.word());
			if(c.index == 422)
			{
				if(amount == 127) c.vm.sound_channel_0_factors.erase(target);
				else c.vm.sound_channel_0_factors[target] = amount;
			}
			else if(c.index == 424) { if(amount == 127) c.vm.sound_channel_0_factor.reset(); else c.vm.sound_channel_0_factor = amount; }
			else if(amount == 127) c.vm.sound_channel_1_factor.reset();
			else c.vm.sound_channel_1_factor = amount;
			return c.args;
		}

		// --- Conditions --------------------------------------------------------------------------

		// 0..3 (0x489B40): and, or (short-circuit: the second argument is skipped when it can't
		// matter), not, and exclusive or: both are evaluated, true when their values differ.
		std::uint32_t logic(call& c, bool& result)
		{
			value a;
			next_arg(c, a);
			bool x = a.word() != 0;
			switch(c.index)
			{
			case 0:
				if(!x)
				{
					result = false;
					return c.vm.skip(c.args);
				}
				break;
			case 1:
				if(x)
				{
					result = true;
					return c.vm.skip(c.args);
				}
				break;
			case 2:
				result = !x;
				return c.args;
			case 3:
				break;
			}
			value b;
			next_arg(c, b);
			result = c.index == 3 ? b.word() != a.word() : b.word() != 0;
			return c.args;
		}

		// 4..9 (0x489830): ==, !=, <, >, <=, >=. Integers and floats mix as floats; vectors only
		// compare for (in)equality.
		std::uint32_t compare(call& c, bool& result)
		{
			value a, b;
			next_arg(c, a);
			next_arg(c, b);
			int op = int(c.index - 4);
			result = false;
			if(a.type == value_type::vector || b.type == value_type::vector)
			{
				if(a.type != b.type)
					return c.args;
				// As floats (0x489830): -0 equals 0, which comparing the bits would miss.
				bool same = a.component(0) == b.component(0) && a.component(1) == b.component(1) && a.component(2) == b.component(2);
				result = op == 0 ? same : op == 1 ? !same : false;
				return c.args;
			}
			bool numbers = (a.type == value_type::integer || a.type == value_type::real) && (b.type == value_type::integer || b.type == value_type::real);
			if(numbers && (a.is_real() || b.is_real()))
			{
				float x = a.as_float(), y = b.as_float();
				bool r[] = { x == y, x != y, x < y, x > y, x <= y, x >= y };
				result = r[op];
			}
			else if(numbers || a.type == b.type)
			{
				// Integers, or two references of one kind (compared by address for (in)equality).
				std::int32_t x = std::int32_t(a.word()), y = std::int32_t(b.word());
				bool r[] = { x == y, x != y, x < y, x > y, x <= y, x >= y };
				result = r[op];
			}
			return c.args;
		}

		// 44..47 (0x489C80): an input action's "frames held" counter (+0xC): held, pressed this
		// frame, released, not held. Nothing feeds the counters until input exists (milestone 3c).
		std::uint32_t input_state(call& c, bool& result)
		{
			value a;
			next_arg(c, a);
			if(c.index == 45) c.vm.asked_just_pressed(c.self, a.word());
			if(c.vm.on_input_condition)
				if(auto override = c.vm.on_input_condition(c.self, c.index, a.word())) { result = *override; return c.args; }
			std::int32_t held = a.word() ? c.vm.memory().read<std::int32_t>(a.word() + 0x0C) : 0;
			switch(c.index)
			{
			case 44: result = a.word() && held > 0; break;
			case 45: result = a.word() && held == 1; break;
			case 46: result = !a.word() || held < 0; break;
			case 47: result = a.word() && held == -1; break;
			}
			return c.args;
		}

		// 48 (0x48A840): at least `duration` ms passed since `timestamp` on the game's clock.
		std::uint32_t time_elapsed(call& c, bool& result)
		{
			value since, duration;
			next_arg(c, since);
			next_arg(c, duration);
			std::uint32_t now = c.vm.clock(), then = std::uint32_t(since.as_int());
			std::uint32_t passed = now >= then ? now - then : then - now;
			result = passed >= std::uint32_t(duration.as_int());
			return c.args;
		}

		// 49..53 (0x48A8A0): 49 an actor that exists and isn't switched off (standard game +0x29
		// bit 0 clear); 50..52 not null; 53 not -1.
		std::uint32_t valid(call& c, bool& result)
		{
			value a;
			next_arg(c, a);
			live_memory& m = c.vm.memory();
			switch(c.index)
			{
			case 49:
			{
				std::uint32_t actor = actor_value(c.vm, a);
				std::uint32_t standard = actor && m.contains(actor, 8) ? m.u32(actor + actor_field::standard_game) : 0;
				result = standard && !(m.u8(standard + standard_game_field::flags) & 1);
				break;
			}
			case 53: result = a.word() != 0xFFFFFFFF; break;
			default: result = a.word() != 0; break;
			}
			return c.args;
		}

		// 55 (0x48AE10): the actor is activable (standard game +0x29 bit 1 set).
		std::uint32_t is_activable(call& c, bool& result)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			std::uint32_t standard = actor_part(c.vm, self, actor_field::standard_game);
			result = standard && c.vm.memory().contains(standard + standard_game_field::flags)
				&& (c.vm.memory().u8(standard + standard_game_field::flags) & 2) == 2;
			return c.args;
		}

		// 57 (0x48AF80): the actor is in the world: its standard game names a super object that is in
		// the engine's table of actors (0x40C370) and that we haven't taken out. The cage asks this of
		// the Lums it has just created (function 66).
		std::uint32_t in_world(call& c, bool& result)
		{
			// 0x48AF80 takes the "actor:" target first, as the world whose member is tested (0x40C370
			// compares the actor's world slot owner with it). We keep one world: the target is only consumed.
			c.vm.target(c.self, true);
			value a;
			next_arg(c, a);
			live_memory& m = c.vm.memory();
			std::uint32_t actor = actor_value(c.vm, a);
			std::uint32_t standard = actor && m.contains(actor, 8) ? m.u32(actor + actor_field::standard_game) : 0;
			std::uint32_t so = standard && m.contains(standard + 0xC, 4) ? m.u32(standard + 0xC) : 0;
			result = so && c.vm.actor_of(so) == actor && !c.vm.removed(so);
			return c.args;
		}

		// 66 (0x48A950): a one-shot event flag in the actor's collision structure, cleared when read.
		std::uint32_t collision_event_flag(call& c, bool& result)
		{
			live_memory& m = c.vm.memory();
			std::uint32_t collision = actor_part(c.vm, c.self, actor_field::collision);
			result = false;
			if(collision && m.contains(collision + collision_event))
			{
				result = m.u8(collision + collision_event) != 0;
				m.write<std::uint8_t>(collision + collision_event, 0);
			}
			return c.args;
		}

		// 68/69 (0x48A950): behaviour tests; 69 compares the named actor's reflex. (67 is the ground
		// surface test below.)
		std::uint32_t in_behaviour(call& c, bool& result)
		{
			value who, behaviour;
			next_arg(c, who);
			next_arg(c, behaviour);
			std::uint32_t mind = mind_of(c.vm, c.vm.super_object_of(actor_value(c.vm, who)));
			std::uint32_t intelligence = mind ? c.vm.memory().u32(mind + (c.index == 68 ? mind_field::normal : mind_field::reflex)) : 0;
			result = intelligence && c.vm.memory().u32(intelligence + intelligence_behaviour) == behaviour.word();
			return c.args;
		}

		// 70 (0x48B620): the actor plays this state.
		std::uint32_t in_state(call& c, bool& result)
		{
			value state;
			std::uint32_t self = c.vm.target(c.self, true);
			next_arg(c, state);
			std::uint32_t data = actor_part(c.vm, self, actor_field::data_3d);
			result = data && c.vm.memory().u32(data + data_3d_field::state) == state.word();
			return c.args;
		}

		// 75 (0x48B0C0): custom bit n (1-based) of the actor's standard game is set.
		std::uint32_t custom_bit(call& c, bool& result)
		{
			value n;
			std::uint32_t self = c.vm.target(c.self, true);
			next_arg(c, n);
			std::uint32_t standard = actor_part(c.vm, self, actor_field::standard_game);
			std::int32_t bit = n.as_int() - 1;
			result = standard && bit >= 0 && bit < 32 && (c.vm.memory().u32(standard + standard_game_field::custom_bits) >> bit & 1);
			return c.args;
		}

		// 119, 120 (0x48BA50): the actor is of this family (119) or has this AI model (120).
		std::uint32_t is_kind(call& c, bool& result)
		{
			value kind;
			std::uint32_t self = c.vm.target(c.self, true);
			next_arg(c, kind);
			live_memory& m = c.vm.memory();
			if(c.index == 119)
			{
				std::uint32_t data = actor_part(c.vm, self, actor_field::data_3d);
				result = data && m.u32(data + data_3d_field::family) == kind.word();
			}
			else
			{
				std::uint32_t mind = mind_of(c.vm, self);
				result = mind && m.u32(mind + mind_field::model) == kind.word();
			}
			return c.args;
		}

		// --- Functions ---------------------------------------------------------------------------

		// 0 (0x47B7D0): the actor's position.
		std::uint32_t position(call& c, value& out)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			live_memory& m = c.vm.memory();
			std::uint32_t t = c.vm.actor_of(self) ? m.u32(self + super_object_transform) : 0;
			out = t ? value::vector(m.f32(t + 4), m.f32(t + 8), m.f32(t + 12)) : value::vector(0, 0, 0);
			return c.args;
		}

		// 43..48 (0x47C940): hit points (standard game +0x21), their current maximum (+0x22) and
		// the highest that maximum can go (+0x23). 44/45 add/remove hit points, 47/48 raise/lower
		// the maximum; each returns the new value.
		std::uint32_t hit_points(call& c, value& out)
		{
			value who;
			next_arg(c, who);
			std::int32_t amount = 0;
			if(c.index == 44 || c.index == 45 || c.index == 47 || c.index == 48)
			{
				value v;
				next_arg(c, v);
				amount = v.as_int();
			}
			live_memory& m = c.vm.memory();
			std::uint32_t actor = actor_value(c.vm, who);
			std::uint32_t standard = actor && m.contains(actor, 8) ? m.u32(actor + actor_field::standard_game) : 0;
			if(!standard)
			{
				out = value::integer(0);
				return c.args;
			}
			std::int32_t hp = m.u8(standard + standard_game_field::hit_points);
			std::int32_t max = m.u8(standard + standard_game_field::max_hit_points);
			std::int32_t top = m.u8(standard + standard_game_field::top_hit_points);
			switch(c.index)
			{
			case 43: out = value::integer(hp); return c.args;
			case 44: hp = std::min(hp + amount, max); break;
			case 45: hp = std::max(hp - amount, 0); break;
			case 46: out = value::integer(max); return c.args;
			case 47: max = std::min(max + amount, top); break;
			case 48: max = std::max(max - amount, 0); hp = std::min(hp, max); break;
			}
			m.write<std::uint8_t>(standard + standard_game_field::hit_points, std::uint8_t(hp));
			m.write<std::uint8_t>(standard + standard_game_field::max_hit_points, std::uint8_t(max));
			out = value::integer(c.index >= 47 ? max : hp);
			return c.args;
		}

		// 163 (0x478A20): minus the actor's Y axis (from its transform's rotation).
		std::uint32_t minus_y_axis(call& c, value& out)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			live_memory& m = c.vm.memory();
			std::uint32_t t = c.vm.actor_of(self) ? m.u32(self + super_object_transform) : 0;
			out = t ? value::vector(-m.f32(t + 0x1C), -m.f32(t + 0x20), -m.f32(t + 0x24)) : value::vector(0, 0, 0);
			return c.args;
		}

		// 248, 249 (0x47A8E0): a variable that is an array of 32-bit words used as bit flags. 248
		// tests bit n (1-based), 249 counts the set bits from `from` to `to`.
		std::uint32_t bit_array(call& c, value& out)
		{
			value array;
			next_arg(c, array);
			live_memory& m = c.vm.memory();
			// The array: u32 element type, u8 count, elements from +8.
			auto bit = [&](std::int32_t n) {
				if(n < 1 || array.type != value_type::buffer)
					return false;
				std::uint32_t word = std::uint32_t(n - 1) / 32, b = std::uint32_t(n - 1) % 32;
				if(word >= m.u8(array.word() + 4))
					return false;
				return (m.u32(array.word() + 8 + word * 4) >> b & 1) != 0;
			};
			value from;
			next_arg(c, from);
			if(c.index == 248)
			{
				out = value::integer(bit(from.as_int()) ? 1 : 0);
				return c.args;
			}
			value to;
			next_arg(c, to);
			std::int32_t count = 0;
			for(std::int32_t n = from.as_int(); n <= to.as_int(); n++)
				count += bit(n);
			out = value::integer(count);
			return c.args;
		}

		// The centre of an actor's bounding sphere in the world (super object +0x34: centre, radius,
		// in the actor's own space), or its position when it has none.
		std::array<float, 3> centre(interpreter& vm, std::uint32_t super_object)
		{
			live_memory& m = vm.memory();
			std::uint32_t t = vm.actor_of(super_object) ? m.u32(super_object + super_object_transform) : 0;
			if(!t)
				return {};
			std::array<float, 3> p{ m.f32(t + 4), m.f32(t + 8), m.f32(t + 12) };
			std::uint32_t sphere = m.u32(super_object + 0x34);
			if(sphere && m.contains(sphere, 16))
			{
				// The transform's matrix (+0x10) holds the actor's axes; the centre is in those.
				float c[3] = { m.f32(sphere), m.f32(sphere + 4), m.f32(sphere + 8) };
				for(int row = 0; row < 3; row++)
					for(int k = 0; k < 3; k++)
						p[std::size_t(k)] += c[row] * m.f32(t + 0x10 + std::uint32_t(row * 3 + k) * 4);
			}
			return p;
		}

		// 10 (0x47B480): the distance between two actors' bounding sphere centres.
		std::uint32_t distance(call& c, value& out)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value other;
			next_arg(c, other);
			std::uint32_t them = c.vm.super_object_of(actor_value(c.vm, other));
			if(!them)
			{
				// No such actor: far away (a missing actor must never seem close).
				out = value::real(1e9f);
				return c.args;
			}
			auto a = centre(c.vm, self), b = centre(c.vm, them);
			float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
			out = value::real(std::sqrt(dx * dx + dy * dy + dz * dz));
			return c.args;
		}

		// 31 (0x47BD70): absolute value, as a float.
		std::uint32_t absolute(call& c, value& out)
		{
			value a;
			next_arg(c, a);
			out = value::real(std::abs(a.as_float()));
			return c.args;
		}

		// 42 (0x47C810): move `current` towards `target`, keeping `factor` of the difference per
		// frame of the game's 60 per second (the exe raises the factor to the number of such frames
		// the last frame took; we always tick at 60, so that's once).
		std::uint32_t smooth(call& c, value& out)
		{
			value current, factor, target;
			next_arg(c, current);
			next_arg(c, factor);
			next_arg(c, target);
			float t = target.as_float();
			out = value::real(t + (current.as_float() - t) * factor.as_float());
			return c.args;
		}

		// 62 (0x478580): how long the last frame took, in ms (as a float).
		std::uint32_t frame_time(call& c, value& out)
		{
			out = value::real(float(c.vm.frame_ms()));
			return c.args;
		}

		// 150, 151 (0x478000): cross product, and normalising (vectors near zero stay as they are).
		std::uint32_t vector_math(call& c, value& out)
		{
			value a;
			next_arg(c, a);
			float x = a.component(0), y = a.component(1), z = a.component(2);
			if(c.index == 150)
			{
				value b;
				next_arg(c, b);
				float u = b.component(0), v = b.component(1), w = b.component(2);
				out = value::vector(y * w - z * v, z * u - x * w, x * v - y * u);
				return c.args;
			}
			constexpr float epsilon = 1e-9f;
			if(std::abs(x) < epsilon && std::abs(y) < epsilon && std::abs(z) < epsilon)
			{
				out = a;
				return c.args;
			}
			float length = std::sqrt(x * x + y * y + z * z);
			out = value::vector(x / length, y / length, z / length);
			return c.args;
		}

		// --- Procedures --------------------------------------------------------------------------

		// Calls whose systems don't exist yet: their arguments are evaluated (they may have side
		// effects) and nothing else happens. 116 (0x4691E0, with the sound procedures): not identified
		// yet.
		std::uint32_t not_yet(call& c)
		{
			if(c.index == 116) c.vm.target(c.self, true); // 0x4691E0 takes the target and drops it
			std::uint32_t at = c.args;
			std::uint8_t indent = c.vm.memory().u8(at - 8 + 6);
			while(c.vm.memory().u8(at + 6) > indent)
			{
				value ignored;
				at = c.vm.eval(c.self, at, ignored);
			}
			return at;
		}

		// 176, 182, 188, 194, 201, 207, 280 (0x46CBD0): set a vector of the actor's dynamics (the
		// physics, milestone 3c) and mark it as set in the dynamics flags (+8). Pairs differ in one
		// flag bit: set uses world axes; clear uses the actor's axes (0x43E350).
		std::uint32_t set_dynamics_vector(call& c)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value v;
			next_arg(c, v);
			live_memory& m = c.vm.memory();
			std::uint32_t dynamics = actor_part(c.vm, self, actor_field::dynamics);
			std::uint32_t base = dynamics && m.contains(dynamics, 4) ? m.u32(dynamics) : 0;
			struct target_field { std::uint32_t offset, set, bit; bool bit_on; };
			static const std::map<std::uint32_t, target_field> fields = {
				{ 176, { 0x24, 0xE0000, 0x4000, false } }, { 182, { 0x24, 0xE0000, 0x4000, true } },
				{ 188, { 0x30, 0x700000, 0x8000, false } }, { 194, { 0x30, 0x700000, 0x8000, true } },
				{ 201, { 0x190, 0x3800000, 0x10000, false } }, { 207, { 0x190, 0x3800000, 0x10000, true } },
				{ 280, { 0x19C, 0x1C000000, 0, false } },
			};
			const target_field& f = fields.at(c.index);
			// Ask only for the vector written: 176..194's fit a basic block.
			if(!base || !m.contains(base, f.offset + 12))
				return c.args;
			for(int i = 0; i < 3; i++)
				m.write<float>(base + f.offset + std::uint32_t(i) * 4, v.component(i));
			std::uint32_t flags = m.u32(base + 8) | f.set;
			flags = f.bit_on ? flags | f.bit : flags & ~f.bit;
			m.write<std::uint32_t>(base + 8, flags);
			return c.args;
		}

		// 0 (0x467D90 -> 0x467E80 -> 0x4949C0) and 6 (0x467FA0 -> 0x468060 -> 0x494A90):
		// set the named actor's hit points or maximum hit points to the low byte of the number.
		std::uint32_t set_hit_points(call& c)
		{
			value who, amount;
			next_arg(c, who);
			next_arg(c, amount);
			live_memory& m = c.vm.memory();
			std::uint32_t actor = actor_value(c.vm, who);
			std::uint32_t standard = actor && m.contains(actor + actor_field::standard_game, 4)
				? m.u32(actor + actor_field::standard_game) : 0;
			std::uint32_t field = c.index == 0 ? standard_game_field::hit_points : standard_game_field::max_hit_points;
			if(standard && m.contains(standard + field))
				m.write<std::uint8_t>(standard + field, std::uint8_t(amount.as_int()));
			return c.args;
		}

		// 318 (0x46DEA0): set or clear custom bit 9 on the selected actor.
		std::uint32_t set_custom_bit_9(call& c)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value on;
			next_arg(c, on);
			live_memory& m = c.vm.memory();
			std::uint32_t standard = actor_part(c.vm, self, actor_field::standard_game);
			if(standard && m.contains(standard + standard_game_field::custom_bits, 4))
			{
				std::uint32_t bits = m.u32(standard + standard_game_field::custom_bits);
				m.write<std::uint32_t>(standard + standard_game_field::custom_bits, on.word() ? bits | 0x100u : bits & ~0x100u);
			}
			return c.args;
		}

		// 70 (0x469710): switch the reflex behaviour. 71 (0x469760): switch both, normal first, each
		// passing 0x469600 a "don't restart" flag of 0.
		std::uint32_t change_behaviours(call& c)
		{
			live_memory& m = c.vm.memory();
			std::uint32_t mind = mind_of(c.vm, c.self);
			bool from_reflex = m.u8(mind + mind_field::running_normal) == 0;
			value first;
			next_arg(c, first);
			if(c.index == 70)
			{
				// From the normal behaviour, switching the reflex doesn't cut the running script short.
				if(std::uint32_t reflex = m.u32(mind + mind_field::reflex))
					c.vm.change_behaviour(reflex, first.word(), !from_reflex);
				return c.args;
			}
			value second;
			next_arg(c, second);
			if(std::uint32_t normal = m.u32(mind + mind_field::normal))
				c.vm.change_behaviour(normal, first.word(), false);
			if(std::uint32_t reflex = m.u32(mind + mind_field::reflex))
				c.vm.change_behaviour(reflex, second.word(), false);
			return c.args;
		}

		// 72..75 (0x472290): change the actor's state (73 even to the state already asked for, 75
		// takes a second number: non-zero starts it quietly, its sound events up to the start frame
		// silent, 0x40E9E0's third argument; the transitions apply as for the others). A refused
		// change stops the script run (flag 2).
		std::uint32_t change_state_procedure(call& c)
		{
			// 74 (0x472370) takes no "actor:" target (flag 0); 72/73/75 (0x472290) take it first.
			std::uint32_t self = c.index == 74 ? c.self : c.vm.target(c.self, true);
			value target, quiet;
			next_arg(c, target);
			if(c.index == 75)
				next_arg(c, quiet);
			std::uint32_t data = actor_part(c.vm, self, actor_field::data_3d);
			if(data)
			{
				auto actor = c.vm.actor_of(self);
				if(!change_state(c.vm.memory(), data, target.word(), c.index == 73, c.vm.clock(), false, actor, (quiet.word() & 0xFF) != 0))
					c.vm.signal(flow::wait);
				else if(target.word())
				{
					auto& m = c.vm.memory();
					auto dynamics = actor && m.contains(actor + 8, 4) ? m.u32(actor + 8) : 0;
					auto base = dynamics && m.contains(dynamics, 4) ? m.u32(dynamics) : 0;
					auto state = target.word();
					auto mechanics = state && m.contains(state + 0x24, 4) ? m.u32(state + 0x24) : 0;
					if(base && m.contains(base + 4, 4) && mechanics && m.u32(base + 4) != mechanics)
						reinstall_state_mechanics(m, actor, state);
				}
			}

			return c.args;
		}

		// 88 (0x467970): the flags the next statement's result merges with.
		std::uint32_t pending_signal(call& c)
		{
			value v;
			next_arg(c, v);
			c.vm.set_pending_signal(std::uint8_t(v.word()));
			return c.args;
		}

		// 89 (0x4675A0, helper 0x4187E0): how fast the animation plays, as a percentage of the state's
		// own rate (state +0x29): 100 keeps it, 50 halves it, 200 doubles it. The game takes state
		// rate x number / 100 and ignores a result of 1 or less (0x41880D); otherwise that becomes
		// the playback rate (3D data +0xE0) with the clock re-based so the frame doesn't jump.
		std::uint32_t set_animation_speed(call& c)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value percent;
			next_arg(c, percent);
			live_memory& m = c.vm.memory();
			std::uint32_t data = actor_part(c.vm, self, actor_field::data_3d);
			std::uint32_t s = data ? m.u32(data + data_3d::current_state) : 0;
			if(!s)
				return c.args;
			// The state's rate is signed and the number is a plain integer (a float is truncated).
			std::int32_t rate = std::int8_t(m.u8(s + state::rate)) * percent.as_int() / 100;
			if(std::uint8_t(rate) > 1)
				set_playback_rate(m, data, std::uint8_t(rate));
			return c.args;
		}

		// 139/140 (0x467850 cases 0x8b/0x8c): remove an actor or the actor in a variable.
		std::uint32_t remove_actor(call& c)
		{
			if(c.index == 140) return c.vm.remove_actor_variable(c.self, c.args);
			value who; next_arg(c, who);
			c.vm.remove_script_actor(c.self, actor_value(c.vm, who));
			return c.args;
		}

		// 84 (0x467970 -> 0x405FA0) and 85 (-> 0x4061B0): switch an actor on and off. Standard game
		// +0x29 bit 1 is "active": the frame loop (0x40AB90) runs only such actors. 84 moves the
		// actor into the dynamic world and sets bits 1 and 2; 85 tears down its animation links and
		// sounds and, if it is in the world (bit 0 clear) and active, clears bits 0..2. The Globox
		// kids' scene switches its stand-in Rayman (node 41) on at the start and off at the end.
		std::uint32_t switch_actor(call& c)
		{
			value who;
			next_arg(c, who);
			std::uint32_t target = c.vm.super_object_of(actor_value(c.vm, who));
			std::uint32_t actor = target ? c.vm.actor_of(target) : 0;
			std::uint32_t standard = actor ? c.vm.memory().u32(actor + 4) : 0;
			if(!standard)
				return c.args;
			live_memory& m = c.vm.memory();
			std::uint8_t flags = m.u8(standard + 0x29);
			if(c.index == 84)
			{
				if(target != c.self && c.vm.just_left(target)) return c.args;
				m.write<std::uint8_t>(standard + 0x29, flags | 0x6);
				c.vm.restore(target);
				// 0x405FA0 relinks the super object into the active world (0x500FD0), at its head
				// when standard +0x28 is set, else at its tail: it thinks from now on even outside
				// Rayman's wake region (Jail_20's director wakes the pirate carrying Globox this way).
				auto& order = c.vm.run_order;
				if(std::ranges::find(order, target) == order.end())
				{
					if(m.u8(standard + 0x28)) order.insert(order.begin(), target);
					else order.push_back(target);
				}
			}
			else if(!(flags & 0x1) && (flags & 0x2))
			{
				m.write<std::uint8_t>(standard + 0x29, flags & ~0x7);
				rearm_animation_events(m, actor);
				// 0x4061B0 leaves world membership intact (rec_jail20_3, node 14).
				// The activity bits stop updates; spatial sleep can unlink it later.
				// The script that switched itself off
				// goes on with its next node (case 0x55 returns normally): Jail_20's pirate runs
				// procedure_85(me) and then procedure_69(behaviour 1) in the same rule.
			}
			return c.args;
		}

		// 301/302 (0x46DA50, 0x43DA30/0x43DA60), 304 (0x467970).
		// Placements in this engine are world-space, so preserve the script tree separately.
		std::uint32_t carrier_procedure(call& c)
		{
			auto& vm = c.vm; auto& m = vm.memory();
			const auto self = c.index == 304 ? c.self : vm.target(c.self, true);
			// 301 and 304 read their argument before anything else (0x46DA50, 0x467970), so a missing
			// actor still leaves the script cursor past it.
			value arg;
			if(c.index != 302) next_arg(c, arg);
			auto actor = vm.actor_of(self);
			if(!actor) return c.args;
			auto dyn = m.u32(actor + 8);
			auto base = dyn && m.contains(dyn, 4) ? m.u32(dyn) : 0;
			auto kind = base && m.contains(base + 4, 4) ? m.u32(base + 4) : 0;
			const bool kind1 = kind && m.contains(kind, 4) && m.u32(kind) == 1 && m.contains(base, 0x288);
			auto release = [&](std::uint32_t child) {
				vm.attachments().erase(child); vm.supports().erase(child);
				auto a = vm.actor_of(child); auto d = a ? m.u32(a + 8) : 0;
				auto b = d && m.contains(d, 4) ? m.u32(d) : 0;
				auto k = b && m.contains(b + 4, 4) ? m.u32(b + 4) : 0;
				if(b && m.contains(b, 0x288) && k && m.contains(k, 4) && m.u32(k) == 1) {
					m.write<std::uint32_t>(b + 8, m.u32(b + 8) & ~0x40000000u); m.write<std::uint32_t>(b + 0x284, 0);
				}
				auto st = a ? m.u32(a + 4) : 0;
				if(st && std::ranges::find(vm.run_order, child) == vm.run_order.end()) {
					if(m.u8(st + 0x28)) vm.run_order.insert(vm.run_order.begin(), child); else vm.run_order.push_back(child);
				}
			};
			if(c.index == 302) { release(self); return c.args; }
			if(c.index == 304) {
				auto st = m.u32(actor + 4); if(!st) return c.args;
				auto old = m.u8(st + 0x28), now = std::uint8_t(arg.as_int());
				if(old != now) {
					if(old) {
						std::vector<std::uint32_t> children;
						for(auto& [child, parent] : vm.attachments()) if(parent.actor == self) children.push_back(child);
						for(auto child = m.u32(self + 8); child && m.contains(child, 0x20); child = m.u32(child + 0x14))
							if(m.u32(child) == 2 && std::ranges::find(children, child) == children.end()) children.push_back(child);
						for(auto child : children) release(child);
					}
					m.write<std::uint8_t>(st + 0x28, now);
					std::erase(vm.run_order, self); if(now) vm.run_order.insert(vm.run_order.begin(), self); else vm.run_order.push_back(self);
				}
				return c.args;
			}
			auto carrier = super_object_value(vm, arg);
			if(!carrier) {
				auto st = m.u32(actor + 4);
				if(st && std::ranges::find(vm.run_order, self) != vm.run_order.end()) {
					std::erase(vm.run_order, self);
					if(m.u8(st + 0x28) == 1) vm.run_order.insert(vm.run_order.begin(), self); else vm.run_order.push_back(self);
				}
				return c.args;
			}
			if(carrier != self && (!kind1 || !(m.u32(base + 8) & 0x40000000))) {
				if(auto placement = global_placement(m, carrier)) { vm.attachments()[self] = {carrier, *placement}; vm.supports().erase(self); }
				if(kind1) m.write<std::uint32_t>(base + 0x284, carrier);
			}
			if(carrier && kind1) m.write<std::uint32_t>(base + 8, m.u32(base + 8) | 0x40000000u);
			return c.args;
		}

		// 312 (0x46D920): set or clear bit n (0-based) of the super object's flags (+0x30).
		std::uint32_t super_object_flag(call& c)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value bit, on;
			next_arg(c, bit);
			next_arg(c, on);
			live_memory& m = c.vm.memory();
			std::int32_t b = bit.as_int();
			if(!c.vm.actor_of(self) || b < 0 || b >= 32)
				return c.args;
			std::uint32_t flags = m.u32(self + 0x30);
			m.write<std::uint32_t>(self + 0x30, on.as_int() ? flags | 1u << b : flags & ~(1u << b));
			return c.args;
		}

		// 321..332 (0x46DFB0): a zone's 2-bit mode in the actor's collision set: four words (+0x30,
		// +0x38, +0x34, +0x3C by kind), 16 zones each. 321..324 set mode 1, 325..328 mode 2, 329..332
		// clear, for kinds 0..3.
		std::uint32_t zone_mode(call& c)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value n;
			next_arg(c, n);
			live_memory& m = c.vm.memory();
			std::uint32_t collision = actor_part(c.vm, self, actor_field::collision);
			std::int32_t zone = n.as_int() - 1;
			if(!collision || zone < 0 || zone >= 16)
				return c.args;
			static constexpr std::uint32_t words[] = { 0x30, 0x38, 0x34, 0x3C };
			std::uint32_t kind = (c.index - 321) % 4, mode = c.index < 325 ? 1 : c.index < 329 ? 2 : 0;
			std::uint32_t at = collision + words[kind];
			std::uint32_t word = m.u32(at) & ~(3u << (zone * 2));
			m.write<std::uint32_t>(at, word | mode << (zone * 2));
			return c.args;
		}

		// 341 (0x46E2A0): how often the brain runs (3D data +0xFE); the counter restarts if past it.
		std::uint32_t brain_period(call& c)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value v;
			next_arg(c, v);
			live_memory& m = c.vm.memory();
			std::uint32_t data = actor_part(c.vm, self, actor_field::data_3d);
			if(!data)
				return c.args;
			std::uint8_t period = std::uint8_t(v.word());
			m.write<std::uint8_t>(data + 0xFE, period);
			if(std::int8_t(m.u8(data + 0xFF)) >= std::int8_t(period))
				m.write<std::uint8_t>(data + 0xFF, 0);
			return c.args;
		}

		// 237 (0x4675A0): set the byte at brain +0x08 to the low byte of the argument.
		std::uint32_t set_brain_byte(call& c)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value v;
			next_arg(c, v);
			std::uint32_t brain = actor_part(c.vm, self, actor_field::brain);
			if(brain && c.vm.memory().contains(brain + 8))
				c.vm.memory().write<std::uint8_t>(brain + 8, std::uint8_t(v.word()));
			return c.args;
		}

		// 438 (0x471FB0): standard-game +0x33. 439 (0x472020): +0x2A and +0x2B.
		std::uint32_t set_standard_byte(call& c)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value v;
			next_arg(c, v);
			value second;
			if(c.index == 439) next_arg(c, second);
			std::uint32_t standard = actor_part(c.vm, self, actor_field::standard_game);
			std::uint32_t offset = c.index == 438 ? 0x33 : 0x2A;
			if(standard && c.vm.memory().contains(standard + offset, c.index == 439 ? 2 : 1))
			{
				c.vm.memory().write<std::uint8_t>(standard + offset, std::uint8_t(v.word()));
				if(c.index == 439)
					c.vm.memory().write<std::uint8_t>(standard + offset + 1, std::uint8_t(second.word()));
			}
			return c.args;
		}

		// 378..385 (0x470770): a global gauge, a value and its maximum (0x4E9308, 0x4E930C; functions
		// 102..107 read and change them). What it measures isn't known yet.
		std::uint32_t gauge(call& c)
		{
			value v;
			next_arg(c, v);
			float x = v.as_float();
			interpreter::camera_globals& g = c.vm.camera();
			switch(c.index)
			{
			case 378: case 380: g.gauge = x; break;
			case 379: case 381: g.gauge_max = x; break;
			case 382:
				g.gauge = std::clamp(g.gauge + x, 0.0f, g.gauge_max);
				if(x == 50.0f) c.vm.note_oxygen_refill(c.self);
				break;
			case 383: g.gauge_max = std::max(g.gauge_max + x, 0.0f); g.gauge = std::min(g.gauge, g.gauge_max); break;
			case 384: g.gauge = std::clamp(g.gauge - x, 0.0f, g.gauge_max); break;
			case 385: g.gauge_max = std::max(g.gauge_max - x, 0.0f); g.gauge = std::min(g.gauge, g.gauge_max); break;
			}
			return c.args;
		}

		// 102..107 (0x475F90): the same gauge pair. 102 and 103 return the value and the maximum;
		// 104/106 add or take away the argument from the value, kept between 0 and the maximum;
		// 105/107 do the same for the maximum, pulling the value down with it. Each returns what it
		// changed.
		std::uint32_t gauge_function(call& c, value& out)
		{
			interpreter::camera_globals& g = c.vm.camera();
			if(c.index == 102 || c.index == 103)
			{
				out = value::real(c.index == 102 ? g.gauge : g.gauge_max);
				return c.args;
			}
			value v;
			next_arg(c, v);
			float delta = (c.index == 104 || c.index == 105 ? 1.0f : -1.0f) * v.as_float();
			if(c.index == 104 || c.index == 106)
			{
				float changed = g.gauge + delta;
				g.gauge = changed > g.gauge_max ? g.gauge_max : changed < 0.0f ? 0.0f : changed;
				out = value::real(g.gauge);
			}
			else
			{
				float changed = g.gauge_max + delta;
				g.gauge_max = changed < 0.0f ? 0.0f : changed;
				g.gauge = std::min(g.gauge, g.gauge_max);
				out = value::real(g.gauge_max);
			}
			return c.args;
		}

		// 396..398 (0x470C80): the actor's capability bits (standard game +0x1C): set, add, remove.
		std::uint32_t capabilities(call& c)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value v;
			next_arg(c, v);
			live_memory& m = c.vm.memory();
			std::uint32_t standard = actor_part(c.vm, self, actor_field::standard_game);
			if(!standard)
				return c.args;
			std::uint32_t bits = m.u32(standard + 0x1C), x = std::uint32_t(v.as_int());
			bits = c.index == 396 ? x : c.index == 397 ? bits | x : bits & ~x;
			m.write<std::uint32_t>(standard + 0x1C, bits);
			return c.args;
		}

		// The actor's dynamics block (the physics, milestone 3c), or 0.
		std::uint32_t dynamics_base(call& c, std::uint32_t self, std::uint32_t size)
		{
			live_memory& m = c.vm.memory();
			std::uint32_t dynamics = actor_part(c.vm, self, actor_field::dynamics);
			std::uint32_t base = dynamics && m.contains(dynamics, 4) ? m.u32(dynamics) : 0;
			return base && m.contains(base, size) ? base : 0;
		}

		// 270 (0x46C980), 291, 292 (0x46DD50): three numbers into the dynamics base. 291 writes +0x48..+0x50 and sets
		// end flag 0x1000; 292 the factors of the second inertia (+0x168..+0x170, used with end flag
		// 0x20000): how much of the last move each axis keeps. Rayman sets 0.65, 1, 1, and his slide on
		// slippery slopes keeps its speed with them.
		std::uint32_t dynamics_triple(call& c)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value x, y, z;
			next_arg(c, x);
			next_arg(c, y);
			next_arg(c, z);
			live_memory& m = c.vm.memory();
			// Ask only for the three numbers written: 291's fit a basic block.
			std::uint32_t at = c.index == 270 ? 0x154 : c.index == 291 ? 0x48 : 0x168;
			std::uint32_t base = dynamics_base(c, self, at + 12);
			if(!base)
				return c.args;
			m.write<float>(base + at, c.index == 270 ? x.component(0) : x.as_float());
			m.write<float>(base + at + 4, c.index == 270 ? y.component(0) : y.as_float());
			m.write<float>(base + at + 8, c.index == 270 ? z.component(0) : z.as_float());
			if(c.index == 291)
				m.write<std::uint32_t>(base + 0x0C, m.u32(base + 0x0C) | 0x1000);
			return c.args;
		}

		// 244..261 (0x46C1D0): one dynamics flag bit each.
		std::uint32_t dynamics_flag(call& c)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value on;
			next_arg(c, on);
			std::uint32_t base = dynamics_base(c, self, 0x10);
			static const std::map<std::uint32_t, std::pair<std::uint32_t, std::uint32_t>> bits = {
				{ 244, { 8, 0x1 } }, { 245, { 8, 0x2 } }, { 246, { 8, 0x4 } }, { 247, { 8, 0x8 } }, { 248, { 8, 0x10 } },
				{ 249, { 8, 0x40 } }, { 250, { 8, 0x20 } }, { 251, { 0xC, 0x100 } }, { 252, { 0xC, 0x200 } },
				{ 253, { 0xC, 0x100000 } }, { 254, { 0xC, 0x200000 } }, { 256, { 8, 0x80 } }, { 257, { 8, 0x100 } },
				{ 258, { 8, 0x200 } }, { 259, { 8, 0x400 } }, { 260, { 8, 0x800 } }, { 261, { 8, 0x1000 } }, { 262, { 8, 0x2000 } },
			};
			auto it = bits.find(c.index);
			if(!base || it == bits.end())
				return c.args;
			live_memory& m = c.vm.memory();
			auto [word, bit] = it->second;
			std::uint32_t flags = m.u32(base + word);
			bool enabled = c.index == 262 ? (on.word() & 255) != 0 : on.as_int() != 0;
			m.write<std::uint32_t>(base + word, enabled ? flags | bit : flags & ~bit);
			return c.args;
		}

		// 177, 178, 179 (0x46CE6A, 0x46CE9A, 0x46CEC9): one axis of procedure 176's vector (x, y,
		// z), in the actor's own axes: the float as given, the axis bit on, the world bit off. 180
		// (0x46CEF8) sets x and y. Rayman's jump is 179 at 12 units per second, every tick.
		std::uint32_t set_dynamics_axis(call& c)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value x, y;
			next_arg(c, x);
			if(c.index == 180)
				next_arg(c, y);
			std::uint32_t base = dynamics_base(c, self, 0x30);
			if(!base)
				return c.args;
			live_memory& m = c.vm.memory();
			std::uint32_t axis = c.index == 180 ? 0 : c.index - 177;
			m.write<std::uint32_t>(base + 0x24 + axis * 4, x.word());
			if(c.index == 180)
				m.write<std::uint32_t>(base + 0x28, y.word());
			std::uint32_t bits = c.index == 180 ? 0x60000u : 0x20000u << axis;
			m.write<std::uint32_t>(base + 8, (m.u32(base + 8) | bits) & ~0x4000u);
			return c.args;
		}

		// 181 (0x46CE00): procedure 176's vector, from three numbers.
		std::uint32_t set_dynamics_xyz(call& c)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value x, y, z;
			next_arg(c, x);
			next_arg(c, y);
			next_arg(c, z);
			std::uint32_t base = dynamics_base(c, self, 0x30);
			if(!base)
				return c.args;
			live_memory& m = c.vm.memory();
			m.write<float>(base + 0x24, x.as_float());
			m.write<float>(base + 0x28, y.as_float());
			m.write<float>(base + 0x2C, z.as_float());
			m.write<std::uint32_t>(base + 8, (m.u32(base + 8) | 0xE0000) & ~0x4000u);
			return c.args;
		}

		// --- Transforms ----------------------------------------------------------------------------
		// A super object's global transform (+0x24): u32 type, position, rotation (3 rows: the
		// actor's X, Y, Z axes in the world; the game multiplies row vectors), then the same rows
		// times the scale. Its forward is -Y.

		using vec3 = std::array<float, 3>;

		float dot(const vec3& a, const vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
		vec3 sub(const vec3& a, const vec3& b) { return { a[0] - b[0], a[1] - b[1], a[2] - b[2] }; }
		vec3 cross(const vec3& a, const vec3& b) { return { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] }; }
		float length(const vec3& a) { return std::sqrt(dot(a, a)); }
		vec3 normalised(const vec3& a)
		{
			float l = length(a);
			return l > 1e-9f ? vec3{ a[0] / l, a[1] / l, a[2] / l } : a;
		}
		vec3 vec_of(const value& v) { return { v.component(0), v.component(1), v.component(2) }; }
		value value_of(const vec3& v) { return value::vector(v[0], v[1], v[2]); }

		std::uint32_t transform_of(interpreter& vm, std::uint32_t super_object)
		{
			return vm.actor_of(super_object) ? vm.memory().u32(super_object + super_object_transform) : 0;
		}
		vec3 read3(live_memory& m, std::uint32_t at) { return { m.f32(at), m.f32(at + 4), m.f32(at + 8) }; }
		void write3(live_memory& m, std::uint32_t at, const vec3& v)
		{
			for(int i = 0; i < 3; i++)
				m.write<float>(at + std::uint32_t(i) * 4, v[std::size_t(i)]);
		}
		vec3 position_of(interpreter& vm, std::uint32_t super_object)
		{
			std::uint32_t t = transform_of(vm, super_object);
			return t ? read3(vm.memory(), t + 4) : vec3{};
		}
		// 0x487860: a waypoint can be attached to any super object's global transform.
		vec3 waypoint_position(live_memory& m, std::uint32_t waypoint)
		{
			if(!waypoint || !m.contains(waypoint, 0x14))
				return {};
			vec3 p = read3(m, waypoint);
			std::uint32_t owner = m.u32(waypoint + 0x10);
			std::uint32_t t = owner && m.contains(owner + 0x24, 4) ? m.u32(owner + 0x24) : 0;
			if(!t || !m.contains(t, 0x58))
				return p;
			vec3 world = read3(m, t + 4);
			for(int i = 0; i < 3; i++)
			{
				vec3 axis = read3(m, t + 0x34 + std::uint32_t(i) * 12);
				for(int j = 0; j < 3; j++)
					world[std::size_t(j)] += p[std::size_t(i)] * axis[std::size_t(j)];
			}
			return world;
		}

		// 54 (0x48ACE0 -> 0x48ABF0): visibility through the two sectors and
		// the first sector's drawn-with list. Actor children are not queried.
		std::uint32_t line_of_sight(call& c, bool& out)
		{
			// The exe takes the "actor:" target before the arguments (sweep 2026-11-22).
			auto self = c.vm.target(c.self, true);
			value other;
			next_arg(c, other);
			auto them = super_object_value(c.vm, other);
			live_memory& m = c.vm.memory();
			auto sector_of = [&](std::uint32_t so) {
				auto actor = c.vm.actor_of(so);
				auto info = actor && m.contains(actor + 0x20, 4) ? m.u32(actor + 0x20) : 0;
				return info && m.contains(info, 4) ? m.u32(info) : 0u;
			};
			auto a = sector_of(self), b = sector_of(them);
			out = true;
			if(!a || !b) return c.args;
			std::vector<std::uint32_t> sectors{a, b};
			auto data = m.contains(a + 4, 4) ? m.u32(a + 4) : 0;
			if(data && m.contains(data + 0x24, 12))
			{
				auto entry = m.u32(data + 0x24), count = m.u32(data + 0x2C);
				for(std::uint32_t i = 0; i < count && entry && m.contains(entry, 12); ++i)
				{
					sectors.push_back(m.u32(entry + 4));
					entry = m.u32(entry + 8);
				}
			}
			auto endpoint = [&](std::uint32_t so) {
				vec3 p = position_of(c.vm, so);
				auto t = transform_of(c.vm, so);
				auto offset = so && m.contains(so + 0x34, 4) ? m.u32(so + 0x34) : 0;
				if(t && offset && m.contains(offset, 12) && m.contains(t, 0x34))
					for(unsigned i = 0; i < 3; ++i) {
						auto axis = read3(m, t + 0x10 + i * 12);
						for(unsigned j = 0; j < 3; ++j) p[j] += m.f32(offset + i * 4) * axis[j];
					}
				return p;
			};
			auto world = c.vm.world().in_sectors(sectors);
			// 0x48EE70 / 0x4914D0: ignore 0xC000 materials and back faces.
			out = !world.first_hit(endpoint(self), endpoint(them), 0, false, 0, true);
			return c.args;
		}

		// 18 (0x47B860): the waypoint's world position, or zero for a null reference.
		std::uint32_t waypoint_location(call& c, value& out)
		{
			value waypoint;
			next_arg(c, waypoint);
			out = value_of(waypoint_position(c.vm.memory(), waypoint.word()));
			return c.args;
		}

		// 114..117 (0x477630): nearest waypoint, or the one most aligned with a direction.
		std::uint32_t nearest_waypoint(call& c, value& out)
		{
			// The exe takes the "actor:" target before the arguments (sweep 2026-11-22).
			const auto self = c.vm.target(c.self, true);
			value graph, obstacles, capability, exclude_a, exclude_b, direction;
			next_arg(c, graph);
			next_arg(c, obstacles);
			const bool filtered = c.index == 115 || c.index == 117;
			const bool directional = c.index == 116 || c.index == 117;
			if(filtered)
			{
				next_arg(c, capability);
				next_arg(c, exclude_a);
				next_arg(c, exclude_b);
			}
			if(directional) next_arg(c, direction);
			live_memory& m = c.vm.memory();
			std::uint32_t g = graph.word();
			std::uint32_t best = 0;
			float best_score = -1.0f;
			if(g && m.contains(g, 12))
			{
				std::uint32_t node = m.u32(g);
				std::uint32_t count = m.u32(g + 8);
				vec3 origin = position_of(c.vm, self);
				auto actor = c.vm.actor_of(self);
				auto info = actor && m.contains(actor + 0x20, 4) ? m.u32(actor + 0x20) : 0;
				auto sector = info && m.contains(info, 4) ? m.u32(info) : 0;
				std::array<std::uint32_t, 1> sectors{sector};
				auto world = sector ? c.vm.world().in_sectors(sectors) : c.vm.world();
				for(std::uint32_t i = 0; i < count && node && m.contains(node, 0x14); i++)
				{
					std::uint32_t w = m.u32(node + 0xC);
					if(w && m.contains(w, 0x14) && (!filtered ||
						(w != exclude_a.word() && w != exclude_b.word() &&
						 (m.u32(node + 0x10) & capability.word()) == capability.word())))
					{
						vec3 point = waypoint_position(m, w), delta = sub(point, origin);
						float distance = length(delta);
						float score = directional ? dot(delta, vec_of(direction)) / distance : distance;
						if((best_score == -1.0f || (directional ? score > best_score : score < best_score)) &&
							(!obstacles.as_int() || !world.first_hit(origin, point)))
						{
							best_score = score;
							best = w;
						}
					}
					node = m.u32(node);
				}
			}
			out = value::of(value_type::waypoint, best);
			return c.args;
		}

		struct graph_path
		{
			struct entry { std::uint32_t node, waypoint, capability; };
			std::vector<entry> entries;
			std::int32_t current = 0;
			bool loop = false;
		};

		// 0x480190 / 0x4801F0: a directed graph link names a node, capability and cost.
		bool graph_link(live_memory& m, std::uint32_t from, std::uint32_t to, std::uint32_t& capability, std::int32_t& cost)
		{
			if(!from || !m.contains(from, 0x1C))
				return false;
			std::uint32_t list = m.u32(from + 0x18);
			if(!list || !m.contains(list, 12))
				return false;
			std::uint32_t link = m.u32(list);
			std::uint32_t count = m.u32(list + 8);
			for(std::uint32_t i = 0; i < count && link && m.contains(link, 0x1C); i++)
			{
				if(m.u32(link + 0xC) == to)
				{
					capability = m.u32(link + 0x10);
					cost = m.read<std::int32_t>(link + 0x18);
					return true;
				}
				link = m.u32(link);
			}
			return false;
		}

		// 122/123 (0x4770F0, 0x47FD20): follow the cheapest unused outgoing link,
		// starting at the requested waypoint. 123 wraps path indices.
		std::uint32_t make_graph_path(call& c, value& out, std::map<std::uint32_t, graph_path>& paths)
		{
			// The exe takes the "actor:" target before the arguments (sweep 2026-11-22).
			const auto self = c.vm.target(c.self, true);
			value graph, start;
			next_arg(c, graph);
			next_arg(c, start);
			live_memory& m = c.vm.memory();
			graph_path& path = paths[self];
			path = {};
			path.loop = c.index == 123;
			std::uint32_t g = graph.word();
			std::vector<std::uint32_t> nodes;
			if(g && m.contains(g, 12))
			{
				std::uint32_t node = m.u32(g);
				std::uint32_t count = m.u32(g + 8);
				for(std::uint32_t i = 0; i < count && node && m.contains(node, 0x1C); i++)
				{
					nodes.push_back(node);
					node = m.u32(node);
				}
			}
			auto first = std::find_if(nodes.begin(), nodes.end(), [&](std::uint32_t node) { return m.u32(node + 0xC) == start.word(); });
			if(first != nodes.end())
			{
				std::rotate(nodes.begin(), first, nodes.end());
				std::uint32_t current = nodes.front();
				path.entries.push_back({ current, m.u32(current + 0xC), 0 });
				for(std::size_t step = 1; step < nodes.size(); step++)
				{
					std::uint32_t chosen = 0, chosen_capability = 0;
					std::int32_t best = 0x7FFFFFFF;
					for(std::size_t i = 1; i < nodes.size(); i++)
					{
						std::uint32_t capability = 0;
						std::int32_t cost = 0;
						if(nodes[i] && nodes[i] != current && graph_link(m, current, nodes[i], capability, cost) && cost < best)
						{
							chosen = nodes[i];
							chosen_capability = capability;
							best = cost;
						}
					}
					if(!chosen)
						break;
					path.entries.back().capability = chosen_capability;
					if(current != nodes.front())
						*std::find(nodes.begin() + 1, nodes.end(), current) = 0;
					current = chosen;
					path.entries.push_back({ current, m.u32(current + 0xC), 0 });
				}
				std::int32_t cost = 0;
				graph_link(m, current, nodes.front(), path.entries.back().capability, cost);
			}
			out = value::integer(std::int32_t(path.entries.size()));
			return c.args;
		}

		std::uint32_t path_cursor(call& c, value& out, std::uint32_t self);

		// 126..133,137..138 (0x477300): use a generated path when one exists;
		// otherwise read the actor's saved cursor. Both have the same index rules.
		std::uint32_t graph_path_query(call& c, value& out, std::map<std::uint32_t, graph_path>& paths)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			auto it = paths.find(self);
			if(it == paths.end()) return path_cursor(c, out, self);
			value arg;
			if(c.index != 126 && c.index != 128 && c.index != 129) next_arg(c, arg);
			graph_path& path = it->second;
			int count = int(path.entries.size());
			out = value::integer(-1);
			if(count == 0) { if(c.index == 132) out = value::of(value_type::waypoint, 0); else if(c.index == 133) out = value::of(0x2B, 0); return c.args; }
			auto index = [&](std::int64_t n) {
				if(path.loop) return int((n % count + count) % count);
				return n >= 0 && n < count ? int(n) : -1;
			};
			switch(c.index)
			{
			case 126: out = value::integer(path.current); break;
			case 128: out = value::integer(0); break;
			case 129: out = value::integer(count - 1); break;
			case 127:
				path.current = path.loop ? index(arg.as_int()) : std::clamp(arg.as_int(), 0, count - 1);
				out = value::integer(path.current); break;
			case 130: case 131:
			{
				int next = index(std::int64_t(path.current) + (c.index == 130 ? std::int64_t(arg.as_int()) : -std::int64_t(arg.as_int())));
				if(next >= 0) path.current = next;
				out = value::integer(next); break;
			}
			case 132: case 133:
			{
				int n = index(arg.as_int());
				if(c.index == 132) out = value::of(value_type::waypoint, n < 0 ? 0 : path.entries[std::size_t(n)].waypoint);
				else out = value::of(0x2B, n < 0 || index(n + 1) < 0 ? 0 : path.entries[std::size_t(n)].capability);
				break;
			}
			case 137: case 138:
				for(int n = 0; n < count; ++n)
					if(path.entries[std::size_t(n)].waypoint == arg.word())
					{ if(c.index == 138) path.current = n; out = value::integer(n); break; }
				break;
			}
			return c.args;
		}

		// 109 (0x48B7A0): test a numbered capability bit in a path link.
		std::uint32_t graph_capability(call& c, bool& result)
		{
			c.vm.target(c.self, true); // 0x48B7A0 takes the target first; 109 doesn't use it
			value mask, bit;
			next_arg(c, mask);
			next_arg(c, bit);
			std::uint32_t n = bit.word();
			result = n < 32 && (mask.word() & (std::uint32_t(1) << n)) != 0;
			return c.args;
		}

		vec3 axis_of(interpreter& vm, std::uint32_t super_object, int axis)
		{
			std::uint32_t t = transform_of(vm, super_object);
			return t ? read3(vm.memory(), t + 0x10 + std::uint32_t(axis) * 12) : vec3{};
		}
		// A world vector in an actor's own axes (assumes they are perpendicular).
		// The axes are normalised, as the physics does when it turns a local speed back into the
		// world (mechanics.cc), so the two stay each other's inverse even when the axes have
		// drifted from unit length.
		vec3 to_local(interpreter& vm, std::uint32_t super_object, const vec3& v)
		{
			return { dot(v, axis_of(vm, super_object, 0)), dot(v, axis_of(vm, super_object, 1)), dot(v, axis_of(vm, super_object, 2)) };
		}
		// The other way round: a vector given in an actor's own axes, put back in the world
		// (x times its X axis, plus y times Y, plus z times Z). The axes go in as they are.
		vec3 from_local(interpreter& vm, std::uint32_t super_object, const vec3& v)
		{
			vec3 x = axis_of(vm, super_object, 0), y = axis_of(vm, super_object, 1), z = axis_of(vm, super_object, 2);
			return { v[0] * x[0] + v[1] * y[0] + v[2] * z[0], v[0] * x[1] + v[1] * y[1] + v[2] * z[1], v[0] * x[2] + v[1] * y[2] + v[2] * z[2] };
		}

		// Coordinates in a basis, including scale or shear.
		vec3 basis_coordinates(const vec3& v, const vec3& x, const vec3& y, const vec3& z)
		{
			float determinant = dot(x, cross(y, z));
			if(std::abs(determinant) < 1e-12f)
				return {};
			return { dot(v, cross(y, z)) / determinant, dot(v, cross(z, x)) / determinant, dot(v, cross(x, y)) / determinant };
		}

		// 0x445D00: new axes for a transform. Types 1..3 get them as their only matrix (both copies,
		// type 3). Otherwise the scale part is kept as the exe keeps it (0x4462A0): each row of the
		// combined matrix in the old rotation's basis, rebuilt on the new rows.
		// Taking each combined row's length as its scale instead let a fan that turns every tick
		// (Jail_20 node 29, procedure 165) grow by about 2% every 30 s until it poked out of its
		// enclosure (with unit rows, see below).
		// A transform's rotation row i (+0x10, 12 bytes each). Types 1 and 2 (identity, translation
		// only) don't keep one, so their rows are the unit axes whatever the memory holds.
		vec3 rotation_row(live_memory& m, std::uint32_t t, unsigned i)
		{
			const auto type = m.u32(t);
			if(type == 1 || type == 2)
				return { i == 0 ? 1.0f : 0.0f, i == 1 ? 1.0f : 0.0f, i == 2 ? 1.0f : 0.0f };
			return read3(m, t + 0x10 + i * 12);
		}

		void set_axes(live_memory& m, std::uint32_t t, const vec3& x, const vec3& y, const vec3& z)
		{
			// Unit rows: a turn every tick (the fan's) leaves them a little longer each time from
			// float rounding (1.00003 after 1500 ticks), and the rebuild below multiplies that into
			// the scale every tick, so it compounds.
			auto unit = [](vec3 v) { float l = length(v); return l > 1e-6f ? vec3{ v[0] / l, v[1] / l, v[2] / l } : v; };
			const vec3 axes[3] = { unit(x), unit(y), unit(z) };
			std::uint32_t type = m.u32(t);
			if(type >= 1 && type <= 3)
			{
				for(std::uint32_t i = 0; i < 3; i++)
				{
					write3(m, t + 0x10 + i * 12, axes[i]);
					write3(m, t + 0x34 + i * 12, axes[i]);
				}
				m.write<std::uint32_t>(t, 3);
				return;
			}
			vec3 rotation[3], combined[3];
			for(std::uint32_t i = 0; i < 3; i++)
			{
				rotation[i] = read3(m, t + 0x10 + i * 12);
				combined[i] = read3(m, t + 0x34 + i * 12);
			}
			vec3 scale[3]{};
			for(int j = 0; j < 3; j++)
			{
				// The wall resolver can leave shorter X and Z rotation rows on a tilt.
				// Solve in the saved basis so straightening up recovers the original scale.
				if(type) scale[j] = basis_coordinates(combined[j], rotation[0], rotation[1], rotation[2]);
				else scale[j][std::size_t(j)] = 1.0f;
			}
			for(std::uint32_t i = 0; i < 3; i++)
				write3(m, t + 0x10 + i * 12, axes[i]);
			for(std::uint32_t j = 0; j < 3; j++)
			{
				vec3 c{};
				for(int i = 0; i < 3; i++)
					for(int k = 0; k < 3; k++)
						c[std::size_t(k)] += scale[j][i] * axes[i][std::size_t(k)];
				write3(m, t + 0x34 + j * 12, c);
			}
		}

		// --- Zone tests ----------------------------------------------------------------------------
		// An actor's collision set (actor +0x14) keeps one zone list per kind (+0x00..+0x0C), one
		// group list per kind (+0x20, +0x28, +0x24, +0x2C) and four words of 2-bit zone states
		// (+0x30 kind 0, +0x3C kind 1, +0x34 kind 2, +0x38 kind 3; 0x417BC0, 0x417C10). A list
		// node is a next pointer (+0), then either the zone's 3D object (+4) in a kind list or the
		// zone's number (u16 at +4) in a group list. A zone is such a 3D object: +0 its vertices,
		// +0x10 its elements' kinds, +0x14 their data and +0x2e how many (0x48F3B0).

		std::uint32_t safe_u32(const live_memory& m, std::uint32_t at) { return m.contains(at, 4) ? m.u32(at) : 0; }
		std::uint16_t safe_u16(const live_memory& m, std::uint32_t at) { return m.contains(at, 2) ? m.read<std::uint16_t>(at) : 0; }
		std::int16_t safe_i16(const live_memory& m, std::uint32_t at) { return m.contains(at, 2) ? m.read<std::int16_t>(at) : 0; }
		float safe_f32(const live_memory& m, std::uint32_t at) { return m.contains(at, 4) ? m.f32(at) : 0.0f; }

		std::uint32_t collision_set(interpreter& vm, std::uint32_t super_object)
		{
			live_memory& m = vm.memory();
			std::uint32_t actor = vm.actor_of(super_object);
			return actor && m.contains(actor + actor_field::collision, 4) ? m.u32(actor + actor_field::collision) : 0;
		}

		// 0x417BC0: the header of one kind's group list (0 = none); 0x417C10: the kind's zone states.
		std::uint32_t zone_group_of(interpreter& vm, std::uint32_t set, std::uint32_t kind)
		{
			static constexpr std::uint32_t offsets[] = { 0x20, 0x2C, 0x24, 0x28 };
			return kind < 4 ? safe_u32(vm.memory(), set + offsets[kind]) : 0;
		}
		std::uint32_t zone_states_of(interpreter& vm, std::uint32_t set, std::uint32_t kind)
		{
			static constexpr std::uint32_t offsets[] = { 0x30, 0x38, 0x34, 0x3C };
			return kind < 4 ? safe_u32(vm.memory(), set + offsets[kind]) : 0;
		}

		// 0x417D60: zone `index`'s 2-bit state. 0 means "not on by the state word", 3 that the
		// actor has no collision set at all.
		std::uint32_t zone_state(interpreter& vm, std::uint32_t set, std::uint32_t kind, std::uint32_t index)
		{
			if(!set || index > 15)
				return 3;
			return zone_states_of(vm, set, kind) >> (2 * index) & 3;
		}

		// 0x40CC70: the zone at `index` of a kind's list: the list's first node, then `index` next
		// pointers, and the zone object is that node's +4. The lists sit at +0 kind 0, +8 kind 1,
		// +4 kind 2 and +0xC kind 3 (0x417870), the same swap as the states.
		std::uint32_t zone_at(interpreter& vm, std::uint32_t set, std::uint32_t kind, std::uint32_t index)
		{
			static constexpr std::uint32_t offsets[] = { 0x0, 0x8, 0x4, 0xC };
			live_memory& m = vm.memory();
			std::uint32_t head = set && kind < 4 ? safe_u32(m, set + offsets[kind]) : 0;
			std::uint32_t node = head ? safe_u32(m, head) : 0;
			for(std::uint32_t i = 0; i < index && node; i++)
				node = safe_u32(m, node);
			return node ? safe_u32(m, node + 4) : 0;
		}

		// 0x40C700: zone `index` (from 0) of kind `kind` of an actor (a 3D object), or 0. State 1
		// means the kind's list holds it; state 0 only when the kind's group list names that zone
		// number. Other states leave the zone out.
		std::uint32_t find_zone(interpreter& vm, std::uint32_t super_object, std::uint32_t kind, std::uint32_t index)
		{
			live_memory& m = vm.memory();
			std::uint32_t set = collision_set(vm, super_object);
			if(!set)
				return 0;
			std::uint32_t state = zone_state(vm, set, kind, index);
			if(state == 1)
				return zone_at(vm, set, kind, index);
			if(state != 0)
				return 0;
			std::uint32_t group = zone_group_of(vm, set, kind);
			if(!group)
				return 0;
			std::uint32_t node = safe_u32(m, group);
			std::uint32_t count = safe_u32(m, group + 8);
			for(std::uint32_t i = 0; node && i < count && safe_u16(m, node + 4) < index; i++)
				node = safe_u32(m, node);
			if(!node || safe_u16(m, node + 4) != index)
				return 0;
			return zone_at(vm, set, kind, index);
		}

		// 0x48F3B0: is a point, given in the zone's own axes, inside one of the zone's collision
		// elements? The element kinds are 1 triangles (like the level's collision), 7 spheres (a
		// vertex index and a radius each), 8 boxes (two vertex indices) and 9 capsules; 2..6 never
		// hold a point. Only 7 and 8 are read here, which is what the camera zones use; the tests
		// for 1 and 9 (0x491250, 0x492250) are their own geometry and are left out.
		bool zone_contains(interpreter& vm, std::uint32_t zone, const vec3& p)
		{
			live_memory& m = vm.memory();
			if(!zone || !m.contains(zone, 0x30))
				return false;
			std::uint32_t vertices = safe_u32(m, zone);
			std::uint32_t kinds = safe_u32(m, zone + 0x10);
			std::uint32_t data = safe_u32(m, zone + 0x14);
			std::uint16_t elements = safe_u16(m, zone + 0x2E);
			for(std::uint16_t i = 0; i < elements; i++)
			{
				std::uint32_t element = data ? safe_u32(m, data + std::uint32_t(i) * 4) : 0;
				if(!element)
					continue;
				std::int16_t kind = kinds ? safe_i16(m, kinds + std::uint32_t(i) * 2) : 0;
				std::uint32_t entries = safe_u32(m, element);
				std::uint16_t count = safe_u16(m, element + 4);
				if(!entries)
					continue;
				for(std::uint16_t j = 0; j < count; j++)
				{
					if(kind == 7)
					{
						// 0x4915E0: a sphere around a vertex, radius from the table.
						float radius = safe_f32(m, entries + std::uint32_t(j) * 12);
						std::int16_t at = safe_i16(m, entries + std::uint32_t(j) * 12 + 8);
						std::uint32_t centre = vertices + std::uint32_t(at) * 12;
						if(vertices && m.contains(centre, 12))
						{
							vec3 d = sub(p, read3(m, centre));
							if(dot(d, d) <= radius * radius)
								return true;
						}
					}
					else if(kind == 8)
					{
						// 0x490510: the axis-aligned box between two vertices.
						std::int16_t a = safe_i16(m, entries + std::uint32_t(j) * 8);
						std::int16_t b = safe_i16(m, entries + std::uint32_t(j) * 8 + 2);
						std::uint32_t first = vertices + std::uint32_t(a) * 12, second = vertices + std::uint32_t(b) * 12;
						if(!vertices || a < 0 || b < 0 || !m.contains(first, 12) || !m.contains(second, 12))
							continue;
						vec3 va = read3(m, first);
						vec3 vb = read3(m, second);
						if(p[0] >= std::min(va[0], vb[0]) && p[0] <= std::max(va[0], vb[0])
							&& p[1] >= std::min(va[1], vb[1]) && p[1] <= std::max(va[1], vb[1])
							&& p[2] >= std::min(va[2], vb[2]) && p[2] <= std::max(va[2], vb[2]))
							return true;
					}
				}
			}
			return false;
		}

		// A world point in a transform's own axes and origin: the inverse transform 0x444D60 builds
		// and 0x444800 applies. The rows at +0x10 are the axes, so the inverse is their dot products.
		vec3 in_frame(live_memory& m, std::uint32_t transform, const vec3& world)
		{
			if(!transform || !m.contains(transform, 0x58))
				return world;
			vec3 d = sub(world, read3(m, transform + 4)), local{};
			for(int i = 0; i < 3; i++)
				local[std::size_t(i)] = dot(d, read3(m, transform + 0x10 + std::uint32_t(i) * 12));
			return local;
		}

		struct zone_frame
		{
			std::uint32_t native = 0;
			std::optional<affine> posed;

			zone_frame() = default;
			zone_frame(std::uint32_t address) : native(address) {}
		};

		std::uint32_t part_object_entry(interpreter& vm, std::uint32_t owner, const channel_pose& channel)
		{
			auto object = channel.object;
			if(channel.morph && channel.morph->amount >= 100) object = channel.morph->target;
			if(!object) return 0;
			auto& m = vm.memory();
			auto data = actor_part(vm, owner, actor_field::data_3d);
			auto list = data ? safe_u32(m, data + 0x10) : 0;
			if(!list && data) list = safe_u32(m, data + 0xC);
			auto entries = list ? safe_u32(m, list + 4) : 0;
			return entries && *object < safe_u16(m, list + 0xC) ? entries + *object * 0x14u : 0;
		}

		std::uint32_t part_collision(live_memory& m, std::uint32_t entry)
		{
			const auto physical = entry ? safe_u32(m, entry + 4) : 0;
			return physical ? safe_u32(m, physical + 4) : 0;
		}

		// Jail_20's chute entrance (node 23's zone), a deliberate difference (docs/IMPROVEMENTS.md,
		// card 106). The original is a ball of radius 1.01 on the lip: it misses Rayman along the left
		// wall, and in the middle it cuts the camera just before he slips over the edge. "Up" then
		// points elsewhere, his script stops him and he runs into the wall. Once he slips (end flag
		// 0x40), reflex 3 carries him on with the speed he had, so that is when the cut is safe:
		// here he is inside once he slips (or will, two ticks on), across the whole opening, until
		// about where he leaves the ball. Empty for every other zone.
		std::optional<bool> chute_lip_holds(interpreter& vm, std::uint32_t transform, std::uint32_t actor, const vec3& p)
		{
			live_memory& m = vm.memory();
			const vec3 trigger{ 719.505f, 149.078f, 458.398f };
			if(!transform || !m.contains(transform, 0x58) || length(sub(read3(m, transform + 4), trigger)) > 0.01f)
				return std::nullopt;
			// The lip runs at a slant, about half a unit deeper on the right side of the opening.
			const float past = 145.1f + std::max(0.0f, p[0] - 709.5f) * 0.5f;
			if(p[0] < 708.3f || p[0] > 711.4f || p[1] < 144.0f || p[1] > past || p[2] < 454.8f || p[2] > 456.0f)
				return false;
			const auto dynamics = m.contains(actor + 8, 4) ? m.u32(actor + 8) : 0;
			const auto base = dynamics && m.contains(dynamics, 4) ? m.u32(dynamics) : 0;
			if(!base || !m.contains(base + 0x3C, 12)) return false;
			if(m.u32(base + 0xC) & 0x40) return true;
			// The view changes two ticks after this first holds: early enough at a run to cut on the
			// same tick as the original does on the lines where it works (its slip starts at about
			// y 144.6 on the left), and never before he slips.
			const float slips_at = 144.63f + std::max(0.0f, p[0] - 709.5f) * 0.46f;
			return p[1] + m.f32(base + 0x40) * 2 / 60 >= slips_at;
		}

		// 0x40C960: is the other actor's position inside this zone? Only actors whose standard game
		// +0x29 has bit 2 set are tested. 0x444D60 inverts the zone owner's full transform.
		bool zone_holds(interpreter& vm, std::uint32_t zone, const zone_frame& frame, std::uint32_t other)
		{
			live_memory& m = vm.memory();
			std::uint32_t actor = vm.actor_of(other);
			std::uint32_t standard = actor && m.contains(actor + actor_field::standard_game, 4) ? m.u32(actor + actor_field::standard_game) : 0;
			std::uint8_t sflags = standard && m.contains(standard + standard_game_field::flags) ? m.u8(standard + standard_game_field::flags) : 0;
			if(!(sflags & 4))
				return false;
			vec3 point = position_of(vm, other);
			const auto transform = frame.native;
			if(other == vm.main_actor())
				if(const auto lip = chute_lip_holds(vm, transform, actor, point)) return *lip;
			if(frame.posed)
			{
				const auto inverse = frame.posed->inverse();
				return inverse && zone_contains(vm, zone, inverse->apply(point));
			}
			if(transform && m.contains(transform, 0x58))
			{
				const auto type = m.u32(transform);
				const auto relative = sub(point, read3(m, transform + 4));
				if(type != 1) point = relative;
				if(type == 3)
					for(std::size_t i = 0; i < 3; ++i)
						point[i] = dot(relative, read3(m, transform + 0x10 + std::uint32_t(i) * 12));
				else if(type >= 4)
					point = basis_coordinates(point, read3(m, transform + 0x34), read3(m, transform + 0x40), read3(m, transform + 0x4C));
			}
			return zone_contains(vm, zone, point);
		}

		// 0x40D290: zone `number` (from 1) of the owner's kind-`kind` zone table, and the transform
		// its elements are written in. Kind 0 is the collision set's own list, in the owner's frame.
		// The other kinds read the 20-byte-entry table at the 3D data's +0x90 (an entry's object
		// gives the 3D object, the entry's +0x24 the frame); an entry without byte +0 bits 3 and 4
		// comes from the second half of the table (index + 0x8000).
		std::uint32_t find_zone_with_frame(interpreter& vm, std::uint32_t owner, std::uint32_t kind, std::uint32_t number, zone_frame& frame,
			std::uint32_t collision_kind = 0)
		{
			frame = 0;
			if(kind == 0 && number == 0)
				return 0;
			if(kind == 0)
			{
				std::uint32_t zone = find_zone(vm, owner, collision_kind, number - 1);
				if(zone)
					frame = transform_of(vm, owner);
				return zone;
			}
			live_memory& m = vm.memory();
			std::uint32_t actor = vm.actor_of(owner);
			std::uint32_t data = actor ? safe_u32(m, actor) : 0;
			std::uint32_t table = data ? safe_u32(m, data + 0x90) : 0;
			static constexpr std::uint32_t offsets[] = {4, 0, 8, 12}; // 0x444790
			if(!table)
			{
				if(number == 255 || collision_kind >= 4) return 0;
				const auto parts = vm.posed_channels(owner);
				const auto find = [&](std::int16_t id) {
					return std::ranges::find_if(parts, [id](const auto& part) { return part.sample.id == id; });
				};
				const auto posed = find(std::int16_t(number));
				if(posed == parts.end()) return 0;
				auto collision = part_collision(m, part_object_entry(vm, owner, posed->sample));
				if(!collision)
				{
					const auto fallback = find(std::int16_t(number + 0x8000));
					if(fallback != parts.end())
						collision = part_collision(m, part_object_entry(vm, owner, fallback->sample));
				}
				if(!collision) return 0;
				frame.posed = posed->world;
				return safe_u32(m, collision + offsets[collision_kind]);
			}
			auto entry_at = [&](std::uint32_t index) {
				std::uint32_t at = table + index * 20;
				return m.contains(at, 20) ? m.u32(at) : 0;
			};
			std::uint32_t entry = entry_at(number & 0xFF);
			if(!entry)
				return 0;
			frame = safe_u32(m, entry + 0x24);
			if(!(m.contains(entry) && (m.u8(entry) & 0x18)))
			{
				entry = entry_at((number + 0x8000) & 0xFFFF);
				if(!entry)
					return 0;
			}
			// 0x42DE30 twice: the entry's object, then its actor (0x444790 picks the list by kind).
			std::uint32_t object = safe_u32(m, entry + 4);
			std::uint32_t target = object ? safe_u32(m, object + 4) : 0;
			std::uint32_t zone = 0;
			if(target)
			{
				zone = collision_kind < 4 ? safe_u32(m, target + offsets[collision_kind]) : 0;
			}
			if(!zone)
				return 0;
			return zone;
		}

		// Every zone of the owner's kind-0 list that holds the other actor. Condition 12 asks this;
		// the exe also skips zones whose group number says they are switched off, which needs the
		// group list's running state and is left out (nothing in Learn_10 uses it).
		bool inside_any_zone(interpreter& vm, std::uint32_t owner, std::uint32_t other)
		{
			live_memory& m = vm.memory();
			std::uint32_t set = collision_set(vm, owner);
			std::uint32_t head = set ? safe_u32(m, set) : 0;
			std::uint32_t count = head ? safe_u32(m, head + 8) : 0;
			std::uint32_t frame = transform_of(vm, owner);
			for(std::uint32_t i = 0; i < count; i++)
				if(std::uint32_t zone = zone_at(vm, set, 0, i))
					if(zone_holds(vm, zone, frame, other))
						return true;
			return false;
		}

		// 10..14 (0x489D60): zone tests. 10 asks whether B lies inside zone `index` of A's kind-0
		// table, 11 the same for kind 1; 12 whether B lies inside any of A's kind-0 zones; 13 and 14
		// ask the other way round, which actors lie inside zone `index` (kind 0 and 1), by looking
		// through the sectors' object lists (0x483870, 0x40D9D0) - lists our engine does not keep,
		// so 13 and 14 always answer false here.
		std::uint32_t actor_inside_zone(call& c, bool& result)
		{
			value who;
			next_arg(c, who);
			std::uint32_t a = super_object_value(c.vm, who);
			result = false;
			if(c.index == 12)
			{
				value other;
				next_arg(c, other);
				std::uint32_t b = super_object_value(c.vm, other);
				if(a && b)
					result = inside_any_zone(c.vm, a, b);
				return c.args;
			}
			value index_value;
			next_arg(c, index_value);
			std::uint32_t number = std::uint32_t(index_value.as_int()) & 0xFF;
			if(c.index == 13 || c.index == 14)
				return c.args;
			value other;
			next_arg(c, other);
			std::uint32_t b = super_object_value(c.vm, other);
			result = false;
			if(a && b)
			{
				zone_frame frame;
				std::uint32_t zone = find_zone_with_frame(c.vm, a, c.index == 11 ? 1 : 0, number, frame);
				result = zone && zone_holds(c.vm, zone, frame, b);
			}
			return c.args;
		}

		// --- The script camera ---------------------------------------------------------------------
		// A camera object (the target actor's +0x10) points at four 0x7C-byte parameter blocks:
		// +0x00 the default values, +0x04 the current ones, +0x08 a spare copy and +0x0C the
		// temporary override the scripts fill each frame. cam+0x74 bit 0 says the override holds a
		// copy of the current block (0x4140A0), cam+0x75 bit 1 that the spare was saved.

		namespace camera_field
		{
			constexpr std::uint32_t block_default = 0x00, block_current = 0x04, block_spare = 0x08, block_override = 0x0C;
			constexpr std::uint32_t block_size = 0x7C;
			constexpr std::uint32_t override_active = 0x74; // u8, bit 0
			constexpr std::uint32_t snap = 0x17C;           // u8: the next update is an instant cut
		}

		// The camera object of an actor's super object, or 0 when it has none.
		std::uint32_t camera_object(interpreter& vm, std::uint32_t super_object)
		{
			live_memory& m = vm.memory();
			std::uint32_t actor = vm.actor_of(super_object);
			std::uint32_t cam = actor && m.contains(actor + 0x10, 4) ? m.u32(actor + 0x10) : 0;
			return cam && m.contains(cam, 0x80) ? cam : 0;
		}

		// One of those parameter blocks (an offset from camera_field above), or 0 when it isn't there.
		std::uint32_t camera_block(interpreter& vm, std::uint32_t cam, std::uint32_t which)
		{
			live_memory& m = vm.memory();
			std::uint32_t block = cam && m.contains(cam + which, 4) ? m.u32(cam + which) : 0;
			return block && m.contains(block, camera_field::block_size) ? block : 0;
		}

		// 0x4140A0: copy the current block into the override block unless that already holds the
		// copy, and remember that it does (cam+0x74 bit 0). Scripts edit the override every frame.
		void back_up_camera_block(interpreter& vm, std::uint32_t cam)
		{
			live_memory& m = vm.memory();
			std::uint8_t flags = m.u8(cam + camera_field::override_active);
			if(flags & 1)
				return;
			std::uint32_t from = camera_block(vm, cam, camera_field::block_current);
			std::uint32_t to = camera_block(vm, cam, camera_field::block_override);
			if(from && to)
				std::memcpy(m.span(to, camera_field::block_size).data(), m.span(from, camera_field::block_size).data(), camera_field::block_size);
			m.write<std::uint8_t>(cam + camera_field::override_active, std::uint8_t(flags | 1));
		}

		// 0x4733A0: set (value != 0) or clear the bits of `mask` in the 16-bit option word at
		// `offset` of the live blocks. mode_temp == 1 changes only the override block (after the
		// backup); otherwise the current, spare and override blocks all change.
		void set_camera_flags(interpreter& vm, std::uint32_t cam, std::uint32_t offset, std::int32_t mode_temp, std::int32_t value, std::uint32_t mask)
		{
			live_memory& m = vm.memory();
			std::uint32_t current = camera_block(vm, cam, camera_field::block_current);
			std::uint32_t spare = camera_block(vm, cam, camera_field::block_spare);
			std::uint32_t override_ = camera_block(vm, cam, camera_field::block_override);
			if(!current || !spare || !override_)
				return;
			if(mode_temp == 1)
				back_up_camera_block(vm, cam);
			auto apply = [&](std::uint32_t block) {
				std::uint16_t word = m.read<std::uint16_t>(block + offset), bits = std::uint16_t(mask);
				m.write<std::uint16_t>(block + offset, value ? std::uint16_t(word | bits) : std::uint16_t(word & ~bits));
			};
			if(mode_temp == 1)
			{
				apply(override_);
				return;
			}
			apply(current);
			apply(spare);
			apply(override_);
		}

		// 0x47DBE0: one float of the parameter blocks. mode_temp == 1 writes only the override block
		// (after the backup); otherwise the current, spare and override blocks all get it. mode -1
		// takes the default block's value, 0 adds `value` to the one in force (the override while it
		// is active, else the current one), 1 stores `value`.
		void set_camera_float(interpreter& vm, std::uint32_t cam, std::uint32_t offset, std::int32_t mode_temp, std::int32_t mode, float value)
		{
			live_memory& m = vm.memory();
			std::uint32_t current = camera_block(vm, cam, camera_field::block_current);
			std::uint32_t spare = camera_block(vm, cam, camera_field::block_spare);
			std::uint32_t override_ = camera_block(vm, cam, camera_field::block_override);
			if(!current || !spare || !override_)
				return;
			if(mode_temp == 1)
				back_up_camera_block(vm, cam);
			std::uint32_t written = mode_temp == 1 ? override_ : current;
			float result = 0;
			if(mode == -1)
			{
				if(std::uint32_t at_default = camera_block(vm, cam, camera_field::block_default))
					result = m.f32(at_default + offset);
			}
			else if(mode == 0)
				result = m.f32((m.u8(cam + camera_field::override_active) & 1 ? override_ : current) + offset) + value;
			else if(mode == 1)
				result = value;
			m.write<float>(written + offset, result);
			if(mode_temp != 1)
			{
				m.write<float>(spare + offset, result);
				m.write<float>(override_ + offset, result);
			}
		}

		// 0x47DCE0: the same for one vector of the parameter blocks.
		void set_camera_vector(interpreter& vm, std::uint32_t cam, std::uint32_t offset, std::int32_t mode_temp, std::int32_t mode, const vec3& value)
		{
			live_memory& m = vm.memory();
			std::uint32_t current = camera_block(vm, cam, camera_field::block_current);
			std::uint32_t spare = camera_block(vm, cam, camera_field::block_spare);
			std::uint32_t override_ = camera_block(vm, cam, camera_field::block_override);
			if(!current || !spare || !override_)
				return;
			if(mode_temp == 1)
				back_up_camera_block(vm, cam);
			std::uint32_t written = mode_temp == 1 ? override_ : current;
			vec3 result{};
			if(mode == -1)
			{
				if(std::uint32_t at_default = camera_block(vm, cam, camera_field::block_default))
					result = read3(m, at_default + offset);
			}
			else if(mode == 0)
			{
				vec3 base = read3(m, (m.u8(cam + camera_field::override_active) & 1 ? override_ : current) + offset);
				result = { base[0] + value[0], base[1] + value[1], base[2] + value[2] };
			}
			else if(mode == 1)
				result = value;
			write3(m, written + offset, result);
			if(mode_temp != 1)
			{
				write3(m, spare + offset, result);
				write3(m, override_ + offset, result);
			}
		}

		// 445, 446 (0x47DDE0): one of the camera's two vectors: 445 +0x00 and 446 +0x0C. Args:
		// mode_temp, mode, vector.
		std::uint32_t set_camera_vector_procedure(call& c)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value mode_temp, mode, v;
			next_arg(c, mode_temp);
			next_arg(c, mode);
			next_arg(c, v);
			if(std::uint32_t cam = camera_object(c.vm, self))
				set_camera_vector(c.vm, cam, c.index == 445 ? 0x00 : 0x0C, mode_temp.as_int(), mode.as_int(), vec_of(v));
			return c.args;
		}

		// 447..466 (0x47DEB0): one float of the camera's parameter blocks each, 447 at +0x18 up to
		// 466 at +0x64. Args: mode_temp, mode, value (the rules set_camera_float gives).
		std::uint32_t set_camera_parameter(call& c)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value mode_temp, mode, v;
			next_arg(c, mode_temp);
			next_arg(c, mode);
			next_arg(c, v);
			if(std::uint32_t cam = camera_object(c.vm, self))
				set_camera_float(c.vm, cam, 0x18 + (c.index - 447) * 4, mode_temp.as_int(), mode.as_int(), v.as_float());
			return c.args;
		}

		// 284/285 (0x488590 cases 0x11c/0x11d), 286/287/292/303
		// (0x4886A0 cases 0x11e/0x11f/0x124/0x12f): selected camera block.
		// The callers read their "actor:" target before the selector, as 0x488590/0x4886A0/0x4894D0.
		std::uint32_t selected_camera_block(call& c, std::uint32_t self, int selector)
		{
			auto& m = c.vm.memory(); auto cam = camera_object(c.vm, self);
			std::uint32_t which = camera_field::block_current;
			if(cam && selector == -1) which = camera_field::block_default;
			else if(cam && selector == 1 && (m.u8(cam + 0x74) & 1)) which = camera_field::block_override;
			else if(cam && selector != 1 && (m.u8(cam + 0x75) & 2)) which = camera_field::block_spare;
			return camera_block(c.vm, cam, which);
		}
		std::uint32_t camera_parameter_303(call& c, value& out)
		{
			const auto self = c.vm.target(c.self, true);
			value selector; next_arg(c, selector); auto block = selected_camera_block(c, self, selector.as_int());
			auto& m = c.vm.memory();
			if(c.index == 284 || c.index == 285)
			{
				auto v = block ? read3(m, block + (c.index == 284 ? 0 : 0xc)) : vec3{};
				out = value::vector(v[0], v[1], v[2]);
			}
			else
			{
				auto offset = c.index == 303 ? 0x5c : 0x18 + (c.index - 286) * 4;
				out = value::real(block ? m.f32(block + offset) : 0.0f);
			}
			return c.args;
		}
		// 146 (0x4894D0 case 0x92): selected camera block's fixed-position flag.
		std::uint32_t camera_fixed_condition(call& c, bool& out)
		{
			const auto self = c.vm.target(c.self, true);
			value selector; next_arg(c, selector); auto block = selected_camera_block(c, self, selector.as_int());
			out = block && (safe_u16(c.vm.memory(), block + 0x72) & 0x2000); return c.args;
		}

		// The two option-word setters' work: set or clear `mask`'s bits of the 16-bit word at
		// `offset`, or with `whole` take the default block's word as the mask. value -1 copies the
		// bit at `shift` from the default block. Args: mode_temp, value.
		std::uint32_t set_camera_option_word(call& c, std::uint32_t offset, bool whole, std::uint32_t shift)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value mode_temp, v;
			next_arg(c, mode_temp);
			next_arg(c, v);
			live_memory& m = c.vm.memory();
			std::uint32_t cam = camera_object(c.vm, self);
			if(!cam)
				return c.args;
			std::uint32_t def = camera_block(c.vm, cam, camera_field::block_default);
			std::uint32_t mask = whole ? (def ? m.read<std::uint16_t>(def + offset) : 0) : 1u << shift;
			std::int32_t value = v.as_int();
			if(!whole && value == -1)
				value = def ? (m.read<std::uint16_t>(def + offset) >> shift & 1) : 0;
			set_camera_flags(c.vm, cam, offset, mode_temp.as_int(), value, mask);
			return c.args;
		}

		// 472..480 (0x47E670): one bit of the block +0x72 option word, 473 bit 0 up to 480 bit 7.
		// 472 takes the default block's whole word as the mask, i.e. "apply the default options".
		std::uint32_t set_camera_options_72(call& c)
		{
			static constexpr std::uint32_t shifts[] = { 0, 1, 2, 3, 4, 5, 6, 7 }; // 473..480
			bool whole = c.index == 472;
			return set_camera_option_word(c, 0x72, whole, whole ? 0 : shifts[c.index - 473]);
		}

		// 481..490 (0x47E830): the same for the block +0x70 option word, bits 0..3, 4, 5, 7, 6 and 8
		// (488 is bit 7 and 489 bit 6 in the exe's order). 481 takes the default block's whole word.
		std::uint32_t set_camera_options_70(call& c)
		{
			static constexpr std::uint32_t shifts[] = { 0, 1, 2, 3, 4, 5, 7, 6, 8 }; // 482..490
			bool whole = c.index == 481;
			return set_camera_option_word(c, 0x70, whole, whole ? 0 : shifts[c.index - 482]);
		}

		// 495..497 (0x47EC20): set or clear bit 0x1000 (495), 0x2000 (496) or 0x4000 (497) of the
		// block +0x72 word and, when value == 1, store the vectors straight into the camera object
		// (495 +0x28, 496 +0x34, 497 +0x40 then +0x4C). Args: mode_temp, value, vector [, vector].
		std::uint32_t set_camera_fixed_vector(call& c)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value mode_temp, on, first, second;
			next_arg(c, mode_temp);
			next_arg(c, on);
			next_arg(c, first);
			if(c.index == 497)
				next_arg(c, second);
			live_memory& m = c.vm.memory();
			std::uint32_t cam = camera_object(c.vm, self);
			if(!cam)
				return c.args;
			if(on.as_int() == 1)
			{
				write3(m, cam + (c.index == 495 ? 0x28 : c.index == 496 ? 0x34 : 0x40), vec_of(first));
				if(c.index == 497)
					write3(m, cam + 0x4C, vec_of(second));
			}
			std::uint32_t mask = c.index == 495 ? 0x1000 : c.index == 496 ? 0x2000 : 0x4000;
			set_camera_flags(c.vm, cam, 0x72, mode_temp.as_int(), on.as_int(), mask);
			return c.args;
		}

		// 467 (0x47E200): the camera's target, the super object at block +0x68. Args: mode_temp,
		// mode, actor. mode -1 takes the default block's target, 0 names nobody, anything else the
		// actor's super object (0x4136D0). mode_temp == 1 writes the override block only (after the
		// backup); otherwise the current, spare and override blocks all get it. The exe resets the
		// camera when the target changes (0x413E30, which zeroes the camera object's runtime
		// scratch, compared against the global 0x4B9C14); our carried state lives in camera_state,
		// and a new target that the current block did not already name starts it over.
		// A target set in the override block lasts one frame (444 refills it from the current block),
		// so scripts that want the camera for a while name it every frame; only a lasting change
		// starts the camera over.
		std::uint32_t set_camera_target(call& c)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value mode_temp, mode, who;
			next_arg(c, mode_temp);
			next_arg(c, mode);
			next_arg(c, who);
			live_memory& m = c.vm.memory();
			std::uint32_t cam = camera_object(c.vm, self);
			if(!cam)
				return c.args;
			std::uint32_t target = super_object_value(c.vm, who);
			if(mode.as_int() == -1)
			{
				std::uint32_t at_default = camera_block(c.vm, cam, camera_field::block_default);
				target = at_default ? safe_u32(m, at_default + 0x68) : 0;
			}
			else if(mode.as_int() == 0)
				target = 0;
			std::uint32_t current = camera_block(c.vm, cam, camera_field::block_current);
			std::uint32_t previous = current ? safe_u32(m, current + 0x68) : 0;
			if(mode_temp.as_int() == 1)
				back_up_camera_block(c.vm, cam);
			std::uint32_t written = camera_block(c.vm, cam, mode_temp.as_int() == 1 ? camera_field::block_override : camera_field::block_current);
			if(written)
				m.write<std::uint32_t>(written + 0x68, target);
			if(mode_temp.as_int() != 1)
				for(std::uint32_t which : { camera_field::block_spare, camera_field::block_override })
					if(std::uint32_t block = camera_block(c.vm, cam, which))
						m.write<std::uint32_t>(block + 0x68, target);
			if(previous != target && mode_temp.as_int() != 1)
				c.vm.camera_motion().valid = false;
			return c.args;
		}

		// 468 (0x47E2E0): camera's second target and blend word.
		std::uint32_t set_camera_second_target(call& c)
		{
			auto self = c.vm.target(c.self, true); value temporary, mode, who, weight;
			next_arg(c, temporary); next_arg(c, mode); next_arg(c, who); next_arg(c, weight);
			auto& m = c.vm.memory(); auto cam = camera_object(c.vm, self); if(!cam) return c.args;
			auto current = camera_block(c.vm, cam, camera_field::block_current);
			auto spare = camera_block(c.vm, cam, camera_field::block_spare);
			auto over = camera_block(c.vm, cam, camera_field::block_override);
			if(!current || !spare || !over) return c.args;
			if(m.u8(cam + 0x75) & 2)
			{
				std::memcpy(m.span(current, 0x7c).data(), m.span(spare, 0x7c).data(), 0x7c);
				m.write<std::uint8_t>(cam + 0x75, m.u8(cam + 0x75) & ~2u);
				if(m.u8(cam + 0x74) & 1) std::memcpy(m.span(over, 0x7c).data(), m.span(spare, 0x7c).data(), 0x7c);
			}
			if(temporary.as_int() == 1) back_up_camera_block(c.vm, cam);
			auto target = super_object_value(c.vm, who);
			if(mode.as_int() == -1) { auto def = camera_block(c.vm, cam, camera_field::block_default); target = def ? safe_u32(m, def + 0x68) : 0; }
			else if(mode.as_int() == 0) target = 0;
			m.write((temporary.as_int() == 1 ? over : current) + 0x6c, target);
			if(temporary.as_int() != 1) { m.write(spare + 0x6c, target); m.write(over + 0x6c, target); }
			m.write(cam + 0x58, weight.word());
			return c.args;
		}

		// 159 (0x467CF0): start the camera's eight tracked points at the target's position, each with
		// the small weight 0.03 (camera +0x78 three floats each, +0xD8 the point, +0x138 the weight).
		// The exe only does it when the target's camera object is the main actor's camera; our own
		// solve does not track the eight points yet (docs/formats/camera.md), so this only keeps the
		// data the exe's solver would use up to date.
		std::uint32_t start_camera_points(call& c)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			live_memory& m = c.vm.memory();
			std::uint32_t cam = camera_object(c.vm, self);
			if(!cam || cam != camera_object(c.vm, c.vm.main_actor()))
				return c.args;
			std::uint32_t transform = transform_of(c.vm, self);
			if(!transform || !m.contains(cam + 0x78, 0xC8) || !m.contains(cam + 0x138, 0x20))
				return c.args;
			vec3 at = read3(m, transform + 4);
			for(int i = 0; i < 8; i++)
			{
				std::uint32_t offsets = cam + 0x78 + std::uint32_t(i) * 12;
				write3(m, offsets, { 0, 0, 0 });
				write3(m, offsets + 0x60, at);
				m.write<float>(cam + 0x138 + std::uint32_t(i) * 4, 0.03f);
			}
			return c.args;
		}

		// 491 (0x47EA70): write one entry of the camera's global settings block. index < 0x11 is a
		// float at +0x30 + 4*index, 0x11..0x16 an int16 at +0x52 + 2*index, 0x1E..0x26 a float at
		// +0x08 + 4*index and 0x29..0x2B a float at +0x00 + 4*index. 0x27 sets the bits of int(value)
		// in the option word +0xB0, or clears them and the camera's override flag when bit 1 is set;
		// 0x28 only clears them. 0x2C sets the camera's snap flag (value != 0). Other indices do
		// nothing. Args: index, value.
		std::uint32_t set_camera_setting(call& c)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value index_value, float_value;
			next_arg(c, index_value);
			next_arg(c, float_value);
			std::int32_t index = index_value.as_int();
			float value = float_value.as_float();
			live_memory& m = c.vm.memory();
			interpreter::camera_globals& settings = c.vm.camera();
			auto read_word = [&](std::size_t at) {
				return std::uint16_t(settings.values[at] | settings.values[at + 1] << 8);
			};
			auto write_word = [&](std::size_t at, std::uint16_t word) {
				settings.values[at] = std::uint8_t(word);
				settings.values[at + 1] = std::uint8_t(word >> 8);
			};
			auto write_float = [&](std::size_t at, float f) {
				std::memcpy(&settings.values[at], &f, sizeof(f));
			};
			if(index == 0x27 || index == 0x28)
			{
				std::uint32_t mask = std::uint32_t(std::int32_t(value));
				std::uint16_t word = read_word(0xB0);
				if(index == 0x27 && !(mask & 2))
					write_word(0xB0, std::uint16_t(word | mask));
				else
				{
					if(index == 0x27)
						if(std::uint32_t cam = camera_object(c.vm, self))
							m.write<std::uint8_t>(cam + camera_field::override_active, std::uint8_t(m.u8(cam + camera_field::override_active) & 0xFE));
					write_word(0xB0, std::uint16_t(word & ~mask));
				}
			}
			else if(index >= 0 && index < 0x11)
				write_float(0x30 + 4 * std::size_t(index), value);
			else if(index >= 0x11 && index < 0x17)
				write_word(0x52 + 2 * std::size_t(index), std::uint16_t(std::int32_t(value)));
			else if(index >= 0x1E && index < 0x27)
				write_float(0x08 + 4 * std::size_t(index), value);
			else if(index >= 0x29 && index < 0x2C)
				write_float(4 * std::size_t(index), value);
			else if(index == 0x2C)
				if(std::uint32_t cam = camera_object(c.vm, self))
					m.write<std::uint8_t>(cam + camera_field::snap, value != 0.0f ? 1 : 0);
			return c.args;
		}

		// 492, 493 (0x47EBD0): save the settings block from offset 0x34 on (0x4FF660..0x4FF6DF, 0x80
		// bytes) into the copy, and put it back. The camera model saves once and restores at the end
		// of every frame, so what 491 writes is per-frame scratch.
		std::uint32_t camera_settings_copy(call& c)
		{
			interpreter::camera_globals& settings = c.vm.camera();
			constexpr std::size_t at = 0x34, size = 0x80;
			if(c.index == 492)
				std::memcpy(settings.saved.data() + at, settings.values.data() + at, size);
			else
				std::memcpy(settings.values.data() + at, settings.saved.data() + at, size);
			return c.args;
		}

		// 444 (0x47DA40): commit the camera. The exe backs the current parameter block up into the
		// override one, runs the camera solve (0x485810) and applies its result to the camera's 3D
		// object (0x474420); our engine's camera code does the solve and the mechanics that moves it,
		// so the bookkeeping that touches the blocks is here: the backup, the solve (which reads the
		// override block), and clearing cam+0x74 afterwards.
		std::uint32_t camera_commit(call& c)
		{
			live_memory& m = c.vm.memory();
			if(std::uint32_t cam = camera_object(c.vm, c.self))
			{
				// The file's current block is empty: the game's camera set-up copies the level's
				// defaults into it when the camera object is made (the default block holds the
				// vector, the distances, the speeds). Our loader does not, so do it here once.
				std::uint32_t current = camera_block(c.vm, cam, camera_field::block_current);
				std::uint32_t at_default = camera_block(c.vm, cam, camera_field::block_default);
				if(current && at_default)
				{
					bool empty = true;
					for(std::uint32_t at = 0; at < camera_field::block_size && empty; at += 4)
						empty = m.u32(current + at) == 0;
					if(empty)
						std::memcpy(m.span(current, camera_field::block_size).data(), m.span(at_default, camera_field::block_size).data(), camera_field::block_size);
					// The set-up also aims the main camera at the main actor: the scripts only name
					// other targets for a frame at a time (in the override block, like the portal's
					// 467 while Rayman comes out), and the camera goes back to him after.
					if(!m.u32(current + 0x68) && !c.vm.camera_motion().valid)
						m.write<std::uint32_t>(current + 0x68, c.vm.main_actor());
				}
				back_up_camera_block(c.vm, cam);
				// 0x47DA40: a changed target transform requests another improving
				// search (0x487730). Without this, a tunnel's fitted recovery yaw
				// can survive indefinitely after a camera zone takes over again.
				if(auto block = camera_block(c.vm, cam, camera_field::block_override))
					if(auto target = c.vm.actor_of(m.u32(block + 0x68)))
						if(auto dynamics = m.u32(target + 8))
							if(auto base = m.u32(dynamics); base && (m.u32(base + 0x0C) & 0x01000000))
								m.write<std::uint8_t>(cam + camera_field::snap, 1);
				if(!c.vm.camera_motion().valid)
				{
					// 0x413DB0 initializes this request independently of the
					// one-frame startup snap; 499 consumes it at a scene handoff.
					if(!c.vm.camera_motion().super_object)
						m.write<std::uint8_t>(cam + camera_field::snap, 1);
					// Place an uninitialized camera immediately using the level script's block.
					// 0x4858D2's separate reset is conditional on the executable's 0x500370.
					if(std::uint32_t block = camera_block(c.vm, cam, camera_field::block_override))
						m.write<std::uint16_t>(block + 0x70, std::uint16_t(m.read<std::uint16_t>(block + 0x70) | 5));
				}
				solve_camera(c.vm, c.self);
				m.write<std::uint8_t>(cam + camera_field::override_active, 0);
			}
			return c.args;
		}

		// 499 (0x47EDD0): hold the receiving camera actor's position: cam+0x34 takes that position and bit 0x2000 of
		// the +0x72 word is set (in the override block only). With the snap flag (cam+0x17C) set it
		// is an instant cut instead: the exe backs the block up and runs the camera pipeline right
		// here (the engine's camera code does that), sets bits 0 and 2 of the active block's +0x70
		// and clears the flag.
		std::uint32_t camera_focus(call& c)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			live_memory& m = c.vm.memory();
			std::uint32_t cam = camera_object(c.vm, self);
			if(!cam || !m.contains(cam + camera_field::snap))
				return c.args;
			if(!m.u8(cam + camera_field::snap))
			{
				write3(m, cam + 0x34, position_of(c.vm, self));
				c.vm.camera_motion().focus_pending = true;
				set_camera_flags(c.vm, cam, 0x72, 1, 1, 0x2000);
				return c.args;
			}
			back_up_camera_block(c.vm, cam);
			cut_camera(c.vm, self);
			return c.args;
		}

		// 500 (0x47EF20): restore the current parameter block from the spare one when the spare was
		// saved (cam+0x75 bit 1, which the copy clears), then clear cam+0x60 and cam+0x75 bit 3.
		std::uint32_t restore_camera_parameters(call& c)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			live_memory& m = c.vm.memory();
			std::uint32_t cam = camera_object(c.vm, self);
			if(!cam)
				return c.args;
			if(m.u8(cam + 0x75) & 2)
			{
				std::uint32_t from = camera_block(c.vm, cam, camera_field::block_spare);
				std::uint32_t to = camera_block(c.vm, cam, camera_field::block_current);
				if(from && to)
					std::memcpy(m.span(to, camera_field::block_size).data(), m.span(from, camera_field::block_size).data(), camera_field::block_size);
				m.write<std::uint8_t>(cam + 0x75, std::uint8_t(m.u8(cam + 0x75) & 0xFD));
			}
			m.write<std::uint32_t>(cam + 0x60, 0);
			m.write<std::uint8_t>(cam + 0x75, std::uint8_t(m.u8(cam + 0x75) & 0xF7));
			return c.args;
		}

		// 310 (0x488CB0): the offset point the camera would aim for this frame, without committing it.
		// The exe backs the current block up into the override block, builds the camera context,
		// turns bit 0 of its +0x72 option word on and bit 0x1000 of the current block's off, runs
		// the first two stages of the solve (0x483F90 the wanted position, 0x4840A0 the offset
		// point) and returns that point (context +0xA0, a world position). Nothing is committed. Here the
		// offset-only solve stops after those stages, before obstacle transitions or mechanics
		// parameters change. 0x488CB0 reads the stored target history, and the handler restores
		// the transient camera_state. The temporary 0x1000 clear lets the solve compute the offset.
		std::uint32_t camera_move_vector(call& c, value& out)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			live_memory& m = c.vm.memory();
			out = value::vector(0, 0, 0);
			std::uint32_t cam = camera_object(c.vm, self);
			if(!cam)
				return c.args;
			back_up_camera_block(c.vm, cam);
			std::uint32_t block = camera_block(c.vm, cam, camera_field::block_override);
			std::uint16_t saved = block ? m.read<std::uint16_t>(block + 0x72) : 0;
			if(block)
				m.write<std::uint16_t>(block + 0x72, std::uint16_t((saved | 1) & ~0x1000u));
			camera_state before = c.vm.camera_motion();
			solve_camera(c.vm, self, true);
			out = value_of(c.vm.camera_motion().off);
			c.vm.camera_motion() = before;
			if(block)
				m.write<std::uint16_t>(block + 0x72, saved);
			return c.args;
		}

		// 313 (0x488E20): the current eye, or a recovery candidate when requested.
		std::uint32_t camera_solved_position(call& c, value& out)
		{
			auto self = c.vm.target(c.self, true);
			auto cam = camera_object(c.vm, self);
			auto& m = c.vm.memory();
			out = value_of(position_of(c.vm, self));
			if(cam && m.u8(cam + 0x17C))
			{
				back_up_camera_block(c.vm, cam);
				camera_state saved = c.vm.camera_motion();
				out = value_of(query_camera_position(c.vm, self));
				c.vm.camera_motion() = saved;
			}
			return c.args;
		}

		// 186 (0x479BE0, shared with 187 and 188): the angle between two directions. Both are
		// normalised first. When either is (nearly) zero (below 1e-5 on every axis, 0x49CCE0), 186
		// gives 0 and skips its third argument, 187 (two arguments) gives a cosine of 1. 186 returns degrees, signed by the component of the two directions' cross
		// product that the third argument's low byte names (0 the x axis, 1 y, 2 z; anything else
		// keeps the angle positive). 187 returns the cosine instead. 188 (an axis-angle built with
		// the lookup table at 0x50DB80) is not read, so it is not registered.
		std::uint32_t direction_angle(call& c, value& out)
		{
			value first, second;
			next_arg(c, first);
			next_arg(c, second);
			vec3 a = vec_of(first), b = vec_of(second);
			auto tiny = [](const vec3& v) {
				return std::abs(v[0]) < 1e-5f && std::abs(v[1]) < 1e-5f && std::abs(v[2]) < 1e-5f;
			};
			if(tiny(a) || tiny(b))
			{
				out = value::real(c.index == 187 ? 1.0f : 0.0f);
				// Only 186 has a third argument (the axis) to step over.
				if(c.index == 186) c.args = c.vm.skip(c.args);
				return c.args;
			}
			a = normalised(a);
			b = normalised(b);
			if(c.index == 187)
			{
				out = value::real(std::max(-1.0f, std::min(1.0f, dot(a, b))));
				return c.args;
			}
			float cosine = std::max(-1.0f, std::min(1.0f, dot(a, b)));
			float angle = std::acos(cosine) * 57.29578f;
			value axis;
			next_arg(c, axis);
			float side = 0;
			switch(axis.word() & 0xFF)
			{
			case 0: side = b[1] * a[0] - b[0] * a[1]; break;
			case 1: side = b[2] * a[1] - b[1] * a[2]; break;
			case 2: side = b[0] * a[2] - b[2] * a[0]; break;
			}
			out = value::real(side < 0 ? -angle : angle);
			return c.args;
		}

		// The surface flags of the game material a contact slot names at +0x20 (0x479220: the game
		// material's collide material, its u16 at +2), 0 without one.
		std::uint32_t slot_surface(const live_memory& m, std::uint32_t report, std::uint32_t slot)
		{
			std::uint32_t material = safe_u32(m, report + 8 + slot * 0x28 + 0x20);
			if(material == 0 || material == 0xCDCDCDCD)
				return 0;
			std::uint32_t collide = safe_u32(m, material + 0xC);
			if(collide == 0 || collide == 0xFFFFFFFF || !m.contains(collide + 2, 2))
				return 0;
			return m.read<std::uint16_t>(collide + 2);
		}

		std::uint32_t contact_report(call& c, std::uint32_t self)
		{
			std::uint32_t base = dynamics_base(c, self, 0x10);
			return base ? safe_u32(c.vm.memory(), base + 0x150) : 0;
		}
		std::uint32_t contact_report(call& c) { return contact_report(c, c.vm.target(c.self, true)); }

		// 67 (0x48A950 case 0x43 -> 0x489800/0x4897B0): the ground under the actor (its contact
		// report's slot 1, +0x50) has every surface flag of the mask. No report, an empty report
		// (+4 zero) or no ground material: false.
		std::uint32_t ground_surface(call& c, bool& result)
		{
			value mask;
			next_arg(c, mask);
			result = false;
			live_memory& m = c.vm.memory();
			std::uint32_t report = contact_report(c);
			if(!report || !m.contains(report, 0x58) || !m.u32(report + 4))
				return c.args;
			std::uint32_t material = m.u32(report + 0x50);
			if(!material || material == 0xCDCDCDCD || !m.contains(material + 0xC, 4))
				return c.args;
			std::uint32_t collide = m.u32(material + 0xC);
			if(collide == 0xFFFFFFFF || !collide || !m.contains(collide + 2, 2))
				return c.args;
			const auto wanted = std::uint16_t(mask.as_int());
			result = (m.read<std::uint16_t>(collide + 2) & wanted) == wanted;
			return c.args;
		}

		// 190 (0x4785B0, shared with 189): one of the six normals of the actor's contact report
		// (dynamics base +0x150 points at it; 0x482E20): argument 0..5 picks the 0x28-byte entry,
		// and its vector at +4 comes back (entry 1 is the ground, 2 a wall). Any other argument
		// gives a zero vector.
		std::uint32_t contact_normal(call& c, value& out)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value which;
			next_arg(c, which);
			live_memory& m = c.vm.memory();
			std::uint32_t base = dynamics_base(c, self, 0x10);
			std::uint32_t report = base ? safe_u32(m, base + 0x150) : 0;
			std::int32_t n = which.as_int();
			vec3 normal{};
			if(report && n >= 0 && n <= 5 && m.contains(report + 0xC + std::uint32_t(n) * 0x28, 12))
				normal = read3(m, report + 0xC + std::uint32_t(n) * 0x28);
			out = value_of(normal);
			return c.args;
		}

		// The contact word's bits and the slot each one stands for (0x4785B0, 0x479260): 0x1 slot
		// 1, 0x4 slot 2, 0x40 slot 4, 0x10 slot 5 and 0x10000 slot 3; a word of 0 means slot 0.
		// Bit 0x2 has no slot of its own.
		const std::pair<std::uint32_t, std::uint32_t> contact_slots[] = { { 0x10000, 3 }, { 0x1, 1 }, { 0x4, 2 }, { 0x40, 4 }, { 0x10, 5 } };

		// The slots the contact word at +4 names, as a 6-bit set (bit 0 = slot 0).
		std::uint32_t contact_slot_mask(call& c, std::uint32_t report)
		{
			if(!report)
				return 0;
			std::uint32_t word = safe_u32(c.vm.memory(), report + 4);
			if(word == 0)
				return 1;
			std::uint32_t mask = 0;
			for(auto [bit, slot] : contact_slots)
				if(word & bit)
					mask |= 1u << slot;
			return mask;
		}

		// 191 (0x479260, case 0xBF): the point the actor's contact was made at: slot 0's +0x10
		// (a zero vector when it has none).
		std::uint32_t contact_point(call& c, value& out)
		{
			std::uint32_t report = contact_report(c);
			live_memory& m = c.vm.memory();
			vec3 point{};
			if(report && m.contains(report + 8 + 0x10, 12))
				point = read3(m, report + 8 + 0x10);
			out = value_of(point);
			return c.args;
		}

		// 189 (0x4785B0): the sum of the normals of the slots the contact word names, made unit (a
		// zero vector when there are no contacts). Here the word's 0x10000 bits test slot 3, at
		// report +0x80.
		std::uint32_t contact_sum_normal(call& c, value& out)
		{
			live_memory& m = c.vm.memory();
			std::uint32_t report = contact_report(c);
			vec3 sum{};
			std::uint32_t mask = contact_slot_mask(c, report);
			for(std::uint32_t slot = 0; slot < 6; slot++)
				if((mask >> slot) & 1 && m.contains(report + 0xC + slot * 0x28, 12))
				{
					vec3 n = read3(m, report + 0xC + slot * 0x28);
					sum = { sum[0] + n[0], sum[1] + n[1], sum[2] + n[2] };
				}
			out = value_of(normalised(sum));
			return c.args;
		}

		// 192 (0x479260, case 0xC0): the point of contact slot 0..5 (its +0x10); any other number
		// gives a zero vector.
		std::uint32_t contact_slot_point(call& c, value& out)
		{
			std::uint32_t report = contact_report(c); // 0x479260 takes the target before the slot
			value which;
			next_arg(c, which);
			live_memory& m = c.vm.memory();
			std::int32_t n = which.as_int();
			vec3 point{};
			if(report && n >= 0 && n <= 5 && m.contains(report + 8 + std::uint32_t(n) * 0x28 + 0x10, 12))
				point = read3(m, report + 8 + std::uint32_t(n) * 0x28 + 0x10);
			out = value_of(point);
			return c.args;
		}

		// 198, 199 (0x479720): cast the segment from a point along a vector (its length included);
		// 198 gives the point it first meets, 199 that surface's normal, both zero when it meets
		// nothing. The third argument picks what it is cast against (0x474780): 0 the level, 1 the
		// actors, 2 both. 0x48E820 tests all surface materials, unlike the camera's solid cast.
		// Actors require custom bit 0x10 and standard game +0x29 bit 4. Rayman's water macro
		// casts down through his body's height under the surface: ground there means shallow water,
		// none means he swims.
		std::uint32_t cast_segment(call& c, value& out)
		{
			value from, along, mode, mask;
			next_arg(c, from);
			next_arg(c, along);
			next_arg(c, mode);
			// 201 (0x479910): the hit point, only on surfaces carrying one of the mask's collide flags.
			if(c.index == 201)
				next_arg(c, mask);
			vec3 result{};
			const vec3 start = { from.component(0), from.component(1), from.component(2) };
			const vec3 end = { start[0] + along.component(0), start[1] + along.component(1), start[2] + along.component(2) };
			const auto flags = c.index == 201 ? std::uint16_t(mask.as_int()) : std::uint16_t(0);
			std::optional<world_collision::segment_hit> best;
			if(mode.as_int() != 1)
			{
				best = c.vm.world().first_hit(start, end, flags, true, c.vm.cast_ignore_mask | 1);
			}
			if(mode.as_int() != 0)
			{
				const auto self = c.vm.target(c.self, false); // no "actor:" target here (table flag 0)
				world_collision actors(actor_collision_triangles(c.vm, self, &end, true, &start), true);
				if(auto hit = actors.first_hit(start, end, flags, true); hit && (!best || length(sub(hit->point, start)) < length(sub(best->point, start)))) best = hit;
			}
			if(best) result = c.index == 199 ? best->normal : best->point;
			out = value_of(result);
			c.vm.cast_ignore_mask = 0x40;
			return c.args;
		}

		// 80 (0x48B380): the dynamics lost what it was holding on to (end flag 0x10000, set by the wall
		// resolver 0x43A260 when no wall it can hold is left), read and cleared.
		std::uint32_t lost_support(call& c, bool& result)
		{
			result = false;
			std::uint32_t base = dynamics_base(c, c.vm.target(c.self, true), 0x10);
			if(!base)
				return c.args;
			live_memory& m = c.vm.memory();
			std::uint32_t end = m.u32(base + 0xC);
			m.write<std::uint32_t>(base + 0xC, end & ~0x10000u);
			result = (end & 0x10000) != 0;
			return c.args;
		}

		// The first element of zone n (from 1) of an actor's kind list, as 166..168 and 175..177
		// read it: the zone's vertices, the element's kind and its first entry.
		struct zone_element
		{
			std::uint32_t vertices = 0;
			std::int16_t kind = 0;
			std::uint32_t entries = 0;
		};
		zone_element first_zone_element(call& c, std::uint32_t kind)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value n;
			next_arg(c, n);
			live_memory& m = c.vm.memory();
			std::uint32_t set = collision_set(c.vm, self);
			std::int16_t index = std::int16_t(n.word());
			std::uint32_t zone = index >= 1 ? zone_at(c.vm, set, kind, std::uint32_t(index - 1)) : 0;
			if(!zone || !m.contains(zone, 0x30))
				return {};
			std::uint32_t kinds = safe_u32(m, zone + 0x10);
			std::uint32_t data = safe_u32(m, zone + 0x14);
			std::uint32_t element = data ? safe_u32(m, data) : 0;
			return { safe_u32(m, zone), kinds ? safe_i16(m, kinds) : std::int16_t(0), element ? safe_u32(m, element) : 0 };
		}

		// 166..168 (0x4754D0): where zone n of the kind-1, kind-2 or kind-0 list sits in the actor's
		// own axes: its vertex 0 when the first element is spheres (kinds 5, 7), the first box's
		// first corner when it is boxes (8, 9); otherwise the result is left alone (zero here).
		std::uint32_t zone_position(call& c, value& out)
		{
			static constexpr std::uint32_t kinds[] = { 1, 2, 0 };
			zone_element e = first_zone_element(c, kinds[c.index - 166]);
			live_memory& m = c.vm.memory();
			vec3 p{};
			if((e.kind == 5 || e.kind == 7) && e.vertices && m.contains(e.vertices, 12))
				p = read3(m, e.vertices);
			else if((e.kind == 8 || e.kind == 9) && e.entries && e.vertices)
			{
				std::uint32_t corner = e.vertices + std::uint32_t(safe_i16(m, e.entries)) * 12;
				if(m.contains(corner, 12))
					p = read3(m, corner);
			}
			out = value_of(p);
			return c.args;
		}

		// 175..177 (0x474D40): the size of that zone: the first sphere's radius on all three axes
		// (kind 7), or the first box's corner-to-corner extent (kind 8); anything else is zero.
		// Rayman's jump reflex swims once the water is above position + 166(1) + 175(1), the top of
		// his body zone (his reflex 3).
		std::uint32_t zone_size(call& c, value& out)
		{
			static constexpr std::uint32_t kinds[] = { 1, 2, 0 };
			zone_element e = first_zone_element(c, kinds[c.index - 175]);
			live_memory& m = c.vm.memory();
			vec3 size{};
			if(e.kind == 7 && e.entries)
			{
				float r = safe_f32(m, e.entries);
				size = { r, r, r };
			}
			else if(e.kind == 8 && e.entries && e.vertices)
			{
				std::uint32_t a = e.vertices + std::uint32_t(safe_i16(m, e.entries)) * 12;
				std::uint32_t b = e.vertices + std::uint32_t(safe_i16(m, e.entries + 2)) * 12;
				if(m.contains(a, 12) && m.contains(b, 12))
				{
					vec3 va = read3(m, a), vb = read3(m, b);
					size = { std::abs(va[0] - vb[0]), std::abs(va[1] - vb[1]), std::abs(va[2] - vb[2]) };
				}
			}
			out = value_of(size);
			return c.args;
		}

		// 193 (0x479260, case 0xC1): the contact point of slot 1 (the ground: its point at
		// report+0x40, material +0x50), but only when that surface takes bit 2 of its collide flags
		// (0x479220 and 0x42DB40; the grabbable ones); otherwise a zero vector.
		std::uint32_t contact_grab_point(call& c, value& out)
		{
			live_memory& m = c.vm.memory();
			std::uint32_t report = contact_report(c);
			vec3 point{};
			if(report && (slot_surface(m, report, 1) & 0x4) && m.contains(report + 0x40, 12))
				point = read3(m, report + 0x40);
			out = value_of(point);
			return c.args;
		}

		// 196, 197 (0x479260): the surface flags of the actor's contacts. 197: of slot 0..5 (any
		// other gives 0). 196: of every slot its contact word names, together (bit 0x1 ground, 0x4
		// slot 2, 0x10000 slot 3, 0x40 slot 4, 0x10 slot 5; a word of 0 means slot 0).
		std::uint32_t contact_surface(call& c, value& out)
		{
			std::uint32_t report = contact_report(c); // 0x479260 takes the target before the slot
			value which;
			if(c.index == 197)
				next_arg(c, which);
			live_memory& m = c.vm.memory();
			std::uint32_t bits = 0;
			if(report && c.index == 197)
			{
				std::int32_t n = which.as_int();
				if(n >= 0 && n <= 5)
					bits = slot_surface(m, report, std::uint32_t(n));
			}
			else if(report)
			{
				std::uint32_t word = safe_u32(m, report + 4);
				const std::pair<std::uint32_t, std::uint32_t> slots[] = { { 0x10000, 3 }, { 0x1, 1 }, { 0x4, 2 }, { 0x40, 4 }, { 0x10, 5 } };
				for(auto [bit, slot] : slots)
					if(word & bit)
						bits |= slot_surface(m, report, slot);
				if(word == 0)
					bits |= slot_surface(m, report, 0);
			}
			out = value::of(value_type::mask, bits);
			return c.args;
		}

		// 61..64 (0x48B000): the surface of a contact has every bit of the mask. 61: any contact
		// (slot 0), 62: slot 2 (word bit 0x4), 63: the ground (slot 1, bit 0x1), 64: slot 5 (bit
		// 0x10). False without that contact.
		std::uint32_t contact_has_surface(call& c, bool& result)
		{
			value mask;
			next_arg(c, mask);
			result = false;
			std::uint32_t report = contact_report(c, c.self); // 0x48B000 takes no "actor:" target (flag 0)
			if(!report)
				return c.args;
			std::uint32_t word = safe_u32(c.vm.memory(), report + 4);
			const std::uint32_t need[] = { 0, 0x4, 0x1, 0x10 }, slot[] = { 0, 2, 1, 5 };
			std::size_t k = std::size_t(c.index - 61);
			if(k > 3 || (k == 0 ? word == 0 : (word & need[k]) == 0))
				return c.args;
			std::uint32_t want = mask.word() & 0xFFFF;
			result = want != 0 && (slot_surface(c.vm.memory(), report, slot[k]) & want) == want;
			return c.args;
		}

		// 3 (0x47B6C0): distance between the actors' positions (far away when there's no other).
		std::uint32_t distance_to(call& c, value& out)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value other;
			next_arg(c, other);
			std::uint32_t them = c.vm.super_object_of(actor_value(c.vm, other));
			out = value::real(them ? length(sub(position_of(c.vm, self), position_of(c.vm, them))) : 3.4028234e38f);
			return c.args;
		}

		// 2, 4..9, 11..17 (0x47B8D0): where another actor is, seen from it: the offset from it to us
		// in its own axes, as one component, the length of two, or (2) the angle in degrees between
		// our forward and the direction to it, in the horizontal plane. 11..16 use the bounding
		// sphere centres. 17: distance to a waypoint.
		std::uint32_t relative(call& c, value& out)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value other;
			next_arg(c, other);
			live_memory& m = c.vm.memory();
			if(c.index == 17)
			{
				std::uint32_t w = other.word();
				out = value::real(w && m.contains(w, 0x14) ? length(sub(position_of(c.vm, self), waypoint_position(m, w))) : 3.4028234e38f);
				return c.args;
			}
			std::uint32_t them = c.vm.super_object_of(actor_value(c.vm, other));
			if(!them)
			{
				out = value::real(3.4028234e38f);
				return c.args;
			}
			bool centres = c.index >= 11;
			vec3 v = centres ? sub(centre(c.vm, self), centre(c.vm, them)) : sub(position_of(c.vm, self), position_of(c.vm, them));
			if(c.index == 2)
			{
				vec3 forward = axis_of(c.vm, self, 1);
				float heading = std::atan2(-forward[1], -forward[0]);
				float towards = std::atan2(-v[1], -v[0]);
				float d = towards - heading;
				constexpr float pi = 3.14159265f;
				while(d > pi)
					d -= 2 * pi;
				while(d < -pi)
					d += 2 * pi;
				out = value::real(d * 57.29578f);
				return c.args;
			}
			vec3 l = to_local(c.vm, them, v);
			switch(centres ? c.index - 7 : c.index)
			{
			case 4: out = value::real(l[0]); break;
			case 5: out = value::real(l[1]); break;
			case 6: out = value::real(l[2]); break;
			case 7: out = value::real(std::sqrt(l[0] * l[0] + l[1] * l[1])); break;
			case 8: out = value::real(std::sqrt(l[0] * l[0] + l[2] * l[2])); break;
			case 9: out = value::real(std::sqrt(l[1] * l[1] + l[2] * l[2])); break;
			}
			return c.args;
		}

		// 21..30, 32..35 (0x47BDC0): maths on floats.
		std::uint32_t float_math(call& c, value& out)
		{
			value a;
			next_arg(c, a);
			float x = a.as_float();
			auto more = [&] {
				value v;
				next_arg(c, v);
				return v.as_float();
			};
			switch(c.index)
			{
			case 21: out = value::real(x); break;
			case 22: out = value::real(std::sin(x * 0.0174533f)); break;
			case 23: out = value::real(std::cos(x * 0.0174533f)); break;
			case 24: out = value::real(x * x); break;
			case 25: out = value::real(std::sqrt(std::max(x, 0.0f))); break;
			case 26:
			{
				// The game reads a table of pre-made random numbers; any uniform source does.
				float y = more();
				static std::uint32_t seed = 12345;
				seed = seed * 1664525u + 1013904223u;
				out = value::real(x + (y - x) * float(seed >> 8) / float(1 << 24));
				break;
			}
			case 27: out = value::real(std::min(x, more())); break;
			case 28: out = value::real(std::max(x, more())); break;
			case 29: out = value::real(x * 0.0174533f); break;
			case 30: out = value::real(x * 57.29578f); break;
			case 32:
			{
				float lo = more(), hi = more();
				out = value::real(std::clamp(x, lo, std::max(lo, hi)));
				break;
			}
			case 33: out = value::real(x > 0 ? 1.0f : x < 0 ? -1.0f : 0.0f); break;
			case 34: out = value::real(x * x * x); break;
			case 35:
			{
				float lo = more(), hi = more(), span = hi - lo;
				if(span > 0)
				{
					while(x >= hi)
						x -= span;
					while(x < lo)
						x += span;
				}
				out = value::real(x);
				break;
			}
			}
			return c.args;
		}

		// 51, 53 (0x47C1A0): the reverse of 52/54: a vector given in the actor's own axes, put back
		// in the world (v.x times its X axis, plus v.y times Y, plus v.z times Z; the axes as they
		// are, not made unit). Its three words are read as a vector, and the answer is one.
		std::uint32_t along_axes(call& c, value& out)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value v;
			next_arg(c, v);
			out = value_of(from_local(c.vm, self, vec_of(v)));
			return c.args;
		}

		// 52, 54 (0x47C250): a vector against the actor's axes (x = X axis . v, ...).
		std::uint32_t against_axes(call& c, value& out)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value v;
			next_arg(c, v);
			out = value_of(to_local(c.vm, self, vec_of(v)));
			return c.args;
		}

		// 60, 61 (0x47CAF0): the game clock, and how far it is from a time (no sign).
		std::uint32_t clock_function(call& c, value& out)
		{
			std::uint32_t now = c.vm.clock();
			if(c.index == 60)
			{
				out = value::integer(std::int32_t(now));
				return c.args;
			}
			value then;
			next_arg(c, then);
			std::uint32_t t = std::uint32_t(then.as_int());
			out = value::integer(std::int32_t(now >= t ? now - t : t - now));
			return c.args;
		}

		// 149 (0x4784F0): dot product.
		std::uint32_t dot_product(call& c, value& out)
		{
			value a, b;
			next_arg(c, a);
			next_arg(c, b);
			out = value::real(dot(vec_of(a), vec_of(b)));
			return c.args;
		}

		// 209 (0x479AC0): a vector bounced off a surface: v - 2(v . n)n, and that scaled by the
		// third argument (1 for a plain reflection). n is used as given, not made unit; the scale
		// counts as an integer when it isn't a real.
		std::uint32_t reflect(call& c, value& out)
		{
			value v, n, scale;
			next_arg(c, v);
			next_arg(c, n);
			next_arg(c, scale);
			vec3 a = vec_of(v), b = vec_of(n);
			float twice = dot(a, b) * -2.0f, s = scale.as_float();
			out = value::vector((twice * b[0] + a[0]) * s, (twice * b[1] + a[1]) * s, (twice * b[2] + a[2]) * s);
			return c.args;
		}

		// 162, 164, 165 (0x478AA0): the actor's scale, X axis, Z axis (up: (0,0,1) when dynamics
		// flag 0x08 is set, not handled yet).
		std::uint32_t matrix_vector(call& c, value& out)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			live_memory& m = c.vm.memory();
			std::uint32_t t = transform_of(c.vm, self);
			if(!t)
			{
				out = value::vector(0, 0, 0);
				return c.args;
			}
			switch(c.index)
			{
			case 162:
				out = value::vector(length(read3(m, t + 0x34)), length(read3(m, t + 0x40)), length(read3(m, t + 0x4C)));
				break;
			case 164: out = value_of(read3(m, t + 0x10)); break;
			case 165: out = value_of(read3(m, t + 0x28)); break;
			}
			return c.args;
		}

		vec3 channel_axis(const affine& frame, unsigned column)
		{
			return {frame.m[0][column], frame.m[1][column], frame.m[2][column]};
		}

		// 210..213 (0x478AA0): world position, local position, local scale and -Y
		// direction (local or world). A missing part uses the actor and 255 returns zero.
		std::uint32_t channel_position(call& c, value& out)
		{
			std::uint32_t so = c.vm.target(c.self, true);
			value channel;
			next_arg(c, channel);
			std::uint32_t index = channel.word() & 0xFF;
			out = value::vector(0, 0, 0);
			if(index == 0xFF) return c.index == 213 ? c.vm.skip(c.args) : c.args;
			value world;
			if(c.index == 213) next_arg(c, world);
			const bool local = c.index == 211 || c.index == 212 || (c.index == 213 && world.word() == 0);
			live_memory& m = c.vm.memory();
			std::uint32_t actor = c.vm.actor_of(so);
			std::uint32_t data = actor ? safe_u32(m, actor) : 0;
			std::uint32_t table = data ? safe_u32(m, data + 0x90) : 0;
			std::uint32_t part = table ? safe_u32(m, table + index * 20) : 0;
			if(!table)
				if(const auto posed = c.vm.posed_part(so, std::int16_t(index)))
				{
					const affine& frame = local ? posed->sample.local : posed->world;
					if(c.index == 210 || c.index == 211) out = value_of(channel_axis(frame, 3));
					else if(c.index == 212)
						out = value::vector(length(channel_axis(frame, 0)), length(channel_axis(frame, 1)), length(channel_axis(frame, 2)));
					else
					{
						const auto y = normalised(channel_axis(frame, 1));
						out = value::vector(-y[0], -y[1], -y[2]);
					}
					return c.args;
				}
			if(part) so = part;
			std::uint32_t transform = so ? safe_u32(m, so + (local ? 0x20 : 0x24)) : 0;
			if(transform && m.contains(transform, 0x58))
			{
				if(c.index == 210 || c.index == 211) out = value_of(read3(m, transform + 4));
				else if(c.index == 212)
				{
					if(m.u32(transform) < 4) out = value::vector(1, 1, 1);
					else
					{
						vec3 scales{};
						for(unsigned row = 0; row < 3; ++row)
						{
							vec3 combined = read3(m, transform + 0x34 + row * 12), local{};
							for(unsigned axis = 0; axis < 3; ++axis) local[axis] = dot(combined, read3(m, transform + 0x10 + axis * 12));
							scales[row] = length(local);
						}
						out = value_of(scales);
					}
				}
				else
				{
					vec3 y = read3(m, transform + 0x1C);
					out = value::vector(-y[0], -y[1], -y[2]);
				}
			}
			return c.args;
		}

		// 66 (0x472F90): the executable's procedure does nothing and consumes no arguments.
		std::uint32_t empty_procedure(call& c) { return c.args; }

		// 180..185 (0x47C350): vector maths: project, mix, mix (frame-rate scaled, the same at our
		// fixed 60 per second), scale, length, rotate about an axis.
		std::uint32_t vector_ops(call& c, value& out)
		{
			value a;
			next_arg(c, a);
			vec3 va = vec_of(a);
			switch(c.index)
			{
			case 180:
			{
				value b;
				next_arg(c, b);
				vec3 vb = vec_of(b);
				if(length(vb) < 1e-9f)
				{
					out = a;
					break;
				}
				vec3 n = normalised(vb);
				float d = dot(va, n);
				out = value::vector(n[0] * d, n[1] * d, n[2] * d);
				break;
			}
			case 181: case 182:
			{
				value t, b;
				next_arg(c, t);
				next_arg(c, b);
				vec3 vc = vec_of(b);
				float f = t.as_float();
				out = value::vector(vc[0] + (va[0] - vc[0]) * f, vc[1] + (va[1] - vc[1]) * f, vc[2] + (va[2] - vc[2]) * f);
				break;
			}
			case 183:
			{
				value s;
				next_arg(c, s);
				float f = s.as_float();
				out = value::vector(va[0] * f, va[1] * f, va[2] * f);
				break;
			}
			case 184: out = value::real(length(va)); break;
			case 185:
			{
				value degrees;
				next_arg(c, degrees);
				if(degrees.as_float() == 0)
				{
					c.args = c.vm.skip(c.args);
					out = a;
					break;
				}
				value axis;
				next_arg(c, axis);
				// Rodrigues' rotation by +angle, counterclockwise about the axis: the exe builds the
				// quaternion from -angle/2 (0x47C350 case 0xB9), but multiplies the vector by its matrix
				// from the left (row vector), the inverse rotation. Rayman's slide checks it: with
				// var67 = +44 his body ends up 44 degrees counterclockwise of his speed (live log).
				vec3 k = normalised(vec_of(axis));
				float angle = degrees.as_float() * 0.0174533f, cs = std::cos(angle), sn = std::sin(angle);
				vec3 kxv = cross(k, va);
				float kv = dot(k, va);
				out = value::vector(va[0] * cs + kxv[0] * sn + k[0] * kv * (1 - cs), va[1] * cs + kxv[1] * sn + k[1] * kv * (1 - cs),
					va[2] * cs + kxv[2] * sn + k[2] * kv * (1 - cs));
				break;
			}
			}
			return c.args;
		}

		// 240 (0x47A3E0): the nearest actor above this one in the scene (what it is attached to).
		std::uint32_t parent_actor(call& c, value& out)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			live_memory& m = c.vm.memory();
			out = value::of(value_type::actor, 0);
			for(std::uint32_t so = self ? m.u32(self + 0x1C) : 0; so && m.contains(so, 8); so = m.u32(so + 0x1C))
			{
				if(m.u32(so) == 2)
				{
					out = value::of(value_type::actor, m.u32(so + 4));
					break;
				}
			}
			return c.args;
		}

		// 66 (0x47CC30 case 0x42): create an actor from a template (Rayman's shot), placed at the
		// point with no rotation, made by the running actor. Returns the new actor, or none when the
		// pool is full (generated.h).
		std::uint32_t generate_actor(call& c, value& out)
		{
			value model, at;
			next_arg(c, model);
			next_arg(c, at);
			out = value::of(value_type::actor, 0);
			std::uint32_t actor = actor_value(c.vm, model);
			std::uint32_t so = c.vm.generated().create(c.vm.memory(), actor, c.self,
				{ at.component(0), at.component(1), at.component(2) }, c.vm.clock());
			if(!so)
				return c.args;
			c.vm.initialize_generated_sector(so, c.self);
			c.vm.restore(so);
			out = value::of(value_type::actor, c.vm.actor_of(so));
			return c.args;
		}

		// 67 (0x47CC30 case 0x43 -> 0x40C2A0): how many generated actors that actor made are alive.
		std::uint32_t generated_count(call& c, value& out)
		{
			value who;
			next_arg(c, who);
			std::uint32_t creator = c.vm.super_object_of(actor_value(c.vm, who));
			out = value::integer(creator ? std::int32_t(c.vm.generated().count(creator)) : 0);
			return c.args;
		}

		// Lists of actors in a variable buffer (0x483120 and its neighbours): u8 count, u8 capacity,
		// then the super objects, 4 bytes each.
		namespace actor_list
		{
			constexpr std::uint32_t count = 0, capacity = 1, entries = 4;
		}

		// 41 (0x48A6F0 case 0x29): the list is empty.
		std::uint32_t list_empty(call& c, bool& result)
		{
			value list;
			next_arg(c, list);
			live_memory& m = c.vm.memory();
			result = !list.word() || !m.contains(list.word(), 4) || m.u8(list.word() + actor_list::count) == 0;
			return c.args;
		}

		// 49 (0x47CB40 case 0x31): how many the list holds. 50 (case 0x32, 0x4838F0): the actor at
		// an index (255: the last), or none.
		std::uint32_t list_function(call& c, value& out)
		{
			value list;
			next_arg(c, list);
			live_memory& m = c.vm.memory();
			std::uint32_t at = list.word();
			std::uint8_t count = at && m.contains(at, 4) ? m.u8(at + actor_list::count) : 0;
			if(c.index == 49)
			{
				out = value::integer(count);
				return c.args;
			}
			value which;
			next_arg(c, which);
			std::uint8_t i = std::uint8_t(which.as_int());
			out = value::of(value_type::actor, 0);
			if(!count || (i >= count && i != 0xFF))
				return c.args;
			std::uint32_t so = m.u32(at + actor_list::entries + 4u * (i == 0xFF ? count - 1u : i));
			out = value::of(value_type::actor, c.vm.actor_of(so));
			return c.args;
		}

		// One sphere or box of a zone (element kinds 7 and 8, 0x48EE70), in its owner's axes, with
		// the game material that says what it is for.
		struct touch_shape
		{
			int kind = 0;   // 7 sphere (centre a, radius), 8 box (corners a and b)
			vec3 a{}, b{};
			float radius = 0;
			std::uint32_t material = 0;
		};

		std::vector<touch_shape> touch_shapes(live_memory& m, std::uint32_t zone)
		{
			std::vector<touch_shape> shapes;
			if(!zone || !m.contains(zone, 0x30))
				return shapes;
			std::uint32_t vertices = safe_u32(m, zone);
			std::uint32_t kinds = safe_u32(m, zone + 0x10);
			std::uint32_t data = safe_u32(m, zone + 0x14);
			for(std::uint32_t i = 0; i < safe_u16(m, zone + 0x2E); i++)
			{
				int kind = safe_i16(m, kinds + i * 2);
				std::uint32_t element = kind == 7 || kind == 8 ? safe_u32(m, data + i * 4) : 0;
				std::uint32_t entries = element ? safe_u32(m, element) : 0;
				for(std::uint32_t j = 0; entries && j < safe_u16(m, element + 4); j++)
				{
					// Spheres: radius, material, u16 vertex. Boxes: u16 two vertices, material.
					std::uint32_t e = entries + j * (kind == 7 ? 12 : 8);
					int first = safe_i16(m, e + (kind == 7 ? 8 : 0));
					int second = kind == 8 ? safe_i16(m, e + 2) : first;
					if(!vertices || first < 0 || second < 0 || !m.contains(vertices + first * 12, 12) || !m.contains(vertices + second * 12, 12))
						continue;
					touch_shape s;
					s.kind = kind;
					s.a = read3(m, vertices + first * 12);
					s.b = read3(m, vertices + second * 12);
					s.radius = kind == 7 ? safe_f32(m, e) : 0.0f;
					s.material = safe_u32(m, e + 4);
					shapes.push_back(s);
				}
			}
			return shapes;
		}

		// 0x444800: apply a point transform. Type 1 is identity, 2 translation only,
		// 3 rotation (+0x10), 4 rotation/scale (+0x34).
		vec3 touch_world(live_memory& m, std::uint32_t t, const vec3& p)
		{
			if(!t || !m.contains(t, 0x58))
				return p;
			if(m.u32(t) == 1) return p;
			vec3 out = read3(m, t + 4);
			if(m.u32(t) == 2) return {out[0] + p[0], out[1] + p[1], out[2] + p[2]};
			const std::uint32_t axes = m.u32(t) == 3 ? 0x10 : 0x34;
			for(int i = 0; i < 3; i++)
			{
				vec3 axis = read3(m, t + axes + std::uint32_t(i) * 12);
				for(int j = 0; j < 3; j++)
					out[std::size_t(j)] += p[std::size_t(i)] * axis[std::size_t(j)];
			}
			return out;
		}

		// 0x476880: only the first element supplies the centre. 0x40C7C0 tests all the zone's
		// materials before that: the qualifying material need not belong to that first element.
		bool zone_centre(live_memory& m, std::uint32_t zone, std::uint16_t mask, vec3& centre)
		{
			if(!zone)
				return false;
			std::uint32_t kinds = safe_u32(m, zone + 0x10);
			int first_kind = kinds ? safe_i16(m, kinds) : 0;
			if(first_kind != 7 && first_kind != 8)
				return false;
			bool matches = mask == 0;
			std::uint32_t elements = safe_u32(m, zone + 0x14);
			for(std::uint32_t i = 0; !matches && i < safe_u16(m, zone + 0x2E); i++)
			{
				int kind = safe_i16(m, kinds + i * 2);
				std::uint32_t element = safe_u32(m, elements + i * 4);
				auto material_matches = [&](std::uint32_t material) {
					std::uint32_t collide = material && material != 0xFFFFFFFF ? safe_u32(m, material + 0xC) : 0;
					return collide && collide != 0xFFFFFFFF && (safe_u16(m, collide + 2) & mask) == mask;
				};
				// 0x41E360/0x41E5F0: triangle and single-sphere materials. The other layouts
				// are 0x41E790 (sphere array), 0x41EA50 (boxes), 0x41EE00 (capsules).
				if(kind == 1 || kind == 5)
					matches = material_matches(safe_u32(m, element + (kind == 1 ? 0 : 8)));
				else if(kind == 7 || kind == 8 || kind == 9)
					for(std::uint32_t j = 0; !matches && j < safe_u16(m, element + 4); j++)
						matches = material_matches(safe_u32(m, safe_u32(m, element) + j * (kind == 8 ? 8 : 12) + (kind == 9 ? 8 : 4)));
			}
			if(!matches)
				return false;
			auto shapes = touch_shapes(m, zone);
			if(shapes.empty())
				return false;
			const touch_shape& first = shapes.front();
			centre = first.a;
			if(first_kind == 8)
				for(std::size_t axis = 0; axis < 3; axis++)
					centre[axis] = (first.a[axis] + first.b[axis]) * 0.5f;
			return true;
		}

		// 0x476630: active kind-2 zones first, then visible collision-bearing parts. The search
		// asks for world space; function 154 asks for an offset to feed through function 53.
		vec3 target_centre(interpreter& vm, std::uint32_t so, std::uint16_t mask, bool world)
		{
			live_memory& m = vm.memory();
			std::uint32_t transform = transform_of(vm, so);
			vec3 origin = position_of(vm, so), centre{};
			std::uint32_t set = collision_set(vm, so);
			std::uint32_t head = set ? safe_u32(m, set + 4) : 0;
			for(std::uint32_t i = 0; head && i < safe_u32(m, head + 8); i++)
				if(zone_centre(m, find_zone(vm, so, 2, i), mask, centre))
				{
					vec3 point = touch_world(m, transform, centre);
					if(world)
						return point;
					if(!transform || safe_u32(m, transform) < 4)
						return centre;
					return basis_coordinates(sub(point, origin), axis_of(vm, so, 0), axis_of(vm, so, 1), axis_of(vm, so, 2));
				}
			std::uint32_t actor = vm.actor_of(so);
			std::uint32_t data = actor ? safe_u32(m, actor) : 0;
			std::uint32_t link = data ? safe_u32(m, data + 0x98) : 0;
			std::set<std::uint32_t> seen;
			while(link && seen.insert(link).second)
			{
				std::uint32_t part = safe_u32(m, link);
				if(part && (m.u8(part) & 0x18) && !(m.u8(part + 0x30) & 2))
				{
					std::uint32_t object = safe_u32(m, part + 4);
					std::uint32_t physical = object ? safe_u32(m, object + 4) : 0;
					std::uint32_t zone = physical ? safe_u32(m, physical + 8) : 0;
					if(zone_centre(m, zone, mask, centre))
					{
						vec3 point = touch_world(m, safe_u32(m, part + 0x24), centre);
						if(world)
							return point;
						if(!transform)
							return sub(point, origin);
						// Part fallback uses the inverse full actor transform (0x444D60).
						return basis_coordinates(sub(point, origin), read3(m, transform + 0x34), read3(m, transform + 0x40), read3(m, transform + 0x4C));
					}
				}
				link = safe_u32(m, link + 8);
			}
			return world ? origin : vec3{};
		}

		// 154 (0x4782C0): an actor's kind-2 collision centre, as a local offset; no zone means zero.
		std::uint32_t collision_centre(call& c, value& out)
		{
			value actor, mask;
			next_arg(c, actor);
			next_arg(c, mask);
			std::uint32_t so = super_object_value(c.vm, actor);
			out = value_of(so ? target_centre(c.vm, so, std::uint16_t(mask.as_int()), false) : vec3{});
			return c.args;
		}

		// 113 (0x476960, ranking 0x476300): choose an actor carrying every requested custom bit,
		// in this sector or one of its +0x24 neighbours. Ranking uses a frame facing down -Y.
		std::uint32_t homing_target(call& c, value& out)
		{
			// The exe takes the "actor:" target before the arguments (sweep 2026-11-22).
			std::uint32_t self = c.vm.target(c.self, true);
			value mask, weights[3], direction, horizontal, vertical;
			next_arg(c, mask);
			for(value& weight : weights)
				next_arg(c, weight);
			next_arg(c, direction);
			if(c.index == 113) { next_arg(c, horizontal); next_arg(c, vertical); }
			out = value::of(value_type::actor, 0);
			vec3 origin = position_of(c.vm, self);
			std::uint32_t sector = c.vm.sector_at(origin);
			if(!sector)
				return c.args;
			live_memory& m = c.vm.memory();
			std::vector<std::uint32_t> sectors{ sector };
			std::uint32_t data = safe_u32(m, sector + 4), link = safe_u32(m, data + 0x24);
			for(std::uint32_t i = 0; link && i < safe_u32(m, data + 0x2C); i++, link = safe_u32(m, link + 8))
				sectors.push_back(safe_u32(m, link + 4));
			vec3 x = axis_of(c.vm, self, 0), y = axis_of(c.vm, self, 1), z = axis_of(c.vm, self, 2);
			vec3 flight = vec_of(direction);
			if(length(flight) != 0)
			{
				y = normalised({ -flight[0], -flight[1], -flight[2] });
				// Keep the actor's up axis except when it is parallel to the new back axis.
				if(std::abs(dot(z, y) - 1.0f) < 0.002f)
					z = cross(x, y);
				x = cross(y, z);
			}
			float yaw_limit = c.index == 112 ? 0.8944f : std::cos(horizontal.as_float() * 0.01745329252f);
			float elevation_limit = c.index == 112 ? 0.4473f : std::sin(vertical.as_float() * 0.01745329252f);
			constexpr float extreme = 3.402822e38f; // 0x49CCB8/0x49CCBC, slightly below FLT_MAX
			float best = -extreme * 0.5f;
			std::vector<std::uint32_t> candidates = c.vm.actors();
			for(std::uint32_t so : c.vm.generated().alive())
				candidates.push_back(so);
			for(std::uint32_t in_sector : sectors)
				for(std::uint32_t so : candidates)
				{
					if(so == self || c.vm.removed(so))
						continue;
					std::uint32_t standard = actor_part(c.vm, so, actor_field::standard_game);
					std::uint32_t bits = std::uint32_t(mask.as_int());
					if(!standard || (m.u8(standard + 0x29) & 1) || (m.u32(standard + 0x24) & bits) != bits)
						continue;
					if(c.vm.sector_at(position_of(c.vm, so)) != in_sector)
						continue;
					// 0x444B80 uses the transposed rotation, ignoring stretch. Keep the cross
					// product's length: for tilted shots this differs from a true matrix inverse.
					vec3 delta = sub(target_centre(c.vm, so, 1, true), origin);
					vec3 p{ dot(delta, x), dot(delta, y), dot(delta, z) };
					float planar = std::hypot(p[0], p[1]), distance = length(p);
					if(!(planar * yaw_limit < -p[1]) || !distance)
						continue;
					// The exe's elevation comparison is signed, including for targets below the shot.
					if(!(p[2] / distance < elevation_limit))
						continue;
					float lateral = std::abs(p[0]);
					float score;
					if(p[1] >= 0)
						score = lateral == 0 ? -extreme : -std::abs(p[1] / p[0]);
					else if(lateral == 0)
						score = extreme;
					else
						score = weights[0].as_float() / lateral + weights[1].as_float() / planar + weights[2].as_float() / distance;
					if(score > best)
					{
						best = score;
						out = value::of(value_type::actor, c.vm.actor_of(so));
					}
				}
			return c.args;
		}

		// 0x4465E0: how much a transform scales a sphere: 1 below type 4, else the longest row.
		float touch_scale(live_memory& m, std::uint32_t t)
		{
			if(!t || !m.contains(t, 0x58) || m.u32(t) < 4)
				return 1.0f;
			float longest = 0;
			for(int i = 0; i < 3; i++)
			{
				vec3 row = read3(m, t + 0x34 + std::uint32_t(i) * 12);
				longest = std::max(longest, dot(row, row));
			}
			return std::sqrt(longest);
		}

		// 0x48F610: do two shapes overlap? Sphere-sphere (0x4902F0) touches at the sum of the radii;
		// sphere-box (0x490230) needs the centre nearer the box than the radius, in the box owner's
		// axes. Box-box isn't tested yet (the shot and the cage are spheres).
		bool touch_overlap(live_memory& m, const touch_shape& a, const zone_frame& ta, const touch_shape& b, const zone_frame& tb)
		{
			const auto point = [&](const zone_frame& frame, const vec3& p) {
				return frame.posed ? frame.posed->apply(p) : touch_world(m, frame.native, p);
			};
			const auto scale = [&](const zone_frame& frame) {
				if(!frame.posed) return touch_scale(m, frame.native);
				float largest = 0;
				for(unsigned col = 0; col < 3; ++col)
					largest = std::max(largest, length(channel_axis(*frame.posed, col)));
				return largest;
			};
			if(a.kind == 8 && b.kind == 8)
			{
				// Separating-axis test for the two transformed boxes, including scaled frames.
				auto box = [&](const touch_shape& shape, const zone_frame& frame) {
					std::array<vec3, 4> points{};
					points[0] = point(frame, shape.a);
					for(int i = 0; i < 3; ++i) { auto p = shape.a; p[i] = shape.b[i]; points[i+1] = sub(point(frame, p), points[0]); }
					return points;
				};
				auto x = box(a, ta), y = box(b, tb); auto delta = sub(y[0], x[0]);
				auto separated = [&](const vec3& axis) {
					if(dot(axis, axis) < 1e-12f) return false;
					float lo = 0, hi = 0;
					for(int i = 1; i <= 3; ++i) { auto v = dot(x[i], axis); lo += std::min(0.0f, v); hi += std::max(0.0f, v); }
					float other_lo = dot(delta, axis), other_hi = other_lo;
					for(int i = 1; i <= 3; ++i) { auto v = dot(y[i], axis); other_lo += std::min(0.0f, v); other_hi += std::max(0.0f, v); }
					return hi < other_lo || other_hi < lo;
				};
				for(int i = 1; i <= 3; ++i)
				{
					int j = i % 3 + 1, k = j % 3 + 1;
					if(separated(cross(x[j], x[k])) || separated(cross(y[j], y[k]))) return false;
					for(int n = 1; n <= 3; ++n) if(separated(cross(x[i], y[n]))) return false;
				}
				return true;
			}
			if(a.kind == 8)
				return touch_overlap(m, b, tb, a, ta);
			vec3 centre = point(ta, a.a);
			float radius = a.radius * scale(ta);
			if(b.kind == 7)
			{
				vec3 d = sub(centre, point(tb, b.a));
				float r = radius + b.radius * scale(tb);
				return dot(d, d) <= r * r;
			}
			// 0x48F610: the sphere's centre goes into the box's own frame, and its radius with it:
			// (sphere scale x radius) / box scale (0x490230's argument).
			vec3 p = centre;
			if(tb.posed)
			{
				const auto inverse = tb.posed->inverse();
				if(!inverse) return false;
				p = inverse->apply(centre);
			}
			else if(const auto t = tb.native; t && m.contains(t, 0x58))
			{
				// As zone_holds: type 1 has no offset, 3 turns, 4 and up turn and scale.
				const auto type = m.u32(t);
				const auto relative = sub(centre, read3(m, t + 4));
				if(type != 1) p = relative;
				if(type == 3)
					for(std::size_t i = 0; i < 3; ++i)
						p[i] = dot(relative, read3(m, t + 0x10 + std::uint32_t(i) * 12));
				else if(type >= 4)
					p = basis_coordinates(relative, read3(m, t + 0x34), read3(m, t + 0x40), read3(m, t + 0x4C));
			}
			const float box_scale = scale(tb);
			const float local_radius = box_scale > 1e-6f ? radius / box_scale : radius;
			float squared = 0;
			for(std::size_t i = 0; i < 3; i++)
			{
				float d = p[i] - std::clamp(p[i], std::min(b.a[i], b.b[i]), std::max(b.a[i], b.b[i]));
				squared += d * d;
			}
			return squared < local_radius * local_radius;
		}

		// 15 (0x489EE0 case 0x0f -> 0x40D390): overlap two kind-2 zones.
		std::uint32_t zones_overlap(call& c, bool& result)
		{
			value av, ai, bv, bi; next_arg(c, av); next_arg(c, ai); next_arg(c, bv); next_arg(c, bi);
			auto a = super_object_value(c.vm, av), b = super_object_value(c.vm, bv);
			result = false; if(!a || !b) return c.args;
			auto& m = c.vm.memory(); zone_frame af, bf;
			auto az = find_zone_with_frame(c.vm, a, 0, std::uint8_t(ai.as_int()), af, 2);
			auto bz = find_zone_with_frame(c.vm, b, 0, std::uint8_t(bi.as_int()), bf, 2);
			for(const auto& x : touch_shapes(m, az)) for(const auto& y : touch_shapes(m, bz))
				if(touch_overlap(m, x, af, y, bf)) { result = true; return c.args; }
			return c.args;
		}

		// 19/20 (0x489EE0, case 0x48A012 -> 0x40D350/0x40CFA0): zone of A touches B.
		// Selector 0 uses A's kind-2 collision list; selector 1 uses its channel's geometry.
		// Our stand-in for an actor's active part list (3D data +0x98, which the exe fills and we
		// don't): every posed channel whose part object has a collision object, with its kind-2 zone
		// and the channel's world frame, scaled by the entry's scale.
		std::vector<std::pair<std::uint32_t, zone_frame>> posed_part_zones(interpreter& vm, std::uint32_t so)
		{
			auto& m = vm.memory();
			std::vector<std::pair<std::uint32_t, zone_frame>> zones;
			for(const auto& [part, parent, world] : vm.posed_channels(so))
			{
				const auto entry = part_object_entry(vm, so, part);
				const auto collision = part_collision(m, entry);
				if(!collision) continue;
				zone_frame frame;
				frame.posed = world;
				const auto scale = safe_u32(m, entry);
				if(scale && m.contains(scale, 12))
					for(unsigned col = 0; col < 3; ++col)
						for(unsigned row = 0; row < 3; ++row)
							frame.posed->m[row][col] *= m.f32(scale + col * 4);
				zones.emplace_back(safe_u32(m, collision + 8), frame);
			}
			return zones;
		}

		std::uint32_t zone_touches_actor(call& c, bool& result)
		{
			value owner, number, other, mask;
			next_arg(c, owner); next_arg(c, number); next_arg(c, other); next_arg(c, mask);
			result = false;
			auto a = super_object_value(c.vm, owner), b = super_object_value(c.vm, other);
			if(!a || !b || c.vm.removed(b)) return c.args;
			auto& m = c.vm.memory();
			auto standard = actor_part(c.vm, b, actor_field::standard_game);
			if(!standard || !m.contains(standard + 0x29) || !(m.u8(standard + 0x29) & 4)) return c.args;
			zone_frame frame;
			auto zone = find_zone_with_frame(c.vm, a, c.index == 20 ? 1 : 0, std::uint8_t(number.as_int()), frame, 2);
			auto source = touch_shapes(m, zone);
			const auto bits = std::uint16_t(mask.as_int());
			auto overlaps = [&](std::uint32_t target_zone, const zone_frame& target_frame) {
				for(const auto& target : touch_shapes(m, target_zone))
				{
					auto material = target.material && target.material != 0xFFFFFFFF ? safe_u32(m, target.material + 0xC) : 0;
					if(bits && (!material || material == 0xFFFFFFFF || (safe_u16(m, material + 2) & bits) != bits)) continue;
					for(const auto& shape : source)
						if(touch_overlap(m, shape, frame, target, target_frame)) return true;
				}
				return false;
			};
			auto set = collision_set(c.vm, b);
			auto head = set ? safe_u32(m, set + 4) : 0;
			for(std::uint32_t i = 0; i < (head ? safe_u32(m, head + 8) : 0); ++i)
				if(overlaps(find_zone(c.vm, b, 2, i), transform_of(c.vm, b)))
				{
					result = true;
					return c.args;
				}
			// 0x40CFA0 also visits B's active part list, selecting the visible object at +4
			// when present. Its geometry's +8 is the kind-2 zone (0x4194B0).
			auto data = actor_part(c.vm, b, actor_field::data_3d);
			auto list = data ? safe_u32(m, data + 0x10) : 0;
			if(!list || !m.contains(list + 0xE) || !(m.u8(list + 0xE) & 2)) return c.args;
			if(!safe_u32(m, data + 0x90) && !safe_u32(m, data + 0x98))
			{
				// 0x40CFA0 walks B's parts for 19 and 20 alike.
				for(const auto& [zone, target_frame] : posed_part_zones(c.vm, b))
					if(overlaps(zone, target_frame))
					{
						result = true;
						break;
					}
			}
			else
				for(auto entry = safe_u32(m, data + 0x98); entry; entry = safe_u32(m, entry + 8))
				{
					auto part = safe_u32(m, entry + 4);
					if(!part) part = safe_u32(m, entry);
					if(!(safe_u32(m, part) & 0x18)) continue;
					auto object = safe_u32(m, part + 4), geometry = object ? safe_u32(m, object + 4) : 0;
					if(geometry && overlaps(safe_u32(m, geometry + 8), safe_u32(m, part + 0x24)))
					{
						result = true;
						break;
					}
				}
			return c.args;
		}

		// 22/24 (0x489EE0 cases 0x16/0x18 -> 0x40D570): all active
		// collision zones and parts of A against those of active B, optionally filtering B material.
		std::uint32_t actors_touch(call& c, bool& result)
		{
			value av, bv, mask; next_arg(c, av); next_arg(c, bv);
			if(c.index == 24) next_arg(c, mask);
			result = false; auto a = super_object_value(c.vm, av), b = super_object_value(c.vm, bv);
			if(!a || !b || c.vm.removed(b)) return c.args;
			auto& m = c.vm.memory(); auto standard = actor_part(c.vm, b, actor_field::standard_game);
			if(!standard || !(m.u8(standard + 0x29) & 4)) return c.args;
			using framed_zone = std::pair<std::vector<touch_shape>, zone_frame>;
			auto collect = [&](std::uint32_t so, bool target) {
				std::vector<framed_zone> all;
				auto add = [&](std::uint32_t zone, const zone_frame& frame) { auto shapes = touch_shapes(m, zone); if(!shapes.empty()) all.emplace_back(std::move(shapes), frame); };
				auto set = collision_set(c.vm, so), head = set ? safe_u32(m, set + 4) : 0;
				for(std::uint32_t i = 0; head && i < safe_u32(m, head + 8); ++i)
					add(find_zone(c.vm, so, 2, i), transform_of(c.vm, so));
				auto data = actor_part(c.vm, so, actor_field::data_3d);
				auto list = data ? safe_u32(m, data + 0x10) : 0;
				if((!target || (list && (m.u8(list + 0xe) & 2))) && data && !safe_u32(m, data + 0x90) && !safe_u32(m, data + 0x98))
				{
					// 0x40D570 walks the active parts of both; ours are the posed channels.
					for(const auto& [zone, frame] : posed_part_zones(c.vm, so))
						add(zone, frame);
				}
				else if(!target || (list && (m.u8(list + 0xe) & 2)))
				{
					std::set<std::uint32_t> seen;
					bool first = true;
					for(auto entry = data ? safe_u32(m, data + 0x98) : 0; entry && seen.insert(entry).second; entry = safe_u32(m, entry + 8))
					{
						auto part = target || !first ? safe_u32(m, entry + 4) : 0;
						if(!part) part = safe_u32(m, entry);
						first = false;
						if(!(safe_u32(m, part) & 0x18)) continue;
						auto object = safe_u32(m, part + 4), geometry = object ? safe_u32(m, object + 4) : 0;
						if(geometry) add(safe_u32(m, geometry + 8), safe_u32(m, part + 0x24));
					}
				}
				return all;
			};
			auto source = collect(a, false), target = collect(b, true); auto bits = std::uint16_t(mask.word());
			auto matches = [&](const touch_shape& shape) {
				auto mat = shape.material && shape.material != 0xffffffff ? safe_u32(m, shape.material + 0xc) : 0;
				return !bits || (mat && mat != 0xffffffff && (safe_u16(m, mat + 2) & bits) == bits);
			};
			for(const auto& [xs, xf] : source) for(const auto& [ys, yf] : target)
			{
				if(bits && std::none_of(ys.begin(), ys.end(), matches)) continue;
				bool found = false;
				for(const auto& x : xs)
				{
					for(const auto& y : ys) if(touch_overlap(m, x, xf, y, yf))
					{
						found = true; if(matches(y)) { result = true; return c.args; } break;
					}
					if(found) break;
				}
			}
			return c.args;
		}

		// 387 (0x4709D0 case 0x183): attach or detach an actor's light.
		std::uint32_t switch_actor_light(call& c)
		{
			value who, off, mode; next_arg(c, who); next_arg(c, off); next_arg(c, mode);
			auto& m = c.vm.memory(); auto so = super_object_value(c.vm, who);
			auto actor = c.vm.actor_of(so), light = actor && m.contains(actor + 0x1c, 4) ? m.u32(actor + 0x1c) : 0;
			if(!light || !m.contains(light, 0x38) || !m.contains(so + 0x30, 4)) return c.args;
			auto node = m.u32(light + 0x34);
			if(node && m.contains(node, 0x10))
			{
				auto next = m.u32(node + 4), prev = m.u32(node + 8), list = m.u32(node + 0xc);
				if(next && m.contains(next + 8, 4)) m.write(next + 8, prev);
				if(prev && m.contains(prev + 4, 4)) m.write(prev + 4, next);
				if(list && m.contains(list, 12))
				{
					if(m.u32(list) == node) m.write(list, next);
					if(m.u32(list + 4) == node) m.write(list + 4, prev);
					m.write(list + 8, m.u32(list + 8) - 1);
				}
				m.write<std::uint32_t>(node + 4, 0); m.write<std::uint32_t>(node + 8, 0); m.write<std::uint32_t>(node + 0xc, 0);
				if(!(off.word() & 0xff))
				{
					auto sector = c.vm.actor_sector(so);
					if(!sector) sector = c.vm.sector_at(position_of(c.vm, so));
					auto data = sector && m.contains(sector + 4, 4) ? m.u32(sector + 4) : 0;
					if(data && m.contains(data + 0x18, 12))
					{
						auto head = data + 0x18, tail = m.u32(head + 4);
						m.write(node + 8, tail); m.write(node + 0xc, head);
						if(tail && m.contains(tail + 4, 4)) m.write(tail + 4, node); else m.write(head, node);
						m.write(head + 4, node); m.write(head + 8, m.u32(head + 8) + 1);
					}
				}
			}
			auto flags = m.u32(so + 0x30); m.write(so + 0x30, (mode.word() & 0xff) ? flags | 0x20000u : flags & ~0x20000u);
			m.write<std::uint8_t>(light, (off.word() & 0xff) ? 1 : 0); m.write<std::uint8_t>(light + 1, std::uint8_t(mode.word()));
			return c.args;
		}

		void queue_pivot_shift(call& c, std::uint32_t self, const vec3& shift, const vec3 (&previous_axes)[3]);

		// 158 (0x46AB20 case 0x9e, operation 1): copy another actor's part transform.
		std::uint32_t copy_animation_part(call& c)
		{
			auto self = c.vm.target(c.self, true); value source, channel; next_arg(c, source);
			auto other = super_object_value(c.vm, source);
			if(!other || other == self) return c.vm.skip(c.args);
			c.args = c.vm.eval(other, c.args, channel); auto id = std::uint8_t(channel.as_int());
			if(id == 0xff) return c.args;
			auto& m = c.vm.memory(); auto data = actor_part(c.vm, other, actor_field::data_3d);
			auto table = data ? safe_u32(m, data + 0x90) : 0;
			auto to = transform_of(c.vm, self);
			if(!to || !m.contains(to, 0x58)) return c.args;
			if(table)
			{
				auto part = safe_u32(m, table + std::uint32_t(id) * 20);
				auto from = part ? safe_u32(m, part + 0x24) : 0;
				if(!from || !m.contains(from, 0x58)) return c.args;
				for(unsigned i = 0; i < 0x58; i += 4) m.write(to + i, m.u32(from + i));
				if(m.contains(data + 0xfc)) m.write<std::uint8_t>(data + 0xfc, 1);
			}
			else
			{
				const auto posed = c.vm.posed_part(other, id);
				if(!posed) return c.args;
				const auto before = read3(m, to + 4);
				const vec3 previous_axes[3] = {read3(m, to + 0x10), read3(m, to + 0x1c), read3(m, to + 0x28)};
				set_global_placement(m, self, posed->world);
				queue_pivot_shift(c, self, sub(read3(m, to + 4), before), previous_axes);
			}
			m.write(self + 0x28, c.vm.frame_number());
			return c.args;
		}

		// 231 (0x46AB20 case 0xe7, operation 0x12 -> 0x445F90): set a part's scale.
		std::uint32_t scale_animation_part(call& c)
		{
			auto self = c.vm.target(c.self, true); value channel, v; next_arg(c, channel);
			auto id = std::uint8_t(channel.as_int()); if(id == 0xff) return c.vm.skip(c.args);
			next_arg(c, v); auto& m = c.vm.memory();
			auto data = actor_part(c.vm, self, actor_field::data_3d), table = data ? safe_u32(m, data + 0x90) : 0;
			auto part = table ? safe_u32(m, table + std::uint32_t(id) * 20) : 0;
			auto t = part ? safe_u32(m, part + 0x24) : 0;
			auto scale = vec_of(v); if(part && (safe_u32(m, part + 0x30) & 8)) scale[1] = scale[2] = scale[0];
			// The renderer poses channels itself; our 3D data has no part table (+0x90, built by the
			// exe's animation player), so the scale goes to the pose by channel id regardless.
			if(!part || !(safe_u32(m, part + 0x30) & 4)) c.vm.scale_channel(self, std::int16_t(id), scale);
			if(!t || !m.contains(t, 0x58) || (safe_u32(m, part + 0x30) & 4)) return c.args;
			auto type = m.u32(t); bool identity = std::abs(scale[0]-1) < 0.01f && std::abs(scale[1]-1) < 0.01f && std::abs(scale[2]-1) < 0.01f;
			for(unsigned i = 0; i < 3; ++i)
			{
				vec3 axis{};
				if(identity || type == 0 || type > 2) axis = read3(m, t + 0x10 + i * 12);
				else axis[i] = 1;
				float factor = identity ? 1 : scale[i];
				for(auto& x : axis) x *= factor;
				write3(m, t + 0x34 + i * 12, axis);
			}
			m.write<std::uint32_t>(t, identity ? 3 : 4); m.write(part + 0x28, c.vm.frame_number());
			if(m.contains(data + 0xfc)) m.write<std::uint8_t>(data + 0xfc, 1);
			return c.args;
		}

		// 217 (0x46AB20 layout 9, operation 10): orient a part toward a direction.
		std::uint32_t aim_animation_part(call& c)
		{
			auto self = c.vm.target(c.self, true); value direction, channel, world;
			next_arg(c, direction); next_arg(c, channel); auto id = std::uint8_t(channel.word());
			if(id == 0xff) return c.vm.skip(c.args);
			next_arg(c, world); auto& m = c.vm.memory();
			auto data = actor_part(c.vm, self, actor_field::data_3d), table = data ? safe_u32(m, data + 0x90) : 0;
			auto part = table ? safe_u32(m, table + id * 20u) : 0, t = part ? safe_u32(m, part + 0x24) : 0;
			const auto posed = table ? std::nullopt : c.vm.posed_part(self, id);
			if(!posed && (!t || !m.contains(t, 0x58))) return c.args;
			vec3 d = vec_of(direction);
			const vec3 old_y = posed ? normalised(channel_axis(posed->world, 1)) : read3(m, t + 0x1c);
			const vec3 old_z = posed ? normalised(channel_axis(posed->world, 2)) : read3(m, t + 0x28);
			if(!(world.word() & 0xff))
			{
				auto frame = transform_of(c.vm, self);
				if(frame) d = sub(touch_world(m, frame, d), touch_world(m, frame, {}));
			}
			vec3 y = length(d) > 0 ? normalised(vec3{-d[0], -d[1], -d[2]}) : old_y;
			vec3 reference = old_y;
			if(std::abs(y[0]) >= 0.001f || std::abs(y[1]) >= 0.001f) reference = {-y[0], -y[1], y[2] + 2};
			else if(std::abs(old_y[0]) < 0.001f && std::abs(old_y[1]) < 0.001f) reference = old_z;
			auto right = cross(reference, y); right[2] = 0; auto z = cross(right, y);
			if((z[2] > 0) != (old_z[2] > 0)) for(auto& x : z) x = -x;
			auto x = normalised(cross(y, z)); z = normalised(z);
			if(length(x) == 0 || length(z) == 0) return c.args;
			if(posed)
			{
				if(const auto inverse = posed->parent.inverse())
				{
					affine aimed = posed->world;
					const vec3 axes[] = {x, y, z};
					for(unsigned col = 0; col < 3; ++col)
					{
						const float scale = length(channel_axis(aimed, col));
						for(unsigned row = 0; row < 3; ++row) aimed.m[row][col] = axes[col][row] * scale;
					}
					c.vm.edit_channel(self, id, *inverse * aimed);
				}
				return c.args;
			}
			set_axes(m, t, x, y, z); m.write(part + 0x28, c.vm.frame_number());
			if(m.contains(data + 0xfc)) m.write<std::uint8_t>(data + 0xfc, 1);
			return c.args;
		}

		// 218 (0x46AB20, 0x46AFF0/0x46B846, tail 0x46B8B4): place a channel at a point.
		std::uint32_t place_animation_part(call& c)
		{
			auto self = c.vm.target(c.self, true);
			value point, channel, flags;
			next_arg(c, point); next_arg(c, channel);
			auto id = std::uint8_t(channel.as_int());
			if(id == 0xFF) return c.vm.skip(c.args);
			next_arg(c, flags);
			auto& m = c.vm.memory();
			auto data = actor_part(c.vm, self, actor_field::data_3d);
			if(!data) return c.args;
			auto table = safe_u32(m, data + 0x90);
			auto part = table ? safe_u32(m, table + std::uint32_t(id) * 20) : 0;
			vec3 world = vec_of(point);
			if(!table)
			{
				const auto posed = c.vm.posed_part(self, id);
				if(!posed) return c.args;
				if(c.index == 219)
				{
					const auto origin = channel_axis(posed->world, 3);
					if(!(flags.word() & 0xFF) && !c.vm.placed_channels(self).contains(id))
					{
						c.vm.move_channel(self, id, world);
						return c.args;
					}
					if(!(flags.word() & 0xFF))
					{
						const auto actor_frame = global_placement(m, self);
						if(!actor_frame) return c.args;
						world = sub(actor_frame->apply(world), channel_axis(*actor_frame, 3));
					}
					for(unsigned axis = 0; axis < 3; ++axis) world[axis] += origin[axis];
				}
				else if(!(flags.word() & 0xFF)) world = touch_world(m, transform_of(c.vm, self), world);
				if(c.vm.channel_locked(self, id) || c.index == 219)
				{
					if(const auto inverse = posed->parent.inverse())
					{
						auto local = posed->sample.local;
						const auto position = inverse->apply(world);
						for(unsigned row = 0; row < 3; ++row) local.m[row][3] = position[row];
						c.vm.edit_channel(self, id, local);
					}
				}
				if(c.index == 218 || c.vm.placed_channels(self).contains(id))
					c.vm.place_channel(self, id, world);
				return c.args;
			}
			auto transform = part ? safe_u32(m, part + 0x24) : 0;
			if(!transform || !m.contains(transform, 0x58)) return c.args;
			if(c.index == 219)
			{
				auto origin = read3(m, transform + 4);
				if(!(flags.word() & 0xFF))
				{
					const auto actor_frame = transform_of(c.vm, self);
					world = sub(touch_world(m, actor_frame, world), touch_world(m, actor_frame, {}));
				}
				for(unsigned axis = 0; axis < 3; ++axis) world[axis] += origin[axis];
			}
			else if(!(flags.word() & 0xFF)) world = touch_world(m, transform_of(c.vm, self), world);
			c.vm.place_channel(self, id, world);
			if(transform && m.contains(transform, 0x58))
			{
				write3(m, transform + 4, world);
				if(c.index == 219 && m.u32(transform) == 1) m.write<std::uint32_t>(transform, 2);
				m.write(part + 0x28, c.vm.frame_number());
			}
			if(m.contains(data + 0xFC)) m.write<std::uint8_t>(data + 0xFC, 1);
			return c.args;
		}

		// 18 (0x468180 case 0x12 -> 0x483740/0x40DB00): fill a list with
		// active actors whose positions fall inside a kind-0 region.
		std::uint32_t actors_in_region(call& c)
		{
			value list, number; next_arg(c, list); next_arg(c, number); auto& m = c.vm.memory();
			auto at = list.word(); if(!at || !m.contains(at, 4)) return c.args;
			m.write<std::uint8_t>(at, 0); auto capacity = m.u8(at + 1), n = std::uint8_t(number.word());
			if(!capacity || !n) return c.args;
			auto self = c.self, zone = find_zone(c.vm, self, 0, n - 1), frame = transform_of(c.vm, self);
			if(!zone || !frame) return c.args;
			auto shapes = touch_shapes(m, zone);
			auto inside = [&](const vec3& p) {
				for(const auto& shape : shapes)
					if(shape.kind == 7) { auto d = sub(p, shape.a); if(dot(d,d) <= shape.radius*shape.radius) return true; }
					else if(shape.kind == 8) {
						bool hit = true; for(int i=0;i<3;++i) hit &= p[i] >= std::min(shape.a[i],shape.b[i]) && p[i] <= std::max(shape.a[i],shape.b[i]);
						if(hit) return true;
					}
				auto vertices = safe_u32(m, zone), kinds = safe_u32(m, zone + 0x10), elements = safe_u32(m, zone + 0x14);
				for(unsigned i=0; i<safe_u16(m, zone+0x2e); ++i)
				{
					auto kind = safe_i16(m, kinds + 2*i); auto element = safe_u32(m, elements + 4*i);
					if(kind == 9 && element)
						for(unsigned j=0; j<safe_u16(m, element+4); ++j)
						{
							auto e = safe_u32(m, element) + 12*j; int ai = safe_i16(m,e), bi = safe_i16(m,e+2);
							if(ai < 0 || bi < 0 || !m.contains(vertices + ai*12, 12) || !m.contains(vertices + bi*12, 12)) continue;
							auto a = read3(m,vertices+ai*12), b = read3(m,vertices+bi*12), ab = sub(b,a), ap = sub(p,a);
							float den = dot(ab,ab), t = den ? std::clamp(dot(ap,ab)/den,0.0f,1.0f) : 0, radius = safe_f32(m,e+4);
							auto d = sub(ap, {ab[0]*t,ab[1]*t,ab[2]*t}); if(dot(d,d) <= radius*radius) return true;
						}
					if(kind == 1 && element)
					{
						unsigned crossings = 0; auto triangles = safe_u32(m, element+8);
						for(unsigned j=0; j<safe_u16(m, element+4); ++j)
						{
							auto e = triangles + 6*j; int ia=safe_i16(m,e), ib=safe_i16(m,e+2), ic=safe_i16(m,e+4);
							if(ia<0 || ib<0 || ic<0 || !m.contains(vertices+ia*12,12) || !m.contains(vertices+ib*12,12) || !m.contains(vertices+ic*12,12)) continue;
							auto a=read3(m,vertices+ia*12), b=read3(m,vertices+ib*12), d=read3(m,vertices+ic*12);
							float det=(b[0]-a[0])*(d[1]-a[1])-(b[1]-a[1])*(d[0]-a[0]); if(std::abs(det)<1e-9f) continue;
							float u=((p[0]-a[0])*(d[1]-a[1])-(p[1]-a[1])*(d[0]-a[0]))/det;
							float v=((b[0]-a[0])*(p[1]-a[1])-(b[1]-a[1])*(p[0]-a[0]))/det;
							if(u>=0 && v>=0 && u+v<=1 && a[2]+u*(b[2]-a[2])+v*(d[2]-a[2]) >= p[2]) ++crossings;
						}
						if(crossings & 1) return true;
					}
				}
				return false;
			};
			std::vector<std::uint32_t> sectors; auto sector = c.vm.sector_at(position_of(c.vm, self));
			if(sector)
			{
				sectors.push_back(sector); auto sd = safe_u32(m, sector + 4), link = sd ? safe_u32(m, sd + 0x3c) : 0;
				for(unsigned i=0; link && i<safe_u32(m, sd+0x44); ++i, link=safe_u32(m,link+4)) sectors.push_back(safe_u32(m,link));
			}
			std::vector<std::uint32_t> candidates = c.vm.actors();
			for(auto so : c.vm.generated().alive()) candidates.push_back(so);
			unsigned count = 0;
			for(auto so : candidates)
			{
				if(so == self || c.vm.removed(so)) continue;
				if(!sectors.empty() && std::ranges::find(sectors, c.vm.sector_at(position_of(c.vm,so))) == sectors.end()) continue;
				auto standard = actor_part(c.vm, so, actor_field::standard_game);
				if(!standard || !(m.u8(standard+0x29)&4) || !inside(in_frame(m,frame,position_of(c.vm,so)))) continue;
				if(!m.contains(at+4+count*4, 4)) break;
				m.write(at+4+count*4, so); m.write<std::uint8_t>(at, std::uint8_t(++count)); if(count == capacity) break;
			}
			return c.args;
		}

		// 22 (0x468180 case 0x16 -> 0x4837A0 -> 0x40CCA0): fill the list with the actors that zone n
		// (from 1) of the running actor's kind-2 list (collision set +4) touches, up to the list's
		// capacity. A target counts when one of its switched-on kind-2 zones overlaps and, with a mask,
		// that zone's collide flags hold every bit of it: Rayman's shot asks for 0x1 (what can be hit).
		// The exe walks the sectors' actor lists (0x40CD30); ours tests every actor, which the overlap
		// narrows down the same way. It also tests some parts' own geometry (3D data +0x98): not yet.
		std::uint32_t touching_actors(call& c)
		{
			value list, number, mask;
			next_arg(c, list);
			next_arg(c, number);
			next_arg(c, mask);
			live_memory& m = c.vm.memory();
			std::uint32_t at = list.word();
			if(!at || !m.contains(at, 4))
				return c.args;
			m.write<std::uint8_t>(at + actor_list::count, 0);
			std::uint8_t capacity = m.u8(at + actor_list::capacity);
			std::uint32_t n = std::uint8_t(number.as_int());
			std::uint32_t self = c.vm.target(c.self, false); // no "actor:" target here (table flag 0)
			std::uint32_t set = collision_set(c.vm, self);
			std::vector<touch_shape> source = n ? touch_shapes(m, find_zone(c.vm, self, 2, n - 1)) : std::vector<touch_shape>{};
			if(!capacity || !set || source.empty())
				return c.args;
			const std::uint16_t bits = std::uint16_t(mask.as_int());
			std::uint32_t standard = actor_part(c.vm, self, actor_field::standard_game);
			std::uint32_t own = transform_of(c.vm, self);
			std::vector<std::uint32_t> candidates = c.vm.actors();
			for(std::uint32_t so : c.vm.generated().alive())
				candidates.push_back(so);
			std::uint8_t count = 0;
			for(std::uint32_t other : candidates)
			{
				if(other == self || c.vm.removed(other))
					continue;
				std::uint32_t other_set = collision_set(c.vm, other);
				std::uint32_t other_standard = actor_part(c.vm, other, actor_field::standard_game);
				// 0x40CD30, 0x40CFA0: only active in-world actors (standard game +0x29 bit 2) participate.
				if(!other_set || !other_standard || !m.contains(other_standard + 0x29) || !(m.u8(other_standard + 0x29) & 4))
					continue;
				// 0x40CD30, 0x4179B0: two filters that keep each other out (custom bit 0x8 on one side,
				// collision set +0x42 bit 0x40 on the other).
				if((standard && (m.u8(standard + 0x24) & 8) && (m.u8(other_set + 0x42) & 0x40))
					|| ((m.u8(set + 0x42) & 0x40) && (m.u8(other_standard + 0x24) & 8)))
					continue;
				std::uint32_t head = safe_u32(m, other_set + 4);
				std::uint32_t zones = head ? safe_u32(m, head + 8) : 0;
				std::uint32_t frame = transform_of(c.vm, other);
				bool hit = false;
				for(std::uint32_t i = 0; i < zones && !hit; i++)
					for(const touch_shape& b : touch_shapes(m, find_zone(c.vm, other, 2, i)))
					{
						std::uint32_t collide = b.material && b.material != 0xFFFFFFFF ? safe_u32(m, b.material + 0xC) : 0;
						if(bits && (!collide || collide == 0xFFFFFFFF || (safe_u16(m, collide + 2) & bits) != bits))
							continue;
						for(const touch_shape& a : source)
							if((hit = touch_overlap(m, a, own, b, frame)))
								break;
						if(hit)
							break;
					}
				if(hit && m.contains(at + actor_list::entries + count * 4u, 4))
				{
					m.write<std::uint32_t>(at + actor_list::entries + count * 4u, other);
					m.write<std::uint8_t>(at + actor_list::count, ++count);
					if(count == capacity)
						break;
				}
			}
			return c.args;
		}

		// 232..234 (0x469B30): an event for another actor, in its collision set (+0x14), when its
		// priority (the first argument) is at least the waiting one's (+0x65), which it replaces.
		// 232 sets the byte at +0x64, 233 a vector at +0x44 + 0xC x slot, 234 a number at +0x5C + 4 x
		// slot (slots 0 and 1). Rayman's shot sends priority 10, its direction and its strength.
		// The target is taken before the arguments, as 0x469B30 does: an argument such as
		// function_53(...) asks for its own "actor:" override and would otherwise use up the one
		// meant for this call. The Learn_30 piranha's bite (var0: procedure_233(100, 0,
		// function_53(...))) then landed in its own set, and its condition 66 killed it.
		std::uint32_t write_collision_event(call& c)
		{
			live_memory& m = c.vm.memory();
			std::uint32_t set = collision_set(c.vm, c.vm.target(c.self, true));
			value priority, slot, v;
			next_arg(c, priority);
			if(c.index != 232)
				next_arg(c, slot);
			next_arg(c, v);
			std::uint8_t p = std::uint8_t(priority.as_int());
			if(!set || !m.contains(set, 0x68) || p < m.u8(set + 0x65))
				return c.args;
			m.write<std::uint8_t>(set + 0x65, p);
			std::int32_t i = slot.as_int();
			if(c.index == 232)
				m.write<std::uint8_t>(set + 0x64, std::uint8_t(v.as_int()));
			else if(i == 0 || i == 1)
			{
				if(c.index == 233)
					write3(m, set + 0x44 + std::uint32_t(i) * 12, vec_of(v));
				else
					m.write<float>(set + 0x5C + std::uint32_t(i) * 4, v.as_float());
			}
			return c.args;
		}

		// 205..207 (0x4788E0): the running actor's event: 205 the byte, 206 the vector in a slot, 207
		// the number (0 for other slots or without a collision set, 0x49C3B4). Condition 66 says one
		// came and clears it.
		std::uint32_t read_collision_event(call& c, value& out)
		{
			// 0x4788E0 reads the "actor:" target first: whose collision set (actor +0x14) is read.
			const auto self = c.vm.target(c.self, true);
			value slot;
			if(c.index != 205)
				next_arg(c, slot);
			live_memory& m = c.vm.memory();
			std::uint32_t set = collision_set(c.vm, self);
			std::int32_t i = slot.as_int();
			bool valid = set && m.contains(set, 0x68);
			bool in_slot = valid && (i == 0 || i == 1);
			if(c.index == 205)
				out = value::integer(valid ? m.u8(set + 0x64) : 0);
			else if(c.index == 206)
				out = value_of(in_slot ? read3(m, set + 0x44 + std::uint32_t(i) * 12) : vec3{});
			else
				out = value::real(in_slot ? m.f32(set + 0x5C + std::uint32_t(i) * 4) : 0.0f);
			return c.args;
		}

		// 62 (0x472C40): edit one draw bit of a super object; 311 (0x46D8A0):
		// edit a super-object flag, wrapping the bit index as an x86 shift does.
		std::uint32_t object_bit(call& c)
		{
			value object, bit, mode;
			next_arg(c, object); next_arg(c, bit); next_arg(c, mode);
			live_memory& m = c.vm.memory();
			std::uint32_t so = object.word(), b = bit.word();
			if(c.index == 62 && b >= 32) return c.args;
			std::uint32_t at = so + (c.index == 62 ? 0x2C : 0x30);
			if(!so || !m.contains(at, 4)) return c.args;
			std::uint32_t flags = m.u32(at), mask = 1u << (b & 31);
			if(c.index == 311)
				flags = mode.word() ? flags | mask : flags & ~mask;
			else if(mode.word() == 0) flags &= ~mask;
			else if(mode.word() == 1) flags |= mask;
			else if(mode.word() == 2) flags ^= mask;
			m.write(at, flags);
			return c.args;
		}

		// 334..339 (0x46E180 -> 0x4179C0..0x417A60): collision-set flag byte.
		std::uint32_t collision_option(call& c)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value enabled;
			next_arg(c, enabled);
			std::uint32_t set = collision_set(c.vm, self);
			live_memory& m = c.vm.memory();
			constexpr std::uint8_t masks[] = { 1, 2, 4, 8, 0x20, 0x40 };
			if(set && m.contains(set + 0x42))
			{
				std::uint8_t flags = m.u8(set + 0x42), mask = masks[c.index - 334];
				m.write<std::uint8_t>(set + 0x42, (enabled.word() & 0xFF) ? flags | mask : flags & ~mask);
			}
			return c.args;
		}

		// 104 (0x48B6E0): carried by the named actor, or its immediate scene child
		// when the dynamics does not select a supporting actor.
		std::uint32_t carried_by(call& c, bool& result)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value who;
			next_arg(c, who);
			std::uint32_t other = super_object_value(c.vm, who);
			live_memory& m = c.vm.memory();
			std::uint32_t base = dynamics_base(c, self, 0x288);
			result = false;
			if(base && (m.u32(base + 0xC) & 4))
				result = other && m.u32(base + 0x284) == other;
			else if(other)
			{
				std::set<std::uint32_t> seen;
				for(std::uint32_t child = safe_u32(m, other + 8); child && seen.insert(child).second; child = safe_u32(m, child + 0x14))
					if(child == self) { result = true; break; }
			}
			return c.args;
		}

		// 126..132,137..138 (0x477300 -> 0x4170D0..0x417210): graph cursor.
		std::uint32_t path_cursor(call& c, value& out, std::uint32_t self)
		{
			live_memory& m = c.vm.memory();
			std::uint32_t cursor = actor_part(c.vm, self, 0x18);
			std::uint32_t graph = cursor ? safe_u32(m, cursor) : 0;
			value arg;
			// The native handler leaves the argument unevaluated when the cursor is absent.
			if(!cursor) { out = value::integer(-1); return c.args; }
			if(c.index == 127 || c.index == 130 || c.index == 131 || c.index == 132 || c.index == 133 || c.index >= 137)
				next_arg(c, arg);
			int count = graph ? int(safe_u32(m, graph + 8)) : 0;
			int current = int(safe_u32(m, cursor + 4)), answer = -1;
			bool loop = m.contains(cursor + 8) && m.u8(cursor + 8) != 0;
			auto wrap = [&](std::int64_t n) { return int((n % count + count) % count); };
			if(graph && count > 0)
			{
				switch(c.index)
				{
				case 126: answer = current; break;
				case 128: answer = 0; break;
				case 129: answer = count - 1; break;
				case 127:
					answer = loop ? wrap(arg.as_int()) : std::clamp(arg.as_int(), 0, count - 1);
					m.write(cursor + 4, answer); break;
				case 130: case 131:
				{
					std::int64_t n = std::int64_t(current) + (c.index == 130 ? std::int64_t(arg.as_int()) : -std::int64_t(arg.as_int()));
					if(loop || (n >= 0 && n < count))
					{ answer = loop ? wrap(n) : int(n); m.write(cursor + 4, answer); }
					break;
				}
				case 132: case 133:
				{
					int n = loop ? wrap(arg.as_int()) : arg.as_int();
					std::uint32_t node = safe_u32(m, graph);
					if(n < 0 || n >= count) node = 0;
					else for(int j = count - n - 1; j > 0 && node; --j) node = safe_u32(m, node);
					if(c.index == 132) out = value::of(value_type::waypoint, node ? safe_u32(m, node + 0xC) : 0);
					else
					{
						int next = loop ? wrap(std::int64_t(n) + 1) : n + 1;
						std::uint32_t to = safe_u32(m, graph), capability = 0;
						if(next < 0 || next >= count || !node) to = 0;
						else for(int j = count - next - 1; j > 0 && to; --j) to = safe_u32(m, to);
						std::int32_t cost = 0;
						if(node && to) graph_link(m, node, to, capability, cost);
						out = value::of(0x2B, capability);
					}
					return c.args;
				}
				case 137: case 138:
				{
					std::uint32_t node = safe_u32(m, graph);
					for(int j = 0; j < count && node; ++j, node = safe_u32(m, node))
						if(safe_u32(m, node + 0xC) == arg.word()) { answer = count - j - 1; break; }
					if(answer >= 0 && c.index == 138) m.write(cursor + 4, answer);
					break;
				}
				}
			}
			else if(c.index == 132 || c.index == 133) { out = value::of(c.index == 132 ? value_type::waypoint : 0x2B, 0); return c.args; }
			out = value::integer(answer);
			return c.args;
		}

		// 25,27,28 (0x4682B0): append, remove by index, remove first matching actor.
		// 303 (0x46DA50): collect immediate actor children into a list.
		std::uint32_t edit_actor_list(call& c)
		{
			std::uint32_t self = c.index == 303 ? c.vm.target(c.self, true) : c.self;
			value list, item;
			next_arg(c, list);
			if(c.index != 303) next_arg(c, item);
			live_memory& m = c.vm.memory();
			std::uint32_t at = list.word();
			if(!at || !m.contains(at, 4)) return c.args;
			unsigned count = m.u8(at), capacity = m.u8(at + 1);
			auto append = [&](std::uint32_t so) {
				if(count < capacity && m.contains(at + 4 + count * 4, 4))
				{ m.write(at + 4 + count++ * 4, so); m.write<std::uint8_t>(at, std::uint8_t(count)); }
			};
			if(c.index == 25) append(super_object_value(c.vm, item));
			else if(c.index == 303)
			{
				count = 0; m.write<std::uint8_t>(at, 0);
				std::set<std::uint32_t> seen;
				for(auto child = safe_u32(m, self + 8); child && count < capacity && seen.insert(child).second; child = safe_u32(m, child + 0x14))
					if(c.vm.actor_of(child)) append(child);
			}
			else
			{
				unsigned index = item.word() & 0xFF;
				if(c.index == 27 && index == 255) index = count ? count - 1 : count;
				if(c.index == 28)
				{
					std::uint32_t so = super_object_value(c.vm, item);
					for(index = 0; index < count && safe_u32(m, at + 4 + index * 4) != so; ++index) {}
				}
				if(index < count && m.contains(at + 4, count * 4))
				{
					for(unsigned j = index; j + 1 < count; ++j) m.write(at + 4 + j * 4, m.u32(at + 8 + j * 4));
					m.write<std::uint8_t>(at, std::uint8_t(count - 1));
				}
			}
			return c.args;
		}

		// 146/150 (0x472600 -> 0x4249E0/0x424B80): dynamics flag and linked-entry selection.
		// 305 (0x46E3C0): dynamics flag 0x40000000, controlled by a byte.
		std::uint32_t dynamics_option(call& c)
		{
			value actor, arg;
			std::uint32_t self = c.index == 305 ? c.vm.target(c.self, true) : c.self;
			if(c.index != 305) { next_arg(c, actor); self = super_object_value(c.vm, actor); }
			next_arg(c, arg);
			live_memory& m = c.vm.memory();
			std::uint32_t base = dynamics_base(c, self, c.index == 150 ? 0x6C : 12);
			if(!base) return c.args;
			if(c.index == 150)
			{
				std::uint32_t head = m.u32(base + 0x64), selected = head;
				std::set<std::uint32_t> seen;
				int n = arg.as_int();
				for(int j = 1; selected && j != n && seen.insert(selected).second; ++j) selected = safe_u32(m, selected + 8);
				m.write(base + 0x68, selected ? selected : head);
			}
			else
			{
				std::uint32_t at = base + (c.index == 305 ? 8 : 0), mask = c.index == 305 ? 0x40000000u : 0x400000u;
				bool set = c.index == 305 ? (arg.word() & 255) != 0 : arg.word() == 0;
				m.write(at, set ? m.u32(at) | mask : m.u32(at) & ~mask);
			}
			return c.args;
		}

		// 307..309 (0x46BFE0): translate a zone without changing a box's size.
		// 420 (0x471A90): set the radius of kind-1 sphere 1's first entry.
		std::uint32_t move_zone(call& c)
		{
			live_memory& m = c.vm.memory();
			zone_element e;
			if(c.index == 420) e = first_zone_element(c, 1);
			else
			{
				value who, index; next_arg(c, who); next_arg(c, index);
				constexpr unsigned kinds[] = {1, 0, 2};
				std::uint32_t set = collision_set(c.vm, super_object_value(c.vm, who));
				unsigned n = (index.word() - 1) & 0xFFFF;
				std::uint32_t zone = zone_at(c.vm, set, kinds[c.index - 307], n);
				std::uint32_t types = zone ? safe_u32(m, zone + 0x10) : 0;
				std::uint32_t elements = zone ? safe_u32(m, zone + 0x14) : 0;
				std::uint32_t element = elements ? safe_u32(m, elements) : 0;
				e = {zone ? safe_u32(m, zone) : 0, types ? safe_i16(m, types) : std::int16_t(0), element ? safe_u32(m, element) : 0};
			}
			value v;
			if(c.index == 420)
			{
				if(e.kind != 7) return c.args;
				next_arg(c, v);
				if(e.entries && m.contains(e.entries, 4)) m.write(e.entries, v.word());
			}
			else
			{
				next_arg(c, v);
				if(!e.vertices) return c.args;
				if(e.kind == 5 || e.kind == 7)
				{
					if(m.contains(e.vertices, 12)) write3(m, e.vertices, vec_of(v));
				}
				else if((e.kind == 8 || e.kind == 9) && e.entries)
				{
					auto a = safe_i16(m, e.entries), b = safe_i16(m, e.entries + 2);
					if(a < 0 || b < 0) return c.args;
					auto first = e.vertices + unsigned(a) * 12, second = e.vertices + unsigned(b) * 12;
					if(!m.contains(first, 12) || !m.contains(second, 12)) return c.args;
					vec3 delta = sub(vec_of(v), read3(m, first)), end = read3(m, second);
					for(int j = 0; j < 3; ++j) end[j] += delta[j];
					write3(m, first, vec_of(v)); write3(m, second, end);
				}
			}
			c.vm.surface_cache() = {};
			return c.args;
		}

		// 169..171 (0x474B60): sphere vertex 0 or the midpoint of the first box.
		std::uint32_t zone_midpoint(call& c, value& out)
		{
			constexpr unsigned kinds[] = {1, 2, 0};
			zone_element e = first_zone_element(c, kinds[c.index - 169]);
			live_memory& m = c.vm.memory();
			vec3 p{};
			if((e.kind == 5 || e.kind == 7) && e.vertices && m.contains(e.vertices, 12)) p = read3(m, e.vertices);
			else if(e.kind == 8 && e.vertices && e.entries)
			{
				auto a = safe_i16(m, e.entries), b = safe_i16(m, e.entries + 2);
				if(a >= 0 && b >= 0 && m.contains(e.vertices + unsigned(a) * 12, 12) && m.contains(e.vertices + unsigned(b) * 12, 12))
				{
					vec3 first = read3(m, e.vertices + unsigned(a) * 12), second = read3(m, e.vertices + unsigned(b) * 12);
					for(int j = 0; j < 3; ++j) p[j] = (first[j] + second[j]) * 0.5f;
				}
			}
			out = value_of(p);
			return c.args;
		}

		// 38..40 (0x48A6F0): list membership by actor, model or family.
		std::uint32_t list_contains(call& c, bool& result)
		{
			value list, what; next_arg(c, list); next_arg(c, what);
			live_memory& m = c.vm.memory();
			std::uint32_t at = list.word();
			result = false;
			if(!at || !m.contains(at, 4)) return c.args;
			for(unsigned j = 0; j < m.u8(at); ++j)
			{
				std::uint32_t so = safe_u32(m, at + 4 + j * 4), candidate = 0;
				if(c.index == 38) candidate = so;
				else if(c.index == 39)
				{
					auto mind = mind_of(c.vm, so); candidate = mind ? safe_u32(m, mind) : 0;
				}
				else
				{
					auto data = actor_part(c.vm, so, actor_field::data_3d); candidate = data ? safe_u32(m, data + 0x14) : 0;
				}
				if(candidate == (c.index == 38 ? super_object_value(c.vm, what) : what.word())) { result = true; break; }
			}
			return c.args;
		}

		// 340 (0x46E2A0 -> 0x417AA0): collision-set byte +0x40.
		std::uint32_t collision_byte(call& c)
		{
			std::uint32_t set = collision_set(c.vm, c.vm.target(c.self, true));
			value arg; next_arg(c, arg);
			if(set && c.vm.memory().contains(set + 0x40)) c.vm.memory().write<std::uint8_t>(set + 0x40, std::uint8_t(arg.word()));
			return c.args;
		}

		// 33 (0x48A430 -> 0x437A20): contact with the named actor or its parts.
		std::uint32_t contact_actor(call& c, bool& result)
		{
			std::uint32_t report = contact_report(c);
			value who; next_arg(c, who);
			live_memory& m = c.vm.memory();
			std::uint32_t so = report && (safe_u32(m, report + 4) & 0x10000) ? safe_u32(m, report + 0xA4) : 0;
			std::set<std::uint32_t> seen;
			while(so && !c.vm.actor_of(so) && seen.insert(so).second) so = safe_u32(m, so + 0x1C);
			result = so && c.vm.actor_of(so) && so == super_object_value(c.vm, who);
			return c.args;
		}

		// 178/179 (0x4750F0): displacement to the closest point on a line/segment.
		std::uint32_t closest_displacement(call& c, value& out)
		{
			value point, start, end; next_arg(c, point); next_arg(c, start); next_arg(c, end);
			vec3 p = vec_of(point), a = vec_of(start), d = vec_of(end), relative = sub(p, a);
			if(c.index == 179) d = sub(d, a);
			vec3 result{};
			bool nonzero = std::abs(d[0]) >= 0.0001f || std::abs(d[1]) >= 0.0001f || std::abs(d[2]) >= 0.0001f;
			if(nonzero)
			{
				float t = dot(relative, d) / dot(d, d);
				if(c.index == 179) t = std::clamp(t, 0.0f, 1.0f);
				for(int j = 0; j < 3; ++j) result[j] = t * d[j] - relative[j];
			}
			else if(c.index == 179) result = sub(a, p);
			out = value_of(result); return c.args;
		}

		// 238 (0x47A660): destination plus height, or start plus height when that is below start.
		std::uint32_t ballistic_velocity(call& c, value& out)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value start, end, height; next_arg(c, start); next_arg(c, end); next_arg(c, height);
			out = value::vector(0, 0, 0);
			std::uint32_t base = dynamics_base(c, self, 0x14);
			if(!base || height.as_float() < 0) return c.args;
			float gravity = c.vm.memory().f32(base + 0x10);
			if(gravity == 0) return c.args;
			vec3 from = vec_of(start), to = vec_of(end);
			float apex = to[2] + height.as_float();
			if(apex < from[2]) apex = from[2] + height.as_float();
			float vertical = std::sqrt(2 * (apex - from[2]) * gravity);
			float discriminant = vertical * vertical + 2 * gravity * (from[2] - to[2]);
			if(discriminant < 0) return c.args;
			float time = (vertical + std::sqrt(discriminant)) / gravity;
			// The exe divides anyway; a jump to the same height with no apex (time 0) or a negative
			// gravity (NaN above) would put Inf or NaN into the actor's speed.
			if(!(time > 0) || !std::isfinite(vertical)) return c.args;
			out = value::vector((to[0] - from[0]) / time, (to[1] - from[1]) / time, vertical);
			return c.args;
		}

		// 140..144 (0x476F20/0x477CC0), 400 (0x470D60): graph field operations.
		std::uint32_t graph_node_for(live_memory& m, std::uint32_t graph, std::uint32_t waypoint)
		{
			std::set<std::uint32_t> seen;
			for(std::uint32_t node = graph ? safe_u32(m, graph) : 0; node && seen.insert(node).second; node = safe_u32(m, node))
				if(safe_u32(m, node + 0xC) == waypoint) return node;
			return 0;
		}
		std::uint32_t graph_fields(call& c, value& out)
		{
			value graph, from, to, data, mode;
			next_arg(c, graph); next_arg(c, from);
			live_memory& m = c.vm.memory();
			if(c.index == 144)
			{
				auto node = graph_node_for(m, graph.word(), from.word());
				out = value::of(0x2B, node ? safe_u32(m, node + 0x10) : 0);
				return c.args;
			}
			next_arg(c, to);
			out = c.index == 140 ? value::of(0x2B, 0) : value::integer(-1);
			if(!graph.word()) return c.args; // native null-graph path skips further evaluation
			if(c.index == 141 || c.index == 143) next_arg(c, data);
			if(c.index == 141) next_arg(c, mode);
			std::uint32_t first = from.word() ? graph_node_for(m, graph.word(), from.word()) : 0;
			std::uint32_t last = to.word() ? graph_node_for(m, graph.word(), to.word()) : 0;
			std::uint32_t list = first ? safe_u32(m, first + 0x18) : 0;
			std::set<std::uint32_t> seen;
			for(std::uint32_t link = list ? safe_u32(m, list) : 0; last && link && seen.insert(link).second; link = safe_u32(m, link))
				if(safe_u32(m, link + 0xC) == last)
				{
					if(c.index == 140) out = value::of(0x2B, safe_u32(m, link + 0x10));
					else if(c.index == 142) out = value::integer(std::int32_t(safe_u32(m, link + 0x18)));
					else
					{
						if(c.index == 143 && m.contains(link + 0x18, 4)) m.write(link + 0x18, data.word());
						else if(c.index == 141 && m.contains(link + 0x10, 4))
						{
							std::uint32_t bits = m.u32(link + 0x10);
							switch(mode.word())
							{
							case 0: case 2: bits |= data.word(); break;
							case 1: case 3: bits = data.word(); break;
							case 4: bits &= ~data.word(); break;
							case 5: bits = 0; break;
							}
							m.write(link + 0x10, bits);
						}
						out = value::integer(0);
					}
					break;
				}
			return c.args;
		}
		std::uint32_t reset_graph_fields(call& c)
		{
			value graph; next_arg(c, graph);
			live_memory& m = c.vm.memory();
			std::set<std::uint32_t> nodes;
			for(std::uint32_t node = graph.word() ? safe_u32(m, graph.word()) : 0; node && nodes.insert(node).second; node = safe_u32(m, node))
			{
				if(m.contains(node + 0x10, 8)) m.write(node + 0x10, m.u32(node + 0x14));
				std::uint32_t list = safe_u32(m, node + 0x18);
				std::set<std::uint32_t> links;
				for(std::uint32_t link = list ? safe_u32(m, list) : 0; link && links.insert(link).second; link = safe_u32(m, link))
					if(m.contains(link + 0x10, 16))
					{ m.write(link + 0x10, m.u32(link + 0x14)); m.write(link + 0x18, m.u32(link + 0x1C)); }
			}
			return c.args;
		}

		// 91 (0x467970 case 0x5B -> 0x45C1A0/0x45BF30): invalidate a stamped actor and its tree.
		std::uint32_t rerun_actor(call& c)
		{
			value who; next_arg(c, who);
			auto& m = c.vm.memory();
			auto actor = actor_value(c.vm, who), standard = actor ? safe_u32(m, actor + 4) : 0;
			auto frame = c.vm.frame_number();
			if(!standard || !m.contains(standard + 0x18, 4) || m.u32(standard + 0x18) != frame) return c.args;
			m.write(standard + 0x18, frame - 1);
			std::vector<std::uint32_t> pending{super_object_value(c.vm, who)};
			std::set<std::uint32_t> seen;
			while(!pending.empty())
			{
				auto so = pending.back(); pending.pop_back();
				if(!so || !seen.insert(so).second || !m.contains(so, 0x2c)) continue;
				if(m.u32(so + 0x28) != 0xffffffffu) m.write(so + 0x28, frame ? frame - 1 : 0xfffffffeu);
				std::set<std::uint32_t> siblings;
				for(auto child = safe_u32(m, so + 8); child && siblings.insert(child).second; child = safe_u32(m, child + 0x14)) pending.push_back(child);
			}
			return c.args;
		}

		// 342 (0x46E2A0 case 0x156 -> 0x4188F0): set the byte limit and reset the signed counter.
		std::uint32_t set_animation_limit(call& c)
		{
			auto self = c.vm.target(c.self, true); value v; next_arg(c, v);
			auto& m = c.vm.memory(); auto data = actor_part(c.vm, self, actor_field::data_3d);
			if(data && m.contains(data + 0x103, 2))
			{
				auto limit = std::uint8_t(v.as_int()); m.write(data + 0x103, limit);
				if(int(limit) <= int(std::int8_t(m.u8(data + 0x104)))) m.write<std::uint8_t>(data + 0x104, 0);
			}
			return c.args;
		}

		// 56 (0x48AE60): the named actor has already begun this frame's update.
		std::uint32_t updated_this_frame(call& c, bool& result)
		{
			value who; next_arg(c, who);
			live_memory& m = c.vm.memory();
			std::uint32_t actor = actor_value(c.vm, who), standard = actor ? safe_u32(m, actor + 4) : 0;
			result = standard && safe_u32(m, standard + 0x18) == c.vm.frame_number();
			return c.args;
		}

		// Scalar speed forms (0x46CE00): X/Y/Z, XY, XYZ in local/world axes.
		// The third world group writes the first vector in the native handler too.
		std::uint32_t speed_components(call& c)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			struct group { unsigned first, offset, bit, world; bool global; };
			constexpr group groups[] = {
				{183,0x24,0x20000,0x4000,true}, {189,0x30,0x100000,0x8000,false},
				{195,0x30,0x100000,0x8000,true}, {202,0x190,0x800000,0x10000,false},
				{208,0x24,0x800000,0x10000,true}, {281,0x19C,0x4000000,0,true}
			};
			group g{};
			for(auto candidate : groups) if(c.index >= candidate.first && c.index <= candidate.first + (candidate.first == 281 ? 3 : 4)) g = candidate;
			bool clearing = c.index >= 285;
			unsigned form = clearing ? c.index - 285 : c.index - g.first;
			if(c.index >= 281) { g = groups[5]; if(form == 3) form = 4; }
			unsigned first_axis = form < 3 ? form : 0, count = form < 3 ? 1 : form == 3 ? 2 : 3;
			std::array<value, 3> values;
			if(!clearing) for(unsigned j = 0; j < count; ++j) next_arg(c, values[j]);
			// Ask only for what is written: the flags, and the speeds' own fields when setting them
			// (+0x24/+0x30 fit a basic block, +0x190/+0x19C a medium one).
			const std::uint32_t needed = clearing ? 0x0C : g.offset + (first_axis + count) * 4;
			std::uint32_t base = dynamics_base(c, self, needed);
			if(!base) return c.args;
			live_memory& m = c.vm.memory();
			std::uint32_t mask = 0;
			for(unsigned j = 0; j < count; ++j)
			{
				mask |= g.bit << (first_axis + j);
				if(!clearing) m.write(base + g.offset + (first_axis + j) * 4, values[j].word());
			}
			std::uint32_t flags = m.u32(base + 8);
			if(clearing) flags &= ~mask;
			else { flags |= mask; flags = g.global ? flags | g.world : flags & ~g.world; }
			m.write(base + 8, flags);
			return c.args;
		}

		// 311 (0x488DC0 -> 0x42DE30): secondary dynamics vector at +0x10.
		std::uint32_t secondary_dynamics_vector(call& c, value& out)
		{
			auto self = c.vm.target(c.self, true);
			auto dynamics = actor_part(c.vm, self, actor_field::dynamics);
			live_memory& m = c.vm.memory();
			auto block = dynamics ? safe_u32(m, dynamics + 4) : 0;
			if(block && m.contains(block + 0x10, 12)) out = value_of(read3(m, block + 0x10));
			return c.args;
		}

		// 364 (0x46FF00): two high-word masks in the target's actor +0x2C block.
		std::uint32_t high_word_masks(call& c)
		{
			auto self = c.vm.target(c.self, true);
			auto block = actor_part(c.vm, self, 0x2C);
			if(!block) return c.args;
			value first, second; next_arg(c, first); next_arg(c, second);
			live_memory& m = c.vm.memory();
			if(m.contains(block, 8)) { m.write(block, first.word() << 16); m.write(block + 4, second.word() << 16); }
			return c.args;
		}

		// 70..80 (0x47D190): packed byte percentages, value type 0x27.
		// The native add helper 0x47D5D0 swaps the second input's middle bytes.
		std::uint32_t percentage_channels(call& c, value& out)
		{
			value a, b;
			std::uint32_t packed = 0;
			if(c.index == 75 || c.index == 76)
			{
				unsigned count = c.index == 75 ? 4 : 3;
				for(unsigned j = 0; j < count; ++j)
				{ next_arg(c, a); packed |= std::uint32_t(std::clamp(a.as_int(), 0, 100)) << (j * 8); }
			}
			else
			{
				next_arg(c, a);
				if(c.index >= 77)
				{
					out = value::integer(std::min(100u, (a.word() >> ((c.index - 77) * 8)) & 255));
					return c.args;
				}
				next_arg(c, b);
				std::uint32_t right = c.index == 70 ? b.word() : std::uint32_t(std::uint8_t(b.as_int())) << ((c.index - 71) * 8);
				constexpr unsigned shifts[] = {0, 16, 8, 24};
				for(unsigned j = 0; j < 4; ++j)
					packed |= std::min(100u, ((a.word() >> (j * 8)) & 255) + ((right >> shifts[j]) & 255)) << (j * 8);
			}
			out = value::of(0x27, packed); return c.args;
		}

		// 121 (0x4770F0 -> 0x47F960): minimum-cost path restricted by actor capabilities.
		std::uint32_t shortest_graph_path(call& c, value& out, std::map<std::uint32_t, graph_path>& paths)
		{
			auto self = c.vm.target(c.self, true);
			value graph, from, to; next_arg(c, graph); next_arg(c, from); next_arg(c, to);
			out = value::integer(0);
			live_memory& m = c.vm.memory();
			if(!graph.word() || !actor_part(c.vm, self, 0x18)) return c.args;
			graph_path& path = paths[self]; path = {};
			auto start = graph_node_for(m, graph.word(), from.word());
			auto finish = graph_node_for(m, graph.word(), to.word());
			if(!start || !finish) return c.args;
			auto standard = actor_part(c.vm, self, actor_field::standard_game);
			std::uint32_t allowed = standard ? safe_u32(m, standard + 0x1C) : 0;
			struct candidate { std::uint32_t node, parent, capability; std::int64_t cost; };
			std::vector<candidate> open{{start, 0, 0, 0}};
			std::map<std::uint32_t, candidate> closed;
			while(!open.empty())
			{
				auto best = std::min_element(open.begin(), open.end(), [](const candidate& a, const candidate& b) { return a.cost < b.cost; });
				candidate current = *best; open.erase(best); closed.emplace(current.node, current);
				if(current.node == finish) break;
				auto list = safe_u32(m, current.node + 0x18);
				std::set<std::uint32_t> seen;
				for(auto link = list ? safe_u32(m, list) : 0; link && seen.insert(link).second; link = safe_u32(m, link))
				{
					auto next = safe_u32(m, link + 0xC), capability = safe_u32(m, link + 0x10);
					if(!next || closed.contains(next) || !(capability & allowed)) continue;
					std::int64_t cost = current.cost + std::int32_t(safe_u32(m, link + 0x18));
					auto queued = std::find_if(open.begin(), open.end(), [&](const candidate& a) { return a.node == next; });
					candidate replacement{next, current.node, capability, cost};
					if(queued == open.end()) open.push_back(replacement);
					else if(cost < queued->cost) *queued = replacement;
				}
			}
			if(!closed.contains(finish)) return c.args;
			for(auto node = finish; node; node = closed.at(node).parent)
				path.entries.push_back({node, safe_u32(m, node + 0xC), closed.at(node).capability});
			std::reverse(path.entries.begin(), path.entries.end());
			// Each entry carries the outgoing link; the search remembered the incoming one.
			for(std::size_t j = 0; j + 1 < path.entries.size(); ++j) path.entries[j].capability = path.entries[j + 1].capability;
			path.entries.back().capability = 0;
			out = value::integer(int(path.entries.size()));
			return c.args;
		}

		// 97..99/216 (0x468970 -> 0x419530): channel entry byte +0x10.
		std::uint32_t channel_enabled(call& c)
		{
			value arg;
			if(c.index != 216) next_arg(c, arg);
			auto data = actor_part(c.vm, c.self, actor_field::data_3d);
			live_memory& m = c.vm.memory();
			auto table = data ? safe_u32(m, data + 0x90) : 0;
			unsigned count = data ? safe_u32(m, data + 0x94) : 0;
			unsigned first = arg.word() & 0xFFFF, limit = first + 1;
			const bool lock = c.index == 97 || c.index == 98;
			if(!table)
			{
				const bool all = c.index == 216 || (c.index != 98 && first == 0xFFFF);
				const auto channels = c.vm.posed_channels(c.self);
				if(c.index == 98)
				{
					first = 0;
					limit = std::clamp(arg.as_int(), 0, 255);
				}
				for(const auto& [part, parent, world] : channels)
					if(all || (std::uint16_t(part.id) >= first && std::uint16_t(part.id) < limit))
						c.vm.lock_channel(c.self, part.id, lock, part.local);
				if(!lock && all)
					c.vm.unlock_channels(c.self);
				else if(!lock)
					c.vm.unlock_channel(c.self, std::int16_t(first));
				return c.args;
			}
			if(c.index == 216 || first == 0xFFFF) { first = 0; limit = count; }
			if(c.index == 98) { first = 0; limit = std::int32_t(arg.word()) > 0 ? std::min(arg.word(), count) : 0; }
			for(unsigned j = first; j < limit; ++j)
				if(m.contains(table + j * 20 + 16)) m.write<std::uint8_t>(table + j * 20 + 16, lock ? 1 : 0);
			return c.args;
		}

		// 148 (0x477F90 -> 0x40FE50): current animation's frame count.
		std::uint32_t animation_frame_count(call& c, value& out)
		{
			auto data = actor_part(c.vm, c.vm.target(c.self, true), actor_field::data_3d);
			live_memory& m = c.vm.memory();
			auto state = data ? safe_u32(m, data + 4) : 0, animation = state ? safe_u32(m, state + 4) : 0;
			out = value::integer(animation && m.contains(animation, 2) ? m.read<std::uint16_t>(animation) : 0);
			return c.args;
		}

		// 118 (0x477A80): cheapest outgoing link whose capabilities overlap a mask.
		std::uint32_t cheapest_neighbor(call& c, value& out)
		{
			value graph, from, mask; next_arg(c, graph); next_arg(c, from); next_arg(c, mask);
			live_memory& m = c.vm.memory();
			auto node = graph_node_for(m, graph.word(), from.word()), list = node ? safe_u32(m, node + 0x18) : 0;
			out = value::of(value_type::waypoint, 0);
			std::int32_t best = 0x7FFFFFFF;
			std::set<std::uint32_t> seen;
			for(auto link = list ? safe_u32(m, list) : 0; link && seen.insert(link).second; link = safe_u32(m, link))
				if((safe_u32(m, link + 0x10) & mask.word()) && std::int32_t(safe_u32(m, link + 0x18)) < best)
				{
					best = std::int32_t(safe_u32(m, link + 0x18));
					auto neighbor = safe_u32(m, link + 0xC);
					out = value::of(value_type::waypoint, neighbor ? safe_u32(m, neighbor + 0xC) : 0);
				}
			return c.args;
		}

		// 395 (0x4713E0): graph node capability modes (including native mode-4 fallthrough).
		std::uint32_t graph_node_bits(call& c)
		{
			value graph, waypoint, mask, mode; next_arg(c, graph); next_arg(c, waypoint); next_arg(c, mask); next_arg(c, mode);
			live_memory& m = c.vm.memory();
			unsigned how = mode.word() & 255;
			if(how == 2 || how == 3)
			{
				std::set<std::uint32_t> seen;
				for(auto node = graph.word() ? safe_u32(m, graph.word()) : 0; node && seen.insert(node).second; node = safe_u32(m, node))
					if(m.contains(node + 0x10, 4)) m.write(node + 0x10, how == 2 ? m.u32(node + 0x10) & ~mask.word() : 0u);
			}
			auto node = graph_node_for(m, graph.word(), waypoint.word());
			if(node && m.contains(node + 0x10, 4))
			{
				auto bits = m.u32(node + 0x10);
				if(how == 0 || how == 2) bits |= mask.word();
				else if(how == 1 || how == 3) bits = mask.word();
				else if(how == 4 || how == 5) bits = 0;
				m.write(node + 0x10, bits);
			}
			return c.args;
		}

		// 270..272 (0x47AE10): the standard-game bytes written by 438/439.
		std::uint32_t standard_byte(call& c, value& out)
		{
			auto standard = actor_part(c.vm, c.vm.target(c.self, true), actor_field::standard_game);
			unsigned offset = c.index == 270 ? 0x33 : c.index == 271 ? 0x2A : 0x2B;
			out = value::integer(standard && c.vm.memory().contains(standard + offset) ? c.vm.memory().u8(standard + offset) : 0);
			return c.args;
		}

		// 107/108/110..112 (0x48B7A0): all/any capability bits, or a byte-numbered bit.
		std::uint32_t capability_test(call& c, bool& result)
		{
			auto self = c.vm.target(c.self, true);
			value a, b;
			std::uint32_t bits = 0;
			if(c.index <= 108) { next_arg(c, a); bits = a.word(); }
			else
			{
				auto standard = actor_part(c.vm, self, actor_field::standard_game);
				bits = standard ? safe_u32(c.vm.memory(), standard + 0x1C) : 0;
			}
			next_arg(c, b);
			std::uint32_t mask = b.word();
			if(c.index == 112)
			{
				unsigned bit = mask & 255;
				if(bit > 31) { result = false; return c.args; }
				mask = 1u << bit;
			}
			result = c.index == 108 || c.index == 111 ? (bits & mask) != 0 : (bits & mask) == mask;
			return c.args;
		}

		// 239 (0x47A150): primary dynamics animation-motion vector +0x54.
		std::uint32_t animation_motion_vector(call& c, value& out)
		{
			auto base = dynamics_base(c, c.vm.target(c.self, true), 0x60);
			out = base ? value_of(read3(c.vm.memory(), base + 0x54)) : value::real(0);
			return c.args;
		}

		// 333 (0x46E360): super object flag 0x1 (+0x30): set by 0, cleared by anything else. The cage
		// uses both.
		std::uint32_t super_object_flag_1(call& c)
		{
			// The exe takes the "actor:" target before the arguments (sweep 2026-11-22).
			std::uint32_t so = c.vm.target(c.self, true);
			value v;
			next_arg(c, v);
			live_memory& m = c.vm.memory();
			if(so && m.contains(so + 0x30, 4))
			{
				std::uint32_t flags = m.u32(so + 0x30);
				m.write<std::uint32_t>(so + 0x30, v.as_int() ? flags & ~1u : flags | 1u);
			}
			return c.args;
		}

		// 32/33 retain, 36/37 drop (0x4682B0): drop the list's actors of a family (3D data +0x14). 37 (case
		// 0x25): those of an AI model (brain -> mind -> model).
		std::uint32_t list_drop(call& c)
		{
			value list, what;
			next_arg(c, list);
			next_arg(c, what);
			live_memory& m = c.vm.memory();
			std::uint32_t at = list.word();
			if(!at || !m.contains(at, 4))
				return c.args;
			auto matches = [&](std::uint32_t so) {
				std::uint32_t actor = c.vm.actor_of(so);
				if(!actor)
					return false;
				if(c.index == 32 || c.index == 36)
				{
					std::uint32_t data = m.u32(actor);
					return data && m.u32(data + 0x14) == what.word();
				}
				std::uint32_t brain = m.u32(actor + 0x0C);
				std::uint32_t mind = brain ? m.u32(brain) : 0;
				return mind && m.u32(mind) == what.word();
			};
			std::uint8_t count = m.u8(at + actor_list::count);
			std::uint8_t kept = 0;
			for(std::uint8_t i = 0; i < count; i++)
			{
				std::uint32_t so = m.u32(at + actor_list::entries + 4u * i);
				if(matches(so) == (c.index == 32 || c.index == 33))
					m.write<std::uint32_t>(at + actor_list::entries + 4u * kept++, so);
			}
			m.write<std::uint8_t>(at + actor_list::count, kept);
			return c.args;
		}

		// 11 (0x472450, case 0xB): whether the actor's transparency level counts. 0 sets draw flag 8
		// (opaque, the default most actors are saved with), anything else clears it. Kept in the
		// super object (+0x2C) and the 3D data (+0xE8), like procedure 13's bits.
		std::uint32_t transparency_on(call& c)
		{
			// The exe takes the "actor:" target before the arguments (sweep 2026-11-22).
			std::uint32_t so = c.vm.target(c.self, true);
			value on;
			next_arg(c, on);
			live_memory& m = c.vm.memory();
			if(!so || !m.contains(so + 0x2C, 4))
				return c.args;
			std::uint32_t flags = m.u32(so + 0x2C);
			flags = on.as_float() == 0 ? flags | 8u : flags & ~8u;
			m.write<std::uint32_t>(so + 0x2C, flags);
			if(std::uint32_t actor = c.vm.actor_of(so))
				if(std::uint32_t data = m.u32(actor); data && m.contains(data + 0xE8, 4))
					m.write<std::uint32_t>(data + 0xE8, flags);
			return c.args;
		}

		// 12 (0x472450, case 0xC): the actor's transparency level, 0 (gone) .. 255 (solid), negative
		// as 0, at super object +0x38 (f32). 0x40F260 hands it to the super objects in the 3D data's
		// list at +0x98 (entry: super object, -, next), those without flag 0x10000 at +0x30, and
		// passes draw flag 8 on to them. The intro's Ubisoft logo fades in and out this way.
		std::uint32_t transparency_level(call& c)
		{
			// The exe takes the "actor:" target before the arguments (sweep 2026-11-22).
			std::uint32_t so = c.vm.target(c.self, true);
			value level;
			next_arg(c, level);
			live_memory& m = c.vm.memory();
			if(!so || !m.contains(so + 0x38, 4))
				return c.args;
			float v = level.as_float();
			v = v < 0 ? 0.0f : std::min(v, 255.0f);
			m.write<float>(so + 0x38, v);
			std::uint32_t actor = c.vm.actor_of(so);
			std::uint32_t data = actor ? m.u32(actor) : 0;
			std::uint32_t flags = m.u32(so + 0x2C);
			int guard = 0;
			for(std::uint32_t e = data && m.contains(data + 0x98, 4) ? m.u32(data + 0x98) : 0; e && m.contains(e, 12) && guard++ < 256; e = m.u32(e + 8))
			{
				std::uint32_t child = m.u32(e);
				if(!child || !m.contains(child + 0x38, 4) || (m.u32(child + 0x30) & 0x10000))
					continue;
				m.write<float>(child + 0x38, v);
				if(flags & 8)
					m.write<std::uint32_t>(child + 0x2C, m.u32(child + 0x2C) | 8u);
			}
			return c.args;
		}

		// 14/16 (0x472450 cases 0xE/0x10): set transparency on an animation part.
		std::uint32_t part_transparency(call& c)
		{
			// The exe takes the "actor:" target before the arguments (sweep 2026-11-22).
			auto self = c.vm.target(c.self, true);
			value channel, setting; next_arg(c, channel); next_arg(c, setting);
			auto& m = c.vm.memory();
			auto data = actor_part(c.vm, self, actor_field::data_3d);
			auto table = data ? safe_u32(m, data + 0x90) : 0;
			auto part = table ? safe_u32(m, table + (channel.word() & 0xffffu) * 20) : 0;
			if(!table)
			{
				const auto id = std::uint16_t(channel.word());
				if(!data || id >= 255) return c.args;
				auto& draw = c.vm.edit_channel_appearance(self, std::int16_t(id));
				if(c.index == 14)
				{
					draw.transparent = setting.as_float() != 0;
					if(!*draw.transparent) draw.alpha.reset();
				}
				else draw.alpha = std::clamp(setting.as_float() / 255.0f, 0.0f, 1.0f);
				return c.args;
			}
			if(!part || !m.contains(part + 0x38, 4)) return c.args;
			if(c.index == 14)
			{
				auto flags = safe_u32(m, self + 0x2c);
				if(setting.word() == 0) { flags |= 8; m.write(part + 0x30, m.u32(part + 0x30) & ~0x10000u); }
				else flags &= ~8u;
				m.write(part + 0x2c, flags);
			}
			else
			{
				m.write(part + 0x30, m.u32(part + 0x30) | 0x10000u);
				m.write<float>(part + 0x38, std::clamp(setting.as_float(), 0.0f, 255.0f));
			}
			return c.args;
		}

		// 13 (0x472D60): bit n (0..31) of an actor's draw flags: 0 clears, 1 sets, 2 flips. Kept in
		// the super object (+0x2C) and the 3D data (+0xE8).
		std::uint32_t draw_flag(call& c)
		{
			value who, bit, mode;
			next_arg(c, who);
			next_arg(c, bit);
			next_arg(c, mode);
			live_memory& m = c.vm.memory();
			std::uint32_t so = c.vm.super_object_of(actor_value(c.vm, who));
			std::int32_t b = bit.as_int();
			if(!so || b < 0 || b >= 32)
				return c.args;
			std::uint32_t data = m.u32(c.vm.actor_of(so));
			// Without 3D data, change the bit in the super object's own copy rather than wiping the rest.
			std::uint32_t flags = data ? m.u32(data + 0xE8) : m.u32(so + 0x2C);
			std::uint32_t mask = 1u << b;
			std::int32_t how = mode.as_int();
			if(how == 2)
				how = (flags & mask) == 0;
			if(how == 0)
				flags &= ~mask;
			else if(how == 1)
				flags |= mask;
			else
				return c.args;
			m.write<std::uint32_t>(so + 0x2C, flags);
			if(data)
				m.write<std::uint32_t>(data + 0xE8, flags);
			return c.args;
		}

		// 94 (0x468730 case 0x5E): the object list (what its parts look like) at 3D data +0x10.
		std::uint32_t set_object_list(call& c)
		{
			value list;
			next_arg(c, list);
			live_memory& m = c.vm.memory();
			// No "actor:" target for procedure 94 (table flag 0): a pending one stays for the next call.
			std::uint32_t actor = c.vm.actor_of(c.vm.target(c.self, false));
			std::uint32_t data = actor ? m.u32(actor) : 0;
			if(data)
				m.write<std::uint32_t>(data + 0x10, list.word());
			return c.args;
		}

		// 115, 117, 118, 119 (0x4691E0): play a sound: the argument is a sound event node, whose slot
		// holds the event id once the .snd files are applied. Queued for the engine's sound player.
		std::uint32_t play_sound(call& c)
		{
			// 115 sounds from an actor, whose ground picks footstep variants; 117..119 from nowhere.
			// 115 takes the "actor:" target before its argument; 117..119 take none (table flag 0),
			// leaving it for the next call (sweep 2026-11-22).
			std::uint32_t source = c.vm.target(c.self, c.index == 115);
			value v;
			next_arg(c, v);
			if(v.word())
				c.vm.play_sound(v.word(), source, c.index, c.index == 115 ? c.vm.ground_sound_type(source) : -1);
			return c.args;
		}

		// --- More conditions ---------------------------------------------------------------------

		// 27..32 (0x48A330): the contact flags of the actor's dynamics report (dynamics base +0x150,
		// flags at +4), filled by collisions (milestone 3c).
		std::uint32_t contact(call& c, bool& result)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			live_memory& m = c.vm.memory();
			std::uint32_t base = dynamics_base(c, self, 0x154);
			std::uint32_t report = base ? m.u32(base + 0x150) : 0;
			result = false;
			if(!report || !m.contains(report + 4, 4))
				return c.args;
			std::uint32_t flags = m.u32(report + 4);
			switch(c.index)
			{
			case 27: result = flags & 0x01; break;
			case 28: result = flags & 0x04; break;
			case 29: result = flags == 0; break;
			case 30: result = flags & 0x10; break;
			case 31: result = flags & 0x10000; break;
			case 32: result = flags & 0x40; break;
			}
			return c.args;
		}

		// 34..37 (0x48A4F0): the actor's own zone that made a contact (slot +0x1C, its game material)
		// has all the given collide flags: 34 the slot-1 contact (word bit 0x1), 35 the wall (0x4,
		// slot 2), 37 slot 5 (0x10); 36 is true when there is no contact at all or the first of
		// those present does NOT have them. Rayman's macro 3 grabs a ledge on 34 with 0x8 (his
		// ledge probes); his landing skips contacts that are probes.
		std::uint32_t own_zone_flags(call& c, bool& result)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value mask;
			next_arg(c, mask);
			live_memory& m = c.vm.memory();
			std::uint32_t base = dynamics_base(c, self, 0x154);
			std::uint32_t report = base ? safe_u32(m, base + 0x150) : 0;
			result = false;
			if(!report || !m.contains(report, 0x100))
				return c.args;
			std::uint32_t word = m.u32(report + 4);
			std::uint16_t want = std::uint16_t(mask.as_int());
			auto has = [&](std::uint32_t slot) {
				std::uint32_t material = m.u32(report + 8 + slot * 0x28 + 0x1C);
				if(!material || material == 0xCDCDCDCDu || !m.contains(material + 0xC, 4))
					return false;
				std::uint32_t collide = m.u32(material + 0xC);
				if(!collide || collide == 0xFFFFFFFFu || !m.contains(collide + 2, 2))
					return false;
				return (m.read<std::uint16_t>(collide + 2) & want) == want;
			};
			switch(c.index)
			{
			case 34: result = (word & 1) && has(1); break;
			case 35: result = (word & 4) && has(2); break;
			case 37: result = (word & 0x10) && has(5); break;
			case 36:
				if(word == 0)
					result = true;
				else if(word & 1)
					result = !has(1);
				else if(word & 4)
					result = !has(2);
				else if(word & 0x10)
					result = !has(5);
				else
					result = true;
				break;
			}
			return c.args;
		}

		// 65 (0x48A950): the two numbers share a bit. 72: the game mode (0x500380) isn't 9.
		std::uint32_t bits_overlap(call& c, bool& result)
		{
			if(c.index == 72)
			{
				result = true;
				return c.args;
			}
			value a, b;
			next_arg(c, a);
			next_arg(c, b);
			result = (std::uint32_t(a.as_int()) & std::uint32_t(b.as_int())) != 0;
			return c.args;
		}

		// 74 (0x48B190): an actor stands inside a waypoint's sphere (position, radius at +0xC).
		std::uint32_t inside_waypoint(call& c, bool& result)
		{
			value who, waypoint;
			next_arg(c, who);
			next_arg(c, waypoint);
			live_memory& m = c.vm.memory();
			std::uint32_t so = c.vm.super_object_of(actor_value(c.vm, who));
			std::uint32_t w = waypoint.word();
			result = false;
			if(!so || !w || !m.contains(w, 0x14))
				return c.args;
			vec3 d = sub(waypoint_position(m, w), position_of(c.vm, so));
			float r = m.f32(w + 0xC);
			result = dot(d, d) <= r * r;
			return c.args;
		}

		// 78 (0x48B0C0): the current state's flags (+0x2B) share a bit with the mask.
		std::uint32_t state_flag(call& c, bool& result)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value mask;
			next_arg(c, mask);
			live_memory& m = c.vm.memory();
			std::uint32_t data = actor_part(c.vm, self, actor_field::data_3d);
			std::uint32_t s = data ? m.u32(data + 4) : 0;
			result = s && (m.u8(s + 0x2B) & std::uint32_t(mask.as_int())) != 0;
			return c.args;
		}

		// 103 (0x48B2D0): the vector is (nearly) zero.
		std::uint32_t is_zero_vector(call& c, bool& result)
		{
			value v;
			next_arg(c, v);
			vec3 a = vec_of(v);
			result = std::abs(a[0]) < 1e-5f && std::abs(a[1]) < 1e-5f && std::abs(a[2]) < 1e-5f;
			return c.args;
		}

		// --- Transform procedures ----------------------------------------------------------------

		// 136 (0x4697D0): turn the actor about the vertical by an angle in degrees (0x49CBF0 = pi/180;
		// 0x432EE0 turns the dynamics' next matrix, not with end flag 0x80). Positive turns X towards
		// Y. Rayman's reflex 9 lines him up with the pillars this way (node 34 gives the direction).
		std::uint32_t turn_by(call& c)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value v;
			next_arg(c, v);
			live_memory& m = c.vm.memory();
			std::uint32_t base = dynamics_base(c, self, 0x10);
			if(base && (m.u32(base + 0xC) & 0x80))
				return c.args;
			std::uint32_t t = m.u32(self + 0x24);
			float a = v.as_float() * 0.0174532924f;
			if(!t || !m.contains(t, 0x58) || a == 0)
				return c.args;
			float cs = std::cos(a), sn = std::sin(a);
			auto turn = [&](const vec3& d) { return vec3{ d[0] * cs - d[1] * sn, d[0] * sn + d[1] * cs, d[2] }; };
			set_axes(m, t, turn(rotation_row(m, t, 0)), turn(rotation_row(m, t, 1)), turn(rotation_row(m, t, 2)));
			return c.args;
		}

		// 0x432EE0: rotate the dynamics matrix and publish it to our actor transform.
		void turn_dynamics(interpreter& vm, std::uint32_t self, std::uint32_t base, float angle)
		{
			auto& m = vm.memory(); if(!base || (m.u32(base + 0xc) & 0x80) || angle == 0) return;
			auto t = base + 0xD0;
			// The original mechanics keeps this matrix current. Our actor transform is
			// authoritative, including turns made by script procedures since the last move.
			if(auto transform = transform_of(vm, self); transform && m.contains(transform, 0x58))
				for(std::uint32_t i = 0; i < 0x58; i += 4)
					m.write<std::uint32_t>(t + i, m.u32(transform + i));
			vec3 x = read3(m, t + 0x10), y = read3(m, t + 0x1C), z = read3(m, t + 0x28);
			if(m.u32(t) < 3) { x = {1,0,0}; y = {0,1,0}; z = {0,0,1}; m.write<std::uint32_t>(t, 1); }
			float cs = std::cos(angle), sn = std::sin(angle);
			if(m.u32(base + 8) & 8)
			{
				auto turn = [&](vec3 v) { return vec3{ cs*v[0] - sn*v[1], sn*v[0] + cs*v[1], v[2] }; };
				x = turn(x); y = turn(y); z = turn(z);
			}
			else
			{
				vec3 old = x;
				for(unsigned i = 0; i < 3; ++i) { x[i] = cs*old[i] + sn*y[i]; y[i] = -sn*old[i] + cs*y[i]; }
			}
			set_axes(m, t, x, y, z);
			// Our mechanics publishes the actor transform directly instead of base +0xD0.
			if(auto transform = transform_of(vm, self)) set_axes(m, transform, x, y, z);
		}

		// 135 (0x4697D0 -> 0x432EE0): integrate a degrees-per-second turn.
		std::uint32_t spin_dynamics(call& c)
		{
			auto self = c.vm.target(c.self, true); value speed; next_arg(c, speed);
			auto base = dynamics_base(c, self, 0x128);
			turn_dynamics(c.vm, self, base, speed.as_float() * float(c.vm.frame_ms()) * (0.0174532925199433f / 1000.0f));
			return c.args;
		}

		// 415/416 (0x471570 cases 0x19f/0x1a0 -> 0x432EE0): turn toward a world point.
		std::uint32_t turn_toward_point(call& c)
		{
			auto self = c.vm.target(c.self, true); value point, speed; next_arg(c, point); next_arg(c, speed);
			auto& m = c.vm.memory(); auto t = transform_of(c.vm, self); auto base = dynamics_base(c, self, 0x128);
			if(!t || !base) return c.args;
			auto p = in_frame(m, t, vec_of(point)); float planar = std::hypot(p[0], p[1]);
			if(planar == 0) return c.args;
			float yaw = std::acos(std::clamp(-p[1] / planar, -1.0f, 1.0f));
			float cap = std::abs(speed.as_float()) * 0.0174532925199433f;
			if(c.index == 416) cap *= float(c.vm.frame_ms()) * 0.001f;
			yaw = std::min(yaw, cap); if(p[0] < 0) yaw = -yaw;
			turn_dynamics(c.vm, self, base, yaw); return c.args;
		}

		// 138 (0x472100 case 0x8A -> 0x433020): face the other actor.
		std::uint32_t face_actor(call& c)
		{
			auto self = c.vm.target(c.self, true); value v; next_arg(c, v); auto other = super_object_value(c.vm, v);
			auto& m = c.vm.memory(); auto base = dynamics_base(c, self, 0x128);
			if(!other || !base || (m.u32(base + 0xc) & 0x80)) return c.args;
			auto direction = sub(position_of(c.vm, other), position_of(c.vm, self));
			if(length(direction) == 0) return c.args;
			// Up comes from the actor's own transform: ours is the one that is kept current, the
			// dynamics copy at +0xD0 can be stale or a type 1/2 without rows (turn_dynamics too).
			auto t = base + 0xd0;
			auto transform = transform_of(c.vm, self);
			auto z = transform && m.contains(transform, 0x58) ? rotation_row(m, transform, 2) : vec3{ 0, 0, 1 };
			auto y = normalised(vec3{-direction[0], -direction[1], -direction[2]});
			auto x = cross(y, z);
			if(length(x) < 1e-6f) return c.args; // the other actor straight above or below: no turn
			y = cross(z, x); set_axes(m, t, x, y, z);
			if(transform) set_axes(m, transform, x, y, z);
			return c.args;
		}

		// 81 (0x467770 case 0x51): the running intelligence starts its script over, and the scripts
		// stop for this frame (0x4808E0 with 0xB).
		std::uint32_t start_over(call& c)
		{
			c.vm.loops.clear(); // 0x467770 case 81
			c.vm.signal(flow::stop | flow::wait | flow::restart);
			return c.args;
		}

		// 79 (0x467770 -> 0x406490 -> 0x404BF0): return without saved actor/camera
		// transforms, by requesting game mode 8. The world reset runs between frames.
		std::uint32_t restart_level(call& c)
		{
			c.vm.return_player_placement.reset();
			c.vm.return_camera_placement.reset();
			c.vm.restart_mode.reset();
			c.vm.restart_requested = true;
			c.vm.stop_sounds_requested = true;
			return c.args;
		}

		// 92 (0x467C60 -> 0x4064D0): use the two actors as temporary return placements.
		std::uint32_t return_to_checkpoint(call& c)
		{
			value player, camera;
			next_arg(c, player);
			next_arg(c, camera);
			c.vm.request_checkpoint_return(super_object_value(c.vm, player), super_object_value(c.vm, camera));
			return c.args;
		}

		// 157 (0x46AB20, case 0x9D -> 0x46B864): put the actor itself at a position: its transform,
		// and the dynamics forgets its speed (0x432D30; the exe queues the move for the mechanics).
		// Rayman's ledge grab (macro 3) puts him at the hanging point this way.
		std::uint32_t place_self(call& c)
		{
			// The exe takes the "actor:" target before the arguments (sweep 2026-11-22).
			std::uint32_t so = c.vm.target(c.self, true);
			value where;
			next_arg(c, where);
			if(std::uint32_t t = transform_of(c.vm, so))
				write3(c.vm.memory(), t + 4, vec_of(where));
			// A queued move, not a teleport (that is 0x432DA0): the dynamics still collides it, so
			// it is recorded as where the mechanics left the actor (base +0x7C) and walls push it.
			// Rayman's pillar hold (reflex 9) re-places him every frame and the wall joining the
			// pillars must stop him.
			if(std::uint32_t base = dynamics_base(c, so, 0x88))
			{
				for(std::uint32_t at : { 0x3Cu, 0x40u, 0x44u })
					c.vm.memory().write<float>(base + at, 0.0f);
				write3(c.vm.memory(), base + 0x7C, vec_of(where));
			}
			return c.args;
		}

		// 160 (0x46AB20 case 0xA0): move the actor by a vector, in world axes when the second argument
		// is set, else in its own; queued like 157 (0x432D30), so the dynamics forgets its speed.
		// Rayman's shot starts 0.8 above his hand this way.
		std::uint32_t shift_self(call& c)
		{
			// The exe takes the "actor:" target before the arguments (sweep 2026-11-22).
			std::uint32_t so = c.vm.target(c.self, true);
			value by, world;
			next_arg(c, by);
			next_arg(c, world);
			std::uint32_t t = transform_of(c.vm, so);
			if(!t)
				return c.args;
			live_memory& m = c.vm.memory();
			std::array<float, 3> d = vec_of(by);
			if(!world.as_int())
			{
				std::array<float, 3> local = d;
				d = {};
				for(std::uint32_t k = 0; k < 3; k++)
					for(std::uint32_t i = 0; i < 3; i++)
						d[i] += local[k] * m.f32(t + 0x10 + k * 12 + i * 4);
			}
			std::array<float, 3> at{};
			for(std::uint32_t i = 0; i < 3; i++)
				at[i] = m.f32(t + 4 + i * 4) + d[i];
			write3(m, t + 4, at);
			if(std::uint32_t base = dynamics_base(c, so, 0x88))
			{
				for(std::uint32_t off : { 0x3Cu, 0x40u, 0x44u })
					m.write<float>(base + off, 0.0f);
				write3(m, base + 0x7C, at);
			}
			return c.args;
		}

		// 76..78 (0x472E90, 0x472F00, 0x472F30): loops inside a script. 76(n) runs what follows up
		// to its matching 77 n times (none: it goes on after that 77), 77 goes back while the count
		// lasts, 78(k) leaves k + 1 levels of loops at once. The exe shares a stack across handlers
		// (0x4E9420 return points, 0x4E9540 counts, 0x4E9660 the 76 nodes, depth 0x4B9BC4).
		// 0x472E20: the node after the 77 that closes the loop opened at `start` (nested 76/77 pairs
		// counted), or the script's end.
		std::uint32_t after_loop(const live_memory& m, std::uint32_t start)
		{
			int depth = 0;
			for(std::uint32_t node = start; m.contains(node, 8); node += 8)
			{
				std::uint8_t type = m.u8(node + 7);
				if(type == 8)
					return node;
				if(type == 4)
				{
					std::uint32_t p = m.u32(node);
					if(p == 76)
						depth++;
					else if(p == 77 && --depth < 1)
						return node + 8;
				}
			}
			return start + 8;
		}
		std::uint32_t loop_procedure(call& c)
		{
			live_memory& m = c.vm.memory();
			auto& stack = c.vm.loops;
			if(c.index == 76)
			{
				std::uint32_t node = c.args - 8;
				value n;
				next_arg(c, n);
				if(n.as_int() == 0)
					return after_loop(m, node);
				stack.push_back({ n.as_int(), c.args, node });
				return c.args;
			}
			if(c.index == 77)
			{
				if(!stack.empty())
				{
					if(--stack.back().count > 0)
						return stack.back().body;
					stack.pop_back();
				}
				return c.args;
			}
			value k;
			next_arg(c, k);
			if(stack.empty())
				return c.args;
			std::size_t levels = std::min<std::size_t>(std::size_t(std::max(0, k.as_int())), stack.size() - 1);
			std::uint32_t start = stack[stack.size() - 1 - levels].start;
			stack.resize(stack.size() - 1 - levels);
			return after_loop(m, start);
		}

		// 405/406 (0x471020 -> 0x40FD30): seek the current animation, or choose a random frame.
		std::uint32_t animation_seek(call& c)
		{
			// The actor is the "actor:" target (else the caller), read first; 405 has one argument,
			// the frame, 406 none (0x471020; the Hall of Doors calls procedure_405(1)).
			const auto self = c.vm.target(c.self, true);
			value frame;
			if(c.index == 405) next_arg(c, frame);
			const auto data = actor_part(c.vm, self, actor_field::data_3d);
			const auto requested = std::int16_t(frame.as_int());
			if(data) seek_animation(c.vm.memory(), data, c.index == 406 ? -32768 : (requested == -32768 ? -1 : requested));
			return c.args;
		}

		// 426/427 (0x471E40 -> 0x4536D0/0x453700): suspend/resume existing sound voices.
		std::uint32_t sound_group(call& c)
		{
			c.vm.play_sound(0, 0, c.index, -1);
			return c.args;
		}

		// 393 (0x470F20 -> 0x416D70): select a saved vertex colour set.
		std::uint32_t select_colour_set(call& c)
		{
			// The exe takes the "actor:" target before the arguments (sweep 2026-11-22).
			const auto self = c.vm.target(c.self, true);
			value selected;
			next_arg(c, selected);
			auto& memory = c.vm.memory();
			std::uint32_t object = actor_part(c.vm, self, 0x1C);
			if(object && memory.contains(object + 0x38, 8))
			{
				memory.write<std::uint8_t>(object + 0x38, 1);
				memory.write<std::uint8_t>(object + 0x39, std::uint8_t(selected.as_int()));
				memory.write<std::uint8_t>(object + 0x3A, 0);
				memory.write<float>(object + 0x3C, 0.0f);
			}
			return c.args;
		}

		// 76 (0x48B920 -> 0x40B250): the actor is in the world and awake: its super object hangs
		// under the dynamic world (directly or one level down) and its standard game +0x29 has
		// bit 4. No actor answers false. Jail_20's pirates test it on the actor they carry.
		std::uint32_t actor_in_world(call& c, bool& result)
		{
			value who;
			next_arg(c, who);
			std::uint32_t so = super_object_value(c.vm, who);
			// Our active-world list is run_order (the wake pass and procedure 84 fill it).
			const auto& order = c.vm.run_order;
			result = so && c.vm.active(so) && std::ranges::find(order, so) != order.end();
			return c.args;
		}

		// 411 (0x4710C0, case 0x19B): take the actor out of the screen-object pass again
		// (0x45B9F0, the counterpart of 409's 0x45B9B0). The exe also points the actor's object
		// back at the main actor's (0x42DB20); our screen objects keep no other state.
		std::uint32_t remove_screen_object(call& c)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			if(self)
				c.vm.leave_screen_pass(self, true);
			return c.args;
		}

		// 413 (0x4710C0, case 0x19D, 0x45BA60): with a nonzero argument the screen objects in the
		// pass are put aside on a stack (one level per call) and the pass starts empty, for the pause
		// menu's own; with zero, that level ends and the objects put aside at it come back.
		std::uint32_t stack_screen_objects(call& c)
		{
			value on;
			next_arg(c, on);
			c.vm.stack_screen_objects(on.as_int() != 0);
			return c.args;
		}

		// 306 (0x467970, case 0x132): pause (nonzero) or resume the game. 0x409E90 notes the clock
		// when pausing and 0x409F00 sets it back to that on resume, so timers skip the pause; byte
		// 0x500FAA tells the actor passes to run only actors with custom bit 0x100000.
		std::uint32_t pause_game(call& c)
		{
			value on;
			next_arg(c, on);
			c.vm.set_paused(on.as_int() != 0);
			return c.args;
		}

		// 504 (0x4730A0): byte 0x4B9BC8 = argument != 0; the particle update and some effect
		// draws (0x4607E0, 0x44B1B0, 0x44B2E0) stand still while it is set.
		std::uint32_t pause_effects(call& c)
		{
			value on;
			next_arg(c, on);
			c.vm.effects_paused = on.as_int() != 0;
			return c.args;
		}

		// 409 (0x4710C0, case 0x199): register the actor in the persistent screen-object pass.
		std::uint32_t place_screen_object(call& c)
		{
			// The exe takes the "actor:" target before the arguments (sweep 2026-11-22).
			std::uint32_t self = c.vm.target(c.self, true);
			value x, y, depth;
			next_arg(c, x);
			next_arg(c, y);
			next_arg(c, depth);
			if(auto* object = c.vm.enter_screen_pass(self))
			{
				object->at.from_pass = false;
				object->at.screen = { x.as_int(), y.as_int(), depth.as_int() };
			}
			return c.args;
		}

		// 410 (0x4710C0, case 0x19A): the same registration (0x45B9B0, 0x412810) but the three
		// arguments go straight into the actor's transform position (0x446590: xyz, and a type 1
		// identity becomes a type 2 translation), with no 0x422940 unprojection — they are already a
		// point in the screen pass's own space, the frame of the fixed pass camera 0x4052C0. Fix's
		// always actor id 7 (04/00 +0x15CA8 in every level, the story-bit driven picture that
		// precedes a dialog, e.g. `procedure_410(0, -1.2, 1)`) is the only caller: the values are
		// reals, small, within a few units of that camera, which looks from (0, 0, 5) along -Z with
		// 4 to 6 units of room (0x422AB0's type 0x67 window). Our pass draws in front of the game
		// camera, so screen_object_placement converts the point back through the same camera.
		// The exe then calls 0x432DA0 when the actor has dynamics (its teleport, which 200 does) and
		// 0x45C030 to recompute the global transform; the screen pass republishes both for us.
		std::uint32_t place_screen_object_in_pass(call& c)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value x, y, z;
			next_arg(c, x);
			next_arg(c, y);
			next_arg(c, z);
			if(auto* object = c.vm.enter_screen_pass(self))
			{
				object->at.from_pass = true;
				object->at.pass = { x.as_float(), y.as_float(), z.as_float() };
			}
			return c.args;
		}

		// The actor's dynamics block, or 0 (dynamics_base without a call).
		std::uint32_t dynamics_base(interpreter& vm, std::uint32_t self, std::uint32_t size)
		{
			live_memory& m = vm.memory();
			std::uint32_t dynamics = actor_part(vm, self, actor_field::dynamics);
			std::uint32_t base = dynamics && m.contains(dynamics, 4) ? m.u32(dynamics) : 0;
			return base && m.contains(base, size) ? base : 0;
		}

		// 0x46BF20's work: put a super object at a position (see teleport_actor).
		void move_super_object(interpreter& vm, std::uint32_t so, vec3 where)
		{
			live_memory& m = vm.memory();
			// Set a transform's position; an identity (type 1) becomes a translation (0x446590).
			auto place = [&](std::uint32_t t) {
				if(!t || !m.contains(t, 0x58))
					return;
				write3(m, t + 4, where);
				if(m.u32(t) == 1)
					m.write<std::uint32_t>(t, 2);
			};
			place(transform_of(vm, so));
			// 0x432DA0: an actor with dynamics gets the position in the dynamics' own matrices too
			// (+0xD0 and +0x78, and +0x288/+0x2E0 with flag 4), unless flag 0x80.
			// The exe maintains full dynamics matrices on every movement/turn; our mechanics
			// instead uses the super object's current matrix. Synchronize that authoritative
			// frame into the dynamics caches, rather than copying their stale saved axes back
			// over the actor (Jail_20's combined Globox actor otherwise collapses to zero scale).
			// +0x78 and +0xD0 are in every block (basic 0x154); +0x288/+0x2E0 only in complex ones.
			if(std::uint32_t base = dynamics_base(vm, so, 0xD0 + 0x58); base && !(m.u8(base + 0xC) & 0x80))
			{
				auto sync = [&](std::uint32_t offset) {
					if(std::uint32_t t = transform_of(vm, so); t && m.contains(t, 0x58))
						for(std::uint32_t i = 0; i < 0x58; i += 4)
							m.write<std::uint32_t>(base + offset + i, m.u32(t + i));
				};
				sync(0xD0);
				sync(0x78);
				if((m.u8(base + 0xC) & 4) && m.contains(base, 0x2E0 + 0x58))
				{
					sync(0x288);
					sync(0x2E0);
				}
			}
			// 0x432DA0: the dynamics forgets the speed it had (base +0x3C and +0x6C), so a held
			// actor doesn't gather a fall.
			if(std::uint32_t base = dynamics_base(vm, so, 0x78))
				for(std::uint32_t at : { 0x3Cu, 0x40u, 0x44u, 0x6Cu, 0x70u, 0x74u })
					m.write<float>(base + at, 0.0f);
		}

		// 200 (0x46BF20): move an actor (the first argument, not the usual target) to a position.
		std::uint32_t teleport(call& c)
		{
			value who, where;
			next_arg(c, who);
			next_arg(c, where);
			const std::uint32_t so = c.vm.super_object_of(actor_value(c.vm, who));
			// Another actor's script carrying the main actor (Ly's cutscene puts Rayman at her
			// side): the game sees his new wake region only after his next update (card #213).
			if(so && so == c.vm.main_actor() && c.self != so)
			{
				const std::uint32_t actor = c.vm.actor_of(so), standard = actor && c.vm.memory().contains(actor + 4, 4) ? c.vm.memory().u32(actor + 4) : 0;
				// Only while a cutscene holds him (custom bit 17, brain off): the Bast_20 pond's
				// capture and its timed-Lum carry keep the immediate region change.
				if(standard && c.vm.memory().contains(standard + 0x24, 4) && (c.vm.memory().u32(standard + 0x24) & 0x10000)) c.vm.main_actor_carried = true;
			}
			move_super_object(c.vm, so, vec_of(where));
			return c.args;
		}

		// 503 (0x463390): start an effect: kind, a point, a vector, a game material, a number. Kinds
		// 23 and 28 and the water ones (7, 39, 60, 62, and 167 their switch; game/src/particles.cc).
		std::uint32_t start_effect(call& c)
		{
			value kind, point, vector, material, number;
			next_arg(c, kind);
			next_arg(c, point);
			next_arg(c, vector);
			next_arg(c, material);
			next_arg(c, number);
			// Ours (card 53): whether the caller stands on the ground (contact flag 0x1, as
			// condition 27 reads it), so a ripple tells wading from swimming.
			bool grounded = false;
			if(kind.as_int() == 7)
			{
				live_memory& m = c.vm.memory();
				const std::uint32_t base = dynamics_base(c, c.vm.target(c.self, true), 0x154);
				const std::uint32_t report = base ? m.u32(base + 0x150) : 0;
				grounded = report && m.contains(report + 4, 4) && (m.u32(report + 4) & 0x1);
			}
			// Ours: the game draws slide streaks level and along where he faces. On a steep slope one end
			// then digs in and the other hangs in the air, and in a skid, which is when the script makes
			// them, they stand across his path. They lie on the ground he slides on, along the way he
			// moves (docs/IMPROVEMENTS.md).
			particles::vec3 ground{ 0, 0, 1 }, direction = vec_of(vector);
			if(kind.as_int() == 8 && c.vm.visual_improvements)
				if(const auto floor = c.vm.world().floor_at(point.component(0), point.component(1), point.component(2) + 1, point.component(2) - 1))
				{
					ground = { floor->normal[0], floor->normal[1], floor->normal[2] };
					if(const std::uint32_t base = dynamics_base(c, c.vm.target(c.self, true), 0x48))
					{
						const auto speed = read3(c.vm.memory(), base + 0x3C); // last tick's
						const float length = std::hypot(speed[0], speed[1], speed[2]);
						if(std::hypot(speed[0], speed[1]) > 1.0f)
							direction = { speed[0] / length, speed[1] / length, speed[2] / length };
					}
				}
			c.vm.particles().start(kind.as_int(), vec_of(point), direction, material.word(), number.as_float(), c.vm.clock() / 1000.0, c.self, grounded, ground);
			return c.args;
		}

		// The slot's index, as the exe reads it: a float or an integer argument, truncated.
		std::size_t text_slot(const value& v)
		{
			return v.as_int() < 0 ? screen_text::slot_count : std::size_t(v.as_int());
		}

		// The bytes a text argument names. A text value's word is a game address (the string is
		// NUL-terminated); an id value is looked up in the game's string table, table 0x494C70
		// indexed by the language byte of 0x500FA8, which is how the menu's own labels are stored.
		// The id table itself isn't read yet, so ids come back empty; see docs/formats/menu.md.
		std::string text_of(interpreter& vm, const value& v)
		{
			if(v.type == value_type::id)
				return resolve_dialog_value(vm, v).value_or(std::string{});
			if(v.type != value_type::text)
				return {};
			std::uint32_t address = v.word();
			if(!address)
				return {};
			std::string result;
			try
			{
				// Stop rather than run away if the string has no terminator.
				for(int i = 0; i < 1024; i++)
				{
					std::uint8_t c = vm.memory().u8(address + std::uint32_t(i));
					if(c == 0)
						break;
					result.push_back(char(c));
				}
			}
			catch(const std::exception&)
			{
				// A dangling or half-loaded pointer: keep what was read rather than fail the tick.
			}
			return result;
		}

		// 82 (0x467770, case 0x46778D): clear the next cast's object ignore mask.
		std::uint32_t clear_cast_ignore_mask(call& c)
		{
			c.vm.cast_ignore_mask = 0;
			return c.args;
		}

		// 313/315 (0x46BD40, cases 0x46BDFE/0x46BE72): view size and origin.
		std::uint32_t set_view_size_or_origin(call& c)
		{
			value view, a, b;
			next_arg(c, view); next_arg(c, a); next_arg(c, b);
			auto& settings = c.vm.views[view.as_int() == 1 ? 1 : 0];
			if(c.index == 313)
			{
				settings.width = std::clamp(a.as_int(), 0, 100);
				settings.height = std::clamp(b.as_int(), 0, 100);
			}
			else
			{
				settings.x = std::int32_t(a.word());
				settings.y = std::int32_t(b.word());
			}
			return c.args;
		}

		// 347 (0x46F830, case 0x46FA47): select analog movement actions.
		std::uint32_t set_analog_actions(call& c)
		{
			for(auto& action : c.vm.movement.analog_actions)
			{
				value v;
				next_arg(c, v);
				action = v.word();
			}
			return c.args;
		}

		// 350 (0x46F830 case 0x15e), 436 (0x46FB30): analog calibration globals.
		std::uint32_t calibrate_analog(call& c)
		{
			auto& input = c.vm.movement; auto& center = input.analog_center; auto& window = input.analog_window;
			if(c.index == 349)
			{
				// The executable packs signed bytes by addition, including carry/sign extension.
				auto a = (std::uint32_t(std::int32_t(center[1]) * 256 + std::int32_t(center[0])) & 0xffffu);
				auto b = std::uint32_t(((std::int64_t(window[3]) * 256 + window[2]) * 256 + window[1]) * 256 + window[0]);
				c.args = c.vm.assign(c.self, c.args, value::integer(std::int32_t(a)));
				c.args = c.vm.assign(c.self, c.args, value::integer(std::int32_t(b)));
			}
			else if(c.index == 437)
			{
				auto& m = c.vm.memory();
				for(int i = 0; i < 2; ++i)
				{
					auto action = input.analog_actions[i];
					auto v = action && m.contains(action + 0x10, 4) ? std::int16_t(std::int32_t(m.f32(action + 0x10))) : std::int16_t(0);
					if(window[i * 2 + 1] < v) window[i * 2 + 1] = std::int8_t(v);
					else if(v < window[i * 2]) window[i * 2] = std::int8_t(v);
				}
			}
			else if(c.index == 350)
			{
				value a, b; next_arg(c, a); next_arg(c, b);
				for(int i = 0; i < 2; ++i) center[i] = std::int8_t(a.word() >> (8 * i));
				for(int i = 0; i < 4; ++i)
				{
					window[i] = std::int8_t(b.word() >> (8 * i));
					if(!window[i]) window[i] = i % 2 ? 50 : -50;
				}
				for(int i = 0; i < 2; ++i)
				{
					if(center[i] <= window[i * 2]) center[i] = std::int8_t(window[i * 2] + 1);
					if(window[i * 2 + 1] <= center[i]) center[i] = std::int8_t(window[i * 2 + 1] - 1);
				}
			}
			else
			{
				auto& m = c.vm.memory();
				for(int i = 0; i < 2; ++i)
				{
					auto action = input.analog_actions[i];
					center[i] = action && m.contains(action + 0x10, 4) ? std::int8_t(std::int32_t(m.f32(action + 0x10))) : 0;
					if(window[i * 2 + 1] <= center[i]) window[i * 2 + 1] = std::int8_t(center[i] + 1);
					if(center[i] <= window[i * 2]) window[i * 2] = std::int8_t(center[i] - 1);
				}
			}
			return c.args;
		}

		// 418 (0x471A50): the exe re-acquires its pads after a cutscene (pad state passes 0x42E1E0 and
		// 0x42E220). Ours reads the keyboard's real state every tick, so there is nothing to re-acquire;
		// clearing held keys here would make a key held through the cutscene's end look released.
		std::uint32_t reacquire_input(call& c)
		{
			return c.args;
		}

		// 314 (0x46BD40 -> 0x404E70): set a view's top, left, bottom, right bounds.
		std::uint32_t set_view_bounds(call& c)
		{
			value view, top, left, bottom, right;
			next_arg(c, view); next_arg(c, top); next_arg(c, left);
			next_arg(c, bottom); next_arg(c, right);
			if(view.as_int() == 1)
			{
				c.vm.world_view_bounds() = {top.as_int(), left.as_int(), bottom.as_int(), right.as_int()};
				c.vm.view_bounds_actor = c.self;
			}
			return c.args;
		}

		// 505 (0x465A50): set a slot up: slot, position, text, alpha. The position is a vector used
		// for X, Y and size. The exe zeroes the wobble and flags here.
		std::uint32_t text_slot_set(call& c)
		{
			value slot, position, text, alpha;
			next_arg(c, slot);
			next_arg(c, position);
			next_arg(c, text);
			next_arg(c, alpha);
			// Ours (saves, card 40): a text our hook replaces still takes its slot, unseen, so
			// the slot's earlier text doesn't stay behind on the screen.
			const bool replaced = c.vm.on_screen_text && c.vm.on_screen_text(c.self, text);
			const std::size_t index = text_slot(slot);
			if(replaced && !(index < c.vm.screen_text().all().size() && c.vm.screen_text().at(index).used))
				return c.args;
			vec3 p = vec_of(position);
			// Replaced: an empty text, since the script may raise the slot's alpha again on its own.
			remember_text_slot_source(c.vm, index, replaced ? value{} : text);
			c.vm.screen_text().set(index, p[0], p[1], replaced ? std::string() : text_of(c.vm, text), replaced ? std::uint8_t(0) : std::uint8_t(alpha.as_int()), p[2], c.self);
			return c.args;
		}

		// 506 (0x465AA0): set one field of a slot: slot, what, value. `what` picks the field, as
		// game/src/screen_text.cc records.
		std::uint32_t text_slot_field(call& c)
		{
			value slot, what, v;
			next_arg(c, slot);
			next_arg(c, what);
			next_arg(c, v);
			c.vm.screen_text().set_field(text_slot(slot), what.as_int(), v.as_float());
			return c.args;
		}

		// 507 (0x465BE0): write one character into a slot: slot, index, character. The menu types
		// its text with this, one letter per tick, beside the alphabet sound.
		std::uint32_t text_slot_put(call& c)
		{
			value slot, at, character;
			next_arg(c, slot);
			next_arg(c, at);
			next_arg(c, character);
			std::int32_t index = at.as_int();
			c.vm.screen_text().put_char(text_slot(slot), index < 0 ? 0 : std::size_t(index), char(character.as_int()));
			put_text_slot_source_char(c.vm, text_slot(slot), index < 0 ? 0 : std::size_t(index), char(character.as_int()));
			return c.args;
		}

		// 369 (0x470210): hand a string to the desktop shell. The exe checks that the node's own
		// parameter is 0x171, evaluates its single argument, asks 0x4829D0 for the bytes (a text
		// value's pointer, or a text id in the current language's table) and calls ShellExecuteA
		// with the string. In the copy the procedure table names the call is replaced by NOPs; the
		// byte-identical copy in the executable's .extra section (0x587210) still has it. Only the
		// Menu level uses it, for its "Site Rayman2" entry, whose string is, by length field, the
		// record at 0x7949380.
		// The address that string names is dead, so OpenRayman opens the project page instead: a
		// deliberate difference, planned to offer the user the page as the menu's Site entry
		// (docs/IMPROVEMENTS.md).
		std::uint32_t open_url(call& c)
		{
			value target;
			next_arg(c, target);
			std::string text = text_of(c.vm, target);
			if(text.empty())
				return c.args;
			std::string_view open = text;
			// A URL (anything with a scheme) names the 1999 address the menu was built with.
			if(open.find("://") != std::string_view::npos)
				open = "https://github.com/huntyh/OpenRayman";
			if(c.vm.on_open_url)
				c.vm.on_open_url(std::string(open));
			return c.args;
		}

		// 433 (0x46A890): turn to face a horizontal direction (up stays (0,0,1); forward is -Y).
		std::uint32_t face_horizontal(call& c)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value v;
			next_arg(c, v);
			std::uint32_t t = transform_of(c.vm, self);
			if(!t)
				return c.args;
			vec3 d = vec_of(v);
			d[2] = 0;
			if(length(d) < 1e-9f)
				return c.args;
			vec3 forward = normalised(d), up{ 0, 0, 1 };
			vec3 y{ -forward[0], -forward[1], 0 };
			vec3 x = cross(y, up);
			set_axes(c.vm.memory(), t, x, y, up);
			return c.args;
		}

		// 161 (0x46AB20, 0x46B3D9..0x46B7C0): -Y follows the direction. Rebuild a
		// level right axis, keeping only the old up hemisphere, not the old roll.
		std::uint32_t face_direction(call& c)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value v;
			next_arg(c, v);
			std::uint32_t t = transform_of(c.vm, self);
			vec3 d = vec_of(v);
			if(!t)
				return c.args;
			live_memory& m = c.vm.memory();
			vec3 old_y = read3(m, t + 0x1C), old_z = read3(m, t + 0x28);
			vec3 y = length(d) > 0 ? normalised({ -d[0], -d[1], -d[2] }) : old_y;
			// Near a vertical direction the exe uses the old Y (or Z if Y is also vertical)
			// to choose a heading. Otherwise this helper makes X horizontal.
			vec3 reference = old_y;
			if(std::abs(y[0]) >= 0.001f || std::abs(y[1]) >= 0.001f)
				reference = { -y[0], -y[1], y[2] + 2 };
			else if(std::abs(old_y[0]) < 0.001f && std::abs(old_y[1]) < 0.001f)
				reference = old_z;
			vec3 right = cross(reference, y);
			right[2] = 0;
			vec3 z = cross(right, y);
			if((z[2] > 0) != (old_z[2] > 0))
				for(float& component : z) component = -component;
			vec3 x = normalised(cross(y, z));
			z = normalised(z);
			set_axes(m, t, x, y, z);
			return c.args;
		}

		// 0x4329B0: script transforms are visible immediately, but their pivot
		// displacement goes through the next collision step (0x43E900).
		void queue_pivot_shift(call& c, std::uint32_t self, const vec3& shift, const vec3 (&previous_axes)[3])
		{
			live_memory& m = c.vm.memory();
			if(std::uint32_t base = dynamics_base(c, self, 0xAC); base && !(m.u32(base + 0xC) & 0x80))
			{
				// 0x431AD0 uses the previous frame (+0x78) for script speeds and
				// inertia, installing the queued rotation only at 0x43E870.
				if(!(m.u32(base + 8) & 0x20000000))
					for(std::uint32_t i = 0; i < 3; ++i) write3(m, base + 0x88 + 12*i, previous_axes[i]);
				vec3 pending = m.u32(base + 8) & 0x20000000 ? read3(m, base + 0x6C) : vec3{};
				write3(m, base + 0x6C, { pending[0] + shift[0], pending[1] + shift[1], pending[2] + shift[2] });
				m.write<std::uint32_t>(base + 8, m.u32(base + 8) | 0x20000000);
			}
		}

		// 171 (0x469CB0): turn so two given directions become two of the actor's axes. The mode
		// picks them (tables 0x46A848, 0x46A860): A becomes -Y, -Y, Z, Z, X, X and B becomes Z, X,
		// -Y, X, Z, -Y for modes 0..5. A zero vector keeps the current axis. A stays exact, the
		// third axis is the cross product of the other two (right-handed), then B is made square.
		std::uint32_t orient_from_vectors(call& c)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value va, vb, vmode, vpivot;
			next_arg(c, va);
			next_arg(c, vb);
			next_arg(c, vmode);
			if(c.index == 172)
				next_arg(c, vpivot);
			std::uint32_t t = transform_of(c.vm, self);
			std::uint32_t mode = std::uint32_t(vmode.as_int());
			if(!t || mode > 5)
				return c.args;
			live_memory& m = c.vm.memory();
			static const int axis_a[6] = { 1, 1, 2, 2, 0, 0 }, axis_b[6] = { 2, 0, 1, 0, 2, 1 };
			int a = axis_a[mode], b = axis_b[mode], third = 3 - a - b;
			vec3 axes[3] = { rotation_row(m, t, 0), rotation_row(m, t, 1), rotation_row(m, t, 2) };
			const vec3 previous_axes[3] = { axes[0], axes[1], axes[2] };
			auto take = [&](const value& v, int axis, bool flip) {
				vec3 d = vec_of(v);
				if(length(d) < 1e-9f)
					return;
				d = normalised(d);
				axes[axis] = flip ? vec3{ -d[0], -d[1], -d[2] } : d;
			};
			take(va, a, a == 1);
			take(vb, b, b == 1);
			auto rebuild = [&](int axis) {
				vec3 v = normalised(cross(axes[(axis + 1) % 3], axes[(axis + 2) % 3]));
				if(length(v) > 0.5f)
					axes[axis] = v;
			};
			rebuild(third);
			rebuild(b);
			// 172 (the same code, case 0xAC): a point in the actor's own axes keeps its place in the
			// world while the actor turns, so the actor moves by the difference (Rayman's slide turns
			// about a point 0.9 above his feet).
			auto pivot_offset = [&] {
				vec3 p = vec_of(vpivot), out{};
				for(int k = 0; k < 3; k++)
				{
					vec3 axis = read3(m, t + 0x34 + std::uint32_t(k) * 12);
					for(int i = 0; i < 3; i++)
						out[std::size_t(i)] += p[std::size_t(k)] * axis[std::size_t(i)];
				}
				return out;
			};
			vec3 before = c.index == 172 ? pivot_offset() : vec3{};
			set_axes(m, t, axes[0], axes[1], axes[2]);
			if(c.index == 172)
			{
				vec3 after = pivot_offset(), at = read3(m, t + 4);
				vec3 moved{ at[0] + before[0] - after[0], at[1] + before[1] - after[1], at[2] + before[2] - after[2] };
				write3(m, t + 4, moved);
				queue_pivot_shift(c, self, sub(moved, at), previous_axes);
			}
			return c.args;
		}

		// 163..165 (0x46AB20): turn about the actor's own X, Y or Z axis by degrees.
		std::uint32_t rotate_local(call& c)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value degrees;
			next_arg(c, degrees);
			std::uint32_t t = transform_of(c.vm, self);
			if(!t)
				return c.args;
			live_memory& m = c.vm.memory();
			vec3 axes[3] = { rotation_row(m, t, 0), rotation_row(m, t, 1), rotation_row(m, t, 2) };
			int about = int(c.index - 163);
			int i = (about + 1) % 3, j = (about + 2) % 3;
			float a = degrees.as_float() * 0.0174533f, cs = std::cos(a), sn = std::sin(a);
			// 0x46AB20 shares one switch with 168..170: about Y, X' = cos X + sin Z and
			// Z' = cos Z - sin X, the opposite turn of the cyclic (Z, X) formula below.
			if(about == 1) sn = -sn;
			vec3 u = axes[i], w = axes[j];
			for(int k = 0; k < 3; k++)
			{
				axes[i][std::size_t(k)] = u[std::size_t(k)] * cs + w[std::size_t(k)] * sn;
				axes[j][std::size_t(k)] = w[std::size_t(k)] * cs - u[std::size_t(k)] * sn;
			}
			set_axes(m, t, axes[0], axes[1], axes[2]);
			return c.args;
		}

		// 168..170 and 221..223 (0x46AB20, layouts 7/10, operations 8/14):
		// rotate about a local axis, optionally keeping a local pivot in place.
		std::uint32_t rotate_local_pivot_or_part(call& c)
		{
			auto self = c.vm.target(c.self, true); auto& m = c.vm.memory();
			value angle, pivot, channel; bool part_rotation = c.index >= 221;
			std::uint32_t part = 0, data = 0;
			std::optional<posed_channel> posed;
			std::uint8_t id = 0;
			if(part_rotation)
			{
				next_arg(c, channel); id = std::uint8_t(channel.word());
				if(id == 0xff) return c.vm.skip(c.args);
				next_arg(c, angle);
				data = actor_part(c.vm, self, actor_field::data_3d);
				auto table = data ? safe_u32(m, data + 0x90) : 0;
				if(table) part = safe_u32(m, table + id * 20u);
				else posed = c.vm.posed_part(self, id);
			}
			else { next_arg(c, angle); next_arg(c, pivot); }
			auto t = part_rotation ? safe_u32(m, part ? part + 0x24 : 0) : transform_of(c.vm, self);
			if(!posed && (!t || !m.contains(t, 0x58))) return c.args;
			vec3 axes[3];
			for(unsigned i = 0; i < 3; ++i)
				axes[i] = posed ? normalised(channel_axis(posed->world, i)) : rotation_row(m, t, i);
			const vec3 previous[3] = {axes[0], axes[1], axes[2]};
			auto before = part_rotation ? vec3{} : touch_world(m, t, vec_of(pivot));
			unsigned axis = c.index - (part_rotation ? 221 : 168);
			float a = angle.as_float() * 0.01745329252f, cs = std::cos(a), sn = std::sin(a);
			if(axis == 1) sn = -sn;
			auto i = (axis + 1) % 3, j = (axis + 2) % 3;
			auto u = axes[i], v = axes[j];
			for(unsigned k = 0; k < 3; ++k) { axes[i][k] = cs*u[k] + sn*v[k]; axes[j][k] = cs*v[k] - sn*u[k]; }
			if(posed)
			{
				if(const auto inverse = posed->parent.inverse())
				{
					auto rotated = posed->world;
					for(unsigned col = 0; col < 3; ++col)
					{
						const float scale = length(channel_axis(rotated, col));
						for(unsigned row = 0; row < 3; ++row) rotated.m[row][col] = axes[col][row] * scale;
					}
					c.vm.edit_channel(self, id, *inverse * rotated);
				}
				return c.args;
			}
			set_axes(m, t, axes[0], axes[1], axes[2]);
			if(part_rotation)
			{
				m.write(part + 0x28, c.vm.frame_number());
				if(m.contains(data + 0xfc)) m.write<std::uint8_t>(data + 0xfc, 1);
			}
			else
			{
				auto after = touch_world(m, t, vec_of(pivot)), shift = sub(before, after), at = read3(m, t + 4);
				write3(m, t + 4, {at[0]+shift[0], at[1]+shift[1], at[2]+shift[2]});
				queue_pivot_shift(c, self, shift, previous);
			}
			return c.args;
		}

		// 166 (0x46AB20, case 0x46ACD1): turn about an axis given in the actor's own frame (any
		// length) by degrees: the axis goes to the world through the actor's rotation (0x4449A0),
		// then the actor turns about it, right-handed. The portal spins Rayman about its own Z axis
		// this way as he comes out (node 77: the axis is the portal's Z brought into Rayman's frame
		// by function 54, 0.5 degrees per millisecond). Our first version took the axis as a world
		// one, so it wobbled with his own turning.
		std::uint32_t rotate_about_axis(call& c)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value axis_value, degrees, pivot;
			next_arg(c, axis_value);
			next_arg(c, degrees);
			if(c.index == 167) next_arg(c, pivot);
			std::uint32_t t = transform_of(c.vm, self);
			vec3 local = vec_of(axis_value);
			if(!t || length(local) < 1e-9f)
				return c.args;
			live_memory& m = c.vm.memory();
			vec3 axes[3] = { rotation_row(m, t, 0), rotation_row(m, t, 1), rotation_row(m, t, 2) };
			// 167 (0x46AB20 case 0xA7): the same rotation about a local pivot.
			// Preserve the pivot's world position, as procedure 172 does.
			auto pivot_offset = [&] {
				vec3 offset{}, p = vec_of(pivot);
				for(std::uint32_t i = 0; i < 3; ++i)
				{
					vec3 axis = read3(m, t + 0x34 + i * 12);
					for(std::size_t j = 0; j < 3; ++j) offset[j] += p[i] * axis[j];
				}
				return offset;
			};
			vec3 before = c.index == 167 ? pivot_offset() : vec3{};
			const vec3 previous_axes[3] = { axes[0], axes[1], axes[2] };
			vec3 k{};
			for(std::size_t i = 0; i < 3; i++)
				for(std::size_t j = 0; j < 3; j++)
					k[j] += local[i] * axes[i][j];
			if(length(k) < 1e-9f)
				return c.args;
			k = normalised(k);
			float a = degrees.as_float() * 0.0174533f, cs = std::cos(a), sn = std::sin(a);
			for(vec3& v : axes)
			{
				vec3 kv = cross(k, v);
				float along = k[0] * v[0] + k[1] * v[1] + k[2] * v[2];
				for(std::size_t i = 0; i < 3; i++)
					v[i] = v[i] * cs + kv[i] * sn + k[i] * along * (1 - cs);
			}
			set_axes(m, t, axes[0], axes[1], axes[2]);
			if(c.index == 167)
			{
				vec3 shift = sub(before, pivot_offset());
				vec3 at = read3(m, t + 4);
				write3(m, t + 4, { at[0] + shift[0], at[1] + shift[1], at[2] + shift[2] });
				queue_pivot_shift(c, self, shift, previous_axes);
			}
			return c.args;
		}

		// 173 (0x46AB20): set the scale along the actor's axes.
		std::uint32_t set_scale(call& c)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value v;
			next_arg(c, v);
			std::uint32_t t = transform_of(c.vm, self);
			live_memory& m = c.vm.memory();
			if(!t || (m.u32(self + 0x30) & 0x10))
				return c.args;
			vec3 s = vec_of(v);
			if(m.u32(self + 0x30) & 0x100)
				s = { s[0], s[0], s[0] };
			for(int i = 0; i < 3; i++)
			{
				vec3 a = rotation_row(m, t, unsigned(i));
				float f = s[std::size_t(i)];
				write3(m, t + 0x10 + std::uint32_t(i) * 12, a); // a type 1/2 transform had none
				write3(m, t + 0x34 + std::uint32_t(i) * 12, { a[0] * f, a[1] * f, a[2] * f });
			}
			m.write<std::uint32_t>(t, 4);
			return c.args;
		}

		// 235, 236 (0x46DCE0): forget what the actor stands on; clear its contact flags.
		std::uint32_t clear_contacts(call& c)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			live_memory& m = c.vm.memory();
			std::uint32_t base = dynamics_base(c, self, 0x154);
			std::uint32_t report = base ? m.u32(base + 0x150) : 0;
			if(!report || !m.contains(report, 0xA8))
				return c.args;
			if(c.index == 235)
			{
				m.write<std::uint32_t>(report + 0xA4, 0);
				m.write<std::uint32_t>(report + 4, m.u32(report + 4) & ~0x10000u);
			}
			else
				m.write<std::uint32_t>(report + 4, 0);
			return c.args;
		}

		// --- Meta-actions (0x4A6418): start once, then checked every frame. The check returns
		// flow::stop while running (the scripts hold here) and flow::done when finished. Scratch is 8
		// slots of 12 bytes.

		meta_handler wait_time()
		{
			// 0: wait a number of ms on the game clock (slot 0: the deadline).
			return { [](call& c, std::uint32_t scratch) {
						value ms;
						next_arg(c, ms);
						c.vm.memory().write<std::uint32_t>(scratch, c.vm.clock() + std::uint32_t(ms.as_int()));
						return c.args;
					},
				[](interpreter& vm, std::uint32_t, std::uint32_t scratch) -> std::uint8_t {
					return vm.clock() < vm.memory().u32(scratch) ? flow::stop : flow::done;
				} };
		}

		// The current animation has played to its end and nothing else is queued (0x410310).
		bool animation_finished(interpreter& vm, std::uint32_t self)
		{
			live_memory& m = vm.memory();
			std::uint32_t data = actor_part(vm, self, actor_field::data_3d);
			return data && m.u8(data + data_3d::finished) && m.u32(data + data_3d::current_state) == m.u32(data + data_3d::next_state);
		}

		// 198 (0x46CE00, case 0x46D2BC): the X and Y of the dynamics vector at +0x30, stored as given,
		// with flags 0x308000. 288 (case 0x46D758): forget procedure 280's vector (+0x19C): clear
		// flags 0x1C000000.
		// 190 (0x46CFE1): the proposed speed's local Y (the actor's forward is -Y), its walking speed:
		// stored as given, without converting (fld), y bit on, world bit off.
		std::uint32_t set_forward_speed(call& c)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value v;
			next_arg(c, v);
			std::uint32_t base = dynamics_base(c, self, 0x38);
			if(!base)
				return c.args;
			live_memory& m = c.vm.memory();
			m.write<std::uint32_t>(base + 0x34, v.word());
			m.write<std::uint32_t>(base + 8, (m.u32(base + 8) & ~0x8000u) | 0x200000);
			return c.args;
		}

		std::uint32_t set_dynamics_xy(call& c)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value x, y;
			if(c.index == 198)
			{
				next_arg(c, x);
				next_arg(c, y);
			}
			std::uint32_t base = dynamics_base(c, self, 0x38);
			if(!base)
				return c.args;
			live_memory& m = c.vm.memory();
			if(c.index == 198)
			{
				m.write<std::uint32_t>(base + 0x30, x.word());
				m.write<std::uint32_t>(base + 0x34, y.word());
				m.write<std::uint32_t>(base + 8, m.u32(base + 8) | 0x308000);
			}
			else
				m.write<std::uint32_t>(base + 8, m.u32(base + 8) & ~0x1C000000u);
			return c.args;
		}

		// 346 (0x46E450): the movement input. Turns the direction actions into the vector and numbers
		// scripts read as fields 11..17. Rayman calls it as "camera: procedure_346(...)", so the
		// running super object is Rayman and the target the camera: up moves along the camera's
		// view, down towards the camera, sideways across. Args: dead zone, turn threshold (degrees),
		// turn rate, smoothing, mode (0 release, 2 in the actor's own axes, other: the camera's),
		// turn (1 = turn the actor towards the input), direction code wanted. With no key held the
		// stick is read instead (the analog actions procedure 347 named). Each tick is one of the exe's reference frames, so its
		// frame exponent is 1 and smoothing factors apply once per tick.
		std::uint32_t read_movement(call& c)
		{
			std::uint32_t self = c.self;
			std::uint32_t target = c.vm.target(c.self, true);
			value v[7];
			for(value& a : v)
				next_arg(c, a);
			float dead_zone = v[0].as_float();
			float threshold = v[1].as_float() * 0.0174532924f;
			float rate = v[2].as_float();
			float smoothing = v[3].as_float();
			std::int32_t mode = v[4].as_int();
			std::uint32_t turn = v[5].word(), code = v[6].word();
			interpreter::movement_input& out = c.vm.movement;
			live_memory& m = c.vm.memory();

			std::int32_t h = 0, vert = 0;
			vec3 dir{};
			float raw = 0, smooth = 0, angle = 0;
			auto write = [&] {
				out.short_a = std::int16_t(h);
				out.short_b = std::int16_t(vert);
				out.vector = dir;
				out.real_a = smooth;
				out.real_b = raw;
				out.real_c = angle;
				out.integer = std::int32_t(code);
				return c.args;
			};
			if(mode == 0)
			{
				code = 0;
				return write();
			}

			// The keys: up -100, down +100, right +100, left -100; walking halves them; diagonals
			// keep the length; then eased towards last tick's values.
			auto held = [&](std::uint32_t action) { return action && m.read<std::int32_t>(action + input_action::counter) > 0; };
			float axis_h = 0, axis_v = 0;
			bool any = false;
			if(held(out.actions[0])) { axis_v = -100; any = true; }
			if(held(out.actions[1])) { axis_v += 100; any = true; }
			if(held(out.actions[3])) { axis_h = 100; any = true; }
			if(held(out.actions[2])) { axis_h -= 100; any = true; }
			if(any)
			{
				float curve = 0.6f;
				if(held(out.actions[4]))
				{
					curve = 0.95f;
					axis_h *= 0.5f;
					axis_v *= 0.5f;
				}
				if(axis_h != 0 && axis_v != 0)
				{
					axis_h *= 0.70710677f;
					axis_v *= 0.70710677f;
				}
				if(out.snap)
					out.snap = false;
				else
				{
					axis_h += (out.axis_h - axis_h) * curve;
					axis_v += (out.axis_v - axis_v) * curve;
				}
			}
			if(!any)
			{
				// No direction key: the stick (0x46E450's other branch). The two actions procedure 347
				// named (0x4B9B54/58) carry their axis tests' analog values (0x42E8D0 reads +0x10). The
				// exe measures them against a calibrated centre and the extremes seen so far (kept in
				// its ini); our pad feed is already centred and -100..100, so they are used as they
				// are. Longer than 90 together (0x49CC24 = 8100, 0x46E908), the pair is scaled to a
				// length of exactly 100, so 90% of the travel is a full push. No easing and no walking
				// half here, unlike the keys.
				auto analog = [&](std::uint32_t action) {
					return action ? float(std::int32_t(m.read<float>(action + input_action::analog))) : 0.0f;
				};
				axis_h = analog(out.analog_actions[0]);
				axis_v = analog(out.analog_actions[1]);
				const float squared = axis_h * axis_h + axis_v * axis_v;
				if(squared > 8100)
				{
					const float scale = 100 / std::sqrt(squared);
					axis_h = float(std::int32_t(axis_h * scale));
					axis_v = float(std::int32_t(axis_v * scale));
				}
			}
			out.axis_h = any ? axis_h : 0;
			out.axis_v = any ? axis_v : 0;
			if(mode == 2)
			{
				rate = 0;
				turn = 0;
			}
			h = std::int32_t(axis_h);
			vert = std::int32_t(axis_v);

			// Length, dead zone, and the eased length (field 14).
			dir = mode == 2 ? vec3{ float(-h), 0, float(-vert) } : vec3{ float(-h), float(vert), 0 };
			raw = length(dir);
			if(raw <= dead_zone)
			{
				raw = 0;
				dir = {};
				turn = 0;
			}
			smooth = raw;
			if(smoothing > 0)
				smooth = raw + (out.real_a - raw) * smoothing;
			if(smooth - raw > dead_zone)
			{
				dir = {};
				turn = 0;
			}
			if(smooth < dead_zone)
			{
				h = vert = 0;
				dir = {};
				code = 0;
				return write();
			}

			std::uint32_t own = transform_of(c.vm, self), aim = transform_of(c.vm, target);
			if(!own || !aim)
				return write();
			auto axis = [&](std::uint32_t t, int k) { return rotation_row(m, t, unsigned(k)); };
			auto zero = [](const vec3& a) { return a[0] == 0 && a[1] == 0 && a[2] == 0; };
			if(mode == 2)
			{
				// In the actor's own axes, leaning towards the target's.
				if(!zero(dir))
					dir = normalised(dir);
				dir = { dir[0] * smooth, dir[1] * smooth, dir[2] * smooth };
				auto lean = [](float d) {
					float q = std::min(1.0f, std::pow(std::abs(d), 0.3f) * 1.5f);
					return d == 0 ? 0.0f : std::copysign(q, d);
				};
				vec3 a0 = axis(own, 0), a2 = axis(own, 2);
				// 0x46E450 mode 2 compares both actors' Z axes for vertical input.
				float q0 = lean(dot(axis(aim, 0), a0)), q1 = lean(dot(axis(aim, 2), a2));
				float x = q0 * dir[0], z = q1 * dir[2];
				dir = { a0[0] * x + a2[0] * z, a0[1] * x + a2[1] * z, a0[2] * x + a2[2] * z };
			}
			else
			{
				// Forward: from the actor towards the camera, flattened; pushing up (away from the
				// camera), or when the camera is right above or on the actor, the camera's own
				// view instead (its Y axis, flattened).
				vec3 to = normalised(sub(read3(m, aim + 4), read3(m, own + 4)));
				vec3 forward;
				if(zero(to) || vert < 0 || std::abs(to[2]) > 0.8f)
				{
					forward = axis(aim, 1);
					forward[2] = 0;
					if(zero(forward))
					{
						forward = axis(aim, 2);
						forward[2] = 0;
					}
				}
				else
				{
					forward = { to[0], to[1], 0 };
					if(zero(forward))
						forward = { axis(aim, 2)[0], axis(aim, 2)[1], 0 };
				}
				if(zero(forward))
					return write();
				forward = normalised(forward);
				vec3 right{ forward[1], -forward[0], 0 };
				dir = { -h * right[0] + vert * forward[0], -h * right[1] + vert * forward[1], 0 };
				if(zero(dir))
					return write();
				dir = normalised(dir);

				// The turn from where the actor faces (-Y) to the input, signed (left positive).
				vec3 facing = axis(own, 1);
				facing = { -facing[0], -facing[1], 0 };
				if(zero(facing))
					return write();
				facing = normalised(facing);
				float d = std::clamp(facing[0] * dir[0] + facing[1] * dir[1], -1.0f, 1.0f);
				angle = std::acos(d);
				if(facing[0] * dir[1] - facing[1] * dir[0] < 0)
					angle = -angle;
				dir = { dir[0] * smooth, dir[1] * smooth, dir[2] * smooth };

				// Turning the actor about Z, part of the way each tick.
				if(turn == 1 && rate != 0 && raw != 0)
				{
					float step = float(c.vm.frame_ms()) * 0.0001f * rate * angle * smooth;
					float by = std::abs(angle) < std::abs(step) ? angle : step;
					if(std::abs(by) > threshold)
					{
						float cs = std::cos(by), sn = std::sin(by);
						// A type 1/2 transform has no rows yet: turn the unit axes at scale 1 and make
						// it a rotation (3), or it would stay unturned with a zero scaled matrix.
						const bool unrotated = m.u32(own) == 1 || m.u32(own) == 2;
						if(unrotated) m.write<std::uint32_t>(own, 3);
						for(int k = 0; k < 3; k++)
						{
							vec3 a = unrotated ? vec3{ k == 0 ? 1.0f : 0.0f, k == 1 ? 1.0f : 0.0f, k == 2 ? 1.0f : 0.0f } : axis(own, k);
							vec3 scaled = read3(m, own + 0x34 + std::uint32_t(k) * 12);
							vec3 turned{ a[0] * cs - a[1] * sn, a[0] * sn + a[1] * cs, a[2] };
							float scale = unrotated ? 1.0f : length(scaled) / std::max(length(a), 1e-9f);
							write3(m, own + 0x10 + std::uint32_t(k) * 12, turned);
							write3(m, own + 0x34 + std::uint32_t(k) * 12, { turned[0] * scale, turned[1] * scale, turned[2] * scale });
						}
					}
				}
				angle *= 57.29578f;
			}

			// Which way, as 1..4 (forward, right, back, left), if asked.
			if(code != 0)
			{
				if(mode == 2)
					code = h > vert ? (h > -vert ? 2 : 1) : (h <= -vert ? 4 : 3);
				else if(std::abs(angle) <= 45)
					code = 1;
				else if(std::abs(angle) >= 135)
					code = 3;
				else
					code = angle > 0 ? 4 : 2;
			}
			return write();
		}

		// 297 (0x46C710 case 0x129): climbing over a ledge. End flags |= 0x400000 (contacts below
		// the height are left out, 0x4377F0), flags |= 0x182 (contact response from +0x1C = 1 and
		// +0x20 = 0), the height at +0x1EC (0x4331D0; relative to a carrying platform's, +0x284,
		// which Learn_10's ledges don't have). 298 (0x46CE00 case 0x12A) clears only 0x400000.
		std::uint32_t climb_over(call& c)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value v;
			if(c.index == 297)
				next_arg(c, v);
			std::uint32_t base = dynamics_base(c, self, 0x1F0);
			if(!base)
				return c.args;
			live_memory& m = c.vm.memory();
			if(c.index == 298)
			{
				m.write<std::uint32_t>(base + 0xC, m.u32(base + 0xC) & ~0x400000u);
				return c.args;
			}
			m.write<std::uint32_t>(base + 0xC, m.u32(base + 0xC) | 0x400000);
			m.write<std::uint32_t>(base + 8, m.u32(base + 8) | 0x182);
			m.write<float>(base + 0x1C, 1.0f);
			m.write<float>(base + 0x20, 0.0f);
			m.write<float>(base + 0x1EC, v.as_float());
			return c.args;
		}

		// 263..269,271..273,275,277,293..295 (0x46C710): direct dynamics fields;
		// 266 converts degrees to a slope tangent. 274
		// (0x46CA40, case 0x46CB2B): the vector at base +0x178, but only its components the
		// argument makes positive. What the physics does with them isn't read yet.
		std::uint32_t set_dynamics_value(call& c)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value v;
			next_arg(c, v);
			std::uint32_t offset = 0;
			switch(c.index)
			{
			case 263: offset = 0x10; break;
			case 264: offset = 0x1C; break;
			case 265: offset = 0x20; break;
			case 266: offset = 0x14; break;
			case 267: case 268: case 269: offset = 0x154 + (c.index - 267) * 4; break;
			case 271: case 272: case 273: offset = 0x1DC + (c.index - 271) * 4; break;
			case 275: offset = 0x160; break;
			case 277: offset = 0x164; break;
			case 293: case 294: case 295: offset = 0x168 + (c.index - 293) * 4; break;
			}
			// Ask only for the field written, so the basic-block ones (263..266) work on any block.
			std::uint32_t base = dynamics_base(c, self, c.index == 274 ? 0x184 : std::max<std::uint32_t>(offset + 4, 0x10));
			if(!base)
				return c.args;
			live_memory& m = c.vm.memory();
			if(c.index == 274)
			{
				for(int i = 0; i < 3; i++)
					if(float f = v.component(i); f > 0)
						m.write<float>(base + 0x178 + std::uint32_t(i) * 4, f);
			}
			else
			{
				float f = c.index == 263 ? v.as_float() : v.component(0);
				if(c.index == 266) f = std::tan(f * 0.017453292f);
				if(offset) m.write<float>(base + offset, f);
			}
			return c.args;
		}

		// 276/278 (0x46CA40): replace/add the vector at dynamics +0x184.
		std::uint32_t dynamics_vector_value(call& c)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value v; next_arg(c, v);
			std::uint32_t base = dynamics_base(c, self, 0x190);
			if(base)
			{
				vec3 result = vec_of(v);
				if(c.index == 278)
				{
					vec3 previous = read3(c.vm.memory(), base + 0x184);
					for(int j = 0; j < 3; ++j) result[j] += previous[j];
				}
				write3(c.vm.memory(), base + 0x184, result);
			}
			return c.args;
		}

		// 1/4/5 (0x467D90 -> 0x4949B0/0x4949E0/0x494A30): byte mailbox or bounded health.
		std::uint32_t adjust_health(call& c)
		{
			value who, amount; next_arg(c, who); next_arg(c, amount);
			std::uint32_t actor = actor_value(c.vm, who);
			live_memory& m = c.vm.memory();
			std::uint32_t standard = actor ? safe_u32(m, actor + 4) : 0;
			if(!standard || !m.contains(standard, 0x34)) return c.args;
			if(c.index == 1) m.write<std::uint8_t>(standard + 0x30, std::uint8_t(amount.word()));
			else
			{
				int n = std::uint8_t(amount.as_int()), hp = m.u8(standard + 0x21);
				hp = c.index == 4 ? std::min(hp + n, int(m.u8(standard + 0x22))) : std::max(hp - n, 0);
				m.write<std::uint8_t>(standard + 0x21, std::uint8_t(hp));
			}
			return c.args;
		}

		// 435 (0x46FAA0): the input actions procedure 346 moves by: up, down, left, right, walk.
		std::uint32_t set_movement_actions(call& c)
		{
			for(std::uint32_t& action : c.vm.movement.actions)
			{
				value v;
				next_arg(c, v);
				action = v.word();
			}
			return c.args;
		}

		// 221 (0x47A1B8): the actor's gravity (dynamics base +0x10); 0 without dynamics. Rayman's
		// scripts read it and set it back (macro 35), so without it his gravity became 0.
		std::uint32_t gravity_of(call& c, value& out)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			std::uint32_t base = dynamics_base(c, self, 0x14);
			out = value::real(base ? c.vm.memory().f32(base + 0x10) : 0.0f);
			return c.args;
		}

		// 19 (0x47BCE0): a number as an integer (floats truncate). 20: a random integer between two
		// numbers, both included (0x449C10 reads a table of pre-made random numbers; any uniform
		// source does).
		std::uint32_t to_integer(call& c, value& out)
		{
			value a;
			next_arg(c, a);
			std::int32_t x = a.as_int();
			if(c.index == 20)
			{
				value b;
				next_arg(c, b);
				std::int32_t y = b.as_int();
				static std::uint32_t seed = 54321;
				seed = seed * 1664525u + 1013904223u;
				std::int64_t span = std::int64_t(y) - x + 1;
				x = span > 0 ? std::int32_t(x + std::int64_t(seed >> 8) * span / (1 << 24)) : x;
			}
			out = value::integer(x);
			return c.args;
		}

		// 36..41 (0x47BB70): one of two numbers, as a float. 36..40 compare two numbers first (<, >,
		// ==, <=, >=), 41 takes a condition. Only the chosen number is evaluated.
		std::uint32_t choose(call& c, value& out)
		{
			value a;
			next_arg(c, a);
			bool pick;
			if(c.index == 41)
				pick = (a.word() & 0xFF) != 0;
			else
			{
				value b;
				next_arg(c, b);
				float x = a.as_float(), y = b.as_float();
				bool r[] = { x < y, x > y, x == y, x <= y, x >= y };
				pick = r[c.index - 36];
			}
			value chosen;
			if(pick)
			{
				next_arg(c, chosen);
				c.args = c.vm.skip(c.args);
			}
			else
			{
				c.args = c.vm.skip(c.args);
				next_arg(c, chosen);
			}
			out = value::real(chosen.as_float());
			return c.args;
		}

		// 42, 43 (0x48AEA0): bit `n` (0..7) of the 3D data's marker byte, which animation events arm
		// for one tick with a point (the shot leaving Rayman's hand). 43 also hands the point to the
		// variable named by the node after its argument (only that node's index is read).
		std::uint32_t animation_marker(call& c, bool& result)
		{
			value n;
			next_arg(c, n);
			live_memory& m = c.vm.memory();
			std::uint32_t data = actor_part(c.vm, c.self, actor_field::data_3d);
			std::int32_t bit = n.as_int();
			result = data && bit >= 0 && bit <= 7 && (m.u8(data + data_3d::markers) >> bit & 1);
			if(c.index == 42)
				return c.args;
			if(!result)
				return c.vm.skip(c.args); // past the destination, however it is written
			std::uint32_t at = data + data_3d::marker_point;
			return c.vm.assign(c.self, c.args, value::vector(m.f32(at), m.f32(at + 4), m.f32(at + 8)));
		}

		// 77 (0x48B620 -> 0x410310): the current animation has played to its end. 106 (-> 0x410340):
		// it ran out this tick (3D data +0x8F).
		std::uint32_t animation_done(call& c, bool& result)
		{
			std::uint32_t target = c.vm.target(c.self, true);
			if(c.index == 77)
				result = animation_finished(c.vm, target);
			else
			{
				std::uint32_t data = actor_part(c.vm, target, actor_field::data_3d);
				result = data && c.vm.memory().u8(data + data_3d::reached_end);
			}
			return c.args;
		}

		// 79..102 (0x48B380): one bit of the dynamics flag words (+8, +0xC), the same bits procedures
		// 244..261 set. 79/80 and 100 clear the bit they test. 101 also hands the vector at dynamics
		// +0x1FC to the variable given as its argument when the bit is set.
		std::uint32_t dynamics_bit(call& c, bool& result)
		{
			static const std::pair<std::uint32_t, std::uint32_t> bits[24] = {
				{ 0xC, 0x10000 }, { 0xC, 0x10000 }, { 8, 0x1 }, { 8, 0x2 }, { 8, 0x4 }, { 8, 0x8 }, { 8, 0x10 }, { 8, 0x40 },
				{ 8, 0x20 }, { 0xC, 0x100 }, { 0xC, 0x200 }, { 0xC, 0x200 }, { 0xC, 0x200000 }, { 8, 0x80 }, { 8, 0x100 },
				{ 8, 0x200 }, { 8, 0x400 }, { 8, 0x800 }, { 8, 0x1000 }, { 0xC, 0x20 }, { 8, 0x2000 }, { 0xC, 0x2000 },
				{ 0xC, 0x40 }, { 0xC, 0x80000 },
			};
			std::uint32_t self = c.vm.target(c.self, true);
			// Only 101 reads past the flag words (+0x1FC, a complex block's); the rest work on basic
			// (0x154) and medium (0x1DC) blocks too, wherever in memory they sit.
			std::uint32_t base = dynamics_base(c, self, c.index == 101 ? 0x208 : 0x10);
			result = false;
			if(!base)
				return c.index == 101 ? c.vm.skip(c.args) : c.args;
			live_memory& m = c.vm.memory();
			auto [word, bit] = bits[c.index - 79];
			std::uint32_t flags = m.u32(base + word);
			result = (flags & bit) != 0;
			if(c.index == 79 || c.index == 80 || c.index == 100)
				m.write<std::uint32_t>(base + word, flags & ~bit);
			if(c.index != 101)
				return c.args;
			if(!result)
				return c.vm.skip(c.args);
			return c.vm.assign(c.self, c.args, value::vector(m.f32(base + 0x1FC), m.f32(base + 0x200), m.f32(base + 0x204)));
		}

		// 102, 103 (0x468B10 -> 0x4195A0): show (102) or hide (103) one part of the actor, or all of
		// them for 0xFFFF. Parts: 3D data +0x90, count +0x94, 0x14 bytes each: transform object at +0;
		// show/hide prefers the visible object at +4, falling back to +0 (0x4195A0). The flag is
		// kept at +0x11; showing clears bits 0, 1 and 7 of the part's
		// super object flags (+0x30), including the draw-suppression bit.
		std::uint32_t show_parts(call& c)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value which;
			next_arg(c, which);
			live_memory& m = c.vm.memory();
			std::uint32_t data = actor_part(c.vm, self, actor_field::data_3d);
			std::uint32_t parts = data && m.contains(data + 0x90, 8) ? m.u32(data + 0x90) : 0;
			const bool hide = c.index == 103;
			const auto index = std::uint16_t(which.as_int());
			if(!parts)
			{
				if(!data) return c.args;
				if(index == 0xFFFF)
					c.vm.set_channels_hidden(self, hide);
				else if(index < 255)
					c.vm.edit_channel_appearance(self, std::int16_t(index)).hidden = hide;
				return c.args;
			}
			std::uint32_t count = m.u32(data + 0x94);
			auto apply = [&](std::uint32_t entry) {
				if(!m.contains(entry, 0x14))
					return;
				m.write<std::uint8_t>(entry + 0x11, !hide);
				std::uint32_t part = m.u32(entry + 4) ? m.u32(entry + 4) : m.u32(entry);
				if(part && m.contains(part + 0x30, 4))
				{
					std::uint32_t flags = m.u32(part + 0x30);
					m.write<std::uint32_t>(part + 0x30, hide ? flags | 0x83u : flags & ~0x83u);
				}
			};
			if(index != 0xFFFF)
				apply(parts + index * 0x14u);
			else
				for(std::uint32_t i = 0; i < count; i++)
					apply(parts + i * 0x14);
			return c.args;
		}

		meta_handler change_state_and_wait()
		{
			// 1: change state, then wait until it plays (slot 0: success, slot 1: the state).
			return { [](call& c, std::uint32_t scratch) {
						value s;
						next_arg(c, s);
						live_memory& m = c.vm.memory();
						std::uint32_t data = actor_part(c.vm, c.self, actor_field::data_3d);
						bool ok = false;
						if(data)
						{
							m.write<std::uint32_t>(data + data_3d::requested_state, 0);
							ok = change_state(m, data, s.word(), false, c.vm.clock(), false, c.vm.actor_of(c.self));
						}
						m.write<std::uint32_t>(scratch, ok ? 1 : 0);
						m.write<std::uint32_t>(scratch + 12, s.word());
						return c.args;
					},
				[](interpreter& vm, std::uint32_t self, std::uint32_t scratch) -> std::uint8_t {
					live_memory& m = vm.memory();
					std::uint32_t data = actor_part(vm, self, actor_field::data_3d);
					if(!m.u32(scratch) || !data || m.u32(data + data_3d::requested_state) != m.u32(scratch + 12))
						return flow::done;
					return animation_finished(vm, self) ? flow::done : flow::stop;
				} };
		}

		// Meta 3 (0x481120 / 0x48CDA0): wait for the current animation pass.
		meta_handler wait_animation_pass()
		{
			return { [](call& c, std::uint32_t) { return c.args; },
				[](interpreter& vm, std::uint32_t self, std::uint32_t) -> std::uint8_t {
					auto data = actor_part(vm, self, actor_field::data_3d);
					return data && vm.memory().u8(data + data_3d::reached_end) ? flow::done : flow::stop;
				} };
		}

		meta_handler wait_animation()
		{
			// 2: wait for the current animation to end.
			return { [](call& c, std::uint32_t) { return c.args; },
				[](interpreter& vm, std::uint32_t self, std::uint32_t) -> std::uint8_t {
					return animation_finished(vm, self) ? flow::done : flow::stop;
				} };
		}

		// 174, 175 (0x4698A0): set or clear custom bit n (1-based), or the bits of a mask.
		std::uint32_t set_custom_bits(call& c)
		{
			std::uint32_t self = c.vm.target(c.self, true);
			value which, on;
			next_arg(c, which);
			next_arg(c, on);
			live_memory& m = c.vm.memory();
			std::uint32_t standard = actor_part(c.vm, self, actor_field::standard_game);
			if(!standard)
				return c.args;
			std::uint32_t bits = m.u32(standard + standard_game_field::custom_bits);
			if(c.index == 174)
			{
				std::int32_t n = which.as_int() - 1;
				if(n >= 0 && n < 32)
					bits = on.as_int() ? bits | 1u << n : bits & ~(1u << n);
			}
			else
			{
				std::uint32_t mask = std::uint32_t(which.as_int());
				bits = (mask & std::uint32_t(on.as_int())) | (~mask & bits);
			}
			m.write<std::uint32_t>(standard + standard_game_field::custom_bits, bits);
			return c.args;
		}

		// 351 (0x46FC60): set (third argument not 0) or clear bit n (1-based) of a bit-array variable,
		// the counterpart of function 248. Cages set their story bit this way when broken.
		std::uint32_t set_array_bit(call& c)
		{
			value array, which, on;
			next_arg(c, array);
			next_arg(c, which);
			next_arg(c, on);
			live_memory& m = c.vm.memory();
			std::int32_t n = which.as_int();
			if(n < 1 || array.type != value_type::buffer)
				return c.args;
			// The array: u32 element type, u8 count, elements from +8.
			std::uint32_t word = std::uint32_t(n - 1) / 32, bit = std::uint32_t(n - 1) % 32;
			if(word >= m.u8(array.word() + 4))
				return c.args;
			std::uint32_t at = array.word() + 8 + word * 4;
			m.write<std::uint32_t>(at, on.as_int() ? m.u32(at) | 1u << bit : m.u32(at) & ~(1u << bit));
			return c.args;
		}


		// 152/153 (0x46BC60 cases 0x98/0x99 -> 0x408520/0x408550).
		// The executable treats the argument as unsigned before clamping.
		std::uint32_t set_script_volume(call& c)
		{
			value v; next_arg(c, v);
			c.vm.script_volume[c.index == 152 ? 1 : 0] = std::min(std::uint32_t(v.as_int()), 127u);
			return c.args;
		}

		// 502 (0x47F560), 357 (0x46FE40 -> 0x422570),
		// 296 (0x46DE50), 513 (0x4730E0 case 0x201).
		std::uint32_t set_script_global(call& c)
		{
			value v; next_arg(c, v);
			switch(c.index)
			{
			case 502: c.vm.scripted_camera = std::uint8_t(v.as_int()); break;
			case 357: c.vm.display_offset = float(std::clamp(v.as_int(), 0, 100)) * 0.01f; break;
			case 296: c.vm.stationary_speed = v.as_float(); break;
			case 513: c.vm.random_level_choice = std::uint8_t(v.as_int()); break;
			}
			return c.args;
		}

		// 257 (0x47ABA0 case 0x101), 263 (0x47AD10 -> 0x4225B0).
		std::uint32_t script_global_value(call& c, value& out)
		{
			out = value::integer(c.index == 257 ? int(c.vm.script_volume[0]) : int(c.vm.display_offset * 100.0f));
			return c.args;
		}

		// 64 (0x47CBF0 -> 0x42E8D0): truncate the input action's analog value.
		std::uint32_t analog_value(call& c, value& out)
		{
			value action; next_arg(c, action); auto& m = c.vm.memory(); auto p = action.word();
			out = value::integer(p && m.contains(p + 0x10, 4) ? std::int32_t(m.f32(p + 0x10)) : 0);
			return c.args;
		}

		// 356 (0x46FE00 -> 0x4222C0): queue a display slot for the host.
		std::uint32_t request_display_mode(call& c)
		{
			value v; next_arg(c, v); auto i = v.as_int();
			if(c.vm.display_pending_mode == -1 && i >= 0 && i < 3 &&
				(!c.vm.display_available[i] || c.vm.display_mode_ids[i] != c.vm.display_current_mode))
				c.vm.display_pending_mode = i;
			return c.args;
		}
		// 260 (0x47AC50 -> 0x422200), 261 (0x47AC70 -> 0x422360),
		// 262 (0x47AC90 -> 0x4221D0), 264 (0x47ACD0 -> 0x422270).
		std::uint32_t display_mode_function(call& c, value& out)
		{
			if(c.index == 260)
			{
				int i = 0; while(i < 3 && (!c.vm.display_available[i] || c.vm.display_mode_ids[i] != c.vm.display_current_mode)) ++i;
				out = value::integer(i);
			}
			else if(c.index == 261) { c.vm.display_save_requested = true; out = value::integer(1); }
			else if(c.index == 262)
			{
				value index; next_arg(c, index); auto i = index.as_int();
				out = value::integer(i >= 0 && i < 3 ? c.vm.display_available[i] : 0);
			}
			else
			{
				value index; next_arg(c, index); auto i = index.as_int(); auto& m = c.vm.memory();
				if(!c.vm.display_label_buffer) c.vm.display_label_buffer = m.allocate(64);
				if(i >= 0 && std::size_t(i) < c.vm.display_modes.size())
				{
					auto size = c.vm.display_modes[i]; auto label = std::to_string(size[0]) + "x" + std::to_string(size[1]);
					for(std::size_t n = 0; n < label.size() && n < 63; ++n) m.write<std::uint8_t>(c.vm.display_label_buffer + std::uint32_t(n), std::uint8_t(label[n]));
					m.write<std::uint8_t>(c.vm.display_label_buffer + std::uint32_t(std::min<std::size_t>(label.size(), 63)), 0);
				}
				out = value::of(value_type::text, c.vm.display_label_buffer);
			}
			return c.args;
		}

		// 71 (0x48A950 case 0x47 -> 0x40FF10): test the animation transition guard.
		std::uint32_t can_change_state(call& c, bool& out)
		{
			value target; next_arg(c, target); auto& m = c.vm.memory();
			auto data = actor_part(c.vm, c.self, actor_field::data_3d);
			out = false; if(!data || !m.contains(data + 0x88, 4)) return c.args;
			if(target.word() == safe_u32(m, data + 8)) { out = true; return c.args; }
			auto state = safe_u32(m, data + 0x88);
			if(!state || !m.contains(state, 0x2b)) { out = true; return c.args; }
			std::set<std::uint32_t> seen;
			for(auto link = safe_u32(m, state + 8); link && seen.insert(link).second; link = safe_u32(m, link))
				if(safe_u32(m, link + 4) == target.word()) { out = true; return c.args; }
			seen.clear(); auto link = safe_u32(m, state + 0x14); auto count = safe_u32(m, state + 0x1c);
			for(std::uint32_t i = 0; link && i < count && seen.insert(link).second; ++i, link = safe_u32(m, link))
				if(safe_u32(m, link + 4) == target.word()) return c.args;
			out = m.u8(state + 0x2a) != 1; return c.args;
		}

		// 101 (0x468AB0): request engine shutdown (state 2), then stop the script.
		std::uint32_t quit_game(call& c)
		{
			c.vm.quit_requested = true;
			return c.args;
		}

		// 343..345 (0x46BB10): the bytes at 0x500FA4. 343 (value, value) sets the first two unless
		// the fourth is set; 344 (variable, variable) writes them into two of the actor's variables
		// (with the fourth set it clears each and gives 0); 345 (value) sets the third. The menu's
		// node 6 reads the pair at startup: both 0 is the boot menu.
		std::uint32_t menu_request(call& c)
		{
			auto& bytes = c.vm.menu_request;
			if(c.index == 344)
			{
				for(int i = 0; i < 2; i++)
				{
					std::uint8_t b = bytes[i];
					if(bytes[3])
						bytes[i] = b = 0;
					c.args = c.vm.assign(c.self, c.args, value::integer(b));
				}
				return c.args;
			}
			value v;
			next_arg(c, v);
			if(c.index == 345)
			{
				bytes[2] = std::uint8_t(v.as_int());
				return c.args;
			}
			value w;
			next_arg(c, w);
			if(!bytes[3])
			{
				bytes[0] = std::uint8_t(v.as_int());
				bytes[1] = std::uint8_t(w.as_int());
			}
			return c.args;
		}

		// 86, 87 (0x467970 -> 0x4054D0): go to the named level. Another entrance of this one happens at
		// once (enter_same_level); otherwise the engine loads it after the tick;
		// the menu's New Game ends in procedure_87("jail_10").
		std::uint32_t change_level(call& c)
		{
			value name;
			next_arg(c, name);
			const std::string level = text_of(c.vm, name);
			if(c.vm.enter_same_level(level)) return c.args;
			c.vm.level_request = level;
			c.vm.level_request_flag = c.index == 86;
			return c.args;
		}

		// 242 (0x469960): select the low byte of the language setting. The original
		// also persists its name in ubi.ini; the runtime selection is kept here.
		std::uint32_t set_language(call& c)
		{
			value selected;
			next_arg(c, selected);
			c.vm.language = static_cast<std::uint8_t>(selected.as_int());
			if(c.vm.on_language_selected) c.vm.on_language_selected(c.vm.language);
			return c.args;
		}

		// 252 (0x47AAD0): the language index the game runs in.
		std::uint32_t language(call& c, value& out)
		{
			out = value::integer(c.vm.language);
			return c.args;
		}

		// 265 (0x47AD30, 0x408290 -> 0x408200): how many save slots there are, counted as the folders
		// in the save folder whose names start with "Slot" (so not HiddenSlot). Its argument is
		// evaluated and not used.
		std::uint32_t save_slot_count(call& c, value& out)
		{
			value unused;
			next_arg(c, unused);
			std::int32_t n = 0;
			std::error_code error;
			if(!c.vm.save_folder.empty())
				for(const auto& entry : std::filesystem::directory_iterator(c.vm.save_folder, error))
				{
					std::string name = entry.path().filename().string();
					if(entry.is_directory(error) && name.size() >= 4 && name.compare(0, 4, "Slot") == 0)
						n++;
				}
			out = value::integer(n);
			return c.args;
		}

		// 67 (0x469580), 68 (0x469640): switch another actor's normal (67) or reflex (68) behaviour,
		// as 69 and 70 do for the actor itself. The portal hands Rayman over this way, so his scripts
		// go on straight from the frame he is let go.
		std::uint32_t change_other_behaviour(call& c)
		{
			value who, behaviour;
			next_arg(c, who);
			next_arg(c, behaviour);
			std::uint32_t so = c.vm.super_object_of(actor_value(c.vm, who));
			std::uint32_t mind = so ? mind_of(c.vm, so) : 0;
			if(!mind)
				return c.args;
			live_memory& m = c.vm.memory();
			bool normal = c.index == 67;
			std::uint32_t intelligence = m.u32(mind + (normal ? mind_field::normal : mind_field::reflex));
			if(!intelligence)
				return c.args;
			// Only a switch of the part that is running now, by the actor itself, restarts its rules.
			bool running_normal = m.u8(mind + mind_field::running_normal) != 0;
			bool other = so != c.self || running_normal != normal;
			c.vm.change_behaviour(intelligence, behaviour.word(), other);
			return c.args;
		}

		// 69 (0x4696C0): switch the actor's normal behaviour. From the normal behaviour itself, its
		// rules start over under the new one this same frame.
		std::uint32_t change_behaviour(call& c)
		{
			value behaviour;
			std::uint32_t next = c.vm.eval(c.self, c.args, behaviour);
			std::uint32_t mind = mind_of(c.vm, c.self);
			bool from_reflex = c.vm.memory().u8(mind + mind_field::running_normal) == 0;
			c.vm.change_behaviour(c.vm.memory().u32(mind + mind_field::normal), behaviour.word(), from_reflex);
			return next;
		}
	}

	void teleport_actor(interpreter& vm, std::uint32_t super_object, vec3 where)
	{
		if(super_object) move_super_object(vm, super_object, where);
	}

	void install_exe_reads(interpreter& vm, const std::filesystem::path& game_folder)
	{
		// The PE section table: find `.extra` and keep its bytes as the file has them (it is
		// read-only, so memory holds the same). The GOG exe maps it at 0x517000.
		auto extra = std::make_shared<std::vector<std::uint8_t>>();
		for(const auto& name : { "Rayman2.exe", "rayman2.exe", "RAYMAN2.EXE" })
		{
			std::error_code error;
			const auto path = game_folder / name;
			if(!std::filesystem::is_regular_file(path, error)) continue;
			std::ifstream in(path, std::ios::binary);
			std::vector<std::uint8_t> file((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
			auto u16 = [&](std::size_t at) { return at + 2 <= file.size() ? std::uint32_t(file[at] | file[at + 1] << 8) : 0u; };
			auto u32 = [&](std::size_t at) { return at + 4 <= file.size() ? std::uint32_t(file[at] | file[at + 1] << 8 | file[at + 2] << 16 | std::uint32_t(file[at + 3]) << 24) : 0u; };
			const std::size_t pe = u32(0x3C);
			if(pe + 24 > file.size() || u32(pe) != 0x4550) break;
			const std::size_t sections = pe + 24 + u16(pe + 20);
			for(std::uint32_t i = 0; i < u16(pe + 6); ++i)
			{
				const std::size_t at = sections + 40 * i;
				if(at + 40 > file.size() || std::memcmp(file.data() + at, ".extra\0", 7) != 0) continue;
				const std::size_t size = u32(at + 16), offset = u32(at + 20);
				if(offset < file.size())
					extra->assign(file.begin() + std::ptrdiff_t(offset), file.begin() + std::ptrdiff_t(std::min(file.size(), offset + size)));
				break;
			}
			break;
		}
		vm.on_function(283, [extra](call& c, value& out) {
			value a; next_arg(c, a);
			const std::uint32_t at = a.word();
			std::uint32_t word = 0;
			if(std::uint64_t(at) + 4 <= extra->size())
				std::memcpy(&word, extra->data() + at, 4);
			out = value::integer(std::int32_t(word));
			return c.args;
		});
	}

	void register_handlers(interpreter& vm)
	{
		for(std::uint32_t i : { 0, 1, 2, 3 })
			vm.on_condition(i, logic);
		for(std::uint32_t i : { 4, 5, 6, 7, 8, 9 })
			vm.on_condition(i, compare);
		for(std::uint32_t i : { 44, 45, 46, 47 })
			vm.on_condition(i, input_state);
		vm.on_condition(48, time_elapsed);
		vm.on_condition(54, line_of_sight);
		for(std::uint32_t i : { 49, 50, 51, 52, 53 })
			vm.on_condition(i, valid);
		vm.on_condition(66, collision_event_flag);
		vm.on_procedure(157, place_self);
		vm.on_procedure(135, spin_dynamics);
		vm.on_procedure(138, face_actor); vm.on_procedure(415, turn_toward_point); vm.on_procedure(416, turn_toward_point);
		vm.on_procedure(136, turn_by);
		vm.on_procedure(81, start_over);
		vm.on_procedure(79, restart_level);
		vm.on_procedure(92, return_to_checkpoint);
		vm.on_procedure(82, clear_cast_ignore_mask);
		vm.on_procedure(313, set_view_size_or_origin);
		vm.on_procedure(315, set_view_size_or_origin);
		vm.on_procedure(347, set_analog_actions);
		vm.on_procedure(349, calibrate_analog);
		vm.on_procedure(437, calibrate_analog);
		vm.on_procedure(350, calibrate_analog);
		vm.on_procedure(436, calibrate_analog);
		vm.on_procedure(418, reacquire_input);
		for(std::uint32_t i : { 76, 77, 78 })
			vm.on_procedure(i, loop_procedure);
		for(std::uint32_t i = 34; i <= 37; i++)
			vm.on_condition(i, own_zone_flags);
		for(std::uint32_t i = 27; i <= 32; i++)
			vm.on_condition(i, contact);
		vm.on_condition(77, animation_done);
		vm.on_condition(106, animation_done);
		vm.on_condition(42, animation_marker);
		vm.on_condition(43, animation_marker);
		for(std::uint32_t i = 79; i <= 102; i++)
			vm.on_condition(i, dynamics_bit);
		vm.on_procedure(198, set_dynamics_xy);
		vm.on_procedure(190, set_forward_speed);
		vm.on_procedure(288, set_dynamics_xy);
		vm.on_procedure(435, set_movement_actions);
		vm.on_procedure(346, read_movement);
		for(std::uint32_t i : { 263, 264, 265, 266, 267, 268, 269, 271, 272, 273, 275, 277, 293, 294, 295 })
			vm.on_procedure(i, set_dynamics_value);
		vm.on_procedure(270, dynamics_triple);
		vm.on_procedure(276, dynamics_vector_value);
		vm.on_procedure(278, dynamics_vector_value);
		for(std::uint32_t i : { 1, 4, 5 }) vm.on_procedure(i, adjust_health);
		vm.on_procedure(291, dynamics_triple);
		vm.on_procedure(292, dynamics_triple);
		vm.on_procedure(297, climb_over);
		vm.on_procedure(298, climb_over);
		vm.on_procedure(274, set_dynamics_value);
		vm.on_procedure(102, show_parts);
		vm.on_procedure(103, show_parts);
		vm.on_condition(65, bits_overlap);
		for(std::uint32_t i = 61; i <= 64; i++)
			vm.on_condition(i, contact_has_surface);
		vm.on_function(196, contact_surface);
		vm.on_function(197, contact_surface);
		vm.on_function(189, contact_sum_normal);
		vm.on_function(191, contact_point);
		vm.on_function(192, contact_slot_point);
		vm.on_function(193, contact_grab_point);
		vm.on_condition(72, bits_overlap);
		vm.on_condition(74, inside_waypoint);
		vm.on_condition(109, graph_capability);
		vm.on_condition(78, state_flag);
		vm.on_condition(103, is_zero_vector);
		vm.on_condition(67, ground_surface);
		vm.on_condition(68, in_behaviour);
		vm.on_condition(69, in_behaviour);
		vm.on_condition(104, carried_by);
		vm.on_condition(33, contact_actor);
		vm.on_condition(56, updated_this_frame);
		vm.on_procedure(91, rerun_actor);
		vm.on_procedure(342, set_animation_limit);
		for(std::uint32_t i : { 183,184,185,186,187,189,191,192,193,195,196,197,199,202,203,204,205,206,208,209,210,211,212,281,282,283,284,285,286,287 })
			vm.on_procedure(i, speed_components);
		vm.on_procedure(80, [](call& c) { reinstall_state_mechanics(c.vm.memory(), c.vm.actor_of(c.self)); return c.args; }); // 0x467770
		vm.on_condition(70, in_state);
		vm.on_condition(75, custom_bit);
		vm.on_condition(119, is_kind);
		vm.on_condition(120, is_kind);
		for(std::uint32_t i = 10; i <= 14; i++)
			vm.on_condition(i, actor_inside_zone);

		vm.on_function(0, position);
		vm.on_function(1, [](call& c, value& out) { out = value_of(position_of(c.vm, c.self)); return c.args; }); // 0x47B830
		vm.on_function(18, waypoint_location);
		vm.on_function(114, nearest_waypoint);
		vm.on_function(115, nearest_waypoint);
		vm.on_function(116, nearest_waypoint);
		vm.on_function(117, nearest_waypoint);
		auto paths = std::make_shared<std::map<std::uint32_t, graph_path>>();
		vm.on_function(121, [paths](call& c, value& out) { return shortest_graph_path(c, out, *paths); });
		for(std::uint32_t i : { 122, 123 })
			vm.on_function(i, [paths](call& c, value& out) { return make_graph_path(c, out, *paths); });
		for(std::uint32_t i : { 126, 127, 128, 129, 130, 131, 132, 133, 137, 138 })
			vm.on_function(i, [paths](call& c, value& out) { return graph_path_query(c, out, *paths); });
		for(std::uint32_t i : { 43, 44, 45, 46, 47, 48 })
			vm.on_function(i, hit_points);
		vm.on_function(10, distance);
		vm.on_function(19, to_integer);
		vm.on_function(221, gravity_of);
		vm.on_function(20, to_integer);
		for(std::uint32_t i = 36; i <= 41; i++)
			vm.on_function(i, choose);
		vm.on_function(3, distance_to);
		for(std::uint32_t i : { 2, 4, 5, 6, 7, 8, 9, 11, 12, 13, 14, 15, 16, 17 })
			vm.on_function(i, relative);
		for(std::uint32_t i : { 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 32, 33, 34, 35 })
			vm.on_function(i, float_math);
		vm.on_function(52, against_axes);
		vm.on_function(54, against_axes);
		vm.on_function(51, along_axes);
		vm.on_function(53, along_axes);
		vm.on_function(209, reflect);
		vm.on_function(60, clock_function);
		vm.on_function(61, clock_function);
		vm.on_function(149, dot_product);
		for(std::uint32_t i : { 178, 179 }) vm.on_function(i, closest_displacement);
		vm.on_function(238, ballistic_velocity);
		vm.on_function(239, animation_motion_vector);
		for(std::uint32_t i : {107,108,110,111,112}) vm.on_condition(i, capability_test);
		vm.on_function(311, secondary_dynamics_vector);
		for(std::uint32_t i = 270; i <= 272; ++i) vm.on_function(i, standard_byte);
		vm.on_function(148, animation_frame_count);
		vm.on_function(118, cheapest_neighbor);
		vm.on_procedure(395, graph_node_bits);
		for(std::uint32_t i : {97, 98, 99, 216}) vm.on_procedure(i, channel_enabled);
		vm.on_procedure(364, high_word_masks);
		for(std::uint32_t i = 70; i <= 80; ++i) vm.on_function(i, percentage_channels);
		for(std::uint32_t i = 140; i <= 144; ++i) vm.on_function(i, graph_fields);
		vm.on_procedure(400, reset_graph_fields);
		for(std::uint32_t i : { 162, 164, 165 })
			vm.on_function(i, matrix_vector);
		for(std::uint32_t i = 210; i <= 213; ++i) vm.on_function(i, channel_position);
		for(std::uint32_t i = 169; i <= 171; ++i) vm.on_function(i, zone_midpoint);
		vm.on_procedure(66, empty_procedure);
		for(std::uint32_t i = 180; i <= 185; i++)
			vm.on_function(i, vector_ops);
		vm.on_function(240, parent_actor);
		vm.on_function(66, generate_actor);
		vm.on_condition(41, list_empty);
		vm.on_function(49, list_function);
		vm.on_function(50, list_function);
		vm.on_procedure(22, touching_actors);
		vm.on_condition(15, zones_overlap);
		vm.on_condition(19, zone_touches_actor);
		vm.on_condition(20, zone_touches_actor);
		vm.on_condition(22, actors_touch); vm.on_condition(24, actors_touch);
		vm.on_procedure(158, copy_animation_part);
		vm.on_procedure(231, scale_animation_part);
		vm.on_procedure(18, actors_in_region);
		vm.on_procedure(217, aim_animation_part);
		vm.on_procedure(218, place_animation_part);
		vm.on_procedure(219, place_animation_part);
		for(std::uint32_t i = 232; i <= 234; i++)
			vm.on_procedure(i, write_collision_event);
		for(std::uint32_t i = 205; i <= 207; i++)
			vm.on_function(i, read_collision_event);
		vm.on_procedure(333, super_object_flag_1);
		for(std::uint32_t i : { 25, 27, 28, 303 }) vm.on_procedure(i, edit_actor_list);
		vm.on_procedure(32, list_drop);
		vm.on_procedure(33, list_drop);
		vm.on_procedure(36, list_drop);
		vm.on_procedure(37, list_drop);
		vm.on_procedure(11, transparency_on);
		vm.on_procedure(12, transparency_level);
		vm.on_procedure(14, part_transparency); vm.on_procedure(16, part_transparency);
		vm.on_procedure(13, draw_flag);
		vm.on_procedure(94, set_object_list);
		vm.on_procedure(160, shift_self);
		vm.on_function(67, generated_count);
		vm.on_function(112, homing_target); // 0x476960 case 0x70
		vm.on_function(113, homing_target);
		vm.on_function(64, analog_value);
		vm.on_function(154, collision_centre);
		vm.on_function(186, direction_angle);
		vm.on_function(187, direction_angle);
		vm.on_function(190, contact_normal);
		vm.on_function(310, camera_move_vector);
		vm.on_function(313, camera_solved_position);
		vm.on_function(31, absolute);
		vm.on_function(42, smooth);
		vm.on_function(62, frame_time);
		vm.on_function(150, vector_math);
		vm.on_function(151, vector_math);
		vm.on_function(163, minus_y_axis);
		vm.on_function(198, cast_segment);
		vm.on_function(199, cast_segment);
		vm.on_function(201, cast_segment);
		vm.on_condition(80, lost_support);
		for(int i = 166; i <= 168; i++)
			vm.on_function(i, zone_position);
		for(int i = 175; i <= 177; i++)
			vm.on_function(i, zone_size);
		vm.on_function(248, bit_array);
		vm.on_function(249, bit_array);
		for(std::uint32_t i = 102; i <= 107; i++)
			vm.on_function(i, gauge_function);

		for(std::uint32_t i = 56; i <= 59; ++i) vm.on_procedure(i, wave_settings);
		vm.on_procedure(2, restore_health);
		vm.on_procedure(64, enable_action);
		vm.on_procedure(65, enable_action);
		// 365/366 (0x46FF90 cases 0x16d/0x16e) both evaluate one argument.
		vm.on_procedure(365, [](call& c) { value v; next_arg(c, v); c.vm.saved_channel_1_event = c.vm.current_channel_1_event; return c.args; });
		// 366 has no other effect.
		vm.on_procedure(366, [](call& c) { value v; next_arg(c, v); return c.args; });
		// 68 (0x47CC30 case 0x44): level request mailbox byte.
		vm.on_function(69, [](call& c, value& out) { out = value::integer(int(c.vm.entrance >> 16)); return c.args; }); // 0x47CC30 case 0x45
		vm.on_function(68, [](call& c, value& out) { out = value::integer(c.vm.menu_request[2]); return c.args; });
		for(auto i : {284, 285, 286, 287, 292, 303}) vm.on_function(i, camera_parameter_303);
		vm.on_condition(146, camera_fixed_condition);
		vm.on_function(208, contact_actor_208);
		vm.on_procedure(422, sound_factor);
		vm.on_procedure(423, sound_factor);
		vm.on_procedure(424, sound_factor);
		vm.on_procedure(60, line_wave); vm.on_procedure(61, line_wave);
		vm.on_procedure(355, empty_procedure); // 0x472F90: empty handler
		vm.on_procedure(407, freeze_animation);
		vm.on_procedure(387, switch_actor_light); vm.on_procedure(388, store_level_word); vm.on_procedure(83, select_main_actor);
		vm.on_procedure(441, wave_snapshot); vm.on_procedure(442, wave_snapshot);
		vm.on_function(275, bitwise_puzzle); vm.on_function(277, bitwise_puzzle);
		vm.on_function(273, cd_check);
		// 126 (0x48BBA0 -> 0x459BD0): the sound system's global stream slot is busy (0x4B95B8: set
		// when 0x459950 starts it, cleared when the sound system resets, 0x4597E0). Bonux asks it
		// before starting its sound with procedure 117. We don't track that slot yet: never busy.
		vm.on_condition(126, [](call& c, bool& result) { result = false; return c.args; });
		// 256 (0x47ABA0 case 0x100 -> 0x453680): channel 1 group volume.
		vm.on_function(256, [](call& c, value& out) { out = value::integer(int(c.vm.script_volume[1])); return c.args; });

		vm.on_procedure(0, set_hit_points);
		vm.on_procedure(6, set_hit_points);
		vm.on_procedure(318, set_custom_bit_9);
		vm.on_procedure(67, change_other_behaviour);
		vm.on_procedure(68, change_other_behaviour);
		vm.on_procedure(69, change_behaviour);
		// 116 is not read yet (42..47, the fog override, are registered further down).
		vm.on_procedure(116, not_yet);
		for(std::uint32_t i : { 115, 117, 118, 119 })
			vm.on_procedure(i, play_sound);
		// 505..507 (0x4731B0): the on-screen text slots the menu fills. Shared handler, so each
		// entry gets its own function; the state lives in game/src/screen_text.cc.
		vm.on_procedure(505, text_slot_set);
		vm.on_procedure(506, text_slot_field);
		vm.on_procedure(507, text_slot_put);
		// 369 (0x470210): open a string with the desktop shell (the Menu level's Site entry).
		vm.on_procedure(369, open_url);
		for(std::uint32_t i : { 176, 182, 188, 194, 201, 207, 280 })
			vm.on_procedure(i, set_dynamics_vector);
		vm.on_procedure(70, change_behaviours);
		vm.on_procedure(71, change_behaviours);
		for(std::uint32_t i : { 72, 73, 74, 75 })
			vm.on_procedure(i, change_state_procedure);
		vm.on_procedure(88, pending_signal);
		vm.on_procedure(89, set_animation_speed);
		vm.on_procedure(84, switch_actor);
		vm.on_procedure(85, switch_actor);
		vm.on_procedure(139, remove_actor);
		vm.on_procedure(140, remove_actor);
		for(std::uint32_t i : { 177, 178, 179, 180 })
			vm.on_procedure(i, set_dynamics_axis);
		vm.on_procedure(181, set_dynamics_xyz);
		for(std::uint32_t i = 244; i <= 262; i++)
			if(i != 255)
				vm.on_procedure(i, dynamics_flag);
		vm.on_procedure(312, super_object_flag);
		vm.on_procedure(314, set_view_bounds);
		for(std::uint32_t i = 321; i <= 332; i++)
			vm.on_procedure(i, zone_mode);
		vm.on_procedure(341, brain_period);
		vm.on_procedure(237, set_brain_byte);
		for(std::uint32_t i : { 146, 150, 305 }) vm.on_procedure(i, dynamics_option);
		vm.on_condition(124, [](call& c, bool& out) { out = c.vm.menu_request[3] != 0; return c.args; }); // 0x48BB70
		vm.on_procedure(438, set_standard_byte);
		vm.on_procedure(439, set_standard_byte);
		for(std::uint32_t i : { 307, 308, 309, 420 }) vm.on_procedure(i, move_zone);
		for(std::uint32_t i = 38; i <= 40; ++i) vm.on_condition(i, list_contains);
		vm.on_procedure(340, collision_byte);
		vm.on_procedure(62, object_bit);
		vm.on_procedure(311, object_bit);
		for(std::uint32_t i = 334; i <= 339; i++)
			vm.on_procedure(i, collision_option);
		for(std::uint32_t i = 378; i <= 385; i++)
			vm.on_procedure(i, gauge);
		for(std::uint32_t i : { 396, 397, 398 })
			vm.on_procedure(i, capabilities);
		for(std::uint32_t i = 42; i <= 47; ++i) vm.on_procedure(i, fog_override);
		vm.on_procedure(200, teleport);
		vm.on_procedure(393, select_colour_set);
		vm.on_procedure(405, animation_seek);
		vm.on_procedure(406, animation_seek);
		vm.on_procedure(426, sound_group);
		vm.on_procedure(427, sound_group);
		vm.on_procedure(409, place_screen_object);
		vm.on_procedure(410, place_screen_object_in_pass);
		vm.on_procedure(411, remove_screen_object);
		vm.on_procedure(413, stack_screen_objects);
		vm.on_procedure(301, carrier_procedure);
		vm.on_procedure(302, carrier_procedure);
		vm.on_procedure(304, carrier_procedure);
		vm.on_procedure(306, pause_game);
		vm.on_procedure(504, pause_effects);
		vm.on_condition(76, actor_in_world);
		vm.on_procedure(433, face_horizontal);
		vm.on_procedure(171, orient_from_vectors);
		vm.on_procedure(172, orient_from_vectors);
		vm.on_procedure(503, start_effect);
		vm.on_procedure(161, face_direction);
		for(std::uint32_t i : { 163, 164, 165 })
			vm.on_procedure(i, rotate_local);
		vm.on_procedure(166, rotate_about_axis);
		vm.on_procedure(167, rotate_about_axis);
		for(unsigned i = 168; i <= 170; ++i) vm.on_procedure(i, rotate_local_pivot_or_part);
		for(unsigned i = 221; i <= 223; ++i) vm.on_procedure(i, rotate_local_pivot_or_part);
		vm.on_procedure(173, set_scale);
		vm.on_procedure(235, clear_contacts);
		vm.on_procedure(236, clear_contacts);
		vm.on_meta_action(0, wait_time());
		vm.on_meta_action(1, change_state_and_wait());
		vm.on_meta_action(2, wait_animation());
		vm.on_meta_action(3, wait_animation_pass());
		vm.on_procedure(174, set_custom_bits);
		vm.on_procedure(351, set_array_bit);
		for(std::uint32_t i : { 343, 344, 345 })
			vm.on_procedure(i, menu_request);
		vm.on_function(252, language);
		vm.on_procedure(242, set_language);
		vm.on_procedure(152, set_script_volume);
		vm.on_procedure(153, set_script_volume);
		for(auto i : {502, 357, 296, 513}) vm.on_procedure(i, set_script_global);
		vm.on_function(257, script_global_value);
		vm.on_function(263, script_global_value);
		vm.on_procedure(356, request_display_mode);
		for(auto i : {260, 261, 262, 264}) vm.on_function(i, display_mode_function);
		vm.on_condition(71, can_change_state);
		vm.on_procedure(101, quit_game);
		vm.on_procedure(86, change_level);
		vm.on_procedure(87, change_level);
		vm.on_function(265, save_slot_count);
		vm.on_condition(55, is_activable);
		vm.on_condition(57, in_world);
		vm.on_procedure(175, set_custom_bits);
		// 444..500: the script camera's parameter blocks and its global settings.
		for(std::uint32_t i : { 445, 446 })
			vm.on_procedure(i, set_camera_vector_procedure);
		for(std::uint32_t i = 447; i <= 466; i++)
			vm.on_procedure(i, set_camera_parameter);
		for(std::uint32_t i = 472; i <= 480; i++)
			vm.on_procedure(i, set_camera_options_72);
		for(std::uint32_t i = 481; i <= 490; i++)
			vm.on_procedure(i, set_camera_options_70);
		for(std::uint32_t i = 495; i <= 497; i++)
			vm.on_procedure(i, set_camera_fixed_vector);
		vm.on_procedure(444, camera_commit);
		vm.on_procedure(467, set_camera_target);
		vm.on_procedure(468, set_camera_second_target);
		vm.on_procedure(159, start_camera_points);
		vm.on_procedure(491, set_camera_setting);
		vm.on_procedure(492, camera_settings_copy);
		vm.on_procedure(493, camera_settings_copy);
		vm.on_procedure(499, camera_focus);
		vm.on_procedure(500, restore_camera_parameters);
	}

	// Script handler aliases by Rayman 2 PC table and index.
	// Original names from Rayman 3's debug info (LawlessCowboy/ray3, reference only).
	// Behaviour confirmed against Rayman2.exe unless marked likely (by order and
	// plausible behaviour). See docs/formats/scripts.md for provenance and R3 IDs.
	//
	// Procedure
	// 0: eProc_SetHitPoints
	// 1: eProc_SetHitPointsInit
	// 2: eProc_SetHitPointsToInitValue
	// 3: eProc_SetHitPointsToMaxValue
	// 4: eProc_AddHitPoints
	// 5: eProc_SubHitPoints
	// 6: eProc_SetHitPointsMax
	// 7: eProc_SetHitPointsMaxToInitValue
	// 8: eProc_SetHitPointsMaxToMaxValue
	// 9: eProc_AddHitPointsMax
	// 10: eProc_SubHitPointsMax
	// 11: eProc_TransparentDisplay
	// 12: eProc_SetTransparency
	// 13: eProc_ACT_SetDrawFlag
	// 14: eProc_ModuleTransparentDisplay
	// 15: eProc_ModuleTransparentDisplay2 (likely)
	// 16: eProc_SetModuleTransparency
	// 17: eProc_SetModuleTransparency2 (likely)
	// 18: eProc_ListAffectPersoZDD
	// 19: eProc_ListAffectModuleZDD
	// 20: eProc_ListAffectPersoZDE
	// 21: eProc_ListAffectModuleZDE
	// 22: eProc_ListAffectPersoTypeZDE
	// 23: eProc_ListAffectModuleTypeZDE
	// 24: eProc_ListAffectTypeZDEWithTypeZDE
	// 25: eProc_AddPersoInList
	// 26: eProc_AddPersoInListAt
	// 27: eProc_DeletePersoAtInList
	// 28: eProc_FindPersoAndDeleteInList
	// 29: eProc_ListSelect
	// 30: eProc_ListUnSelect
	// 31: eProc_ListSort
	// 32: eProc_ListSortByFamily
	// 33: eProc_ListSortByModel
	// 34: eProc_FillListWithAllPersoOfAFamily
	// 35: eProc_FillListWithAllPersoOfAModel
	// 36: eProc_DeleteFamilyInList
	// 37: eProc_DeleteModelInList
	// 38: eProc_ListUnion
	// 39: eProc_ListInter
	// 40: eProc_ListDiff
	// 41: eProc_ListAdd
	// 42: eProc_FogActivate
	// 43: eProc_SetFogColor
	// 44: eProc_SetFogNearFarInf
	// 45: eProc_SetFogBlend
	// 46: eProc_RestoreFog
	// 47: eProc_SaveFog
	// 48: eProc_Magnet_ActiveMagnet (likely)
	// 49: eProc_Magnet_DeactiveMagnet (likely)
	// 50: eProc_Magnet_SetStrength (likely)
	// 51: eProc_Magnet_SetFar (likely)
	// 52: eProc_Magnet_SetNear (likely)
	// 53: eProc_Magnet_SetDuration (likely)
	// 54: eProc_FootPath_AddFootPrint (likely)
	// 55: eProc_FootPath_Clear (likely)
	// 56: eProc_SinEffect_SetFreq
	// 57: eProc_SinEffect_SetAmplitude
	// 58: eProc_SinEffect_SetState
	// 59: eProc_SinEffect_SetFreq3D
	// 62: eProc_SPO_SetDrawFlag
	// 63: eProc_SPO_SetEngineDisplayModeFlag
	// 64: eProc_DeactivateBut
	// 65: eProc_ActivateBut
	// 67: eProc_ChangeComport
	// 68: eProc_ChangeComportReflex
	// 69: eProc_ChangeMyComport
	// 70: eProc_ChangeMyComportReflex
	// 71: eProc_ChangeMyComportAndMyReflex
	// 72: eProc_ChangeAction
	// 73: eProc_ChangeActionForce
	// 74: eProc_ChangeActionRandom
	// 75: eProc_ChangeActionWithEvents
	// 76: eKeyWord_Boucle
	// 77: eKeyWord_FinBoucle
	// 78: eKeyWord_Break
	// 79: eProc_PlayerIsDead
	// 80: eProc_ResetDynamicsWithCard
	// 81: eProc_BreakAI
	// 82: eProc_IgnoreTraceFlagForNextPicking
	// 83: eProc_SetMainActor
	// 84: eProc_ActivateObject
	// 85: eProc_DesactivateObject
	// 86: eProc_ChangeMap
	// 88: eProc_SetActionReturn
	// 89: eProc_FactorAnimationFrameRate
	// 90: eProc_SetCharacterPriority
	// 91: eProc_ForcePersoHandling
	// 92: eProc_PlayerIsDeadWithPlacement
	// 93: eProc_SwapLinkTableObjects
	// 94: eProc_ChangeCurrentObjectTable
	// 95: eProc_BuildObjectTableFromTableAndString
	// 96: eProc_BuildObjectTableFromFormattedString
	// 101: eProc_QuitGame
	// 102: eProc_ActivateChannel
	// 103: eProc_DeactivateChannel
	// 104: eProc_PersoLightOn
	// 105: eProc_PersoLightOff
	// 106: eProc_SetPersoLightColor
	// 107: eProc_SetPersoLightNearFar
	// 108: eProc_SetPersoLightLittleBigAlpha
	// 109: eProc_SetPersoLightGyrophare
	// 110: eProc_SetPersoLightPulse
	// 111: eProc_SetPersoLightParalleleType
	// 112: eProc_SetPersoLightSphericalType
	// 113: eProc_SetPersoLightHotSpotType
	// 114: eProc_SetPersoLightAmbientType
	// 120: eProc_DefaultDisplay
	// 121: eProc_DisplayVignette
	// 122: eProc_DeleteVignette
	// 123: eProc_PRT_SetGeneratorOn (likely)
	// 124: eProc_PRT_SetGeneratorOff (likely)
	// 125: eProc_PRT_SetGenerator (likely)
	// 126: eProc_PRT_SetModeNone (likely)
	// 127: eProc_PRT_SetModeContinuous (likely)
	// 128: eProc_PRT_SetModeCrenel (likely)
	// 129: eProc_PRT_SetModeProbability (likely)
	// 130: eProc_PRT_SetNumberConstant (likely)
	// 131: eProc_PRT_SetNumberProbabilist (likely)
	// 132: eProc_PRT_SetInfiniteLifeTime (likely)
	// 133: eProc_PRT_SetConstantLifeTime (likely)
	// 134: eProc_PRT_SetPobabilistLifeTime (likely)
	// 135: eProc_Turn
	// 136: eProc_Turn2
	// 137: eProc_DeltaTurnPerso
	// 138: eProc_TurnPerso
	// 139: eProc_KillPerso
	// 140: eProc_KillPersoAndClearVariable
	// 157: eProc_SetPersoAbsolutePosition (likely)
	// 158: eProc_SetPersoAtModulePosition (likely)
	// 160: eProc_RelativeMovePerso (likely)
	// 161: eProc_ChangePersoAnySighting (likely)
	// 162: eProc_ChangePersoSightingWithOffset (likely)
	// 163: eProc_RotatePersoAroundX (likely)
	// 164: eProc_RotatePersoAroundY (likely)
	// 165: eProc_RotatePersoAroundZ (likely)
	// 166: eProc_RotatePersoAroundVector (likely)
	// 167: eProc_RotatePersoAroundVectorWithOffset (likely)
	// 168: eProc_RotatePersoAroundXwithOffset (likely)
	// 169: eProc_RotatePersoAroundYwithOffset (likely)
	// 170: eProc_RotatePersoAroundZwithOffset (likely)
	// 171: eProc_SetFullPersoOrientation
	// 172: eProc_SetFullPersoOrientationWithOffset
	// 173: eProc_ZoomPerso (likely)
	// 174: eProc_ChangeOneCustomBit
	// 175: eProc_ChangeManyCustomBits
	// 176: eProc_ImposeSpeed
	// 177: eProc_ImposeSpeedX
	// 178: eProc_ImposeSpeedY
	// 179: eProc_ImposeSpeedZ
	// 180: eProc_ImposeSpeedXY
	// 181: eProc_ImposeSpeedXYZ
	// 182: eProc_ImposeAbsoluteSpeed
	// 183: eProc_ImposeAbsoluteSpeedX
	// 184: eProc_ImposeAbsoluteSpeedY
	// 185: eProc_ImposeAbsoluteSpeedZ
	// 186: eProc_ImposeAbsoluteSpeedXY
	// 187: eProc_ImposeAbsoluteSpeedXYZ
	// 188: eProc_ProposeSpeed
	// 189: eProc_ProposeSpeedX
	// 190: eProc_ProposeSpeedY
	// 191: eProc_ProposeSpeedZ
	// 192: eProc_ProposeSpeedXY
	// 193: eProc_ProposeSpeedXYZ
	// 194: eProc_ProposeAbsoluteSpeed
	// 195: eProc_ProposeAbsoluteSpeedX
	// 196: eProc_ProposeAbsoluteSpeedY
	// 197: eProc_ProposeAbsoluteSpeedZ
	// 198: eProc_ProposeAbsoluteSpeedXY
	// 199: eProc_ProposeAbsoluteSpeedXYZ
	// 200: eProc_FixePositionPerso
	// 201: eProc_AddSpeed
	// 202: eProc_AddSpeedX
	// 203: eProc_AddSpeedY
	// 204: eProc_AddSpeedZ
	// 205: eProc_AddSpeedXY
	// 206: eProc_AddSpeedXYZ
	// 207: eProc_AddAbsoluteSpeed
	// 208: eProc_AddAbsoluteSpeedX
	// 209: eProc_AddAbsoluteSpeedY
	// 210: eProc_AddAbsoluteSpeedZ
	// 211: eProc_AddAbsoluteSpeedXY
	// 212: eProc_AddAbsoluteSpeedXYZ
	// 213: eProc_PrepareMorph
	// 214: eProc_StopMorph
	// 215: eProc_Morphing
	// 216: eProc_ReleaseAllModulesControl
	// 217: eProc_ChangeModuleSighting (likely)
	// 218: eProc_SetModuleAbsolutePosition (likely)
	// 219: eProc_RelativeMoveModule (likely)
	// 220: eProc_ChangeModuleSightingWithOffset (likely)
	// 221: eProc_RotateModuleAroundX (likely)
	// 222: eProc_RotateModuleAroundY (likely)
	// 223: eProc_RotateModuleAroundZ (likely)
	// 224: eProc_RotateModuleAroundVector (likely)
	// 225: eProc_RotateModuleAroundVectorWithOffset (likely)
	// 226: eProc_RotateModuleAroundXwithOffset (likely)
	// 227: eProc_RotateModuleAroundYwithOffset (likely)
	// 228: eProc_RotateModuleAroundZwithOffset (likely)
	// 229: eProc_SetFullModuleOrientation
	// 230: eProc_SetFullModuleOrientationWithOffset
	// 231: eProc_ZoomModule (likely)
	// 232: eProc_SetColliderType
	// 233: eProc_SetColliderActor
	// 234: eProc_SetColliderReal
	// 235: eProc_ResetLastCollisionActor
	// 236: eProc_ClearCollisionReport
	// 239: eProc_StringAddChar
	// 240: eProc_StringReplaceChar
	// 241: eProc_StringRemoveChar
	// 242: eProc_ChangeLanguage (likely)
	// 244: eProc_SetMechanicAnimation
	// 245: eProc_SetMechanicCollide
	// 246: eProc_SetMechanicGravity
	// 247: eProc_SetMechanicTilt
	// 248: eProc_SetMechanicGi
	// 249: eProc_SetMechanicClimb
	// 250: eProc_SetMechanicOnGround
	// 251: eProc_SetMechanicSpider
	// 252: eProc_SetMechanicShoot
	// 253: eProc_SetMechanicSwim
	// 254: eProc_SetMechanicNeverFall
	// 255: eProc_SetMechanicNewMechanic
	// 256: eProc_SetMechanicCollisionControl
	// 257: eProc_SetMechanicKeepSpeedZ
	// 258: eProc_SetMechanicSpeedLimit
	// 259: eProc_SetMechanicInertia
	// 260: eProc_SetMechanicStream
	// 261: eProc_SetMechanicStickOnPlatform
	// 262: eProc_SetMechanicScale
	// 263: eProc_SetMechanicGravityFactor
	// 264: eProc_SetMechanicSlide
	// 265: eProc_SetMechanicRebound
	// 266: eProc_SetMechanicSlopeLimit
	// 267: eProc_SetMechanicInertiaX
	// 268: eProc_SetMechanicInertiaY
	// 269: eProc_SetMechanicInertiaZ
	// 270: eProc_SetMechanicInertiaXYZ
	// 271: eProc_SetMechanicTiltIntensity
	// 272: eProc_SetMechanicTiltInertia
	// 273: eProc_SetMechanicTiltOrigin
	// 274: eProc_SetMechanicSpeedMax
	// 275: eProc_SetMechanicStreamPriority
	// 276: eProc_SetMechanicStreamSpeed
	// 277: eProc_SetMechanicStreamFactor
	// 278: eProc_AddMechanicStreamSpeed
	// 280: eProc_MoveLimit
	// 281: eProc_MoveLimitX
	// 282: eProc_MoveLimitY
	// 283: eProc_MoveLimitZ
	// 284: eProc_MoveLimitXYZ
	// 285: eProc_StopMoveLimitX
	// 286: eProc_StopMoveLimitY
	// 287: eProc_StopMoveLimitZ
	// 288: eProc_StopMoveLimitXYZ
	// 289: eProc_SetPlatformLink
	// 290: eProc_FreePlatformLink
	// 291: eProc_MecSetScale
	// 292: eProc_MecSetSlideFactorXYZ
	// 293: eProc_MecSetSlideFactorX
	// 294: eProc_MecSetSlideFactorY
	// 295: eProc_MecSetSlideFactorZ
	// 296: eProc_MecSetClimbSpeedLimit
	// 297: eProc_MecSetHangingLimit
	// 298: eProc_MecSetHangingOff
	// 299: eProc_MecSetBaseCoeff
	// 300: eProc_MecSetWalkCoeff
	// 301: eProc_HierSetFather
	// 302: eProc_HierFreeFather
	// 303: eProc_HierListOfSon
	// 304: eProc_HierSetPlatformType
	// 305: eProc_HierControlLink
	// 306: eProc_HierFreezeEngine
	// 307: eProc_FixePositionZDM
	// 308: eProc_FixePositionZDD
	// 309: eProc_FixePositionZDE
	// 310: eProc_ChangeLightIntensity
	// 311: eProc_SPO_ChangeFlag
	// 312: eProc_ActChangeSpoFlag
	// 313: eProc_ChangeScreenSize
	// 314: eProc_ChangeScreenClip
	// 315: eProc_ChangeScreenPos
	// 316: eProc_ChangeScreenPosPercent
	// 317: eProc_ChangeScreenRatio
	// 318: eProc_DisplayShadow
	// 319: eProc_ChangeShadowHeight
	// 320: eProc_ChangeShadowVector
	// 321: eProc_ForceActivationZDD
	// 322: eProc_ForceActivationZDM
	// 323: eProc_ForceActivationZDE
	// 324: eProc_ForceActivationZDR
	// 325: eProc_ForceDesactivationZDD
	// 326: eProc_ForceDesactivationZDM
	// 327: eProc_ForceDesactivationZDE
	// 328: eProc_ForceDesactivationZDR
	// 329: eProc_LibereActivationZDD
	// 330: eProc_LibereActivationZDM
	// 331: eProc_LibereActivationZDE
	// 332: eProc_LibereActivationZDR
	// 333: eProc_ActiveZDR
	// 334: eProc_SetNoCollisionWithMap
	// 335: eProc_SetNoCollisionWithProjectile (likely)
	// 336: eProc_SetNoCollisionWithSecondCharact (likely)
	// 337: eProc_SetNoCollisionWithMainCharact (likely)
	// 338: eProc_SetNoCollisionWithOtherSectors (likely)
	// 339: eProc_SetNoCollisionZdeWithProjectile
	// 340: eProc_SetCollComputeFrequency
	// 341: eProc_SetBrainComputeFrequency
	// 346: eProc_ReadAnalogJoystick (likely)
	// 347: eProc_SetAnalogJoystickAxes
	// 349: eProc_GetPadCalibration
	// 350: eProc_SetPadCalibration
	// 351: eProc_SetBooleanInArray
	// 352: eProc_SetDefaultFormatCharacter
	// 369: eProc_ShellExecute (likely)
	// 370: eProc_FixePointsDeMagie
	// 371: eProc_FixePointsDeMagieMax
	// 372: eProc_InitPointsDeMagie
	// 373: eProc_InitPointsDeMagieMax
	// 374: eProc_AjoutePointsDeMagie
	// 375: eProc_AjoutePointsDeMagieMax
	// 376: eProc_EnlevePointsDeMagie
	// 377: eProc_EnlevePointsDeMagieMax
	// 378: eProc_FixePointsDair
	// 379: eProc_FixePointsDairMax
	// 380: eProc_InitPointsDair
	// 381: eProc_InitPointsDairMax
	// 382: eProc_AjoutePointsDair
	// 383: eProc_AjoutePointsDairMax
	// 384: eProc_EnlevePointsDair
	// 385: eProc_EnlevePointsDairMax
	// 387: eProc_FixeLumierePersoLocal
	// 395: eProc_ChangeTypeOfWP
	// 396: eProc_SetCapabilities
	// 397: eProc_AddCapabilities
	// 398: eProc_SubCapabilities
	// 399: eProc_ChangeCapabilities
	// 400: eProc_ReinitGraph
	// 401: eProc_FixeVitesseTexture
	// 402: eProc_ScrollingOnOff
	// 403: eProc_FixeDecalageTexture
	// 404: eProc_ScrollingPause
	// 405: eProc_ChangeCurrFrame
	// 406: eProc_ChangeRandomFrame
	// 407: eProc_FreezeAnim
	// 408: eProc_UnFreezeAnim
	// 409: eProc_SetSuperimposed
	// 410: eProc_MJ_SetSuperimposed
	// 411: eProc_ReleaseSuperimposed
	// 415: eProc_TurnToPositionAngle
	// 416: eProc_TurnToPositionSpeed
	// 418: eProc_ActiveJoystickAnal
	// 419: eProc_UnActiveJoystickAnal
	// 420: eProc_SetZDMSizeSphere
	// 421: eProc_SetZDDSizeCone (likely)
	// 433: eProc_ChangePersoSighting
	// 435: eProc_InitKeyBoardDirections
	// 436: eProc_PadSetCenterposition
	// 437: eProc_PadSetMaximalValues
	// 441: eProc_SaveSinusContext
	// 442: eProc_RestoreSinusContext
	// 444: eProc_Cam_UpdatePosition
	// 445: eProc_Cam_ChangeShiftTarget
	// 446: eProc_Cam_ChangeShiftPos
	// 447: eProc_Cam_ChangeDistMin
	// 448: eProc_Cam_ChangeDistMax
	// 449: eProc_Cam_ChangeBoundDistMin
	// 450: eProc_Cam_ChangeBoundDistMax
	// 451: eProc_Cam_ChangeAngleAlpha
	// 452: eProc_Cam_ChangeAngleShiftAlpha
	// 453: eProc_Cam_ChangeAngleTheta
	// 454: eProc_Cam_ChangeAngleShiftTheta
	// 455: eProc_Cam_ChangeLinearSpeed
	// 456: eProc_Cam_ChangeLinearIncreaseSpeed
	// 457: eProc_Cam_ChangeLinearDecreaseSpeed
	// 458: eProc_Cam_ChangeAngularSpeed
	// 459: eProc_Cam_ChangeAngularIncreaseSpeed
	// 460: eProc_Cam_ChangeAngularDecreaseSpeed
	// 461: eProc_Cam_ChangeTargetSpeed
	// 462: eProc_Cam_ChangeTargetIncreaseSpeed
	// 463: eProc_Cam_ChangeTargetDecreaseSpeed
	// 464: eProc_Cam_ChangeFocal
	// 465: eProc_Cam_ChangeZMin
	// 466: eProc_Cam_ChangeZMax
	// 467: eProc_Cam_ChangeTgtPerso
	// 468: eProc_Cam_ChangeSecondTgtPerso
	// 469: eProc_Cam_ChangeChannel
	// 470: eProc_Cam_Activate
	// 471: eProc_Cam_AssociateViewport
	// 472: eProc_Cam_ResetIAFlags
	// 473: eProc_Cam_SetFlagNoDynamicTarget
	// 474: eProc_Cam_SetFlagNoAverageMoveTgtPerso
	// 475: eProc_Cam_SetFlagNoParseCutAngle
	// 476: eProc_Cam_SetFlagNoVisibility
	// 477: eProc_Cam_SetFlagNoVisibilityWithDynHie
	// 478: eProc_Cam_SetFlagNoDynChangeTheta
	// 479: eProc_Cam_SetFlagNoShiftUntilPosReached
	// 480: eProc_Cam_SetFlagNoDynSpeed
	// 481: eProc_Cam_ResetDNMFlags
	// 482: eProc_Cam_SetFlagNoLinearParsing
	// 483: eProc_Cam_SetFlagNoLinearInertia
	// 484: eProc_Cam_SetFlagNoAngularParsing
	// 485: eProc_Cam_SetFlagNoAngularInertia
	// 486: eProc_Cam_SetFlagNoTargetParsing
	// 487: eProc_Cam_SetFlagNoTargetInertia
	// 488: eProc_Cam_SetFlagFixedOrientation
	// 489: eProc_Cam_SetFlagNoObstacle
	// 490: eProc_Cam_SetFlagNoCollisionWhenNotMoving
	// 491: eProc_Cam_ChangeConstants
	// 492: eProc_Cam_SaveConstants
	// 493: eProc_Cam_RestoreConstants
	// 495: eProc_Cam_ForceTarget
	// 496: eProc_Cam_ForcePosition
	// 497: eProc_Cam_ForceRefAxis
	// 500: eProc_Cam_ForceNormalState
	// 501: eProc_Cam_ForceMovingOnRail
	//
	// Function
	// 0: eFunc_GetPersoAbsolutePosition
	// 1: eFunc_GetMyAbsolutePosition
	// 2: eFunc_GetAngleAroundZToPerso
	// 3: eFunc_DistanceToPerso
	// 4: eFunc_DistanceXToPerso
	// 5: eFunc_DistanceYToPerso
	// 6: eFunc_DistanceZToPerso
	// 7: eFunc_DistanceXYToPerso
	// 8: eFunc_DistanceXZToPerso
	// 9: eFunc_DistanceYZToPerso
	// 10: eFunc_DistanceToPersoCenter
	// 11: eFunc_DistanceXToPersoCenter
	// 12: eFunc_DistanceYToPersoCenter
	// 13: eFunc_DistanceZToPersoCenter
	// 14: eFunc_DistanceXYToPersoCenter
	// 15: eFunc_DistanceXZToPersoCenter
	// 16: eFunc_DistanceYZToPersoCenter
	// 17: eFunc_DistanceToWP
	// 18: eFunc_GetWPAbsolutePosition
	// 19: eFunc_Int
	// 20: eFunc_RandomInt
	// 21: eFunc_Real (likely)
	// 22: eFunc_Sinus (likely)
	// 23: eFunc_Cosinus (likely)
	// 24: eFunc_Square (likely)
	// 25: eFunc_SquareRoot (likely)
	// 26: eFunc_RandomReal (likely)
	// 27: eFunc_MinimumReal (likely)
	// 28: eFunc_MaximumReal (likely)
	// 29: eFunc_DegreeToRadian (likely)
	// 30: eFunc_RadianToDegree (likely)
	// 31: eFunc_AbsoluteValue
	// 32: eFunc_LimitRealInRange (likely)
	// 33: eFunc_Sign (likely)
	// 34: eFunc_Cube (likely)
	// 35: eFunc_Modulo (likely)
	// 36: eFunc_TernInf
	// 37: eFunc_TernSup
	// 38: eFunc_TernEq
	// 39: eFunc_TernInfEq
	// 40: eFunc_TernSupEq
	// 41: eFunc_TernOp
	// 42: eFunc_TemporalRealCombination
	// 43: eFunc_GetHitPoints
	// 44: eFunc_AddAndGetHitPoints
	// 45: eFunc_SubAndGetHitPoints
	// 46: eFunc_GetHitPointsMax
	// 47: eFunc_AddAndGetHitPointsMax
	// 48: eFunc_SubAndGetHitPointsMax
	// 49: eFunc_ListSize
	// 50: eFunc_GivePersoInList
	// 51: eFunc_AbsoluteVector (likely)
	// 52: eFunc_RelativeVector (likely)
	// 53: eFunc_VecteurLocalToGlobal
	// 54: eFunc_VecteurGlobalToLocal
	// 55: eFunc_GetMagnetStrength (likely)
	// 56: eFunc_GetMagnetFar (likely)
	// 57: eFunc_GetMagnetNear (likely)
	// 58: eFunc_GetMagnetDuration (likely)
	// 59: eFunc_SPO_GetDrawFlag
	// 60: eFunc_GetTime
	// 61: eFunc_GetElapsedTime
	// 62: eFunc_GetDeltaT
	// 63: eFunc_GetFrameLength
	// 64: eFunc_InputAnalogicValue (likely)
	// 66: eFunc_GenerateObject
	// 67: eFunc_CountGeneratedObjects
	// 69: eFunc_GetSubMapId
	// 70: eFunc_AddColor
	// 71: eFunc_AddRed
	// 72: eFunc_AddGreen
	// 73: eFunc_AddBlue
	// 74: eFunc_AddAlpha
	// 75: eFunc_ColorRedGreenBlueAlpha
	// 76: eFunc_ColorRedGreenBlue
	// 77: eFunc_ColorRed
	// 78: eFunc_ColorGreen
	// 79: eFunc_ColorBlue
	// 80: eFunc_ColorAlpha
	// 81: eFunc_GetVMTColor
	// 82: eFunc_GetVMTSpecularCoef
	// 83: eFunc_GetVMTSpecularExponent
	// 84: eFunc_GetVMTDiffuseCoef
	// 85: eFunc_GetVMTAmbientCoef
	// 86: eFunc_GetVMTTextureScrollingCoefU
	// 87: eFunc_GetVMTTextureScrollingCoefV
	// 88: eFunc_GetVMTFrame
	// 89: eFunc_GetVMTNumberOfFrames
	// 96: eFunc_LitPointsDeMagie
	// 97: eFunc_LitPointsDeMagieMax
	// 98: eFunc_AjouteEtLitPointsDeMagie
	// 99: eFunc_AjouteEtLitPointsDeMagieMax
	// 100: eFunc_EnleveEtLitPointsDeMagie
	// 101: eFunc_EnleveEtLitPointsDeMagieMax
	// 102: eFunc_LitPointsDair
	// 103: eFunc_LitPointsDairMax
	// 104: eFunc_AjouteEtLitPointsDair
	// 105: eFunc_AjouteEtLitPointsDairMax
	// 106: eFunc_EnleveEtLitPointsDair
	// 107: eFunc_EnleveEtLitPointsDairMax
	// 114: eFunc_ReseauWPLePlusProche (likely)
	// 116: eFunc_ReseauWPLePlusDansLAxe (likely)
	// 117: eFunc_ReseauWPLePlusDansLAxe2 (likely)
	// 118: eFunc_NetworkNextWPWithCapa (likely)
	// 119: eFunc_NetworkAffectTypeOfConnectedWP
	// 120: eFunc_NetworkAffectTypeOfConnectedWPWithCapa
	// 121: eFunc_ReseauCheminLePlusCourt
	// 122: eFunc_NetworkBuildOrderedPath
	// 123: eFunc_NetworkBuildOrderedPathCircular
	// 126: eFunc_ReseauLitIndexCourant
	// 127: eFunc_ReseauForceIndexCourant
	// 128: eFunc_ReseauLitPremierIndex
	// 129: eFunc_ReseauLitDernierIndex
	// 130: eFunc_ReseauIncrementIndex
	// 131: eFunc_ReseauDecrementIndex
	// 132: eFunc_ReseauLitWPAIndex
	// 133: eFunc_ReseauLitCapaciteLiaisonAIndex
	// 134: eFunc_ReseauChangeCapaciteLiaisonAIndex
	// 135: eFunc_ReseauLitPoidsLiaisonAIndex
	// 136: eFunc_ReseauChangePoidsLiaisonAIndex
	// 137: eFunc_NetworkGetIndexOfWPInMSWay
	// 138: eFunc_NetworkForceWPToCurrent
	// 146: eFunc_GetScrollSpeed
	// 147: eFunc_MTGetScrollSpeed
	// 148: eFunc_GetNbFrame
	// 149: eFunc_DotProduct
	// 150: eFunc_CrossProduct
	// 151: eFunc_Normalize
	// 154: eFunc_GetCenterZDEType
	// 155: eFunc_GetCenterZDMType
	// 156: eFunc_GetCenterZDRType
	// 157: eFunc_GetCenterZDDType
	// 162: eFunc_GetPersoZoomFactor
	// 163: eFunc_GetPersoSighting
	// 164: eFunc_GetPersoHorizon
	// 165: eFunc_GetPersoBanking
	// 166: eFunc_LitPositionZDM
	// 167: eFunc_LitPositionZDE
	// 168: eFunc_LitPositionZDD
	// 169: eFunc_LitCentreZDM
	// 170: eFunc_LitCentreZDE
	// 171: eFunc_LitCentreZDD
	// 172: eFunc_LitAxeZDM (likely)
	// 173: eFunc_LitAxeZDE (likely)
	// 174: eFunc_LitAxeZDD (likely)
	// 175: eFunc_LitDimensionZDM
	// 176: eFunc_LitDimensionZDE
	// 177: eFunc_LitDimensionZDD
	// 178: eFunc_VecteurPointAxe (likely)
	// 179: eFunc_VecteurPointSegment (likely)
	// 180: eFunc_VectorContribution (likely)
	// 181: eFunc_VectorCombination (likely)
	// 182: eFunc_TemporalVectorCombination (likely)
	// 183: eFunc_ScaledVector (likely)
	// 184: eFunc_GetVectorNorm (likely)
	// 185: eFunc_RotateVector (likely)
	// 186: eFunc_VectorAngle (likely)
	// 187: eFunc_VectorCos (likely)
	// 188: eFunc_VectorSin (likely)
	// 189: eFunc_GetNormalCollideVector (likely)
	// 190: eFunc_GetNormalCollideVector2 (likely)
	// 191: eFunc_GetCollidePoint (likely)
	// 192: eFunc_GetCollidePoint2 (likely)
	// 193: eFunc_GetHandsCollidePoint (likely)
	// 194: eFunc_GetCollideRate (likely)
	// 195: eFunc_GetCollideRate2 (likely)
	// 196: eFunc_GetCollideMaterialType (likely)
	// 197: eFunc_GetCollideMaterialType2 (likely)
	// 198: eFunc_GetCollisionPoint
	// 199: eFunc_GetCollisionVector
	// 200: eFunc_GetCollisionPerso
	// 201: eFunc_GetCollisionPointMaterial
	// 204: eFunc_GetCurrentCollidedGMT
	// 205: eFunc_GetColliderType
	// 206: eFunc_GetColliderVector
	// 207: eFunc_GetColliderReal
	// 208: eFunc_GetLastCollisionActor
	// 209: eFunc_ComputeRebondVector
	// 210: eFunc_GetModuleAbsolutePosition
	// 211: eFunc_GetModuleRelativePosition
	// 212: eFunc_GetModuleZoomFactor
	// 213: eFunc_GetModuleSighting
	// 214: eFunc_CastIntegerToChannel
	// 221: eFunc_GetMechanicGravityFactor
	// 222: eFunc_GetMechanicSlide
	// 223: eFunc_GetMechanicRebound
	// 224: eFunc_GetMechanicSlopeLimit
	// 225: eFunc_GetMechanicInertiaX
	// 226: eFunc_GetMechanicInertiaY
	// 227: eFunc_GetMechanicInertiaZ
	// 228: eFunc_GetMechanicTiltIntensity
	// 229: eFunc_GetMechanicTiltInertia
	// 230: eFunc_GetMechanicTiltOrigin
	// 231: eFunc_GetMechanicMaxSpeed
	// 232: eFunc_GetMechanicStreamPriority
	// 233: eFunc_GetMechanicStreamSpeed
	// 234: eFunc_GetMechanicStreamFactor
	// 235: eFunc_GetSlideFactorX
	// 236: eFunc_GetSlideFactorY
	// 237: eFunc_GetSlideFactorZ
	// 238: eFunc_JumpImpulsion
	// 239: eFunc_GetSpeedAnim
	// 240: eFunc_HierGetFather
	// 241: eFunc_GetActivationZDD
	// 242: eFunc_GetActivationZDM
	// 243: eFunc_GetActivationZDE
	// 244: eFunc_GetActivationZDR
	// 245: eFunc_GetCollisionFrequency
	// 246: eFunc_GetBrainFrequency
	// 247: eFunc_GetLightFrequency
	// 248: eFunc_GetBooleanInArray
	// 249: eFunc_GetNumberOfBooleanInArray
	// 252: eFunc_GetCurrentLanguageId
	// 253: eFunc_GetNbLanguages
	// 254: eFunc_GetLanguageText
	// 255: eFunc_TextToInt
	// 275: eFunc_Xor
	// 276: eFunc_And
	// 277: eFunc_Or
	// 278: eFunc_Not
	// 279: eFunc_DivUnsigned
	// 280: eFunc_MulUnsigned
	// 281: eFunc_AddUnsigned
	// 282: eFunc_SubUnsigned
	// 284: eFct_Cam_GetShiftTarget
	// 285: eFct_Cam_GetShiftPos
	// 286: eFct_Cam_GetDistMin
	// 287: eFct_Cam_GetDistMax
	// 288: eFct_Cam_GetBoundDistMin
	// 289: eFct_Cam_GetBoundDistMax
	// 290: eFct_Cam_GetAngleAlpha
	// 291: eFct_Cam_GetAngleShiftAlpha
	// 292: eFct_Cam_GetAngleTheta
	// 293: eFct_Cam_GetAngleShiftTheta
	// 294: eFct_Cam_GetLinearSpeed
	// 295: eFct_Cam_GetLinearIncreaseSpeed
	// 296: eFct_Cam_GetLinearDecreaseSpeed
	// 297: eFct_Cam_GetAngularSpeed
	// 298: eFct_Cam_GetAngularIncreaseSpeed
	// 299: eFct_Cam_GetAngularDecreaseSpeed
	// 300: eFct_Cam_GetTargetSpeed
	// 301: eFct_Cam_GetTargetIncreaseSpeed
	// 302: eFct_Cam_GetTargetDecreaseSpeed
	// 303: eFct_Cam_GetFocal
	// 304: eFct_Cam_GetZMin
	// 305: eFct_Cam_GetZMax
	// 306: eFct_Cam_GetTargetedSuperObject
	// 307: eFct_Cam_GetTypeOfViewport
	// 308: eFct_Cam_GetCameraOfViewport
	// 309: eFct_Cam_GetMainCamera
	// 310: eFct_Cam_ComputeTargetWithTgtPerso
	// 311: eFct_Cam_GetCurrentTargetPosition
	// 312: eFct_Cam_GetSectorCameraType
	// 313: eFct_Cam_GetBestPos
	//
	// Condition
	// 0: eCond_Et
	// 1: eCond_Ou
	// 2: eCond_Not
	// 3: eCond_XOr
	// 4: eCond_Equal
	// 5: eCond_Different
	// 6: eCond_Lesser
	// 7: eCond_Greater
	// 8: eCond_LesserOrEqual
	// 9: eCond_GreaterOrEqual
	// 10: eCond_CollidePersoZDDNoWithPerso
	// 11: eCond_CollideModuleZDDNoWithPerso
	// 12: eCond_CollidePersoAllZDDWithPerso
	// 13: eCond_CollidePersoZDDWithAnyPerso
	// 14: eCond_CollideModuleZDDWithAnyPerso
	// 15: eCond_CollidePersoZDENoWithPersoZDENo
	// 16: eCond_CollideModuleZDENoWithPersoZDENo
	// 17: eCond_CollidePersoZDENoWithModuleZDENo
	// 18: eCond_CollideModuleZDENoWithModuleZDENo
	// 19: eCond_CollidePersoZDENoWithPersoTypeZDE
	// 20: eCond_CollideModuleZDENoWithPersoTypeZDE
	// 21: eCond_CollidePersoTypeZDEWithPersoTypeZDE
	// 22: eCond_CollidePersoAllZDEWithPersoAllZDE
	// 23: eCond_CollidePersoTypeZDEWithPersoAllZDE
	// 24: eCond_CollidePersoAllZDEWithPersoTypeZDE
	// 25: eCond_CollidePersoZDENoWithTypeZDE
	// 26: eCond_CollideModuleZDENoWithTypeZDE
	// 27: eCond_CollideWithGround
	// 28: eCond_CollideWithWall
	// 29: eCond_CollideWithNothing
	// 30: eCond_CollideWithCeiling
	// 31: eCond_CollideWithPerso
	// 32: eCond_CollideWithWater
	// 33: eCond_CollideWithThisPerso
	// 34: eCond_ZDMCollideWithGround
	// 35: eCond_ZDMCollideWithWall
	// 36: eCond_ZDMCollideWithNothing
	// 37: eCond_ZDMCollideWithCeiling
	// 38: eCond_IsPersoInList
	// 39: eCond_IsModelInList
	// 40: eCond_IsFamilyInList
	// 41: eCond_ListEmptyTest
	// 42: eCond_UserEvent_IsSet
	// 43: eCond_UserEvent_IsSet2
	// 44: eCond_PressedBut
	// 45: eCond_JustPressedBut
	// 46: eCond_ReleasedBut
	// 47: eCond_JustReleasedBut
	// 48: eCond_IsTimeElapsed
	// 49: eCond_IsValidObject
	// 50: eCond_IsValidWayPoint (likely)
	// 51: eCond_IsValidGMT (likely)
	// 52: eCond_IsValidVMT (likely)
	// 53: eCond_IsValidText (likely; Rayman 3 index 55)
	// 54: eCond_SeePerso
	// 55: eCond_IsActivable
	// 56: eCond_IsAlreadyHandled
	// 58: eCond_IsPersoLightOn
	// 59: eCond_IsPersoLightPulseOn
	// 60: eCond_IsPersoLightGyroPhareOn
	// 61: eCond_IsZDMCollideWithObstacle
	// 62: eCond_IsZDMCollideWithWall
	// 63: eCond_IsZDMCollideWithGround
	// 64: eCond_IsZDMCollideWithCeiling
	// 65: eCond_CmtIdentifierContainsMask
	// 66: eCond_HitByCollider
	// 67: eCond_IsTypeOfGMTCollide
	// 68: eCond_IsInComport
	// 69: eCond_IsInReflexComport
	// 70: eCond_IsInAction
	// 71: eCond_ChangeActionEnable
	// 72: eCond_EngineReinitRequested (likely)
	// 73: eCond_IsThereMechEvent (likely)
	// 74: eCond_CollisionWP
	// 75: eCond_IsCustomBitSet
	// 76: eCond_IsPersoActive
	// 77: eCond_CheckActionEnd
	// 78: eCond_IsCurrentStateCustomBitSet
	// 79: eCond_IsGiBlock
	// 80: eCond_IsMechanicBlock
	// 81: eCond_IsMechanicAnimation
	// 82: eCond_IsMechanicCollide
	// 83: eCond_IsMechanicGravity
	// 84: eCond_IsMechanicTilt
	// 85: eCond_IsMechanicGi
	// 86: eCond_IsMechanicClimb
	// 87: eCond_IsMechanicOnGround
	// 88: eCond_IsMechanicSpider
	// 89: eCond_IsMechanicShoot
	// 90: eCond_IsMechanicSwim
	// 91: eCond_IsMechanicNeverFall
	// 92: eCond_IsMechanicCollisionControl
	// 93: eCond_IsMechanicKeepSpeedZ
	// 94: eCond_IsMechanicSpeedLimit
	// 95: eCond_IsMechanicInertia
	// 96: eCond_IsMechanicStream
	// 97: eCond_IsMechanicStickOnPlatform
	// 98: eCond_IsMechanicPatformCrash
	// 99: eCond_IsMechanicScale
	// 100: eCond_IsMechanicExec
	// 101: eCond_CanFall
	// 102: eCond_IsMechanicCrash
	// 103: eCond_IsNullVector
	// 104: eCond_HierIsSonOfActor
	// 106: eCond_CheckAnimEnd
	// 107: eCond_HasTheCapability
	// 108: eCond_HasOneOfTheCapabilities
	// 109: eCond_HasTheCapabilityNumber
	// 110: eCond_PersoHasTheCapability
	// 111: eCond_PersoHasOneOfTheCapabilities
	// 112: eCond_PersoHasTheCapabilityNumber
	// 114: eCond_NEstPasEnCollisionAvecMap
	// 115: eCond_NEstPasEnCollisionAvecProjectile
	// 116: eCond_NEstPasEnCollisionAvecSecondCharact
	// 117: eCond_NEstPasEnCollisionAvecMainCharact
	// 118: eCond_NEstPasEnCollisionAvecAutresSecteurs
	// 119: eCond_IsInFamily
	// 120: eCond_IsInModel
	// 128: eCond_Cam_IsActive
	// 129: eCond_Cam_IsViewportOwner
	// 130: eCond_Cam_IsFlagNoDynamicTarget
	// 131: eCond_Cam_IsFlagNoAverageMoveTgtPerso
	// 132: eCond_Cam_IsFlagNoParseCutAngle
	// 133: eCond_Cam_IsFlagNoVisibility
	// 134: eCond_Cam_IsFlagNoVisibilityWithDynHie
	// 135: eCond_Cam_IsFlagNoDynChangeTheta
	// 136: eCond_Cam_IsFlagNoShiftUntilPosReached
	// 137: eCond_Cam_IsFlagNoDynSpeed
	// 138: eCond_Cam_IsFlagNoLinearParsing
	// 139: eCond_Cam_IsFlagNoLinearInertia
	// 140: eCond_Cam_IsFlagNoAngularParsing
	// 141: eCond_Cam_IsFlagNoAngularInertia
	// 142: eCond_Cam_IsFlagNoTargetParsing
	// 143: eCond_Cam_IsFlagNoTargetInertia
	// 144: eCond_Cam_IsFlagNoObstacle
	// 145: eCond_Cam_IsFlagFixedOrientation
	// 146: eCond_Cam_IsFlagForcedPosition
	// 147: eCond_Cam_IsFlagForcedTarget
	// 148: eCond_Cam_IsFlagForcedAxis
	//
	// Operator
	// 0: eOperator_ScalarPlusScalar
	// 1: eOperator_ScalarMinusScalar
	// 2: eOperator_ScalarMulScalar
	// 3: eOperator_ScalarDivScalar
	// 4: eOperator_ScalarUnaryMinus
	// 5: eOperator_PlusAffect
	// 6: eOperator_MinusAffect
	// 7: eOperator_MulAffect
	// 8: eOperator_DivAffect
	// 9: eOperator_PlusPlusAffect
	// 10: eOperator_MinusMinusAffect
	// 11: eOperator_Affect
	// 12: eOperator_Dot
	// 13: eOperator_GetVectorX
	// 14: eOperator_GetVectorY
	// 15: eOperator_GetVectorZ
	// 16: eOperator_VectorPlusVector
	// 17: eOperator_VectorMinusVector
	// 18: eOperator_VectorMulScalar
	// 19: eOperator_VectorDivScalar
	// 20: eOperator_VectorUnaryMinus
	// 21: eOperator_SetVectorX (likely)
	// 22: eOperator_SetVectorY (likely)
	// 23: eOperator_SetVectorZ (likely)
	// 24: eOperator_Ultra
	// 25: eOperator_ModelCast
	// 26: eOperator_Array
	// 27: eOperator_AffectArray
	//
	// Meta-action
	// 0: eMetaAction_FrozenWait
	// 1: eMetaAction_ExecuteAction
	// 2: eMetaAction_WaitEndOfAction
	// 3: eMetaAction_WaitEndOfAnim
	// 4: eMetaAction_CamCineMoveAToBTgtC (likely)
	// 5: eMetaAction_CamCineMoveAToBTgtAC
	// 6: eMetaAction_CamCinePosATgtB (likely)
	// 7: eMetaAction_CamCinePosAMoveTgtBToC (likely)
	// 8: eMetaAction_CamCinePosATgtBTurnPosH (likely)
	// 9: eMetaAction_CamCinePosATgtBTurnTgtH (likely)
	// 10: eMetaAction_CamCinePosATgtBTurnPosV (likely)
	// 11: eMetaAction_CamCinePosATgtBTurnTgtV (likely)
	//
	// Keyword
	// 0: eKeyWord_If
	// 1: eKeyWord_IfNot
	// 2: eKeyWord_If2
	// 3: eKeyWord_If4
	// 4: eKeyWord_If8
	// 5: eKeyWord_If16
	// 6: eKeyWord_IfDebug
	// 7: eKeyWord_IfNotU64 (likely)
	// 8: eKeyWord_Then
	// 9: eKeyWord_Else
	// 10: eKeyWord_EngineGoto
	// 11: eKeyWord_Me
	// 12: eKeyWord_MainActor
	// 13: eKeyWord_Nobody
	// 14: eKeyWord_NoSuperObject
	// 15: eKeyWord_Nowhere
	// 16: eKeyWord_EmptyText
	// 19: eKeyWord_NoAction

}
