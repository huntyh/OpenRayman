#include <openrayman/game/mechanics.h>
#include <openrayman/game/animation_player.h>
#include <openrayman/game/profiler.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <format>
#include <fstream>
#include <vector>

namespace openrayman::game
{
	namespace
	{
		constexpr surface_flags climbable_wall = 0x40;
		// The dynamics base ([[actor+8]], 0x419B90).
		namespace base
		{
			constexpr std::uint32_t flags = 0x08, end_flags = 0x0C, gravity = 0x10;
			constexpr std::uint32_t animation_motion = 0x54;
			constexpr std::uint32_t imposed = 0x24, proposed = 0x30, speed = 0x3C, previous_position = 0x7C;
			constexpr std::uint32_t contacts = 0x150, limit = 0x178, third = 0x190;
			constexpr std::uint32_t size = 0x1A8;
		}
		// Flags at base +8.
		constexpr std::uint32_t has_animation_motion = 0x1, has_gravity = 0x4, resolver_439730 = 0x10, has_limit = 0x200, has_inertia = 0x400;
		constexpr std::uint32_t uses_imposed = 0xE0000, uses_proposed = 0x700000, uses_third = 0x3800000;
		// The resolvers 0x439730, 0x431A10, 0x43A260 (0x10, 0x20, 0x40) and Rayman's mechanics, which has
		// none of them but 0x2 (what resolves his is still to read).
		constexpr std::uint32_t collides = 0x2 | 0x10 | 0x20 | 0x40;
		constexpr std::uint32_t kept_after_tick = 0x5C003FFF;  // 0x4327D9
		constexpr std::uint32_t no_gravity = 0x8000;            // at base +0xC
		// The contact block (base +0x150, 0x16C bytes): +0 this tick's word, +4 the word scripts read.
		constexpr std::uint32_t contacts_size = 0x16C;
		constexpr std::uint32_t on_ground = 0x1;
		constexpr std::uint32_t in_water = 0x40;   // slot 4 (0x43F940)
		constexpr std::uint32_t against_wall = 0x4; // slot 2 (condition 28)
		constexpr std::uint32_t against_ceiling = 0x10; // slot 5 (condition 64)
		constexpr std::uint32_t water_slot = 4, wall_slot = 2, ceiling_slot = 5;
		// After the two words come six 0x28-byte contact slots (0 the tick's first contact, 1 ground,
		// 2 wall, 3 the primary contact, 4 water, 5). An entry holds its surface's outward unit
		// normal at +4, the point it was touched at +0x10 and the surface's game material at +0x20
		// (0x43F940, 0x479260).
		constexpr std::uint32_t slots_at = 0x08, slot_size = 0x28;
		constexpr std::uint32_t slot_normal = 0x04, slot_point = 0x10, slot_material = 0x20;
		// +0x1C is the actor's own zone that touched (its game material): conditions 34..37 test its
		// collide flags (0x48A4F0).
		constexpr std::uint32_t slot_own = 0x1C;
		constexpr std::uint16_t ledge_probe = 0x8, grabbable = 0x4; // collide flags
		// How far a grounded actor follows the floor down (slopes, steps) instead of falling, and how
		// far up it climbs onto one. Ours: the exe works with the actor's collision spheres.
		constexpr float follow_down = 0.3f, climb_up = 0.5f, foot_radius = 0.5f;
		// Vertical extent of water immersion and of clearance in the wall-hold resolver.
		constexpr float body_height = 1.8f;
		// How high a ceiling stops a jump: the top of Rayman's ears. The body (1.8) let the ears
		// through the Learn_10 bridge, which the game never does (user, 2026-11-02); tuned by eye.
		constexpr float head_height = 2.2f;
		// How far below an overhead vine Rayman hangs (behaviours 30/31): the real game holds
		// 2.335..2.353 between his origin and the vine's contact point (r2live, Learn_30, 2026-11-23).
		// 2.2 put his hand nearly fully into the vines (user).
		constexpr float hang_height = 2.34f;
		constexpr float wall_touch = 0.05f; // how near a wall counts as touching it
		constexpr float grip_height = 0.9f, grip_reach = 0.45f;
		// Rayman must face a vine to report it as his wall: the cosine between its normal and his back
		// (+Y; forward is -Y). The real game's grabs on the Learn_31 tree vine all came at 0.51 or more
		// (H:/r2export/live/vine_jump/real.txt): its wall zones sit at his front, so the vine behind him
		// after a jump-off isn't touched. Ours tests a sphere round his middle (user, 2026-11-25).
		constexpr float vine_facing = 0.4f;
		constexpr float floor_normal = 0.5f; // cos 60°, the support limit of 0x43A260

		using vec = std::array<float, 3>;

		// Height and footprint queries for the separate wall-hold resolver.
		std::vector<vec> height_slice(const collision_triangle& t, float bottom, float top)
		{
			std::vector<vec> poly(t.corners.begin(), t.corners.end());
			auto clip = [&](float level, bool keep_above) {
				std::vector<vec> out;
				for(std::size_t i = 0; i < poly.size(); i++)
				{
					const vec &a = poly[i], &b = poly[(i + 1) % poly.size()];
					bool a_in = keep_above ? a[2] >= level : a[2] <= level;
					bool b_in = keep_above ? b[2] >= level : b[2] <= level;
					if(a_in)
						out.push_back(a);
					if(a_in != b_in)
					{
						float f = (level - a[2]) / (b[2] - a[2]);
						out.push_back({ a[0] + (b[0] - a[0]) * f, a[1] + (b[1] - a[1]) * f, level });
					}
				}
				poly = std::move(out);
			};
			clip(bottom, true);
			if(!poly.empty())
				clip(top, false);
			return poly;
		}

		// The point of a convex polygon's ground-plane footprint nearest (x, y): (x, y) itself when
		// that is inside it, otherwise the nearest point of its edges.
		void closest_in_footprint(const std::vector<vec>& poly, float x, float y, float& px, float& py)
		{
			bool positive = false, negative = false;
			for(std::size_t i = 0; i < poly.size(); i++)
			{
				const vec &a = poly[i], &b = poly[(i + 1) % poly.size()];
				float side = (b[0] - a[0]) * (y - a[1]) - (b[1] - a[1]) * (x - a[0]);
				positive |= side > 0;
				negative |= side < 0;
			}
			// A slice with no area (the band only grazes a corner or an edge of the triangle: a point
			// or a line) has every side test at zero, which would pass for "inside". It can't hold the
			// axis; take the nearest point instead. Otherwise a wall touching the band at its top corner
			// pushed Rayman by its normal on every pass as he fell past it (#73, the Learn_10 trapdoor).
			float area = 0;
			for(std::size_t i = 0; i < poly.size(); i++)
			{
				const vec &a = poly[i], &b = poly[(i + 1) % poly.size()];
				area += a[0] * b[1] - b[0] * a[1];
			}
			if(poly.size() >= 3 && std::abs(area) > 1e-6f && !(positive && negative))
			{
				px = x;
				py = y;
				return;
			}
			float d_min = 0;
			for(std::size_t i = 0; i < poly.size(); i++)
			{
				const vec &a = poly[i], &b = poly[(i + 1) % poly.size()];
				float ex = b[0] - a[0], ey = b[1] - a[1];
				float len = ex * ex + ey * ey;
				float f = len > 0 ? std::clamp(((x - a[0]) * ex + (y - a[1]) * ey) / len, 0.0f, 1.0f) : 0.0f;
				float cx = a[0] + ex * f, cy = a[1] + ey * f;
				float d = (cx - x) * (cx - x) + (cy - y) * (cy - y);
				if(i == 0 || d < d_min)
				{
					d_min = d;
					px = cx;
					py = cy;
				}
			}
		}

		// The highest (or lowest) of `candidates` that `accepts` allows under (x, y), with its height in
		// [bottom, top]: barycentric coordinates on the ground plane, then the height of the plane
		// there (shared by floor_at, ceiling_at and water_at).
		template<typename Accept>
		std::optional<world_collision::surface_hit> highest_surface(const std::vector<collision_triangle>& triangles,
			const std::vector<std::uint32_t>& candidates, float x, float y, float top, float bottom, Accept accepts, bool lowest = false, bool actors = false)
		{
			std::optional<world_collision::surface_hit> best;
			for(std::uint32_t i : candidates)
			{
				const collision_triangle& t = triangles[i];
				if(!accepts(t))
					continue;
				const vec3 &a = t.corners[0], &b = t.corners[1], &c = t.corners[2];
				float d = (b[1] - c[1]) * (a[0] - c[0]) + (c[0] - b[0]) * (a[1] - c[1]);
				if(std::abs(d) < 1e-8f)
					continue;
				float u = ((b[1] - c[1]) * (x - c[0]) + (c[0] - b[0]) * (y - c[1])) / d;
				float v = ((c[1] - a[1]) * (x - c[0]) + (a[0] - c[0]) * (y - c[1])) / d;
				float w = 1 - u - v;
				if(u < -1e-5f || v < -1e-5f || w < -1e-5f)
					continue;
				float z = u * a[2] + v * b[2] + w * c[2];
				if(z <= top && z >= bottom && (!best || (lowest ? z < best->height : z > best->height)))
					best = world_collision::surface_hit{ z, t.material, t.normal, actors ? std::uint32_t(t.node) : 0 };
			}
			return best;
		}

		// A mechanics (state +0x24): u32 kind at +0, flags at +4, gravity +8, slope +0x14 and, for
		// actors whose base allows it, a few more values. 0x435DF0 installs it at base +4 and, for
		// kind 1, copies it into the base (0x435B80).
		constexpr std::uint32_t state_mechanics = 0x24, current_mechanics = 0x04;

		void set_bit(live_memory& m, std::uint32_t at, std::uint32_t bit, bool on)
		{
			std::uint32_t v = m.u32(at);
			m.write<std::uint32_t>(at, on ? v | bit : v & ~bit);
		}

		void install_mechanics(live_memory& m, std::uint32_t b, std::uint32_t mech)
		{
			if(m.u32(mech) == 1)
			{
				std::uint32_t from = m.u32(mech + 4);
				// Bits 0x1..0x40 keep their place in base +8; the others move.
				for(std::uint32_t bit = 0x1; bit <= 0x40; bit <<= 1)
					set_bit(m, b + base::flags, bit, from & bit);
				for(std::uint32_t i = 0; i < 7; i++)
					set_bit(m, b + base::flags, 0x80u << i, from & (0x200u << i));
				set_bit(m, b + base::end_flags, 0x100, from & 0x80);
				set_bit(m, b + base::end_flags, 0x200, from & 0x100);
				set_bit(m, b + base::end_flags, 0x100000, from & 0x20000);
				m.write<float>(b + base::gravity, m.f32(mech + 8));
				float slope = m.f32(mech + 0x14);
				m.write<float>(b + 0x14, slope);
				m.write<float>(b + 0x18, std::sqrt(1.0f / (slope * slope + 1.0f)));
				std::uint32_t end = (m.u32(b + base::end_flags) & 0xFDDFFFFFu) | 0x10;
				m.write<std::uint32_t>(b + base::end_flags, end);
				if(end & 2)
				{
					m.write<std::uint32_t>(b + 0x1C, m.u32(mech + 0x0C));
					m.write<std::uint32_t>(b + 0x20, m.u32(mech + 0x10));
					for(std::uint32_t k = 0; k < 12; k += 4)
					{
						m.write<std::uint32_t>(b + 0x154 + k, m.u32(mech + 0x18 + k));
						m.write<std::uint32_t>(b + base::limit + k, m.u32(mech + 0x30 + k));
						m.write<std::uint32_t>(b + 0x1A8 + k, m.u32(b + 0xD4 + k));
					}
				}
				else if(end & 4)
					for(std::uint32_t k = 0; k < 12; k += 4)
						m.write<std::uint32_t>(b + 0x1DC + k, m.u32(mech + 0x24 + k));
			}
			m.write<std::uint32_t>(b + current_mechanics, mech);
		}

		vec read_vec(const live_memory& m, std::uint32_t at)
		{
			return { m.f32(at), m.f32(at + 4), m.f32(at + 8) };
		}

		void write_vec(live_memory& m, std::uint32_t at, const vec& v)
		{
			for(int i = 0; i < 3; i++)
				m.write<float>(at + std::uint32_t(i) * 4, v[std::size_t(i)]);
		}
	}

	world_collision::world_collision(std::vector<collision_triangle> triangles, bool actor_geometry)
		: m_actor_geometry(actor_geometry)
	{
		auto storage = std::make_shared<geometry>();
		storage->triangles = std::move(triangles);
		for(std::uint32_t i = 0; i < storage->triangles.size(); i++)
		{
			const collision_triangle& t = storage->triangles[i];
			float lo[2], hi[2];
			for(int a = 0; a < 2; a++)
			{
				lo[a] = std::min({ t.corners[0][a], t.corners[1][a], t.corners[2][a] });
				hi[a] = std::max({ t.corners[0][a], t.corners[1][a], t.corners[2][a] });
			}
			for(int x = int(std::floor(lo[0] / cell)); x <= int(std::floor(hi[0] / cell)); x++)
				for(int y = int(std::floor(lo[1] / cell)); y <= int(std::floor(hi[1] / cell)); y++)
					storage->cells[{ x, y }].push_back(i);
		}
		m_geometry = std::move(storage);
	}

	world_collision world_collision::in_sectors(std::span<const std::uint32_t> sectors) const
	{
		auto view = *this;
		view.m_sectors.assign(sectors.begin(), sectors.end());
		return view;
	}

	world_collision::world_collision(std::vector<collision_triangle> triangles, const live_memory& memory)
		: world_collision(std::move(triangles))
	{
		m_scenery_memory = &memory;
	}

	bool world_collision::accepts(const collision_triangle& triangle, std::uint32_t ignored_objects) const
	{
		if(triangle.sector && !m_sectors.empty() && std::ranges::find(m_sectors, triangle.sector) == m_sectors.end())
			return false;
		if(!m_scenery_memory || !triangle.scenery)
			return !(triangle.object_flags & ignored_objects);
		// Procedure 311 edits the live super object. Read the branch flags so the next
		// query sees the script change, including a wall that was disabled in the level file.
		auto& m = *m_scenery_memory;
		for(auto so = triangle.scenery; so && m.contains(so, 0x34); so = m.u32(so + 0x1C))
		{
			const auto flags = m.u32(so + 0x30);
			if(flags & ignored_objects) return false;
			if((flags & 1) && (so == triangle.scenery || !(flags & 0x200)))
				return false;
		}
		return true;
	}

	std::optional<world_collision::surface_hit> world_collision::floor_at(float x, float y, float top, float bottom) const
	{
		return highest_surface(m_geometry->triangles, under(x, y), x, y, top, bottom, [this](const collision_triangle& t) {
			return accepts(t) && t.normal[2] >= floor_normal && !(t.flags & surface::no_contact); // walls, water, 0x8000
		}, false, m_actor_geometry);
	}

	std::optional<world_collision::surface_hit> world_collision::ceiling_at(float x, float y, float top, float bottom) const
	{
		return highest_surface(m_geometry->triangles, under(x, y), x, y, top, bottom, [this](const collision_triangle& t) {
			return accepts(t) && t.normal[2] <= -floor_normal && !(t.flags & surface::no_contact);
		}, true, m_actor_geometry); // with the owner, as floor_at: a ceiling on an actor reports it (slot +0x24)
	}

