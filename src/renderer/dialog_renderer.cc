// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#include <renderer/dialog_renderer.h>
#include <renderer/render_device.h>
#include <renderer/submission_state.h>
#include <openrayman/gf_texture.h>
#include <openrayman/game/screen_text.h>

#include <algorithm>
#include <filesystem>
#include <format>
#include <array>
#include <cmath>
#include <cstddef>

namespace openrayman
{
	dialog_renderer::dialog_renderer(const memory_image& memory, std::span<const std::unique_ptr<cnt_archive>> archives, render_device& device)
		: m_memory(memory), m_archives(archives), m_device(device)
	{
		m_device.prepare_shader(shader_id::dialog);
		static constexpr vertex_attribute attributes[] = {
			{0, 2, offsetof(SDL_Vertex, position)},
			{1, 4, offsetof(SDL_Vertex, color)},
			{2, 2, offsetof(SDL_Vertex, tex_coord)},
		};
		m_vbo = m_device.create_vertex_buffer();
		m_vao = m_device.create_vertex_layout(m_vbo, sizeof(SDL_Vertex), attributes);
		m_alpha = m_device.create_pipeline({shader_id::dialog, m_vao, primitive::triangles,
			{.blend = pipeline_blend::alpha}});
		m_additive = m_device.create_pipeline({shader_id::dialog, m_vao, primitive::triangles,
			{.blend = pipeline_blend::additive}});
		const std::uint8_t white[] = {255,255,255,255};
		m_white = m_device.create_texture({1, 1, white});
	}

	dialog_renderer::~dialog_renderer()
	{
		for(auto [path, texture] : m_textures) if(texture) m_device.destroy_texture(texture);
		for(auto [key, texture] : m_joined) if(texture) m_device.destroy_texture(texture);
		for(const auto& [key, entry] : m_device_glyphs) if(entry && entry->texture) m_device.destroy_texture(entry->texture);
		m_device.destroy_texture(m_white);
		m_device.destroy_vertex_buffer(m_vbo);
		m_device.destroy_vertex_layout(m_vao);
	}

	void dialog_renderer::append(texture_handle texture, bool additive, std::span<const SDL_Vertex> vertices)
	{
		if(m_batches.empty() || m_batches.back().texture != texture || m_batches.back().additive != additive)
			m_batches.push_back({texture, additive, {}});
		auto& out = m_batches.back().vertices;
		out.insert(out.end(), vertices.begin(), vertices.end());
	}

	std::optional<memory_location> dialog_renderer::location(std::uint32_t address) const
	{
		for(const auto* block : m_memory.blocks())
			if(address >= block->base && std::uint64_t(address) < std::uint64_t(block->base) + block->data.size())
				return memory_location{block, address - block->base};
		return std::nullopt;
	}

	dialog_renderer::font& dialog_renderer::font_for(std::uint32_t actor)
	{
		auto [it, inserted] = m_fonts.try_emplace(actor);
		if(inserted)
			try
			{
				// 0x409500 takes the template's initial list (+0x10), not the current list.
				if(auto at = location(actor))
					if(auto data = m_memory.follow(*at))
						if(auto list = m_memory.follow(*data + 0x10))
							it->second.objects = read_object_list(m_memory, *list);
			}
			catch(const std::exception& e) { SDL_Log("Dialog template 0x%08X: %s", actor, e.what()); }
		return it->second;
	}

	std::optional<gf_texture> dialog_renderer::decode(const texture_info& info)
	{
		std::string path = info.cnt_path();
		for(const auto& archive : m_archives)
			if(const auto* entry = archive->find(path))
			{
				try
				{
					auto image = decode_gf(archive->read(*entry));
					apply_color_key(info, image.rgba);
					// As in the level renderer: 16-bit colour turns values below 8 to black, and the HUD
					// Lum's halo (gra02j_my_ad) has a stray row of 1..9 that otherwise shows as a line (card 124).
					if(info.flags & texture_flag::additive)
						for(std::size_t i = 0; i < image.rgba.size(); i += 4)
							for(std::size_t c = 0; c < 3; c++)
								if(image.rgba[i + c] < 8)
									image.rgba[i + c] = 0;
					return image;
				}
				catch(const std::exception& e) { SDL_Log("Dialog texture %s: %s", path.c_str(), e.what()); }
				break;
			}
		return std::nullopt;
	}

	texture_handle dialog_renderer::texture_for(const texture_info& info)
	{
		// Keyed by what decode() bakes in too: the same .gf with another colour key or additive flag
		// is another texture.
		const auto key = std::format("{}|{:x}|{:x}", info.cnt_path(), info.flags & (texture_flag::color_key | texture_flag::additive), info.color_key);
		auto [it, inserted] = m_textures.try_emplace(key);
		if(!inserted) return it->second;
		if(auto image = decode(info))
			it->second = m_device.create_texture({image->width, image->height, image->rgba},
				{.mag = texture_mag_filter::linear});
		return it->second;
	}

