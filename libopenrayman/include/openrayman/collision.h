// This file is part of libopenrayman, licensed under the GNU Lesser General Public License v3.
// See LICENSE_libopenrayman in the repository root.

#pragma once

#include <openrayman/geometry.h>

#include <cstdint>
#include <optional>
#include <vector>

namespace openrayman
{
	// Surface flags of a collide material (u16 at collide material +2). The meanings known so far
	// were confirmed in the game (docs/formats/collision.md); the other bits are still unknown.
	using surface_flags = std::uint16_t;
	namespace surface
	{
		constexpr surface_flags grabbable = 0x0004; // Rayman can hang from its edge (ledges, column tops)
		constexpr surface_flags ceiling_grip = 0x0020; // Rayman can hang underneath it (overhead vines)
		// Water: the movement solvers never resolve it as floor or wall (0x43EEC0, 0x43F510); it
		// becomes a contact of its own instead (contact slot 4, report bit 0x40). Actors sink
		// into it (docs/formats/collision.md).
		constexpr surface_flags water = 0x4000;
		// 0x8000: segment casts skip it like water (0x43441C drops entries carrying 0xC000), and the
		// body passes through it (0x43EEC0) unless it also carries 0x40 or 0x20, which depend on the
		// actor. With one of `marks` the touch is still reported, in slot 4 like water: the invisible
		// planes under the pits (0x8200) kill Rayman this way.
		constexpr surface_flags skip = 0x8000;
		constexpr surface_flags marks = 0x1F88;
		// Surfaces nothing stands on or bumps into: the ones the body never resolves.
		constexpr surface_flags no_contact = water | skip;
	}

	// One triangle the level collides with, in world space.
	struct collision_triangle
	{
		std::array<vec3, 3> corners{};
		vec3 normal{};               // unit length, from the data, turned into world space
		surface_flags flags = 0;     // 0 when the triangle has no collide material
		bool has_material = false;   // whether its game material has a collide material at all
		std::uint32_t material = 0;  // its game material's address, 0 when it has none
		std::size_t node = 0;        // the super object it belongs to, in the scene
		std::uint32_t sector = 0;    // owning sector super object; 0 for unscoped/actor geometry
		std::uint32_t object_flags = 0; // scenery branch flags, for script casts' object ignore mask
		std::uint32_t scenery = 0; // scenery super object's address for live flag changes
	};

	// The geometric object a physical object collides with: its collide set's fourth slot (+0xC).
	// Often the same mesh as the visible one.
	std::optional<memory_location> physical_object_collision(const memory_image& memory, const memory_location& physical);

	// Every collision triangle of the level's static geometry (instantiated physical objects in the
	// sector tree), placed in the world. Element types other than triangles are skipped: the level
	// geometry has none that collide. Include disabled branches for live, script-controlled collision.
	// Throws format_error.
	std::vector<collision_triangle> static_collision(const memory_image& memory, const scene& tree, bool include_disabled = false);
}
