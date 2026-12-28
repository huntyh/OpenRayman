#include <openrayman/game/particles.h>

#include <algorithm>
#include <cmath>

namespace openrayman::game
{
	float particles::random(float from, float to)
	{
		// A script's negative number turns a range around (kinds 45, 46, 55); the distribution needs from <= to.
		if(from > to) std::swap(from, to);
		return std::uniform_real_distribution<float>(from, to)(m_random);
	}

	float particles::random_draw_value(float from, float to)
	{
		return std::uniform_real_distribution<float>(from, to)(m_draw_random);
	}

	particles::particle* particles::add(std::uint32_t flags, const vec3& point, const vec3& motion,
		float life, float size, std::uint32_t material, double now, float draw_value)
	{
		if(m_particles.size() >= capacity)
			return nullptr;
		if((flags & 0x80000) && std::ranges::count_if(m_particles,
			[](const particle& p) { return (p.flags & 0x80000) != 0; }) >= secondary_capacity)
			return nullptr;
		particle p;
		p.type = int(flags & 0xFF);
		p.flags = flags;
		p.position = point;
		p.motion = motion;
		p.life = life;
		p.size = size;
		p.height = size;
		p.draw_value = draw_value;
		p.material = material;
		p.born = p.since = now;
		p.animation = m_animation_length ? m_animation_length(material) : 0.0f;
		// Fully visible, except the ripple, which starts at the strength it was given.
		p.alpha = flags == 0x10003300 ? motion[0] : 255;
		// Fading in (0xF000 = 0x7000) starts nearly invisible (0x4600C0).
		if((flags & 0xF000) == 0x7000)
			p.alpha = 5;
		m_particles.push_back(p);
		return &m_particles.back();
	}

	void particles::small_splash(const vec3& point, double now)
	{
		if(!richer_water || m_fewer)
			return;
		// Flat and growing like the ripple a fallen drop leaves, but fainter and gone in under half a
		// second (0x4000), so the six fishes' rings never pile up into a white patch.
		if(const std::uint32_t rings = m_ripple_material ? m_ripple_material : m_ring_material)
			if(particle* p = add(0x10004100, point, {}, 0, 0.12f, rings, now))
				p->alpha = 150;
		if(m_drop_material)
			for(int i = 0; i < 5; i++)
			{
				const vec3 v = { random(-1.2f, 1.2f), random(-1.2f, 1.2f), random(1.5f, 3.2f) };
				if(particle* p = add(0x21001, point, v, point[2], random(0.02f, 0.035f), m_drop_material, now))
					p->leaves_ripple = false;
			}
	}

	void particles::bubble(const vec3& at, const vec3& speed, float life, float size, std::uint32_t material, double now, std::uint32_t flags)
	{
		// 0x4600C0 gives types 7 and 0xB a random radius (+0x0C) and turn rate (+0x14) for the
		// circling the draw (0x460A10) applies around their position.
		if(particle* p = add(flags, at, speed, life, size, material, now))
		{
			p->wobble = random(0.0f, 1.0f) - 0.5f;
			p->turn = random(0.0f, 1.0f) + 1.0f;
		}
	}

	particles::vec3 particles::hand_point(const vec3& point, const vec3& vector)
	{
		// 0x463320: a little along the vector, a little square to it, a tenth of its rise and 0.2 up.
		return { point[0] + 0.13f * vector[0] + 0.3f * vector[1],
			point[1] + 0.13f * vector[1] - 0.3f * vector[0],
			point[2] + 0.1f * vector[2] + 0.2f };
	}

	std::vector<particles::screen_image> particles::take_screen_images(int first, int last)
	{
		std::vector<screen_image> taken;
		std::erase_if(m_screen_images, [&](const screen_image& image) {
			if(image.slot < first || image.slot > last) return false;
			taken.push_back(image);
			return true;
		});
		return taken;
	}

	void particles::put_back_screen_images(const std::vector<screen_image>& images)
	{
		for(const auto& image : images)
		{
			std::erase_if(m_screen_images, [&](const screen_image& other) { return other.slot == image.slot; });
			m_screen_images.push_back(image);
		}
	}