	namespace
	{
		// Catmull-Rom weights for a sample at fraction t between taps 1 and 2 of four.
		std::array<float, 4> catmull_rom(float t)
		{
			float t2 = t * t, t3 = t2 * t;
			return {(-t3 + 2 * t2 - t) * 0.5f, (3 * t3 - 5 * t2 + 2) * 0.5f, (-3 * t3 + 4 * t2 + t) * 0.5f, (t3 - t2) * 0.5f};
		}

		// Enlarge premultiplied RGBA floats `scale` times along one axis with Catmull-Rom; taps
		// past the edge repeat the edge texel.
		std::vector<float> enlarge(const std::vector<float>& in, int w, int h, int scale, bool along_x)
		{
			int ow = along_x ? w * scale : w, oh = along_x ? h : h * scale;
			int n = along_x ? w : h, across_count = along_x ? h : w;
			std::vector<float> out(std::size_t(ow) * std::size_t(oh) * 4);
			for(int o = 0; o < n * scale; o++)
			{
				float at = (float(o) + 0.5f) / float(scale) - 0.5f;
				int i = int(std::floor(at));
				auto weight = catmull_rom(at - float(i));
				for(int across = 0; across < across_count; across++)
					for(int c = 0; c < 4; c++)
					{
						float sum = 0;
						for(int k = 0; k < 4; k++)
						{
							int j = std::clamp(i - 1 + k, 0, n - 1);
							int x = along_x ? j : across, y = along_x ? across : j;
							sum += weight[std::size_t(k)] * in[(std::size_t(y) * std::size_t(w) + std::size_t(x)) * 4 + std::size_t(c)];
						}
						int x = along_x ? o : across, y = along_x ? across : o;
						out[(std::size_t(y) * std::size_t(ow) + std::size_t(x)) * 4 + std::size_t(c)] = sum;
					}
			}
			return out;
		}
	}

	texture_handle dialog_renderer::joined_tiles(std::span<const game::particles::screen_image> tiles)
	{
		// 0x4658B0 draws each tile as its own quad, so the filtering stops at every tile edge and
		// the joins show; and the whole picture is only 6 x 32 by 3 x 32 texels. Ours puts the
		// tiles together into one picture and enlarges it with a smooth cut-out edge, like the
		// screen objects' edges (docs/IMPROVEMENTS.md). Built once per set of tiles.
		std::string key;
		for(const auto& tile : tiles) key += std::format("{}:{:x},", tile.slot, tile.material);
		auto [it, inserted] = m_joined.try_emplace(key);
		if(!inserted) return it->second;
		std::vector<std::pair<int, gf_texture>> images;
		for(const auto& tile : tiles)
		{
			auto material = location(tile.material);
			auto visual = material ? m_memory.follow(*material) : std::nullopt;
			if(!visual) return {};
			auto info = read_visual_material(m_memory, *visual);
			auto image = info.texture ? decode(*info.texture) : std::nullopt;
			if(!image) return {};
			// Every tile must be the same size to join them.
			if(!images.empty() && (image->width != images.front().second.width || image->height != images.front().second.height))
				return {};
			images.emplace_back(tile.slot - 100, std::move(*image));
		}
		if(images.empty()) return {};
		int tw = int(images.front().second.width), th = int(images.front().second.height);
		int w = tw * 6, h = th * 3;
		// Premultiplied, so the transparent texels' black doesn't bleed into the edge.
		std::vector<float> joined(std::size_t(w) * std::size_t(h) * 4, 0.0f);
		for(const auto& [index, image] : images)
		{
			int left = index / 3 * tw, top = index % 3 * th;
			for(int y = 0; y < th; y++)
				for(int x = 0; x < tw; x++)
				{
					const std::uint8_t* p = &image.rgba[(std::size_t(y) * std::size_t(tw) + std::size_t(x)) * 4];
					float a = p[3] / 255.0f;
					float* q = &joined[(std::size_t(top + y) * std::size_t(w) + std::size_t(left + x)) * 4];
					for(int c = 0; c < 3; c++) q[c] = p[c] / 255.0f * a;
					q[3] = a;
				}
		}
		constexpr int scale = 8;
		auto big = enlarge(enlarge(joined, w, h, scale, true), w * scale, h, scale, false);
		std::vector<std::uint8_t> rgba(big.size());
		// The edge: a smoothstep about one and a half enlarged texels wide around half alpha.
		constexpr float edge = 1.5f / scale;
		for(std::size_t i = 0; i < big.size(); i += 4)
		{
			float a = std::clamp(big[i + 3], 0.0f, 1.0f);
			float t = std::clamp((a - 0.5f + edge) / (2 * edge), 0.0f, 1.0f);
			float shown = t * t * (3 - 2 * t);
			for(std::size_t c = 0; c < 3; c++)
				rgba[i + c] = std::uint8_t(std::clamp(a > 0.001f ? big[i + c] / a : 0.0f, 0.0f, 1.0f) * 255.0f + 0.5f);
			rgba[i + 3] = std::uint8_t(shown * 255.0f + 0.5f);
		}
		it->second = m_device.create_texture({std::uint32_t(w * scale), std::uint32_t(h * scale), rgba},
			{.min = texture_min_filter::trilinear, .mag = texture_mag_filter::linear});
		return it->second;
	}

