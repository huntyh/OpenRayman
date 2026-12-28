#include <renderer/submission_state.h>
#include <cstdio>
#include <cstdlib>
#include <format>
#include <renderer/eye_portals.h>
#include <renderer/level_renderer.h>
#include <renderer/backdrop.h>
#include <renderer/marsh_layers.h>
#include <renderer/marsh_paths.h>
#include <renderer/render_device.h>
#include <renderer/transparent_order.h>
#include <openrayman/game/ship_panel.h>
#include <openrayman/game/profiler.h>

#include <openrayman/gf_texture.h>

#include <glm/gtc/matrix_transform.hpp>

#include <SDL3/SDL_log.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <set>
#include <tuple>

namespace openrayman
{
	namespace
	{
		// Which surfaces the game blends isn't decoded yet, so guess from the texture: one where
		// many pixels are partly transparent is a soft effect rather than a cut-out.
		bool has_soft_alpha(const gf_texture& gf)
		{
			if(gf.channels < 4)
				return false;
			std::size_t soft = 0, pixels = gf.rgba.size() / 4;
			for(std::size_t i = 3; i < gf.rgba.size(); i += 4)
				soft += gf.rgba[i] > 16 && gf.rgba[i] < 240;
			return soft * 10 > pixels;
		}

		struct vertex
		{
			glm::vec3 position;
			glm::vec2 uv;
			glm::vec3 normal;
			glm::vec4 uv_bounds{ -1e6f, -1e6f, 1e6f, 1e6f }; // min u, v, max u, v: see the fragment shader
			glm::vec4 color{ 1.0f };                          // the game's light on this corner
			std::uint32_t source_index = 0;
			glm::vec4 cull{ 0.0f };                           // bounding-sphere centre (xyz), w 1 when known
		};

		// The copy of the texture a triangle's UVs stay within, per axis, or no bounds if they cross
		// from one copy into the next (the texture tiles across the triangle).
		glm::vec4 uv_bounds(const glm::vec2 (&uv)[3])
		{
			glm::vec4 bounds{ -1e6f, -1e6f, 1e6f, 1e6f };
			for(int axis = 0; axis < 2; axis++)
			{
				float lo = std::min({ uv[0][axis], uv[1][axis], uv[2][axis] });
				float hi = std::max({ uv[0][axis], uv[1][axis], uv[2][axis] });
				float tile = std::floor(lo + 1e-4f);
				// A triangle whose corners all lie on the picture's end (v 0 in the data, 1 here) wants
				// that end's row, not the first row of the next copy: Ly_10's pool floors are the white
				// mist at the foot of foret_rivefondu, and came out striped with its top's leaves.
				if(tile == 1 && hi <= 1 + 1e-4f)
					tile = 0;
				if(hi <= tile + 1 + 1e-4f)
				{
					bounds[axis] = tile;
					bounds[axis + 2] = tile + 1;
				}
			}
			return bounds;
		}

		// 0x40AE5E / 0x424BD0 advance by elapsed nominal frames (0x421670 defaults to 60 Hz).
		constexpr float scroll_frames_per_second = 60.0f;

		glm::mat4 to_mat4(const affine& a)
		{
			glm::mat4 m(1.0f);
			for(int r = 0; r < 3; r++)
			{
				for(int c = 0; c < 4; c++)
					m[c][r] = a.m[r][c];
			}
			return m;
		}

		// Turns a card (flat in its own YZ plane, facing +X) towards the camera, keeping its
		// position and the size along each of its axes. As the exe does it (0x41DAD0, called from
		// 0x42AAE0 for every drawn mesh with a look-at mode): the card keeps one axis as its Z and
		// swings about it until +X points at the camera as nearly as that axis allows. Mode bit 2
		// set: the axis is the card's own Z (a rod, a chain link, a flame stays along its part).
		// Bit 2 clear: the axis is the camera's up, so the card stands upright on the screen.
		// A falling-tar card (mine_petrole02): its foot is where the tar lake's rings spread from (u_falls).
		bool is_tar(const geometric_object& object)
		{
			return std::ranges::any_of(object.elements, [](const triangle_element& e) {
				return e.material && e.material->texture && e.material->texture->name == "textures_piratebastion\\mine_petrole02_tx_nz.tga";
			});
		}

		glm::mat4 face_camera(const glm::mat4& model, look_at look, const glm::mat4& camera)
		{
			if(look == look_at::none)
				return model;
			glm::vec3 position(model[3]);
			glm::vec3 to_camera = glm::vec3(camera[3]) - position;
			glm::vec3 z = (std::uint32_t(look) & 2) ? glm::vec3(model[2]) : glm::vec3(camera[1]);
			if(glm::length(to_camera) < 1e-5f || glm::length(z) < 1e-5f)
				return model;
			to_camera = glm::normalize(to_camera);
			z = glm::normalize(z);
			glm::vec3 y = glm::cross(z, to_camera);
			if(glm::length(y) < 1e-5f) // seen exactly along the axis: the exe leaves it as it is
				return model;
			y = glm::normalize(y);
			glm::vec3 x = glm::cross(y, z);
			glm::mat4 out(1.0f);
			out[0] = glm::vec4(x * glm::length(glm::vec3(model[0])), 0);
			out[1] = glm::vec4(y * glm::length(glm::vec3(model[1])), 0);
			out[2] = glm::vec4(z * glm::length(glm::vec3(model[2])), 0);
			out[3] = model[3];
			return out;
		}

		// See-through pixels keep a colour (usually black) that filtering and smaller mipmaps blend into
		// the edges of leaves as a dark outline. Give them their opaque neighbours' colour instead,
		// spreading outwards a few pixels at a time; alpha stays as it is.
		void bleed_edges(std::uint32_t width, std::uint32_t height, std::vector<std::uint8_t>& rgba)
		{
			std::vector<std::uint8_t> known(std::size_t(width) * height);
			for(std::size_t i = 0; i < known.size(); i++)
				known[i] = rgba[i * 4 + 3] >= 128;
			for(int pass = 0; pass < 16; pass++)
			{
				std::vector<std::uint8_t> next = known;
				bool changed = false;
				for(std::uint32_t y = 0; y < height; y++)
				{
					for(std::uint32_t x = 0; x < width; x++)
					{
						std::size_t i = std::size_t(y) * width + x;
						if(known[i])
							continue;
						int sum[3] = {}, count = 0;
						for(int dy = -1; dy <= 1; dy++)
						{
							for(int dx = -1; dx <= 1; dx++)
							{
								// Textures tile, so neighbours wrap around.
								std::size_t j = std::size_t((y + height + dy) % height) * width + (x + width + dx) % width;
								if(!known[j])
									continue;
								for(int c = 0; c < 3; c++)
									sum[c] += rgba[j * 4 + c];
								count++;
							}
						}
						if(count == 0)
							continue;
						for(int c = 0; c < 3; c++)
							rgba[i * 4 + c] = std::uint8_t(sum[c] / count);
						next[i] = 1;
						changed = true;
					}
				}
				known.swap(next);
				if(!changed)
					break;
			}
		}

		constexpr texture_sampler level_sampler{
			texture_min_filter::trilinear, texture_mag_filter::linear, texture_wrap::repeat, texture_wrap::repeat, true
		};

		// Clear the one-texel border at each size. The driver's box filter brings the faint edge
		// back by averaging the cleared border with the picture inside (distant Lum wings, #124).
		texture_handle upload_faded_texture(render_device& device, rgba8_image base, texture_sampler sampler, bool additive)
		{
			std::vector<std::vector<std::uint8_t>> pixels;
			std::vector<rgba8_image> mips;
			auto [width, height, rgba] = base;
			while(width > 1 || height > 1)
			{
				const std::uint32_t w = std::max(1u, width / 2), h = std::max(1u, height / 2);
				auto& next = pixels.emplace_back(std::size_t(w) * h * 4);
				for(std::uint32_t y = 0; y < h; ++y)
					for(std::uint32_t x = 0; x < w; ++x)
						for(int c = 0; c < 4; ++c)
						{
							unsigned sum = 0;
							for(std::uint32_t dy = 0; dy < 2; ++dy)
								for(std::uint32_t dx = 0; dx < 2; ++dx)
									sum += rgba[(std::size_t(std::min(height - 1, y * 2 + dy)) * width + std::min(width - 1, x * 2 + dx)) * 4 + c];
							next[(std::size_t(y) * w + x) * 4 + c] = std::uint8_t((sum + 2) / 4);
						}
				if(w > 2 && h > 2)
					for(std::uint32_t y = 0; y < h; ++y)
						for(std::uint32_t x = 0; x < w; ++x)
							if(x == 0 || y == 0 || x == w - 1 || y == h - 1)
							{
								std::uint8_t* p = &next[(std::size_t(y) * w + x) * 4];
								if(additive) p[0] = p[1] = p[2] = 0;
								else p[3] = 0;
							}
				mips.push_back({w, h, next});
				rgba = next;
				width = w;
				height = h;
			}
			return device.create_texture(base, sampler, mips);
		}
	}

	level_renderer::level_renderer(render_device& device) : m_device(device)
	{
		m_device.prepare_shader(shader_id::level);

		static constexpr vertex_attribute attributes[] = {
			{0, 3, offsetof(vertex, position)},
			{1, 2, offsetof(vertex, uv)},
			{2, 3, offsetof(vertex, normal)},
			{3, 4, offsetof(vertex, uv_bounds)},
			{4, 4, offsetof(vertex, color)},
			{5, 4, offsetof(vertex, cull)},
		};
		m_vbo = m_device.create_vertex_buffer();
		m_vao = m_device.create_vertex_layout(m_vbo, sizeof(vertex), attributes);
		m_deferred_ebo = m_device.create_index_buffer();
		m_sprite_vbo = m_device.create_vertex_buffer();
		m_sprite_vao = m_device.create_vertex_layout(m_sprite_vbo, sizeof(vertex), attributes);

		for(std::size_t streamed = 0; streamed < m_pipelines.size(); ++streamed)
		{
			const auto layout = streamed ? m_sprite_vao : m_vao;
			auto& by_blend = m_pipelines[streamed];
			for(std::size_t mode = 0; mode < by_blend.size(); ++mode)
			{
				for(std::size_t faces = 0; faces < by_blend[mode].size(); ++faces)
				{
					auto& by_depth = by_blend[mode][faces];
					for(std::size_t depth = 0; depth < by_depth.size(); ++depth)
					{
						raster_state raster{
							.blend = pipeline_blend(mode),
							.cull = pipeline_cull(faces),
							.depth = depth == std::size_t(scene_depth::off) ? depth_compare::disabled : depth_compare::less,
							.depth_write = depth == std::size_t(scene_depth::write)};
						by_depth[depth][false] = m_device.create_pipeline({shader_id::level, layout, primitive::triangles, raster});
						if(raster.blend == pipeline_blend::opaque && raster.depth != depth_compare::disabled)
						{
							raster.alpha_to_coverage = true;
							by_depth[depth][true] = m_device.create_pipeline({shader_id::level, layout, primitive::triangles, raster});
						}
					}
				}
			}
		}
		m_shadow_pipeline = m_device.create_pipeline({shader_id::level, m_sprite_vao, primitive::triangles,
			{.blend = pipeline_blend::alpha, .depth = depth_compare::equal}});
		m_collision_pipeline = m_device.create_pipeline({shader_id::level, m_sprite_vao, primitive::triangles,
			{.blend = pipeline_blend::alpha, .depth = depth_compare::less,
				.depth_slope_bias = -1.0f, .depth_constant_bias = -2.0f}});
		m_device.bind_vertex_layout({});

		const std::uint8_t white[4] = { 255, 255, 255, 255 };
		m_white = m_device.create_texture({1, 1, white}, level_sampler);
	}

	level_renderer::~level_renderer()
	{
		clear();
		m_device.destroy_texture(m_white);
		m_device.destroy_vertex_buffer(m_vbo);
		m_device.destroy_index_buffer(m_deferred_ebo);
		m_device.destroy_vertex_layout(m_vao);
		m_device.destroy_vertex_buffer(m_sprite_vbo);
		m_device.destroy_vertex_layout(m_sprite_vao);
	}

	void level_renderer::clear()
	{
		for(const auto& [path, texture] : m_textures)
		{
			if(texture.id)
				m_device.destroy_texture(texture.id);
		}
		m_textures.clear();
		m_lanterns.clear();
		m_tar_feet.clear();
		m_angular_skies.clear();
		m_lightning_textures.clear();
		m_batches.clear();
		m_see_through.clear();
		m_marsh_cards.clear();
		m_see_through_triangles.clear();
		m_camera_sector.reset();
		m_pause_background_start.reset();
		m_backdrop_sectors.clear();
		m_backdrop_skies.clear();
		m_background.reset();
		m_sprites.clear();
		m_effect_materials.clear();
		m_particles.clear();
		m_collision.clear();
		m_meshes.clear();
		m_parts.clear();
		m_level_cards.clear();
		m_level_card_objects.clear();
		m_hidden_scenery.clear();
		m_animations.clear();
		m_animation_by_material.clear();
		m_lights = {};
		m_skies.clear();
		m_solid_cores.clear();
		m_cutouts.clear();
		m_floor.clear();
		m_floor_sector.clear();
		m_floor_object.clear();
		m_shadow_texture = {};
		m_shadows.clear();
		m_beams.clear();
		m_shot_lights.clear();
		m_lums.clear();
		m_lum_lights.clear();
	}

	bool level_renderer::catches_shadow(std::size_t triangle) const
	{
		// The backdrop is drawn first, behind everything, so it looks far away; a shadow laid on
		// its geometry showed while Rayman fell past it in Jail_20 (user, 2026-11-08).
		if(triangle >= m_floor_sector.size())
			return true;
		if(m_hidden_scenery.contains(m_floor_object[triangle]))
			return false;
		const std::size_t sector = m_floor_sector[triangle];
		return std::ranges::find(m_backdrop_sectors, sector) == m_backdrop_sectors.end() &&
			std::ranges::find(m_backdrop_skies, sector) == m_backdrop_skies.end();
	}

	std::optional<std::pair<glm::vec3, glm::vec3>> level_renderer::ground_below(const glm::vec3& from) const
	{
		// A ray straight down from a little above the point, against every solid triangle.
		const glm::vec3 start = from + glm::vec3(0, 0, 1);
		constexpr float reach = 20;
		std::optional<std::pair<glm::vec3, glm::vec3>> best;
		float nearest = reach;
		for(std::size_t i = 0; i + 2 < m_floor.size(); i += 3)
		{
			if(!catches_shadow(i / 3))
				continue;
			const glm::vec3 &a = m_floor[i], &b = m_floor[i + 1], &c = m_floor[i + 2];
			if(std::min({ a.x, b.x, c.x }) > start.x || std::max({ a.x, b.x, c.x }) < start.x ||
				std::min({ a.y, b.y, c.y }) > start.y || std::max({ a.y, b.y, c.y }) < start.y)
				continue;
			// Where the vertical line through the start crosses the triangle, by barycentric coordinates.
			glm::vec2 p(start), v0(b - a), v1(c - a), v2 = p - glm::vec2(a);
			float d = v0.x * v1.y - v1.x * v0.y;
			if(std::abs(d) < 1e-8f)
				continue;
			float s = (v2.x * v1.y - v1.x * v2.y) / d, t = (v0.x * v2.y - v2.x * v0.y) / d;
			if(s < 0 || t < 0 || s + t > 1)
				continue;
			float z = a.z + s * (b.z - a.z) + t * (c.z - a.z);
			float depth = start.z - z;
			if(depth < 0 || depth >= nearest)
				continue;
			glm::vec3 n = glm::normalize(glm::cross(b - a, c - a));
			if(n.z < 0)
				n = -n;
			nearest = depth;
			best = { glm::vec3(start.x, start.y, z), n };
		}
		return best;
	}

	void level_renderer::load_effect_materials(const std::map<std::uint32_t, visual_material>& materials,
		std::span<const std::unique_ptr<cnt_archive>> archives)
	{
		statistics stats;
		for(const auto& [address, material] : materials)
		{
			if(!material.texture)
				continue;
			gpu_texture texture = texture_for(*material.texture, archives, stats);
			if(!texture.id)
				continue;
			// A texture that says it uses its alpha ("_aaa") blends, even when the frame the material
			// starts from is nearly empty and looks like a cut-out (the splash ends on such a frame).
			if(texture.mode == blend::none && (material.texture->flags & texture_flag::alpha))
				texture.mode = blend::alpha;
			m_effect_materials[address] = { glm::vec3(0), glm::vec2(1), texture.id, texture.mode,
				glm::vec2(texture.mirror_u ? 2.0f : 1.0f, texture.mirror_v ? 2.0f : 1.0f), animation_for(material, archives, stats) };
		}
	}

