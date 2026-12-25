#pragma once

#include <openrayman/game/live_memory.h>
#include <openrayman/collision.h>

#include <array>
#include <functional>
#include <cstdint>
#include <map>
#include <memory>
#include <span>
#include <optional>
#include <utility>
#include <vector>

namespace openrayman::game
{
	// The level's collision triangles, bucketed by where they lie on the ground plane so an actor
	// only tests the few under it.
	// Where the floor diagnostic goes (an F10 recording's floor.txt), or nothing. One line per tick
	// in which Rayman was on the ground and the floor search let him go. OPENRAYMAN_FLOOR_LOG=<file>
	// does the same without a recording.
	void set_floor_log(std::ostream* out);

	class world_collision
	{
	public:
		world_collision() = default;
		explicit world_collision(std::vector<collision_triangle> triangles, bool actor_geometry = false);
		world_collision(std::vector<collision_triangle> triangles, const live_memory& memory);

		bool empty() const { return m_geometry->triangles.empty(); }
		// Cheap query view: the executable gathers scenery only from the mover's
		// sector and its collision neighbours (+0x30), 0x494610. Geometry stays shared.
		world_collision in_sectors(std::span<const std::uint32_t> sectors) const;

		// A surface the actor met: the floor it stands on (floor_at) or the water around it
		// (water_at). height is the surface's Z at the point asked about.
		struct surface_hit
		{
			float height = 0;
			std::uint32_t material = 0;    // the triangle's game material, 0 when it has none
			std::array<float, 3> normal{}; // its unit normal in world space, pointing up and out
			std::uint32_t actor = 0; // owning super object for an actor surface, 0 for scenery
		};

		// The highest floor (a triangle facing up, at most 60° from flat, not water) under (x, y) with a height
		// in [bottom, top], or nothing.
		std::optional<surface_hit> floor_at(float x, float y, float top, float bottom) const;

		// The lowest ceiling (a triangle facing down, at most 60° from flat) over (x, y) with a height in
		// [bottom, top], or nothing.
		std::optional<surface_hit> ceiling_at(float x, float y, float top, float bottom) const;

		// The highest upward water triangle (collide flag 0x4000, at most 60° from flat) over (x, y) with a
		// height in [bottom, top], or nothing: the surface of the pond the actor is in (0x43F510).
		std::optional<surface_hit> water_at(float x, float y, float top, float bottom) const;

		struct wall_hit
		{
			std::array<float, 3> point{}, normal{};
			std::uint32_t material = 0, actor = 0;
		};
		// Horizontal correction for a sphere overlapping steep solid triangles. Contacts
		// below bottom are ignored. With contact supplied, report just the nearest overlap and its push.
		std::array<float, 2> wall_push(const std::array<float, 3>& centre, float radius, float bottom,
			wall_hit* contact = nullptr, bool climbing = false) const;

		// Clearance against other faces in the specialized wall-hold resolver. With held_normal (the
		// held climbable face's), a separate grip sphere handles climbable scenery, and faces within
		// 45 degrees of the held one are left out as 0x43A260 leaves them: only what sticks out blocks.
		std::array<float, 2> wall_hold_push(float x, float y, float bottom, float top, float radius,
			wall_hit* contact, const std::array<float, 3>* held_normal) const;

		// The first surface the segment from `start` to `end` meets (water and 0x8000 surfaces let
		// it through), with the point it meets it at, or nothing (0x474780 over the level geometry).
		struct segment_hit
		{
			std::array<float, 3> point{};
			std::array<float, 3> normal{}; // the surface's unit normal
			std::uint32_t material = 0;
		};
		// With `any_of`, only surfaces carrying one of those collide flags count (function 201's mask,
		// 0x4B9C44 tested at 0x48E820).
		// Script casts include water/0x8000 and approach front faces (0x479720/0x491250).
		// Other callers keep the existing solid query. ignored_objects filters scenery branch flags.
		std::optional<segment_hit> first_hit(const std::array<float, 3>& start, const std::array<float, 3>& end,
			std::uint16_t any_of = 0, bool script = false, std::uint32_t ignored_objects = 0, bool visibility = false) const;

		struct sweep_hit : segment_hit
		{
			float fraction = 0; // centre's travel, in [0, 1]
			std::uint32_t actor = 0;
			bool edge = false;  // contact on an edge or vertex rather than the face (0x43FF20 types 7/8)
			std::array<float, 3> outward{}; // unit (centre - point) at contact (0x43FF20), or face normal on a face
		};
		// First contact of a translating sphere (radius zero: point) with solid triangles.
		// Tests faces, edges and vertices analytically, using cells covering the swept bounds.
		// Surfaces are approached from their front; initial overlap blocks inward motion only.
		// min_normal_z restricts a support sweep to upward triangle features.
		std::optional<sweep_hit> sweep_sphere(const std::array<float, 3>& start, const std::array<float, 3>& end, float radius,
			float min_normal_z = -1.0f) const;

