#pragma once
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace openrayman::game
{
	class interpreter;

	enum class rumble_moment { hit, death, landing, cage, imbue, impact, slide, portal, swirl, bounce, thud, explosion, grab, swing, barrel_catch, tow, swell, click };
	struct rumble_effect { std::uint16_t low, high; std::uint32_t milliseconds; };
	rumble_effect scaled_rumble(rumble_moment moment, int strength, float intensity = 1.0f);
	int rumble_priority(rumble_moment moment);

	// Learn_10 measured 15.83 for a tap, 19.19 for a held jump and 31.18 for a 12-unit drop.
	inline constexpr float landing_threshold = 22.0f; // units/second downward
	float landing_intensity(float downward_speed);

	// Fix Rayman's catch of a thrown-up barrel (state 152 plays it).
	inline constexpr std::uint16_t catch_animation = 134;

	struct rumble_sample
	{
		int health = 0;
		bool dying = false;
		int cages_freed_total = 0, cages_freed_chapter = 0;
		bool sliding = false; // Fix Rayman's slide (behaviour 38) with his feet on the ground
		float scale = 1.0f; // Rayman's size: portals shrink him to take him in, grow him to let him out
		bool grabbing = false; // Fix Rayman hangs from a purple Lum (behaviour 7)
		float position[3] = {}; // where Rayman is (his global transform), for the swing's rhythm
		bool catching = false; // Fix Rayman catches what he threw up (state 152, animation 134)
	};

	// A slide pulses lightly at this interval instead of buzzing the whole way (user, 2026-11-28:
	// a constant rumble drains pad batteries).
	inline constexpr int slide_pulse_ticks = 30;

	struct rumble_event { rumble_moment moment; float intensity = 1.0f; std::uint32_t longest = 0; }; // longest: ms, 0 no limit

	// While he swings from a purple Lum, a soft pulse each time he passes the bottom of the arc (his
	// height stops falling and starts rising), stronger the faster he goes there (user, 2026-12-04:
	// a soft rumble while swinging, in pulses rather than a constant buzz, like the slide).
	inline constexpr float swing_full_speed = 12.0f; // units/second at the bottom for a full pulse
	inline constexpr int swing_pulse_gap = 20; // ticks: a wobble at the bottom doesn't pulse twice
	struct swing_track { float last_dz = 0; bool started = false; int since = 0; };
	std::optional<rumble_event> swing_pulse(swing_track& track, const rumble_sample& before, const rumble_sample& after);
	rumble_sample sample_rumble(interpreter& vm, std::uint32_t rayman, std::uint32_t world);
	std::optional<rumble_event> detect_rumble(rumble_sample before, rumble_sample after, float landing_speed);

	// Cutscene moments the user picked from F10 recordings (card 102, 2026-11-28): the map, the
	// actor (its node, as recordings number it) and the sound it starts. The node keeps a sound the
	// map also plays elsewhere (Jail_20's BOING25 from node 5) quiet.
	std::optional<rumble_event> cutscene_rumble(std::string_view level, int node, std::uint32_t sound_event);

	// A rumble that grows (or stays) over a cutscene's longer sound, from one strength to another, until
	// its time is up or the sound that ends it plays (user, 2026-12-25: an intensifying rumble as the
	// pillar's energy flows into Rayman). The engine renews the `swell` pulse with the strength of the moment.
	struct rumble_swell { std::uint32_t stop; int ticks; float from, to; };
	std::optional<rumble_swell> cutscene_swell(std::string_view level, int node, std::uint32_t sound_event);
	float swell_intensity(const rumble_swell& swell, int elapsed); // 0 once it is over

	// A rumble that goes with a sound ends when the sound can no longer be heard: many samples end in a
	// silent tail (user, 2026-12-25). heard: bnm_bank::audible_seconds; nothing (a loop) changes nothing.
	// A growing swell still reaches its full strength, and a pulse stays long enough to feel.
	inline constexpr std::uint32_t shortest_pulse = 150; // ms
	rumble_swell within_sound(rumble_swell swell, std::optional<float> heard);
	rumble_event within_sound(rumble_event event, std::optional<float> heard);

	// A sound that is a row of knocks: when each comes, in ticks from its start (user, 2026-12-25: clicks
	// as Polokus sets the mask in place). Empty for any other sound.
	std::span<const int> cutscene_clicks(std::string_view level, std::uint32_t sound_event);

	// Gameplay sounds that rumble wherever they play (card 102: sound-driven rumble, added level by
	// level as the user plays). Keyed by the event alone; the intensity falls with the distance.
	// distance: from the sound's source to Rayman (negative when unknown: then the gain decides).
	// Full within sound_rumble_near, fading evenly to nothing at sound_rumble_far (user, 2026-12-01:
	// the barrels felt the same at 11 and 15 units, the sound's falloff being gentle).
	inline constexpr float sound_rumble_near = 3.0f, sound_rumble_far = 27.0f;
	std::optional<rumble_event> sound_rumble(std::uint32_t sound_event, float gain, float distance = -1.0f);

	// Cutscene actors whose fall ends in a thud (no sound marks the landing): the map and the scene node
	// as frames.txt numbers them. drop: how far it went down over the tick (units).
	std::span<const int> landing_cue_nodes(std::string_view level);
	std::optional<rumble_event> landing_cue(std::string_view level, int node, float previous_drop, float drop);

	// The Hall of Doors plays as its own actor, not Fix Rayman: node 28 there jumps into a door's
	// swirl (behaviour 4, after 3) and comes out of one (behaviour 5). A soft portal pulse for each.
	std::optional<rumble_event> hall_rumble(std::string_view level, int node, int entered_behaviour);

	// The water-ski ride behind Ssssam: a soft low drone, not taps like the slide's, the ride being
	// short (user, 2026-12-24). The rider is an actor of its own, the main actor while the ride lasts
	// (Ski_10 node 24, Ski_60 node 23). The drone goes with the spray at his feet, which the script
	// draws every other frame while he skis on the water, so jumps, crashes and the arrival are quiet.
	// since_spray: seconds since the last one, negative when there was none.
	inline constexpr double spray_gap = 0.1;
	bool on_tow(std::string_view level, int node, double since_spray);
}