	const dialog_renderer::glyph* dialog_renderer::glyph_for(font& f, int index)
	{
		if(index < 0 || std::size_t(index) >= f.objects.size()) return nullptr;
		auto [it, inserted] = f.glyphs.try_emplace(index);
		if(inserted)
			try
			{
				const auto& physical = f.objects[std::size_t(index)].physical_object;
				if(physical)
					if(auto at = physical_object_geometry(m_memory, *physical))
					{
						auto object = read_geometric_object(m_memory, *at);
						if(!object.elements.empty() && object.elements[0].material && object.elements[0].material->texture)
							if(auto texture = texture_for(*object.elements[0].material->texture))
							{
								std::vector<SDL_FColor> colours(object.vertices.size(), {1, 1, 1, 1});
								// The visual set's colour blocks carry four u16 RGBA channels per
								// vertex. /O selects objects with different painted gradients.
								if(auto visual = m_memory.follow(*physical))
									if(auto blocks = m_memory.follow(*visual + 0x10))
										if(auto first = m_memory.follow(*blocks))
											if(auto vertex_block = m_memory.follow(*first + 4))
												if(auto data = m_memory.follow(*vertex_block + 4))
													if(m_memory.read_u32(*vertex_block) == colours.size())
														for(std::size_t i = 0; i < colours.size(); ++i)
														{
															auto rg = m_memory.read_u32(*data + std::uint32_t(i * 8));
															auto ba = m_memory.read_u32(*data + std::uint32_t(i * 8 + 4));
															// 0x431400 converts the signed channels by 1/256; the material
															// conversion at 0x42D520 doubles and clamps RGB before interpolation.
															// The font's diffuse is 1, ambient 0, and its alpha is opaque.
															auto channel = [](std::uint32_t n) { return std::clamp(float(std::int16_t(n)) / 128.0f, 0.0f, 1.0f); };
															colours[i] = {channel(rg & 0xffff), channel(rg >> 16), channel(ba & 0xffff), 1.0f};
														}
								it->second = glyph{std::move(object), texture, std::move(colours)};
							}
					}
			}
			catch(const std::exception& e) { SDL_Log("Dialog glyph %d: %s", index, e.what()); }
		return it->second ? &*it->second : nullptr;
	}

