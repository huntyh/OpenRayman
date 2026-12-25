// This file is part of libopenrayman, licensed under the GNU Lesser General Public License v3.
// See LICENSE_libopenrayman in the repository root.

#pragma once

#include <openrayman/memory_image.h>

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace openrayman
{
	// A position and orientation as the engine stores it (0x58 bytes). Type 1 is the identity, 2 a
	// translation, 3 adds a rotation, 4 a rotation and scale (checked on every transform of every level).
	struct transform
	{
		std::uint32_t type = 0;
		std::array<float, 3> position{};
		std::array<float, 9> rotation{}; // row major, rotation only
		std::array<float, 9> matrix{};   // row major: rotation and scale together, what places the object
	};

	// Where an actor stored in Fix (Rayman, the camera, ...) sits in this level. Fix is saved
	// without knowing the level, so its super objects have no links; the level GPT supplies them.
	struct fix_actor_placement
	{
		memory_location actor;
		memory_location super_object;
		transform matrix;
		std::uint32_t draw_flags = 0;
		float transparency = 0;
		std::optional<memory_location> next, previous, parent;
	};

	// A place inside a level that a level name can ask for ("rodeo_40$02": number 2, part 0).
	struct level_entrance
	{
		std::uint16_t number = 0, part = 0;
		transform matrix;
	};

	// The start of a level's GPT file: how Fix's actors join the level, and the roots of the
	// level's super object tree. See docs/formats/gpt.md.
	struct level_header
	{
		// Every actor stored in Fix, in file order, placed in this level or not.
		std::vector<memory_location> fix_actors;
		std::vector<fix_actor_placement> placements;

		memory_location actual_world;           // parent of the three below
		memory_location dynamic_world;          // actors
		memory_location inactive_dynamic_world;
		memory_location father_sector;          // the level geometry, as a tree of sectors
		std::optional<memory_location> main_actor; // level-selected player super object (0x500578)

		// The level's named entrances (0x4FF760, searched by 0x412BA0).
		std::vector<level_entrance> entrances;

		// The level's "always" actors (Rayman2.exe keeps the list at 0x4A6B1C): a placed actor
		// with one of their ids (standard game +8) stays out of the world when scripts remove it
		// (0x40BC80). Empty if the list couldn't be read.
		std::vector<memory_location> always_actors;

		// The level's always-wake super-object list (0x50056C, returned by 0x419BC0 and walked
		// by 0x40B620 on every sector change). Includes Fix actors (such as Rayman in Ski_10 or
		// Chase_10) whose shared Fix standard_game +0x29 does not carry bit 0x40.
		std::vector<memory_location> always_wake;

		// The level's default sound event, when enabled by the final GPT flag (0x403730).
		std::optional<std::uint32_t> startup_sound;

		// The placement for a Fix super object, or nullptr.
		const fix_actor_placement* placement_of(const memory_location& super_object) const;
	};

	// Reads the header of the level GPT in `files`. Throws format_error.
	level_header read_level_header(const level_files& files);
}
