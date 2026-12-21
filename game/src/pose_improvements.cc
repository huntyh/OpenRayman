// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#include <openrayman/game/pose_improvements.h>

#include <algorithm>
#include <cctype>
#include <cmath>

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

		// Learn_30's bellows (nodes 39 and 83, states 0 and 1: animations 360 and 361): channel 0
		// (top plate, 05/02 +0x87D14, slanted underside z -0.431..-0.054, top +0.630) translates at
		// ~4.74 per unit of channel 2's Z scale while the pleats mesh (05/02 +0x88510, open top rim
		// z 5.065..5.138) is taller, leaving a 0.12..0.54 gap when compressed that exposes the
		// backface-culled interior. Tucking the lowest top-rim vertex to +0.05 above channel 0's
		// origin (+0.104 above its highest underside corner, >=0.43 below its top surface) keeps
		// the pleats cleanly attached throughout the cycle.
		constexpr attached_part_fix builtin_fixes[] = {
			{ "Learn_30", 360, 2, 0, 5.06502f, 0.05f },
			{ "Learn_30", 361, 2, 0, 5.06502f, 0.05f },
		};

		float column_length(const affine& m, int col)
		{
			return std::sqrt(
				m.m[0][col] * m.m[0][col] +
				m.m[1][col] * m.m[1][col] +
				m.m[2][col] * m.m[2][col]);
		}
	}

	std::span<const attached_part_fix> attached_part_fixes()
	{
		return builtin_fixes;
	}

	channel_positions improved_channel_scales(
		std::string_view level,
		const actor_set::entry& actor,
		const animation_bank& bank,
		double frame,
		const channel_positions& scales,
		std::span<const attached_part_fix> fixes)
	{
		if(!actor.animation || *actor.animation >= bank.animations.size())
			return scales;

		const std::uint16_t animation = *actor.animation;
		bool any_match = false;
		for(const auto& fix : fixes)
		{
			if(fix.animation == animation && same_level(level, fix.level) && !scales.contains(fix.stretch_channel))
			{
				any_match = true;
				break;
			}
		}
		if(!any_match)
			return scales;

		const std::vector<channel_pose> channels = pose(bank, animation, frame, 0, actor.wrap_last_frame);
		channel_positions adjusted = scales;
		for(const auto& fix : fixes)
		{
			if(fix.animation != animation || !same_level(level, fix.level) || adjusted.contains(fix.stretch_channel))
				continue;
			if(fix.rim_height <= 1e-4f)
				continue;
			const auto stretch = std::ranges::find(channels, fix.stretch_channel, &channel_pose::id);
			const auto cap = std::ranges::find(channels, fix.cap_channel, &channel_pose::id);
			if(stretch == channels.end() || cap == channels.end())
				continue;
			// Only stretch along +Z when the channel's local +Z points upward in actor space.
			if(stretch->local.m[2][2] <= 1e-4f)
				continue;
			const float sx = column_length(stretch->local, 0);
			const float sy = column_length(stretch->local, 1);
			const float sz = column_length(stretch->local, 2);
			const float target_z = cap->local.m[2][3] + fix.target_offset;
			const float base_z = stretch->local.m[2][3];
			const float needed_sz = (target_z - base_z) / fix.rim_height;
			if(needed_sz > sz)
				adjusted[fix.stretch_channel] = { sx, sy, needed_sz };
		}
		return adjusted;
	}

	std::span<const std::int16_t> channels_outside_picture(std::string_view level, std::size_t node, std::uint16_t animation, std::uint32_t frame)
	{
		// Jail_20's opening: node 7 animates both Globox and the Rayman asleep in the cell. Globox
		// (channels 6-16, his shadow 43) holds one pose behind the bars for about two seconds after
		// the camera cuts there, and is thrown in from frame 62 on.
		static constexpr std::int16_t globox[] = { 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 43 };
		struct wait { std::string_view level; std::size_t node; std::uint16_t animation; std::uint32_t until; std::span<const std::int16_t> channels; };
		static constexpr wait waits[] = { { "Jail_20", 7, 310, 62, globox } };
		for(const wait& w : waits)
			if(w.node == node && w.animation == animation && frame < w.until &&
				std::ranges::equal(w.level, level, [](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); }))
				return w.channels;
		return {};
	}

}
