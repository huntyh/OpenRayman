#pragma once

#include <renderer/shader_parameters.h>
#include <renderer/render_handles.h>

#include <openrayman/cnt_archive.h>
#include <openrayman/geometry.h>
#include <openrayman/game/lum_lights.h>
#include <openrayman/game/shot_lights.h>
#include <openrayman/light.h>

#include <glm/glm.hpp>

#include <cstddef>
#include <array>
#include <chrono>
#include <map>
#include <set>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace openrayman
{
	struct angular_sky_recipe;
	class render_device;

	// Draws a level: its static geometry, and the meshes of its actors wherever they are this
	// frame. Everything is uploaded once per level, grouped into one draw call per texture (per
	// mesh for actors).
	class level_renderer
	{
	public:
		explicit level_renderer(render_device& device);
		~level_renderer();
		level_renderer(const level_renderer&) = delete;
		level_renderer& operator=(const level_renderer&) = delete;

		struct statistics
		{
			std::size_t meshes = 0;
			std::size_t triangles = 0;
			std::size_t textures = 0;
			std::size_t missing_textures = 0;
			std::size_t sprites = 0;
			glm::vec3 min{ 0 }, max{ 0 }; // bounds of all vertices
		};

		// Replaces what's on the GPU with this level's static geometry and the meshes its actors
		// use (in their own space, placed by set_parts). Textures are looked up in `archives`.
		// `sectors` gives the sector of each piece of geometry, whose lights shine on it.
		statistics load(std::span<const placed_geometry> geometry, std::span<const geometric_object> meshes,
			std::span<const std::unique_ptr<cnt_archive>> archives, level_lights lights = {},
			std::span<const std::optional<std::size_t>> sectors = {}, const visual_material* shadow_material = nullptr);

		// A mesh given to load(), placed in the world.
		struct part
		{
			std::size_t mesh = 0;
			glm::mat4 model{ 1 };
			std::optional<std::size_t> sector; // whose lights shine on it; found from where it is if not set
			std::optional<std::size_t> morph_mesh;
			std::uint8_t morph_amount = 0;
			// Drawn by the game's screen pass (procedure 409: the intro's Ubisoft logo, the menu
			// butterfly), not lit by the level: see lights_for.
			bool screen = false;
			// Its actor's transparency level (procedures 11 and 12), 0..1; below 1 it's drawn blended.
			float alpha = 1;
			std::optional<std::uint8_t> colour_set; // absent: single-LOD default; zero explicitly disables it
			bool no_lights = false; // super object +0x30 bit 0x20000, exe 0x45C450 / 0x426BD0
			// Its actor's own light (actor +0x1C holder +0x2C, pushed by 0x45C450 on top of the
			// sector's): the Ski_10 dream keeper's grey parallel light (card 244).
			std::optional<light> own_light;
			float pull = 0; // drawn this much closer to the camera, the same size on the screen (eye_portals.h)
		};

		// What to draw of the actors this frame. Parts naming a mesh that wasn't loaded are skipped.
		void set_parts(std::vector<part> parts) { m_parts = std::move(parts); }
		// The cutscene bars, in parts of the picture's height: black above `top` and below `bottom`. The
		// game narrows only its world view (0x500458); the screen pass has a view of its own (0x5004D4),
		// so its objects show over the bars. With such parts this frame draw() draws the bars under them;
		// without, they are left to the overlay. take_bars_drawn() tells which.
		void set_bars(float top, float bottom) { m_bar_top = top, m_bar_bottom = bottom; }
		bool take_bars_drawn() { return std::exchange(m_bars_drawn, false); }
		// The pieces of scripted scenery (by their place in load's geometry) hidden just now.
		void set_hidden_scenery(std::set<std::size_t> hidden) { m_hidden_scenery = std::move(hidden); }

		// An actor's shadow this frame: a blob on the ground below it, turned with it.
		struct shadow
		{
			glm::mat4 actor{ 1 };
			glm::vec2 size{ 1 }; // half its extent along the actor's X and Y
		};
		void set_shadows(std::vector<shadow> shadows) { m_shadows = std::move(shadows); }

		// The materials scripts start particles with (procedure 503), by game material address.
		void load_effect_materials(const std::map<std::uint32_t, visual_material>& materials,
			std::span<const std::unique_ptr<cnt_archive>> archives);

		// A particle this frame: a rectangle facing the camera (or lying flat on the ground, like
		// a ripple), faded by alpha (0..1).
		struct particle
		{
			glm::vec3 center{ 0 };
			float half_size = 0;
			float alpha = 1;
			std::uint32_t material = 0; // a game material given to load_effect_materials
			float half_height = -1;     // its own half height; below 0 the same as half_size
			bool flat = false;          // in the world's X/Y plane instead of facing the camera
			float age = -1;             // seconds since it began: an animated texture plays once from
			                            // there; below 0 it follows the level's clock
			// Kind 163 (flags 0x60000000): a beam drawn as a flat ribbon from center to here, 0.8
			// wide, instead of a square (0x460A10 case 0x60000000).
			glm::vec3 end{ 0 };
			bool segment = false;
			// 0x460A10 draw modes 0x3/0x4/0x5: a quad on these two half axes instead of a
			// camera-facing or ground-flat square (a slide streak, a hit ribbon).
			bool oriented = false;
			glm::vec3 axis_x{ 0 }, axis_y{ 0 };
			// Ours (card 53): an oriented quad that samples only a thin band of the texture's rim
			// (u 0.3..0.7 along axis_y, v 0..0.12 across), for wake arms made of a ripple ring.
			bool rim = false;
		};
		void set_particles(std::vector<particle> particles) { m_particles = std::move(particles); }

		// What the level collides with, drawn see-through over everything when shown: one colour
		// per kind of surface, shaded by which way each triangle faces.
		struct collision_face
		{
			glm::vec3 corners[3]{};
			glm::vec3 normal{ 0, 0, 1 };
			glm::vec4 colour{ 1 };
		};
		void set_collision(std::vector<collision_face> faces) { m_collision = std::move(faces); }
		void set_show_collision(bool show) { m_show_collision = show; }
		// The pause menu (procedure 504, byte 0x4B9BC8): the sector draw 0x44B2E0 skips the level's
		// own geometry, so only the menu's actors show.
		void set_world_hidden(bool hidden) { m_world_hidden = hidden; }
		bool show_collision() const { return m_show_collision; }

		// The clock for animated textures, in seconds.
		void set_time(double seconds) { m_time = seconds; }

		// Sprites turn to face the camera, so this needs the view on its own.
		// `eye` is the view's place as given: taken back out of the matrix it has lost precision.
		void draw(const glm::mat4& view, const glm::mat4& projection, const glm::vec3& eye, const light* fog_override = nullptr, float fog_infinite = 0) const;

		// Keep each triangle's texture lookups inside the copy of the texture it uses (on by
		// default), or not, for comparing edge seams.
		void set_edge_clamp(bool clamp) { m_edge_clamp = clamp; }
		bool edge_clamp() const { return m_edge_clamp; }

		// The game's lights and fog (on by default), or a plain stand-in light for comparing.
		void set_lighting(bool on) { m_lighting = on; }
		bool lighting() const { return m_lighting; }
		// What the game clears the screen with: the background colour of the fog in the camera's
		// sector, if it has fog (and the game's lighting is on).
		std::optional<glm::vec3> background(const glm::vec3& eye) const;
		// The game's luminosity setting: 0.5 is neutral, higher is brighter.
		void set_luminosity(float luminosity) { m_luminosity = luminosity; }
		float luminosity() const { return m_luminosity; }
		// Select the optional, draw-only far scenery recipe for this level (empty for all others).
		void set_visual_improvements(const std::string& level, bool enabled);
		// Before load: key the near-black background of black-keyed textures no pixel of which is
		// exactly black (Visual improvements; takes effect at the next load).
		void set_loose_color_keys(bool enabled) { m_loose_keys = enabled; }
		// Before load: the pirate ship's one brighter panel like the rest (game/ship_panel.h).
		void set_even_ship(bool enabled) { m_even_ship = enabled; }
		// Before load: give the marsh levels' flat forest backdrops (fd_marais01..03) depth, as leaves,
		// far trees and a glow that slide behind each other (marsh_layers.h), and run their water on into the fog (Visual
		// improvements; takes effect at the next load).
		void set_layered_backdrops(const std::string& level, bool enabled);
		// Laser beams this frame (their two ends), lit as line lights when Visual improvements are on.
		void set_beam_lights(std::vector<std::pair<glm::vec3, glm::vec3>> beams) { m_beams = std::move(beams); }
		// Rayman's shots this frame as point lights, strongest first (game/shot_lights.h).
		void set_shot_lights(std::vector<game::shot_light> lights) { m_shot_lights = std::move(lights); }
		// The Lums drawn this frame and the game's time; draw lights the ones near its eye (game/lum_lights.h).
		void set_lums(std::vector<game::lum_lights::lum> lums, double seconds) { m_lums = std::move(lums); m_lums_time = seconds; }
		// The pirates' lanterns' body centres, when their glow is on (Visual improvements); else none.
		std::span<const glm::vec3> lanterns() const { return m_lanterns_glow ? std::span<const glm::vec3>(m_lanterns) : std::span<const glm::vec3>(); }

	private:
		// Drawn in this order: solid surfaces first, then see-through ones over them.
		enum class blend
		{
			none,     // opaque, hard-edged alpha cut out
			alpha,    // soft alpha (mist, clouds)
			additive, // glows and light
		};

		// Which side of a triangle is drawn, from its material's flags (cull_for).
		enum class cull : std::uint8_t { none, keep_positive, keep_negative };
		// Visual material flag 0x400 turns culling on; 0x80000 picks the side, together with the
		// draw flags' 0x02000000 (set: the levels' draw flags are 0xFFFFFFFF), so with it set the
		// drivers keep a positive projected area (exe 0x42A410 ands the two; GliVd1vf.dll 0x1000311B).
		static cull cull_for(std::uint32_t material_flags)
		{
			if(!(material_flags & 0x400))
				return cull::none;
			return material_flags & 0x80000 ? cull::keep_positive : cull::keep_negative;
		}
		struct batch
		{
			texture_handle texture{};
			int first = 0;
			int count = 0;
			blend mode = blend::none;
			int animation = -1; // an animated texture, which replaces `texture` frame by frame
			glm::vec2 scroll{ 0 }; // texture widths per second, in our UV space
			glm::vec4 ambient{ 0 }, diffuse{ 1 }; // the material's colours and alpha
			std::size_t sector = no_sector; // the level's own geometry: the sector it belongs to
			cull faces = cull::none;
			int well = 0; // the star well/lake materials (1 star field, 2 overlay), kept separate from other batches
			bool depth_write = true;
			glm::vec2 scroll_offset{ 0 };
			std::size_t element_order = 0;
			bool pause_swirl = false;
			std::size_t object = no_sector; // scenery scripts can hide: its place in the level's geometry
			// Only identical draw state may share a deferred draw. Ranges and source-object
			// identity are irrelevant: object fog-cull centres and lighting sums are per vertex.
			bool same_state(const batch& b) const
			{
				return texture == b.texture && mode == b.mode && animation == b.animation &&
					scroll == b.scroll && ambient == b.ambient && diffuse == b.diffuse &&
					sector == b.sector && faces == b.faces && well == b.well &&
					depth_write == b.depth_write && scroll_offset == b.scroll_offset && pause_swirl == b.pause_swirl;
			}
		};
		static constexpr std::size_t no_sector = std::size_t(-1);

		// An animated texture: each frame's texture, and when it ends within one loop (seconds).
		struct texture_animation
		{
			std::vector<texture_handle> textures;
			std::vector<float> ends;
			blend mode = blend::none; // includes later frames when the first is invisible
		};

		struct gpu_texture
		{
			texture_handle id{};
			blend mode = blend::none;
			bool mirror_u = false, mirror_v = false;
		};

		struct sprite_instance
		{
			glm::vec3 center;
			glm::vec2 half_size;
			texture_handle texture{};
			blend mode = blend::none;
			glm::vec2 uv_extent{ 1, 1 }; // 2 along a mirrored axis, so the whole image shows
			int animation = -1;
		};

		// A loaded mesh placed per frame (actors' meshes, and the level's cards that turn to the
		// camera): its draw calls, and its sprites in the mesh's own space.
		struct mesh
		{
			std::vector<batch> batches;
			std::vector<sprite_instance> sprites;
			look_at look = look_at::none;
			geometric_object geometry;
			int first = 0;
			std::vector<std::byte> vertices;
			float radius = 0; // the farthest vertex from the mesh's origin, in its own space
		};

		level_light_parameters lights_for(const part& p) const;

		void clear();
		gpu_texture texture_for(const texture_info& info, std::span<const std::unique_ptr<cnt_archive>> archives, statistics& stats);
		gpu_texture marsh_layers(std::span<const std::unique_ptr<cnt_archive>> archives, bool middle);
		// The material's animated texture, uploaded once; -1 if its texture is still.
		int animation_for(const visual_material& material, std::span<const std::unique_ptr<cnt_archive>> archives, statistics& stats);
		// What a batch or sprite shows now.
		texture_handle texture_at(int animation, texture_handle still) const;
		// The frame shown `age` seconds into one run of the animation (the last one after it ends).
		texture_handle texture_once(int animation, texture_handle still, float age) const;


		render_device& m_device;
		bool m_twinkle = false; // Learn_10's well stars twinkle (OPENRAYMAN_TWINKLE=0 off)
		std::optional<glm::vec2> m_fall_foot; // the Hall's waterfall column, its centre seen from above
		bool m_swirl_centre = true;
		bool m_soft_lightning = true;
		bool m_well = false;
		bool m_falls_reversed = false; // the Hall's waterfall foot flows away from the fall (OPENRAYMAN_FALLS=0 off)
		bool m_star_flat = false;   // the Hall's star field as flat planes below its bowl (OPENRAYMAN_STAR_FLOOR=0 off)
		float m_star_floor = 1e30f; // the star field's lowest height, measured at load
		float m_star_texels = 0;    // its texture tiles per world unit, measured at load
		bool m_liquid = false;     // the morbid green liquid sloshes and drifts (OPENRAYMAN_LIQUID=0 off)
		bool m_even_ship = false; // set_even_ship
		bool m_loose_keys = false; // near-black key backgrounds keyed (set_loose_color_keys)
		bool m_layered_backdrops = false; // the marsh forest backdrops in depth layers (set_layered_backdrops)
		std::vector<std::pair<glm::vec3, glm::vec3>> m_beams; // set_beam_lights
		std::vector<game::shot_light> m_shot_lights; // set_shot_lights
		std::vector<game::lum_lights::lum> m_lums; // set_lums
		double m_lums_time = 0;
		mutable game::lum_lights m_lum_lights; // which of them are lit, fading
		bool m_soft_beams = false; // the tower lasers' floor glow fades at its ends and sides (OPENRAYMAN_SOFT_BEAMS=0 off)
		bool m_lanterns_glow = false; // the pirates' lanterns' holes glow and they get a halo (OPENRAYMAN_LANTERNS=0 off)
		std::vector<glm::vec3> m_lanterns; // each lantern's body centre, measured at load
		std::optional<std::size_t> m_mist_sector; // a sector whose fog we turn into green mist (OPENRAYMAN_MIST=0 off)
		bool m_star_sky = false;   // Water_20's star walls show far shells of stars (OPENRAYMAN_STAR_SKY=0 off)
		int m_star_box = -1;       // the first vertex of a box round the camera, for the void between those walls
		bool m_lake = false;       // the Hall of Doors star lake ripples (OPENRAYMAN_LAKE=0 off)
		float m_well_depth = 1.0f; // OPENRAYMAN_WELL_DEPTH scales how deep the star layers lie
		// Depth disabled, tested without writes, or tested with writes.
		enum class scene_depth { off, read, write, count };
		using coverage_pipelines = std::array<pipeline_handle, 2>;
		using depth_pipelines = std::array<coverage_pipelines, std::size_t(scene_depth::count)>;
		using cull_pipelines = std::array<depth_pipelines, std::size_t(pipeline_cull::count)>;
		using blend_pipelines = std::array<cull_pipelines, std::size_t(pipeline_blend::count)>;
		std::array<blend_pipelines, 2> m_pipelines; // static/actor and streamed layouts
		pipeline_handle m_shadow_pipeline, m_collision_pipeline;
		vertex_layout_handle m_vao, m_sprite_vao;
		vertex_buffer_handle m_vbo, m_sprite_vbo; // sprite geometry is rebuilt every frame
		index_buffer_handle m_deferred_ebo; // sorted triangle indices into the static/actor vertex buffer
		std::vector<sprite_instance> m_sprites;     // of the static geometry, in world space
		texture_handle m_white{}; // for untextured materials
		std::map<std::string, gpu_texture> m_textures; // by CNT path, id 0 if missing
		std::set<texture_handle> m_lightning_textures;
		std::map<texture_handle, const angular_sky_recipe*> m_angular_skies;
		std::vector<batch> m_batches; // of the static geometry: solid surfaces
		struct see_through
		{
			batch b;
			glm::vec3 center; // drawn farthest first
		};
		std::vector<see_through> m_see_through; // of the static geometry, one per object and texture
		// The marsh levels' forest backdrops (Visual improvements), taken out of the world and drawn
		// first, as distant scenery, with the directions their picture's u and v run in.
		struct marsh_card { batch b; glm::vec3 centre, right, down; float foot, usual_side, usual_down = 0, width = 0; bool bayou = false; };
		std::span<const std::array<float, 3>> m_marsh_path; // where the camera goes in a level whose marsh ends in the open (marsh_paths.h), else empty
		std::vector<marsh_card> m_marsh_cards;
		std::string m_marsh_level;
		struct see_through_triangle
		{
			glm::vec3 centre;
			std::size_t object; // in m_see_through
			int first;        // its first corner in the vertex buffer
			std::array<glm::vec3, 3> corners;
		};
		std::vector<see_through_triangle> m_see_through_triangles; // sorted far to near every frame
		std::vector<mesh> m_meshes;
		float m_bar_top = 0, m_bar_bottom = 1; // set_bars
		mutable bool m_bars_drawn = false;
		std::vector<part> m_parts;
		std::vector<part> m_level_cards; // the level's own cards that turn to the camera
		std::vector<std::size_t> m_level_card_objects; // per card: its batch::object
		std::set<std::size_t> m_hidden_scenery; // by batch::object
		std::vector<glm::vec2> m_tar_feet; // where each fall meets the lake, seen from above
		bool m_tar = false; // draw the columns and spread the ring from their feet (OPENRAYMAN_TAR=0 off)
		// The level's solid triangles, three corners each, for finding the ground below a shadow.
		std::vector<glm::vec3> m_floor;
		std::vector<std::size_t> m_floor_sector; // per triangle of m_floor
		std::vector<std::size_t> m_floor_object; // the same, batch::object
		// Our backdrop and sky sectors (drawn far behind everything) catch no shadows.
		bool catches_shadow(std::size_t triangle) const;
		// The nearest ground straight below a point (within a few units): where, and which way it faces.
		std::optional<std::pair<glm::vec3, glm::vec3>> ground_below(const glm::vec3& from) const;
		texture_handle m_shadow_texture{};
		std::vector<shadow> m_shadows;
		std::set<texture_handle> m_solid_cores; // soft textures whose nearly opaque middle is drawn solid
		std::set<texture_handle> m_cutouts;
		std::map<std::size_t, batch> m_skies; // by sector: the sky's texture and where the dome is
		std::vector<texture_animation> m_animations;
		std::map<std::uint32_t, int> m_animation_by_material; // by visual material address
		std::map<std::uint32_t, sprite_instance> m_effect_materials; // by game material address
		std::vector<particle> m_particles;
		std::vector<collision_face> m_collision;
		bool m_show_collision = false;
		double m_time = 0;
		bool m_edge_clamp = true;
		bool m_lighting = true;
		float m_luminosity = 0.5f;
		level_lights m_lights;
		std::vector<std::size_t> m_backdrop_sectors;
		std::vector<std::size_t> m_backdrop_skies;
		glm::vec3 m_backdrop_anchor{ 0 };
		float m_backdrop_parallax = 0.1f;
		float m_sky_parallax = 0.02f;
		float m_sky_stretch = 4.0f, m_sky_drift = 0.25f, m_sky_haze = 0.3f;
		std::optional<float> m_sky_floor;
		// The camera's sector, kept from frame to frame as the exe does (level_lights::follow), and
		// the sectors drawn while the camera is in it: itself and its +0x24 list (0x44B2E0).
		mutable std::optional<std::size_t> m_camera_sector;
		mutable std::vector<bool> m_drawn_sectors;
		mutable std::optional<glm::vec3> m_background; // the last screen clear colour a fog gave
		bool m_world_hidden = false;
		// When the pause background first drew in this level: its waves move at 60 frames a second
		// of real time, as at the game's frame rate, not one step per drawn frame (faster at 144 Hz).
		mutable std::optional<std::chrono::steady_clock::time_point> m_pause_background_start;
		bool drawn(std::size_t sector) const
		{
			// Actors' meshes have no sector and stay; the pause hides the level's sectors only.
			if(m_world_hidden)
				return sector == no_sector;
			return sector == no_sector || sector >= m_drawn_sectors.size() || m_drawn_sectors[sector];
		}
		void follow_camera(const glm::vec3& eye) const;
	};
}
