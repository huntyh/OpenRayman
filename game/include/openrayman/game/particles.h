#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <random>
#include <unordered_map>
#include <vector>

namespace openrayman::game
{
	// The game's small particles: sprites that scripts start with procedure 503 (the effect spawner,
	// 0x463390) and that live on their own for a moment. Pool 0x4E5800, added by 0x4600C0, moved and
	// faded by 0x4607E0 / 0x461120 every frame. See docs/formats/particles.md.
	class particles
	{
	public:
		using vec3 = std::array<float, 3>;

		struct particle
		{
			int type = 0;          // the exe's particle type (low byte of its flags)
			vec3 position{};
			// Kind 163 (the Hall of Doors' beams, flags 0x60000000) is a segment: the exe keeps its
			// second point at +0x18 and draws a ribbon between the two instead of a square.
			vec3 end{};
			vec3 motion{};         // type 11: a speed; type 14: the point it glides to
			float size = 0;        // half its width and height
			float alpha = 0;       // 0..255
			int fade = 0;          // 0 fading in, 1 holding, 2 fading out (type 11)
			double since = 0;      // when the current fade step began (seconds)
			float hold = 0;        // how long it stays fully visible (seconds)
			float wobble = 0;      // type 11: radius of its circling, and how fast it turns
			bool leaves_ripple = true; // a drop (0x20000) landing: false = just gone (small_splash)
			float turn = 0;
			vec3 ground{ 0, 0, 1 }; // ours: which way the ground under a slide streak faces (kind 8)
			float grow = 0;        // ours: a wake arm lengthens this much a second (card 53)
			std::uint32_t material = 0; // a game material
			// The water effects (kinds 7, 39, 60, 62) follow the exe's flag word (+0 of a pool entry):
			// the low byte is the type (0 stays, 1 falls, 3 drifts), 0xF00 how fast it grows, 0xF000
			// how fast it fades, 0x10000 "dies after `life` seconds", 0x20000 "turns into a ripple
			// when it falls to `floor`", 0x10000000 drawn flat on the ground, 0x8000000 drawn
			// standing on its point. 0 for the older effects (types 11 and 14 above).
			std::uint32_t flags = 0;
			float height = 0;      // half its height (size is half its width)
			float draw_value = 1;  // pool +0x38; the PC draw restores it to 0x4E1068
			double born = 0;
			float life = 0;        // +0x3C: seconds to live with 0x10000, the floor with 0x20000
			// How long its material's animated texture runs, 0 for a still one. A particle plays it
			// once from its birth and is gone when it ends (0x424C00 with 0x4A7278 set).
			float animation = 0;
		};
		struct screen_rectangle
		{
			vec3 first{}, second{}; // viewport percentages
			float alpha = 0;
			double born = 0;
		};
		struct screen_image
		{
			vec3 first{}, second{};
			std::uint32_t material = 0;
			int slot = 0;
			double born = 0;
			std::uint32_t owner = 0; // the actor (super object) whose script drew it
			// Ours: a piece of the edge HUD, which stays at its screen edge at wide window sizes
			// instead of moving into the centred 4:3 area with everything else (docs/formats/text.md).
			bool edge = false;
		};

		// Kind 120's gauge slots (0x460530, table 0x4E0F20, drawn by 0x460670): two percent corners,
		// filled from the first (or from the bottom when taller than wide) with `material` up to
		// `fill` percent, the rest with `track`, the material kind 50 last named (0x4B9ADC).
		struct screen_bar
		{
			vec3 first{}, second{};
			float fill = 0;
			int alpha = 0;
			std::uint32_t material = 0, track = 0;
			int slot = 0;
			std::uint32_t owner = 0; // the actor (super object) whose script drew it
		};