	const dialog_renderer::device_glyph* dialog_renderer::device_glyph_for(game::glyph_device device, game::glyph_icon icon)
	{
		const game::glyph_device resolved = game::is_keyboard_icon(icon)
			? game::glyph_device::keyboard
			: (device == game::glyph_device::keyboard ? game::glyph_device::xbox : device);
		auto [it, inserted] = m_device_glyphs.try_emplace({resolved, icon});
		if(!inserted) return it->second ? &*it->second : nullptr;

		auto asset = game::glyph_asset_for(resolved, icon);
		if(!asset) return nullptr;

		std::filesystem::path full;
		if(const char* base = SDL_GetBasePath())
		{
			auto candidate = std::filesystem::path(base) / "data" / "glyphs" / asset->path;
			if(std::filesystem::exists(candidate)) full = std::move(candidate);
		}
		if(full.empty())
		{
			auto candidate = std::filesystem::path("data") / "glyphs" / asset->path;
			if(std::filesystem::exists(candidate)) full = std::move(candidate);
		}
		if(full.empty())
		{
			SDL_Log("Device glyph not found: data/glyphs/%.*s", int(asset->path.size()), asset->path.data());
			return nullptr;
		}

		SDL_Surface* raw = SDL_LoadPNG(full.string().c_str());
		if(!raw)
		{
			SDL_Log("Device glyph load failed (%s): %s", full.string().c_str(), SDL_GetError());
			return nullptr;
		}
		SDL_Surface* surf = SDL_ConvertSurface(raw, SDL_PIXELFORMAT_RGBA32);
		SDL_DestroySurface(raw);
		if(!surf)
		{
			SDL_Log("Device glyph convert failed (%s): %s", full.string().c_str(), SDL_GetError());
			return nullptr;
		}

		const int w = surf->w, h = surf->h;
		const auto* pixels = static_cast<const std::uint8_t*>(surf->pixels);
		const int pitch = surf->pitch;
		auto alpha_at = [&](int x, int y) -> std::uint8_t {
			if(x < 0 || y < 0 || x >= w || y >= h) return 0;
			return pixels[y * pitch + x * 4 + 3];
		};

		int min_x = w, max_x = -1, min_y = h, max_y = -1;
		for(int y = 0; y < h; ++y)
			for(int x = 0; x < w; ++x)
				if(alpha_at(x, y) > 8)
				{
					min_x = std::min(min_x, x); max_x = std::max(max_x, x);
					min_y = std::min(min_y, y); max_y = std::max(max_y, y);
				}
		if(max_x < min_x || max_y < min_y)
		{
			SDL_DestroySurface(surf);
			return nullptr;
		}

		// Red-button treatment matching the game's /o200: prompt style: bright button body becomes
		// pure white so draw-time vertex colours apply the white-to-(250,70,70) gradient, while
		// the inner label and a circular 4 px outer rim stay dark for crisp legibility.
		constexpr int rim = 4;
		constexpr int ref_top = 12, ref_bottom = 116; // 104 px reference height for 96 px Kenney icons + 4 px rim
		const bool tight_vertical = game::is_keyboard_icon(icon);
		const int cx0 = std::max(0, min_x - rim);
		const int cx1 = std::min(w, max_x + 1 + rim);
		const int cy0 = tight_vertical ? std::max(0, min_y - rim) : std::min(ref_top, std::max(0, min_y - rim));
		const int cy1 = tight_vertical ? std::min(h, max_y + 1 + rim) : std::max(ref_bottom, std::min(h, max_y + 1 + rim));
		const int cw = cx1 - cx0, ch = cy1 - cy0;
		std::vector<std::uint8_t> rgba(std::size_t(cw) * std::size_t(ch) * 4, 0);

		for(int oy = 0; oy < ch; ++oy)
		{
			const int sy = cy0 + oy;
			for(int ox = 0; ox < cw; ++ox)
			{
				const int sx = cx0 + ox;
				const std::uint8_t* p = pixels + sy * pitch + sx * 4;
				const float fg_a = float(p[3]) / 255.0f;
				const float lum = (0.299f * float(p[0]) + 0.587f * float(p[1]) + 0.114f * float(p[2])) / 255.0f;
				float t = std::clamp((lum - 0.38f) / 0.24f, 0.0f, 1.0f);
				t = t * t * (3.0f - 2.0f * t);
				const float fg_v = 42.0f + (255.0f - 42.0f) * t;

				std::uint8_t max_a = p[3];
				if(max_a < 255)
				{
					for(int dy = -rim; dy <= rim; ++dy)
						for(int dx = -rim; dx <= rim; ++dx)
							if(dx * dx + dy * dy <= rim * rim)
								max_a = std::max(max_a, alpha_at(sx + dx, sy + dy));
				}
				const float rim_a = float(max_a) / 255.0f;
				const float out_a = fg_a + rim_a * (1.0f - fg_a);
				std::uint8_t* dst = &rgba[(std::size_t(oy) * std::size_t(cw) + std::size_t(ox)) * 4];
				if(out_a > 0.001f)
				{
					const float out_v = (fg_v * fg_a + 24.0f * rim_a * (1.0f - fg_a)) / out_a;
					const auto c = static_cast<std::uint8_t>(std::clamp(out_v + 0.5f, 0.0f, 255.0f));
					dst[0] = dst[1] = dst[2] = c;
					dst[3] = static_cast<std::uint8_t>(std::clamp(out_a * 255.0f + 0.5f, 0.0f, 255.0f));
				}
			}
		}
		SDL_DestroySurface(surf);

		const texture_handle tex = m_device.create_texture({std::uint32_t(cw), std::uint32_t(ch), rgba},
			{.min = texture_min_filter::trilinear, .mag = texture_mag_filter::linear});
		if(!tex) return nullptr;
		const float top_rel = tight_vertical ? 0.0f : float(cy0 - ref_top) / float(ref_bottom - ref_top);
		const float bottom_rel = tight_vertical ? 1.0f : float(cy1 - ref_top) / float(ref_bottom - ref_top);
		it->second = device_glyph{tex, top_rel, bottom_rel};
		return &*it->second;
	}

	void dialog_renderer::preload_device_glyphs()
	{
		// glyph_device has no count sentinel, so the devices are listed here. Icons that belong to
		// the keyboard (and the keyboard asked for a pad icon) are folded onto another device by
		// device_glyph_for, so repeats simply hit the cache. Missing files are cached as empty.
		static constexpr game::glyph_device devices[] = {
			game::glyph_device::keyboard,
			game::glyph_device::xbox,
			game::glyph_device::playstation,
			game::glyph_device::nintendo_switch,
			game::glyph_device::steam_deck,
		};
		const std::uint64_t start = SDL_GetTicksNS();
		int loaded = 0;
		for(const auto device : devices)
			for(int i = 0; i < int(game::glyph_icon::count); ++i)
				if(device_glyph_for(device, static_cast<game::glyph_icon>(i)))
					++loaded;
		// One texture per distinct (device, icon) pair actually found on disk.
		const int textures = int(std::ranges::count_if(m_device_glyphs, [](const auto& entry)
			{ return entry.second && entry.second->texture; }));
		SDL_Log("Device glyphs preloaded: %d of %d device/icon slots, %d textures, %llu ms",
			loaded, int(std::size(devices)) * int(game::glyph_icon::count), textures,
			static_cast<unsigned long long>((SDL_GetTicksNS() - start) / 1000000ull));
	}

