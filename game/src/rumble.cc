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
			preset{{26000, 16000, 120}, 2}, // bounce: a small kick (user, 2026-12-01); outranks the landing pulse
			preset{{34000, 22000, 180}, 3}, // thud: a small drop's landing in a cutscene (user, 2026-12-01)
			preset{{52000, 42000, 320}, 3}, // explosion: a solid punch (terrexpl.wav is 1.1 s; the start is the blast)
			// grab: a firm tug as the fist's beam catches a purple Lum and Rayman swings from it
			// (user, 2026-12-03: wanted rumble for grappling; the swing itself plays no sound).
			preset{{30000, 24000, 160}, 2},
			preset{{24000, 14000, 120}, 0}, // swing: a soft pulse at each arc's bottom; anything else wins
			preset{{20000, 12000, 100}, 1}, // catch: a tiny tap as a thrown-up barrel lands in his hands (user, 2026-12-06)
			// tow: the low motor alone, gentle, renewed before it runs out so it never stops in between;
			// anything else wins.
			preset{{14000, 0, 500}, 0},
			preset{{60000, 34000, 400}, 1}, // swell: full strength, scaled by the swell's own; renewed before it ends
			// click: a medium knock, short enough that a row of them (65 to 95 ms apart) stays separate;
			// mostly the quick small motor.
			preset{{36000, 56000, 50}, 2},
		};

		constexpr int any_node = -1; // whoever plays it in that level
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
			// Bast_22: freed Ly imbues Rayman. Her stand-in for him (node 33 in sounds.txt) starts
			// grosloom.wav as her gift begins (tick 24039 of the user's recording, 2026-12-03), a low
			// hum, then loomly3.wav as it enters him (24241, his gasp follows): the long pulse.
			cue{"Bast_22", 33, 0x01480001, rumble_moment::swirl},
			cue{"Bast_22", 33, 0x01470000, rumble_moment::imbue},
			// Water_20's end (user, 2026-12-25): the flash as the pillar's energy bursts (flashpo4.wav),
			// and the one that takes Rayman away with the mask (flashcut.wav). The build-up is a swell.
			cue{"Water_20", 27, 0x01510000, rumble_moment::imbue},
			cue{"Water_20", 27, 0x014D0000, rumble_moment::thud},
			// Rayman vanishes or appears in a puff of light (debloop2.wav, then debloop3.wav, a swell):
			// at Water_20's end before the pillar slides shut, and as he comes to and leaves Polokus.
			cue{"Water_20", any_node, 0x014F0000, rumble_moment::thud},
			cue{"Poloc_10", any_node, 0x014F0000, rumble_moment::thud},
			cue{"Poloc_20", any_node, 0x014F0000, rumble_moment::thud},
			cue{"Poloc_30", any_node, 0x014F0000, rumble_moment::thud},
			cue{"Poloc_40", any_node, 0x014F0000, rumble_moment::thud},
		};

		// Lengths are those of the user's recordings (rec_20261225_202751 and _202849), 60 a second.
		struct swell_cue { std::string_view level; int node; std::uint32_t event; rumble_swell swell; };
		constexpr std::array swells{
			// Water_20's end: energy gathers round the pillar (grosloom.wav), flows between it and Rayman
			// (FoudreXL.wav, lightning) and bursts; the pillar moves (deter.WAV), light, the mask rises (elevmask.wav).
			swell_cue{"Water_20", 27, 0x01480001, {0x01480000, 510, 0.22f, 0.6f}},
			swell_cue{"Water_20", 27, 0x00400001, {0x00400000, 130, 0.65f, 1.0f}},
			swell_cue{"Water_20", 27, 0x00720000, {0x00730000, 119, 0.4f, 0.4f}},
			swell_cue{"Water_20", 27, 0x00E20004, {0x003E0000, 200, 0.2f, 0.4f}},
			swell_cue{"Water_20", 27, 0x00E20002, {0x00E20003, 180, 0.25f, 0.5f}},
			// The puff's long shimmer, dying away (debloop3.wav, 3.3 s, faint after 2.5).
			swell_cue{"Water_20", any_node, 0x014C0000, {0, 160, 0.6f, 0.15f}},
			swell_cue{"Poloc_10", any_node, 0x014C0000, {0, 160, 0.6f, 0.15f}},
			swell_cue{"Poloc_20", any_node, 0x014C0000, {0, 160, 0.6f, 0.15f}},
			swell_cue{"Poloc_30", any_node, 0x014C0000, {0, 160, 0.6f, 0.15f}},
			swell_cue{"Poloc_40", any_node, 0x014C0000, {0, 160, 0.6f, 0.15f}},
			// Polokus: his magic lights up (lighpol4.wav), then the spiral opens (spirale2.wav).
			swell_cue{"Poloc_10", any_node, 0x00910008, {0, 205, 0.2f, 0.8f}},
			swell_cue{"Poloc_20", any_node, 0x00910008, {0, 205, 0.2f, 0.8f}},
			swell_cue{"Poloc_30", any_node, 0x00910008, {0, 205, 0.2f, 0.8f}},
			swell_cue{"Poloc_40", any_node, 0x00910008, {0, 205, 0.2f, 0.8f}},
			swell_cue{"Poloc_10", any_node, 0x014B0001, {0x014B0000, 260, 0.2f, 0.5f}},
			swell_cue{"Poloc_20", any_node, 0x014B0001, {0x014B0000, 260, 0.2f, 0.5f}},
			swell_cue{"Poloc_30", any_node, 0x014B0001, {0x014B0000, 260, 0.2f, 0.5f}},
			swell_cue{"Poloc_40", any_node, 0x014B0001, {0x014B0000, 260, 0.2f, 0.5f}},
		};

		struct sound_cue { std::uint32_t event; rumble_moment moment; };
		constexpr std::array sound_cues{
			// The bouncy mushrooms (Learn_30/31...): bank 223 holds only this event, which plays the
			// shared jump sample saut1.WAV as Rayman lands on one (user's recording, 2026-12-01).
			sound_cue{0x00DF0000, rumble_moment::bounce},
			// Explosions: bank 146 holds only terrexpl.wav, the ground blast (Bast_20's pirates' barrels,
			// three in the user's recording, 2026-12-01, from whichever actor blew up).
			sound_cue{0x00920000, rumble_moment::explosion},
		};

		struct landing { std::string_view level; int node; };
		constexpr std::array landings{
			// Bast_20's opening: Rayman drops 21 units onto the ledge (tick 86 of the user's recording;
			// the nearest sound is his ordinary 0x4E from node 113, four ticks early).
			landing{"Bast_20", 114},
		};
		constexpr std::array<int, 1> bast_20_landings{114};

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
			if((c.node == node || c.node == any_node) && c.event == sound_event && same_name(c.level, level))
				return rumble_event{c.moment};
		return std::nullopt;
	}

	std::optional<rumble_swell> cutscene_swell(std::string_view level, int node, std::uint32_t sound_event)
	{
		for(const auto& c : swells)
			if((c.node == node || c.node == any_node) && c.event == sound_event && same_name(c.level, level))
				return c.swell;
		return std::nullopt;
	}

	std::span<const int> cutscene_clicks(std::string_view level, std::uint32_t sound_event)
	{
		// remonte.wav: eight knocks, measured in the sample at 175, 250, 315, 380, 455, 545, 635 and 730 ms.
		static constexpr std::array winding{ 10, 15, 19, 23, 27, 33, 38, 44 };
		for(const std::string_view polokus : { "Poloc_10", "Poloc_20", "Poloc_30", "Poloc_40" })
			if(sound_event == 0x00910000 && same_name(polokus, level))
				return winding;
		return {};
	}

	float swell_intensity(const rumble_swell& swell, int elapsed)
	{
		if(elapsed < 0 || elapsed >= swell.ticks) return 0;
		return swell.from + (swell.to - swell.from) * float(elapsed) / float(swell.ticks);
	}

	rumble_swell within_sound(rumble_swell swell, std::optional<float> heard)
	{
		if(heard) swell.ticks = std::min(swell.ticks, std::max(int(std::lround(*heard * 60.0f)), 1));
		return swell;
	}

	rumble_event within_sound(rumble_event event, std::optional<float> heard)
	{
		if(heard) event.longest = std::max(std::uint32_t(std::lround(*heard * 1000.0f)), shortest_pulse);
		return event;
	}

	std::optional<rumble_event> sound_rumble(std::uint32_t sound_event, float gain, float distance)
	{
		if(gain <= 0) return std::nullopt; // not heard at all
		const float intensity = distance < 0 ? std::min(gain, 1.0f)
			: std::clamp((sound_rumble_far - distance) / (sound_rumble_far - sound_rumble_near), 0.0f, 1.0f);
		if(intensity <= 0) return std::nullopt;
		for(const auto& c : sound_cues)
			if(c.event == sound_event)
				return rumble_event{c.moment, intensity};
		return std::nullopt;
	}

	std::span<const int> landing_cue_nodes(std::string_view level)
	{
		if(same_name(level, "Bast_20")) return bast_20_landings;
		return {};
	}

	std::optional<rumble_event> landing_cue(std::string_view level, int node, float previous_drop, float drop)
	{
		// Falling at least 0.25 units a tick (15/s), then stopped: the landing, once.
		if(previous_drop < 0.25f || drop > 0.05f) return std::nullopt;
		for(const auto& l : landings)
			if(l.node == node && same_name(l.level, level))
				return rumble_event{rumble_moment::thud};
		return std::nullopt;
	}

	bool on_tow(std::string_view level, int node, double since_spray)
	{
		return ((node == 24 && same_name(level, "Ski_10")) || (node == 23 && same_name(level, "Ski_60"))) &&
			since_spray >= 0 && since_spray <= spray_gap;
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
		// The longest of the three rows: a portal shrinks him evenly, but leaning on a vine or slope
		// leaves two rows about 1% short with the third at 1 (user's recording, 2026-12-01), which read
		// as a portal swallowing him on every wobble.
		if(const auto t = word(rayman ? rayman + 0x24 : 0); t && m.contains(t + 0x34, 36) && m.u32(t) == 4)
		{
			scale = 0;
			for(std::uint32_t row = t + 0x34; row < t + 0x58; row += 12)
			{
				const float x = m.f32(row), y = m.f32(row + 4), z = m.f32(row + 8);
				scale = std::max(scale, std::sqrt(x * x + y * y + z * z));
			}
		}
		// Behaviour 7 of the Fix model is the purple Lum hang (card #217): the grapple shot puts him in it
		// as it catches the Lum, and he leaves it when he lets go.
		const bool grabbing = behaviours && m.contains(list + 4) && m.u8(list + 4) > 7 && current == behaviours + 7 * 0xC;
		// Catching a thrown-up barrel or keg: Fix Rayman's state 152, the only one playing animation 134
		// (Fix animations come first in every bank, so the index holds in every level). It starts with
		// PAFAIR.WAV and his Ry_Tomb2 grunt, tick 26448 of the user's Bast_22 recording (2026-12-06).
		const auto data = field(actor, 0);
		const auto state = field(data, 4);
		const auto animation = field(state, 4);
		const bool catching = animation && m.contains(animation + 0x18, 2) && m.read<std::uint16_t>(animation + 0x18) == catch_animation;
		rumble_sample sample{health, death_behaviour || direct_return, vm.get_variable(world, 46).as_int(), vm.get_variable(world, 5).as_int(), sliding, scale, grabbing};
		sample.catching = catching;
		// The transform's position follows its type word (docs/FORMATS.md: transform 0x58 bytes).
		if(const auto t = word(rayman ? rayman + 0x24 : 0); t && m.contains(t + 4, 12))
			for(int axis = 0; axis < 3; axis++)
				sample.position[axis] = m.f32(t + 4 + 4 * axis);
		return sample;
	}

	std::optional<rumble_event> swing_pulse(swing_track& track, const rumble_sample& before, const rumble_sample& after)
	{
		if(!before.grabbing || !after.grabbing)
		{
			track = {};
			return std::nullopt;
		}
		float moved = 0;
		for(int axis = 0; axis < 3; axis++)
			moved += (after.position[axis] - before.position[axis]) * (after.position[axis] - before.position[axis]);
		const float dz = after.position[2] - before.position[2], speed = std::sqrt(moved) * 60.0f;
		const bool bottom = track.started && track.last_dz < 0 && dz >= 0 && track.since >= swing_pulse_gap;
		track.last_dz = dz;
		track.started = true;
		track.since++;
		if(!bottom) return std::nullopt;
		track.since = 0;
		return rumble_event{rumble_moment::swing, std::clamp(speed / swing_full_speed, 0.35f, 1.0f)};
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
		// No Lum blips: yellow Lums and red Lums' health don't rumble (user, 2026-12-01: too much
		// rumble becomes noise, and no other game does it).
		// A portal takes him in gradually (the first tick leaves him above half size); a level that
		// opens in a portal sets him tiny at once, which isn't a swallow. Back to full size is the
		// way out. Death's own shrink (behaviour 23) is caught by the dying test above.
		constexpr float full = 0.997f; // a lean's longest row stays above 0.9994; a portal's first tick is 0.994
		if(before.scale >= full && after.scale < full && after.scale > 0.5f)
			return rumble_event{rumble_moment::portal};
		if(before.scale < full && after.scale >= full)
			return rumble_event{rumble_moment::portal};
		if(!before.grabbing && after.grabbing)
			return rumble_event{rumble_moment::grab};
		// A tiny tap as the barrel lands back in his hands (user, 2026-12-06).
		if(!before.catching && after.catching)
			return rumble_event{rumble_moment::barrel_catch};
		if(const float intensity = landing_intensity(landing_speed); intensity > 0)
			return rumble_event{rumble_moment::landing, intensity};
		return std::nullopt;
	}
}
