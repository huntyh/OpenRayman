// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#pragma once

#include <openrayman/animation.h>
#include <openrayman/geometry.h>

#include <cstdint>
#include <optional>

namespace openrayman::game
{
	// Maximum world-space travel in a single 60 Hz tick before a placement change is treated as a
	// teleport or cut and snapped instead of blended (4 units/tick = 240 units/s).
	inline constexpr float default_smooth_snap_distance = 4.0f;

	// True when the translation between `from` and `to` exceeds `max_jump` (or is non-finite).
	bool placement_jumped(const affine& from, const affine& to, float max_jump = default_smooth_snap_distance);

	// True when a camera placement's forward axis (-Y column) turns more than 45 degrees in one
	// tick, used alongside camera snap flags to catch short-range or in-place camera cuts.
	bool camera_turned_sharply(const affine& from, const affine& to);

	// Blends two world placements at `alpha` in [0, 1]: linear position, shortest-arc unit
	// quaternion slerp (nlerp for tiny angles) for rotation, linear per-axis scale (column
	// lengths, preserving reflections). Snaps to `to` when `placement_jumped()` holds, when
	// handedness flips, or when `alpha >= 1` or non-finite; returns `from` at `alpha <= 0` when
	// not snapping.
	affine blend_placement(const affine& from, const affine& to, float alpha,
		float max_jump = default_smooth_snap_distance);

	class live_memory;

	// Result of computing a live actor's sub-tick drawn animation frame.
	struct smooth_animation_frame
	{
		double frame = 0.0;
		bool wrap_last_frame = false;
	};

	// True when an animation's final whole frame flows continuously into frame 0 (within twice
	// its final whole-frame step plus a small margin). One-shot animations on self-looping states
	// (such as Jail_20's anim 412, card #97) and seamed loops (such as Learn_10's cages) return
	// false so smooth playback never blends ahead of the end into a mismatched opening pose.
	bool continuous_loop_animation(const animation_bank& bank, std::uint16_t animation);

	// Computes the sub-tick drawn animation frame for a live actor from its 3D data (+0xC0 elapsed
	// ms, +0xE0 rate, +0x8F reached_end, ...) and `script_clock_seconds` into the next 60 Hz tick.
	// `prev_same_state_frame` is the previously drawn frame when still in the same state (used to
	// hold the last drawn pose on non-looping reached_end ticks).
	smooth_animation_frame smooth_actor_frame(
		const live_memory& memory,
		std::uint32_t data_3d_address,
		const animation_bank& bank,
		std::uint16_t animation,
		bool state_loops,
		double script_clock_seconds,
		std::optional<double> prev_same_state_frame);

	// Previous and current 60 Hz world placements for one drawn actor or the game camera.
	struct placement_snapshot
	{
		affine previous;
		affine current;
		bool valid = false;

		void reset() { valid = false; }
		void snap(const affine& at) { previous = at; current = at; valid = true; }
		void advance(const affine& at, bool force_snap = false)
		{
			if(!valid || force_snap)
				snap(at);
			else
			{
				previous = current;
				current = at;
			}
		}
		affine blended(float alpha, float max_jump = default_smooth_snap_distance) const
		{
			return valid ? blend_placement(previous, current, alpha, max_jump) : current;
		}
	};
}