	void dialog_renderer::draw(std::span<const game::dialog_text> dialogs,
		std::span<const game::particles::screen_rectangle> boxes,
		std::span<const game::particles::screen_image> images,
		const glm::mat4& view_projection, const glm::mat4& projection, int width, int height, double time,
		const game::interpreter::view_bounds& bounds, bool show_bars, float saving_alpha)
	{
		if(width <= 0 || height <= 0) return;
		m_batches.clear();
		auto quad = [this](texture_handle texture, bool additive, float x, float y, float w, float h, SDL_FColor colour, float u0, float u1) {
			SDL_Vertex v[] = {{{x,y},colour,{u0,0}}, {{x+w,y},colour,{u1,0}}, {{x+w,y+h},colour,{u1,1}},
				{{x,y},colour,{u0,0}}, {{x+w,y+h},colour,{u1,1}}, {{x,y+h},colour,{u0,1}}};
			append(texture, additive, v);
		};
		// The exe places everything on the screen in parts of the whole viewport, so a wide
		// window stretches it all sideways. Ours has two classes, each with one transform
		// (docs/formats/text.md): the edge HUD (the gauges, and the pictures and counters of the
		// actor that draws them) keeps to the screen edge it is nearer to, at 4:3 proportions;
		// everything else (text, boxes, pictures, menus, titles) moves as one block into the
		// centred 4:3 area, so what belongs together stays together. Only what spans the whole
		// width (the cutscene bars, a full-screen cover) stays as wide as the screen. At 4:3
		// the area is 1 and nothing moves.
		const float area = std::min(1.0f, (4.0f / 3.0f) * float(height) / float(width));
		auto block = [area](float x) { return 320.0f + (x - 320.0f) * area; };
		auto to_edge = [area](float x, float middle) { float edge = middle > 320.0f ? 640.0f : 0.0f; return edge + (x - edge) * area; };
		auto full_width = [](const auto& piece) { return piece.first[0] <= 0.5f && piece.second[0] >= 99.5f; };
		if(show_bars)
		{
			float top = std::clamp(bounds.top, 0, 1000) * 0.48f;
			float bottom = std::clamp(bounds.bottom, 0, 1000) * 0.48f;
			quad(m_white, false, 0, 0, 640, top, {0,0,0,1}, 0, 1);
			quad(m_white, false, 0, bottom, 640, 480 - bottom, {0,0,0,1}, 0, 1);
		}
		for(const auto& box : boxes)
		{
			SDL_FRect r{box.first[0] * 6.4f, box.first[1] * 4.8f,
				(box.second[0] - box.first[0]) * 6.4f, (box.second[1] - box.first[1]) * 4.8f};
			if(!full_width(box)) { r.x = block(r.x); r.w *= area; }
			quad(m_white, false, r.x, r.y, r.w, r.h, {0,0,0,std::clamp(box.alpha / 255.0f, 0.0f, 1.0f)}, 0, 1);
		}
		// The tiled title picture (slots 100..117) is drawn as one joined picture when it can be.
		std::vector<game::particles::screen_image> tiles;
		for(const auto& image : images)
			if(image.slot >= 100 && image.slot < 118) tiles.push_back(image);
		auto draw_title = [&]() {
			if(tiles.empty())
				return false;
			const texture_handle texture = joined_tiles(tiles);
			if(!texture)
				return false;
			float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
			for(const auto& tile : tiles)
			{
				int column = (tile.slot - 100) / 3, row = (tile.slot - 100) % 3;
				float tw = tile.second[0] - tile.first[0], th = tile.second[1] - tile.first[1];
				x0 = std::min(x0, tile.first[0] - column * tw); y0 = std::min(y0, tile.first[1] - row * th);
				x1 = std::max(x1, tile.first[0] + (6 - column) * tw); y1 = std::max(y1, tile.first[1] + (3 - row) * th);
			}
			SDL_FRect r{x0 * 6.4f, y0 * 4.8f, (x1 - x0) * 6.4f, (y1 - y0) * 4.8f};
			r.x = block(r.x);
			r.w *= area;
			// Ours: 0.6 of the game's size about the same centre, so the 192x96
			// picture looks less blurry (user request, 2026-11-06).
			constexpr float smaller = 0.6f;
			r.x += r.w * (1 - smaller) * 0.5f; r.y += r.h * (1 - smaller) * 0.5f;
			r.w *= smaller; r.h *= smaller;
			quad(texture, false, r.x, r.y, r.w, r.h, {1, 1, 1, std::clamp(tiles.front().second[2] / 255.0f, 0.0f, 1.0f)}, 0, 1);
			return true;
		};
		bool title_attempted = false, title_joined = false;
		for(const auto& image : images)
		{
			if(image.slot >= 100 && image.slot < 118)
			{
				if(!title_attempted)
				{
					title_joined = draw_title();
					title_attempted = true;
				}
				if(title_joined)
					continue;
			}
			try
			{
				if(auto material = location(image.material))
					if(auto visual = m_memory.follow(*material))
					{
						auto info = read_visual_material(m_memory, *visual);
						if(info.texture)
						{
							const texture_info* frame = &*info.texture;
							float duration = 0;
							for(const auto& f : info.frames) duration += std::max(0.0f, f.duration);
							if(duration > 0)
							{
								float at = float(std::fmod(time, duration));
								for(const auto& f : info.frames)
								{
									frame = &f.texture;
									if(at < f.duration) break;
									at -= std::max(0.0f, f.duration);
								}
							}
							if(auto texture = texture_for(*frame))
							{
								SDL_FRect r{image.first[0] * 6.4f, image.first[1] * 4.8f,
									(image.second[0] - image.first[0]) * 6.4f, (image.second[1] - image.first[1]) * 4.8f};
								// The edge HUD about its screen edge, so pieces that touch (the gauge's fill
								// and rest) still do; the rest with the centred block.
								if(image.edge)
								{
									// Pieces of one gauge decide their edge together: the middle of every edge piece of
									// the same owner on the same row. Decided per piece, a bar near the screen's middle (the
									// oxygen bar) had its fill pulled to one edge and its rest to the other (card 130).
									// Only pieces that touch, chained: the fill and the rest of one bar. An icon on the
									// same row as other pictures (the Hall's level counts, the menu's cage) keeps its own
									// middle, or the row's middle pulled it to the far edge, away from its counter.
									float left = image.first[0], right = image.second[0];
									for(bool grown = true; grown;)
									{
										grown = false;
										for(const auto& other : images)
											if(other.edge && other.owner == image.owner && other.second[2] > 0 && other.first[1] < image.second[1] && image.first[1] < other.second[1]
												&& other.first[0] <= right + 0.5f && left <= other.second[0] + 0.5f
												&& (other.first[0] < left || other.second[0] > right))
											{
												left = std::min(left, other.first[0]);
												right = std::max(right, other.second[0]);
												grown = true;
											}
									}
									r.x = to_edge(r.x, (left + right) * 0.5f * 6.4f);
									r.w *= area;
								}
								else if(!full_width(image)) { r.x = block(r.x); r.w *= area; }
								SDL_FColor colour{1,1,1,std::clamp(image.second[2] / 255.0f, 0.0f, 1.0f)};
								bool additive = (frame->flags & texture_flag::additive) != 0;
								if(frame->tiling & texture_tiling::mirror_u)
								{
									quad(texture, additive, r.x, r.y, r.w * 0.5f, r.h, colour, 0, 1);
									quad(texture, additive, r.x + r.w * 0.5f, r.y, r.w * 0.5f, r.h, colour, 1, 0);
								}
								else quad(texture, additive, r.x, r.y, r.w, r.h, colour, 0, 1);
							}
						}
					}
			}
			catch(const std::exception& e) { SDL_Log("Screen image: %s", e.what()); }
		}
		for(const auto& dialog : dialogs)
		{
			if(dialog.tint)
			{
				// 0x465DD0 / 0x4660B0: screen slots draw texture quads in
				// thousandths of the viewport, independent of camera depth.
				auto layout = game::layout_dialog(dialog);
				auto& font = font_for(dialog.template_actor);
				float left = layout.centred ? (1000.0f - layout.width) * 0.5f : dialog.x;
				int glyph_height = game::screen_slot_metrics(dialog.z).height;
				if(glyph_height <= 0) glyph_height = dialog.line_height > 0 ? int(dialog.line_height) : 38;
				for(const auto& item : layout.glyphs)
				{
					if(!item.revealed) continue;
					if(item.icon)
					{
						const auto* dg = device_glyph_for(dialog.device, *item.icon);
						if(!dg) continue;
						float alpha = (*dialog.tint)[3] * dialog.alpha;
						if(item.flashing) alpha = float(int(alpha * 255.0f) >> 1) / 255.0f;
						const float quad_w = game::slot_glyph_quad_width(dialog.device, *item.icon, float(glyph_height)) * item.scale;
						const float pad_x = (item.advance - quad_w) * 0.5f;
						float x0 = (left + item.x + pad_x) * 0.64f;
						x0 = dialog.edge && !layout.centred ? to_edge(x0, (left + layout.width * 0.5f) * 0.64f) : block(x0);
						const float x1 = x0 + quad_w * 0.64f * area;
						const float pulse = dialog.flash_character ? (item.flashing ? dialog.flash_pulse : 0) : dialog.pulse;
						const float scaled_h = float(glyph_height) * item.scale;
						const float y_off = (float(glyph_height) - scaled_h) * 0.5f;
						const float base_y0 = dialog.y + item.y + y_off - pulse;
						const float base_h = scaled_h + 2.0f * pulse;
						const float y0 = (base_y0 + dg->top_rel * base_h) * 0.48f;
						const float y1 = (base_y0 + dg->bottom_rel * base_h) * 0.48f;
						const SDL_FColor top{1, 1, 1, alpha};
						const SDL_FColor bottom{250 / 255.0f, 70 / 255.0f, 70 / 255.0f, alpha};
						SDL_Vertex v[] = {{{x0,y0},top,{0,0}}, {{x1,y0},top,{1,0}}, {{x1,y1},bottom,{1,1}},
							{{x0,y0},top,{0,0}}, {{x1,y1},bottom,{1,1}}, {{x0,y1},bottom,{0,1}}};
						append(dg->texture, false, v);
						continue;
					}
					if(item.byte == ' ') continue;
					const auto* g = glyph_for(font, item.index);
					if(!g) continue;
					auto tint = *dialog.tint;
					if(item.flashing) tint[3] = float(int(tint[3] * 255.0f) >> 1) / 255.0f;
					if(item.screen_colour == 0 || item.screen_colour == 600) tint = {110/255.0f, 190/255.0f, 1, tint[3]};
					else if(item.screen_colour == 200) tint = {250/255.0f, 70/255.0f, 70/255.0f, tint[3]};
					else if(item.screen_colour == 400) tint = {1, 1, 120/255.0f, tint[3]};
					const float scaled_h = float(glyph_height) * item.scale;
					const float y_off = (float(glyph_height) - scaled_h) * 0.5f;
					float offset = float(game::screen_slot_punctuation_offset(item.byte, int(scaled_h + 0.5f)));
					// The HUD's counters keep to their screen edge, next to the Lum and cage icons; centred
					// slots never do (the pause menu is drawn by the HUD's own actor), nor any other slot.
					float x0 = (left + item.x) * 0.64f;
					x0 = dialog.edge && !layout.centred ? to_edge(x0, (left + layout.width * 0.5f) * 0.64f) : block(x0);
					float x1 = x0 + item.advance * 0.64f * area;
					// 0x4660B0 retains the slot's floating-point coordinates on both axes.
					float pulse = dialog.flash_character ? (item.flashing ? dialog.flash_pulse : 0) : dialog.pulse;
					float y0 = (dialog.y + item.y + y_off + offset - pulse) * 0.48f;
					float y1 = (dialog.y + item.y + y_off + offset + scaled_h + pulse) * 0.48f;
					// 0x429670 passes white at the upper corners and the slot colour
					// at the lower corners to GLI_DRV_vSendSpriteToClipWithCol.
					SDL_FColor top{1, 1, 1, tint[3] * dialog.alpha}, bottom{tint[0], tint[1], tint[2], tint[3] * dialog.alpha};
					// 0x4660B0 disables the gradient for texture-list offsets >= 800.
					if(item.index - *game::screen_slot_glyph_index(item.byte) >= 800) bottom = top;
					SDL_Vertex v[] = {{{x0,y0},top,{0,0}}, {{x1,y0},top,{1,0}}, {{x1,y1},bottom,{1,1}},
						{{x0,y0},top,{0,0}}, {{x1,y1},bottom,{1,1}}, {{x0,y1},bottom,{0,1}}};
					append(g->texture, false, v);
					if(item.byte == 0xE7 || item.byte == 0xC7) {
						const int bank = item.index - *game::screen_slot_glyph_index(item.byte);
						if(const auto* cedilla = glyph_for(font, *game::screen_slot_glyph_index(',') + bank)) {
							// Same runtime font/tint as the letter. A small comma below
							// C supplies the missing cedilla without storing a new asset.
							const float w = (x1-x0)*0.65f, h = (y1-y0)*0.65f;
							quad(cedilla->texture,false,x0+(x1-x0)*0.17f,y1-h*0.30f,w,h,bottom,0,1);
						}
					}
				}
				continue;
			}
			float x, y, unit_x, unit_y;
			if(dialog.screen)
			{
				// 0x475680 uses the dedicated 0x4052C0 camera, independent of world FOV.
				auto p = game::project_dialog_screen(dialog.x, dialog.y, dialog.z);
				x = p.x; y = p.y; unit_x = p.unit_x; unit_y = p.unit_y;
			}
			else
			{
				glm::vec4 p = view_projection * glm::vec4(dialog.x, dialog.y, dialog.z, 1);
				if(p.w <= 0) continue;
				x = (p.x / p.w + 1) * 320; y = (1 - p.y / p.w) * 240;
				unit_x = unit_y = 240.0f * projection[1][1] / p.w;
			}
			auto layout = game::layout_dialog(dialog);
			// 0x419A30 draws the glyph objects in the whole viewport; ours in the centred block,
			// like the boxes and pictures they belong to.
			if(dialog.screen) { x = block(x); unit_x *= area; }
			if(layout.centred) x = (dialog.screen ? 320 : x) - layout.width * unit_x * 0.5f;
			auto& font = font_for(dialog.template_actor);
			// Tinted slots drew above and continued: these glyphs keep their own colours.
			for(const auto& item : layout.glyphs)
			{
				if(!item.revealed) continue;
				if(item.icon)
				{
					const auto* dg = device_glyph_for(dialog.device, *item.icon);
					if(!dg) continue;
					const float quad_w = game::dialog_glyph_quad_width(dialog.device, *item.icon) * item.scale;
					const float cx = x + (item.x + item.advance * 0.5f) * unit_x;
					const float half_w = 0.5f * quad_w * unit_x;
					const float h = game::dialog_glyph_local_height * item.scale * unit_y;
					const float base_y0 = y + item.y * unit_y - 0.5f * h;
					const float x0 = cx - half_w, x1 = cx + half_w;
					const float y0 = base_y0 + dg->top_rel * h;
					const float y1 = base_y0 + dg->bottom_rel * h;
					const SDL_FColor top{1, 1, 1, dialog.alpha};
					const SDL_FColor bottom{250 / 255.0f, 70 / 255.0f, 70 / 255.0f, dialog.alpha};
					SDL_Vertex v[] = {{{x0,y0},top,{0,0}}, {{x1,y0},top,{1,0}}, {{x1,y1},bottom,{1,1}},
						{{x0,y0},top,{0,0}}, {{x1,y1},bottom,{1,1}}, {{x0,y1},bottom,{0,1}}};
					append(dg->texture, false, v);
					continue;
				}
				// A null physical object is an intentional blank (including the trailing
				// colon in Murfy's source strings), not a failed glyph load.
				if(item.index >= 0 && std::size_t(item.index) < font.objects.size() &&
					!font.objects[std::size_t(item.index)].physical_object) continue;
				const auto* g = glyph_for(font, item.index);
				if(!g) continue; // missing glyph data: nothing to draw
				for(const auto& element : g->object.elements)
				{
					std::vector<SDL_Vertex> vertices;
					for(std::size_t t = 0; t < element.triangles.size(); ++t)
						for(int c = 0; c < 3; ++c)
						{
							const auto& p = g->object.vertices[element.triangles[t][c]];
							const auto& uv = element.uvs[element.uv_triangles[t][c]];
							SDL_FColor colour = g->colours[element.triangles[t][c]];
							colour.a *= dialog.alpha; // the text actor's own fade
							vertices.push_back({{x + (item.x + item.advance * 0.5f + p[0] * item.scale) * unit_x,
								y + (item.y - p[2] * item.scale) * unit_y}, colour, {uv[0], 1 - uv[1]}});
						}
					if(!vertices.empty()) append(g->texture, element.material && element.material->texture && (element.material->texture->flags & texture_flag::additive), vertices);
				}
			}
		}
		// Card 40: the green Lum's own sprite, read from Textures.cnt at runtime.
		// Its mxy body is a quarter texture; reflect both axes as the material does.
		if(saving_alpha > 0)
		{
			texture_info body; body.name = "textures_personnages/divers/lums_corpsvert_mxy.gf";
			body.flags = texture_flag::color_key;
			if(auto texture = texture_for(body))
			{
				// It hovers gently and beats its wings, as a Lum does in the game.
				const float seconds = float(SDL_GetTicks()) / 1000.0f;
				// Left of "Saving...", which starts at 755 of 1000 (main.cc): 40 units before it, as when
				// the text started at 815 (it moved left on 2026-11-18 to fit longer translations and the
				// Lum stayed, sitting on the text; user, 2026-11-22).
				float x = to_edge(458, 458), y = 436 + 1.5f * std::sin(seconds * 3.0f), size = 12;
				// The Lums' own wing animation (Fix, visual material frames at 05/01 +0x65D354 in
				// Learn_10): lum_aile01, 02, 03, 02, additive. The game flips them every 0.035 s;
				// the save icon beats at 0.058 s, a little calmer (user, 2026-11-16).
				static const char* const wing_frames[] = { "01", "02", "03", "02" };
				texture_info frame;
				frame.name = std::string("textures_personnages/divers/lum_aile") + wing_frames[int(seconds / 0.058f) % 4] + "_ad.gf";
				frame.flags = texture_flag::additive;
				if(auto wing_frame = texture_for(frame))
				{
					// Each frame is one wing across its card, its root at the card's bottom-left corner:
					// the right wing with that corner at the edge of the glow's core, the left one
					// mirrored. Shorter than the body's scale and apart, so the tips never meet over
					// the body; the body is drawn after them, in front (user, 2026-11-16).
					const float side = 18, cx = x + 12 * area, cy = y + 12, overlap = 3, gap = 3;
					quad(wing_frame, true, cx + (gap - overlap) * area, cy - side + overlap, side * area, side, {1, 1, 1, saving_alpha}, 0, 1);
					quad(wing_frame, true, cx - (side - overlap + gap) * area, cy - side + overlap, side * area, side, {1, 1, 1, saving_alpha}, 1, 0);
				}
				SDL_FColor colour{1, 1, 1, saving_alpha};
				for(int row = 0; row < 2; ++row)
					for(int col = 0; col < 2; ++col)
					{
						float x0 = x + col * size * area, x1 = x0 + size * area;
						float y0 = y + row * size, y1 = y0 + size;
						float u0 = float(col), u1 = float(1-col), v0 = float(row), v1 = float(1-row);
						SDL_Vertex vertices[] = {{{x0,y0},colour,{u0,v0}},{{x1,y0},colour,{u1,v0}},{{x1,y1},colour,{u1,v1}},
							{{x0,y0},colour,{u0,v0}},{{x1,y1},colour,{u1,v1}},{{x0,y1},colour,{u0,v1}}};
						append(texture, false, vertices);
					}
			}
		}
		submission::scope submissions(true);
		submission::stage(submission::pass::hud);
		m_device.use_shader(shader_id::dialog);
		m_device.set_dialog_sampler();
		m_device.use_texture_unit_zero();
		m_device.bind_vertex_layout(m_vao);
		m_device.bind_vertex_buffer(m_vbo);
		for(const auto& batch : m_batches)
		{
			m_device.bind_pipeline(batch.additive ? m_additive : m_alpha, blend_submission::batch);
			m_device.bind_texture(batch.texture);
			m_device.set_vertex_data(std::as_bytes(std::span(batch.vertices)), buffer_usage::stream_draw);
			m_device.draw(0, int(batch.vertices.size()));
		}
	}
}
