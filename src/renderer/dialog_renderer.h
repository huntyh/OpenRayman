// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#pragma once

#include <openrayman/gf_texture.h>
#include <SDL3/SDL.h>
#include <renderer/render_handles.h>
#include <openrayman/actor.h>
#include <openrayman/cnt_archive.h>
#include <openrayman/game/dialog.h>
#include <openrayman/game/interpreter.h>
#include <openrayman/game/particles.h>
#include <openrayman/geometry.h>
#include <glm/glm.hpp>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace openrayman
{
	class render_device;

	// GPU overlay in the game's 640x480 reference space.
	class dialog_renderer
	{
	public:
		dialog_renderer(const memory_image& memory, std::span<const std::unique_ptr<cnt_archive>> archives, render_device& device);
		~dialog_renderer();
		dialog_renderer(const dialog_renderer&) = delete;
		dialog_renderer& operator=(const dialog_renderer&) = delete;
		// Loads every device glyph (all devices x all icons) now instead of while a dialog is on
		// screen, so no PNG decoding or texture creation happens during gameplay. Missing assets are
		// cached as empty, exactly like the lazy path.
		void preload_device_glyphs();
		void draw(std::span<const game::dialog_text> dialogs,
			std::span<const game::particles::screen_rectangle> boxes,
			std::span<const game::particles::screen_image> images,
			const glm::mat4& view_projection, const glm::mat4& projection, int width, int height, double time,
			const game::interpreter::view_bounds& bounds, bool show_bars, float saving_alpha = 0);
	private:
		struct glyph { geometric_object object; texture_handle texture{}; std::vector<SDL_FColor> colours; };
		struct device_glyph { texture_handle texture{}; float top_rel = 0.0f, bottom_rel = 1.0f; };
		struct font { std::vector<actor_object> objects; std::map<int, std::optional<glyph>> glyphs; };
		std::optional<memory_location> location(std::uint32_t address) const;
		font& font_for(std::uint32_t actor);
		const glyph* glyph_for(font& f, int index);
		const device_glyph* device_glyph_for(game::glyph_device device, game::glyph_icon icon);
		texture_handle texture_for(const texture_info& info);
		std::optional<gf_texture> decode(const texture_info& info);
		// Ours: the tiled title picture (effect kinds 170/171) joined into one enlarged texture.
		texture_handle joined_tiles(std::span<const game::particles::screen_image> tiles);
		const memory_image& m_memory;
		std::span<const std::unique_ptr<cnt_archive>> m_archives;
		render_device& m_device;
		pipeline_handle m_alpha, m_additive;
		vertex_layout_handle m_vao;
		vertex_buffer_handle m_vbo;
		texture_handle m_white;
		struct batch { texture_handle texture; bool additive; std::vector<SDL_Vertex> vertices; };
		std::vector<batch> m_batches;
		void append(texture_handle texture, bool additive, std::span<const SDL_Vertex> vertices);
		std::map<std::uint32_t, font> m_fonts;
		std::map<std::string, texture_handle> m_textures;
		std::map<std::string, texture_handle> m_joined;
		std::map<std::pair<game::glyph_device, game::glyph_icon>, std::optional<device_glyph>> m_device_glyphs;
	};
}