		// Procedure 503's arguments: effect kind, a point, a vector, a game material, a number.
		// `animation` gives how long a game material's animated texture runs (0 for a still one).
		// `owner` is the actor whose script made the call (kept for the screen pictures and gauges).
		// `grounded`: the caller stands on the ground (its contact flag 0x1), so a ripple of
		// kind 7 comes from wading, not swimming (ours, card 53: foot splashes).
		// `ground`: which way the ground at the point faces; slide streaks (kind 8) lie along it.
		void start(int kind, const vec3& point, const vec3& vector, std::uint32_t material, float number, double now, std::uint32_t owner = 0, bool grounded = false,
			const vec3& ground = { 0, 0, 1 });
		void set_animation_lengths(std::function<float(std::uint32_t)> lengths) { m_animation_length = std::move(lengths); }
		bool richer_water = false;
		// When this actor's script last drew the streaks at its feet (kind 8: a slide, the water-ski
		// ride), in seconds; -1 if it never did.
		double last_streaks(std::uint32_t owner) const
		{
			const auto found = m_streaks.find(owner);
			return found == m_streaks.end() ? -1 : found->second;
		}
		// Ours (with richer_water): a small fish breaks the surface at `point`: one small ring and a
		// few small drops, made like the game's own (kinds 7 and 60) in the same materials.
		void small_splash(const vec3& point, double now);
		// Ours (card 53): the drop and foam materials to use before the scripts have named them.
		void set_water_materials(std::uint32_t drops, std::uint32_t foam, std::uint32_t rings = 0) { m_drop_material = drops; m_foam_material = foam; m_ring_material = rings; } // Visual improvements: drops and foam on running ripples (card 53)
		// A kind-163 beam (flags 0x60000000): the exe draws it as a ribbon between `position` and
		// `end` instead of a camera-facing square (0x460A10 case 0x60000000).
		static bool is_segment(const particle& p) { return (p.flags & 0xF0000000) == 0x60000000; } // draw mode 6 (top nibble), not 7, 0xE, 0xF
		// One tick: moves and fades every particle, and drops those that are done.
		void update(double now, double seconds);
		// Kind 110 is consumed by a draw (0x460A10), independent of game time.
		// Retire the previous tick's rectangles before scripts submit this tick's.
		// Birth times and emitter deadlines belong to the previous level clock.
		void restart_level()
		{
			particles fresh;
			fresh.richer_water = richer_water;
			fresh.set_water_materials(m_drop_material, m_foam_material, m_ring_material);
			fresh.m_animation_length = std::move(m_animation_length);
			*this = std::move(fresh);
		}
		void begin_tick() { m_screen_rectangles.clear(); }

		const std::vector<particle>& all() const { return m_particles; }
		const std::vector<screen_rectangle>& screen_rectangles() const { return m_screen_rectangles; }
		const std::vector<screen_image>& screen_images() const { return m_screen_images; }
		// Takes the screen images in slots first..last out, and puts them back. Ours hides the pause
		// HUD icons (slots 15..21) under its Options page, as the stock Options branch does.
		std::vector<screen_image> take_screen_images(int first, int last);
		void put_back_screen_images(const std::vector<screen_image>& images);
		// Ours: whether this actor has drawn a gauge. The actor that draws the health gauge is the
		// in-game HUD's; its pictures and counters are the edge HUD (docs/formats/text.md).
		bool draws_gauge(std::uint32_t owner) const;
		// The bars as the images 0x460670 paints: the filled part and, below 100 percent, the rest.
		std::vector<screen_image> screen_bar_images() const;
		// The tiled picture of kinds 170/171 (the intro's Rayman 2 logo) as images, painted after
		// the kind-125 ones (0x460670 -> 0x4658B0); empty while its opacity is 0.01 or less.
		std::vector<screen_image> screen_tile_images() const;
		// The composite order of the executable's screen image depths.
		std::vector<screen_image> screen_draw_images(bool paused) const;
		// Where a particle shows now (type 11 circles around its position).
		vec3 shown_at(const particle& p, double now) const;

		// The game's pool holds 150 (including at most 35 secondary particles); ours is bigger, see
		// docs/IMPROVEMENTS.md.
		static constexpr std::size_t capacity = 2000;
		static constexpr std::size_t secondary_capacity = 35;

	private:
		float random(float from, float to);
		float random_draw_value(float from, float to);

