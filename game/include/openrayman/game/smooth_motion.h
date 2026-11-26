// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#pragma once

#include <openrayman/geometry.h>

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