	std::optional<world_collision::segment_hit> world_collision::first_hit(const std::array<float, 3>& start, const std::array<float, 3>& end,
		std::uint16_t any_of, bool script, std::uint32_t ignored_objects, bool visibility) const
	{
		// Every eligible triangle the segment crosses (Moller-Trumbore, both faces), keeping the
		// nearest. Only the triangles in the grid cells under the segment's box are tried: the
		// camera's obstacle search casts up to 96 of these a tick, and trying the whole level each
		// time ran the game at 3 fps whenever the camera lost sight of Rayman.
		const vec d = { end[0] - start[0], end[1] - start[1], end[2] - start[2] };
		std::vector<std::uint32_t> tried;
		const int x0 = int(std::floor(std::min(start[0], end[0]) / cell)), x1 = int(std::floor(std::max(start[0], end[0]) / cell));
		const int y0 = int(std::floor(std::min(start[1], end[1]) / cell)), y1 = int(std::floor(std::max(start[1], end[1]) / cell));
		for(int x = x0; x <= x1; x++)
			for(int y = y0; y <= y1; y++)
				if(auto found = m_geometry->cells.find({ x, y }); found != m_geometry->cells.end())
					tried.insert(tried.end(), found->second.begin(), found->second.end());
		std::sort(tried.begin(), tried.end());
		tried.erase(std::unique(tried.begin(), tried.end()), tried.end());
		std::optional<segment_hit> best;
		float nearest = 1.0f;
		for(std::uint32_t i : tried)
		{
			const collision_triangle& t = m_geometry->triangles[i];
			// Ordinary casts ignore water; a flag-filtered cast can explicitly request it.
			if(((!script || visibility) && (t.flags & surface::no_contact & ~any_of)) ||
				(any_of && !(t.flags & any_of)) || !accepts(t, ignored_objects))
				continue;
			if((script || visibility) && d[0] * t.normal[0] + d[1] * t.normal[1] + d[2] * t.normal[2] >= 0)
				continue;
			const vec e1 = { t.corners[1][0] - t.corners[0][0], t.corners[1][1] - t.corners[0][1], t.corners[1][2] - t.corners[0][2] };
			const vec e2 = { t.corners[2][0] - t.corners[0][0], t.corners[2][1] - t.corners[0][1], t.corners[2][2] - t.corners[0][2] };
			const vec p = { d[1] * e2[2] - d[2] * e2[1], d[2] * e2[0] - d[0] * e2[2], d[0] * e2[1] - d[1] * e2[0] };
			const float det = e1[0] * p[0] + e1[1] * p[1] + e1[2] * p[2];
			if(std::abs(det) < 1e-9f)
				continue;
			const vec s = { start[0] - t.corners[0][0], start[1] - t.corners[0][1], start[2] - t.corners[0][2] };
			const float u = (s[0] * p[0] + s[1] * p[1] + s[2] * p[2]) / det;
			if(u < 0.0f || u > 1.0f)
				continue;
			const vec q = { s[1] * e1[2] - s[2] * e1[1], s[2] * e1[0] - s[0] * e1[2], s[0] * e1[1] - s[1] * e1[0] };
			const float v = (d[0] * q[0] + d[1] * q[1] + d[2] * q[2]) / det;
			if(v < 0.0f || u + v > 1.0f)
				continue;
			const float along = (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]) / det;
			if(along < 0.0f || along > nearest || (script && (along <= 0.0f || along >= 1.0f)))
				continue;
			nearest = along;
			best = segment_hit{ { start[0] + d[0] * along, start[1] + d[1] * along, start[2] + d[2] * along }, t.normal, t.material };
		}
		return best;
	}

	namespace
	{
		vec vsub(const vec& a, const vec& b) { return { a[0] - b[0], a[1] - b[1], a[2] - b[2] }; }
		vec vadd(const vec& a, const vec& b) { return { a[0] + b[0], a[1] + b[1], a[2] + b[2] }; }
		vec vmul(const vec& a, float f) { return { a[0] * f, a[1] * f, a[2] * f }; }
		float vdot(const vec& a, const vec& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
		vec vcross(const vec& a, const vec& b) { return { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] }; }
		float vlen(const vec& a) { return std::sqrt(vdot(a, a)); }

		std::optional<affine> inverse_frame(const affine& a)
		{
			vec columns[3];
			for(int c = 0; c < 3; c++) columns[c] = { a.m[0][c], a.m[1][c], a.m[2][c] };
			const float determinant = vdot(columns[0], vcross(columns[1], columns[2]));
			if(std::abs(determinant) < 1e-8f) return std::nullopt;
			affine inverse;
			for(int r = 0; r < 3; r++)
			{
				vec row = vmul(vcross(columns[(r + 1) % 3], columns[(r + 2) % 3]), 1 / determinant);
				for(int c = 0; c < 3; c++) inverse.m[r][c] = row[std::size_t(c)];
				inverse.m[r][3] = -vdot(row, { a.m[0][3], a.m[1][3], a.m[2][3] });
			}
			return inverse;
		}

		// The point of a triangle nearest to p (by its regions: corners, edges, face).
		vec closest_on_triangle(const vec& p, const vec& a, const vec& b, const vec& c, bool* face = nullptr)
		{
			if(face) *face = false;
			vec ab = vsub(b, a), ac = vsub(c, a), ap = vsub(p, a);
			float d1 = vdot(ab, ap), d2 = vdot(ac, ap);
			if(d1 <= 0 && d2 <= 0)
				return a;
			vec bp = vsub(p, b);
			float d3 = vdot(ab, bp), d4 = vdot(ac, bp);
			if(d3 >= 0 && d4 <= d3)
				return b;
			float vc = d1 * d4 - d3 * d2;
			if(vc <= 0 && d1 >= 0 && d3 <= 0)
				return vadd(a, vmul(ab, d1 / (d1 - d3)));
			vec cp = vsub(p, c);
			float d5 = vdot(ab, cp), d6 = vdot(ac, cp);
			if(d6 >= 0 && d5 <= d6)
				return c;
			float vb = d5 * d2 - d1 * d6;
			if(vb <= 0 && d2 >= 0 && d6 <= 0)
				return vadd(a, vmul(ac, d2 / (d2 - d6)));
			float va = d3 * d6 - d5 * d4;
			if(va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0)
				return vadd(b, vmul(vsub(c, b), (d4 - d3) / ((d4 - d3) + (d5 - d6))));
			if(face) *face = true;
			float denom = 1.0f / (va + vb + vc);
			return vadd(a, vadd(vmul(ab, vb * denom), vmul(ac, vc * denom)));
		}
	}

	std::optional<world_collision::sweep_hit> world_collision::sweep_sphere(const vec& start, const vec& end, float radius,
		float min_normal_z) const
	{
		if(radius < 0 || !std::isfinite(radius)) return std::nullopt;
		const vec d = vsub(end, start);
		const float length2 = vdot(d, d);
		if(length2 < 1e-14f) return std::nullopt;
		std::vector<std::uint32_t> near;
		for(int x = int(std::floor((std::min(start[0], end[0]) - radius) / cell));
			x <= int(std::floor((std::max(start[0], end[0]) + radius) / cell)); x++)
			for(int y = int(std::floor((std::min(start[1], end[1]) - radius) / cell));
				y <= int(std::floor((std::max(start[1], end[1]) + radius) / cell)); y++)
				if(auto it = m_geometry->cells.find({ x, y }); it != m_geometry->cells.end())
					near.insert(near.end(), it->second.begin(), it->second.end());
		std::ranges::sort(near);
		near.erase(std::unique(near.begin(), near.end()), near.end());
		std::optional<sweep_hit> best;
		float nearest = 1;
		for(auto i : near)
		{
			const auto& t = m_geometry->triangles[i];
			if(t.normal[2] < min_normal_z || !accepts(t) || (t.flags & surface::no_contact)) continue;
			// Reject triangles outside the vertical swept bounds before the narrow phase.
			if(std::min({ t.corners[0][2], t.corners[1][2], t.corners[2][2] }) > std::max(start[2], end[2]) + radius ||
				std::max({ t.corners[0][2], t.corners[1][2], t.corners[2][2] }) < std::min(start[2], end[2]) - radius) continue;
			const float distance = vdot(vsub(start, t.corners[0]), t.normal);
			if(distance < -1e-5f) continue;
			const float into = vdot(d, t.normal);
			// Skip only triangles the sphere moves away from (their edge contacts would carry a face
			// normal pointing along the move: the #208 barrel leaving a wall). A sphere moving parallel
			// to a face still meets its edges and corners: a sideways step into a floor's edge, a fall
			// onto a wall's top (Gemini review of feb7dc8, 2026-12-03). 0x437520's own cut-off is 45
			// degrees (0x49C768) with further tests not ported; 45 here let the #208 barrel snag again.
			if(into > 1e-7f) continue;
			// 0x49AA20 stores the triangle's face normal on edge/vertex contacts too (0x49AE03..0x49AE55
			// for swept edges), so 0x43F510 classifies them by the face normal; 0x43FF20 separately
			// uses the radial (centre - point) outward vector for the 10-degree edge-slip test.
			auto contact = [&](float f, const vec& q, vec radial, bool is_edge) {
				if(f < 0 || f > nearest || (best && f == nearest && !best->edge && is_edge)) return;
				float l = vlen(radial);
				vec outward = l > 1e-6f ? vmul(radial, 1 / l) : t.normal;
				if(outward[2] < min_normal_z || vdot(d, outward) >= -1e-7f) return; // touching while leaving is free
				// Sliding along a face, its far edge is met exactly tangentially as the centre passes
				// over it (Rayman running over the Jail_20 chute's lip): rounding must not turn that
				// graze into a stop. Only an edge the move really heads into counts there.
				if(is_edge && into > -1e-7f && vdot(d, outward) > -0.05f * vlen(d)) return;
				nearest = f;
				best = sweep_hit{ { q, t.normal, t.material }, f, m_actor_geometry ? std::uint32_t(t.node) : 0, is_edge, outward };
			};
			bool start_face = false;
			vec q = closest_on_triangle(start, t.corners[0], t.corners[1], t.corners[2], &start_face);
			if(vdot(vsub(start, q), vsub(start, q)) <= radius * radius)
				contact(0, q, start_face ? t.normal : vsub(start, q), !start_face);
			if(into < -1e-7f)
			{
				float f = (radius - distance) / into;
				if(f >= 0 && f <= nearest)
				{
					vec p = vsub(vadd(start, vmul(d, f)), vmul(t.normal, radius));
					// p lies on the plane by construction: inside the face is the test. The distance alone
					// failed far from the origin (float rounding puts p 1e-5..1e-4 off the plane at
					// coordinates of a few hundred), and the edges don't catch an interior hit: tunnelling.
					bool on_face = false;
					q = closest_on_triangle(p, t.corners[0], t.corners[1], t.corners[2], &on_face);
					if(on_face || vdot(vsub(p, q), vsub(p, q)) < 1e-10f) contact(f, q, t.normal, false);
				}
			}
			if(radius == 0) continue;
			// Solve distance to each vertex and each edge's infinite line, retaining an edge
			// root only when the closest point lies inside that edge. No distance-based substeps.
			auto root = [&](const vec& offset, const vec& velocity) -> std::optional<float> {
				const double a = vdot(velocity, velocity), b = vdot(offset, velocity);
				const double c = double(vdot(offset, offset)) - double(radius) * radius;
				const double disc = b * b - a * c;
				if(a <= 1e-14 || b >= 0 || disc < 0) return std::nullopt;
				return float((-b - std::sqrt(disc)) / a);
			};
			for(int edge = 0; edge < 3; edge++)
			{
				const vec a = t.corners[std::size_t(edge)], e = vsub(t.corners[std::size_t((edge + 1) % 3)], a);
				const vec offset = vsub(start, a);
				if(auto f = root(offset, d)) contact(*f, a, vsub(vadd(start, vmul(d, *f)), a), true);
				float ee = vdot(e, e);
				if(ee < 1e-12f) continue;
				if(auto f = root(vsub(offset, vmul(e, vdot(offset, e) / ee)), vsub(d, vmul(e, vdot(d, e) / ee))))
				{
					vec centre = vadd(start, vmul(d, *f));
					float along = vdot(vsub(centre, a), e) / ee;
					if(along >= 0 && along <= 1)
					{
						q = vadd(a, vmul(e, along));
						contact(*f, q, vsub(centre, q), true);
					}
				}
			}
		}
		return best;
	}

	std::optional<world_collision::segment_hit> world_collision::mark_touched(const vec& start, const vec& end, float radius) const
	{
		std::optional<segment_hit> best;
		float nearest = 2;
		for(int x = int(std::floor((std::min(start[0], end[0]) - radius) / cell)); x <= int(std::floor((std::max(start[0], end[0]) + radius) / cell)); x++)
			for(int y = int(std::floor((std::min(start[1], end[1]) - radius) / cell)); y <= int(std::floor((std::max(start[1], end[1]) + radius) / cell)); y++)
				for(auto found = m_geometry->cells.find({ x, y }); found != m_geometry->cells.end(); found = m_geometry->cells.end())
					for(std::uint32_t i : found->second)
					{
						const collision_triangle& t = m_geometry->triangles[i];
						// 0x40 and 0x20 make it solid or not by the actor's own flags instead.
						if(!(t.flags & surface::skip) || (t.flags & (surface::water | 0x60)) || !(t.flags & surface::marks) || !accepts(t)) continue;
						const float before = vdot(vsub(start, t.corners[0]), t.normal), after = vdot(vsub(end, t.corners[0]), t.normal);
						if(before < 0 || after > radius) continue; // behind it, or not there yet
						// Where the sphere first reaches the plane (at once if it already does).
						const float f = before <= radius ? 0.0f : (before - radius) / (before - after);
						const vec centre = vadd(start, vmul(vsub(end, start), f));
						const vec q = closest_on_triangle(centre, t.corners[0], t.corners[1], t.corners[2]);
						if(f >= nearest || vlen(vsub(centre, q)) > radius + 1e-3f) continue;
						nearest = f;
						best = segment_hit{ q, t.normal, t.material };
					}
		return best;
	}

	std::optional<world_collision::segment_hit> world_collision::sphere_touch(const std::array<float, 3>& centre, float radius, std::uint16_t flags, const std::function<bool(const segment_hit&)>& accept, bool no_contact_too) const
	{
		std::optional<segment_hit> best;
		float nearest = radius;
		for(int x = int(std::floor((centre[0] - radius) / cell)); x <= int(std::floor((centre[0] + radius) / cell)); x++)
			for(int y = int(std::floor((centre[1] - radius) / cell)); y <= int(std::floor((centre[1] + radius) / cell)); y++)
			{
				auto it = m_geometry->cells.find({ x, y });
				if(it == m_geometry->cells.end())
					continue;
				for(std::uint32_t i : it->second)
				{
					const collision_triangle& t = m_geometry->triangles[i];
					if(!accepts(t) || (t.flags & flags) != flags || ((t.flags & surface::no_contact) && !no_contact_too))
						continue;
					vec q = closest_on_triangle(centre, t.corners[0], t.corners[1], t.corners[2]);
					// Surfaces are one-sided: only a sphere on the front of one touches it, so a probe
					// coming at a ledge's top from below (Rayman jumping past it) doesn't grab.
					if(vdot(vsub(centre, q), t.normal) <= 0)
						continue;
					float l = vlen(vsub(centre, q));
					if(l <= nearest && (!accept || accept(segment_hit{ q, t.normal, t.material })))
					{
						nearest = l;
						best = segment_hit{ q, t.normal, t.material };
					}
				}
			}
		return best;
	}

	std::array<float, 3> world_collision::slide_sphere(const std::array<float, 3>& start, const std::array<float, 3>& end, float radius,
		std::array<float, 3>* first_normal, bool* wedged) const
	{
		if(first_normal) *first_normal = {};
		if(wedged) *wedged = false;
		if(m_geometry->triangles.empty() || radius <= 0)
			return end;
		// The solid triangles near the whole movement.
		std::vector<std::uint32_t> near;
		{
			float lo[2], hi[2];
			for(int a = 0; a < 2; a++)
			{
				lo[a] = std::min(start[a], end[a]) - radius;
				hi[a] = std::max(start[a], end[a]) + radius;
			}
			for(int x = int(std::floor(lo[0] / cell)); x <= int(std::floor(hi[0] / cell)); x++)
				for(int y = int(std::floor(lo[1] / cell)); y <= int(std::floor(hi[1] / cell)); y++)
					if(auto it = m_geometry->cells.find({ x, y }); it != m_geometry->cells.end())
						near.insert(near.end(), it->second.begin(), it->second.end());
			std::ranges::sort(near);
			near.erase(std::unique(near.begin(), near.end()), near.end());
			std::erase_if(near, [&](std::uint32_t i) { return !accepts(m_geometry->triangles[i]) || (m_geometry->triangles[i].flags & surface::no_contact) != 0; });
		}
		if(near.empty())
			return end;
		// The deepest overlap of the sphere at p: how far it is inside, and the way out.
		auto overlap = [&](const vec& p, vec& out) {
			float deepest = 0;
			for(std::uint32_t i : near)
			{
				const collision_triangle& t = m_geometry->triangles[i];
				vec q = closest_on_triangle(p, t.corners[0], t.corners[1], t.corners[2]);
				vec d = vsub(p, q);
				float l = vlen(d);
				if(l < radius && radius - l > deepest)
				{
					deepest = radius - l;
					out = l > 1e-5f ? vmul(d, 1.0f / l) : t.normal;
				}
			}
			return deepest;
		};
		constexpr float margin = 0.02f; // 0x49C71C / 0x49C724
		// The clearance is not a minimum movement: rejecting small steps can keep the camera's
		// acceleration at zero after it stops at a wall.
		constexpr float epsilon = 1e-6f;
		vec pos = start;
		vec normal{};
		if(float depth = overlap(pos, normal); depth > 0)
		{
			if(first_normal) *first_normal = normal;
			pos = vadd(pos, vmul(normal, depth + margin));
		}
		vec target = end;
		const vec first = vsub(end, start);
		const float first_length = vlen(first);
		std::array<vec, 5> normals{};
		for(int hit = 0; hit < 5; hit++)
		{
			vec move = vsub(target, pos);
			float length = vlen(move);
			if(length < epsilon)
				break;
			// The first point along the move where the sphere touches something: steps no longer
			// than a quarter of the radius, then halving.
			float step = std::max(radius * 0.25f, 0.01f);
			int steps = int(std::ceil(length / step));
			float free = 1, blocked = -1;
			for(int i = 1; i <= steps; i++)
			{
				float f = float(i) / float(steps);
				if(overlap(vadd(pos, vmul(move, f)), normal) > 0)
				{
					blocked = f;
					free = float(i - 1) / float(steps);
					break;
				}
			}
			if(blocked < 0)
			{
				pos = target;
				break;
			}
			for(int i = 0; i < 8; i++)
			{
				float mid = (free + blocked) * 0.5f;
				if(overlap(vadd(pos, vmul(move, mid)), normal) > 0)
					blocked = mid;
				else
					free = mid;
			}
			overlap(vadd(pos, vmul(move, blocked)), normal);
			if(first_normal && vlen(*first_normal) == 0) *first_normal = normal;
			// Stop 0.02 short of the surface.
			float advance = std::max(0.0f, free * length - margin);
			pos = vadd(pos, vmul(move, advance / length));
			// The rest of the movement along the surface, or along the crease with the last one.
			vec rest = vsub(target, pos);
			vec slide;
			vec last_normal = hit > 0 ? normals[hit - 1] : vec{};
			vec crease = vcross(last_normal, normal);
			// 0x434600 checks for an exact repeated normal. 0x435388 reports
			// a wedge when the repeat cannot continue along a new crease.
			if(std::find(normals.begin(), normals.begin() + hit, normal) != normals.begin() + hit &&
				vlen(crease) <= 1e-3f)
			{
				if(wedged) *wedged = true;
				break;
			}
			normals[hit] = normal;
			if(hit > 0 && vlen(crease) > 1e-3f)
			{
				crease = vmul(crease, 1.0f / vlen(crease));
				slide = vmul(crease, vdot(rest, crease));
			}
			else
				slide = vsub(rest, vmul(normal, vdot(rest, normal)));
			// A slide turned more than 150 degrees from the movement goes nowhere (0x49C720).
			float slide_length = vlen(slide);
			if(slide_length < epsilon || (first_length > epsilon && vdot(slide, first) / (slide_length * first_length) < std::cos(2.6179938f)))
				break;
			target = vadd(pos, slide);
		}
		return pos;
	}

	std::optional<world_collision::surface_hit> world_collision::water_at(float x, float y, float top, float bottom) const
	{
		// Water triangles are flat surfaces (0x4000); a steep one is a waterfall's wall, not a pond
		// (0x437E60 compares the actor's Z with the water entry's own height, 0x4B72D4).
		// 0x43EEC0 selects a water report by normal dot motion. This vertical body
		// interval represents immersion from above: use the upward face, never the
		// coincident underside. Rayman's macro 36 uses this normal to place his body
		// below the surface; reporting the underside instead places him in the air.
		return highest_surface(m_geometry->triangles, under(x, y), x, y, top, bottom, [this](const collision_triangle& t) {
			return accepts(t) && (t.flags & surface::water) && t.normal[2] >= floor_normal;
		}, false, m_actor_geometry);
	}

	const std::vector<std::uint32_t>& world_collision::under(float x, float y) const
	{
		static const std::vector<std::uint32_t> none;
		auto found = m_geometry->cells.find({ int(std::floor(x / cell)), int(std::floor(y / cell)) });
		return found == m_geometry->cells.end() ? none : found->second;
	}

	std::array<float, 2> world_collision::wall_push(const vec& centre, float radius, float bottom,
		wall_hit* contact, bool climbing) const
	{
		if(radius <= 0 || centre[2] + radius <= bottom || empty())
			return {};
		vec position = centre;
		// Gather again after each correction so a push into the next cell can find its walls.
		for(int pass = 0; pass < 3; pass++)
		{
			float nearest = radius * radius;
			vec push{};
			for(int x = int(std::floor((position[0] - radius) / cell)); x <= int(std::floor((position[0] + radius) / cell)); x++)
				for(int y = int(std::floor((position[1] - radius) / cell)); y <= int(std::floor((position[1] + radius) / cell)); y++)
				{
					auto found = m_geometry->cells.find({ x, y });
					if(found == m_geometry->cells.end()) continue;
					for(auto i : found->second)
					{
						const auto& t = m_geometry->triangles[i];
						if(std::abs(t.normal[2]) >= floor_normal || (t.flags & surface::no_contact))
							continue;
						const auto& [a, b, c] = t.corners;
						if(std::min({ a[2], b[2], c[2] }) >= position[2] + radius ||
							std::max({ a[2], b[2], c[2] }) < bottom ||
							std::max({ a[2], b[2], c[2] }) <= position[2] - radius || !accepts(t))
							continue;
						const float plane = vdot(vsub(position, a), t.normal);
						if(std::abs(plane) >= radius) continue;
						bool face;
						const vec local = closest_on_triangle({}, vsub(a, position), vsub(b, position),
							vsub(c, position), &face);
						const vec q = vadd(position, local);
						if(q[2] < bottom) continue;
						const vec offset = vmul(local, -1);
						const float distance2 = vdot(offset, offset);
						if(distance2 >= nearest) continue;
						// The directed face test and finite edge test are separate in the exe.
						// During a pull-up, 0x4377F0 discards the edge contact types as well.
						if(face ? plane < 0 : climbing) continue;
						const vec outward = face ? t.normal : offset;
						const float horizontal = std::hypot(outward[0], outward[1]);
						if(horizontal < 1e-6f) continue;
						// Resolve at the same Z. At an edge, keep the sphere's narrower
						// cross-section at the contact height instead of its full radius.
						const float amount = face ? (radius - plane) / horizontal :
							std::sqrt(std::max(0.0f, radius * radius - offset[2] * offset[2])) - horizontal;
						if(amount <= 0) continue;
						nearest = distance2;
						push = { outward[0] * (amount / horizontal), outward[1] * (amount / horizontal), 0 };
						if(contact)
							*contact = { q, t.normal, t.material, m_actor_geometry ? std::uint32_t(t.node) : 0 };
					}
				}
			if(contact) return { push[0], push[1] };
			const vec next = vadd(position, push);
			if(next == position) break;
			position = next;
		}
		return { position[0] - centre[0], position[1] - centre[1] };
	}

	std::array<float, 2> world_collision::wall_hold_push(float x, float y, float bottom, float top, float radius,
		wall_hit* contact, const std::array<float, 3>* held_normal) const
	{
		if(radius <= 0 || top <= bottom)
			return { 0.0f, 0.0f };
		// Every cell the cylinder covers, not only the one under its axis.
		std::vector<std::uint32_t> walls;
		for(int cx = int(std::floor((x - radius) / cell)); cx <= int(std::floor((x + radius) / cell)); cx++)
			for(int cy = int(std::floor((y - radius) / cell)); cy <= int(std::floor((y + radius) / cell)); cy++)
			{
				auto found = m_geometry->cells.find({ cx, cy });
				if(found != m_geometry->cells.end())
					walls.insert(walls.end(), found->second.begin(), found->second.end());
			}
		std::sort(walls.begin(), walls.end());
		walls.erase(std::unique(walls.begin(), walls.end()), walls.end());
		float start_x = x, start_y = y;
		float deepest = 0;
		// A few passes: pushed out of one wall, the cylinder may now be in the next.
		for(int pass = 0; pass < 3; pass++)
		{
			bool pushed = false;
			for(std::uint32_t i : walls)
			{
				const collision_triangle& t = m_geometry->triangles[i];
				if(!accepts(t) || std::abs(t.normal[2]) >= floor_normal || (t.flags & surface::no_contact))
					continue; // floors, ceilings, and water (actors swim through it) or surfaces without contact
				if(held_normal && (t.flags & climbable_wall))
					continue; // the body sphere resolves these faces, including bends in the vine
				// Bark beside the vine, facing the same way: the exe's hold resolver doesn't push off
				// it (0x49C7A4). Pushing only sideways off an overhanging one kept lifting a resting
				// Rayman 0.025 a tick (Learn_31 side vines, F10 2026-11-23).
				if(held_normal && vdot(t.normal, *held_normal) >= 0.707f)
					continue;
				std::vector<vec> slice = height_slice(t, bottom, top);
				if(slice.size() < 2)
					continue; // it doesn't meet the cylinder's height
				float px, py;
				closest_in_footprint(slice, x, y, px, py);
				// Out of the wall: from its nearest point towards the axis.
				float dx = x - px, dy = y - py;
				float d = std::sqrt(dx * dx + dy * dy);
				if(d >= radius)
					continue; // the axis is far enough from this wall
				float amount = radius - d;
				if(contact && amount > deepest)
				{
					deepest = amount;
					contact->point = closest_on_triangle({x,y,(bottom+top)*0.5f}, t.corners[0], t.corners[1], t.corners[2]);
					contact->normal = t.normal;
					contact->material = t.material;
					contact->actor = m_actor_geometry ? std::uint32_t(t.node) : 0;
				}
				if(d < 1e-6f)
				{
					// The axis is in the wall: leave the way the triangle faces.
					dx = t.normal[0];
					dy = t.normal[1];
					d = std::sqrt(dx * dx + dy * dy);
					if(d < 1e-6f)
						continue;
					amount = radius;
				}
				x += dx / d * amount;
				y += dy / d * amount;
				pushed = true;
			}
			if(!pushed)
				break;
		}
		return { x - start_x, y - start_y };
	}

	namespace
	{
		// The spheres of an actor's kind-1 zone list (collide set +8, the list the exe's sphere cast
		// gathers: 0x494290 -> 0x417870): each zone's first element when it is spheres (kind 7), its
		// first entry (radius, game material, vertex index, a word that is 5 for the zones in use and 2
		// for the others, by what the real game's contact report shows of Rayman's) and the vertex.
		struct zone_sphere
		{
			vec centre{};               // in the actor's own axes
			float radius = 0;
			std::uint32_t material = 0; // the zone's game material: its collide flags say what it is for
			bool in_use = false;
		};
		std::vector<zone_sphere> zone_spheres(const live_memory& m, std::uint32_t actor)
		{
			std::vector<zone_sphere> out;
			auto word = [&](std::uint32_t at) { return m.contains(at, 4) ? m.u32(at) : 0u; };
			std::uint32_t set = word(actor + 0x14);
			std::uint32_t head = set ? word(set + 8) : 0;
			for(std::uint32_t node = head ? word(head) : 0, i = 0; node && i < 32; node = word(node), i++)
			{
				std::uint32_t zone = word(node + 4);
				std::uint32_t vertices = zone ? word(zone) : 0;
				std::uint32_t kinds = zone ? word(zone + 0x10) : 0, data = zone ? word(zone + 0x14) : 0;
				if(!kinds || !data || !m.contains(kinds, 2) || m.read<std::int16_t>(kinds) != 7)
					continue;
				std::uint32_t entry = word(word(data));
				if(!entry || !m.contains(entry, 0x10))
					continue;
				zone_sphere z;
				z.radius = m.f32(entry);
				z.material = m.u32(entry + 4);
				z.in_use = m.u32(entry + 0xC) == 5;
				std::uint32_t at = vertices + std::uint32_t(m.read<std::uint16_t>(entry + 8)) * 12;
				if(vertices && m.contains(at, 12))
					z.centre = read_vec(m, at);
				out.push_back(z);
			}
			return out;
		}

		// A game material's collide flags (+0xC collide material, its u16 at +2; 0x42DB30, 0x42DDD0).
		std::uint16_t material_flags(const live_memory& m, std::uint32_t material)
		{
			std::uint32_t collide = material && m.contains(material + 0xC, 4) ? m.u32(material + 0xC) : 0;
			return collide && m.contains(collide + 2, 2) ? m.read<std::uint16_t>(collide + 2) : 0;
		}

		// Gather the selected kind-1 zones, independently of the legacy body/ledge probes.
		// 0x40DBD0 selects the state group unless a 2-bit script override is present.
		std::vector<zone_sphere> sweep_zones(const live_memory& m, std::uint32_t actor)
		{
			auto word = [&](std::uint32_t at) { return m.contains(at, 4) ? m.u32(at) : 0u; };
			auto half = [&](std::uint32_t at) { return m.contains(at, 2) ? m.read<std::uint16_t>(at) : std::uint16_t(0); };
			std::vector<zone_sphere> out;
			const auto set = word(actor + 0x14), head = set ? word(set + 8) : 0;
			const auto group = set ? word(set + 0x2C) : 0, modes = set ? word(set + 0x38) : 0;
			for(std::uint32_t node = word(head), index = 0; node && index < 16; node = word(node), index++)
			{
				const auto mode = (modes >> (index * 2)) & 3;
				bool active = mode == 1;
				if(mode == 0)
					for(std::uint32_t entry = word(group), n = 0; entry && n < word(group + 8); entry = word(entry), n++)
						if(half(entry + 4) == index) { active = true; break; }
				if(!active) continue;
				const auto zone = word(node + 4), vertices = word(zone), kinds = word(zone + 0x10), data = word(zone + 0x14);
				for(std::uint32_t element = 0; element < half(zone + 0x2E); element++)
				{
					if(half(kinds + element * 2) != 7) continue;
					const auto list = word(data + element * 4), entries = word(list);
					for(std::uint32_t n = 0; n < half(list + 4); n++)
					{
						const auto entry = entries + n * 12, vertex = vertices + half(entry + 8) * 12;
						if(!entries || !vertices || !m.contains(entry, 12) || !m.contains(vertex, 12)) continue;
						const auto material = word(entry + 4);
						// Ledge probes and water sensors are report-only, not blocking spheres.
						if(material_flags(m, material) & ledge_probe) continue;
						if(material_flags(m, material) == surface::water) continue;
						out.push_back({ read_vec(m, vertex), m.f32(entry), material, true });
					}
				}
			}
			return out;
		}

		// 0x43FF20's result: end flag 0x40 and, in a complex block, the horizontal direction off the
		// edge at +0x1FC, which condition 101 hands to the scripts.
		void write_edge_slip(live_memory& m, std::uint32_t b, bool edge_slip, const vec& outward)
		{
			set_bit(m, b + base::end_flags, 0x40, edge_slip);
			if(!edge_slip || !(m.u32(b + base::end_flags) & 4) || !m.contains(b + 0x1FC, 12)) return;
			const float nx = outward[0], ny = outward[1];
			const float h = std::hypot(nx, ny);
			write_vec(m, b + 0x1FC, std::abs(nx) < 0.001f && std::abs(ny) < 0.001f ? vec{} : vec{ nx / h, ny / h, 0.0f });
		}

		// 0x431AD0 (0x431960 -> 0x439660 -> 0x437E60): the swept-sphere slide/bounce resolver
		// runs whenever collision (flag 2) is on without the ground-follow (0x20), wall-hold (0x40),
		// ceiling-hang (0x10) or complex-hold (end 0x100) resolvers, and outside ledge climb (0x400000).
		bool basic_sweep_enabled(const live_memory& m, std::uint32_t b, std::uint32_t flags)
		{
			const std::uint32_t end_flags = m.u32(b + base::end_flags);
			return (flags & 2) && !(flags & 0x70) && (end_flags & 0x102) == 2 && !(end_flags & 0x400000);
		}

		bool sweep_basic_actor(live_memory& m, std::uint32_t super_object, std::uint32_t actor, std::uint32_t b, std::uint32_t transform,
			const vec& start, vec& target, vec& speed, float dt, const world_collision& world, const world_collision& actors,
			interpreter* vm, const std::array<vec, 3>& axes,
			bool* out_landed = nullptr, std::uint32_t* out_ground_actor = nullptr)
		{
			const auto zones = sweep_zones(m, actor);
			if(zones.empty() && !m.u32(actor + 0x14)) return false;

			struct sweep_result
			{
				world_collision::sweep_hit hit{};
				std::uint32_t own = 0;
				vec offset{};
				float radius = 0;
			};
			auto sweep_once = [&](const vec& from, const vec& to) -> std::optional<sweep_result> {
				std::optional<sweep_result> best;
				for(const auto& zone : zones)
				{
					vec offset{};
					for(std::uint32_t axis = 0; axis < 3; axis++)
						offset = vadd(offset, vmul(read_vec(m, transform + 0x10 + axis * 12), zone.centre[axis]));
					for(const auto* geometry : { &world, &actors })
						if(auto hit = geometry->sweep_sphere(vadd(from, offset), vadd(to, offset), zone.radius);
							hit && (!best || hit->fraction < best->hit.fraction))
							best = sweep_result{ *hit, zone.material, offset, zone.radius };
				}
				return best;
			};
			auto push_out = [](const vec& at, const sweep_result& r, bool no_z) -> vec {
				if(r.hit.fraction > 0.0f || r.radius <= 0.0f) return {};
				const vec c = vadd(at, r.offset);
				const vec outward = r.hit.edge ? r.hit.outward : r.hit.normal;
				const float dist = r.hit.edge ? vlen(vsub(c, r.hit.point)) : vdot(vsub(c, r.hit.point), r.hit.normal);
				const float pen = r.radius - dist;
				if(pen <= 0.0f || pen > r.radius) return {};
				vec p = vmul(outward, pen);
				if(no_z) p[2] = 0.0f;
				return p;
			};

			const auto flags = m.u32(b + base::flags);
			const auto end_flags = m.u32(b + base::end_flags);
			const float threshold = m.f32(b + 0x18) > 0 ? m.f32(b + 0x18) : floor_normal;
			auto compute_response = [&](const vec& d, const vec& n, std::uint32_t mat_addr, float& out_tangent) -> vec {
				// 0x437E60 / 0x4360B0 / 0x436130: default material coefficients or actor override (flag 0x80).
				const auto mat = material_flags(m, mat_addr);
				const float tangent = flags & 0x80 ? m.f32(b + 0x1C) : (mat & 1 ? 1.0f : 0.0f);
				const float bounce = flags & 0x80 ? m.f32(b + 0x20) : (mat & 2 ? 1.0f : 0.0f);
				out_tangent = tangent;
				const float into = std::min(vdot(d, n), 0.0f);
				vec slide = vadd(vmul(vsub(d, vmul(n, into)), tangent), vmul(vsub(d, vmul(n, 2.0f * into)), bounce));
				// 0x438AB6..0x438B3B: flag 0x100 preserves requested vertical speed along a steep wall.
				if((flags & 0x100) && std::abs(n[2]) <= threshold && slide[2] != 0.0f)
				{
					const float ratio = d[2] / slide[2];
					if(ratio > 1.0f)
					{
						const vec t_h = { -n[1], n[0], 0.0f };
						const vec t_u = { -n[0] * n[2], -n[1] * n[2], n[0] * n[0] + n[1] * n[1] };
						if(t_u[2] > 1e-6f)
						{
							const float a = vdot(t_h, slide);
							const float c = vdot(n, slide);
							const float k = d[2] / t_u[2];
							for(std::size_t i = 0; i < 3; ++i)
								slide[i] = a * t_h[i] + k * t_u[i] + c * n[i];
						}
					}
					else if(ratio > -1.0f)
						slide = vmul(slide, ratio);
				}
				return slide;
			};

			set_bit(m, b + base::end_flags, 0x10000, false); // 0x439660, no blocked hold
			m.write<float>(b + 0x174, 0);
			set_bit(m, b + base::end_flags, 0x20000, false);

			const vec asked = vsub(target, start);
			std::optional<sweep_result> first = sweep_once(start, target);
			float first_tangent = 0.0f;
			if(first)
			{
				const vec d = vsub(target, start);
				const vec contact_pos = vadd(vadd(start, vmul(d, first->hit.fraction)),
					push_out(start, *first, (end_flags & 0x400000) != 0));
				// 0x437E60 (0x438500..0x438700): edge/vertex contacts (types 7/8) resolve
				// velocity along the radial outward normal, while 0x43F510 classifies by face normal.
				const vec n1 = first->hit.edge ? first->hit.outward : first->hit.normal;
				vec slide = compute_response(d, n1, first->hit.material, first_tangent);
				const float rem = std::max(0.0f, 1.0f - first->hit.fraction);
				const vec slide_step = vmul(slide, rem);
				target = vadd(contact_pos, slide_step);
				if(dt > 0.0f)
					speed = vmul(slide, 1.0f / dt);
			}

			// 0x437E60 (0x438DB1): swim water ceiling clamp (end flag 0x100000).
			auto water = world.water_at(target[0], target[1], target[2] + body_height, target[2]);
			if(auto other = actors.water_at(target[0], target[1], target[2] + body_height, target[2]);
				other && (!water || other->height > water->height)) water = other;
			if(end_flags & 0x100000)
			{
				auto water_ceiling = world.water_at(target[0], target[1],
					std::max(start[2], target[2]) + body_height, std::min(start[2], target[2]));
				if(auto other = actors.water_at(target[0], target[1],
					std::max(start[2], target[2]) + body_height, std::min(start[2], target[2]));
					other && (!water_ceiling || other->height > water_ceiling->height)) water_ceiling = other;
				if(water_ceiling && target[2] > water_ceiling->height - 1.2f)
				{
					target[2] = start[2];
					speed[2] = 0.0f;
					water = world.water_at(target[0], target[1], target[2] + body_height, target[2]);
					if(auto other = actors.water_at(target[0], target[1], target[2] + body_height, target[2]);
						other && (!water || other->height > water->height)) water = other;
				}
			}

			// 0x43F510 / 0x431AD0: classify contacts into slots 0..5, word bits and inertia2 coefficient.
			struct slot_info
			{
				bool present = false;
				vec normal{};
				vec point{};
				std::uint32_t own = 0;
				std::uint32_t material = 0;
				std::uint32_t actor = 0;
			};
			slot_info slots[6]{};
			std::uint32_t word = 0;
			float ground_tangent = 0.0f;
			auto record = [&](const sweep_result& r, float tangent_coeff) {
				const auto& h = r.hit;
				if(!slots[0].present)
					slots[0] = { true, h.normal, h.point, r.own, h.material, h.actor };
				const std::uint32_t s = h.normal[2] > threshold ? 1u : h.normal[2] < -threshold ? 5u : 2u;
				if(!slots[s].present)
				{
					slots[s] = { true, h.normal, h.point, r.own, h.material, h.actor };
					word |= s == 1 ? on_ground : s == 5 ? against_ceiling : against_wall;
					if(s == 1) ground_tangent = tangent_coeff;
				}
				// Any surface of another actor's physical parts is an actor contact (slot 3, word
				// 0x10000), moving or not: the gatherer 0x494610 sweeps actors through 0x494420 and
				// scenery through 0x4948A0, which pass 1 and 0 as the sweep's source to 0x4990F0;
				// 0x494290 turns that into record type 2 or 1, and 0x43F510 takes type 2 as an actor
				// contact. Ski_60's platforms (brainless, no dynamics) pop the ski up this way
				// (macro 3, card 242); gating on the touched actor having dynamics left only the hop.
				if(h.actor && !slots[3].present)
				{
					slots[3] = { true, h.normal, h.point, r.own, h.material, h.actor };
					word |= 0x10000u;
				}
			};
			if(first)
			{
				record(*first, first_tangent);
				// 0x439660 -> 0x43FF20: every swept pass that touches something decides the edge-slip
				// flag 0x40, which the tick's start cleared. Left over from the lip Rayman slipped off,
				// it kept his fall in Jail_20's chute from ever landing.
				const bool edge_slip = first->hit.normal[2] >= threshold && first->hit.edge && first->hit.outward[2] < 0.9848f;
				write_edge_slip(m, b, edge_slip, first->hit.outward);
			}
			// Vine facing filter & approach grip for Rayman (same rules as legacy path, 0x43F510 / macro 29).
			if(vm && super_object == vm->main_actor() && !(end_flags & 0x400000) && !(flags & 0x40))
			{
				if(slots[2].present && (material_flags(m, slots[2].material) & climbable_wall)
					&& vdot(slots[2].normal, axes[1]) < vine_facing)
				{
					slots[2] = {};
					word &= ~against_wall;
				}
				if(!slots[2].present && !world.empty())
				{
					const float radius = zones.empty() ? foot_radius : (zones.front().radius > 0.05f && zones.front().radius < 3.0f ? zones.front().radius : foot_radius);
					const vec grip_centre = vadd(target, vmul(axes[2], grip_height));
					const auto holdable = [&](const world_collision::segment_hit& s) {
						return std::abs(s.normal[2]) < floor_normal && vdot(s.normal, axes[1]) >= vine_facing
							&& !(asked[0] * s.normal[0] + asked[1] * s.normal[1] > 0);
					};
					if(auto grip = world.sphere_touch(grip_centre, radius + grip_reach, climbable_wall, holdable))
					{
						const std::uint32_t own = zones.empty() ? 0 : zones.front().material;
						slots[2] = { true, grip->normal, grip->point, own, grip->material, 0 };
						if(!slots[0].present) slots[0] = slots[2];
						word |= against_wall;
					}
				}
			}
			// Ledge probe (collide flag 0x8) while descending in the air.
			if(!slots[1].present && speed[2] < 0.0f && !world.empty())
				for(const zone_sphere& z : zone_spheres(m, actor))
				{
					if(!z.in_use || !(material_flags(m, z.material) & ledge_probe)) continue;
					vec c = target;
					for(std::uint32_t axis = 0; axis < 3; axis++)
						c = vadd(c, vmul(axes[axis], z.centre[axis]));
					if(auto probe = world.sphere_touch(c, z.radius, grabbable))
					{
						slots[1] = { true, probe->normal, probe->point, z.material, probe->material, 0 };
						if(!slots[0].present) slots[0] = slots[1];
						word |= on_ground;
						break;
					}
				}
			if(water)
			{
				word |= in_water;
				slots[water_slot] = { true, water->normal, { target[0], target[1], water->height }, 0, water->material, 0 };
			}
			else // a surface that only reports being touched (0x43EEC0)
				for(const auto& zone : zones)
				{
					vec offset{};
					for(std::uint32_t axis = 0; axis < 3; axis++)
						offset = vadd(offset, vmul(axes[axis], zone.centre[axis]));
					if(const auto mark = world.mark_touched(vadd(start, offset), vadd(target, offset), zone.radius))
					{
						word |= in_water;
						slots[water_slot] = { true, mark->normal, mark->point, zone.material, mark->material, 0 };
						break;
					}
				}
			if(end_flags & 2)
			{
				m.write<float>(b + 0x174, first ? first_tangent : 0.0f);
				if(slots[1].present) write_vec(m, b + 0x1C0, slots[1].normal);
				if(slots[2].present) write_vec(m, b + 0x1CC, slots[2].normal);
			}
			set_bit(m, b + base::end_flags, 0x20000, slots[1].present && ground_tangent != 0.0f);
			if(out_landed) *out_landed = slots[1].present;
			if(out_ground_actor) *out_ground_actor = slots[1].present ? slots[1].actor : 0;

			const auto block = m.u32(b + base::contacts);
			if((end_flags & 0x4000) && block && m.contains(block, contacts_size))
			{
				m.write<std::uint32_t>(block, word);
				m.write<std::uint32_t>(block + 4, word);
				for(std::uint32_t i = 0; i < 6; i++)
				{
					const auto entry = block + slots_at + i * slot_size;
					write_vec(m, entry + slot_normal, slots[i].present ? slots[i].normal : vec{});
					write_vec(m, entry + slot_point, slots[i].present ? slots[i].point : vec{});
					m.write<std::uint32_t>(entry + slot_own, slots[i].present ? slots[i].own : 0);
					m.write<std::uint32_t>(entry + slot_material, slots[i].present ? slots[i].material : 0);
					m.write<std::uint32_t>(entry + 0x24, slots[i].present ? slots[i].actor : 0);
				}
			}
			return true;
		}

		// How far walls keep the actor away: the radius of its first kind-1 sphere. Rayman's is 0.8,
		// centred 0.8 above his feet (his body: collide flags 0x4001), and the real game leaves him
		// that far from the wall by the Learn_10 portal. The exe takes the zones the scripts switched
		// on (0x40DBD0); the first one stands in for them until those are read. Others keep foot_radius.
		float body_radius(const std::vector<zone_sphere>& zones)
		{
			float r = zones.empty() ? 0.0f : zones.front().radius;
			return r > 0.05f && r < 3.0f ? r : foot_radius;
		}
	}

	bool camera_ray_shape::intersects(const vec3& start, const vec3& end) const
	{
		const vec3 from = to_local.apply(start), to = to_local.apply(end);
		const vec3 delta = vsub(to, from);
		if(radius > 0)
		{
			const vec3 offset = vsub(from, low);
			const float squared = vdot(delta, delta);
			const float t = squared > 0 ? std::clamp(-vdot(offset, delta) / squared, 0.0f, 1.0f) : 0.0f;
			const vec3 nearest = vadd(offset, vmul(delta, t));
			return vdot(nearest, nearest) <= radius * radius;
		}
		float enter = 0, leave = 1;
		for(unsigned k = 0; k < 3; ++k)
		{
			if(delta[k] == 0)
			{
				if(from[k] < low[k] || from[k] > high[k]) return false;
				continue;
			}
			float a = (low[k] - from[k]) / delta[k], b = (high[k] - from[k]) / delta[k];
			enter = std::max(enter, std::min(a, b));
			leave = std::min(leave, std::max(a, b));
			if(enter > leave) return false;
		}
		return true;
	}

	static std::vector<collision_triangle> gather_actor_collision(interpreter& vm, std::uint32_t mover,
		const vec3* target, bool script, const vec3* start, camera_actor_collision* camera, std::span<const std::uint32_t> camera_sectors)
	{
		profiler::scope timed(profiler::zone::actor_floor);
		profiler::add(profiler::counter::collision_gathers);
		live_memory& m = vm.memory();
		std::vector<collision_triangle> out;
		auto word = [&](std::uint32_t at) { return at && m.contains(at, 4) ? m.u32(at) : 0u; };
		auto half = [&](std::uint32_t at) { return at && m.contains(at, 2) ? m.read<std::uint16_t>(at) : std::uint16_t(0); };
		auto byte = [&](std::uint32_t at) { return at && m.contains(at) ? m.u8(at) : std::uint8_t(0); };
		// Decode our own world-space triangles from the live geometry. Stored normals select the
		// front face; taking the cross product after placing the vertices handles nonuniform scale.
		auto append = [&](actor_surfaces& surfaces, std::uint32_t zone, const affine& frame, std::uint32_t owner) {
			if(!zone || !m.contains(zone, 0x30)) return;
			std::uint32_t vertices = word(zone), kinds = word(zone + 0x10), elements = word(zone + 0x14);
			std::uint16_t vertex_count = half(zone + 0x2C), count = half(zone + 0x2E);
			if(!vertices || !kinds || !elements) return;
			for(std::uint32_t e = 0; e < count; e++)
			{
				// Receiving spheres use the same entry layout as the moving actor's zones.
				// Approximate their curved surface for the existing triangle contact queries.
				const auto kind = half(kinds + e * 2);
				if(kind == 7)
				{
					std::uint32_t element = word(elements + e * 4), entries = word(element);
					for(std::uint32_t i = 0; entries && i < half(element + 4); i++)
					{
						std::uint32_t entry = entries + i * 12, index = half(entry + 8);
						if(index >= vertex_count || !m.contains(entry, 12) || !m.contains(vertices + index * 12, 12)) continue;
						vec centre = read_vec(m, vertices + index * 12);
						float radius = m.f32(entry);
						if(radius <= 0) continue;
						const auto material = word(entry + 4);
						const auto flags = material_flags(m, material);
						if(!(flags & surface::no_contact))
							if(auto inverse = frame.inverse())
								surfaces.ray_shapes.push_back({ *inverse, centre, {}, radius });
						auto point = [&](int lat, int lon) {
							float a = -1.57079632679f + float(lat) * 3.14159265359f / 4.0f;
							float b = float(lon) * 6.28318530718f / 8.0f;
							return frame.apply(vadd(centre, {radius * std::cos(a) * std::cos(b), radius * std::cos(a) * std::sin(b), radius * std::sin(a)}));
						};
						for(int lat = 0; lat < 4; lat++) for(int lon = 0; lon < 8; lon++)
						{
							vec p[] = {point(lat, lon), point(lat, lon + 1), point(lat + 1, lon), point(lat + 1, lon + 1)};
							for(auto indices : {std::array<int, 3>{0, 1, 2}, std::array<int, 3>{1, 3, 2}})
							{
								collision_triangle tri;
								tri.node = owner; tri.material = material;
								tri.flags = flags; tri.has_material = word(material + 0xC) != 0;
								for(int k = 0; k < 3; k++) tri.corners[k] = p[indices[k]];
								vec n = vcross(vsub(tri.corners[1], tri.corners[0]), vsub(tri.corners[2], tri.corners[0]));
								float length = vlen(n);
								if(length < 1e-8f) continue;
								tri.normal = vmul(n, 1 / length); surfaces.triangles.push_back(tri);
							}
						}
					}
					continue;
				}
				if(kind == 8)
				{
					const auto inverse = frame.inverse();
					const auto element = word(elements + e * 4), entries = word(element);
					for(std::uint32_t i = 0; inverse && entries && i < half(element + 4); ++i)
					{
						const auto entry = entries + i * 8;
						const auto a = half(entry), b = half(entry + 2);
						if(!m.contains(entry, 8) || a >= vertex_count || b >= vertex_count ||
							!m.contains(vertices + a * 12, 12) || !m.contains(vertices + b * 12, 12) ||
							(material_flags(m, word(entry + 4)) & surface::no_contact)) continue;
						vec3 low = read_vec(m, vertices + a * 12), high = read_vec(m, vertices + b * 12);
						for(unsigned k = 0; k < 3; ++k)
							if(low[k] > high[k]) std::swap(low[k], high[k]);
						surfaces.ray_shapes.push_back({ *inverse, low, high });
					}
					continue;
				}
				if(kind != 1) continue;
				std::uint32_t element = word(elements + e * 4), indices = word(element + 8), normals = word(element + 0x10);
				if(!element || !indices) continue;
				for(std::uint32_t i = 0; i < half(element + 4); i++)
				{
					collision_triangle tri;
					tri.node = owner;
					tri.material = word(element);
					tri.flags = material_flags(m, tri.material);
					tri.has_material = word(tri.material + 0xC) != 0;
					bool valid = true;
					for(std::uint32_t k = 0; k < 3; k++)
					{
						std::uint32_t at = indices + i * 6 + k * 2;
						std::uint16_t index = half(at);
						if(!m.contains(at, 2) || index >= vertex_count || !m.contains(vertices + index * 12, 12))
							valid = false;
						else tri.corners[k] = frame.apply(read_vec(m, vertices + index * 12));
					}
					if(!valid) continue;
					vec n = vcross(vsub(tri.corners[1], tri.corners[0]), vsub(tri.corners[2], tri.corners[0]));
					if(normals && m.contains(normals + i * 12, 12))
					{
						vec direction = vsub(frame.apply(read_vec(m, normals + i * 12)), frame.apply({ 0, 0, 0 }));
						if(vdot(n, direction) < 0) n = vmul(n, -1);
					}
					float length = vlen(n);
					if(length < 1e-8f) continue;
					tri.normal = vmul(n, 1 / length);
					surfaces.ray_triangles.push_back(surfaces.triangles.size());
					surfaces.triangles.push_back(tri);
				}
			}
		};
		std::vector<std::uint32_t> candidates = vm.actors();
		const auto generated = vm.generated().alive();
		candidates.insert(candidates.end(), generated.begin(), generated.end());
		std::uint32_t own_set = word(vm.actor_of(mover) + 0x14);
		std::uint8_t priority = own_set && m.contains(own_set + 0x41) ? m.u8(own_set + 0x41) : 0;
		std::vector<std::uint32_t> sectors;
		// 0x494610 goes through the actors listed in the mover's stored sector and its collision links.
		// Which box a position lies in can differ from that: Vulca_10's lava has a thin sector of its own,
		// and a skull sinking out of it stopped holding Rayman (user, 2026-12-26). Cameras go by position:
		// we don't keep their stored sector up to date (update_activation).
		const bool use_stored_sectors = !script && vm.actor_sector(mover) != 0 && !word(vm.actor_of(mover) + 0x10);
		if(use_stored_sectors)
			sectors = vm.collision_sectors(mover);
		else if(auto placement = global_placement(m, mover); placement && !script)
		{
			std::uint32_t sector = vm.sector_at({ placement->m[0][3], placement->m[1][3], placement->m[2][3] });
			if(sector)
			{
				sectors.push_back(sector);
				std::uint32_t data = word(sector + 4);
				// Collision links, distinct from the visibility links: 0x494610, sector +0x30.
				if(!(byte(own_set + 0x42) & 0x20))
					for(std::uint32_t link = word(data + 0x30), i = 0; link && i < word(data + 0x38); link = word(link + 4), i++)
						sectors.push_back(word(link));
			}
		}
		auto excludes = [&](std::uint32_t set, std::uint32_t other) {
			const std::uint8_t flags = set ? byte(set + 0x42) : 0;
			std::uint32_t standard = word(vm.actor_of(other) + 4);
			if((flags & 2) && (word(standard + 0x24) & 8)) return true;
			if(other == vm.main_actor()) return (flags & 8) != 0;
			return (flags & 4) && !(byte(standard + 0x29) & 0x10);
		};
		// An actor's surfaces are rebuilt only when what places or picks them changed.
		auto surfaces_of = [&](std::uint32_t self, std::uint32_t set, std::uint32_t data, const affine& frame) -> const actor_surfaces& {
			actor_surfaces key;
			key.placement = frame;
			key.state = word(data + 4);
			key.frame = half(data + data_3d::frame);
			key.objects = word(data + 0xC);
			key.zones = set ? word(set + 0xC) : 0;
			key.group = set ? word(set + 0x28) : 0;
			key.modes = set ? word(set + 0x3C) : 0;
			actor_surfaces& cached = vm.surface_cache().actors[self];
			// A kind-3 zone follows the actor, not its animation. Only physical-part collision
			// depends on the frame; avoid rebuilding static zone meshes for every animation tick.
			std::uint32_t entries = word(key.objects + 4);
			std::uint16_t objects = key.objects ? half(key.objects + 0xC) : 0;
			// Built before: triangles, box ray shapes (kind 8) or a zone sector.
			const bool built = !cached.triangles.empty() || !cached.ray_shapes.empty() || cached.sector;
			bool has_geometry = cached.objects == key.objects && built ? cached.animated_parts : false;
			if(cached.objects != key.objects || !built)
				for(std::uint32_t i = 0; i < objects; i++)
					if(word(word(word(entries + i * 20 + 4) + 4) + 0xC)) { has_geometry = true; break; }
			key.animated_parts = has_geometry;
			if(!has_geometry) key.frame = 0;
			if(built)
				// Script-edited channels (moved, scaled, transformed) aren't in the key: such an actor's
				// parts can move with nothing above changing, so it is posed afresh each time.
				if(cached.placement == key.placement && cached.state == key.state && cached.frame == key.frame && cached.objects == key.objects
					&& cached.zones == key.zones && cached.group == key.group && cached.modes == key.modes
					&& vm.scaled_channels(self).empty() && vm.moved_channels(self).empty() && vm.edited_channels(self).empty())
					return cached;
			cached = std::move(key);
			cached.sector = vm.sector_at({ frame.m[0][3], frame.m[1][3], frame.m[2][3] });
			std::vector<collision_triangle>& to = cached.triangles;
			// Kind 3 is the receiving geometry (0x40DBB0). Its selected state group and 2-bit
			// overrides work independently of the physical parts (0x40C700, 0x417C10).
			std::uint32_t head = cached.zones, group = cached.group;
			for(std::uint32_t node = word(head), index = 0; node && index < 16; node = word(node), index++)
			{
				std::uint32_t mode = cached.modes >> (index * 2) & 3;
				bool active = mode == 1;
				if(mode == 0)
					for(std::uint32_t entry = word(group), n = 0; entry && n < word(group + 8); entry = word(entry), n++)
						if(half(entry + 4) == index) { active = true; break; }
				if(active) append(cached, word(node + 4), frame, self);
			}
			// The exe keeps a super object per animated physical part (0x4943C0). We derive
			// the same placement from the current animation and object list, including hidden parts.
			auto add_part = [&](std::uint32_t object, affine placed) {
				if(object >= objects) return;
				std::uint32_t entry = entries + object * 20, physical = word(entry + 4);
				std::uint32_t geometry = word(word(physical + 4) + 0xC), scale = word(entry);
				if(scale && m.contains(scale, 12))
					for(int r = 0; r < 3; r++)
						for(int c = 0; c < 3; c++) placed.m[r][c] *= m.f32(scale + std::uint32_t(c) * 4);
				append(cached, geometry, placed, self);
			};
			std::uint32_t reference = word(cached.state + 4);
			const animation_bank* bank = vm.animations();
			if(!has_geometry) {}
			else if(reference && bank && half(reference + 0x18) < bank->animations.size())
			{
				actor_set::entry actor;
				actor.world = frame;
				actor.animation = half(reference + 0x18);
				for(const auto& [part, parent, world] : pose_channels(actor, *bank, cached.frame,
					{}, vm.scaled_channels(self), vm.moved_channels(self), vm.edited_channels(self)))
				{
					if(part.morph && part.morph->amount >= 100) add_part(part.morph->target, world);
					else if(part.object) add_part(*part.object, world);
				}
			}
			else if(!reference) add_part(0, frame);
			cached.low = cached.high = to.empty() ? vec3{} : to.front().corners[0];
			for(const collision_triangle& t : to)
				for(const vec3& c : t.corners)
					for(std::size_t i = 0; i < 3; i++)
					{
						cached.low[i] = std::min(cached.low[i], c[i]);
						cached.high[i] = std::max(cached.high[i], c[i]);
					}
			return cached;
		};
		std::optional<vec3> mover_at;
		if(start) mover_at = *start;
		else if(auto placement = global_placement(m, mover))
			mover_at = vec3{ placement->m[0][3], placement->m[1][3], placement->m[2][3] };
		actor_surface_cache& cache = vm.surface_cache();
		if(cache.clock != vm.clock())
		{
			cache.clock = vm.clock();
			cache.owners.clear();
			for(std::uint32_t self : candidates)
			{
				if(vm.removed(self)) continue;
				std::uint32_t actor = vm.actor_of(self);
				if(auto frame = global_placement(m, self))
				{
					const auto& surfaces = surfaces_of(self, word(actor + 0x14), word(actor), *frame);
					if(!surfaces.triangles.empty() || !surfaces.ray_shapes.empty())
						cache.owners.push_back(self);
				}
			}
		}
		for(std::uint32_t self : cache.owners)
		{
			// 0x494420 rejects self, actors outside the world, and higher-priority collision sets.
			if(self == mover || vm.removed(self) || (word(self + 0x30) & 1)) continue;
			const auto stored_sector = use_stored_sectors || camera ? vm.actor_sector(self) : 0;
			if(stored_sector && !vm.active(self)) continue;
			std::uint32_t actor = vm.actor_of(self), set = word(actor + 0x14), data = word(actor);
			if(camera)
			{
				// 0x485BE0 admits actors in the camera's collision group, or actors with
				// standard-game custom bit 25. It does not apply movement priorities.
				const auto standard = word(actor + 4);
				if(!(set && byte(set + 0x41) == priority) && !(word(standard + 0x24) & 0x02000000)) continue;
			}
			else if(script)
			{
				const auto standard = word(actor + 4);
				if(!(word(standard + 0x24) & 0x10) || !(byte(standard + 0x29) & 4)) continue; // 0x474780
			}
			else
			{
				if(set && m.contains(set + 0x41) && m.u8(set + 0x41) > priority) continue;
				if(excludes(own_set, self) || excludes(set, mover)) continue;
			}
			auto frame = global_placement(m, self);
			if(!frame) continue;
			const actor_surfaces& surfaces = surfaces_of(self, set, data, *frame);
			if(camera)
			{
				const auto sector = stored_sector ? stored_sector : surfaces.sector;
				if(!camera_sectors.empty() && std::ranges::find(camera_sectors, sector) == camera_sectors.end()) continue;
				for(auto index : surfaces.ray_triangles) camera->triangles.push_back(surfaces.triangles[index]);
				camera->shapes.insert(camera->shapes.end(), surfaces.ray_shapes.begin(), surfaces.ray_shapes.end());
				continue;
			}
			if(surfaces.triangles.empty()) continue;
			if(mover_at)
			{
				bool near = true;
				for(std::size_t i = 0; i < 3; i++)
					near = near && std::max((*mover_at)[i], target ? (*target)[i] : (*mover_at)[i]) >= surfaces.low[i] - actor_surface_reach &&
						std::min((*mover_at)[i], target ? (*target)[i] : (*mover_at)[i]) <= surfaces.high[i] + actor_surface_reach;
				if(!near) continue;
			}
			if(!sectors.empty() && std::ranges::find(sectors, stored_sector ? stored_sector : surfaces.sector) == sectors.end()) continue;
			out.insert(out.end(), surfaces.triangles.begin(), surfaces.triangles.end());
		}
		return out;
	}

	std::vector<collision_triangle> actor_collision_triangles(interpreter& vm, std::uint32_t mover,
		const vec3* target, bool script, const vec3* start)
	{
		return gather_actor_collision(vm, mover, target, script, start, nullptr, {});
	}

	camera_actor_collision camera_actor_geometry(interpreter& vm, std::uint32_t camera,
		std::span<const std::uint32_t> sectors)
	{
		camera_actor_collision result;
		gather_actor_collision(vm, camera, nullptr, false, nullptr, &result, sectors);
		return result;
	}

	void reset_dynamics(live_memory& m, std::uint32_t actor)
	{
		if(!actor || !m.contains(actor, 12)) return;
		auto dynamics = m.u32(actor + 8);
		auto b = dynamics && m.contains(dynamics, 4) ? m.u32(dynamics) : 0;
		if(!b || !m.contains(b, 0x154)) return;
		const auto old = m.u32(b + base::end_flags);
		const auto report = m.u32(b + base::contacts);
		const std::uint32_t bytes = old & 4 ? 0x338 : old & 2 ? 0x1DC : 0x154;
		if(!m.contains(b, bytes)) return;
		// The executable retains the block kind and contact-report allocation; speeds,
		// imposed motion and state-specific flags must not carry into the respawn.
		for(std::uint32_t i = 0; i < bytes; i += 4) m.write<std::uint32_t>(b + i, 0);
		m.write<std::uint32_t>(b + base::end_flags, (old & 0x4400F) | 0x80);
		m.write<std::uint8_t>(b + 0x14C, 1);
		if(old & 0x4000) m.write<std::uint32_t>(b + base::contacts, report);
		if(old & 2) m.write<float>(b + 0x164, 1);
		if(report && m.contains(report, contacts_size))
			for(std::uint32_t i = 0; i < contacts_size; i += 4) m.write<std::uint32_t>(report + i, 0);
	}

	void reinstall_state_mechanics(live_memory& m, std::uint32_t actor, std::uint32_t state)
	{
		if(!actor || !m.contains(actor, 12)) return;
		std::uint32_t dynamics = m.u32(actor + 8), data = m.u32(actor);
		std::uint32_t b = dynamics && m.contains(dynamics, 4) ? m.u32(dynamics) : 0;
		std::uint32_t s = state ? state : (data && m.contains(data + 4, 4) ? m.u32(data + 4) : 0);
		std::uint32_t mech = s && m.contains(s + state_mechanics, 4) ? m.u32(s + state_mechanics) : 0;
		if(b && mech && m.contains(b, base::size) && m.contains(mech, 0x3C)) install_mechanics(m, b, mech);
	}

	namespace
	{
		std::ostream* g_floor_log = nullptr;
		// The F10 recording's floor.txt when one runs, else OPENRAYMAN_FLOOR_LOG's file, else nothing.
		std::ostream* floor_log_stream()
		{
			if(g_floor_log)
				return g_floor_log;
			static std::ofstream from_environment = [] {
				const char* path = std::getenv("OPENRAYMAN_FLOOR_LOG");
				return path ? std::ofstream(path) : std::ofstream();
			}();
			return from_environment.is_open() ? &from_environment : nullptr;
		}
	}

	void set_floor_log(std::ostream* out)
	{
		g_floor_log = out;
	}

	void move_actor(live_memory& m, std::uint32_t super_object, std::uint32_t actor, double ms, const world_collision& all_sectors, interpreter* vm)
	{
		std::uint32_t dynamics = m.u32(actor + 8);
		std::uint32_t b = dynamics && m.contains(dynamics, 4) ? m.u32(dynamics) : 0;
		if(!b || !m.contains(b, 0x154) || ms <= 0)
			return;
		// The block's size follows its kind (end flags 2 and 4, 0x419B90): basic 0x154 bytes, medium
		// 0x1DC, complex 0x338. +0x154.. (inertia factors, the carried move at +0x1B4) exist from medium
		// on, +0x284 (the support) only in complex: past a basic block lies the next structure.
		const std::uint32_t block_kind = m.u32(b + base::end_flags);
		const bool medium_block = (block_kind & 6) != 0, complex_block = (block_kind & 4) != 0;
		if(!m.contains(b, complex_block ? 0x338 : medium_block ? 0x1DC : 0x154))
			return;
		std::uint32_t t = m.u32(super_object + 0x24);
		if(!t || !m.contains(t, 0x58))
			return;
		const auto world = [&] {
			if(!vm) return all_sectors;
			if(vm->follows_sector_after_update(super_object))
			{
				const auto set = m.u32(actor + 0x14), owner = vm->actor_sector(super_object);
				// 0x494610 leaves out scenery when the set disables it or the stored sector is virtual.
				if((set && (m.u8(set + 0x42) & 1)) || (owner && m.u8(m.u32(owner + 4) + 0x7C)))
					return world_collision{};
			}
			return all_sectors.in_sectors(vm->collision_sectors(super_object));
		}();
		// 0x431AD0 clears the transform-change report each mechanics tick,
		// then 0x436B80 compares translation and rotation before publishing it.
		// Camera commit uses this bit to retry an obstacle recovery while moving.
		struct transform_change
		{
			live_memory& m;
			std::uint32_t base, transform;
			std::array<float, 12> before;
			transform_change(live_memory& memory, std::uint32_t b, std::uint32_t t) : m(memory), base(b), transform(t)
			{
				for(unsigned i = 0; i < before.size(); ++i) before[i] = m.f32(transform + 4 + 4*i);
				set_bit(m, base + 0x0C, 0x01000000, false);
			}
			~transform_change()
			{
				for(unsigned i = 0; i < before.size(); ++i)
					if(before[i] != m.f32(transform + 4 + 4*i))
					{
						set_bit(m, base + 0x0C, 0x01000000, true);
						break;
					}
			}
		} changed(m, b, t);
		// The mechanics of the actor's state, when it changed (0x412150, and after procedures 72..75
		// change the state, 0x472345).
		std::uint32_t data = m.u32(actor);
		std::uint32_t s = data && m.contains(data, 8) ? m.u32(data + 4) : 0;
		std::uint32_t mech = s && m.contains(s, state_mechanics + 4) ? m.u32(s + state_mechanics) : 0;
		if(mech && mech != m.u32(b + current_mechanics) && m.contains(mech, 0x3C))
			install_mechanics(m, b, mech);
		// 0x431AD0 begins every tick, before it decides the actor is idle, by dropping last tick's
		// contacts (end flag 0x4000: report word = (word & 0x80) << 9). An actor that stands still
		// is no longer "on the ground" because it once was: Jail_20's falling Globox (node 13,
		// state +0x6C30) lands on condition 27 and turned invisible in mid-air after his chute slide.
		// Whether the actor stood on the ground last tick, read before that clear: following the floor
		// down a step (follow_down) needs it. Read after the clear it was always false (since
		// c24796a), so a 0.2-unit step down a stone's edge left the ground, fell and played the
		// landing roll (Learn_10, user 2026-11-15).
		bool stood_last_tick = false, held_ceiling_last_tick = false;
		if(std::uint32_t report = m.u32(b + base::contacts); report && m.contains(report + 4, 4))
		{
			const auto word = m.u32(report + 4);
			stood_last_tick = (word & on_ground) != 0;
			if((word & against_ceiling) && m.contains(report, contacts_size))
			{
				const auto material = m.u32(report + slots_at + ceiling_slot * slot_size + slot_material);
				held_ceiling_last_tick = (material_flags(m, material) & surface::ceiling_grip) != 0;
			}
		}
		if(m.u32(b + base::end_flags) & 0x4000)
			if(std::uint32_t report = m.u32(b + base::contacts); report && m.contains(report + 4, 4))
				m.write<std::uint32_t>(report + 4, (m.u32(report + 4) & 0x80) << 9);
		// End flag 0x80: the transform was set from outside. The dynamics takes it as it is, drops its
		// speed and clears the flag (0x431AD0). Left set, it also blocks turns (procedure 136,
		// 0x432EE0); the level data starts Rayman with it.
		const bool external_placement = (m.u32(b + base::end_flags) & 0x80) != 0;
		if(std::uint32_t end = m.u32(b + base::end_flags); external_placement)
		{
			m.write<std::uint32_t>(b + base::end_flags, end & ~0x80u);
			write_vec(m, b + base::speed, vec{});
		}
		std::uint32_t flags = m.u32(b + base::flags);
		// 0x4329B0 / 0x43E900: undo the script-visible pivot displacement
		// before constructing the move, then collide it alongside the speeds.
		vec pivot_move{};
		if(flags & 0x20000000)
		{
			pivot_move = read_vec(m, b + 0x6C);
			write_vec(m, t + 4, vsub(read_vec(m, t + 4), pivot_move));
			write_vec(m, b + 0x6C, {});
		}
		// The fast mechanics (end flag 0x200, from mechanics bit 0x100; 0x431AD0's first branch): the
		// stored speed (+0x3C, world axes) carries the actor on, x dt, and an imposed speed replaces
		// the axes it names. No gravity, inertia or floor: Rayman's shot flies this way and watches
		// for walls with its own casts. The speed stays what it was unless something imposed one.
		if(m.u32(b + base::end_flags) & 0x200)
		{
			const float dt = float(ms / 1000);
			vec speed = read_vec(m, b + base::speed);
			if(flags & uses_imposed)
			{
				vec imposed = read_vec(m, b + base::imposed);
				const bool world_axes = flags & 0x4000;
				std::array<vec, 3> axes{};
				for(std::uint32_t k = 0; k < 3; k++)
				{
					axes[k] = read_vec(m, t + 0x10 + k * 12);
					if(float l = vlen(axes[k]); l > 0)
						axes[k] = vmul(axes[k], 1 / l);
				}
				vec local = speed;
				if(!world_axes)
					for(std::size_t k = 0; k < 3; k++)
						local[k] = vdot(speed, axes[k]);
				for(std::size_t k = 0; k < 3; k++)
					if(flags & (0x20000u << k))
						local[k] = imposed[k];
				if(world_axes)
					speed = local;
				else
				{
					speed = {};
					for(std::size_t k = 0; k < 3; k++)
						for(std::size_t i = 0; i < 3; i++)
							speed[i] += local[k] * axes[k][i];
				}
			}
			vec target = read_vec(m, t + 4);
			const vec start = target;
			if(vm)
				if(auto it = vm->attachments().find(super_object); it != vm->attachments().end())
				{
					auto support = global_placement(m, it->second.actor), rider = global_placement(m, super_object);
					auto inverse = inverse_frame(it->second.placement);
					if(support && rider && inverse)
					{
						auto moved = *support * *inverse * *rider;
						target = { moved.m[0][3], moved.m[1][3], moved.m[2][3] };
						set_global_placement(m, super_object, moved);
						write_vec(m, t + 4, start);
						it->second.placement = *support;
					}
				}
			for(std::size_t i = 0; i < 3; i++)
				target[i] += speed[i] * dt;
			target = vadd(target, pivot_move);
			if(basic_sweep_enabled(m, b, flags))
			{
				const world_collision actors(vm ? actor_collision_triangles(*vm, super_object, &target) : std::vector<collision_triangle>{}, true);
				std::array<vec, 3> identity_axes = { vec{1, 0, 0}, vec{0, 1, 0}, vec{0, 0, 1} };
				for(std::uint32_t k = 0; k < 3; k++)
					if(vec a = read_vec(m, t + 0x10 + k * 12); vlen(a) > 0) identity_axes[k] = vmul(a, 1.0f / vlen(a));
				sweep_basic_actor(m, super_object, actor, b, t, start, target, speed, dt, world, actors, vm, identity_axes);
			}
			write_vec(m, b + base::speed, speed);
			write_vec(m, t + 4, target);
			write_vec(m, b + base::previous_position, target);
			m.write<std::uint32_t>(b + base::flags, flags & kept_after_tick);
			for(std::uint32_t at = base::imposed; at < base::speed; at += 4)
				m.write<float>(b + at, 0.0f);
			return;
		}
		bool gravity =(flags & has_gravity) && !(m.u32(b + base::end_flags) & no_gravity);
		{
			// 0x437BB0: nothing to do when still, with no gravity flag (the flag itself, not
			// no_gravity), no script or animation motion, in a medium block no inertia (0x400, 0x800,
			// 0x3800000), and nothing carrying it. 0x431AD0 runs the tick anyway after an outside
			// placement (end 0x80) or with end 0x1000. Before, a moving actor whose gravity was only
			// suppressed counted as idle and froze with its old speed.
			const std::uint32_t endf = m.u32(b + base::end_flags);
			const vec still_speed = read_vec(m, b + base::speed);
			const bool still = still_speed[0] == 0 && still_speed[1] == 0 && still_speed[2] == 0;
			const bool idle = still && !(flags & (has_gravity | has_animation_motion | uses_imposed | uses_proposed | 0x20000000))
				&& (!(endf & 2) || !(flags & (has_inertia | 0x800 | uses_third)))
				&& !(vm && (vm->supports().contains(super_object) || vm->attachments().contains(super_object)));
			// 0x417A80: an actor whose collision set (actor +0x14) has bit 0x10 at +0x42 runs the
			// tick even while still. Rayman does: a cutscene that moves him with procedures 157/160
			// (speed zeroed, Bast_20's stairs run) still gets his report written each tick, so the
			// camera's tracked points follow him (card 215; before, they froze where he started).
			const std::uint32_t collision_set = m.contains(actor + 0x14, 4) ? m.u32(actor + 0x14) : 0;
			const bool always_ticks = collision_set && m.contains(collision_set + 0x42, 1) && (m.u8(collision_set + 0x42) & 0x10);
			if(idle && !external_placement && !(endf & 0x1000) && !always_ticks)
				return;
			// 0x431AD0 (& 0xFFFFFF9F) drops the edge-slip flag 0x40 and its neighbour 0x20 here, on every
			// tick that is neither fast nor idle; only this tick's contacts set 0x40 again (0x43FF20).
			// Left on, it pushed Rayman off the edge he had left all through his next jump, or back
			// from a ledge he had grabbed after clipping it (his reflexes 2 and 4 read it, condition 101 in macro 39).
			m.write<std::uint32_t>(b + base::end_flags, endf & ~0x60u);
		}
		auto actor_triangles = vm && (flags & collides) && !basic_sweep_enabled(m, b, flags) ? actor_collision_triangles(*vm, super_object) : std::vector<collision_triangle>{};
		bool support_active = false;
		if(vm && vm->supports().contains(super_object))
			support_active = std::ranges::any_of(actor_triangles, [&](const collision_triangle& tri) {
				return tri.node == vm->supports().at(super_object).actor && !(tri.flags & surface::no_contact);
			});
		const world_collision actors(std::move(actor_triangles), true);
		// An actor without a collision set (+0x14) touches nothing: 0x494290 gathers no contact for it,
		// whatever its mechanics' collision flag says. Chase_22's freed Teensie (node 76) hops through
		// the tree's trunk that way; given a body he slid along it and missed his waypoint for good.
		const bool has_collision = (!world.empty() || !actors.empty()) && m.u32(actor + 0x14) != 0;
		auto surface_at = [&](auto query, float x, float y, float top, float bottom, bool lowest = false) {
			auto a = (world.*query)(x, y, top, bottom), other = (actors.*query)(x, y, top, bottom);
			if(other && (!a || (lowest ? other->height < a->height : other->height > a->height))) a = other;
			return a;
		};
		std::optional<world_collision::wall_hit> wall_grip;
		float dt = float(ms / 1000);
		vec current = read_vec(m, t + 4), target = current;
		// Where this mechanics left the actor last tick (the exe keeps it in the dynamics' previous
		// matrix, +0x78, position at +0x7C). Somewhere else means a script put it there (a teleport,
		// procedure 200): that isn't a move into a wall, so walls don't push it this tick. The exe's
		// collision sweeps along the move (0x43EEC0) and its teleport resets both matrices (0x432DA0);
		// the Learn_10 portal holds Rayman against the tablet's wall this way, and the real game only
		// pushes him off it once he is let go.
		vec left = read_vec(m, b + base::previous_position);
		const bool placed = std::abs(left[0] - current[0]) > 1e-4f || std::abs(left[1] - current[1]) > 1e-4f || std::abs(left[2] - current[2]) > 1e-4f;
		// 0x43D820/0x43D950 attach a rider to its support, inheriting its translation and turn.
		// Our transforms are already global: apply the change since the rider's last step instead.
		// Teleporting or removing the support breaks that relationship before it can move the rider.
		vec carried{};
		if(vm)
		{
			auto& map = vm->attachments().contains(super_object) ? vm->attachments() : vm->supports();
			if(auto it = map.find(super_object); it != map.end())
			{
				const bool explicit_attachment = vm->attachments().contains(super_object);
				auto support = global_placement(m, it->second.actor);
				auto rider = global_placement(m, super_object);
				auto inverse = inverse_frame(it->second.placement);
				if((explicit_attachment || (!placed && support_active)) && support && rider && inverse)
				{
					affine moved = *support * *inverse * *rider;
					carried = vsub({ moved.m[0][3], moved.m[1][3], moved.m[2][3] }, current);
					// 0x43DA80 keeps the rider upright unless base flag 0x1000 allows tilting.
					if(!(flags & 0x1000))
					{
						vec y{ moved.m[0][1], moved.m[1][1], 0 };
						if(float length = vlen(y); length > 1e-6f)
						{
							y = vmul(y, 1 / length);
							const vec axes[] = { { y[1], -y[0], 0 }, y, { 0, 0, 1 } };
							for(int c = 0; c < 3; c++)
							{
								float scale = vlen({ moved.m[0][c], moved.m[1][c], moved.m[2][c] });
								for(int r = 0; r < 3; r++) moved.m[r][c] = axes[c][std::size_t(r)] * scale;
							}
						}
					}
					set_global_placement(m, super_object, moved);
					it->second.placement = *support;
					write_vec(m, t + 4, current); // collision still measures the full move from here
				}
				else if(!explicit_attachment) map.erase(it);
			}
		}
		if(placed && vm && medium_block) write_vec(m, b + 0x1B4, {});

		// A script speed (units per second) sets the axes of this tick's move the script chose (one
		// bit each, `x_bit` and the next two), replacing what gravity or an earlier speed made of
		// them, in the actor's own axes unless its world bit is set (procedures 182, 194, 207 set it:
		// 0x46CCE1, 0x46CCB7, 0x46CD0B) (0x43E350, 0x43E42A..0x43E451, 0x43E680, 0x43E4E0).
		// The actor's own axes (unit length), and moves turned into them and back.
		std::array<vec, 3> axes{};
		// 0x431AD0 snapshots the previous rotation before 0x43E870 installs
		// the turn. Script speeds and inertia use that snapshot this tick.
		const std::uint32_t movement_axes = (flags & 0x20000000) ? b + 0x88 : t + 0x10;
		for(int k = 0; k < 3; k++)
		{
			axes[std::size_t(k)] = read_vec(m, movement_axes + std::uint32_t(k) * 12);
			vec& a = axes[std::size_t(k)];
			float l = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
			if(l > 0)
				a = { a[0] / l, a[1] / l, a[2] / l };
		}
		auto to_local = [&](const vec& d) {
			vec in{};
			for(int k = 0; k < 3; k++)
				for(int i = 0; i < 3; i++)
					in[std::size_t(k)] += d[std::size_t(i)] * axes[std::size_t(k)][std::size_t(i)];
			return in;
		};
		auto to_world = [&](const vec& d) {
			vec out{};
			for(int k = 0; k < 3; k++)
				for(int i = 0; i < 3; i++)
					out[std::size_t(i)] += d[std::size_t(k)] * axes[std::size_t(k)][std::size_t(i)];
			return out;
		};
		auto set_move = [&](const vec& d) {
			for(int i = 0; i < 3; i++)
				target[std::size_t(i)] = current[std::size_t(i)] + d[std::size_t(i)];
		};
		auto move = [&] {
			return vec{ target[0] - current[0], target[1] - current[1], target[2] - current[2] };
		};

		auto stream_at = [&](float priority) {
			return medium_block && (flags & 0x800) && m.f32(b + 0x160) == priority;
		};
		auto stream_move = [&](bool scaled) {
			float k = m.f32(b + 0x164) * dt * (scaled ? m.f32(b + 0x174) : 1.0f);
			return vmul(read_vec(m, b + 0x184), k);
		};
		auto add_speed = [&](std::uint32_t at, std::uint32_t x_bit, std::uint32_t world_axes) {
			vec v = read_vec(m, b + at);
			bool local = !(flags & world_axes);
			vec d = local ? to_local(move()) : move();
			for(int k = 0; k < 3; k++)
				if(flags & (x_bit << k))
					d[std::size_t(k)] = v[std::size_t(k)] * dt;
			set_move(local ? to_world(d) : d);
		};
		// The animation's own motion (0x437A40): base +0x54, units per second in the actor's axes,
		// which the animation player fills from the frames it played (see animation_player.cc).
		// Rayman's ledge climb lifts him onto the ledge this way.
		if(flags & has_animation_motion)
		{
			vec v = read_vec(m, b + base::animation_motion), d = move(), w = to_world(v);
			for(int i = 0; i < 3; i++)
				d[std::size_t(i)] += w[std::size_t(i)] * dt;
			set_move(d);
		}
		if(flags & uses_proposed)
			add_speed(base::proposed, 0x100000, 0x8000);
		// The mechanic stream (flag 0x800; procedures 275..277 and 260, 0x431AD0 -> 0x43E810 ->
		// 0x437A80): an outside push of world speed +0x184 x factor +0x164, units per second. Its
		// priority +0x160 picks when: 0 adds it here, before inertia, also scaled by +0x174; 1
		// after the pivot step, just before the speed limit. Either way collision still applies.
		// The pirate laser doors shove a blinking Rayman away from the beam with one (card 222).
		// A state's mechanics rewrite flag 0x800 (install_mechanics), so a state change ends it.
		if(stream_at(0.0f))
			set_move(vadd(move(), stream_move(true)));
		// Inertia (0x43DF70 -> 0x43DDA0): per axis in the actor's own axes, the move keeps the share
		// f of last tick's (speed x dt) and takes the rest from the one asked for. The state's
		// factors (+0x154..) become f = 1 - (1 - k)^4 (0x4370A0; its frame-time correction is for
		// ticks other than 1/60 s). Rayman's k = 0.4 keeps 87%: the real game's portal hop starts at
		// 1.3 of the 10 units/s asked for and loses 13% a frame (tools/r2live.py). Last tick's move leaves out the carrying platform's
		// (+0x1B4) unless end flag 0x10 says otherwise; the exe rounds the result to 0.0001 units.
		auto inertia = [&](const vec& factors) {
			vec last = read_vec(m, b + base::speed);
			for(float& c : last)
				c *= dt;
			if(!(m.u32(b + base::end_flags) & 0x10) && medium_block)
			{
				vec carried = read_vec(m, b + 0x1B4);
				for(int i = 0; i < 3; i++)
					last[std::size_t(i)] -= carried[std::size_t(i)];
			}
			vec wanted = to_local(move());
			last = to_local(last);
			vec d{};
			for(int k = 0; k < 3; k++)
			{
				float f = factors[std::size_t(k)];
				d[std::size_t(k)] = wanted[std::size_t(k)] + (last[std::size_t(k)] - wanted[std::size_t(k)]) * f;
			}
			set_move(to_world(d));
		};
		auto corrected_factor = [](float f) {
			float keep = 1 - f;
			return f <= 0 ? 0.0f : f >= 1 ? f : 1 - keep * keep * keep * keep;
		};
		if((flags & has_inertia) && medium_block)
		{
			vec factors = read_vec(m, b + 0x154);
			for(float& f : factors)
				f = corrected_factor(f);
			inertia(factors);
		}
		if((flags & 0x20) && (m.u32(b + base::end_flags) & 0x20000) && medium_block)
		{
			// 0x43DF70 passes both through 0x4370A0, which always applies 1 - (1 - k)^4 (its flag
			// only adds the frame-time pow): the slide's 0.65 keeps 98.5% of the sideways speed.
			vec factors = read_vec(m, b + 0x168);
			float contact = corrected_factor(m.f32(b + 0x174));
			for(float& f : factors)
				f = corrected_factor(f) * contact;
			inertia(factors);
		}
		// 0x43DF40 uses the stored vertical speed. The inertia pass above accounts for
		// the previous pivot. Our world-space support approximation moves the rider
		// separately, so leave last tick's carry out while a support is recorded.
		if(gravity)
		{
			float vertical = m.f32(b + base::speed + 8);
			if(complex_block && m.u32(b + 0x284) && !(m.u32(b + base::end_flags) & 0x10))
				vertical -= m.f32(b + 0x1BC) / dt;
			target[2] = current[2] + dt * (vertical - m.f32(b + base::gravity) * dt);
		}
		if(flags & uses_imposed)
			add_speed(base::imposed, 0x20000, 0x4000);
		if(flags & uses_third)
			add_speed(base::third, 0x800000, 0x10000);
		target = vadd(target, pivot_move);
		if(stream_at(1.0f))
			target = vadd(target, stream_move(false));
		// The per-axis speed limit (0x43EAC0), in the actor's own axes: the move is turned into them,
		// each component clipped, and turned back.
		if(flags & has_limit)
		{
			vec d = to_local(move());
			for(int k = 0; k < 3; k++)
			{
				float most = std::abs(m.f32(b + base::limit + std::uint32_t(k) * 4)) * dt;
				d[std::size_t(k)] = std::clamp(d[std::size_t(k)], -most, most);
			}
			set_move(to_world(d));
		}

		// Carrying is external motion, applied after the actor's own speeds and limits.
		target = vadd(target, carried);
		// 0x43E870: collision sees the queued orientation even though this
		// tick's speed calculations above used the previous orientation.
		if(flags & 0x20000000)
			for(std::uint32_t k = 0; k < 3; ++k)
			{
				vec a = read_vec(m, t + 0x10 + k * 12);
				if(float length = vlen(a); length > 0) a = vmul(a, 1 / length);
				axes[k] = a;
			}

		// Holding on to walls (flag 0x40 without 0x10: 0x431AD0 picks the resolver 0x43A260; Rayman
		// spread between two pillars, behaviour 27). The move loses its part along the wall normal
		// held last tick (+0x1CC), then the nearest wall carrying collide flag 0x40 (not 0x8000) within
		// H of the body is held: steep (|n.z| under base +0x18) and not behind him (n . Y at least
		// -0.707, 0x49C760). He is turned to face it (0x4394A0: Y = n, X = n x up, Z = X x n, the
		// position moved by 0.9 x (old Z - new Z) so he turns about his middle). With no such wall
		// left he stays put and end flag 0x10000 says so (condition 80 lets him drop). Walls without
		// 0x40, such as the one joining the pillars, only block. H is 0.75 with end flag 0x10, else
		// the move's length x tan 60 degrees, at least 0.45 (0x49C7B8, 0x49C7B0, 0x49C7A0). Ours
		// looks with a sphere at body height instead of sweeping his zones between two positions.
		// The move a wall hold asked for, along the wall: what the speed is made of. The hold's own
		// corrections (following the face, turning to a new one) aren't speed (0x43A260 works it out
		// first); counting the turn's shift flipped the climb script between left and right on the
		// Learn_31 tree's angled faces (F10 2026-11-24).
		std::optional<vec> held_move;
		if((flags & 0x40) && !(flags & 0x10) && has_collision && !placed && medium_block)
		{
			vec n = read_vec(m, b + 0x1CC);
			vec d = move();
			if(float along = vdot(d, n); vlen(n) > 0.5f)
				for(int i = 0; i < 3; i++)
					d[std::size_t(i)] -= n[std::size_t(i)] * along;
			set_move(d);
			held_move = d;
			const float h = (m.u32(b + base::end_flags) & 0x10) ? 0.75f : std::max(grip_reach, vlen(d) * 1.7320508f);
			const float steep = m.f32(b + 0x18);
			const vec y_axis = axes[1];
			auto holdable = [&](const world_collision::segment_hit& s) {
				return std::abs(s.normal[2]) < steep && vdot(s.normal, y_axis) >= -0.707f;
			};
			const vec centre = vadd(target, vmul(axes[2], grip_height));
			const float radius = body_radius(zone_spheres(m, actor));
			// The exe sweeps the zones along the held normal, from H in front of the moved position to H
			// behind it (0x43A260 -> 0x43EEC0), so the hold reaches H towards and away from the wall but
			// only the sphere's own radius sideways: a gap in the vines or their bottom edge lets go.
			// Ours steps the sphere along that line (after trying where he is); the first touch is held.
			// Climbing down onto a floor lets go (0x43A260: moving down, a zone touching a surface that
			// isn't 0x8000 and 0x435EF0 takes for ground): he stays put with end flag 0x10000, as at the
			// bottom of the Learn_31 tree (r2live, 2026-11-23: end 0x816807 at z 62.53, then walking).
			bool on_floor = false;
			// Only when he wasn't standing already (0x43A260 tests the contact word's ground bit): from
			// the ground, grabbing a wall asks for a slightly downward move, and the check let go at
			// once, so walking into the Bast_20 ladder and web never started a climb (F10 2026-11-24).
			if(d[2] < 0 && !stood_last_tick)
			{
				auto floor = [&](const world_collision::segment_hit& s) {
					return s.normal[2] >= steep && !(material_flags(m, s.material) & 0x8000);
				};
				on_floor = world.sphere_touch(vadd(target, vmul(axes[2], radius)), radius + 0.02f, 0, floor).has_value();
			}
			// Climbable faces on actors count too: the Bast_20 ladder (node 66) is an actor whose
			// sections the script slides out. The wall test found its face and he grabbed, but the hold
			// searched the level only, missed, and dropped him every tick down the ladder (F10
			// 2026-12-01, card 172). The nearer of the two touches is held.
			auto climbable_touch = [&](const vec& at, float r, std::uint16_t flags, const std::function<bool(const world_collision::segment_hit&)>& accept = {})
				-> std::optional<world_collision::segment_hit> {
				auto level = world.sphere_touch(at, r, flags, accept);
				auto other = actors.sphere_touch(at, r, flags, accept);
				if(!level) return other;
				if(!other) return level;
				return vlen(vsub(at, other->point)) < vlen(vsub(at, level->point)) ? other : level;
			};
			auto find_wall = [&]() -> std::optional<world_collision::segment_hit> {
				if(vlen(n) <= 0.5f)
					return climbable_touch(centre, radius + h, climbable_wall, holdable);
				// Where he is first: at a bend the nearest face there is stable, while the first touch
				// from in front flipped between the bend's two faces every tick and each flip turned
				// him (a 0.4 jitter, Learn_31 side vines, F10 2026-11-23).
				if(auto touch = climbable_touch(centre, radius, climbable_wall, holdable))
					return touch;
				const int steps = std::max(2, int(std::ceil(2 * h / (radius * 0.5f))));
				for(int i = 0; i <= steps; ++i)
				{
					const float along = h - 2 * h * float(i) / float(steps);
					if(auto touch = climbable_touch(vadd(centre, vmul(n, along)), radius, climbable_wall, holdable))
						return touch;
				}
				return std::nullopt;
			};
			auto wall = on_floor ? std::nullopt : find_wall();
			if(wall)
			{
				const vec& w = wall->normal;
				const vec unheld = target;
				// Follow the contact plane at the sphere's radius, then resolve overlap with
				// neighboring climbable triangles using the same sphere, including at bends.
				vec held_centre = vadd(centre, vmul(w, radius - vdot(vsub(centre, wall->point), w)));
				for(int pass = 0; pass < 3; ++pass)
				{
					auto overlap = climbable_touch(held_centre, radius, climbable_wall);
					if(!overlap) break;
					const vec offset = vsub(held_centre, overlap->point);
					const float distance = vlen(offset);
					if(radius - distance < 0.0001f) break;
					const vec outward = distance > 0.0001f ? vmul(offset, 1 / distance) : overlap->normal;
					held_centre = vadd(held_centre, vmul(outward, radius - distance));
				}
				target = vadd(target, vsub(held_centre, centre));
				// What sticks out in front of the held surface blocks the body: 0x43A260 keeps a second
				// contact that isn't climbable (0x8000 ones count here), lies at least 45 degrees off the
				// held one (0x49C7A4) and 0.1 in front of it (0x49C7BC), and slides the move along it. At
				// the Learn_31 vine gap that is the 0x8040 underside of the band above: the real game
				// stops his body sphere's top there, 1.8 above his feet (r2live slot 5, 2026-11-23).
				vec body = vadd(target, vmul(axes[2], grip_height));
				auto sticks_out = [&](const world_collision::segment_hit& s) {
					const auto f = material_flags(m, s.material);
					return !((f & climbable_wall) && !(f & surface::no_contact)) && vdot(s.normal, w) < 0.707f &&
						vdot(w, vsub(s.point, wall->point)) > 0.1f;
				};
				for(int pass = 0; pass < 3; ++pass)
				{
					auto block = world.sphere_touch(body, radius, 0, sticks_out, true);
					if(!block) break;
					const vec offset = vsub(body, block->point);
					const float distance = vlen(offset);
					if(radius - distance < 0.0001f) break;
					const vec push = vmul(distance > 0.0001f ? vmul(offset, 1 / distance) : block->normal, radius - distance);
					target = vadd(target, push);
					body = vadd(body, push);
				}
				// Resting (no move asked), a correction under 0.002 is rounding at these coordinates:
				// keep him exactly where he is, as the exe copies the old position back. The noise
				// came out as a speed of about 0.001 that changed direction every tick, and the climb
				// script turned left and right with it after a sideways move (F10 2026-11-23).
				if(vlen(d) < 1e-6f && std::abs(target[0] - unheld[0]) < 0.002f && std::abs(target[1] - unheld[1]) < 0.002f &&
					std::abs(target[2] - unheld[2]) < 0.002f)
					target = unheld;
				wall_grip = world_collision::wall_hit{wall->point, w, wall->material};
				write_vec(m, b + 0x1CC, w);
				if(std::abs(w[0] - y_axis[0]) >= 0.001f || std::abs(w[1] - y_axis[1]) >= 0.001f || std::abs(w[2] - y_axis[2]) >= 0.001f)
				{
					const vec x = { w[1], -w[0], 0.0f };
					const vec z = { x[1] * w[2] - x[2] * w[1], x[2] * w[0] - x[0] * w[2], x[0] * w[1] - x[1] * w[0] };
					for(int i = 0; i < 3; i++)
						target[std::size_t(i)] += 0.9f * (axes[2][std::size_t(i)] - z[std::size_t(i)]);
					const vec turned[3] = { x, w, z };
					for(std::uint32_t k = 0; k < 3; k++)
					{
						// 0x4394A0 -> 0x436E40 rebuilds the scaled matrix from the
						// separate scale, not from the length of a tilted rotation axis.
						float rotation_length = vlen(read_vec(m, t + 0x10 + k * 12));
						float scale = vlen(read_vec(m, t + 0x34 + k * 12));
						if(rotation_length > 1e-6f)
							scale /= rotation_length;
						if(scale < 1e-6f)
							scale = 1;
						write_vec(m, t + 0x10 + k * 12, turned[k]);
						write_vec(m, t + 0x34 + k * 12, vmul(turned[k], scale));
						axes[k] = turned[k];
					}
					if(m.u32(t) < 4)
						m.write<std::uint32_t>(t, 4);
				}
			}
			else
			{
				target = current;
				m.write<std::uint32_t>(b + base::end_flags, m.u32(b + base::end_flags) | 0x10000);
			}
		}

		// Resolve the body sphere against walls before searching for support under the result.
		vec wall_normal{};
		world_collision::wall_hit wall_contact{};
		bool approach_grip = false;
		const vec asked = move();
		vec swept_speed = vmul(asked, 1 / dt);
		bool swept = false;
		bool swept_landed = false;
		std::uint32_t swept_ground_actor = 0;
		if(basic_sweep_enabled(m, b, flags))
		{
			const world_collision swept_actors(vm ? actor_collision_triangles(*vm, super_object, &target) : std::vector<collision_triangle>{}, true);
			swept = sweep_basic_actor(m, super_object, actor, b, t, current, target, swept_speed, dt, world, swept_actors, vm, axes, &swept_landed, &swept_ground_actor);
		}
		const auto zones = swept ? std::vector<zone_sphere>{} : zone_spheres(m, actor);
		// Climbing over a ledge (end flag 0x400000, procedure 297): the exe leaves out floor contacts
		// and those below the height at +0x1EC (0x43EEC0 -> 0x4377F0), so the ledge's own face
		// doesn't hold the actor back while the climb animation carries it over the edge.
		const bool climbing = (m.u32(b + base::end_flags) & 0x400000) != 0;
		const float climb_height = climbing && complex_block ? m.f32(b + 0x1EC) : 0.0f;
		if(!swept && (flags & collides) && has_collision && !placed)
		{
			const float radius = body_radius(zones);
			const bool holding = (flags & 0x40) && !(flags & 0x10);
			vec offset{};
			if(!holding)
				offset = !zones.empty() && zones.front().radius == radius
					? to_world(zones.front().centre) : vec{ 0, 0, radius };
			const auto query_wall = [&](const world_collision& geometry, const vec& centre, float feet, float reach,
				world_collision::wall_hit* contact = nullptr) {
				const float bottom = climbing ? std::max(feet + climb_up, climb_height) : feet + climb_up;
				if(holding)
					return geometry.wall_hold_push(centre[0], centre[1], bottom, feet + body_height, reach, contact,
						&geometry == &world && wall_grip ? &wall_grip->normal : nullptr);
				return geometry.wall_push(centre, reach, bottom, contact, climbing);
			};

			// Keep the requested Z for the floor and ceiling solvers. Sample the path at
			// intervals shorter than the sphere radius so a thin face cannot be crossed
			// between overlap tests at running speed.
			const vec travel = vsub(target, current);
			const int steps = holding ? 1 : std::max(1, int(std::ceil(vlen(travel) / (radius * 0.5f))));
			const int passes = actors.empty() || world.empty() ? 1 : 3;
			const std::array geometries{ &world, &actors };
			vec correction{};
			for(int i = 1; i <= steps; i++)
			{
				const vec sample = i == steps ? target : vadd(current, vmul(travel, float(i) / float(steps)));
				vec centre = vadd(vadd(sample, offset), correction);
				for(int pass = 0; pass < passes; pass++)
				{
					const vec before = centre;
					for(const auto* geometry : geometries)
					{
						const auto push = query_wall(*geometry, centre, sample[2], radius);
						centre[0] += push[0];
						centre[1] += push[1];
						correction[0] += push[0];
						correction[1] += push[1];
					}
					if(centre == before) break;
				}
			}
			target = vadd(target, correction);
			const vec centre = vadd(target, offset);

			// The larger radius is for the report only. Select the nearest real contact,
			// including its triangle normal and the owner of a moving surface.
			// When the body sphere did not penetrate during the step and the move separates from
			// the face, the exe's swept sphere never hits it (0x499440 / 0x437520).
			const bool penetrated_wall = correction != vec{};
			const auto moving_away_xy = [&](const vec& n) {
				return !penetrated_wall && asked[0] * n[0] + asked[1] * n[1] > 0;
			};
			float nearest = holding ? 0.0f : radius + wall_touch;
			for(const auto* geometry : geometries)
			{
				world_collision::wall_hit hit{};
				const auto touch = query_wall(*geometry, centre, target[2], radius + wall_touch, &hit);
				const float length = std::hypot(touch[0], touch[1]);
				if(length <= 1e-6f) continue;
				if(!holding && moving_away_xy(hit.normal) && vdot(asked, hit.normal) > 0) continue;
				// The hold query ranks its clearance by the size of the horizontal correction.
				const float distance = holding ? -length : vlen(vsub(centre, hit.point));
				if(distance >= nearest) continue;
				nearest = distance;
				wall_contact = hit;
				wall_normal = { touch[0] / length, touch[1] / length, 0 };
			}
			// A vine Rayman isn't facing (just after jumping off it, turning away) isn't his wall;
			// otherwise the jump's grab test (macro 29, after 80 ms) catches it again.
			if(!holding && !climbing && vm && super_object == vm->main_actor() && wall_normal != vec{}
				&& (material_flags(m, wall_contact.material) & climbable_wall) && vdot(wall_normal, axes[1]) < vine_facing)
			{
				wall_normal = {};
				wall_contact = {};
			}
			if(wall_normal == vec{})
			{
				// Rayman's scripts read slot 2 before selecting the wall-hold resolver.
				// Let its grip sphere find a nearby climbable face on the approach as well,
				// but not while moving horizontally away from it.
				if(!wall_grip && !climbing && !(flags & 0x40) && vm && super_object == vm->main_actor())
				{
					const vec grip_centre = vadd(target, vmul(axes[2], grip_height));
					const auto holdable = [&](const world_collision::segment_hit& s) {
						return std::abs(s.normal[2]) < floor_normal && vdot(s.normal, axes[1]) >= vine_facing
							&& !moving_away_xy(s.normal);
					};
					if(auto grip = world.sphere_touch(grip_centre, radius + grip_reach, climbable_wall, holdable))
					{
						wall_grip = world_collision::wall_hit{ grip->point, grip->normal, grip->material };
						wall_contact = *wall_grip;
						const vec& n = wall_grip->normal;
						if(float horizontal = std::hypot(n[0], n[1]); horizontal > 0)
							wall_normal = { n[0] / horizontal, n[1] / horizontal, 0 };
						// An approach grip at +0.45 is not a body collision; don't slide velocity off it.
						approach_grip = true;
					}
				}
				else if(wall_grip)
				{
					wall_contact = *wall_grip;
					const vec& n = wall_grip->normal;
					if(float horizontal = std::hypot(n[0], n[1]); horizontal > 0)
						wall_normal = { n[0] / horizontal, n[1] / horizontal, 0 };
				}
			}
		}
		const bool on_wall = wall_normal[0] != 0 || wall_normal[1] != 0;

		// Ceilings stop a move up at the top of the body: the head may not pass a surface facing
		// down (the underside of the Learn_10 bridge by the waterfall, the Globox kids' cave roof).
		// Without this a jump rose through them until the floor search found their top.
		// Not only on the way up: a roof that slopes down across the move meets the body from the
		// side (n.z about -0.75, too flat for the walls). Rayman's double jump down the Jail_20 chute
		// flew level into its roof past the top of the jump and came out above it (user trace,
		// 2026-11-08). So any surface facing down between the step height and the top of the head at
		// the target counts: in the air it pushes the actor down under it, on the ground it stops
		// the move across instead (a low roof mustn't press it into the floor).
		std::optional<world_collision::surface_hit> ceiling;
		vec ceiling_point{};
		if(!swept && (flags & collides) && has_collision && !climbing)
		{
			const bool rising = target[2] > current[2];
			const float bottom = std::min(current[2] + head_height - 0.05f, target[2] + climb_up);
			const float top = target[2] + head_height;
			// Hanging states use the 0x10 resolver with gravity off. Follow the vine
			// surface up and down as the hanging animation moves across it.
			if(held_ceiling_last_tick && (flags & (resolver_439730 | has_gravity)) == resolver_439730)
			{
				auto grip_at = [&](float x, float y, float z) {
					const float hang_top = z + hang_height;
					auto grip = surface_at(&world_collision::ceiling_at, x, y, hang_top + climb_up, hang_top - climb_up, true);
					if(grip && !(material_flags(m, grip->material) & surface::ceiling_grip))
						grip.reset();
					return grip;
				};
				auto grip = grip_at(target[0], target[1], target[2]);
				// One leaves the vines by letting go (the scripts turn gravity back on), never by moving
				// off them: past the edge the move slides along it, turned up to 90 degrees and shortened
				// as a slide would be, or stops. With 2.2 the body sphere met a wall at the Learn_30
				// vine's edge; at the real hang height it passes under it.
				if(!grip)
				{
					const float dx = target[0] - current[0], dy = target[1] - current[1];
					for(float degrees : {30.0f, -30.0f, 60.0f, -60.0f, 90.0f, -90.0f})
					{
						const float a = degrees * 3.14159265f / 180, c = std::cos(a), s = std::sin(a);
						const float k = degrees == 90.0f || degrees == -90.0f ? 0.0f : c;
						const float x = current[0] + k * (c * dx - s * dy), y = current[1] + k * (s * dx + c * dy);
						if((grip = grip_at(x, y, current[2])))
						{
							target[0] = x;
							target[1] = y;
							break;
						}
					}
				}
				if(grip)
				{
					ceiling = grip;
					target[2] = grip->height - hang_height;
				}
			}
			if(!ceiling)
				ceiling = surface_at(&world_collision::ceiling_at, target[0], target[1], top, bottom, true);
			if(ceiling)
			{
				ceiling_point = {target[0], target[1], ceiling->height};
				// Last tick's ground: this tick's contact word was cleared at the start (end flag 0x4000),
				// so reading it here always said "in the air" and the stop below never ran.
				const bool grounded = stood_last_tick;
				if(rising || !grounded)
					target[2] = std::min(target[2], ceiling->height - head_height);
				else
				{
					target[0] = current[0];
					target[1] = current[1];
				}
			}
		}

		// The floor. The exe gathers contacts with the actor's collision spheres (0x43EEC0).
		std::uint32_t block = m.u32(b + base::contacts);
		bool has_block = block && m.contains(block, contacts_size);
		bool landed = false;
		bool slope_move = false;
		std::optional<world_collision::sweep_hit> lip_contact;
		std::uint32_t lip_material = 0;
		vec slope_displacement{};
		world_collision::surface_hit ground{};
		if(!swept && (flags & collides) && has_collision && !climbing)
		{
			bool was_grounded = has_block && stood_last_tick;
			float top = std::max(current[2] + carried[2], target[2]) + climb_up;
			// Following the floor down is for walking; a move up (a jump) leaves it (the exe only
			// refuses moves into a surface).
			// Resolve a newly installed placement against nearby support too. A downward
			// point cast alone can leave an actor just above the floor when its scripts
			// freeze mechanics immediately afterwards (Jail_20's first scene).
			// A take-off is a sudden gain in vertical speed over last tick's (a jump's +12), even when
			// the move still goes down: jumping from the Jail_20 slide at -15 goes on at -3 in the real
			// game (r2live, user recording 2026-11-08) and leaves the slope, which falls away faster.
			// Following the floor down there snapped Rayman back onto it, the slide took him again
			// and the jump fired a second time from a vertical speed of 0, launching him upward.
			// On the ground, rising alone is not a take-off: walking uphill carries the slope's climb
			// in the vertical speed, and at a crest that extrapolated climb overshot the ground, which
			// left it and played the landing roll (Learn_10's small rise by the start and Murfy's
			// stones, user 2026-11-15; the Bast_20 camera bob of card 120). A jump still shows as
			// the sudden gain in vertical speed below.
			// Swim resolver 0x437E60 accepts separation from a solid contact.
			// Swimming has no walking floor-follow: even a gradual ascent leaves it.
			const bool taking_off = ((!was_grounded || (m.u32(b + base::end_flags) & 0x100000)) && target[2] > current[2] + carried[2]) ||
				(dt > 0 && (target[2] - current[2] - carried[2]) / dt > m.f32(b + base::speed + 8) + 4.0f);
			float bottom = target[2] - ((was_grounded || external_placement) && !taking_off ? follow_down : 0.0f);
			float floor_x = target[0], floor_y = target[1];
			auto floor = surface_at(&world_collision::floor_at, floor_x, floor_y, top, bottom);
			bool used_body_sphere = false;
			const bool stood_on_scenery = was_grounded && !m.u32(block + slots_at + slot_size + 0x24);
			if(!floor && stood_on_scenery && !taking_off && !(flags & 0x40))
			{
				// As the centre moves past a lip, a finite edge can still support the sphere.
				// Sweep down at the resolved horizontal position to find the centre's height.
				auto bodies = sweep_zones(m, actor);
				auto body = std::ranges::find_if(bodies, [&](const zone_sphere& z) {
					return z.radius > 0 && (material_flags(m, z.material) & 1);
				});
				if(body != bodies.end())
				{
					used_body_sphere = true;
					const vec offset = to_world(body->centre);
					const float start = std::max(current[2] + carried[2], target[2]) + 0.01f;
					const vec from = vadd({ floor_x, floor_y, start }, offset);
					const vec to = vadd({ floor_x, floor_y, bottom }, offset);
					lip_contact = world.sweep_sphere(from, to, body->radius, floor_normal);
					if(lip_contact)
					{
						target[2] = std::lerp(start, bottom, lip_contact->fraction);
						ground = { target[2], lip_contact->material, lip_contact->normal, lip_contact->actor };
						lip_material = body->material;
						landed = true;
					}
				}
			}
			// Keep the rim probes for moving supports and actors without a selected body sphere.
			if(!floor && !used_body_sphere)
				for(int k = 0; k < 8; k++)
				{
					float angle = float(k) * 0.785398f;
					float x = target[0] + foot_radius * std::cos(angle), y = target[1] + foot_radius * std::sin(angle);
					if(auto f = surface_at(&world_collision::floor_at, x, y, top, bottom); f && (!floor || f->height > floor->height))
					{
						floor = f;
						floor_x = x;
						floor_y = y;
					}
				}
			// Rising (a jump's take-off), the floor stops the move only where it is above the target
			// at the actor's origin. On a slope going up the rim probe ahead touches the floor
			// above the target while the origin's plane is still below it; landing on it there
			// cancelled every take-off running uphill (Learn_10 by the start, user 2026-11-08).
			if(floor && taking_off)
			{
				const float at_origin = floor->height - ((target[0] - floor_x) * floor->normal[0] + (target[1] - floor_y) * floor->normal[1]) / floor->normal[2];
				if(at_origin < target[2])
					floor.reset();
			}
			if(floor)
			{
				vec d = move();
				float into = vdot(d, floor->normal);
				if(gravity && (m.u32(b + base::end_flags) & 0x20000) && floor->normal[2] < 0.999f && into < 0)
				{
					// Inelastic approximation of 0x43B360: retain the move along the contact plane.
					for(int i = 0; i < 3; i++)
						d[std::size_t(i)] -= into * floor->normal[std::size_t(i)];
					slope_displacement = d;
					set_move(d);
					target[2] = floor->height - ((target[0] - floor_x) * floor->normal[0] + (target[1] - floor_y) * floor->normal[1]) / floor->normal[2];
					slope_move = true;
				}
				else
					// The rim probes choose support, but its plane must be evaluated at the
					// actor's origin. Using the highest rim height lifts actors on slopes.
					target[2] = floor->height - ((target[0] - floor_x) * floor->normal[0] + (target[1] - floor_y) * floor->normal[1]) / floor->normal[2];
				ground = *floor;
				landed = true;
			}
			// Diagnostic (OPENRAYMAN_FLOOR_LOG=<file>): every tick Rayman was on the ground and the
			// floor search let him go, with what it searched (card 120 / the Learn_10 crest roll).
			if(was_grounded && !landed && vm && super_object == vm->main_actor())
				if(std::ostream* out = floor_log_stream())
				{
					std::ostream& log = *out;
					auto sectors = vm->collision_sectors(super_object);
					auto all = all_sectors.floor_at(target[0], target[1], top, target[2] - follow_down);
					log << std::format("clock {} current {:.3f} {:.3f} {:.3f} target {:.3f} {:.3f} {:.3f} top {:.3f} bottom {:.3f} taking_off {} sectors",
						vm->clock(), current[0], current[1], current[2], target[0], target[1], target[2], top, bottom, taking_off);
					for(auto s : sectors) log << std::format(" {:#x}", s);
					log << std::format(" | without the sector filter: {}\n", all ? std::format("{:.3f}", all->height) : std::string("nothing"));
					log.flush();
				}
		}
		// 0x43FF20: when the ground support is an edge/vertex tilted more than 10° from vertical
		// (outward.z < 0.9848, 0x49C828), set end flag 0x40 and write the horizontal outward
		// direction to base +0x1FC..+0x204 for condition 101 (Rayman's reflex 3 ledge-slip push).
		if(!swept && (flags & collides))
		{
			const bool edge_slip = lip_contact && lip_contact->edge && lip_contact->outward[2] < 0.9848f;
			write_edge_slip(m, b, edge_slip, lip_contact ? lip_contact->outward : vec{});
		}
		// The contact coefficient enables the second inertia pass next tick (0x432828..0x432896).
		if((flags & 0x20) && gravity && has_block)
		{
			float coefficient = landed && (material_flags(m, ground.material) & 1) ? 1.0f : 0.0f;
			if(flags & 0x80)
				coefficient = landed ? m.f32(b + 0x1C) : 0.0f;
			m.write<float>(b + 0x174, coefficient);
			set_bit(m, b + base::end_flags, 0x20000, coefficient != 0.0f);
		}

		// The water the actor's body is in: the surface of the pond over it between its feet and the
		// top of its body. The exe keeps water out of the floor and wall resolve and makes it a
		// contact of its own (0x43F510, 0x43EEC0); the scripts then test report bit 0x40 and read
		// slot 4 - condition_32, condition_65(function_197(4), 0x4000) - for the water height
		// (function_192(4).z) and its normal (function_190(4)), which macro 36/37 push particles along.
		std::optional<world_collision::surface_hit> water;
		if((flags & collides) && has_collision)
			water = surface_at(&world_collision::water_at, target[0], target[1], target[2] + body_height, target[2]);
		// 0x437E60 (0x438DB1): swim mechanics bit 0x20000 becomes end flag
		// 0x100000. Reject a rise above the water height (0x43EEC0) minus 1.2
		// (0x49C78C), keeping the previous Z and removing vertical response.
		// Include the swept body interval so a large upward move cannot skip it.
		if((m.u32(b + base::end_flags) & 0x100000) && (flags & collides) && has_collision)
			if(auto water_ceiling = surface_at(&world_collision::water_at, target[0], target[1],
				std::max(current[2], target[2]) + body_height, std::min(current[2], target[2]));
				water_ceiling && target[2] > water_ceiling->height - 1.2f)
			{
				target[2] = current[2];
				water = surface_at(&world_collision::water_at, target[0], target[1], target[2] + body_height, target[2]);
			}

		// A surface that only reports being touched, in the water's slot (0x43EEC0): the deadly planes
		// under the pits. The real game kills Rayman 1.4 to 1.7 units past Chase_22's (bayou_full);
		// without the report he fell on until the scripts' own limit, about five seconds.
		std::optional<world_collision::segment_hit> mark;
		if(!water && !swept && (flags & collides) && has_collision && !placed)
		{
			const float radius = body_radius(zones);
			const vec offset = !zones.empty() && zones.front().radius == radius ? to_world(zones.front().centre) : vec{ 0, 0, radius };
			mark = world.mark_touched(vadd(current, offset), vadd(target, offset), radius);
		}

		// The speed the scripts read back (0x436A30); landing drops the vertical part (0x43B337).
		// The exe works it out before the collision step, so being pushed out of a wall isn't speed
		// (the real game's portal release: 0.3 off the wall in one frame, sideways speed -0.07);
		// what went into the wall is taken off instead. Vertically the floor's answer counts.
		vec speed;
		vec along = held_move ? *held_move : asked;
		if(!held_move && on_wall && !approach_grip)
		{
			// 0x437E60 (0x438980..0x438C50): 3D wall slide (slide = 1, bounce = 0). On a steep
			// wall with flag 0x100, preserve the requested vertical move while remaining tangent
			// to the wall (an overhanging face turns upward speed into outward horizontal speed).
			vec n = wall_normal;
			if(const float h = std::hypot(wall_contact.normal[0], wall_contact.normal[1]);
				h > 1e-6f && (wall_contact.normal[0] * wall_normal[0] + wall_contact.normal[1] * wall_normal[1]) > 0.999f * h)
				n = wall_contact.normal;
			if(float into = vdot(along, n); into < 0)
			{
				vec slide = vsub(along, vmul(n, into));
				const float steep = m.f32(b + 0x18);
				if((flags & 0x100) && std::abs(n[2]) <= steep && slide[2] != 0.0f)
				{
					const float ratio = along[2] / slide[2];
					if(ratio > 1.0f)
					{
						// Unnormalized tangent basis of 0x438AB6..0x438B3B:
						// t_h = (0,0,1) x n, t_u = n x t_h (t_u.z = n.x^2 + n.y^2).
						const vec t_h = { -n[1], n[0], 0.0f };
						const vec t_u = { -n[0] * n[2], -n[1] * n[2], n[0] * n[0] + n[1] * n[1] };
						if(t_u[2] > 1e-6f)
						{
							const float a = vdot(t_h, slide);
							const float c = vdot(n, slide);
							const float k = along[2] / t_u[2];
							for(std::size_t i = 0; i < 3; ++i)
								slide[i] = a * t_h[i] + k * t_u[i] + c * n[i];
						}
					}
					else if(ratio > -1.0f)
						slide = vmul(slide, ratio);
				}
				along = slide;
			}
		}
		else if(held_move && on_wall)
			if(float into = along[0] * wall_normal[0] + along[1] * wall_normal[1]; into < 0)
				for(int i = 0; i < 2; i++)
					along[std::size_t(i)] -= wall_normal[std::size_t(i)] * into;
		for(int i = 0; i < 2; i++)
			speed[std::size_t(i)] = along[std::size_t(i)] / dt;
		speed[2] = held_move ? (*held_move)[2] / dt : (target[2] - current[2]) / dt;
		if(slope_move)
			for(int i = 0; i < 3; i++)
				speed[std::size_t(i)] = slope_displacement[std::size_t(i)] / dt;
		// Followed a sloped floor down while sliding (second inertia on, end flag 0x20000): the
		// descent stays in the speed. Zeroing it here once a bump in the Jail_20 chute lifted
		// Rayman left his move pointing away from the slope every tick after, so gravity never
		// reached the slope again and the slide stopped speeding up (the real one keeps a
		// vertical speed of about -5 and gains about 11 units/s each second, r2live).
		else if(landed && gravity && (flags & 0x20) && (m.u32(b + base::end_flags) & 0x20000) && ground.normal[2] < 0.999f && target[2] < current[2] + carried[2])
			speed[2] = (target[2] - current[2]) / dt;
		else if(landed && !lip_contact)
			speed[2] = carried[2] / dt;
		if(swept)
		{
			speed = swept_speed;
			landed = swept_landed;
			ground.actor = swept_ground_actor;
		}
		if(vm)
		{
			std::uint32_t support = landed ? ground.actor : 0;
			std::uint32_t standard = support ? m.u32(vm->actor_of(support) + 4) : 0;
			std::uint32_t own_standard = m.u32(actor + 4);
			const bool movable = standard && m.contains(standard + 0x28) && m.u8(standard + 0x28) == 1;
			const bool rider_movable = own_standard && m.contains(own_standard + 0x28) && m.u8(own_standard + 0x28) == 1;
			// 0x413730: only class-1 supports carry riders; a class-1 actor isn't itself attached.
			if(vm->attachments().contains(super_object))
				support = vm->attachments().at(super_object).actor;
			else if(movable && !rider_movable && (m.u32(b + base::end_flags) & 4) && !(flags & 0x40000000))
			{
				if(auto placement = global_placement(m, support)) vm->supports()[super_object] = { support, *placement };
			}
			else vm->supports().erase(super_object);
			if(complex_block)
				m.write<std::uint32_t>(b + 0x284, vm->attachments().contains(super_object) ? vm->attachments().at(super_object).actor : (vm->supports().contains(super_object) ? vm->supports().at(super_object).actor : 0));
		}
		// 0x431AD0 -> 0x437AF0: end flag 2 records the pivot translation
		// with external motion at +0x1B4. 0x43DDA0 removes it from the next
		// inertia input; otherwise leveling a swimmer adds lasting velocity.
		if(medium_block)
			write_vec(m, b + 0x1B4, vadd(carried, (m.u32(b + base::end_flags) & 2) ? pivot_move : vec{}));
		write_vec(m, b + base::speed, speed);
		// 0x431AD0's end: a medium block's stream speed (+0x184) is used up every tick, so a stream
		// lasts only while a script renews it (the real game's laser door: 4 ticks of 20 units/s,
		// then Rayman stops 2.2 from the beam with flag 0x800 still on). The exe clears +0x190 there
		// too; ours keeps that one for now.
		if(medium_block)
			write_vec(m, b + 0x184, vec{});
		write_vec(m, t + 4, target);
		write_vec(m, b + base::previous_position, target);
		// 0x431AD0: dynamics also records target position and movement for the camera's tracked
		// points when both reporting flags are enabled. Procedure 444 consumes the last tick's data.
		if(has_block && (m.u32(b + base::end_flags) & 0x4004) == 0x4004)
		{
			write_vec(m, block + 0x114, speed);
			m.write<float>(block + 0x120, 1); // 0x431AD0's rotation report coefficient
			write_vec(m, block + 0x14C, target);
		}
		// Condition 27 (0x48A330) reads this ground bit. Take the downward speed from
		// the move before floor resolution (0x43B337), which zeroes the reported speed.
		if(has_block && (flags & collides) && vm && super_object == vm->main_actor() && landed && !stood_last_tick && !water &&
			!external_placement && !lip_contact && asked[2] < 0.0f)
			vm->main_actor_landing_speed = -asked[2] / dt;
		if(!swept && has_block && (flags & collides))
		{
			// The word at +4 is what the scripts read; +0 is this tick's, published at its end
			// (0x43F940). Slot 1 (the ground) and slot 0 (the tick's first contact, the ground
			// being the only one we find) hold the floor's normal, the point under the actor and
			// its game material; nothing touched leaves them clear. Scripts read them through
			// functions 190..197 and conditions 61..64.
			const vec point = lip_contact ? lip_contact->point : target;
			// In the air, a ledge probe (a zone in use whose material has collide flag 0x8: Rayman's
			// is 2 units ahead, 1.9 up, radius 1) touching a grabbable surface (0x4) is the tick's
			// contact instead, with the probe's material as the actor's own (+0x1C). Rayman's macro 3
			// grabs the ledge on it (condition 34 with 0x8, function 193). Seen in the real game with
			// tools/r2live.py: the touch point lies on the ledge's top, 1.0 from the probe's centre.
			// Only report it while descending: a probe can reach the top while Rayman is still rising.
			std::optional<world_collision::segment_hit> probe;
			std::uint32_t probe_material = 0;
			if(!landed && speed[2] < 0.0f && has_collision)
				for(const zone_sphere& z : zones)
				{
					if(!z.in_use || !(material_flags(m, z.material) & ledge_probe))
						continue;
					vec c = to_world(z.centre);
					for(int i = 0; i < 3; i++)
						c[std::size_t(i)] += target[std::size_t(i)];
					if((probe = world.sphere_touch(c, z.radius, grabbable)))
					{
						probe_material = z.material;
						break;
					}
				}
			const std::uint32_t own = lip_contact ? lip_material : landed && !zones.empty() ? zones.front().material : probe_material;
			for(std::uint32_t slot : { 0u, 1u })
			{
				std::uint32_t entry = block + slots_at + slot * slot_size;
				write_vec(m, entry + slot_normal, landed ? ground.normal : probe ? probe->normal : vec{});
				write_vec(m, entry + slot_point, landed ? point : probe ? probe->point : vec{});
				m.write<std::uint32_t>(entry + slot_own, landed || probe ? own : 0);
				m.write<std::uint32_t>(entry + slot_material, landed ? ground.material : probe ? probe->material : 0);
				m.write<std::uint32_t>(entry + 0x24, landed ? ground.actor : 0);
			}
			// Slot 4 is the water (0x43F940: report bit 0x40 into slots_at + 4 * slot_size), with
			// the surface's normal, the point on it above the actor and its game material; the
			// word's 0x40 bit alongside the ground's. Out of the water both are cleared.
			// Slot 2 is a wall (bit 0x4): the way it pushed the actor out, and where. Rayman's macro 40
			// bounces his push (var87) off it, which ends the portal hop against the tablet's wall.
			std::uint32_t word = (landed || probe ? on_ground : 0) | (water || mark ? in_water : 0) |
				(on_wall ? against_wall : 0) | (ceiling ? against_ceiling : 0);
			// The same diagnostic at the point the contact is written, for every way of losing it:
			// whether the floor search ran at all (collides flag, collision present, not climbing).
			if(stood_last_tick && !(word & on_ground) && vm && super_object == vm->main_actor())
				if(std::ostream* out = floor_log_stream())
				{
					auto unfiltered = all_sectors.floor_at(target[0], target[1], std::max(current[2], target[2]) + climb_up, target[2] - follow_down);
					*out << std::format("contact lost: so {:#x} main {:#x} clock {} current {:.3f} {:.3f} {:.3f} target {:.3f} {:.3f} {:.3f} collides {} has_collision {} climbing {} flags {:#x} end {:#x} | unfiltered floor: {}\n",
						super_object, vm->main_actor(), vm->clock(), current[0], current[1], current[2], target[0], target[1], target[2], (flags & collides) != 0, has_collision, climbing,
						flags, m.u32(b + base::end_flags), unfiltered ? std::format("{:.3f}", unfiltered->height) : std::string("nothing"));
					out->flush();
				}
			m.write<std::uint32_t>(block, word);
			m.write<std::uint32_t>(block + 4, word);
			std::uint32_t wall = block + slots_at + wall_slot * slot_size;
			write_vec(m, wall + slot_normal, on_wall ? wall_contact.normal : vec{});
			write_vec(m, wall + slot_point, on_wall ? wall_contact.point : vec{});
			m.write<std::uint32_t>(wall + slot_own, on_wall && !zones.empty() ? zones.front().material : 0);
			m.write<std::uint32_t>(wall + slot_material, on_wall ? wall_contact.material : 0);
			m.write<std::uint32_t>(wall + 0x24, on_wall ? wall_contact.actor : 0);
			// 0x43F510: a wall contact also becomes the normal a wall hold starts from (+0x1CC),
			// when base +0xC has bit 2, not only the hold itself. Without it the first grab of a
			// vine searched along the last hold's normal, missed, and dropped him (condition 80):
			// he hung in the air re-grabbing for half a second (Learn_31, #166, F10 2026-11-28).
			if(on_wall && (m.u32(b + 0xC) & 2))
				write_vec(m, b + 0x1CC, wall_contact.normal);
			std::uint32_t entry = block + slots_at + water_slot * slot_size;
			const vec water_point = { target[0], target[1], water ? water->height : 0.0f };
			write_vec(m, entry + slot_normal, water ? water->normal : mark ? mark->normal : vec{});
			write_vec(m, entry + slot_point, water ? water_point : mark ? mark->point : vec{});
			m.write<std::uint32_t>(entry + slot_material, water ? water->material : mark ? mark->material : 0);
			entry = block + slots_at + ceiling_slot * slot_size;
			write_vec(m, entry + slot_normal, ceiling ? ceiling->normal : vec{});
			write_vec(m, entry + slot_point, ceiling_point);
			m.write<std::uint32_t>(entry + slot_own, ceiling && !zones.empty() ? zones.front().material : 0);
			m.write<std::uint32_t>(entry + slot_material, ceiling ? ceiling->material : 0);
			m.write<std::uint32_t>(entry + 0x24, ceiling ? ceiling->actor : 0);
		}
		// The script speeds last one tick (0x4327D9).
		m.write<std::uint32_t>(b + base::flags, flags & kept_after_tick);
		for(std::uint32_t at = base::imposed; at < base::speed; at += 4)
			m.write<float>(b + at, 0.0f);
		// 0x4327D9: the newly-installed mechanics' 0x10 lasts one tick. Thereafter inertia must
		// leave out the previous carry displacement (0x43DDA0), rather than accelerating with it.
		set_bit(m, b + base::end_flags, 0x10, false);
		// 0x431AD0 clears no_gravity once the tick has read it: a suppression lasts one tick (a level
		// saved with the bit set kept the actor weightless for good).
		set_bit(m, b + base::end_flags, no_gravity, false);
	}
}