	void particles::start(int kind, const vec3& point, const vec3& vector, std::uint32_t material, float number, double now, std::uint32_t owner, bool grounded, const vec3& ground)
	{
		if(kind == 83)
		{
			// 0x463030 (via 0x4648B0): the pause menu's swirl. Every 0.05 s one particle (flags
			// 0x87007) starts 5 units along `vector` (the camera's sight) from `point` (the camera),
			// 4 below, up to 4 to either side in x and y, rising 2.5..4.5 a second and drifting up to
			// 0.2 sideways; its size is 0.2..0.25 times the number.
			if(m_swirl_next < 0 || m_swirl_next > now + 1)
				m_swirl_next = now;
			if(now < m_swirl_next)
				return;
			m_swirl_next = now + 0.05;
			vec3 at{ point[0] + 5 * vector[0] + random(-4, 4), point[1] + 5 * vector[1] + random(-4, 4), point[2] + 5 * vector[2] - 4 };
			vec3 drift{ random(-0.2f, 0.2f), random(-0.2f, 0.2f), random(2.5f, 4.5f) };
			add(0x87007, at, drift, 0.5f, random(0.2f, 0.25f) * number, material, now);
			return;
		}
		if(kind == 125)
		{
			// 0x4605A0 stores the two percent corners, material and vector.z opacity
			// in a screen-image slot; 0x460600 draws it while its opacity is positive.
			int slot = int(number);
			if(slot >= 0 && slot < 36)
			{
				std::erase_if(m_screen_images, [slot](const screen_image& image) { return image.slot == slot; });
				if(material && vector[2] > 0) m_screen_images.push_back({point, vector, material, slot, now, owner});
			}
			return;
		}
		if(kind == 170)
		{
			// 0x465850: tile `number` of the tiled picture gets the material.
			int tile = int(number);
			if(tile >= 0 && tile < int(m_tiles.size()))
				m_tiles[std::size_t(tile)] = material;
			return;
		}
		if(kind == 171)
		{
			// 0x465870: the picture's corners (point and vector x, y, in viewport percent) and its
			// opacity (the number).
			m_tiles_first = point;
			m_tiles_second = vector;
			m_tiles_alpha = number;
			return;
		}
		if(kind == 50)
		{
			// 0x463390 case 0x32: keeps the point, vector and number for other effects and makes
			// the material the track of the bars that follow (0x4B9ADC).
			m_bar_track = material;
			m_effect_anchor = point;
			return;
		}
		if(kind == 120)
		{
			// 0x4648B0 -> 0x460530: gauge slot `number` (eight of them): corners from the point and
			// vector's x and y, the fill percent from point.z, the opacity from vector.z.
			int slot = int(number);
			if(slot >= 0 && slot < 8)
			{
				std::erase_if(m_screen_bars, [slot](const screen_bar& bar) { return bar.slot == slot; });
				m_screen_bars.push_back({point, vector, point[2], int(vector[2]), material, m_bar_track, slot, owner});
			}
			return;
		}
		if(kind == 110)
		{
			// 0x4648B0 makes type 0x11; 0x460A10 / 0x429820 draw a black
			// percent-of-viewport rectangle once, at the opacity supplied by the script.
			if(material)
				m_screen_rectangles.push_back({point, vector, std::clamp(number, 0.0f, 255.0f), now});
			return;
		}
		if(kind == 1 || kind == 2 || kind == 156)
		{
			// 0x463390 cases 1 and 2: one still particle at the point (0x10000: gone after its life),
			// number + 1 big (0x49C9F8 is -1); case 1 lives 2 s, case 2 as long as the vector's x.
			// Rayman's slide makes a kind-1 puff of dust on a plain floor (behaviour 38, var93).
			add(0x10000, point, {}, kind == 2 ? vector[0] : 2.0f, number + 1.0f, material, now,
				kind == 156 ? 0x1.555554p-2f : 1.0f);
			return;
		}
		if(kind == 21)
		{
			// 0x462A90: the vector is a second point. Each call advances the shared phase
			// by the last pool update's timestep, so consecutive lines can have different phases.
			if(number > 0)
			{
				vec3 spacing{};
				for(int axis = 0; axis < 3; ++axis)
					spacing[axis] = (vector[axis] - point[axis]) / number;
				for(int i = 0; float(i) < number && m_particles.size() < capacity; ++i)
				{
					vec3 at{};
					for(int axis = 0; axis < 3; ++axis)
						at[axis] = point[axis] + (float(i) + m_line_phase) * spacing[axis];
					if(particle* p = add(0x6000, at, {}, 2.0f, 0.7f, material, now)) p->alpha = 400;
				}
			}
			m_line_phase = std::fmod(m_line_phase + 6.123456f * m_last_step, 1.0f);
			return;
		}
		if(kind == 10 || kind == 67)
		{
			// 0x46366F and 0x462E30 have one clock per effect shared by all callers.
			double& next = kind == 10 ? m_dust_next : m_mist_next;
			if(now < next)
				return;
			next = now + (kind == 10 ? 0.1 : 0.05);
			if(kind == 10)
				add(0x1605, point, {}, number, 0.4f, material, now);
			else
			{
				vec3 at{ point[0] + 8 * vector[0] + random(-8, 8),
					point[1] + 8 * vector[1] + random(-8, 8), point[2] + 8 * vector[2] + random(-10, -8) };
				vec3 speed{ random(-0.2f, 0.2f), random(-0.2f, 0.2f), random(2.5f, 4.5f) };
				if(auto* p = add(0xA700B, at, speed, 0.5f, random(0.1f, 0.15f) * number, material, now))
				{
					p->wobble = random(-1.5f, 1.5f);
					p->turn = random(1, 4);
				}
			}
			return;
		}
		if(kind == 11)
		{
			// 0x463716: evenly spaced starts on a ring, moving out and up.
			const float count = std::trunc(vector[1]);
			for(int i = 0; float(i) < count && m_particles.size() < capacity; ++i)
			{
				float angle = 6.28f * float(i) / count;
				vec3 speed{ vector[0] * std::cos(angle), vector[0] * std::sin(angle), 1.53f };
				vec3 at{ point[0] + speed[0], point[1] + speed[1], point[2] };
				add(0x3303, at, speed, number, random(0.2f, 1.2f), material, now, random_draw_value(0.2f, 3.0f));
			}
			return;
		}
		if(kind == 20)
		{
			// 0x463390 case 20: the normalized vector is the normal of the quad.
			float squared = vector[0] * vector[0] + vector[1] * vector[1] + vector[2] * vector[2];
			if(squared > 0.001f)
			{
				float length = std::sqrt(squared);
				add(0x20005400, point, { vector[0] / length, vector[1] / length, vector[2] / length },
					number, 0.5f, material, now);
			}
			return;
		}
		if(kind == 42)
		{
			vec3 at{ point[0] + random(-1, 1), point[1] + random(-1, 1), point[2] };
			vec3 speed{ random(-0.2f, 0.2f), random(-0.2f, 0.2f), random(1, 2) };
			add(0x103, at, speed, 0.01f, random(0.2f, 0.8f), material, now, random_draw_value(0.7f, 1.8f));
			return;
		}
		if(kind == 47 || kind == 48 || kind == 157)
		{
			if(kind == 47)
				add(0x6400, point, {}, 0.01f, number, material, now);
			else if(kind == 157)
				add(0x10006000, point, {}, 2.0f, number, material, now);
			else if(number < 9)
				add(0x10003400, point, {}, 0.1f, number * 0.05f, material, now);
			else
				add(0x10002400, point, {}, 0.1f, number * 0.7f, material, now);
			return;
		}
		if(kind == 51)
		{
			if(auto* p = add(0x50005000, point, {}, 0.1f, 1.0f, material, now))
				p->end = vector;
			return;
		}
		if(kind == 52)
		{
			vec3 at{}, speed{};
			for(int axis = 0; axis < 3; ++axis)
			{
				at[axis] = point[axis] + 4 * vector[axis] + 0.3f * m_effect_anchor[axis] + random(-4, 4);
				speed[axis] = m_effect_anchor[axis] + random(-0.2f, 0.2f);
			}
			add(0x90003, at, speed, 1.0f, random(0.4f, 0.45f), material, now);
			return;
		}
		if(kind == 68)
		{
			for(int i = 0; i < 6; ++i)
			{
				vec3 speed{ random(-1, 1), random(-1, 1), random(-0.2f, 4.0f) };
				add(0x3005, point, speed, number, random(0.05f, 0.12f), material, now);
			}
			return;
		}
		if(kind == 105 || kind == 155)
		{
			const float count = std::trunc(number) + 1;
			for(int i = 0; float(i) < count && m_particles.size() < capacity; ++i)
			{
				vec3 speed{ random(-number, number), random(-number, number), random(-number, number) };
				add(kind == 105 ? 0x3E10 : 0x5003, point, speed, 1.0f, vector[0], material, now);
			}
			return;
		}
		if(kind == 158)
		{
			for(int i = 0; i < 8; ++i)
			{
				float life = random(4, 6.5f);
				vec3 at{}, speed{};
				for(int axis = 0; axis < 3; ++axis)
				{
					at[axis] = point[axis] + random(0, 0.3f) * vector[axis];
					speed[axis] = (life + random(-1.5f, 1.5f)) * vector[axis];
				}
				add(0x2103, at, speed, life, number, material, now, random_draw_value(0.2f, 3.0f));
			}
			return;
		}
		if(kind == 7)
		{
			// 0x46348E: a ripple lying on the water, growing and fading; one every 0.2 s at most.
			// The vector is (strength, -, size): strength over 300 becomes 250.
			m_ripple_material = material;
			// Ours (card 53): how fast the caller moves through the water, from where its last
			// ripple was (smoothed). Kept on every call, also those the clock below turns away.
			vec3 speed{};
			bool landing = false;
			bool fresh = false; // no speed known yet: the first ripple after a pause
			{
				water_track& track = m_water_tracks[owner];
				const double since = now - track.time;
				fresh = track.time < 0 || since >= 1.0;
				if(track.time >= 0 && since > 0.001 && since < 1.0)
					for(int i = 0; i < 3; i++)
						track.speed[i] = 0.5f * track.speed[i] + 0.5f * float((point[i] - track.position[i]) / since);
				else
					track.speed = {};
				track.position = point;
				track.time = now;
				speed = track.speed;
				// Ours: for its first 0.4 s after a landing splash (kind 39, below) the ripple is the
				// round ring, even while moving, and the V wake starts after (user, 2026-11-25:
				// falling in while running showed only the wake). Only the splash marks a landing:
				// a pause in the ripples (standing still in the water makes none) is not one
				// (user, 2026-11-28: starting to run again made the big landing rings).
				landing = track.entered >= 0 && now - track.entered < 0.4;
			}
			vec3 v = vector;
			if(v[0] > 300)
				v[0] = 250;
			const bool richer = richer_water && !m_fewer;
			auto hold = [&]() {
				water_track& track = m_water_tracks[owner];
				track.pending_point = point;
				track.pending_vector = v;
				track.pending_material = material;
				track.pending_time = now;
			};
			// Ours (card 53): with no speed yet the ripple can't tell running from standing, and
			// the round ring it would make is the big one; the next call (a tick later) knows.
			// Keep it in case kind 60 follows on the same tick (a splash without kind 39, such as
			// a piranha leaping out of or diving into water).
			if(richer && fresh && !landing)
			{
				hold();
				return;
			}
			m_water_tracks[owner].pending_time = -1;
			const float pace = std::sqrt(speed[0] * speed[0] + speed[1] * speed[1]);
			const bool moving = richer && pace > 1.5f && !landing;
			if(moving)
			{
				// Ours (docs/IMPROVEMENTS.md, card 53): something moving through water drags a V
				// behind it, not circles. Instead of the ring, pairs of flat wave lines (a thin slice
				// of the ripple texture's rim, see main.cc) are laid down 20 degrees either side of
				// the path, one pair every 0.65 units the swimmer moves (filling in from where the last
				// pair was, so the game's 0.2 s ripple clock leaves no gaps). They stay where the
				// water has them and lengthen only backwards (the front end stays put, so the V
				// doesn't creep forward), and they move outward with the swimmer's speed while they
				// fade (about 1.6 s): the V is tight where the swimmer breaks the water and opens up
				// behind it (user, 2026-11-21).
				water_track& track = m_water_tracks[owner];
				const float fx = speed[0] / pace, fy = speed[1] / pace;
				const float back = 0.94f, out = 0.34f; // cos and sin of 20 degrees
				const float grow = std::min(0.35f * pace, 2.5f);
				const float spread = std::clamp(0.3f * pace, 0.6f, 3.0f);
				const float start = std::max(v[2], 0.3f);
				const float width = std::max(0.1f, v[2] * 0.25f);
				const float alpha = 0.45f * std::min(v[0], 255.0f);
				auto lay = [&](const vec3& where) {
					for(float sign : { 1.0f, -1.0f })
					{
						const float bx = -back * fx - sign * out * fy, by = -back * fy + sign * out * fx;
						const float ox = -sign * fy, oy = sign * fx; // outward, square to the path
						vec3 at = { where[0] + bx * start, where[1] + by * start, where[2] };
						// The middle moves back along the arm as fast as it lengthens (front end
						// fixed) and outward with the spread.
						vec3 drift = { bx * grow + ox * spread, by * grow + oy * spread, 0 };
						if(particle* p = add(0x30002003, at, drift, 0, width, material, now))
						{
							p->end = { bx, by, 0 };
							p->height = start;
							p->grow = grow;
							p->alpha = alpha;
						}
					}
				};
				constexpr float step = 0.65f;
				const float gx = point[0] - track.wake_at[0], gy = point[1] - track.wake_at[1];
				const float gap = std::sqrt(gx * gx + gy * gy);
				if(track.wake_time < 0 || now - track.wake_time > 1.0 || gap > 8.0f)
				{
					lay(point);
					track.wake_at = point;
					track.wake_time = now;
				}
				else if(gap >= step)
				{
					const int count = int(gap / step);
					for(int i = 1; i <= count; i++)
					{
						const float t = float(i) * step / gap;
						vec3 where = { track.wake_at[0] + gx * t, track.wake_at[1] + gy * t,
							track.wake_at[2] + (point[2] - track.wake_at[2]) * t };
						lay(where);
					}
					const float t = float(count) * step / gap;
					track.wake_at = { track.wake_at[0] + gx * t, track.wake_at[1] + gy * t, point[2] };
					track.wake_time = now;
				}
				// Ours (docs/IMPROVEMENTS.md, card 53): wading (on the ground, so not swimming), each
				// foot breaks the water: every 0.9 units a ring wave starts at the left or right foot
				// in turn, a little ahead of the point, and spreads outward (1.3 units a second) while
				// it fades over about a second, so a trail of widening circles follows his steps
				// (user, 2026-11-28). No drops: those are the running ripples' own.
				if(grounded)
				{
					constexpr float stride = 0.9f;
					const float sx = point[0] - track.step_at[0], sy = point[1] - track.step_at[1];
					const float walked = std::sqrt(sx * sx + sy * sy);
					if(track.step_time < 0 || now - track.step_time > 1.0 || walked > 8.0f)
					{
						track.step_at = point;
						track.step_time = now;
					}
					else if(walked >= stride)
					{
						const float side = track.step_side;
						track.step_side = -side;
						track.step_at = point;
						track.step_time = now;
						const vec3 foot = { point[0] + 0.2f * fx - side * 0.22f * fy,
							point[1] + 0.2f * fy + side * 0.22f * fx, point[2] };
						if(particle* p = add(0x10002100, foot, {}, 0, 0.1f, material, now))
							p->alpha = 0.6f * std::min(v[0], 255.0f);
					}
				}
			}
			if(now < m_ripple_clock)
			{
				if(richer && !moving)
					hold();
				return;
			}
			m_ripple_clock = now + 0.2;
			if(!moving)
				add(m_fewer ? 0x10003100 : 0x10003300, point, v, v[0], v[2], material, now);
			// Ours (docs/IMPROVEMENTS.md, card 53): the game only leaves the ripple here. Each
			// running ripple also throws a few drops and foam specks, using the materials of the
			// last landing, carried forward with the swimmer. The ripple clock above already
			// limits this to one batch per 0.2 s.
			if(richer)
			{
				if(m_drop_material)
					for(int i = 0; i < 3; i++)
					{
						vec3 d = { random(-1.5f, 1.5f) + 0.6f * speed[0], random(-1.5f, 1.5f) + 0.6f * speed[1], random(1.5f, 3.5f) };
						add(0x21001, point, d, point[2], random(0.02f, 0.04f), m_drop_material, now);
					}
				if(m_foam_material)
					for(int i = 0; i < 4; i++)
					{
						vec3 f = { random(-0.7f, 0.7f) + 0.3f * speed[0], random(-0.7f, 0.7f) + 0.3f * speed[1], 0 };
						add(0x10003, point, f, random(0.5f, 1.5f), random(0.01f, 0.06f), m_foam_material, now);
					}
			}
			return;
		}
		if(kind == 8)
		{
			// 0x461D80: Rayman's slide draws one streak at each side of him: 0.4 units square to the
			// slide direction, and back along it a random 0 to 0.9 of that direction. 0x30005100
			// draws it flat on the ground along its speed (mode 0x3, see main.cc), 0.2 x 0.8 half
			// size, growing 1.3 a second (0x100) and fading 850 a second (0x5000): gone in 0.3 s.
			float length = std::sqrt(vector[0] * vector[0] + vector[1] * vector[1]);
			if(length < 0.01f)
				return;
			m_streaks[owner] = now;
			float side_gap = 0.4f / length;
			for(int side = 0; side < 2; side++)
			{
				float back = random(0.0f, 1.0f) * 0.9f - 0.9f;
				float sign = side == 0 ? 1.0f : -1.0f;
				vec3 at = { point[0] + back * vector[0] + sign * side_gap * vector[1],
					point[1] + back * vector[1] - sign * side_gap * vector[0],
					point[2] + 0.2f };
				// Ours: on a slope the streak keeps to the ground (straight up is the game's level one).
				if(ground[2] > 0.1f)
					at[2] -= (ground[0] * (at[0] - point[0]) + ground[1] * (at[1] - point[1])) / ground[2];
				if(particle* p = add(0x30005100, at, vector, 200.0f, 0.2f, material, now))
				{
					p->height = 0.8f;
					p->ground = ground;
				}
			}
			return;
		}
		if(kind == 26)
		{
			// 0x463390 case 0x1A: bubbles rising under the water, `number` the surface's height.
			// At most one batch per random 0..0.5 s (0x4B9B2C), and only while the point is below
			// the surface. The three bubbles share one size and one speed, the second and third
			// stepped sideways and up, and only while they stay under the surface.
			if(now < m_bubble_clock)
				return;
			m_bubble_clock = now + random(0.0f, 1.0f) * 0.5;
			if(point[2] > number)
				return;
			float size = random(0.0f, 1.0f) * 0.08f + 0.02f;
			vec3 speed = { 2 * random(0.0f, 1.0f) - 1, 2 * random(0.0f, 1.0f) - 1, 3 * random(0.0f, 1.0f) + 1 };
			vec3 at = point;
			bubble(at, speed, number, size, material, now, 0x40807);
			at[1] += 0.2f;
			at[2] += 0.2f;
			if(at[2] < number)
				bubble(at, speed, number, size, material, now, 0x40807);
			at[2] += 0.1f;
			at[1] -= 0.5f;
			if(at[2] < number)
				bubble(at, speed, number, size, material, now, 0x40807);
			return;
		}
		if(kind == 27)
		{
			// 0x463390 case 0x1B: the same bubbles with their own clock (0x4B9B30) and 0x10807: the
			// same slow growth, but instead of the surface test (0x40000) they live `number` seconds
			// (0x10000, at most 7), with no test on `point`'s height. Up is faster (2 to 4 a second)
			// and all three are always made.
			if(now < m_bubble_clock_27)
				return;
			m_bubble_clock_27 = now + random(0.0f, 1.0f) * 0.5;
			float life = number > 7.0f ? 7.0f : number;
			float size = random(0.0f, 1.0f) * 0.08f + 0.02f;
			vec3 speed = { 2 * random(0.0f, 1.0f) - 1, 2 * random(0.0f, 1.0f) - 1, 2 * random(0.0f, 1.0f) + 2 };
			vec3 at = point;
			bubble(at, speed, life, size, material, now, 0x10807);
			at[1] += 0.2f;
			at[2] += 0.2f;
			bubble(at, speed, life, size, material, now, 0x10807);
			at[2] += 0.1f;
			at[1] -= 0.5f;
			bubble(at, speed, life, size, material, now, 0x10807);
			return;
		}
		if(kind == 69)
		{
			// 0x4648B0 case 0x45: three short ribbons (0x50000000) at the hand (0x463320), each
			// fading out at 2500 a second, whose +0x0C end is a random point 1.5 units around the
			// start.
			vec3 at = hand_point(point, vector);
			for(int i = 0; i < 3; i++)
				if(particle* p = add(0x50006000, at, {}, 0.1f, 5.0f, material, now))
				{
					p->end = { at[0] + 3 * random(0.0f, 1.0f) - 1.5f, at[1] + 3 * random(0.0f, 1.0f) - 1.5f,
						at[2] + 3 * random(0.0f, 1.0f) - 1.5f };
				}
			return;
		}
		if(kind == 71)
		{
			// 0x4648B0 case 0x47: one camera-facing square at the hand (0x463320), number x 0.3
			// half size, fading out at 2500 a second (0x6000). It starts at alpha 500, drawn at 255,
			// so it stays fully bright for 0.1 s before the 0.1 s fade shows.
			vec3 at = hand_point(point, vector);
			if(particle* p = add(0x6000, at, {}, 0.1f, 0.3f * number, material, now))
				p->alpha = 500;
			return;
		}
		if(kind == 39)
		{
			// 0x464188: a splash standing on the point, the vector's Y × 0.5 big, slowly growing
			// and fading over 2.5 s.
			add(0x8001100, point, {}, 0.01f, vector[1] * 0.5f, material, now);
			// Ours (card 53): the caller landed in water; its next ripples are the round ring,
			// the first one right away (see kind 7).
			m_water_tracks[owner].entered = now;
			m_ripple_clock = now;
			return;
		}
		if(kind == 60)
		{
			// 0x462460: ten drops thrown up and out (±3 across, 2 to 6 up), 0.03 to 0.05 big, that
			// fall back and become ripples on the point's height.
			m_drop_material = material;
			if(m_fewer)
				return;
			if(richer_water)
			{
				// Ours (card 53): water drops belong to a splash (entry or exit), not wading or
				// swimming. Many actors (such as jumping piranhas) call kind 7 then kind 60 without
				// kind 39: emit any kind-7 ring held back on this tick, mark the splash so a kind 7
				// right after also rings, and clear the swimming speed track so two splashes under
				// a second apart aren't misread as a wake.
				water_track& track = m_water_tracks[owner];
				const bool ripple_this_tick = track.time == now;
				track.entered = now;
				track.time = -1;
				track.speed = {};
				if(track.pending_time >= 0 && now >= track.pending_time && now - track.pending_time < 0.05)
				{
					add(0x10003300, track.pending_point, track.pending_vector,
						track.pending_vector[0], track.pending_vector[2], track.pending_material, now);
					track.pending_time = -1;
					m_ripple_clock = now + 0.2;
				}
				else if(!ripple_this_tick)
					m_ripple_clock = now;
			}
			for(int i = 0; i < 10; i++)
			{
				vec3 v = { random(-3, 3), random(-3, 3), random(2, 6) };
				add(0x21001, point, v, point[2], random(0.03f, 0.05f), material, now);
			}
			return;
		}
		if(kind == 62)
		{
			// 0x462580: ten specks of foam drifting out flat (±1 a second) for 1 to 3 seconds,
			// 0.01 to 0.10 big.
			m_foam_material = material;
			for(int i = 0; i < 10; i++)
			{
				vec3 v = { random(-1, 1), random(-1, 1), 0 };
				float size = random(0.01f, 0.10f);
				add(0x10003, point, v, m_fewer ? random(0.2f, 1.0f) : random(1, 3), size, material, now);
			}
			return;
		}
		if(kind == 46)
		{
			// 0x463390 case 46: two growing puffs, the second displaced in world X/Y.
			add(0x100, point, {}, 0.01f, number * 0.5f, material, now, 0.7f);
			vec3 offset = point;
			offset[0] += random(-2 * number, 2 * number);
			offset[1] += random(-2 * number, 2 * number);
			add(0x100, offset, {}, 0.01f, number * 0.5f, material, now, 1.25f);
			return;
		}
		if(kind == 49)
		{
			auto count = m_particles.size();
			add(0x5a00, point, {}, 255, number * 0.7f, material, now);
			if(m_particles.size() != count) m_particles.back().alpha = 300;
			return;
		}
		if(kind == 99)
		{
			// 0x464b33: one flash and trunc((number + 1) * 4) falling sparks.
			add(0x4500, point, {}, number, random(0.5f, 0.8f), material, now);
			for(int i = 0, count = std::max(0, int((number + 1) * 4)); i < count && m_particles.size() < capacity; ++i)
			{
				vec3 v = {random(-2, 2), random(-2, 2), random(-0.2f, 6)};
				add(0x3001, point, v, number, random(0.19f, 0.35f), material, now);
			}
			return;
		}
		if(kind == 30)
		{
			// 0x463ECE: a stationary flash and number sparks in world axes; the input vector is unused.
			add(0x4500, point, {}, number, random(0.5f, 0.8f), material, now);
			for(int i = 0; i < int(number) && m_particles.size() < capacity; ++i)
			{
				vec3 v = { random(-2, 2), random(-2, 2), random(-0.2f, 3.0f) };
				add(0x3001, point, v, number, random(0.1f, 0.15f), material, now);
			}
			return;
		}
		if(kind == 15)
		{
			// 0x462860: eight fiery sprites, offset and launched along the supplied direction.
			for(int i = 0; i < 8; ++i)
			{
				float draw_value = random(0.2f, 3.0f);
				float offset = random(-0.5f, 0.8f), speed = random(0.5f, 2.2f) * number;
				float size = random(0.8f, 1.5f);
				vec3 at{}, motion{};
				for(int k = 0; k < 3; ++k) { at[k] = point[k] + offset * vector[k]; motion[k] = speed * vector[k]; }
				add(0x3009, at, motion, speed, size, material, now, draw_value);
			}
			return;
		}
		if(kind == 9)
		{
			// 0x463569: a burst at the point: a flash that shrinks (0x500) and fades fast (0x4000),
			// 0.5 to 0.8 big, and eight sparks that fall (type 1) and fade, flying up to 2 a second
			// sideways and -0.2 to 6 up, 0.19 to 0.35 big. The portal makes three when it starts.
			float flash = random(0.5f, 0.8f);
			add(0x4500, point, vec3{}, number, flash, material, now);
			for(int i = 0; i < 8; i++)
			{
				vec3 v = { random(-2, 2), random(-2, 2), random(-0.2f, 6.0f) };
				add(0x3001, point, v, number, random(0.19f, 0.35f), material, now);
			}
			return;
		}
		if(kind == 5)
		{
			// 0x461B10: four smoke puffs 0.6 above the point, each from its own offset and drifting
			// its own way (type 3), growing at 1.3 and fading at 100 a second (0x1103). A breaking
			// cage makes one. Each also keeps its own random 0.7..2 at +0x38.
			struct puff { vec3 offset, motion; float size, height; };
			static constexpr puff puffs[] = {
				{ { 0, 0.5f, 1.4f }, { 1.0f, 0.56f, -0.53f }, 0.8f, 0.8f },
				{ { 0, -0.5f, 2.1f }, { -0.5f, -0.98f, 0.23f }, 0.5f, 0.6f },
				{ { 0, 0.5f, 0.1f }, { 0.5f, 0.16f, 0.13f }, 0.3f, 0.3f },
				{ { 0, -0.5f, 0.6f }, { 1.0f, -0.29f, -0.63f }, 1.0f, 1.0f },
			};
			for(const puff& f : puffs)
			{
				if(auto* p = add(0x1103, { point[0] + f.offset[0], point[1] + f.offset[1], point[2] + f.offset[2] },
					f.motion, number, f.size, material, now, random_draw_value(0.7f, 2.0f)))
					p->height = f.height;
			}
			return;
		}
		if(kind == 45)
		{
			// 0x463390 case 0x2D: nine sparks from the point that fall (type 1), shrink at 0.5 and
			// fade at 160 a second (0x2501), living `number` seconds; each flies up to 2 × number a
			// second sideways and -0.2 to 6 × number up, 0.16 to 0.8 × number big. A breaking cage
			// makes three, one per sparkle material: its golden burst.
			for(int i = 0; i < 9; i++)
			{
				vec3 v = { random(-2 * number, 2 * number), random(-2 * number, 2 * number), random(-0.2f * number, 6 * number) };
				add(0x2501, point, v, number, random(0.16f * number, 0.8f * number), material, now);
			}
			return;
		}
		if(kind == 55)
		{
			// 0x46469A: vector.y + 1 motes drifting (type 3) from the point, each axis up to `number`
			// a second either way, vector.x big, fading at 260 a second. The spinning portal asks
			// for two every frame: the swirl of sparkles around it.
			int count = int(vector[1]) + 1;
			for(int i = 0; i < count; i++)
			{
				vec3 v = { random(-number, number), random(-number, number), random(-number, number) };
				add(0x3003, point, v, 1.0f, vector[0], material, now);
			}
			return;
		}
		if(kind == 175)
		{
			// 0x4648B0 case 0xAF: twelve sparks drawn from around the vector's point (Rayman's chest,
			// for the portal) into the point (the portal). Each starts number × 0.5 away, in a
			// direction mixed from two axes square to the line between the points (0x4656E0) with
			// a random -8..8 of each per axis, 0.05 to 0.30 big, and travels a ninth of its gap
			// each frame for eight frames (type 0x12, 0x4600C0 / 0x461120).
			vec3 d{};
			float length = 0;
			for(int i = 0; i < 3; i++)
			{
				d[i] = vector[i] - point[i];
				length += d[i] * d[i];
			}
			if(number == 0 || length == 0)
				return;
			length = std::sqrt(length);
			for(float& x : d)
				x /= length;
			// Two axes square to d: the largest of d's three plain perpendiculars, and d × that.
			vec3 u = { -d[1], d[0], 0 };
			float best = u[0] * u[0] + u[1] * u[1];
			if(float l = d[2] * d[2] + d[1] * d[1]; l > best)
				u = { 0, -d[2], d[1] }, best = l;
			if(float l = d[2] * d[2] + d[0] * d[0]; l > best)
				u = { -d[2], 0, d[0] }, best = l;
			for(float& x : u)
				x /= std::sqrt(best);
			vec3 w = { d[1] * u[2] - d[2] * u[1], d[2] * u[0] - d[0] * u[2], d[0] * u[1] - d[1] * u[0] };
			for(int n = 0; n < 12; n++)
			{
				vec3 at{};
				float l = 0;
				for(int i = 0; i < 3; i++)
				{
					at[i] = random(-8, 8) * u[i] + random(-8, 8) * w[i];
					l += at[i] * at[i];
				}
				vec3 motion{};
				for(int i = 0; i < 3; i++)
				{
					if(l != 0)
						at[i] = at[i] / std::sqrt(l) * number * 0.5f;
					at[i] += vector[i];
					motion[i] = (point[i] - at[i]) * (1.0f / 9.0f);
				}
				add(0x12, at, motion, 0, random(0.05f, 0.30f), material, now);
			}
			return;
		}
		if(kind == 163)
		{
			// 0x4648B0 case 0xA3: the Hall of Doors' beams. A persistent segment from the point to
			// the vector (flags 0x60000000, both ends kept, life 0.1, equal sizes 1.0). The pool
			// rejects a pair it already holds in either order, so a script that calls this every
			// tick keeps exactly one beam per pair of doors.
			if(m_particles.size() >= capacity)
				return;
			auto same = [](const vec3& a, const vec3& b) {
				return a[0] == b[0] && a[1] == b[1] && a[2] == b[2];
			};
			for(const particle& existing : m_particles)
			{
				if(!is_segment(existing))
					continue;
				if((same(existing.position, point) && same(existing.end, vector)) ||
					(same(existing.position, vector) && same(existing.end, point)))
					return;
			}
			add(0x60000000, point, {}, 0.1f, 1.0f, material, now);
			if(!m_particles.empty())
				m_particles.back().end = vector;
			m_persistent = true;
			return;
		}
		if(kind == 167)
		{
			// 0x4648B0 case 0xA7: fewer water effects while the number is over 0.01.
			m_fewer = number > 0.01f;
			return;
		}
		if(m_particles.size() >= capacity)
			return;
		particle p;
		p.material = material;
		if(kind == 23)
		{
			// 0x4639D7: one spark, up to a unit away on each axis, gliding into the point.
			p.type = 14;
			for(int i = 0; i < 3; i++)
				p.position[i] = point[i] + random(-1, 1);
			p.motion = point;
			p.size = random(0.10f, 0.15f);
			p.alpha = 255;
		}
		else if(kind == 28)
		{
			// 0x462C50: a speck in a slab 8 units ahead along the vector (the camera's), 4 to 5 units
			// down, drifting up. One every 0.05 s, however often the scripts ask.
			if(now < m_rising_clock)
				return;
			m_rising_clock = now + 0.05;
			p.type = 11;
			p.position = { point[0] + 8 * vector[0] + random(-4, 4), point[1] + 8 * vector[1] + random(-4, 4),
				point[2] + 8 * vector[2] + random(-5, -4) };
			p.motion = { random(-0.2f, 0.2f), random(-0.2f, 0.2f), random(2.5f, 4.5f) };
			p.size = number * random(0.20f, 0.25f);
			p.wobble = random(-1.5f, 1.5f);
			p.turn = random(1, 4);
			p.alpha = 5;
			p.hold = 0.5f;
		}
		else
			return;
		p.since = p.born = now;
		p.animation = m_animation_length ? m_animation_length(material) : 0.0f;
		m_particles.push_back(p);
	}

