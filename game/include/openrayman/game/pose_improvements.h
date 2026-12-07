// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#pragma once

#include <openrayman/actor.h>
#include <openrayman/animation.h>

#include <cstdint>
#include <span>
#include <string_view>

namespace openrayman::game
{
	// Visual-improvements-only pose fix for a stretching part whose authored Z scale pulls its top
	// rim below a moving cap part, exposing its uncapped interior (docs/IMPROVEMENTS.md). Applied
	// only when posing for drawing; live memory, scripts and collision stay unchanged.
	struct attached_part_fix
	{
		std::string_view level;
		std::uint16_t animation = 0;
		std::int16_t stretch_channel = 0; // channel whose local Z scale is raised to close the gap
		std::int16_t cap_channel = 0;     // channel whose origin the top rim must stay tucked into
		float rim_height = 0;             // lowest top-rim vertex Z in the stretch mesh's local space
		float target_offset = 0;          // actor-space Z offset from cap_channel's origin (inside cap)
	};

	// The built-in table of authored attachment fixes (currently Learn_30's bellows, animations 360 and 361).
	std::span<const attached_part_fix> attached_part_fixes();

	// Returns `scales` with any matching visual-improvement channel scales merged in for `actor` at
	// `frame` on `level`. Leaves `scales` unchanged when no table entry matches, when `actor` has no
	// animation, or when a script already set a scale for that channel.
	channel_positions improved_channel_scales(
		std::string_view level,
		const actor_set::entry& actor,
		const animation_bank& bank,
		double frame,
		const channel_positions& scales = {},
		std::span<const attached_part_fix> fixes = attached_part_fixes());
}
