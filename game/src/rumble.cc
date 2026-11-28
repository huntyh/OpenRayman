#include <openrayman/game/rumble.h>
#include <openrayman/game/interpreter.h>
#include <algorithm>
#include <array>
#include <cmath>

namespace openrayman::game
{
	namespace
	{
		// Full-strength values. Tune the two motors, duration and precedence together here. At the
		// default 50% a motor value near 7000 for 70 ms was too weak to feel (the user's slide,
		// 2026-11-28): keep the light moments around 12000+ after scaling, and 100 ms or longer.
		struct preset { rumble_effect effect; int priority; };
		constexpr std::array presets{
			preset{{55000, 45000, 150}, 2}, // hit
			preset{{65535, 60000, 600}, 4}, // death
			preset{{18000, 10000, 120}, 1}, // landing
			preset{{40000, 32000, 300}, 3}, // cage
			preset{{60000, 52000, 1500}, 4}, // imbue: a long strong pulse, most of loomglo2.wav (2.3 s)
			preset{{62000, 56000, 260}, 3}, // impact: short and strong (BOING25 0.56 s, TOMBE3 0.43 s)
			preset{{26000, 12000, 110}, 0}, // slide: a light tap every slide_pulse_ticks; anything else wins
			preset{{28000, 8000, 250}, 1}, // portal: a soft low swell (user, 2026-11-28: "something subtle")
			// swirl: a low hum while the silver Lum circles Rayman. loomsglo.wav loops from the swirl
			// to the absorb, 4.4 s in the user's recording (ticks 3438..3702); the absorb's imbue
			// takes over then, and a skip or a menu stops it sooner.
			preset{{24000, 6000, 4400}, 2},
			preset{{28000, 12000, 100}, 1}, // lum: a blip for a yellow Lum counted or a red Lum's health
		};

		struct cue { std::string_view level; int node; std::uint32_t event; rumble_moment moment; };
		constexpr std::array cues{
			// Jail_20: Globox hands Rayman the silver Lum; loomglo2.wav plays as it enters him.
			// Before that the Lums swirl around him (loomsglo.wav, looping until the absorb).
			cue{"Jail_20", 12, 0x014A0002, rumble_moment::swirl},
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

	std::optional<rumble_event> hall_rumble(std::string_view level, int node, int entered_behaviour)
	{
		if(node == 28 && (entered_behaviour == 4 || entered_behaviour == 5) && same_name(level, "Mapmonde"))
			return rumble_event{rumble_moment::portal};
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
		// The dynamics base block is [[actor + 8]] (docs/formats/dynamics.md); field() reads the first.
		const auto base = word(field(actor, 8));
		const auto report = field(base, 0x150);
		const bool sliding = behaviours && m.contains(list + 4) && m.u8(list + 4) > 38 &&
			current == behaviours + 38 * 0xC && (field(report, 4) & 0x1);
		// Procedure 173 (0x46AB20) scales the global transform (super object +0x24): type 4 with
		// the rotation x scale rows at +0x34. The level portals (Learn_10 nodes 72/77, Learn_30 node
		// 63, the same model in other levels) shrink Rayman to take him in and grow him back to let
		// him out.
		float scale = 1.0f;
		if(const auto t = word(rayman ? rayman + 0x24 : 0); t && m.contains(t + 0x34, 12) && m.u32(t) == 4)
		{
			const float x = m.f32(t + 0x34), y = m.f32(t + 0x38), z = m.f32(t + 0x3C);
			scale = std::sqrt(x * x + y * y + z * z);
		}
		// The HUD shows var44 - var43 of var44 Lums (docs/formats/saves.md, "The HUD's counters").
		const int lums_total = world ? vm.get_variable(world, 44).as_int() : -1;
		const int lums_collected = world ? lums_total - vm.get_variable(world, 43).as_int() : -1;
		return {health, death_behaviour || direct_return, vm.get_variable(world, 46).as_int(), vm.get_variable(world, 5).as_int(), sliding, scale,
			lums_collected, lums_total};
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
		// A Lum: the counter rising while its total stays (a level setting up its total and the
		// Lums already found isn't a pickup), or a red Lum's health.
		if(before.lums_collected >= 0 && after.lums_total == before.lums_total &&
			after.lums_collected > before.lums_collected)
			return rumble_event{rumble_moment::lum};
		if(before.health > 0 && after.health > before.health)
			return rumble_event{rumble_moment::lum};
		// A portal takes him in gradually (the first tick leaves him above half size); a level that
		// opens in a portal sets him tiny at once, which isn't a swallow. Back to full size is the
		// way out. Death's own shrink (behaviour 23) is caught by the dying test above.
		constexpr float full = 0.999f;
		if(before.scale >= full && after.scale < full && after.scale > 0.5f)
			return rumble_event{rumble_moment::portal};
		if(before.scale < full && after.scale >= full)
			return rumble_event{rumble_moment::portal};
		if(const float intensity = landing_intensity(landing_speed); intensity > 0)
			return rumble_event{rumble_moment::landing, intensity};
		return std::nullopt;
	}
}