	std::vector<particles::screen_image> particles::screen_bar_images() const
	{
		std::vector<screen_image> out;
		for(const screen_bar& bar : m_screen_bars)
		{
			if(bar.alpha <= 0)
				continue;
			float x0 = bar.first[0], y0 = bar.first[1], x1 = bar.second[0], y1 = bar.second[1];
			float a = float(bar.alpha);
			const float fill = std::clamp(float(bar.fill), 0.0f, 100.0f); // a script value past 0..100 drew outside the bar
			auto image = [&](float ax, float ay, float bx, float by, std::uint32_t material) {
				if(material) out.push_back({ vec3{ ax, ay, 0 }, vec3{ bx, by, a }, material, bar.slot, 0, bar.owner, true });
			};
			if(x1 - x0 <= y1 - y0)
			{
				// Taller than wide: fills up from the bottom.
				float top = y1 - (y1 - y0) * fill * 0.01f;
				image(x0, top, x1, y1, bar.material);
				if(fill < 100) image(x0, y0, x1, top, bar.track);
			}
			else
			{
				float right = x0 + (x1 - x0) * fill * 0.01f;
				image(x0, y0, right, y1, bar.material);
				if(fill < 100) image(right, y0, x1, y1, bar.track);
			}
		}
		return out;
	}

