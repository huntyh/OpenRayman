#pragma once

#include <openrayman/geometry.h>
#include <openrayman/game/interpreter.h>
#include <openrayman/game/live_memory.h>

#include <array>
#include <cstdint>
#include <exception>
#include <functional>
#include <optional>
#include <span>

namespace openrayman::game
{
	// Where an actor is in its animations, kept in its 3D data as the game does (0x40E9E0, 0x40FAA0).
	namespace data_3d
	{
		constexpr std::uint32_t current_state = 0x04;   // the state playing now
		constexpr std::uint32_t requested_state = 0x08; // the one the scripts asked for
		constexpr std::uint32_t frame = 0x74;           // u16
		constexpr std::uint32_t loops = 0x76;           // u8: plays left before moving on
		constexpr std::uint32_t previous_state = 0x84;
		constexpr std::uint32_t finished = 0x8E;        // u8: the animation played to its end
		constexpr std::uint32_t reached_end = 0x8F;     // u8: it ran out this tick (condition 106)
		constexpr std::uint32_t event_cursor = 0x77;    // u8: the next event of the animation to play
		constexpr std::uint32_t marker_point = 0xF0;    // vec3: where the last marker was armed
		constexpr std::uint32_t markers = 0xFD;         // u8: marker bits armed this tick (events, type 3)
		constexpr std::uint32_t next_state = 0x88;      // what plays next: requested, or a transition on the way
		constexpr std::uint32_t elapsed = 0xC0;         // ms into the current animation
		constexpr std::uint32_t changed_at = 0xC4;      // game clock when the state changed
		constexpr std::uint32_t playback_rate = 0xE0;   // u8: frames per second the animation plays at (state rate)
		constexpr std::uint32_t changed = 0xE1;         // u8: a change waits to be played
	}

	// A family state.
	namespace state
	{
		constexpr std::uint32_t animation = 0x04;   // animation reference: u16 frames, u8 its own speed
		constexpr std::uint32_t transitions = 0x08; // list: next, target state, state to play on the way
		constexpr std::uint32_t forbidden = 0x14;   // list: next, state; count at +0x1C
		constexpr std::uint32_t forbidden_count = 0x1C;
		constexpr std::uint32_t after = 0x20;       // where to go when the animation ends
		constexpr std::uint32_t repeats = 0x28;     // u8: extra plays before going on (idle 3, blink 0 / 1)
		constexpr std::uint32_t rate = 0x29;        // i8: frames per second this state plays at
		constexpr std::uint32_t transitions_only = 0x2A; // u8: 1 = may leave only through a transition
	}

	// Switches an actor (its 3D data) to a state as procedure 72 does: through the transition the
	// current state lists for it, if any; refused (false) when the current state forbids it or allows
	// leaving only by transitions. `again` changes even to the state already asked for (procedure
	// 73), `direct` skips the transitions and those rules (0x40FAC2; no script procedure asks for
	// it). `quiet` is procedure 75's number (0x40E9E0's third argument): the new animation's sound
	// events up to its start frame stay silent this pass. A transition marked at +0xC starts the
	// state on the way where the old animation was, in proportion (0x40FB5A). The new state plays
	// at once.
	bool change_state(live_memory& memory, std::uint32_t data, std::uint32_t target, bool again, std::uint32_t clock, bool direct = false, std::uint32_t actor = 0, bool quiet = false);

	// Advances an actor's animation by one tick of `ms`; at the end of an animation it plays again
	// (while loops remain) or moves on to the state's "after" state.
	// Also plays the animation's events as frames pass: markers (scripts' conditions 42/43) are
	// armed at the world position of the event's part, which `part_point` gives (the animation
	// reference, the event's frame, the part); without it at the origin. They last one tick.
	using part_point = std::function<std::array<float, 3>(std::uint32_t reference, std::uint16_t frame, std::uint16_t part)>;
	// Copies the level's animation events into the shared event array behind Fix's, as the engine
	// does when it loads the level's animation bank (their records come from the level GPT; the
	// array in memory only has room for them). Without them the level's own animations had no
	// sounds or markers: the big-nosed flier's buzz. Returns how many were written.
	std::size_t install_level_events(live_memory& memory, const animation_bank& bank);

	// Sound events (type 0) go to `sound` with their event id (the slot the .snd files filled).
	using event_sound = std::function<void(std::uint32_t event)>;
	void play_animation(live_memory& memory, std::uint32_t data, std::uint32_t ms, const part_point& point = {}, std::uint32_t actor = 0,
		const event_sound& sound = {});

	// Select the collision groups for the current family state (0x40C9F0).
	void select_zone_groups(live_memory& memory, std::uint32_t actor);

	// Sets how fast an actor's animation plays, in frames per second (3D data +0xE0), as 0x418790
	// does: the time into the animation is re-based so the current frame does not jump. The rate of
	// the state it is in gives the same value (procedure 89 scales that one).
	void set_playback_rate(live_memory& memory, std::uint32_t data, std::uint8_t rate);
	// 0x40FD30: choose a frame of the current animation; -32768 chooses at random.
	void seek_animation(live_memory& memory, std::uint32_t data, std::int32_t frame);
	// Forgets one 3D data's event countdowns and queued leaving sounds: a generated actor reusing a
	// slot's memory starts with its own, not the previous actor's.
	void forget_animation_events(std::uint32_t data);
	// An actor falls asleep or is switched off: its current state's event countdowns start over when it
	// wakes, as if the state began (0x40F840 sets 3D data +0xE1, which 0x40E9E0 answers with 0x41A930).
	// So a loop the animation starts once, cut off with the actor, is heard again: the Hall of Doors
	// bombs' propellers.
	void rearm_animation_events(const live_memory& memory, std::uint32_t actor);

	// Where a super object is in the world as the game keeps it (its global transform, +0x24), or
	// nothing if it has none.
	std::optional<affine> global_placement(const live_memory& memory, std::uint32_t super_object);

	// Writes a placement into a super object's global transform (as rotation and scale, type 4).
	// The level's own actors arrive with theirs; Fix's actors take theirs from the level header, so
	// the loader writes them.
	void set_global_placement(live_memory& memory, std::uint32_t super_object, const affine& placement);

	// One tick of the game (1/60 s): the clock moves on, every actor thinks, then every actor's
	// animation advances. Actors taken out of the world are skipped. An actor whose scripts fail
	// is reported to `on_error` (if given; else the error propagates) and the others carry on.
	using step_error = std::function<void(std::uint32_t super_object, const std::exception&)>;
	void step(interpreter& vm, std::span<const std::uint32_t> super_objects, const step_error& on_error = {});
}