		std::vector<particle> m_particles;
		std::vector<screen_rectangle> m_screen_rectangles;
		std::vector<screen_image> m_screen_images;
		std::vector<screen_bar> m_screen_bars;
		// Kinds 170/171 (0x465850, 0x465870): 18 tile materials (0x4E1020, six columns of three),
		// the picture's percent corners (0x4E1600) and its opacity 0..255 (0x4B9B10).
		std::array<std::uint32_t, 18> m_tiles{};
		vec3 m_tiles_first{}, m_tiles_second{};
		float m_tiles_alpha = 0;
		std::uint32_t m_bar_track = 0; // kind 50's material, which the next bars use as their track
		vec3 m_effect_anchor{};      // kind 50's point at 0x4E0F00, reused by kind 52
		float m_line_phase = 0;      // kind 21's shared dot phase (0x4B9B18)
		float m_last_step = 0;
		double m_dust_next = -1;     // kind 10's clock (0x4B9B28)
		double m_mist_next = -1;     // kind 67's clock (0x4B9B20)
		double m_rising_clock = 0; // effect 28 starts at most one particle every 0.05 s
		double m_ripple_clock = 0; // effect 7 starts at most one ripple every 0.2 s (0x4B9B0C)
		double m_bubble_clock = 0;    // kind 26's clock (0x4B9B2C)
		double m_bubble_clock_27 = 0; // kind 27's clock (0x4B9B30)
		std::uint32_t m_ripple_material = 0; // effect 7's material, which falling drops become (0x4B9AD8)
		bool m_fewer = false;      // effect 167's switch (0x4B9AF8): no drops, quieter ripples
		std::uint32_t m_drop_material = 0;  // the last kind-60 material (card 53)
		std::uint32_t m_foam_material = 0;  // the last kind-62 material (card 53)
		std::uint32_t m_ring_material = 0;  // small_splash's ring while no kind 7 has named one
		// Ours (card 53): where each actor's last ripple (kind 7) was, and the speed that gives, so
		// a moving swimmer leaves a V-shaped wake and throws its drops forward.
		struct water_track
		{
			vec3 position{};
			double time = -1;
			vec3 speed{};
			vec3 wake_at{};        // where its last pair of wake lines was laid
			double wake_time = -1;
			double entered = -1;   // when its ripples began after a pause: it landed in the water
			vec3 step_at{};        // where its last foot splash was (wading only)
			double step_time = -1;
			float step_side = 1;   // which foot splashes next (+1 left, -1 right)
			vec3 pending_point{};  // a held-back kind-7 ring in case kind 60 follows on the same tick
			vec3 pending_vector{};
			std::uint32_t pending_material = 0;
			double pending_time = -1;
		};
		std::unordered_map<std::uint32_t, water_track> m_water_tracks;
		std::unordered_map<std::uint32_t, double> m_streaks; // last_streaks
		// 0x4B9AE0: set once a kind-163 beam has started. From then on 0x4607E0 never empties the
		// pool when the pause menu's flag changes, so the beams survive panel 504.
		bool m_persistent = false;

		// Adds a particle the way 0x4600C0 does for the flag-word effects. The pool can move, so use
		// the returned entry right away (nullptr when the pool is full).
		particle* add(std::uint32_t flags, const vec3& point, const vec3& motion, float life, float size,
			std::uint32_t material, double now, float draw_value = 1);
		// A bubble (kinds 26 and 27): the two random circling values 0x4600C0 gives type 7 (+0x0C and
		// +0x14), which the draw turns into a circle around its position.
		void bubble(const vec3& at, const vec3& speed, float life, float size, std::uint32_t material, double now, std::uint32_t flags);
		// 0x463320: the hand of kinds 69 and 71, the point pushed along and square to `vector`.
		static vec3 hand_point(const vec3& point, const vec3& vector);
		// One tick of a flag-word particle (0x461120); false when it is done.
		void step(particle& p, double now, float dt);
		std::mt19937 m_random{ 1999 };
		std::mt19937 m_draw_random{ 1999 }; // unused draw state must not perturb visible jitter
		double m_swirl_next = -1; // op 83: when the next particle is due (0x4B9B24)
		bool m_paused = false;    // the pool's copy of procedure 504's flag (0x4B9B14)
	public:
		// 0x4607E0: when procedure 504's flag changes either way, the pool is emptied — unless a
		// kind-163 beam has started (0x4B9AE0), which keeps the whole pool alive.
		void set_paused(bool paused)
		{
			if(paused != m_paused && !m_persistent)
			{
				m_particles.clear();
				m_swirl_next = -1;
			}
			m_paused = paused;
		}
	private:
		std::function<float(std::uint32_t)> m_animation_length;
	};
}