	bool particles::draws_gauge(std::uint32_t owner) const
	{
		return owner && std::ranges::any_of(m_screen_bars, [owner](const screen_bar& bar) { return bar.owner == owner; });
	}

	std::vector<particles::screen_image> particles::screen_draw_images(bool paused) const
	{
		// 0x460670: gauges and the title use sprite depth 1. Kind 125's
		// pictures use 0.998, which brings them in front in the PC driver.
		auto images = screen_bar_images();
		std::ranges::stable_sort(images, {}, &screen_image::slot);
		if(!paused)
		{
			auto tiles = screen_tile_images();
			images.insert(images.end(), tiles.begin(), tiles.end());
		}
		const auto pictures_begin = images.size();
		for(auto image : m_screen_images)
		{
			// 0x460600 shows only the pause HUD's slots while the game is paused.
			if(paused && (image.slot < 15 || image.slot > 24))
				continue;
			image.edge = draws_gauge(image.owner);
			images.push_back(image);
		}
		std::ranges::stable_sort(images.begin() + pictures_begin, images.end(), {}, &screen_image::slot);
		return images;
	}

	std::vector<particles::screen_image> particles::screen_tile_images() const
	{
		// 0x4658B0: six columns and three rows between the corners, tile = column * 3 + row (so
		// logo_<column><row>), top to bottom in each column, at the opacity / 255 (0x42A300). The
		// exe rounds the corners and tile sizes down to whole pixels; ours stays in percent.
		std::vector<screen_image> out;
		if(m_tiles_alpha <= 0.01f)
			return out;
		float x0 = m_tiles_first[0], y0 = m_tiles_first[1];
		float w = (m_tiles_second[0] - x0) / 6, h = (m_tiles_second[1] - y0) / 3;
		float a = std::min(m_tiles_alpha, 255.0f);
		for(int column = 0; column < 6; column++)
			for(int row = 0; row < 3; row++)
				if(std::uint32_t material = m_tiles[std::size_t(column * 3 + row)])
					out.push_back({ vec3{ x0 + w * column, y0 + h * row, 0 }, vec3{ x0 + w * (column + 1), y0 + h * (row + 1), a }, material, 100 + column * 3 + row, 0 });
		return out;
	}