	level_renderer::gpu_texture level_renderer::texture_for(const texture_info& info, std::span<const std::unique_ptr<cnt_archive>> archives, statistics& stats)
	{
		std::string path = info.cnt_path();
		if(auto it = m_textures.find(path); it != m_textures.end())
			return it->second;

		gpu_texture texture;
		for(const auto& archive : archives)
		{
			if(const cnt_entry* entry = archive->find(path))
			{
				try
				{
					gf_texture gf = decode_gf(archive->read(*entry));
					// Diagnostic (card 124): OPENRAYMAN_HIDE_TEXTURES=a,b draws textures whose name contains
					// any of those parts fully transparent, to find which one shows something.
					if(const char* hide = std::getenv("OPENRAYMAN_HIDE_TEXTURES"); hide && *hide)
					{
						std::string lower = info.name;
						std::ranges::transform(lower, lower.begin(), [](unsigned char c) { return char(std::tolower(c)); });
						std::string list = hide;
						for(std::size_t start = 0; start <= list.size();)
						{
							std::size_t end = list.find(',', start);
							if(end == std::string::npos) end = list.size();
							if(end > start && lower.find(list.substr(start, end - start)) != std::string::npos)
								std::ranges::fill(gf.rgba, std::uint8_t(0));
							start = end + 1;
						}
					}
					// How it blends goes by the texture's own alpha, before keying: keying a leaf
					// texture's soft fringe away must not turn it into a solid one.
					const gf_texture own = gf;
					// The texture's key colour is transparent (mostly black; Jail_10's mountains key out
					// their sky grey; the forest's leaf textures their background green).
					// Visual improvements: a black key that no pixel matches exactly keys the near-black
					// background it was meant for (Bast_20's pirate; the original shows black squares).
					if(m_loose_keys)
						apply_loose_color_key(info, gf.rgba, gf.width);
					else
						apply_color_key(info, gf.rgba);
					// The game converts textures to 16-bit colour (5 bits a channel), which turns anything
					// darker than 8 of 255 to black. Additive textures rely on that: the Lums' halo frames
					// (gra01..03_lum_my_ad) each carry one stray row of values 1..9 below the gradient, which
					// at full 8 bits showed as a faint line under every Lum, moving as the frames change
					// (card 124). Values below 8 go to black, as in the game; the rest stay exact.
					if(info.flags & texture_flag::additive)
						for(std::size_t i = 0; i < gf.rgba.size(); i += 4)
							for(std::size_t c = 0; c < 3; c++)
								if(gf.rgba[i + c] < 8)
									gf.rgba[i + c] = 0;
					// The star picture is white at alpha 5 of 255 between its stars: a film that showed its
					// cards as faint rectangles in Polokus' sky (user, 2026-12-25).
					if(info.flags & texture_flag::alpha)
						clear_faint_film(gf.rgba);
					bleed_edges(gf.width, gf.height, gf.rgba);
					// A texture not set to repeat that is one picture fading out towards its border
					// (the Lums' wing frames: lum_aile01_aaa's top row has alpha 45 of 255, the Fix
					// lum_aile01_ad's top row brightness 47) is drawn on a card larger than the
					// picture, and that faint border row showed as a thin line across the card's whole
					// width (Learn_30, user 2026-11-15). Its one-pixel border is cleared: alpha for
					// blended textures, colour for additive ones. Textures meant to tile or scroll are
					// solid at their edges and are left alone.
					bool faded_border = false;
					if(info.tiling == 0 && gf.width > 2 && gf.height > 2)
					{
						const bool additive = info.flags & texture_flag::additive;
						auto weight = [&](int x, int y) {
							const std::uint8_t* p = &gf.rgba[(std::size_t(y) * gf.width + std::size_t(x)) * 4];
							return additive ? int(std::max({ p[0], p[1], p[2] })) : int(p[3]);
						};
						int border = 0, inside = 0;
						for(int y = 0; y < int(gf.height); y++)
							for(int x = 0; x < int(gf.width); x++)
							{
								const bool edge = x == 0 || y == 0 || x == int(gf.width) - 1 || y == int(gf.height) - 1;
								int& most = edge ? border : inside;
								most = std::max(most, weight(x, y));
							}
						faded_border = border > 0 && border < 64 && inside >= 128;
						if(faded_border)
							for(int y = 0; y < int(gf.height); y++)
								for(int x = 0; x < int(gf.width); x++)
									if(x == 0 || y == 0 || x == int(gf.width) - 1 || y == int(gf.height) - 1)
									{
										std::uint8_t* p = &gf.rgba[(std::size_t(y) * gf.width + std::size_t(x)) * 4];
										if(additive)
											p[0] = p[1] = p[2] = 0;
										else
											p[3] = 0;
									}
					}
					// Ours: a mirrored glow (Learn_30's suns, cine_soleil_mxy_anu: a quarter disc mirrored
					// into a full one) has its outer edges at row 0 and column 0, where its haze still has
					// alpha 7..19. The card ends there, so a faint square showed around each sun (user,
					// 2026-11-25). When those edges are that faint and the middle is solid, the outer 8
					// texels fade to nothing.
					if(info.tiling != 0 && (info.tiling & texture_tiling::mirror_u) && (info.tiling & texture_tiling::mirror_v) &&
						!(info.flags & texture_flag::additive) && gf.width > 16 && gf.height > 16)
					{
						const int w = int(gf.width), h = int(gf.height);
						auto alpha = [&](int x, int y) -> std::uint8_t& { return gf.rgba[(std::size_t(y) * gf.width + std::size_t(x)) * 4 + 3]; };
						int outer = 0, inside = 0;
						for(int y = 0; y < h; y++)
							for(int x = 0; x < w; x++)
								(x == 0 || y == 0 ? outer : inside) = std::max(x == 0 || y == 0 ? outer : inside, int(alpha(x, y)));
						if(outer > 0 && outer < 64 && inside >= 128)
						{
							constexpr int fade = 8;
							for(int y = 0; y < h; y++)
								for(int x = 0; x < w; x++)
									if(const int d = std::min(x, y); d < fade)
										alpha(x, y) = std::uint8_t(alpha(x, y) * d / fade);
						}
					}
					texture.mirror_u = info.tiling & texture_tiling::mirror_u;
					texture.mirror_v = info.tiling & texture_tiling::mirror_v;
					// Cut-outs that aren't set to repeat at all (tiling 0, like the cliff-edge foliage
					// foret_bordtri_nz, whose UVs run 6% past its edges) stop at their transparent edge
					// instead of showing the opposite one. Solid textures repeat regardless: many use
					// UVs outside 0..1 without the bits.
					bool cut_out = false;
					for(std::size_t i = 3; i < gf.rgba.size() && !cut_out; i += 4)
						cut_out = gf.rgba[i] < 128;
					texture_sampler sampler = level_sampler;
					sampler.u = texture.mirror_u ? texture_wrap::mirrored_repeat : texture_wrap::repeat;
					sampler.v = texture.mirror_v ? texture_wrap::mirrored_repeat : texture_wrap::repeat;
					if(info.tiling == 0 && (cut_out || faded_border))
						sampler.u = sampler.v = texture_wrap::clamp_to_edge;
					const rgba8_image image{gf.width, gf.height, gf.rgba};
					texture.id = faded_border
						? upload_faded_texture(m_device, image, sampler, info.flags & texture_flag::additive)
						: m_device.create_texture(image, sampler);
					if(info.flags & texture_flag::additive)
						texture.mode = blend::additive;
					else if((info.flags & texture_flag::alpha) || has_soft_alpha(own))
					{
						texture.mode = blend::alpha;
						// Leaves are mostly fully opaque with a soft fringe; light rays, water and
						// mist are mostly partly see-through.
						std::size_t opaque = 0, partial = 0;
						for(std::size_t i = 3; i < own.rgba.size(); i += 4)
						{
							if(own.rgba[i] >= 230)
								opaque++;
							else if(own.rgba[i] > 16)
								partial++;
						}
						if(opaque * 2 >= partial * 3)
							m_solid_cores.insert(texture.id);
					}
					else if(cut_out || (info.flags & texture_flag::color_key))
						m_cutouts.insert(texture.id);
				}
				catch(const std::exception& e)
				{
					SDL_Log("Texture %s: %s", path.c_str(), e.what());
				}
				break;
			}
		}
		if(texture.id)
			stats.textures++;
		else
			stats.missing_textures++;
		m_textures[path] = texture;
		if(texture.id && (path == "textures_cinematique_rhop/beach_sky2_aaa.gf" ||
			path == "textures_cinematique_rhop/beach_sky3_aaa.gf" || path == "textures_cinematique_rhop/beach_sky4_aaa.gf"))
			m_lightning_textures.insert(texture.id);
		return texture;
	}

	level_renderer::gpu_texture level_renderer::marsh_layers(std::span<const std::unique_ptr<cnt_archive>> archives, bool middle)
	{
		const std::string key = middle ? "marsh forest layers" : "marsh forest layers, no middle";
		const int panels = middle ? 3 : 2;
		if(auto it = m_textures.find(key); it != m_textures.end())
			return it->second;
		gpu_texture texture;
		marsh::plane picture;
		for(int panel = 0; panel < panels; panel++)
			for(const auto& archive : archives)
				if(const cnt_entry* entry = archive->find("textures_background/fd_marais0" + std::to_string(middle ? panel + 1 : panel * 2 + 1) + "_aaa.gf"))
				{
					try
					{
						const gf_texture gf = decode_gf(archive->read(*entry));
						if(picture.height == 0)
							picture.width = int(gf.width);
						if(picture.width == int(gf.width) && picture.height == int(gf.height) * panel)
						{
							picture.height += int(gf.height);
							for(std::size_t i = 3; i < gf.rgba.size(); i += 4)
								picture.at.push_back(float(gf.rgba[i]) / 255.0f);
						}
					}
					catch(const std::exception& e)
					{
						SDL_Log("Marsh backdrop panel %d: %s", panel, e.what());
					}
					break;
				}
		if(picture.width > 0 && picture.height * 2 == picture.width * panels) // all of them, 2:1 each
		{
			if(!middle)
				marsh::join(picture, picture.height / 2);
			texture_sampler sampler = level_sampler;
			sampler.u = sampler.v = texture_wrap::clamp_to_edge;
			const auto texels = marsh::layers(picture);
			texture.id = m_device.create_texture({ std::uint32_t(picture.width), std::uint32_t(picture.height), texels }, sampler);
			texture.mode = blend::alpha;
		}
		return m_textures[key] = texture;
	}

	int level_renderer::animation_for(const visual_material& material, std::span<const std::unique_ptr<cnt_archive>> archives, statistics& stats)
	{
		if(material.frames.size() < 2)
			return -1;
		if(auto it = m_animation_by_material.find(material.at.address()); it != m_animation_by_material.end())
			return it->second;
		texture_animation animation;
		float end = 0;
		for(const texture_frame& frame : material.frames)
		{
			const auto texture = texture_for(frame.texture, archives, stats);
			const texture_handle id = texture.id;
			if(texture.mode == blend::additive)
				animation.mode = blend::additive;
			else if(animation.mode == blend::none && (texture.mode == blend::alpha || (frame.texture.flags & texture_flag::alpha)))
				animation.mode = blend::alpha;
			animation.textures.push_back(id ? id : m_white);
			end += std::max(frame.duration, 0.0f);
			animation.ends.push_back(end);
		}
		int index = -1;
		if(end > 0) // all-zero durations would never move on
		{
			index = int(m_animations.size());
			m_animations.push_back(std::move(animation));
		}
		m_animation_by_material[material.at.address()] = index;
		return index;
	}

	texture_handle level_renderer::texture_at(int animation, texture_handle still) const
	{
		if(animation < 0 || std::size_t(animation) >= m_animations.size())
			return still;
		const texture_animation& a = m_animations[std::size_t(animation)];
		float t = float(std::fmod(m_time, double(a.ends.back())));
		auto it = std::ranges::upper_bound(a.ends, t);
		return it == a.ends.end() ? a.textures.back() : a.textures[std::size_t(it - a.ends.begin())];
	}

	texture_handle level_renderer::texture_once(int animation, texture_handle still, float age) const
	{
		if(animation < 0 || std::size_t(animation) >= m_animations.size())
			return still;
		const texture_animation& a = m_animations[std::size_t(animation)];
		auto it = std::ranges::upper_bound(a.ends, age);
		return it == a.ends.end() ? a.textures.back() : a.textures[std::size_t(it - a.ends.begin())];
	}