		// Moves a sphere of `radius` from `start` towards `end` and slides it along what it meets, the
		// way the exe moves its camera (0x434660): it stops 0.02 short of a surface and carries on
		// with what is left of the movement along it (along the crease of two), at most five times,
		// and gives up when the slide turns more than 150 degrees from the movement. A sphere that
		// starts inside a surface is pushed out first. Water and 0x8000 surfaces let it through
		// (0x434390 skips collide flags 0xC000). Returns where it ends.
		// first_normal, when supplied, receives the first contact's outward normal (zero without contact).
		std::array<float, 3> slide_sphere(const std::array<float, 3>& start, const std::array<float, 3>& end, float radius,
			std::array<float, 3>* first_normal = nullptr, bool* wedged = nullptr) const;

		// The nearest surface carrying all of `flags` that a sphere at `centre` touches: the point on
		// it closest to the centre, within `radius`, its normal and material. What a ledge probe of
		// Rayman's finds (his collision zones with flag 0x8 against grabbable 0x4 surfaces).
		// `accept`, when given, can turn a surface down (it then doesn't count as the nearest).
		// no_contact_too also lets 0x8000 surfaces count (the wall hold's blockers, 0x43A260).
		std::optional<segment_hit> sphere_touch(const std::array<float, 3>& centre, float radius, std::uint16_t flags,
			const std::function<bool(const segment_hit&)>& accept = {}, bool no_contact_too = false) const;

		// The nearest marked surface (collide flags 0x8000 and one of 0x1F88) a sphere moving from
		// `start` to `end` touches from its front. It doesn't stop the sphere: the touch is only
		// reported (0x43EEC0). The planes under the pits, 0x8200, are deadly this way.
		std::optional<segment_hit> mark_touched(const std::array<float, 3>& start, const std::array<float, 3>& end, float radius) const;

	private:
		// The triangles of the cell (x, y) lies in, or an empty list.
		const std::vector<std::uint32_t>& under(float x, float y) const;

		static constexpr float cell = 4.0f;
		struct geometry
		{
			std::vector<collision_triangle> triangles;
			std::map<std::pair<int, int>, std::vector<std::uint32_t>> cells;
		};
		std::shared_ptr<const geometry> m_geometry = std::make_shared<geometry>();
		std::vector<std::uint32_t> m_sectors; // empty: unrestricted (tools and synthetic worlds)
		bool accepts(const collision_triangle& triangle, std::uint32_t ignored_objects = 0) const;
		const live_memory* m_scenery_memory = nullptr;
		bool m_actor_geometry = false;
	};

	class interpreter;
	// The supporting actor's placement when the rider last moved. Kept separately from scene
	// links because our actors store world transforms directly (the exe reparents at 0x43D950).
	struct moving_support
	{
		std::uint32_t actor = 0;
		affine placement;
	};
	struct camera_ray_shape
	{
		affine to_local;
		vec3 low{}, high{}; // a box's corners, or a sphere's centre in low
		float radius = 0;

		bool intersects(const vec3& start, const vec3& end) const;
	};

	struct camera_actor_collision
	{
		std::vector<collision_triangle> triangles;
		std::vector<camera_ray_shape> shapes;
	};

	// One actor's surfaces in world space, kept until it moves, changes state or frame, or switches
	// zones: every mover that collides asks for them each tick, and posing them each time halved
	// the frame rate.
	struct actor_surfaces
	{
		affine placement;
		std::uint32_t state = 0, objects = 0, zones = 0, group = 0, modes = 0;
		std::uint16_t frame = 0;
		bool animated_parts = false;
		std::uint32_t sector = 0;
		std::vector<collision_triangle> triangles;
		std::vector<camera_ray_shape> ray_shapes;
		std::vector<std::size_t> ray_triangles;
		vec3 low{}, high{}; // the triangles' bounds
	};
	// Each actor's surfaces, and which actors have any: looked for once per tick, since only a few
	// (cages, the trapdoor) do, then only those are checked for each mover.
	struct actor_surface_cache
	{
		std::map<std::uint32_t, actor_surfaces> actors;
		std::vector<std::uint32_t> owners;
		std::optional<std::uint32_t> clock; // the tick owners was found in
	};
	// Live kind-3 zones and posed physical parts, excluding the mover itself (0x494420). Actors
	// whose surfaces are further than `reach` from the mover are left out.
	constexpr float actor_surface_reach = 10.0f;
	std::vector<collision_triangle> actor_collision_triangles(interpreter& vm, std::uint32_t mover, const vec3* target = nullptr,
		bool script = false, const vec3* start = nullptr);
	camera_actor_collision camera_actor_geometry(interpreter& vm, std::uint32_t camera,
		std::span<const std::uint32_t> sectors);
	// One tick of an actor's mechanics (0x431AD0, docs/formats/dynamics.md): the speeds the scripts
	// set and gravity give a target position, the floor stops it, and the result becomes the speed
	// the scripts read back (dynamics base +0x3C) and the contact word they test (conditions 27..32).
	// Procedure 80 (0x467770): reinstall the current state mechanics, even unchanged.
	void reinstall_state_mechanics(live_memory& memory, std::uint32_t actor, std::uint32_t state = 0);
	// 0x412F20 -> 0x435B70/0x435AC0: clear live motion at a world reset.
	void reset_dynamics(live_memory& memory, std::uint32_t actor);
	void move_actor(live_memory& memory, std::uint32_t super_object, std::uint32_t actor, double ms, const world_collision& world, interpreter* vm = nullptr);
}