	void particles::step(particle& p, double now, float dt)
	{
		// 0x4607E0: past its time.
		if((p.flags & 0x10000) && p.life < now - p.born)
		{
			p.alpha = 0;
			return;
		}
		// 0x4607E0: 0x40000 (the bubbles under the surface) rise until they pass their `life`
		// height, which is the water's surface, and are gone there.
		if((p.flags & 0x40000) && p.life < p.position[2])
		{
			p.alpha = 0;
			return;
		}
		// Moving (0x461120 and 0x4610F0): type 1 and its copies fall - 7 a second squared, type 5
		// -3.5, type 0x10 -46.24; types 1, 3, 4, 5, 7, 0xB and 0x10 move with their speed.
		if(p.type == 1 || p.type == 4)
			p.motion[2] -= 7.0f * dt;
		else if(p.type == 5)
			p.motion[2] -= 3.5f * dt;
		else if(p.type == 0x10)
			p.motion[2] -= 46.24f * dt;
		if(p.type == 9)
			for(float& component : p.motion) component -= 1.6f * dt;
		if(p.type == 9 || p.type == 1 || p.type == 3 || p.type == 4 || p.type == 5 || p.type == 7 ||
			p.type == 0xB || p.type == 0x10)
			for(int i = 0; i < 3; i++)
				p.position[i] += p.motion[i] * dt;
		// 0x460A10: draw mode 0x3 lies flat on the ground along its horizontal speed; with no speed
		// to lie along there is nothing to draw, so the streak is dropped.
		if((p.flags & 0xF0000000) == 0x30000000 &&
			std::sqrt(p.motion[0] * p.motion[0] + p.motion[1] * p.motion[1]) < 0.01f)
			p.alpha = 0;
		// Type 0x12 moves its step every frame and is gone after eight (counted in `life`); frames
		// of the game's 60 a second here.
		if(p.type == 0x12)
		{
			for(int i = 0; i < 3; i++)
				p.position[i] += p.motion[i] * dt * 60;
			if((p.life += dt * 60) >= 8)
				p.alpha = 0;
		}
		// A drop that falls to its floor becomes a small ripple there (only once a ripple material
		// was given), which grows and fades like the others.
		if((p.flags & 0x20000) && !p.leaves_ripple && p.position[2] <= p.life)
			p.alpha = 0;
		else if((p.flags & 0x20000) && m_ripple_material && !(p.flags & 0x80000) && p.position[2] <= p.life)
		{
			p.flags = 0x10003100;
			p.type = 0;
			p.position[2] = p.life;
			p.size = p.height = 0.1f;
			p.alpha = 250;
			p.born = now;
			p.material = m_ripple_material;
			p.animation = m_animation_length ? m_animation_length(p.material) : 0.0f;
		}
		// Size classes (0x461120), on both +0x30 and +0x34: 0x100 grows at 1.3 a second, 0x200 3.7,
		// 0x300 6.5, 0x400 9.5, 0x800 0.05; 0x500 shrinks at 0.5, 0x600 0.2, 0x700 3.5. 0x900 grows
		// its width at 5.3 but its height at 20.5. 0xE00 and 0xF00 are redrawn from a random value
		// every frame.
		switch(p.flags & 0xF00)
		{
		case 0x100: p.size += 1.3f * dt; p.height += 1.3f * dt; break;
		case 0x200: p.size += 3.7f * dt; p.height += 3.7f * dt; break;
		case 0x300: p.size += 6.5f * dt; p.height += 6.5f * dt; break;
		case 0x400: p.size += 9.5f * dt; p.height += 9.5f * dt; break;
		case 0x500: p.size -= 0.5f * dt; p.height -= 0.5f * dt; break;
		case 0x600: p.size -= 0.2f * dt; p.height -= 0.2f * dt; break;
		case 0x700: p.size -= 3.5f * dt; p.height -= 3.5f * dt; break;
		case 0x800: p.size += 0.05f * dt; p.height += 0.05f * dt; break;
		case 0x900: p.size += 5.3f * dt; p.height += 20.5f * dt; break;
		case 0xE00: p.size = p.height = random(0.0f, 1.0f); break;
		case 0xF00: p.size = p.height = random(0.2f, 0.6f); break;
		case 0xa00:
			p.size += 60 * dt; p.height -= 16.5f * dt;
			if(p.size >= 5) p.flags = (p.flags & ~0xf00u) | 0xb00;
			break;
		case 0xb00:
			p.size -= 60 * dt;
			if(p.size <= 1) { p.size = 2; p.flags = (p.flags & ~0xf00u) | 0xd00; }
			break;
		case 0xd00:
			p.size -= 16.5f * dt; p.height += 61.5f * dt;
			if(p.height >= 10) p.alpha = 0;
			break;
		}
		// Ours (card 53): a wake arm lengthens as it slides back, so its near end stays put.
		if(p.grow > 0)
			p.height += p.grow * dt;
		// Shrunk to nothing (or below): the exe parks it at 0.01 and the particle is not drawn
		// again; we set 0.01 and remove it (0x461120 flags it 0x1000000, and update() drops the
		// particle once its alpha is 0).
		if(p.size <= 0)
		{
			p.size = 0.01f;
			p.alpha = 0;
		}
		if(p.height <= 0)
		{
			p.height = 0.01f;
			p.alpha = 0;
		}
		// Fading: 0x1000 at 100 a second, 0x2000 160, 0x3000 260, 0x4000 350, 0x5000 850,
		// 0x6000 2500; 0xA000 fades in at 100 a second.
		switch(p.flags & 0xF000)
		{
		case 0x1000: p.alpha -= 100 * dt; break;
		case 0x2000: p.alpha -= 160 * dt; break;
		case 0x3000: p.alpha -= 260 * dt; break;
		case 0x4000: p.alpha -= 350 * dt; break;
		case 0x5000: p.alpha -= 850 * dt; break;
		case 0x6000: p.alpha -= 2500 * dt; break;
		// 0x461120: 0x7000 fades in at 350 a second; at 255 it holds (0x8000) for `life` seconds,
		// then fades out like 0x3000.
		case 0x7000:
			p.alpha += 350 * dt;
			if(p.alpha >= 255)
			{
				p.alpha = 255;
				p.flags = (p.flags & ~0xF000u) | 0x8000;
				p.since = now;
			}
			break;
		case 0x8000:
			if(p.life < now - p.since)
				p.flags = (p.flags & ~0xF000u) | 0x3000;
			break;
		// 0x9000 is redrawn from a random strength every frame; 0xA000 fades in at 100 a second.
		case 0x9000: p.alpha = random(100.0f, 255.0f); break;
		case 0xA000: p.alpha += 100 * dt; break;
		}
	}

