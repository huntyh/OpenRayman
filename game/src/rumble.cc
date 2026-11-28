#include <openrayman/game/rumble.h>
#include <openrayman/game/interpreter.h>
#include <algorithm>
#include <array>

namespace openrayman::game
{
	namespace
	{
		// Full-strength values. Tune the two motors, duration and precedence together here.
		struct preset { rumble_effect effect; int priority; };
		constexpr std::array presets{
			preset{{55000, 45000, 150}, 2}, // hit
			preset{{65535, 60000, 600}, 4}, // death
			preset{{18000, 10000, 120}, 1}, // landing
			preset{{40000, 32000, 300}, 3}, // cage
			preset{{60000, 52000, 1500}, 4}, // imbue: a long strong pulse, most of loomglo2.wav (2.3 s)
			preset{{62000, 56000, 260}, 3}, // impact: short and strong (BOING25 0.56 s, TOMBE3 0.43 s)
			preset{{14000, 6000, 70}, 0}, // slide: a light tap every slide_pulse_ticks; anything else wins
		};

		struct cue { std::string_view level; int node; std::uint32_t event; rumble_moment moment; };
		constexpr std::array cues{
			// Jail_20: Globox hands Rayman the silver Lum; loomglo2.wav plays as it enters him.
			cue{"Jail_20", 12, 0x014A0000, rumble_moment::imbue},
			// Jail_20's end: Globox knocks into Rayman on the ship's ledge (BOING25.wav).
			cue{"Jail_20", 9, 0x00E10000, rumble_moment::impact},
			// Learn_10's opening: Rayman crashes into the ground after the fall (TOMBE3.WAV).
			cue{"Learn_10", 38, 0x00650000, rumble_moment::impact},
		};

		bool same_name(std::string_view a, std::string_view b)
		{
			return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
				auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c; };
				return lower(x) == lower(y);
			});
		}
	}

	rumble_effect scaled_rumble(rumble_moment moment, int strength, float intensity)
	{
		auto effect = presets[static_cast<std::size_t>(moment)].effect;
		const float scale = float(std::clamp(strength, 0, 10)) / 10.0f * std::clamp(intensity, 0.0f, 1.0f);
		effect.low = static_cast<std::uint16_t>(effect.low * scale);
		effect.high = static_cast<std::uint16_t>(effect.high * scale);
		return effect;
	}

	std::optional<rumble_event> cutscene_rumble(std::string_view level, int node, std::uint32_t sound_event)
	{
		for(const auto& c : cues)
			if(c.node == node && c.event == sound_event && same_name(c.level, level))
				return rumble_event{c.moment};
		return std::nullopt;
	}

	int rumble_priority(rumble_moment moment)
	{
		return presets[static_cast<std::size_t>(moment)].priority;
	}

	float landing_intensity(float downward_speed)
	{
		return std::clamp((downward_speed - landing_threshold) / 12.0f, 0.0f, 1.0f);
	}

	rumble_sample sample_rumble(interpreter& vm, std::uint32_t rayman, std::uint32_t world)
	{
		auto& m = vm.memory();
		auto word = [&](std::uint32_t at) { return at && m.contains(at, 4) ? m.u32(at) : 0u; };
		// A field of a structure that may be missing: 0 when the structure is.
		auto field = [&](std::uint32_t base, std::uint32_t offset) { return base ? word(base + offset) : 0u; };
		const auto actor = vm.actor_of(rayman);
		// Functions 43..45 (0x47C940) read/heal/damage this standard-game HP byte.
		// Rayman's reaction behaviour also takes HP away with procedure 5 (0x494A30).
		// -1 when it can't be read, so a missing actor is neither a death nor a hit.
		const auto standard = field(actor, 4);
		const int health = standard && m.contains(standard + 0x21) ? m.u8(standard + 0x21) : -1;
		// Fix Rayman's reaction behaviour 14 can enter the death/return branches with HP
		// left. It sends most deaths (e.g. deadly water, var68=52) to behaviour 21,
		// cases 53/54 to behaviour 23, and case 56 straight to procedure 79 or 92.
		const auto mind = word(field(actor, 0xC));
		const auto list = word(word(mind));
		const auto behaviours = word(list);
		const auto normal = field(mind, 4);
		const auto current = field(normal, 8);
		const bool death_behaviour = behaviours && m.contains(list + 4) &&
			((m.u8(list + 4) > 21 && current == behaviours + 21 * 0xC) ||
			 (m.u8(list + 4) > 23 && current == behaviours + 23 * 0xC));
		const bool direct_return = vm.restart_requested && vm.get_variable(rayman, 68).as_int() == 56;
		// Learn_10 cage 53 and Learn_30 cage 13 increment both Fix world-controller
		// counts (var46 overall, var5 in the chapter) beside setting their story bit.
		// Using both distinguishes a new cage from initializing the chapter's HUD count.
		// The slide (Jail_20's chute, Ly_10): behaviour 38, the one that makes the slide dust
		// (particles.cc). Contact flag 0x1 (the dynamics report +4) keeps jumps off it quiet.
		const auto base = word(word(field(actor, 8)));
		const auto report = field(base, 0x150);
		const bool sliding = behaviours && m.contains(list + 4) && m.u8(list + 4) > 38 &&
			current == behaviours + 38 * 0xC && (field(report, 4) & 0x1);
		return {health, death_behaviour || direct_return, vm.get_variable(world, 46).as_int(), vm.get_variable(world, 5).as_int(), sliding};
	}

	std::optional<rumble_event> detect_rumble(rumble_sample before, rumble_sample after, float landing_speed)
	{
		if(!before.dying && before.health > 0 && (after.dying || after.health == 0))
			return rumble_event{rumble_moment::death};
		if(before.dying || after.dying)
			return std::nullopt;
		if(after.cages_freed_total > before.cages_freed_total &&
			after.cages_freed_chapter > before.cages_freed_chapter)
			return rumble_event{rumble_moment::cage};
		if(before.health >= 0 && after.health >= 0 && after.health < before.health)
			return rumble_event{rumble_moment::hit};
		if(const float intensity = landing_intensity(landing_speed); intensity > 0)
			return rumble_event{rumble_moment::landing, intensity};
		return std::nullopt;
	}
}