	level_renderer::statistics level_renderer::load(std::span<const placed_geometry> geometry, std::span<const geometric_object> meshes,
		std::span<const std::unique_ptr<cnt_archive>> archives, level_lights lights, std::span<const std::optional<std::size_t>> sectors,
		const visual_material* shadow_material)
	{
		clear();
		m_lights = std::move(lights);
		m_star_floor = 1e30f;
		m_star_texels = 0;
		double star_uv_length = 0, star_world_length = 0;
		glm::vec2 fall_min(1e30f), fall_max(-1e30f);
		statistics stats;
		stats.min = glm::vec3(1e30f);
		stats.max = glm::vec3(-1e30f);

		// Triangles grouped by texture. Corners are expanded into separate vertices, because a
		// corner's UV is indexed separately from its position.
		using by_texture = std::map<std::tuple<blend, texture_handle, int, std::array<float, 2>, std::array<float, 8>, cull, int,
			bool, std::array<float, 2>, std::size_t>, std::vector<vertex>>;
		// Static geometry is lit once here, by the lights its sector lists for scenery; meshes placed
		// per frame (`lit` empty) are lit as they're drawn.
		bool marsh_backdrops = false; // a marsh forest backdrop (code 9) is in this level
		auto add = [&](const geometric_object& object, const affine& world, by_texture& triangles, std::vector<sprite_instance>& sprites,
			std::span<const light* const> lit, bool element_order = false) {
			stats.meshes++;
			glm::vec4 cull_centre(0.0f);
			if(object.bounding_centre)
			{
				vec3 c = world.apply(*object.bounding_centre);
				cull_centre = glm::vec4(c[0], c[1], c[2], 1.0f);
			}
			std::size_t ordinal = 0;
			// Flat (a lake piece, not a column): only those take the tar ring's radial mapping.
			float low = 1e30f, high = -1e30f;
			for(const auto& v : object.vertices) { const float z = world.apply(v)[2]; low = std::min(low, z); high = std::max(high, z); }
			const bool flat = high - low < 1.0f;
			// A lantern's body (its lampe01 faces), for the glow drawn on its centre (lanterns()). One
			// object can hold several lanterns (Bast_22's glade: one box over two put the halo on the wall
			// between them; user, 2026-12-06), so the faces are grouped by touching boxes, a halo each.
			struct lantern_box { glm::vec3 min, max; };
			std::vector<lantern_box> lantern_boxes;
			struct record_lantern
			{
				std::vector<lantern_box>& boxes; std::vector<glm::vec3>& out;
				~record_lantern()
				{
					constexpr float touch = 0.5f; // units between faces of one lantern
					auto touching = [](const lantern_box& p, const lantern_box& q) {
						return glm::all(glm::lessThanEqual(p.min - touch, q.max)) && glm::all(glm::lessThanEqual(q.min - touch, p.max));
					};
					for(bool merged = true; merged;)
					{
						merged = false;
						for(std::size_t i = 0; i < boxes.size() && !merged; i++)
							for(std::size_t j = i + 1; j < boxes.size(); j++)
								if(touching(boxes[i], boxes[j]))
								{
									boxes[i] = { glm::min(boxes[i].min, boxes[j].min), glm::max(boxes[i].max, boxes[j].max) };
									boxes.erase(boxes.begin() + std::ptrdiff_t(j));
									merged = true;
									break;
								}
					}
					for(const auto& b : boxes) out.push_back((b.min + b.max) * 0.5f);
				}
			} lantern{lantern_boxes, m_lanterns};
			for(const triangle_element& element : object.elements)
			{
				++ordinal;
				// The portal well's star texture: our own deeper look (docs/IMPROVEMENTS.md, OPENRAYMAN_WELL=0 off).
				// 1: the star field itself; 2: the Hall of Doors' see-through star overlay above it.
				const std::string* star_name = element.material && element.material->texture ? &element.material->texture->name : nullptr;
				// 3: the Hall of Doors' river surface below the waterfall, whose mapping the original lays
				// in a V that flows into itself; 4: the waterfall column (only measured, for its foot).
				int well = !star_name ? 0 : *star_name == "textures_foret\\foret_fondetoiles_txy.tga" ? 1
					: *star_name == "textures_background\\stars_txy_aaa.tga" ? 2
					: *star_name == "textures_temple_eau\\eau_morf_anu_nzwtxy.tga" ? 3
					// Also Learn_60's tar ring round the falls' feet (the falls themselves are cards).
					: *star_name == "textures_piratebastion\\mine_petrole02_tx_nz.tga" && flat ? 3
					: *star_name == "textures_temple_eau\\eau_bouillon_anu_nzwtxy.tga" ? 4
					// 5: the morbid green liquid (Bast_20/22, Morb_00), which we make slosh (m_liquid).
					// Also the swamp water eau_eau (Bast_10/20, Bonux, Learn_10/40, Menu, Water_10, Whale_00/05/10;
					// user, 2026-12-06).
					: *star_name == "textures_morbide\\mor_likidnzwtxy_anu.tga" || *star_name == "textures_temple_eau\\eau_eau_txy_aaa.tga" ? 5
					// 6: the pirates' lanterns (Bast_20/22...), whose yellow holes we make glow (m_lanterns_glow).
					: *star_name == "textures_piratebastion\\pirates_lampe01.tga" ? 6
					// 7: the Fix tower lasers' beam texture, whose flat glow on the floor we soften (m_soft_beams).
					: *star_name == "effets_speciaux\\faisc2_tourelle_txy_adnzw.tga" || *star_name == "effets_speciaux\\faisc2_tourelle_bleu_txy_ad.tga" ? 7
					// 8: Ski_10's swamp water, the see-through duckweed texture lentille+trsp03 (found by
					// hiding textures at the user's spot, 2026-12-12), which sloshes like 5 but gently: the
					// lily pads on it stay put, so a strong bend would make them look stuck. Not foret_eau:
					// that is the pause swirl's texture, and the slosh broke the swirl (user, 2026-12-12).
					// Its opaque base under the see-through patches, marais_lentille02, moves the same way.
					: *star_name == "textures_marais\\lentille+trsp03_tx.tga" || *star_name == "textures_marais\\marais_lentille02_txy.tga" ? 8
					// 9: the marsh levels' flat forest backdrops (Ski_10/60, Chase_10/22), three stacked
					// panels per card, white with the picture in alpha; drawn as layers (marsh_layers).
					: m_layered_backdrops && star_name->starts_with("textures_background\\fd_marais0") ? 9 : 0;
				if(well == 9)
					marsh_backdrops = true;
				gpu_texture texture{ m_white, blend::none };
				int animation = -1;
				std::array<float, 2> scroll{};
				// The material's ambient colour is its least light; lights add on top, times its diffuse colour.
				std::array<float, 8> colors{ 0, 0, 0, 1, 1, 1, 1, 1 };
				cull faces = cull::none;
				bool depth_write = true;
				std::array<float, 2> scroll_offset{};
				if(element.material)
				{
					const visual_material& m = *element.material;
					const visual_material& c = m_even_ship ? *game::evened_ship_material(object, element) : m;
					colors = { c.ambient[0], c.ambient[1], c.ambient[2], c.ambient[3], c.diffuse[0], c.diffuse[1], c.diffuse[2], c.diffuse[3] };
					if(m.additive_fullbright()) colors = { 1, 1, 1, 1, 0, 0, 0, 0 };
					const auto flags = m.texture_draw_flags();
					faces = cull_for(flags);
					depth_write = (flags & 0x08000000) != 0;
					scroll_offset = m.scroll_offset;
				}
				if(element.material && element.material->texture)
				{
					texture = texture_for(*element.material->texture, archives, stats);
					if(!texture.id)
						texture = { m_white, blend::none };
					animation = animation_for(*element.material, archives, stats);
					// Invisible first frames (inv_nz) must not put an entire lightning/cloud
					// animation in the opaque pass. Its later frames need their soft alpha.
					if(animation >= 0 && texture.mode == blend::none)
						texture.mode = m_animations[std::size_t(animation)].mode;
					scroll = element.material->scroll;
				}
				// All of a forest card's panels draw from the one picture put together from them; some
				// cards leave out the middle one.
				float marsh_panel = 0.0f, marsh_panels = 3.0f;
				if(well == 9)
				{
					const auto panel = [](const triangle_element& e) {
						constexpr std::string_view start = "textures_background\\fd_marais0";
						return e.material && e.material->texture && e.material->texture->name.starts_with(start) && e.material->texture->name.size() > start.size()
							? int(e.material->texture->name[start.size()] - '0') : 0;
					};
					const bool middle = std::ranges::count(object.elements, 3, panel) == 0 || std::ranges::count(object.elements, 2, panel) > 0;
					if(const gpu_texture layers = marsh_layers(archives, middle); layers.id)
					{
						texture = layers;
						marsh_panel = middle ? float(panel(element) - 1) : panel(element) == 3 ? 1.0f : 0.0f;
						marsh_panels = middle ? 3.0f : 2.0f;
					}
					else
						well = 0;
				}
				std::vector<vertex>& out = triangles[{ texture.mode, texture.id, animation, scroll, colors, faces, well,
					depth_write, scroll_offset, element_order ? ordinal : 0 }];
				for(std::size_t t = 0; t < element.triangles.size(); t++)
				{
					// The game's v runs up from the bottom row; our textures are uploaded top row first.
					glm::vec2 uvs[3];
					for(int k = 0; k < 3; k++)
					{
						vec2 uv = element.uvs[element.uv_triangles[t][k]];
						uvs[k] = glm::vec2(uv[0], 1.0f - uv[1]);
						if(well == 9)
							uvs[k].y = (glm::clamp(uvs[k].y, 0.0f, 1.0f) + marsh_panel) / marsh_panels;
					}
					glm::vec4 bounds = uv_bounds(uvs);
					if(well == 9)
						bounds = glm::vec4(0.0f, 0.0f, 1.0f, 1.0f); // the panels join: nothing to clamp between them
					if(well == 6)
					{
						lantern_box face{ glm::vec3(1e30f), glm::vec3(-1e30f) };
						for(int k = 0; k < 3; k++)
						{
							vec3 p = world.apply(object.vertices[element.triangles[t][k]]);
							face.min = glm::min(face.min, glm::vec3(p[0], p[1], p[2]));
							face.max = glm::max(face.max, glm::vec3(p[0], p[1], p[2]));
						}
						lantern_boxes.push_back(face);
					}
					if(well == 4)
						for(int k = 0; k < 3; k++)
						{
							vec3 p = world.apply(object.vertices[element.triangles[t][k]]);
							fall_min = glm::min(fall_min, glm::vec2(p[0], p[1]));
							fall_max = glm::max(fall_max, glm::vec2(p[0], p[1]));
						}
					if(well == 1)
					{
						// The star field's lowest point, and how long a texture tile is in the world,
						// for the Hall of Doors' flat star floor (see star_depth).
						glm::vec3 c[3];
						for(int k = 0; k < 3; k++)
						{
							vec3 p = world.apply(object.vertices[element.triangles[t][k]]);
							c[k] = glm::vec3(p[0], p[1], p[2]);
							m_star_floor = std::min(m_star_floor, c[k].z);
						}
						for(int k = 0; k < 3; k++)
						{
							star_uv_length += glm::length(uvs[(k + 1) % 3] - uvs[k]);
							star_world_length += glm::length(c[(k + 1) % 3] - c[k]);
						}
					}
					for(int k = 0; k < 3; k++)
					{
						std::uint16_t index = element.triangles[t][k];
						vec3 p = world.apply(object.vertices[index]);
							vec3 n = index < object.normals.size() ? object.normals[index] : vec3{ 0, 0, 1 };
						glm::vec3 position(p[0], p[1], p[2]);
						stats.min = glm::min(stats.min, position);
						stats.max = glm::max(stats.max, position);
						// The normal turns with the object, without moving. Scenery is drawn in world space
						// (model = identity), so the vertex keeps the turned normal too. A zero normal stays
						// zero (no N.L light), as in the shaders, instead of becoming NaN.
						vec3 origin = world.apply({ 0, 0, 0 }), tip = world.apply(n);
						glm::vec3 turned(tip[0] - origin[0], tip[1] - origin[1], tip[2] - origin[2]);
						turned = glm::dot(turned, turned) > 1e-12f ? glm::normalize(turned) : glm::vec3(0.0f);
						glm::vec4 color(0.0f, 0.0f, 0.0f, 0.0f);
						if(!lit.empty())
						{
							rgba sum = light_at(lit, light_target::scenery, p, { turned.x, turned.y, turned.z });
							color = glm::vec4(sum[0], sum[1], sum[2], sum[3]);
						}
						out.push_back({ position, uvs[k], turned, bounds, color, index, cull_centre });
					}
					stats.triangles++;
				}
			}

			for(const sprite& sp : object.sprites)
			{
				gpu_texture texture{ m_white, blend::alpha };
				int animation = -1;
				if(sp.material && sp.material->texture)
				{
					texture = texture_for(*sp.material->texture, archives, stats);
					if(!texture.id)
						continue;
					animation = animation_for(*sp.material, archives, stats);
				}
				vec3 c = world.apply(object.vertices[sp.vertex]);
				// Sprites scale with the part they belong to (a Lum's blue core is about half its glow).
				float scale = world.uniform_scale();
				sprites.push_back({ glm::vec3(c[0], c[1], c[2]), glm::vec2(sp.half_size[0], sp.half_size[1]) * scale, texture.id, texture.mode,
					glm::vec2(texture.mirror_u ? 2.0f : 1.0f, texture.mirror_v ? 2.0f : 1.0f), animation });
				stats.sprites++;
			}
		};

		// One vertex buffer: the static geometry first, then each actor mesh.
		std::vector<vertex> vertices;
		auto append = [&](const by_texture& triangles, std::vector<batch>& batches) {
			for(const auto& [key, list] : triangles)
			{
				// The game scrolls per frame of its 60 Hz clock; our v runs the other way.
				const std::array<float, 2>& scroll = std::get<3>(key);
				glm::vec2 per_second(scroll[0] * scroll_frames_per_second, -scroll[1] * scroll_frames_per_second);
				const std::array<float, 8>& c = std::get<4>(key);
				batches.push_back({ std::get<1>(key), int(vertices.size()), int(list.size()), std::get<0>(key), std::get<2>(key), per_second,
					glm::vec4(c[0], c[1], c[2], c[3]), glm::vec4(c[4], c[5], c[6], c[7]), no_sector, std::get<5>(key), std::get<6>(key),
					std::get<7>(key), glm::vec2(std::get<8>(key)[0], -std::get<8>(key)[1]), std::get<9>(key) });
				vertices.insert(vertices.end(), list.begin(), list.end());
			}
		};

		auto add_see_through = [&](const by_texture::key_type& key, const std::vector<vertex>& list, std::size_t sector, std::size_t object = no_sector) {
			glm::vec3 lo(1e30f), hi(-1e30f);
			for(const vertex& v : list)
				lo = glm::min(lo, v.position), hi = glm::max(hi, v.position);
			std::vector<batch> one;
			append(by_texture{ { key, list } }, one);
			one.front().sector = sector;
			one.front().object = object;
			m_see_through.push_back({ one.front(), (lo + hi) * 0.5f });
			// Each triangle sorts on its own: big see-through objects (a light ray, a curtain of
			// moss) cross each other, so no order of whole objects is right from everywhere.
			const batch& b = one.front();
			for(int t = 0; t + 2 < b.count; t += 3)
			{
				const std::size_t at = std::size_t(b.first + t);
				glm::vec3 centre = (vertices[at].position + vertices[at + 1].position + vertices[at + 2].position) / 3.0f;
				m_see_through_triangles.push_back({ centre, m_see_through.size() - 1, b.first + t,
					{ vertices[at].position, vertices[at + 1].position, vertices[at + 2].position } });
			}
		};
		std::map<std::pair<std::size_t, std::size_t>, by_texture> level_triangles; // by sector and batch::object
		std::vector<std::size_t> cards;
		for(std::size_t g = 0; g < geometry.size(); g++)
		{
			const placed_geometry& placed = geometry[g];
			// Exe 0x45C360: hidden IPOs still exist (e.g. Jail_20's white doorway quad). One that no
			// script knows stays hidden; the others keep a batch of their own to come and go
			// (Chase_10's curved deck, which a script shows once the player has come far enough).
			if(!placed.visible && !placed.scripted)
				continue;
			const std::size_t object = placed.scripted ? g : no_sector;
			if(!placed.visible)
				m_hidden_scenery.insert(g);
			if(placed.object.look != look_at::none)
			{
				cards.push_back(g);
				continue;
			}
			std::vector<const light*> lit;
			if(g < sectors.size() && sectors[g] && *sectors[g] < m_lights.sectors.size())
			{
				for(std::size_t i : m_lights.sectors[*sectors[g]].lights)
					lit.push_back(&m_lights.lights[i]);
			}
			// Solid surfaces join the level's batches; see-through ones stay per object, to be drawn
			// back to front (a leaf in front of the waterfall must go over it, not under).
			by_texture own;
			std::vector<sprite_instance> unseen;
			add(placed.object, placed.world, own, placed.visible ? m_sprites : unseen, lit);
			// A marsh forest backdrop card leaves the world: drawn first as far scenery (m_marsh_cards).
			// The directions its picture runs in (along u, and down along v) come from its triangles.
			for(auto it = own.begin(); it != own.end();)
			{
				if(std::get<6>(it->first) != 9) { ++it; continue; }
				const std::vector<vertex>& list = it->second;
				glm::vec3 lo(1e30f), hi(-1e30f), right(0.0f), down(0.0f);
				for(const vertex& v : list)
					lo = glm::min(lo, v.position), hi = glm::max(hi, v.position);
				for(std::size_t t = 0; t + 2 < list.size(); t += 3)
				{
					const glm::vec3 e1 = list[t + 1].position - list[t].position, e2 = list[t + 2].position - list[t].position;
					const glm::vec2 d1 = list[t + 1].uv - list[t].uv, d2 = list[t + 2].uv - list[t].uv;
					const float area = d1.x * d2.y - d2.x * d1.y;
					if(std::abs(area) < 1e-8f)
						continue;
					right += glm::normalize((e1 * d2.y - e2 * d1.y) / area);
					down += glm::normalize((e2 * d1.x - e1 * d2.x) / area);
				}
				std::vector<batch> one;
				append(by_texture{ { it->first, list } }, one);
				one.front().sector = g < sectors.size() && sectors[g] ? *sectors[g] : no_sector;
				if(glm::dot(right, right) > 1e-8f && glm::dot(down, down) > 1e-8f)
				{
					const glm::vec3 centre = (lo + hi) * 0.5f, side = glm::normalize(right);
					m_marsh_cards.push_back({ one.front(), centre, side, glm::normalize(down),
						one.front().texture == marsh_layers(archives, true).id ? 0.7f : 0.55f,
						marsh::usual_side(m_marsh_path, { centre.x, centre.y, centre.z }, { side.x, side.y, side.z }) });
					if(const marsh::point* from = marsh::bayou_viewpoint(m_marsh_level, placed.node))
					{
						marsh_card& card = m_marsh_cards.back();
						card.usual_side = marsh::seen({ centre.x, centre.y, centre.z }, { side.x, side.y, side.z }, *from).side;
						card.usual_down = marsh::seen({ centre.x, centre.y, centre.z }, { card.down.x, card.down.y, card.down.z }, *from).side;
						float low = 1e30f, high = -1e30f;
						for(const vertex& v : list)
							low = std::min(low, glm::dot(v.position, side)), high = std::max(high, glm::dot(v.position, side));
						card.width = high - low;
						card.bayou = true;
					}
				}
				it = own.erase(it);
			}
			for(auto& [key, list] : own)
			{
				const std::size_t sector = g < sectors.size() && sectors[g] ? *sectors[g] : no_sector;
				if(std::get<0>(key) == blend::none)
				{
					auto& into = level_triangles[{ sector, object }][key];
					into.insert(into.end(), list.begin(), list.end());
					continue;
				}
				add_see_through(key, list, sector, object);
			}
		}
		// Ours (Visual improvements, with the layered backdrops; user, 2026-12-21): the marsh water ends
		// in straight edges in the open, a square end with nothing under the backdrop. Its outer outline
		// (not the holes round islands) is drawn on outward for 80 units, fading out on the way, so it
		// sinks into the dark short of the forest pictures: carried on to the horizon, their
		// trees stood on water, and a bright pond's showed as a green wedge behind the tunnel exit
		// (user, 2026-12-21). It lies a little lower than the real water so that always wins, and is
		// mapped flat in world space at the water's own texel size, so where pieces of it overlap they
		// look the same.
		// Only Ski_10 and Ski_60 end in the open like that: in Chase_22 it covered the mist below.
		if(marsh_backdrops && !m_marsh_path.empty())
		{
			using point = std::pair<long long, long long>;
			auto at = [](const glm::vec3& p) { return point{ std::llround(p.x * 10.0), std::llround(p.y * 10.0) }; };
			struct rim_edge { vertex a, b; std::size_t sector; by_texture::key_type key; bool clockwise; };
			std::map<std::pair<point, point>, int> uses;      // by its two ends, either way round
			std::map<point, std::vector<rim_edge>> leaving;   // by its start, interior on its left
			double uv_length = 0, world_length = 0;
			for(auto& [place, triangles] : level_triangles)
				for(auto& [key, list] : triangles)
				{
					const std::size_t sector = place.first;
					if(std::get<6>(key) != 8)
						continue;
					for(std::size_t t = 0; t + 2 < list.size(); t += 3)
					{
						const vertex* v = &list[t];
						const glm::vec3 e1 = v[1].position - v[0].position, e2 = v[2].position - v[0].position;
						const float area = e1.x * e2.y - e2.x * e1.y;
						if(std::abs(area) < 1e-4f)
							continue;
						const int order[3] = { 0, area > 0 ? 1 : 2, area > 0 ? 2 : 1 }; // counter-clockwise
						for(int k = 0; k < 3; k++)
						{
							const vertex& a = v[order[k]];
							const vertex& b = v[order[(k + 1) % 3]];
							const point pa = at(a.position), pb = at(b.position);
							uses[std::minmax(pa, pb)]++;
							leaving[pa].push_back({ a, b, sector, key, area < 0 });
							uv_length += glm::length(b.uv - a.uv);
							world_length += glm::length(glm::vec2(b.position - a.position));
						}
					}
				}
			const float texel = uv_length > 0 ? float(world_length / uv_length) : 1.0f; // world units per texture
			// Walk the outlines; one going counter-clockwise (positive area) is the outer one.
			std::set<std::pair<point, point>> walked;
			struct skirt { std::size_t sector; by_texture::key_type key; std::vector<vertex> triangles; };
			std::vector<skirt> skirts;
			for(const auto& [start, from_start] : leaving)
				for(const rim_edge& first : from_start)
				{
					std::vector<const rim_edge*> loop;
					for(const rim_edge* e = &first; e;)
					{
						const auto ends = std::pair{ at(e->a.position), at(e->b.position) };
						if(uses[std::minmax(ends.first, ends.second)] != 1 || !walked.insert(ends).second)
							break;
						loop.push_back(e);
						const rim_edge* next = nullptr;
						if(auto it = leaving.find(ends.second); it != leaving.end())
							for(const rim_edge& candidate : it->second)
								if(uses[std::minmax(at(candidate.a.position), at(candidate.b.position))] == 1
									&& !walked.contains({ at(candidate.a.position), at(candidate.b.position) }))
								{
									next = &candidate;
									break;
								}
						e = next;
					}
					double area = 0;
					for(const rim_edge* e : loop)
						area += double(e->a.position.x) * e->b.position.y - double(e->b.position.x) * e->a.position.y;
					if(loop.size() < 3 || area <= 0)
						continue;
					// Each corner moves out along the mean of its two edges' outward sides.
					std::map<point, glm::vec2> outward;
					for(const rim_edge* e : loop)
					{
						const glm::vec2 d = glm::normalize(glm::vec2(e->b.position - e->a.position));
						const glm::vec2 out(d.y, -d.x);
						outward[at(e->a.position)] += out;
						outward[at(e->b.position)] += out;
					}
					constexpr float reach = 80.0f, below = 0.2f;
					for(const rim_edge* e : loop)
					{
						auto moved = [&](const vertex& v, float distance) {
							vertex m = v;
							const glm::vec2 out = outward[at(v.position)];
							if(distance > 0 && glm::dot(out, out) > 1e-8f)
								m.position += glm::vec3(glm::normalize(out) * distance, 0.0f);
							m.position.z -= below;
							m.uv = glm::vec2(m.position.x, m.position.y) / texel;
							m.uv_bounds = { -1e6f, -1e6f, 1e6f, 1e6f };
							m.normal = glm::vec3(0.0f, 0.0f, 1.0f);
							m.color.a = distance > 0 ? 0.0f : 0.5f; // the light's alpha counts double
							return m;
						};
						const vertex a = moved(e->a, 0.0f), b = moved(e->b, 0.0f), fa = moved(e->a, reach), fb = moved(e->b, reach);
						// Counter-clockwise like the edge's own triangle, or clockwise if that one was.
						std::vector<vertex> t = e->clockwise ? std::vector<vertex>{ a, b, fb, a, fb, fa } : std::vector<vertex>{ a, fb, b, a, fa, fb };
						auto key = e->key;
						std::get<0>(key) = blend::alpha;
						std::get<4>(key)[3] = 0.0f; // no alpha from the material's own light, all of the corner's
						std::get<4>(key)[7] = 1.0f;
						std::get<7>(key) = false;
						skirts.push_back({ e->sector, key, std::move(t) });
					}
				}
			for(const skirt& s : skirts)
				add_see_through(s.key, s.triangles, s.sector);
		}
		for(auto& [place, triangles] : level_triangles)
		{
			std::size_t from = m_batches.size();
			append(triangles, m_batches);
			for(std::size_t i = from; i < m_batches.size(); i++)
			{
				m_batches[i].sector = place.first;
				m_batches[i].object = place.second;
			}
		}
		for(const batch& b : m_batches)
		{
			for(int i = b.first; i < b.first + b.count; i++)
				m_floor.push_back(vertices[std::size_t(i)].position);
			m_floor_sector.insert(m_floor_sector.end(), std::size_t(b.count / 3), b.sector);
			m_floor_object.insert(m_floor_object.end(), std::size_t(b.count / 3), b.object);
		}
		if(shadow_material && shadow_material->texture)
		{
			// A quarter of a blob (its centre in a corner), mirrored into a whole one.
			m_shadow_texture = texture_for(*shadow_material->texture, archives, stats).id;
			if(m_shadow_texture)
				m_device.set_texture_wrap(m_shadow_texture, texture_wrap::mirrored_repeat, texture_wrap::mirrored_repeat);
		}
		// Meshes placed per frame are in their own space, so they don't count towards the level's bounds.
		glm::vec3 level_min = stats.min, level_max = stats.max;
		auto add_mesh = [&](const geometric_object& object) {
			by_texture triangles;
			mesh& m = m_meshes.emplace_back();
			m.look = object.look;
			m.geometry = object;
			for(const vec3& v : object.vertices)
				m.radius = std::max(m.radius, std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]));
			add(object, affine{}, triangles, m.sprites, {}, true);
			m.first = int(vertices.size());
			append(triangles, m.batches);
			// The shared pause funnel, identified by its two material resources and mesh shape.
			// Requiring both names avoids affecting other uses of the forest-water texture.
			const bool swirl = object.vertices.size() == 258 && object.elements.size() == 2 &&
				object.elements[0].material && object.elements[0].material->texture &&
				object.elements[1].material && object.elements[1].material->texture &&
				object.elements[0].material->texture->cnt_path() == "textures_foret/foret_eau_anu_nzwtxy.gf" &&
				object.elements[1].material->texture->cnt_path() == "textures_cinematique_rhop/bato_vortexnzw_txy.gf";
			for(auto& b : m.batches) b.pause_swirl = swirl;
			// 0x42A990 submits elements in stored order, even when both use alpha blending.
			std::ranges::stable_sort(m.batches, {}, &batch::element_order);
			if(vertices.size() > std::size_t(m.first))
			{
				const auto* begin = reinterpret_cast<const std::byte*>(vertices.data() + m.first);
				m.vertices.assign(begin, begin + (vertices.size() - m.first) * sizeof(vertex));
			}
		};
		for(const geometric_object& object : meshes)
			add_mesh(object);
		for(std::size_t g : cards)
		{
			std::optional<std::size_t> sector = g < sectors.size() ? sectors[g] : std::nullopt;
			m_level_cards.push_back({ m_meshes.size(), to_mat4(geometry[g].world), sector });
			m_level_card_objects.push_back(geometry[g].scripted ? g : no_sector);
			add_mesh(geometry[g].object);
			// A falling-tar card's foot is where the tar ring below it spreads from: the middle of its
			// vertices across (x, y), in the world.
			if(const auto& card = geometry[g].object; is_tar(card) && !card.vertices.empty())
			{
				vec3 middle{ 0, 0, 0 };
				for(const auto& v : card.vertices) { middle[0] += v[0]; middle[1] += v[1]; }
				middle[0] /= float(card.vertices.size()); middle[1] /= float(card.vertices.size());
				const auto foot = geometry[g].world.apply(middle);
				m_tar_feet.emplace_back(foot[0], foot[1]);
			}
		}
		stats.min = level_min;
		stats.max = level_max;

		// The sky: each sector's sky material, shown on a dome around the camera (how the game maps it
		// isn't known yet; see docs/formats/lighting.md).
		for(std::size_t s = 0; s < m_lights.sectors.size(); s++)
		{
			const auto& sky = m_lights.sectors[s].sky;
			if(!sky || !sky->texture)
				continue;
			gpu_texture texture = texture_for(*sky->texture, archives, stats);
			if(!texture.id)
				continue;
			batch b;
			b.texture = texture.id;
			b.animation = animation_for(*sky, archives, stats);
			b.scroll = glm::vec2(sky->scroll[0] * scroll_frames_per_second, -sky->scroll[1] * scroll_frames_per_second);
			b.scroll_offset = glm::vec2(sky->scroll_offset[0], -sky->scroll_offset[1]);
			m_skies[s] = b;
		}
		if(!m_skies.empty())
		{
			// From a little below the horizon to the top, the texture repeating around it.
			constexpr int rings = 12, segments = 32;
			constexpr float lowest = -0.35f, repeats = 4.0f;
			int first = int(vertices.size());
			auto at = [&](int ring, int segment) {
				float elevation = lowest + (1.5707964f - lowest) * float(ring) / rings;
				float azimuth = 6.2831853f * float(segment) / segments;
				glm::vec3 p(std::cos(elevation) * std::cos(azimuth), std::cos(elevation) * std::sin(azimuth), std::sin(elevation));
				vertex v{ p, glm::vec2(repeats * float(segment) / segments, 2.0f * float(ring) / rings), -p };
				return v;
			};
			for(int ring = 0; ring < rings; ring++)
			{
				for(int segment = 0; segment < segments; segment++)
				{
					vertex a = at(ring, segment), b = at(ring, segment + 1), c = at(ring + 1, segment), d = at(ring + 1, segment + 1);
					vertices.insert(vertices.end(), { a, b, d, a, d, c });
				}
			}
			for(auto& [s, b] : m_skies)
				b.first = first, b.count = int(vertices.size()) - first;
		}

		// Water_20's stars are drawn on a box round the camera, not on the game's star walls: those leave
		// holes in the void (past the first slides half the sky was black).
		{
			m_star_box = int(vertices.size());
			for(int axis = 0; axis < 3; axis++)
				for(const float side : { -1.0f, 1.0f })
					for(const glm::vec2 c : { glm::vec2(-1, -1), glm::vec2(1, -1), glm::vec2(1, 1), glm::vec2(-1, -1), glm::vec2(1, 1), glm::vec2(-1, 1) })
					{
						glm::vec3 p;
						p[axis] = side, p[(axis + 1) % 3] = c.x, p[(axis + 2) % 3] = c.y;
						vertices.push_back({ p, 0.5f * c + 0.5f, -p });
					}
		}

		m_device.bind_vertex_buffer(m_vbo);
		m_device.set_vertex_data(std::as_bytes(std::span(vertices)), buffer_usage::static_draw);
		if(stats.min.x > stats.max.x) // no level vertices
			stats.min = stats.max = glm::vec3(0);
		if(star_world_length > 0)
			m_star_texels = float(star_uv_length / star_world_length);
		m_fall_foot = fall_min.x <= fall_max.x ? std::optional<glm::vec2>(0.5f * (fall_min + fall_max)) : std::nullopt;
		return stats;
	}

	std::optional<glm::vec3> level_renderer::background(const glm::vec3& eye) const
	{
		if(!m_lighting)
			return std::nullopt;
		follow_camera(eye);
		auto s = m_camera_sector;
		// 0x40AD00 sets the screen clear from the first fog light of the camera's sector, and leaves
		// it as it was when that sector has none (the intro's cave keeps the valley's dark blue).
		const light* fog = s ? m_lights.fog(*s) : nullptr;
		if(fog)
			m_background = glm::vec3(fog->background[0], fog->background[1], fog->background[2]);
		// Level start (0x403730, 0x4032A0 -> 0x421620) clears it to black, so a level whose first
		// sectors have no fog light shows black through gaps (Jail_20's cages, not a light blue).
		if(!m_background)
			m_background = glm::vec3(0.0f);
		return m_background;
	}

	level_light_parameters level_renderer::lights_for(const part& p) const
	{
		level_light_parameters out;
		out.sharpen = p.screen; // screen objects keep their sharp cut-outs with lights off too
		if(p.no_lights) return out; // 0x426BD0 switches sector lights off; saved colours still apply
		if(p.screen)
		{
			// The exe's screen pass is a world of its own (0x419A30 draws 0x5003E0 with the fixed
			// camera 0x4052C0), so level lights don't reach it. Keep the white stand-in for
			// surfaces without saved colours. The logo's own light is switched off by its script.
			const auto& sets = m_meshes[p.mesh].geometry.colour_sets;
			const auto selected = p.colour_set.value_or(m_meshes[p.mesh].geometry.lod_count == 1 ? 1 : 0);
			bool saved = selected && selected <= sets.size() && !sets[selected - 1].empty()
				&& sets[selected - 1][0].size() == m_meshes[p.mesh].geometry.vertices.size();
			if(!saved)
			{
				out.count = 1;
				out.kind[0] = 0;
				out.color[0] = glm::vec4(1);
			}
			out.sharpen = true;
			return out;
		}
		glm::vec3 at(p.model[3]);
		vec3 position{ at.x, at.y, at.z };
		std::optional<std::size_t> sector = p.sector ? p.sector : m_lights.sector_at(position);
		const bool in_sector = sector && *sector < m_lights.sectors.size();
		if(!in_sector && !p.own_light)
			return out;
		// How strongly each light reaches the part, ignoring which way its surfaces face. The exe lights
		// every vertex (0x428CB0), so a spherical light counts when it reaches the part's nearest
		// point, not only its origin (0x426A80 tests the bounding sphere against far + radius).
		const float scale = std::max({ glm::length(glm::vec3(p.model[0])), glm::length(glm::vec3(p.model[1])), glm::length(glm::vec3(p.model[2])) });
		const float part_radius = p.mesh < m_meshes.size() ? m_meshes[p.mesh].radius * scale : 0.0f;
		std::vector<std::pair<float, const light*>> candidates;
		std::vector<const light*> considered;
		if(in_sector)
			for(std::size_t i : m_lights.sectors[*sector].lights)
				considered.push_back(&m_lights.lights[i]);
		// The actor's own light is pushed after the sector's (0x45C450, card 244).
		if(p.own_light)
			considered.push_back(&*p.own_light);
		for(const light* each : considered)
		{
			const light& l = *each;
			if(!l.on || !(l.targets & light_target::actors) || l.type == light_type::fog)
				continue;
			float reach = 1;
			if(l.type == light_type::spherical)
			{
				vec3 c = l.position();
				float d = std::max(0.0f, glm::length(glm::vec3(c[0], c[1], c[2]) - at) - part_radius);
				reach = d <= l.near ? 1.0f : d >= l.far ? 0.0f : (l.far * l.far - d * d) / (l.far * l.far - l.near * l.near);
			}
			// An alpha-only light ranks by its alpha: its colour is dropped on upload, and one with no
			// colour would otherwise never be kept.
			float size = l.channels == light::affects::alpha ? std::abs(l.color[3])
				: std::abs(l.color[0]) + std::abs(l.color[1]) + std::abs(l.color[2]);
			if(reach > 0 && size > 0)
				candidates.push_back({ reach * size, &l });
		}
		std::ranges::sort(candidates, [](const auto& a, const auto& b) { return a.first > b.first; });
		for(const auto& [strength, l] : candidates)
		{
			if(out.count == level_light_parameters::capacity)
				break;
			std::size_t i = std::size_t(out.count++);
			vec3 v = l->type == light_type::spherical ? l->position() : l->direction();
			out.kind[i] = l->type == light_type::ambient ? 0 : l->type != light_type::spherical ? 1 : l->painting ? 3 : 2;
			out.vector[i] = glm::vec3(v[0], v[1], v[2]);
			out.color[i] = glm::vec4(l->color[0], l->color[1], l->color[2], l->color[3]);
			if(l->channels == light::affects::alpha)
				out.color[i].r = out.color[i].g = out.color[i].b = 0;
			else if(l->channels == light::affects::color)
				out.color[i].a = 0;
			out.range[i] = glm::vec2(l->near, l->far);
		}
		return out;
	}

	void level_renderer::set_layered_backdrops(const std::string& level, bool enabled)
	{
		m_layered_backdrops = enabled;
		m_marsh_path = marsh::camera_path(level);
		m_marsh_level = level;
	}

	void level_renderer::set_visual_improvements(const std::string& level, bool enabled)
	{
		m_angular_skies.clear();
		if(enabled)
			for(const auto& recipe : angular_sky_recipes)
			{
				if(level != recipe.level || recipe.mapping != sky_mapping::spherical)
					continue;
				if(auto texture = m_textures.find(recipe.texture_path); texture != m_textures.end() && texture->second.id)
					m_angular_skies.emplace(texture->second.id, &recipe);
			}

		auto option = [enabled](const char* name) {
			const char* value = std::getenv(name);
			return value ? std::strcmp(value, "0") != 0 : enabled;
		};
		m_swirl_centre = option("OPENRAYMAN_SWIRL_CENTRE");
		const char* classic = std::getenv("OPENRAYMAN_LIGHTNING_CLASSIC");
		m_soft_lightning = classic ? std::strcmp(classic, "1") != 0 : enabled;
		const bool hall = level == "Mapmonde" || level == "mapmonde"; // the game's own name is "Mapmonde"
		m_well = (level == "Learn_10" || hall) && option("OPENRAYMAN_WELL");
		m_well_depth = 1.0f;
		m_falls_reversed = hall && option("OPENRAYMAN_FALLS");
		m_tar = option("OPENRAYMAN_TAR"); // the tar lakes' rings spread out from the falls
		m_liquid = option("OPENRAYMAN_LIQUID"); // the morbid green liquid sloshes
		m_lanterns_glow = option("OPENRAYMAN_LANTERNS"); // the pirates' lanterns glow
		m_soft_beams = option("OPENRAYMAN_SOFT_BEAMS"); // the tower lasers' glow on the floor is soft
		// Rooms of green liquid get a green mist: Bast_22's sector 1 (also the machine's) and Bast_20's
		// tunnel, sector 20 (user, 2026-12-04).
		struct misty { std::string_view level; std::size_t sector; };
		constexpr misty misty_rooms[] = { {"bast_22", 1}, {"bast_20", 20} };
		m_mist_sector.reset();
		if(option("OPENRAYMAN_MIST"))
			for(const auto& room : misty_rooms)
				if(std::ranges::equal(level, room.level, [](char x, char y) { return std::tolower(static_cast<unsigned char>(x)) == y; }))
					m_mist_sector = room.sector;
		m_star_sky = level == "Water_20" && option("OPENRAYMAN_STAR_SKY");
		m_star_flat = m_well && option("OPENRAYMAN_STAR_FLOOR");
		// Learn_10's well: its stars twinkle (the Hall's lake has its own twinkling overlay).
		m_twinkle = m_well && !hall && option("OPENRAYMAN_TWINKLE");
		const char* lake = std::getenv("OPENRAYMAN_LAKE");
		// On in the Hall of Doors; OPENRAYMAN_LAKE=0 off, =2 also in the Learn_10 well.
		m_lake = m_well && (hall || (lake && std::strcmp(lake, "2") == 0)) && option("OPENRAYMAN_LAKE");
		if(const char* depth = std::getenv("OPENRAYMAN_WELL_DEPTH"))
		{
			char* end = nullptr;
			const float f = std::strtof(depth, &end);
			if(end != depth && *end == '\0' && std::isfinite(f) && f >= 0 && f <= 20)
				m_well_depth = f;
		}
		m_backdrop_sectors.clear();
		m_backdrop_skies.clear();
		if(!option("OPENRAYMAN_BACKDROP"))
			return;
		for(const auto& r : backdrop_recipes)
		{
			if(level != r.level) continue;
			m_backdrop_sectors.assign(r.sectors.begin(), r.sectors.end());
			m_backdrop_skies.assign(r.skies.begin(), r.skies.end());
			m_backdrop_anchor = { r.anchor[0], r.anchor[1], r.anchor[2] };
			m_backdrop_parallax = r.parallax;
			m_sky_parallax = 0.02f;
			auto sky_option = [](const char* name, float fallback, float low, float high) {
				if(const char* value = std::getenv(name))
				{
					char* end = nullptr;
					const float f = std::strtof(value, &end);
					if(end != value && *end == '\0' && std::isfinite(f) && f >= low && f <= high)
						return f;
				}
				return fallback;
			};
			m_sky_stretch = sky_option("OPENRAYMAN_SKY_STRETCH", 1.0f, 1.0f, 32.0f);
			m_sky_drift = sky_option("OPENRAYMAN_SKY_DRIFT", r.sky_drift, 0.0f, 4.0f);
			m_sky_haze = sky_option("OPENRAYMAN_SKY_HAZE", r.sky_haze, 0.0f, 1.0f);
			m_sky_floor = r.sky_floor;
			if(const char* value = std::getenv("OPENRAYMAN_SKY_PARALLAX"))
			{
				char* end = nullptr;
				const float f = std::strtof(value, &end);
				if(end != value && *end == '\0' && std::isfinite(f) && f >= 0 && f <= 1)
					m_sky_parallax = f;
			}
			if(const char* value = std::getenv("OPENRAYMAN_BACKDROP_PARALLAX"))
			{
				char* end = nullptr;
				const float f = std::strtof(value, &end);
				if(end != value && *end == '\0' && std::isfinite(f) && f >= 0 && f <= 1)
					m_backdrop_parallax = f;
			}
			break;
		}
	}

	void level_renderer::follow_camera(const glm::vec3& eye) const
	{
		auto was = m_camera_sector;
		m_camera_sector = m_lights.follow(m_camera_sector, { eye.x, eye.y, eye.z });
		static const bool log = std::getenv("OPENRAYMAN_SECTORS") != nullptr;
		if(log && was != m_camera_sector)
		{
			std::string list;
			if(m_camera_sector)
				for(std::size_t s : m_lights.sectors[*m_camera_sector].drawn_with)
					list += std::format(" {}", s);
			std::fprintf(stderr, "camera sector %d at (%.1f %.1f %.1f), drawn with:%s, fog %s\n", m_camera_sector ? int(*m_camera_sector) : -1,
				eye.x, eye.y, eye.z, list.c_str(), m_camera_sector && m_lights.fog(*m_camera_sector) ? "yes" : "no");
		}
		// OPENRAYMAN_ALL_SECTORS=1 draws every sector, as before (for looking around in the viewer).
		static const bool all = std::getenv("OPENRAYMAN_ALL_SECTORS") != nullptr;
		m_drawn_sectors.assign(m_lights.sectors.size(), all || m_camera_sector == std::nullopt);
		if(!m_camera_sector)
			return;
		m_drawn_sectors[*m_camera_sector] = true;
		for(std::size_t s : m_lights.sectors[*m_camera_sector].drawn_with)
			m_drawn_sectors[s] = true;
	}

	void level_renderer::draw(const glm::mat4& view, const glm::mat4& projection, const glm::vec3& eye, const light* fog_override, float fog_infinite) const
	{
		submission::scope submissions(true);
		m_device.use_shader(shader_id::level);
		pipeline_blend active_blend = pipeline_blend::opaque;
		bool depth_write = true;
		pipeline_cull winding = pipeline_cull::none;
		auto set_blend = [&](blend mode) {
			switch(mode)
			{
				case blend::none: active_blend = pipeline_blend::opaque; break;
				case blend::alpha: active_blend = pipeline_blend::alpha; break;
				case blend::additive: active_blend = pipeline_blend::additive; break;
			}
			depth_write = mode == blend::none;
			// Keep the submission cache's blend transition at the same pass boundary.
			m_device.apply_pipeline_blend(m_pipelines[0][std::size_t(active_blend)][0][0][false]);
			m_device.set_level_alpha_cut(depth_write ? 0.5f : 0.01f);
			m_device.set_level_additive(mode == blend::additive ? 1.0f : 0.0f);
			m_device.set_level_light_alpha(depth_write ? 0.0f : 1.0f);
		};
		auto pipeline_for = [&](bool streamed, bool depth_test = true, bool coverage = false, bool lightning = false) {
			// Solid cores keep blending disabled, including cores of lightning materials.
			const auto mode = lightning && active_blend == pipeline_blend::alpha ? pipeline_blend::lightning : active_blend;
			const auto depth = !depth_test ? scene_depth::off : depth_write ? scene_depth::write : scene_depth::read;
			return m_pipelines[streamed][std::size_t(mode)][std::size_t(winding)][std::size_t(depth)][coverage];
		};
		auto draw_triangles = [&](pipeline_handle pipeline, int first, int count) {
			m_device.bind_pipeline(pipeline);
			m_device.draw(first, count);
			game::profiler::add(game::profiler::counter::triangles, std::uint64_t(count / 3));
		};
		auto cutout_coverage = [&](blend mode, texture_handle texture) {
			return mode == blend::none && m_device.multisampled_scene() && m_cutouts.contains(texture);
		};
		auto clear_depth = [&] {
			m_device.clear_depth();
			depth_write = true;
		};
		glm::vec4 current_fog(0.0f);
		auto set_fog = [&](const glm::vec4& fog) {
			current_fog = fog;
			m_device.set_level_fog(fog);
		};
		m_device.set_level_well({0, 0, 0, 0});
		m_device.set_level_falls({0, 0, 0, 0}); m_device.set_level_falls_second({0, 0, 0, 0});
		m_device.set_level_swirl({0, 0});
		// Ours: a room of green liquid is misty (user, 2026-12-04). Its sector's dark blue fog leans to a
		// murky green, starts closer and hazes a little even up close; the shaders blend it in by
		// position, fading over 8 units round the sector's box, so it neither starts nor ends at a line.
		{
			const light* base = m_lighting && !fog_override && m_mist_sector && *m_mist_sector < m_lights.sectors.size() ? m_lights.fog(*m_mist_sector) : nullptr;
			if(base)
			{
				const auto& box = m_lights.sectors[*m_mist_sector];
				const glm::vec3 green(0.10f, 0.30f, 0.14f), own(base->color[0], base->color[1], base->color[2]);
				const glm::vec3 mist = glm::mix(own, green, 0.75f);
				m_device.set_level_mist({mist, 1.0f}, {base->near * 0.4f, base->far * 0.75f, std::max(base->fog_near_blend, 0.12f), base->fog_far_blend},
					{box.min[0], box.min[1], box.min[2], 8.0f}, {box.max[0], box.max[1], box.max[2], 1.0f});
			}
			else
				m_device.set_level_mist({}, {}, {0, 0, 0, 1}, {});
		}
		// Ours: the lasers' beams light the floor and walls round them (user, 2026-12-04), and so do
		// Rayman's shots (user, 2026-12-21) and the Lums (user, 2026-12-25). Up to 8 at a time: the shots
		// in view first (never more than shot_lights::capacity), then the beams nearest to the camera, then
		// the Lums.
		float beam_count = 0;
		std::array<glm::vec4, 8> beam_a{}, beam_b{};
		{
			std::array<glm::vec4, 8> a{}, b{};
			std::vector<std::pair<glm::vec3, glm::vec3>> beams = m_soft_beams && m_lighting ? m_beams : std::vector<std::pair<glm::vec3, glm::vec3>>();
			std::ranges::sort(beams, {}, [&](const auto& beam) { return glm::distance(eye, (beam.first + beam.second) * 0.5f); });
			std::size_t count = 0;
			// A light whose whole reach lies outside the picture costs nothing.
			const glm::mat4 clip = glm::transpose(projection * view);
			const std::array<glm::vec4, 4> sides{ clip[3] + clip[0], clip[3] - clip[0], clip[3] + clip[1], clip[3] - clip[1] };
			auto add_points = [&](const std::vector<game::shot_light>& lights) {
				if(!m_lighting)
					return;
				for(const game::shot_light& l : lights)
				{
					const glm::vec4 at(l.at[0], l.at[1], l.at[2], 1.0f);
					if(count == a.size() || std::ranges::any_of(sides, [&](const glm::vec4& s) { return glm::dot(s, at) < -l.reach * glm::length(glm::vec3(s)); }))
						continue;
					a[count] = glm::vec4(glm::vec3(at), l.radius);
					b[count++] = glm::vec4(l.color[0], l.color[1], l.color[2], -l.reach);
				}
			};
			add_points(m_shot_lights);
			for(std::size_t i = 0; i < beams.size() && count < a.size(); i++, count++)
			{
				a[count] = glm::vec4(beams[i].first, 1.6f);
				b[count] = glm::vec4(beams[i].second, 6.0f);
			}
			// The view's third row points backwards.
			add_points(m_lum_lights.update(m_lums, { eye.x, eye.y, eye.z }, { -view[0][2], -view[1][2], -view[2][2] }, m_lums_time));
			beam_count = float(count);
			beam_a = a;
			beam_b = b;
		}
		// They light the world only: not the pause grid, the far scenery or the objects of the menus.
		auto light_beams = [&](bool on) {
			m_device.set_level_beams({on ? beam_count : 0.0f, 0.0f, 0.0f, 2.5f}, {0.3f, 0.6f, 1.0f, 1.0f}, beam_a, beam_b);
		};
		light_beams(false);
		// Without the camera's place: the shader takes positions from the eye (level.vert).
		const glm::mat4 view_projection = projection * glm::mat4(glm::mat3(view));
		const glm::mat4 fog_identity(1.0f);
		m_device.set_level_fog_model(fog_identity);
		m_device.set_level_view_projection(view_projection);
		m_device.set_level_edge_clamp(m_edge_clamp ? 1.0f : 0.0f);
		m_device.use_texture_unit_zero();

		// Where everything goes this frame: cards turn towards the camera.
		glm::mat4 camera = glm::inverse(view);
		camera[3] = glm::vec4(eye, 1.0f);
		m_device.set_level_camera({eye.x, eye.y, eye.z});
		m_device.set_level_sky_eye(eye);
		const glm::vec3 forward = -glm::normalize(glm::vec3(camera[2]));
		m_device.set_level_camera_forward({forward.x, forward.y, forward.z});
		m_device.set_level_luminosity(m_luminosity - 0.5f);
		// Uniforms keep their values between frames and start at 0: a part alpha of 0 on the first frame
		// cut every solid surface away (the --screenshot frame showed no solid scenery).
		m_device.set_level_part_alpha(1.0f);
		m_device.set_level_sharpen(0.0f);
		m_device.set_level_sky_haze(0.0f);
		std::vector<part> parts;
		parts.reserve(m_level_cards.size() + m_parts.size());
		follow_camera(eye);
		for(const auto* list : { &m_level_cards, &m_parts })
		{
			for(std::size_t i = 0; i < list->size(); i++)
			{
				const part& p = (*list)[i];
				if(list == &m_level_cards && ((p.sector && !drawn(*p.sector)) || m_hidden_scenery.contains(m_level_card_objects[i])))
					continue;
				if(p.mesh < m_meshes.size())
				{
					parts.push_back(p);
					parts.back().model = face_camera(p.model, m_meshes[p.mesh].look, camera);
					if(p.pull > 0)
					{
						glm::mat4& m = parts.back().model;
						const float s = pulled_scale({ m[3].x, m[3].y, m[3].z }, { m[1].x, m[1].y, m[1].z }, { eye.x, eye.y, eye.z }, p.pull);
						for(int c = 0; c < 4; c++)
							m[c] = glm::vec4(glm::vec3(m[c]) * s + (c == 3 ? eye * (1.0f - s) : glm::vec3(0)), m[c].w);
					}
				}
			}
		}

		// Fog goes by the sector being drawn: before each sector's scenery (0x44AF30) and its actors
		// (0x44B1B0) the exe sets the first fog light of that sector's own list, or none (0x44AE80).
		// So from the cave the valley outside is fogged, though the cave has no fog. The camera's
		// sector gives the background (and, here, what has no sector of its own).
		m_device.set_level_fog_infinite(fog_override ? fog_infinite : 0.0f);
		std::optional<std::size_t> fogged = no_sector; // what the fog uniforms hold now
		auto use_fog = [&](std::optional<std::size_t> sector) {
			if(sector == fogged)
				return;
			fogged = sector;
			const light* fog = m_lighting ? (fog_override ? fog_override : (sector && *sector < m_lights.sectors.size() ? m_lights.fog(*sector) : nullptr)) : nullptr;
			if(!fog)
			{
				set_fog({0, 0, 0, 0});
				return;
			}
			m_device.set_level_fog_color({fog->color[0], fog->color[1], fog->color[2], 1});
			set_fog({fog->near, fog->far, fog->fog_near_blend, fog->fog_far_blend});
		};
		use_fog(m_camera_sector);
		if(m_world_hidden)
		{
			// 0x40B003 -> 0x424440: the pause draws a 6-by-5 colour grid before flushing
			// translucent triangles. Its dark colours replace the level's fog-clear background.
			// 0x4241C0 supplies separable sine waves and a cool/dark/warm palette, in byte RGB.
			const auto now = std::chrono::steady_clock::now();
			if(!m_pause_background_start) m_pause_background_start = now;
			const float frame = float(std::chrono::duration<double>(now - *m_pause_background_start).count() * 60.0);
			std::array<vertex, 30> grid;
			for(int y = 0; y < 5; ++y)
				for(int x = 0; x < 6; ++x)
				{
					const float horizontal = 14 * std::sin(frame * 0.0122718466f + x * 1.04719758f)
						+ 8 * std::sin(frame * 0.036815539f + x * 1.57079637f)
						+ 6 * std::sin(frame * 0.0245436933f + x * 2.09439516f);
					const float vertical = 12 * std::sin(frame * 0.0336599201f + y * 1.57079637f)
						+ 10 * std::sin(frame * 0.0168299600f + y * 0.942477822f);
					const int wave = int(horizontal) + int(vertical); // truncated separately by the exe
					const glm::vec3 end = wave < 0 ? glm::vec3(8, 23, 34) : glm::vec3(94, 17, 9);
					glm::vec3 color = glm::vec3(5) + (end - glm::vec3(5)) * (std::abs(wave) / 52.0f);
					if((x == 2 || x == 3) && (y == 2 || y == 3)) color = glm::vec3(5);
					for(int c = 0; c < 3; ++c) color[c] = float(int(color[c])) / 255.0f;
					grid[y * 6 + x] = { glm::vec3(x * 0.4f - 1, 1 - y * 0.5f, 0), {}, {}, {}, glm::vec4(color, 1) };
				}
			std::vector<vertex> triangles;
			for(int y = 0; y < 4; ++y)
				for(int x = 0; x < 5; ++x)
					for(int corner : { y * 6 + x, y * 6 + x + 1, (y + 1) * 6 + x,
						y * 6 + x + 1, (y + 1) * 6 + x + 1, (y + 1) * 6 + x })
						triangles.push_back(grid[corner]);
			set_blend(blend::none);
			depth_write = false;
			m_device.set_level_view_projection(fog_identity);
			m_device.set_level_sky_eye(glm::vec3(0.0f));
			m_device.set_level_model(fog_identity);
			m_device.set_level_lighting(level_lighting::vertex_colour);
			set_fog({0, 0, 0, 0});
			m_device.set_level_uv_offset({0, 0});
			m_device.bind_texture(m_white);
			m_device.bind_vertex_layout(m_sprite_vao);
			m_device.bind_vertex_buffer(m_sprite_vbo);
			m_device.set_vertex_data(std::as_bytes(std::span(triangles)), buffer_usage::stream_draw);
			draw_triangles(pipeline_for(true, false), 0, int(triangles.size()));
			depth_write = true;
			m_device.set_level_view_projection(view_projection);
			m_device.set_level_sky_eye(eye);
			fogged = no_sector;
			use_fog(m_camera_sector);
		}

		auto angular_sky_for = [&](texture_handle texture, std::size_t sector) -> const angular_sky_recipe* {
			const auto sky = m_angular_skies.find(texture);
			if(sky == m_angular_skies.end())
				return nullptr;
			const auto& sectors = sky->second->sectors;
			return sectors.empty() || std::ranges::find(sectors, sector) != sectors.end() ? sky->second : nullptr;
		};
		auto set_texture_scroll = [&](const batch& b, const angular_sky_recipe* recipe, double time, double wrap) {
			if(recipe)
				time *= recipe->drift;
			const glm::vec2 offset(std::fmod(b.scroll_offset.x + double(b.scroll.x) * time, wrap),
				std::fmod(b.scroll_offset.y + double(b.scroll.y) * time, wrap));
			if(recipe)
			{
				// Turn about Z using the dominant authored scroll axis, or rise: a growing V offset
				// moves the clouds up (uv.y runs against the elevation).
				const bool use_v = std::abs(b.scroll.y) > std::abs(b.scroll.x);
				const float along = use_v ? offset.y : offset.x;
				if(recipe->rises)
					m_device.set_level_uv_offset({0.0f, std::abs(along)});
				else
					m_device.set_level_uv_offset({along, 0.0f});
				m_device.set_level_angular_sky(recipe->repeats_per_turn);
			}
			else
				m_device.set_level_uv_offset({offset.x, offset.y});
		};
		submission::stage(submission::pass::sky);
		// The sky first, behind everything: the camera's sector's, unlit and unfogged, centred on the
		// camera so it never comes nearer. It counts as infinitely far, so a fog override's infinite
		// distance hides it like any far object (the real game shows only the background colour
		// during Jail_10's big flash).
		if(m_lighting && !m_world_hidden && !(fog_override && fog_infinite > 0))
		{
			auto s = m_camera_sector;
			auto sky = s ? m_skies.find(*s) : m_skies.end();
			if(sky != m_skies.end())
			{
				const glm::vec4 fog_was = current_fog;
				set_fog({0, 0, 0, 0});
				set_blend(blend::none);
				m_device.set_level_alpha_cut(-1.0f);
				m_device.set_level_lighting(level_lighting::unlit);
				glm::mat4 model = glm::translate(glm::mat4(1.0f), eye) * glm::scale(glm::mat4(1.0f), glm::vec3(500.0f));
				m_device.set_level_model(model);
				const batch& b = sky->second;
				m_device.bind_vertex_layout(m_vao);
				const texture_handle texture = texture_at(b.animation, b.texture);
				m_device.bind_texture(texture);
				const auto* recipe = angular_sky_for(texture, *s);
				set_texture_scroll(b, recipe, m_time, 1.0);
				draw_triangles(pipeline_for(false, false), b.first, b.count);
				if(recipe) m_device.set_level_angular_sky(0.0f);
				set_fog(fog_was);
			}
		}

		// The lights on each part: its sector's, the strongest few where it stands.
		std::vector<level_light_parameters> part_light(parts.size());
		if(m_lighting)
		{
			for(std::size_t i = 0; i < parts.size(); i++)
				part_light[i] = lights_for(parts[i]);
		}
		// Each part's sector, for its fog. Screen objects are drawn in a pass without fog (0x45CC80
		// clears it, 0x424190).
		std::vector<std::optional<std::size_t>> part_sector(parts.size());
		for(std::size_t i = 0; i < parts.size(); i++)
		{
			const part& p = parts[i];
			if(p.screen)
				continue;
			glm::vec3 at(p.model[3]);
			part_sector[i] = p.sector ? p.sector : m_lights.sector_at({ at.x, at.y, at.z });
		}

		m_device.bind_vertex_layout(m_vao);
		const glm::mat4 identity(1.0f);
		// One-sided surfaces (material flag 0x400): the drivers drop triangles by the sign of their
		// projected area (GliVd1vf.dll 0x1000311B, 0x10003520/0x10003580; GliDX6vf.dll 0x1000237B).
		// Keeping a positive area there is keeping counter-clockwise here (the other way round shows
		// Rayman's face through the back of his head).
		static const bool no_cull = std::getenv("OPENRAYMAN_NO_CULL") != nullptr;
		// A mirrored part (negative determinant: Rayman's left shoe is the right one with a
		// negative scale) turns its triangles' winding over on screen, so the side kept swaps.
		bool mirrored = false;
		auto use_cull = [&](cull faces) {
			winding = pipeline_cull::none;
			if(!no_cull && faces != cull::none)
				winding = (faces == cull::keep_positive) != mirrored ? pipeline_cull::keep_ccw : pipeline_cull::keep_cw;
		};
		auto set_model = [&](const glm::mat4& model) {
			m_device.set_level_model(model);
			mirrored = glm::determinant(glm::mat3(model)) < 0.0f;
		};
		bool indexed_deferred = false;
		bool backdrop_pass = false;
		bool sky_pass = false;
		float marsh_foot = 0.7f; // where down its picture its foot starts to fade
		glm::vec2 marsh_slide(0.0f); // of the marsh backdrop card being drawn, in its picture's u and v
		submission::stage(submission::pass::setup);
		// The sky pass's own view, model and eye, to return to after a lightning card.
		glm::mat4 sky_vp_now(1.0f), sky_model_now(1.0f);
		glm::vec3 sky_eye_now(0.0f);
		auto is_backdrop = [&](std::size_t sector) {
			return std::ranges::find(m_backdrop_sectors, sector) != m_backdrop_sectors.end();
		};
		auto visible = [&](std::size_t sector) {
			const bool sky = std::ranges::find(m_backdrop_skies, sector) != m_backdrop_skies.end();
			if(sky_pass) return sky && drawn(sector);
			// The backdrop shows only where the game would draw its sector (the camera sector's
			// +0x24 list), so it stays out of views where the game doesn't show it.
			return backdrop_pass ? is_backdrop(sector) && drawn(sector) : !sky && !is_backdrop(sector) && drawn(sector);
		};
		bool star_box_drawn = false;
		auto draw_batches = [&, this](std::span<const batch> batches, blend mode, bool cores = false, bool screen_depth = false) {
			bool covered = false;
			for(const batch& b : batches)
			{
				if(b.mode != mode || !visible(b.sector) || m_hidden_scenery.contains(b.object))
					continue;
				// Water_20's star walls: any of them in view shows the star box, once, in their place. Drawn
				// together at the farthest depth they flickered (user, 2026-12-25): neither was in front.
				const bool stars = m_star_sky && b.well == 2;
				if(stars && star_box_drawn)
					continue;
				if(b.sector != no_sector)
					use_fog(b.sector);
				const light* sky_fog = sky_pass && m_lighting && b.sector < m_lights.sectors.size() ? m_lights.fog(b.sector) : nullptr;
				// Sector 4's overlay cards have no fog light. Use the visible shell's
				// colour so their horizon fade agrees with the sky they brighten.
				if(sky_pass && m_lighting && !sky_fog)
					for(const auto sector : m_backdrop_skies)
						if(drawn(sector) && (sky_fog = m_lights.fog(sector))) break;
				m_device.set_level_sky_haze(sky_fog ? m_sky_haze : 0.0f);
				if(sky_fog)
					m_device.set_level_sky_haze_color({sky_fog->color[0], sky_fog->color[1], sky_fog->color[2]});
				use_cull(b.faces);
				// Depth writes are independent of alpha blending (0x424A00; GliVd1vf 0x10007E18).
				// Deferred triangles have depth writes cleared by the driver queue (0x1000125F).
				depth_write = cores || ((mode == blend::none || screen_depth) && b.depth_write);
				const texture_handle texture = texture_at(b.animation, b.texture);
				m_device.bind_texture(texture);
				const bool lightning = mode == blend::alpha && m_soft_lightning && m_lightning_textures.contains(texture);
				m_device.set_level_lightning(lightning ? 1.0f : 0.0f);
				// Lightning cards stay where the game puts them, seen from the real camera: drawn from
				// the far sky eye they sank to the horizon, far ahead (user, 2026-11-13). They only
				// brighten what is behind them, so the far clouds they light can stay far. No depth
				// test: the shell's depth comes from the other eye.
				const bool flash_near = lightning && sky_pass;
				if(flash_near)
				{
					m_device.set_level_view_projection(view_projection);
					m_device.set_level_model(fog_identity);
					m_device.set_level_fog_model(fog_identity);
					m_device.set_level_sky_eye(eye);
					m_device.set_level_camera(eye);
				}
				// 0x424C00 wraps the current offset at a whole texture width, including mirrored textures.
				const auto* angular_sky = b.sector != no_sector && mode == blend::none
					? angular_sky_for(texture, b.sector) : nullptr;
				// Ours: the Hall of Doors' river spreads out from the waterfall's foot (u_falls).
				const bool tar = m_tar && b.well == 3 && !m_tar_feet.empty();
				const bool falls = !tar && m_falls_reversed && b.well == 3 && m_fall_foot;
				if(tar)
				{
					// The tar spreads from whichever fall is nearer, slower than water.
					m_device.set_level_falls({1.0f, m_tar_feet[0].x, m_tar_feet[0].y, float(std::fmod(m_time, 3600.0))});
					const bool two = m_tar_feet.size() > 1;
					m_device.set_level_falls_second({two ? 1.0f : 0.0f, two ? m_tar_feet[1].x : 0.0f, two ? m_tar_feet[1].y : 0.0f, 1.0f}); // w: tar ripples
				}
				else
				{
					m_device.set_level_falls({falls ? 1.0f : 0.0f, falls ? m_fall_foot->x : 0.0f, falls ? m_fall_foot->y : 0.0f, falls ? float(std::fmod(m_time, 3600.0)) : 0.0f});
					m_device.set_level_falls_second({0, 0, 0, 0});
				}
				// The star materials keep counting past whole widths: their scrambled tiles are picked by
				// position, so wrapping every width would reshuffle the whole field.
				const double wrap = m_well && (b.well == 1 || b.well == 2) ? 1000.0 : 1.0;
				set_texture_scroll(b, angular_sky, m_time * (sky_pass ? m_sky_drift : 1.0f), wrap);
				m_device.set_level_swirl({m_swirl_centre && m_world_hidden && b.pause_swirl ? 1.0f : 0.0f, m_world_hidden && b.pause_swirl ? float(m_time) : 0.0f});
				if(m_lake && b.well == 2)
				{
					// The Hall of Doors' star overlay: it ripples in place and twinkles (no depth, no flow).
					m_device.set_level_well({2.0f, 0.0f, 0.0f, 0.0f});
					m_device.set_level_lake({1.0f, float(std::fmod(m_time, 6283.1853))});
				}
				else if(m_star_sky && b.well == 2)
				{
					// How far the middle and the farthest stars have turned (shader).
					const auto turned = [this](double speed) { return float(std::fmod(m_time * speed, 6.283185307179586)); };
					m_device.set_level_well({10.0f, 0.0f, turned(0.009), turned(0.02)});
					m_device.set_level_lake({0.0f, float(std::fmod(m_time, 6283.1853))});
				}
				else if(b.well == 9)
					// A marsh forest backdrop: how far its glow has slid behind the leaves (shader).
					m_device.set_level_well({9.0f, marsh_slide.x, marsh_slide.y, marsh_foot});
				else if(m_soft_beams && b.well == 7)
					m_device.set_level_well({7.0f, 0.0f, 0.0f, 0.0f}); // the lasers' floor glow fades out (shader)
				else if(m_lanterns_glow && b.well == 6)
				{
					// The lanterns' holes glow and flicker (shader, u_well.x 6; u_lake.y is the clock).
					m_device.set_level_well({6.0f, 0.0f, 0.0f, 0.0f});
					m_device.set_level_lake({0.0f, float(std::fmod(m_time, 6283.1853))});
				}
				else if(m_liquid && (b.well == 5 || b.well == 8))
				{
					// The green liquid drifts slowly one way while its ripples slosh (shader, u_well.x 5); the
					// forest water (8) does the same at 0.4 strength (u_well.y; 0 means full).
					// Ski_10's duckweed water (8) is two layers on many differently mapped pieces: no drift (it
					// pushed neighbouring pieces apart into visible lines), a world-space bend so pieces and
					// layers move together, at 0.25 strength (user, 2026-12-12).
					const bool gentle = b.well == 8;
					m_device.set_level_well({5.0f, gentle ? 0.25f : 0.0f, gentle ? 0.0f : float(std::fmod(m_time * 0.006, 1000.0)), gentle ? 0.0f : float(std::fmod(m_time * 0.004, 1000.0))});
					m_device.set_level_lake({0.0f, float(std::fmod(m_time, 6283.1853))});
				}
				else if(m_well && b.well == 1)
				{
					// Star layers below the surface; the deeper ones also drift slowly on their own.
					// The lake's deep layers drift at a quarter of the well's pace: a lake, not a river.
					const double drift = m_lake ? 0.25 : 1.0;
					m_device.set_level_well({1.0f, m_well_depth, float(std::fmod(m_time * -0.02 * drift, 1000.0)), float(std::fmod(m_time * -0.05 * drift, 1000.0))});
					m_device.set_level_lake({m_lake ? 1.0f : 0.0f, float(std::fmod(m_time, 6283.1853))});
					m_device.set_level_twinkle(m_twinkle ? 1.0f : 0.0f);
					const bool flat = m_star_flat && m_star_texels > 0 && m_star_floor < 1e29f;
					m_device.set_level_star_floor({flat ? m_star_floor : 0.0f, flat ? m_star_texels : 0.0f});
				}
				m_device.set_level_material_ambient(b.ambient);
				m_device.set_level_material_diffuse(b.diffuse);
				// Ours: the marsh water sinks into the fog before it reaches the forest pictures (user,
				// 2026-12-21); Ski_10's own fog ends at 200 units, past the nearer ones.
				const glm::vec4 water_fog = current_fog;
				const bool thick = b.well == 8 && !m_marsh_cards.empty() && !m_marsh_path.empty() && current_fog.y > current_fog.x;
				if(thick)
					m_device.set_level_fog({ std::min(water_fog.x, 40.0f), std::min(water_fog.y, 130.0f), water_fog.z, 1.0f });
				// The far stars lie behind everything, whatever wall they are seen through, and take no
				// fog.
				if(stars)
				{
					glm::mat4 farthest = view_projection;
					for(int column = 0; column < 4; column++) farthest[column][2] = farthest[column][3] * 0.999999f;
					m_device.set_level_view_projection(farthest);
					m_device.set_level_fog({ 0, 0, 0, 0 });
					depth_write = true;
				}
				covered = cutout_coverage(mode, texture);
				const auto pipeline = pipeline_for(false, !flash_near, covered, lightning);
				if(stars)
				{
					star_box_drawn = true;
					set_model(glm::translate(glm::mat4(1.0f), eye) * glm::scale(glm::mat4(1.0f), glm::vec3(50.0f)));
					use_cull(cull::none);
					draw_triangles(pipeline_for(false, !flash_near, covered, lightning), m_star_box, 36);
					set_model(glm::mat4(1.0f));
					use_cull(b.faces);
				}
				else if(indexed_deferred)
				{
					m_device.bind_pipeline(pipeline);
					m_device.draw_indexed_triangles(std::size_t(b.first), b.count);
					game::profiler::add(game::profiler::counter::triangles, std::uint64_t(b.count / 3));
				}
				else
					draw_triangles(pipeline, b.first, b.count);
				if(angular_sky) m_device.set_level_angular_sky(0.0f);
				m_device.set_level_swirl({0, 0});
				depth_write = mode == blend::none || cores;
				if(thick || stars) m_device.set_level_fog(water_fog);
				if(stars) m_device.set_level_view_projection(view_projection);
				m_device.set_level_well({0, 0, 0, 0});
				m_device.set_level_falls({0, 0, 0, 0}); m_device.set_level_falls_second({0, 0, 0, 0});
				if(flash_near)
				{
					const glm::mat4 sky_fog_now = glm::inverse(sky_model_now);
					m_device.set_level_view_projection(sky_vp_now);
					m_device.set_level_model(sky_model_now);
					m_device.set_level_fog_model(sky_fog_now);
					m_device.set_level_sky_eye(sky_eye_now);
					m_device.set_level_camera(fog_override ? eye : sky_eye_now);
				}
				if(lightning && active_blend == pipeline_blend::alpha)
					m_device.bind_pipeline(pipeline_for(false));
				m_device.set_level_lightning(0.0f);
			}
			if(covered)
				m_device.bind_pipeline(pipeline_for(false));
		};
		auto morph_geometry = [&](const part& p) -> const geometric_object* {
			const auto& a = m_meshes[p.mesh].geometry;
			const geometric_object* b = p.morph_mesh && *p.morph_mesh < m_meshes.size() ? &m_meshes[*p.morph_mesh].geometry : nullptr;
			if(b && (a.elements.size() != b->elements.size() || a.vertices.size() != b->vertices.size() ||
				a.normals.size() != b->normals.size() || !a.sprites.empty() || !b->sprites.empty() ||
				!a.skipped_types.empty() || !b->skipped_types.empty())) b = nullptr;
			return b;
		};
		// Temporarily replace this mesh's expanded corners for morphing and saved vertex colours;
		// restore them after drawing so other instances keep their own state.
		auto morph = [&](const part& p, bool restore) {
			const mesh& source = m_meshes[p.mesh];
			const auto& a = source.geometry;
			const auto* b = morph_geometry(p);
			const std::vector<saved_vertex_colour>* colours = nullptr;
			const auto selected = p.colour_set.value_or(a.lod_count == 1 ? 1 : 0);
			if(selected && selected <= a.colour_sets.size())
			{
				const auto& set = a.colour_sets[selected - 1];
				if(!set.empty() && set[0].size() == a.vertices.size()) colours = &set[0];
			}
			if(source.vertices.empty() || (!b && !colours)) return;
			m_device.bind_vertex_buffer(m_vbo);
			if(restore)
			{
				m_device.override_vertex_range(std::size_t(source.first) * sizeof(vertex), source.vertices, true);
				return;
			}
			std::vector<vertex> blended(source.vertices.size() / sizeof(vertex));
			std::memcpy(blended.data(), source.vertices.data(), source.vertices.size());
			const float amount = p.morph_amount / 100.0f;
			for(vertex& v : blended)
			{
				const auto i = v.source_index;
				if(colours)
				{
					const auto& c = (*colours)[i];
					v.color = glm::vec4(c[0], c[1], c[2], c[3]) / 256.0f;
				}
				if(!b) continue;
				const auto& pos = b->vertices[i];
				v.position = glm::mix(v.position, glm::vec3(pos[0], pos[1], pos[2]), amount);
				if(i < b->normals.size())
				{
					const auto& n = b->normals[i];
					auto normal = glm::mix(v.normal, glm::vec3(n[0], n[1], n[2]), amount);
					if(glm::length(normal) > 1e-8f) v.normal = glm::normalize(normal);
				}
			}
			m_device.override_vertex_range(std::size_t(source.first) * sizeof(vertex), std::as_bytes(std::span(blended)), false);
		};
		// Sky was drawn above. These static-only recipes keep the same materials,
		// fog, lighting and cut-out cores as normal scenery, with their own depth. Nothing of the
		// world draws while it is hidden (the pause grid), so neither do they.
		if(!m_backdrop_sectors.empty() && !m_world_hidden)
		{
			auto draw_static_pass = [&](const glm::vec3& pass_eye, const glm::mat4& model) {
				submission::stage(submission::pass::sky);
				set_model(model);
				m_device.set_level_lighting(m_lighting ? level_lighting::scenery : level_lighting::stand_in);
				set_blend(blend::none);
				draw_batches(m_batches, blend::none);
				m_device.set_level_alpha_cut(0.9f);
				m_device.set_level_light_alpha(1.0f);
				for(const auto& s : m_see_through)
					if(m_solid_cores.contains(s.b.texture))
						draw_batches(std::span(&s.b, 1), blend::alpha, true);
				std::vector<const see_through_triangle*> order;
				for(const auto& t : m_see_through_triangles)
					if(visible(m_see_through[t.object].b.sector) && !m_hidden_scenery.contains(m_see_through[t.object].b.object)) order.push_back(&t);
				std::ranges::stable_sort(order, [&](const auto* a, const auto* b) {
					return glm::length(glm::vec3(model * glm::vec4(a->centre, 1)) - pass_eye) > glm::length(glm::vec3(model * glm::vec4(b->centre, 1)) - pass_eye);
				});
				for(const auto* t : order)
				{
					batch b = m_see_through[t->object].b;
					b.first = t->first;
					b.count = 3;
					set_blend(b.mode);
					draw_batches(std::span(&b, 1), b.mode);
				}
			};
			// Jail_10's IPO sky shells and cloud/lightning cards precede the backdrop.
			// Retain sky-shell depth while drawing clouds so the shell still clips them.
			sky_pass = true;
			// The sea and ship have separate shells at different heights. Follow the
			// eye between their layers so that the view stays inside the visible shell.
			glm::vec3 sky_anchor = m_backdrop_anchor;
			if(!m_backdrop_skies.empty() && m_sky_floor)
				sky_anchor.z = std::min(std::max(eye.z, *m_sky_floor), m_backdrop_anchor.z);
			const glm::vec3 sky_eye = sky_anchor + (eye - sky_anchor) * m_sky_parallax;
			// The horizontal stretch can carry the shell beyond the normal far plane.
			// Extend only this pass's clip range, preserving the supplied near plane/FOV.
			glm::mat4 sky_projection = projection;
			if(!m_backdrop_skies.empty() && m_sky_stretch > 1.0f)
			{
				const float near = projection[3][2] / (projection[2][2] - 1.0f);
				const float far = projection[3][2] / (projection[2][2] + 1.0f) * m_sky_stretch;
				sky_projection[2][2] = -(far + near) / (far - near);
				sky_projection[3][2] = -2.0f * far * near / (far - near);
			}
			const glm::mat4 sky_vp = sky_projection * glm::mat4(glm::mat3(view));
			m_device.set_level_view_projection(sky_vp);
			m_device.set_level_camera(fog_override ? eye : sky_eye);
			m_device.set_level_sky_eye(sky_eye);
			const glm::mat4 sky_model = glm::translate(identity, sky_anchor) *
				glm::scale(identity, glm::vec3(m_sky_stretch, m_sky_stretch, 1)) * glm::translate(identity, -sky_anchor);
			const glm::mat4 sky_fog_model = glm::inverse(sky_model);
			sky_vp_now = sky_vp;
			sky_model_now = sky_model;
			sky_eye_now = sky_eye;
			m_device.set_level_fog_model(sky_fog_model);
			draw_static_pass(sky_eye, sky_model);
			m_device.set_level_fog_model(identity);
			m_device.set_level_sky_haze(0.0f);
			clear_depth();
			sky_pass = false;
			backdrop_pass = true;
			const glm::vec3 far_eye = m_backdrop_anchor + (eye - m_backdrop_anchor) * m_backdrop_parallax;
			m_device.set_level_view_projection(view_projection); // the same turn, from its own eye
			// A scripted flash measures depth from the real eye. Parallax must not
			// change its coverage on the distant scenery relative to the sky/world.
			m_device.set_level_camera(fog_override ? eye : far_eye);
			m_device.set_level_sky_eye(far_eye);
			draw_static_pass(far_eye, identity);
			clear_depth();
			m_device.set_level_view_projection(view_projection);
			m_device.set_level_camera(eye);
			m_device.set_level_sky_eye(eye);
			backdrop_pass = false;
			use_fog(m_camera_sector);
		}

		// Ours (Visual improvements, user 2026-12-21): the marsh forest backdrops. Each card is a window
		// of dark leaves, with the far trees and the glow behind it (marsh_layers.h) sliding as the
		// camera moves round it: by the sine of the angle it is seen at, so the slide has an end. Up
		// and down it is a third of that; the ride looks up at every card.
		// They also shift along their own width with a camera that moves
		// sideways, as if they stood further off (marsh_paths.h).
		const bool marsh_far = !m_marsh_path.empty(), marsh_shown = !m_marsh_cards.empty() && !m_world_hidden;
		auto draw_marsh = [&] {
			m_device.set_level_lighting(m_lighting ? level_lighting::scenery : level_lighting::stand_in);
			for(const marsh_card& card : m_marsh_cards)
			{
				marsh_foot = card.foot;
				const glm::vec3& c = card.centre;
				const glm::vec3& r = card.right;
				const marsh::point centre{ c.x, c.y, c.z }, along{ r.x, r.y, r.z }, from{ eye.x, eye.y, eye.z };
				const glm::vec3 shift = card.bayou ? r * marsh::bayou_shift(centre, along, card.usual_side, card.width, from)
					: marsh_far ? r * marsh::side_shift(centre, along, card.usual_side, from) : glm::vec3(0.0f);
				set_model(glm::translate(identity, shift));
				const glm::vec3 to = card.centre + shift - eye;
				const float distance = glm::length(to);
				if(distance < 1e-3f)
					continue;
				marsh_slide = glm::vec2(0.3f * glm::dot(to, card.right), 0.1f * glm::dot(to, card.down)) / distance;
				if(card.bayou) // more, and none from where the way sees it, so the picture is whole there
					marsh_slide = { marsh::bayou_slide(centre, along, card.usual_side, 0.25f, from),
						marsh::bayou_slide(centre, { card.down.x, card.down.y, card.down.z }, card.usual_down, 0.08f, from) };
				set_blend(card.b.mode);
				draw_batches(std::span(&card.b, 1), card.b.mode);
			}
			set_model(identity);
		};
		// Where the marsh ends in the open they are far scenery behind everything: drawn first, then the
		// depth is cleared and the world, water and trees included, draws over them. The other
		// levels have walls behind theirs: those are drawn in their place, after the solid surfaces.
		if(marsh_shown && marsh_far)
		{
			submission::stage(submission::pass::sky);
			draw_marsh();
			clear_depth();
		}

		light_beams(true);
		// Solid surfaces first, the level's and the actors'.
		submission::stage(submission::pass::opaque);
		blend current = blend::none;
		set_blend(current);
		set_model(identity);
		m_device.set_level_lighting(m_lighting ? level_lighting::scenery : level_lighting::stand_in);
		draw_batches(m_batches, blend::none);
		submission::stage(submission::pass::actors);
		m_device.set_level_lighting(m_lighting ? level_lighting::actors : level_lighting::stand_in);
		for(std::size_t i = 0; i < parts.size(); i++)
		{
			if(parts[i].screen || parts[i].alpha < 1)
				continue; // drawn blended, with the see-through ones
			set_model(parts[i].model);
			m_device.set_level_lights(part_light[i]);
			use_fog(part_sector[i]);
			m_device.set_level_part_alpha(parts[i].alpha);
			morph(parts[i], false);
			draw_batches(m_meshes[parts[i].mesh].batches, blend::none);
			morph(parts[i], true);
		}
		m_device.set_level_sharpen(0.0f);
		m_device.set_level_part_alpha(1.0f);
		if(marsh_shown && !marsh_far)
		{
			use_fog(m_camera_sector);
			draw_marsh();
			set_blend(current);
		}
		submission::stage(submission::pass::cores);
		// The nearly opaque middle of cut-out-like soft surfaces (a leaf, not its fringe) is solid
		// too: it hides whatever see-through things lie behind it, however they're sorted (sprites come
		// last). Not for soft gradients like light rays, whose bright body must stay see-through.
		m_device.set_level_alpha_cut(0.9f);
		m_device.set_level_light_alpha(1.0f);
		m_device.set_level_lighting(m_lighting ? level_lighting::scenery : level_lighting::stand_in);
		set_model(identity);
		auto draw_cores = [&](std::span<const batch> batches) {
			for(const batch& b : batches)
			{
				if(m_solid_cores.contains(b.texture))
					draw_batches(std::span(&b, 1), blend::alpha, true);
			}
		};
		for(const see_through& s : m_see_through)
			draw_cores(std::span(&s.b, 1));
		m_device.set_level_lighting(m_lighting ? level_lighting::actors : level_lighting::stand_in);
		for(std::size_t i = 0; i < parts.size(); i++)
		{
			if(parts[i].screen || parts[i].alpha < 1)
				continue;
			set_model(parts[i].model);
			m_device.set_level_lights(part_light[i]);
			use_fog(part_sector[i]);
			m_device.set_level_part_alpha(parts[i].alpha);
			morph(parts[i], false);
			draw_cores(m_meshes[parts[i].mesh].batches);
			morph(parts[i], true);
		}
		m_device.set_level_sharpen(0.0f);
		m_device.set_level_part_alpha(1.0f);
		// Back to the solid settings (cut 0.5, no light alpha): `current` is still blend::none, so a
		// colour-keyed sprite drawn before anything else changes the blend would keep the cores' 0.9.
		set_blend(current);

		use_fog(m_camera_sector);
		use_cull(cull::none);
		submission::stage(submission::pass::shadows);
		// Shadows: blobs laid on the ground below the actors that cast them, over the solid surfaces.
		if(m_shadow_texture && !m_shadows.empty())
		{
			std::vector<vertex> quads;
			for(const shadow& s : m_shadows)
			{
				auto ground = ground_below(glm::vec3(s.actor[3]));
				if(!ground)
					continue;
				const auto& [at, n] = *ground;
				// Projected straight down like the game's: the actor's X and Y, flattened.
				glm::vec2 x(s.actor[0]), y;
				x = glm::length(x) < 1e-4f ? glm::vec2(1, 0) : glm::normalize(x);
				y = glm::vec2(-x.y, x.x);
				const glm::vec2 c(at);
				const float reach = std::max(s.size.x, s.size.y);
				// u 0..2 and v -1..1 across the blob, its centre (u 1, v 0) in the middle, mirrored
				// outwards; outside the bounds nothing is drawn.
				const glm::vec4 bounds{ 0, -1, 2, 1 };
				auto uv = [&](const glm::vec3& p) {
					glm::vec2 d = glm::vec2(p) - c;
					return glm::vec2(1 + glm::dot(d, x) / s.size.x, glm::dot(d, y) / s.size.y);
				};
				// Copy the opaque geometry under the blob at its original depth, so the shadow can
				// follow creases and steps and test against pixels the receiver actually covered.
				for(std::size_t i = 0; i + 2 < m_floor.size(); i += 3)
				{
					if(!catches_shadow(i / 3))
					continue;
				const glm::vec3 &a = m_floor[i], &b = m_floor[i + 1], &d = m_floor[i + 2];
					if(std::min({ a.x, b.x, d.x }) > c.x + reach || std::max({ a.x, b.x, d.x }) < c.x - reach ||
						std::min({ a.y, b.y, d.y }) > c.y + reach || std::max({ a.y, b.y, d.y }) < c.y - reach)
						continue;
					if(std::min({ a.z, b.z, d.z }) > at.z + 1.5f || std::max({ a.z, b.z, d.z }) < at.z - 1.5f)
						continue;
					glm::vec3 face = glm::cross(b - a, d - a);
					if(glm::length(face) < 1e-8f || std::abs(glm::normalize(face).z) < 0.3f)
						continue; // walls catch no shadow
					// The blob is mapped by X and Y only, so a big slope that merely reaches the
					// ground's height somewhere would show it where it passes above (or below) the
					// actor. Its plane must be near the ground under the blob's centre.
					const float plane_z = a.z - (face.x * (c.x - a.x) + face.y * (c.y - a.y)) / face.z;
					if(std::abs(plane_z - at.z) > 0.75f)
						continue;
					for(const glm::vec3* p : { &a, &b, &d })
						quads.push_back({ *p, uv(*p), n, bounds });
				}
			}
			if(!quads.empty())
			{
				set_blend(current = blend::alpha);
				m_device.set_level_lighting(level_lighting::unlit);
				set_model(identity);
				m_device.set_level_uv_offset({0, 0});
				m_device.set_level_edge_clamp(2.0f);
				// Cut-out foliage leaves holes in the opaque depth, which cannot receive a shadow.

				m_device.bind_vertex_layout(m_sprite_vao);
				m_device.bind_vertex_buffer(m_sprite_vbo);
				m_device.set_vertex_data(std::as_bytes(std::span(quads)), buffer_usage::stream_draw);
				m_device.bind_texture(m_shadow_texture);
				draw_triangles(m_shadow_pipeline, 0, int(quads.size()));

				m_device.set_level_edge_clamp(m_edge_clamp ? 1.0f : 0.0f);
				m_device.bind_vertex_layout(m_vao);
			}
		}

		submission::stage(submission::pass::deferred);
		// Then soft and glowing triangles over the solid scene, using the driver's depth buckets.
		constexpr std::size_t level = SIZE_MAX;
		struct see_through_draw
		{
			transparent_sort_key key;
			const batch* b;
			std::size_t part;
			int first; // one expanded triangle in the vertex buffer
			blend mode = blend::alpha; // how it's drawn: its own, or alpha for a screen object's cut-outs
		};
		std::vector<see_through_draw> order;
		// GliVd1vf 0x10002151 uses the smallest reciprocal depth of the triangle's corners.
		// 0x100011B0 buckets its float bits and prepends to a linked list: equal depths draw in
		// reverse submission order. The swirl's coincident layers depend on this tie rule.
		auto enqueue = [&](const batch& b, std::size_t part_index, int first, blend mode,
			const std::array<glm::vec3, 3>& corners) {
			std::array<float, 3> depths;
			for(int k = 0; k < 3; ++k) depths[k] = glm::dot(corners[k] - eye, forward);
			order.push_back({ transparent_sort_key::from_depths(depths, order.size(), part_index != level && parts[part_index].screen),
				&b, part_index, first, mode });
		};
		for(const see_through_triangle& t : m_see_through_triangles)
			if(visible(m_see_through[t.object].b.sector) && !m_hidden_scenery.contains(m_see_through[t.object].b.object))
				enqueue(m_see_through[t.object].b, level, t.first, m_see_through[t.object].b.mode, t.corners);
		for(std::size_t i = 0; i < parts.size(); i++)
		{
			const auto& source = m_meshes[parts[i].mesh];
			const auto* target = morph_geometry(parts[i]);
			for(const batch& b : source.batches)
			{
				// A screen object's cut-outs are blended too, so their sharpened edges can be smooth
				// (u_sharpen); in the solid pass they'd be cut at a staircase of texels.
				if(b.mode != blend::none || parts[i].screen || parts[i].alpha < 1)
					for(int t = b.first; t + 2 < b.first + b.count; t += 3)
					{
						std::array<glm::vec3, 3> corners;
						for(int k = 0; k < 3; ++k)
						{
							vertex v;
							std::memcpy(&v, source.vertices.data() + (t + k - source.first) * sizeof(vertex), sizeof(vertex));
							if(target)
							{
								const auto& position = target->vertices[v.source_index];
								v.position = glm::mix(v.position, glm::vec3(position[0], position[1], position[2]), parts[i].morph_amount / 100.0f);
							}
							corners[k] = glm::vec3(parts[i].model * glm::vec4(v.position, 1));
						}
						enqueue(b, i, t, b.mode == blend::none ? blend::alpha : b.mode, corners);
					}
			}
		}
		// Screen objects come after everything of the world: the exe draws them in a view of their
		// own (0x419A30 -> 0x45CC80) once the world is done. Sorted by distance with the rest, the
		// pause menu's swirl (an actor around the camera) painted over the menu's Lum.
		std::ranges::stable_sort(order, [&](const see_through_draw& a, const see_through_draw& b) {
			return a.key < b.key;
		});
		// The star box lies behind everything but is drawn with the first star wall (draw_batches), so
		// that one goes first: see-through things sorted before it would get stars on top of them.
		if(m_star_sky)
			if(const auto star = std::ranges::find_if(order, [&](const see_through_draw& d) { return d.part == level && d.b->well == 2; }); star != order.end())
				std::rotate(order.begin(), star, star + 1);
		// Index the original expanded vertices in EXACT sorted order, including reversed depth
		// ties. GL 3.3 and ES 3.0 both support uint indices. Upload once for all three stages.
		if(!submission::baseline())
		{
			std::vector<std::uint32_t> indices;
			indices.reserve(order.size() * 3);
			for(const auto& d : order)
				for(int corner = 0; corner < 3; ++corner)
					indices.push_back(std::uint32_t(d.first + corner));
			m_device.bind_vertex_layout(m_vao);
			m_device.bind_index_buffer(m_deferred_ebo);
			m_device.stream_indices(indices);
		}
		// 0: world transparency, 1: opaque screen cut-outs, 2: deferred screen geometry.
		auto draw_order = [&](int stage) {
			submission::stage(submission::pass::deferred);
			std::size_t placed = level - 1; // whose model and lights are set
			for(std::size_t k = 0; k < order.size(); k++)
			{
				const see_through_draw& d = order[k];
				const bool screen = d.part != level && parts[d.part].screen;
				const bool solid_screen = screen && d.b->mode == blend::none && parts[d.part].alpha == 1;
				if(stage != (screen ? (solid_screen ? 1 : 2) : 0)) continue;
				if(d.mode != current)
					set_blend(current = d.mode);
				if(d.part != placed)
				{
					if(placed < parts.size()) morph(parts[placed], true);
					placed = d.part;
					bool is_level = d.part == level;
					set_model(is_level ? identity : parts[d.part].model);
					m_device.set_level_lighting(m_lighting ? (is_level ? level_lighting::scenery : level_lighting::actors) : level_lighting::stand_in);
					m_device.set_level_part_alpha(is_level ? 1.0f : parts[d.part].alpha);
					if(!is_level)
					{
						m_device.set_level_lights(part_light[d.part]);
						use_fog(part_sector[d.part]);
						morph(parts[d.part], false);
						if(parts[d.part].screen)
						{
							set_fog({0, 0, 0, 0});
							fogged = no_sector;
						}
					}
					else
						m_device.set_level_sharpen(0.0f);
				}
				// Adjacent sorted triangles with identical state share a draw, even for
				// reversed/scattered vertex ranges. Never reorder triangles or cross parts.
				batch run = *d.b;
				run.mode = d.mode;
				run.first = submission::baseline() ? d.first : int(k * 3);
				run.count = 3;
				while(k + 1 < order.size() && order[k + 1].part == d.part &&
					order[k + 1].mode == d.mode && (submission::baseline()
						? order[k + 1].b == d.b && order[k + 1].first == run.first + run.count
						: order[k + 1].b->same_state(*d.b)))
					run.count += 3, k++;
				indexed_deferred = !submission::baseline();
				draw_batches(std::span(&run, 1), run.mode, false, solid_screen);
				indexed_deferred = false;
			}
			if(placed < parts.size()) morph(parts[placed], true);
			set_model(identity);
			m_device.set_level_sharpen(0.0f);
			m_device.set_level_part_alpha(1.0f);
			use_fog(m_camera_sector);
			use_cull(cull::none);
			// Sprites are glows and flames: they shine by themselves.
			m_device.set_level_lighting(m_lighting ? level_lighting::unlit : level_lighting::stand_in);
			m_device.set_level_uv_offset({0, 0});
		};
		draw_order(0);

		auto draw_sprites = [&](bool screen) {
			submission::stage(submission::pass::sprites);
			// The level's sprites, and the actors' where their parts are now.
			std::vector<sprite_instance> sprites = screen ? std::vector<sprite_instance>{} : m_sprites;
			for(sprite_instance& s : sprites)
				s.texture = texture_at(s.animation, s.texture);
			for(const part& p : parts)
			{
				if(p.screen != screen) continue;
				glm::vec2 scale(std::cbrt(std::abs(glm::determinant(glm::mat3(p.model)))));
				if(screen)
				{
					// 0x4291E0 uses 0x446200/0x446250 on the combined model/view matrix:
					// screen X and Y row lengths, not a single volume-average scale.
					const auto mv = glm::mat3(view * p.model);
					scale = { glm::length(glm::vec3(mv[0][0], mv[1][0], mv[2][0])),
						glm::length(glm::vec3(mv[0][1], mv[1][1], mv[2][1])) };
				}
				for(sprite_instance s : m_meshes[p.mesh].sprites)
				{
					s.center = glm::vec3(p.model * glm::vec4(s.center, 1.0f));
					s.texture = texture_at(s.animation, s.texture);
					s.half_size *= scale;
					sprites.push_back(s);
				}
			}
			std::ranges::sort(sprites, [](const sprite_instance& a, const sprite_instance& b) {
				return std::tie(a.mode, a.texture) < std::tie(b.mode, b.texture);
			});

			// Sprites: squares facing the camera, built from its right and up directions. Their normal
			// points at the stand-in sun so they come out fully lit.
			if(!sprites.empty())
			{
				glm::vec3 right(view[0][0], view[1][0], view[2][0]);
				glm::vec3 up(view[0][1], view[1][1], view[2][1]);
				glm::vec3 lit = glm::normalize(glm::vec3(0.3f, 0.2f, 0.9f));
				std::vector<vertex> quads;
				quads.reserve(sprites.size() * 6);
				for(const sprite_instance& s : sprites)
				{
					glm::vec3 x = right * s.half_size.x, y = up * s.half_size.y;
					// v counts up in the game; our textures are uploaded top row first.
					const float u = s.uv_extent.x, v = s.uv_extent.y;
					// A plain sprite shows its texture once; a mirrored one spans two copies, unbounded.
					glm::vec4 bounds{ -1e6f, -1e6f, 1e6f, 1e6f };
					if(u <= 1)
						bounds.x = 0, bounds.z = 1;
					if(v <= 1)
						bounds.y = 0, bounds.w = 1;
					vertex bl{ s.center - x - y, { 0, v }, lit, bounds }, br{ s.center + x - y, { u, v }, lit, bounds };
					vertex tl{ s.center - x + y, { 0, 0 }, lit, bounds }, tr{ s.center + x + y, { u, 0 }, lit, bounds };
					quads.insert(quads.end(), { bl, tl, br, br, tl, tr });
				}
				m_device.bind_vertex_layout(m_sprite_vao);
				m_device.bind_vertex_buffer(m_sprite_vbo);
				m_device.set_vertex_data(std::as_bytes(std::span(quads)), buffer_usage::stream_draw);
				// Additive sprites take no fog: the game's driver clears their fog factor (GliDX6vf.dll
				// 0x10008F4C for texture flag 0x20 without 0x08, used by the sprite routine 0x1000181D).
				// Faded by distance, Rayman's shot was too dim to see shrink when it ran out.
				const glm::vec4 fog_was = current_fog;
				bool covered = false;
				for(std::size_t first = 0; first < sprites.size();)
				{
					std::size_t last = first;
					while(last < sprites.size() && sprites[last].texture == sprites[first].texture && sprites[last].mode == sprites[first].mode)
						last++;
					if(sprites[first].mode != current)
						set_blend(current = sprites[first].mode);
					if(sprites[first].mode == blend::additive)
						set_fog({0, 0, 0, 0});
					else
						set_fog(fog_was);
					m_device.bind_texture(sprites[first].texture);
					covered = cutout_coverage(sprites[first].mode, sprites[first].texture);
					draw_triangles(pipeline_for(true, true, covered), int(first * 6), int((last - first) * 6));
					first = last;
				}
				if(covered)
					m_device.bind_pipeline(pipeline_for(true));
				set_fog(fog_was);
			}
		};
		draw_sprites(false);
		submission::stage(submission::pass::particles);
		// Particles keep their far-to-near order. A per-vertex tint lets adjacent
		// quads of the same texture/blend share a draw even when they fade differently.
		if(!m_particles.empty() && !m_effect_materials.empty())
		{
			glm::vec3 right(view[0][0], view[1][0], view[2][0]);
			glm::vec3 up(view[0][1], view[1][1], view[2][1]);
			std::vector<const particle*> farthest_first;
			for(const particle& p : m_particles)
				if(m_effect_materials.contains(p.material))
					farthest_first.push_back(&p);
			std::ranges::sort(farthest_first, [&](const particle* a, const particle* b) {
				return glm::dot(a->center - eye, a->center - eye) > glm::dot(b->center - eye, b->center - eye);
			});
			glm::vec3 lit = glm::normalize(glm::vec3(0.3f, 0.2f, 0.9f));
			std::vector<vertex> quads;
			quads.reserve(farthest_first.size() * 6);
			struct particle_draw { texture_handle texture; blend mode; glm::vec4 tint; };
			std::vector<particle_draw> draws;
			auto append_particle = [&](const particle& p, const sprite_instance& m, std::initializer_list<vertex> corners) {
				const float a = std::clamp(p.alpha, 0.0f, 1.0f);
				const glm::vec4 tint = m.mode == blend::additive ? glm::vec4(a) : glm::vec4(1, 1, 1, a);
				draws.push_back({p.age >= 0 ? texture_once(m.animation, m.texture, p.age) : texture_at(m.animation, m.texture), m.mode, tint});
				for(vertex v : corners) { v.color = tint; quads.push_back(v); }
			};
			for(const particle* p : farthest_first)
			{
				const sprite_instance& m = m_effect_materials.at(p->material);
				if(p->segment)
				{
					// 0x460A10 case 0x60000000: a beam. Both ends count, the height difference is
					// dropped (the line stays level), and it is drawn as a rectangle centred on the
					// two points' midpoint: 0.8 wide (0x429CF0 is given 0.4) and as long as the gap,
					// its long axis along the beam and its width square to it. u runs across the
					// beam, v along it, so the 32x64 faisceaumm texture reads as a soft streak.
					glm::vec3 d = p->end - p->center;
					d.z = 0;
					const float length = glm::length(d);
					if(length < 1e-4f)
						continue;
					glm::vec3 mid = (p->center + p->end) * 0.5f;
					mid.z = p->end.z; // 0x460A10 flattens the delta before finding the midpoint.
					const glm::vec3 along = d / length * (length * 0.5f);
					const glm::vec3 across = glm::vec3(-d.y, d.x, 0) / length * 0.4f;
					glm::vec4 bounds{ 0, 0, 1, 1 };
					const vertex a{ mid - along - across, { 0, 0 }, lit, bounds }, b{ mid - along + across, { 1, 0 }, lit, bounds };
					const vertex c{ mid + along - across, { 0, 1 }, lit, bounds }, e{ mid + along + across, { 1, 1 }, lit, bounds };
					append_particle(*p, m, { a, b, c, c, b, e });
					continue;
				}
				if(p->oriented)
				{
					// 0x460A10 draw modes 0x3/0x4/0x5: a plain quad on the two half axes the game
					// gave the particle (main.cc works them out from the speed or from its +0x0C end).
					glm::vec4 bounds{ 0, 0, 1, 1 };
					if(p->rim)
					{
						// Ours (card 53): a wake line, a thin band of the ring's edge with u running
						// along it, drawn as six pieces that follow one slow sine wave across the line,
						// so it isn't ruler-straight. The wave's phase comes from where the line lies
						// and drifts with its age.
						constexpr int pieces = 6;
						const float width = glm::length(p->axis_x);
						const glm::vec3 side = width > 0 ? p->axis_x / width : glm::vec3(0);
						const float amplitude = 0.6f * width;
						const float seed = p->center.x * 1.7f + p->center.y * 2.3f;
						auto line_point = [&](float s, float across) {
							const float wave = amplitude * std::sin(3.14159265f * s + seed + p->age * 1.5f);
							return p->center + p->axis_y * s + side * wave + p->axis_x * across;
						};
						for(int k = 0; k < pieces; k++)
						{
							const float s0 = -1 + 2 * float(k) / pieces, s1 = -1 + 2 * float(k + 1) / pieces;
							const vertex bl{ line_point(s0, -1), { 0.5f + 0.2f * s0, 0.0f }, lit, bounds },
								br{ line_point(s0, 1), { 0.5f + 0.2f * s0, 0.12f }, lit, bounds };
							const vertex tl{ line_point(s1, -1), { 0.5f + 0.2f * s1, 0.0f }, lit, bounds },
								tr{ line_point(s1, 1), { 0.5f + 0.2f * s1, 0.12f }, lit, bounds };
							append_particle(*p, m, { bl, tl, br, br, tl, tr });
						}
						continue;
					}
					// Corner texture coordinates, by (across, along) sign: the whole texture (rims drew
					// above).
					auto uv = [&](float across, float along) {
						return glm::vec2(across < 0 ? 0.0f : 1.0f, along < 0 ? 1.0f : 0.0f);
					};
					const vertex bl{ p->center - p->axis_x - p->axis_y, uv(-1, -1), lit, bounds },
						br{ p->center + p->axis_x - p->axis_y, uv(1, -1), lit, bounds };
					const vertex tl{ p->center - p->axis_x + p->axis_y, uv(-1, 1), lit, bounds },
						tr{ p->center + p->axis_x + p->axis_y, uv(1, 1), lit, bounds };
					append_particle(*p, m, { bl, tl, br, br, tl, tr });
					continue;
				}
				const float half_height = p->half_height < 0 ? p->half_size : p->half_height;
				glm::vec3 x = (p->flat ? glm::vec3(1, 0, 0) : right) * p->half_size;
				glm::vec3 y = (p->flat ? glm::vec3(0, 1, 0) : up) * half_height;
				const float u = m.uv_extent.x, v = m.uv_extent.y;
				// A mirrored texture ("_mxy") holds a quarter of the image, so the quad spans two
				// copies and has no single copy to clamp to. Bounding it to 0..1 clipped the second
				// copy to one edge texel, which showed as a flat-edged square around every sparkle
				// of the Hall's selection burst (its material is lums_corps_ad_mxy). Sprites already
				// pick their bounds this way.
				glm::vec4 bounds{ -1e6f, -1e6f, 1e6f, 1e6f };
				if(u <= 1)
					bounds.x = 0, bounds.z = 1;
				if(v <= 1)
					bounds.y = 0, bounds.w = 1;
				vertex bl{ p->center - x - y, { 0, v }, lit, bounds }, br{ p->center + x - y, { u, v }, lit, bounds };
				vertex tl{ p->center - x + y, { 0, 0 }, lit, bounds }, tr{ p->center + x + y, { u, 0 }, lit, bounds };
				append_particle(*p, m, { bl, tl, br, br, tl, tr });
			}
			m_device.bind_vertex_layout(m_sprite_vao);
			m_device.bind_vertex_buffer(m_sprite_vbo);
			m_device.set_vertex_data(std::as_bytes(std::span(quads)), buffer_usage::stream_draw);

			m_device.set_level_lighting(submission::baseline() ? level_lighting::material_tint : level_lighting::vertex_colour);
			m_device.set_level_light_alpha(1.0f);
			for(std::size_t i = 0; i < draws.size();)
			{
				const auto& d = draws[i];
				if(d.mode != current) set_blend(current = d.mode);
				std::size_t end = i + 1;
				if(submission::baseline())
					m_device.set_level_material_diffuse(d.tint);
				else
					while(end < draws.size() && draws[end].texture == d.texture && draws[end].mode == d.mode) ++end;
				m_device.bind_texture(d.texture);
				draw_triangles(pipeline_for(true), int(i * 6), int((end - i) * 6));
				i = end;
			}
		}

		if(std::ranges::any_of(parts, [](const part& p) { return p.screen; }))
		{
			// 0x419A30 / 0x45CC80: a separate view. Keyed faces write depth before deferred glows.
			m_device.resolve_scene();
			clear_depth();
			light_beams(false);
			if(m_bar_top > 0 || m_bar_bottom < 1)
			{
				// Black bands facing the camera, some way off so large coordinates don't shake them.
				constexpr float distance = 50.0f;
				const glm::vec3 right = glm::vec3(view[0][0], view[1][0], view[2][0]) * (1.01f * distance / std::abs(projection[0][0]));
				const glm::vec3 up = glm::vec3(view[0][1], view[1][1], view[2][1]) * (distance / std::abs(projection[1][1]));
				const glm::vec3 middle = eye + forward * distance;
				std::vector<vertex> bands;
				auto band = [&](float from, float to) { // parts of the height, from the top
					if(to <= from) return;
					const glm::vec3 high = middle + up * (1 - 2 * from), low = middle + up * (1 - 2 * to);
					for(const glm::vec3& corner : { low - right, low + right, high + right, low - right, high + right, high - right })
						bands.push_back(vertex{ corner, { 0, 0 }, -forward, { -1e6f, -1e6f, 1e6f, 1e6f }, { 0, 0, 0, 1 } });
				};
				if(m_bar_top > 0) band(-0.01f, m_bar_top);
				if(m_bar_bottom < 1) band(m_bar_bottom, 1.01f);
				m_device.bind_vertex_layout(m_sprite_vao);
				m_device.bind_vertex_buffer(m_sprite_vbo);
				m_device.set_vertex_data(std::as_bytes(std::span(bands)), buffer_usage::stream_draw);
				set_model(identity);
				m_device.set_level_lighting(level_lighting::vertex_colour);
				m_device.set_level_light_alpha(1.0f);
				set_fog({0, 0, 0, 0});
				fogged = no_sector;
				set_blend(current = blend::none);
				m_device.bind_texture(m_white);
				draw_triangles(pipeline_for(true), 0, int(bands.size()));
				clear_depth();
				m_bars_drawn = true;
			}
			m_device.bind_vertex_layout(m_vao);
			draw_order(1);
			draw_order(2);
			draw_sprites(true);
		}

		// The collision overlay, last and slightly pulled forward so it shows on the surfaces it
		// shares with the visible meshes.
		if(m_show_collision && !m_collision.empty())
		{
			glm::vec3 sun = glm::normalize(glm::vec3(0.3f, 0.2f, 0.9f));
			std::vector<vertex> faces;
			faces.reserve(m_collision.size() * 3);
			for(const collision_face& f : m_collision)
			{
				float shade = 0.55f + 0.45f * std::abs(glm::dot(f.normal, sun));
				glm::vec4 colour(glm::vec3(f.colour) * shade, f.colour.a);
				for(const glm::vec3& corner : f.corners)
					faces.push_back(vertex{ corner, { 0, 0 }, f.normal, { -1e6f, -1e6f, 1e6f, 1e6f }, colour });
			}
			m_device.bind_vertex_layout(m_sprite_vao);
			m_device.bind_vertex_buffer(m_sprite_vbo);
			m_device.set_vertex_data(std::as_bytes(std::span(faces)), buffer_usage::stream_draw);
			set_model(glm::mat4(1));
			m_device.set_level_lighting(level_lighting::vertex_colour);
			m_device.set_level_light_alpha(1.0f);
			set_fog({0, 0, 0, 0});
			set_blend(current = blend::alpha);
			m_device.bind_texture(m_white);
			draw_triangles(m_collision_pipeline, 0, int(faces.size()));
		}

		set_blend(blend::none);
		m_device.bind_vertex_layout({});
	}
}