	void particles::update(double now, double seconds)
	{
		const float dt = float(seconds);
		m_last_step = dt;
		for(particle& p : m_particles)
		{
			if(p.animation > 0 && now - p.born >= p.animation)
				p.alpha = 0;
			else if(p.flags)
				step(p, now, dt);
			else if(p.type == 14)
			{
				// 0x4611A4: each axis closes 6.5 times its gap per second, and snaps there within 0.1.
				// The spark is gone as soon as any one axis has arrived (0x4612D9 tests the count
				// against 0, not 3), so it never quite reaches the point.
				int there = 0;
				for(int i = 0; i < 3; i++)
				{
					float gap = p.motion[i] - p.position[i];
					float step = gap * dt * 6.5f;
					if(std::abs(gap) <= 0.1f || std::abs(step) >= std::abs(gap))
					{
						p.position[i] = p.motion[i];
						there++;
					}
					else
						p.position[i] += step;
				}
				if(there > 0)
					p.alpha = 0;
			}
			else if(p.type == 11)
			{
				// 0x4610F0 moves it; alpha class 0x7000 fades in at 350 a second, then (0x8000) it
				// holds for its time, then (0x3000) fades out at 260 a second.
				for(int i = 0; i < 3; i++)
					p.position[i] += p.motion[i] * dt;
				if(p.fade == 0 && (p.alpha += 350 * dt) >= 255)
				{
					p.alpha = 255;
					p.fade = 1;
					p.since = now;
				}
				else if(p.fade == 1 && now - p.since > p.hold)
					p.fade = 2;
				else if(p.fade == 2)
					p.alpha -= 260 * dt;
			}
		}
		// 0x4607E0: an expiring secondary particle with 0x20000 has a 1/7 chance
		// to make a kind-68 burst. Record its point before compaction or insertion.
		struct burst { vec3 at; std::uint32_t material; };
		std::vector<burst> bursts;
		std::erase_if(m_particles, [&](const particle& p) {
			if(p.alpha > 0)
				return false;
			if((p.flags & 0xA0000) == 0xA0000 && random(0, 7) > 6)
				bursts.push_back({ p.position, p.material });
			return true;
		});
		for(const auto& b : bursts)
			start(68, b.at, {}, b.material, 1, now);
	}

	particles::vec3 particles::shown_at(const particle& p, double now) const
	{
		// 0x460A10: types 7 and 0xB of the flag-word particles are drawn circling their position,
		// from their birth (the bubbles, kinds 26 and 27).
		if(p.flags && (p.type == 7 || p.type == 0xB))
		{
			float t = float(now - p.born) * p.turn;
			float s = std::sin(t), c = std::cos(t);
			return { p.position[0] + p.wobble * s, p.position[1] + p.wobble * c, p.position[2] + p.wobble * (s + c) };
		}
		if(p.type != 11)
			return p.position;
		// 0x460A60: drawn circling its position; the angle runs from its last fade step.
		float t = float(now - p.since) * p.turn;
		float s = std::sin(t), c = std::cos(t);
		return { p.position[0] + p.wobble * s, p.position[1] + p.wobble * c, p.position[2] + p.wobble * (s + c) };
	}
}
