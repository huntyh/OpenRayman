// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#pragma once

#include <renderer/render_handles.h>
#include <openrayman/cnt_archive.h>
#include <map>
#include <memory>
#include <span>
#include <string>

namespace openrayman
{
	class render_device;

	// Ours: the picture between two levels. The game names one per level (its DSB's vignette,
	// read from Vignette.cnt) and draws it with a loading bar that fills as the level loads. Ours
	// loads too fast for a bar, so the picture fades in over the old level, stays a moment with
	// three yellow Lums hopping under it, and fades out over the new one (user, 2026-11-16;
	// docs/IMPROVEMENTS.md). The art (without the black band most pictures have above and below
	// it) is drawn as large as the window allows at its own shape, nothing cut.
	class loading_screen
	{
	public:
		loading_screen(std::span<const std::unique_ptr<cnt_archive>> archives, render_device& device);
		~loading_screen();
		loading_screen(const loading_screen&) = delete;
		loading_screen& operator=(const loading_screen&) = delete;
		// Whether Vignette.cnt (or another archive) has this picture, e.g. "VigLoadLearn01".
		bool has_picture(const std::string& name) const;
		// Draws `picture` over the whole window at `alpha` (0..1), the Lums at `lums` (0..1, times
		// alpha); `seconds` drives them.
		void draw(const std::string& picture, float alpha, float lums, float seconds, int width, int height);
		// Draws `picture` centred over solid black, keeping its native aspect ratio (no art-box
		// crop, no Lums), with the picture itself at `alpha` (0..1): the startup splash (#243).
		void draw_splash(const std::string& picture, float alpha, int width, int height);
		// Plain black over the whole window at `alpha` (0..1): the cutscene skip's fade.
		void draw_black(float alpha, int width, int height);
	private:
		texture_handle texture(const std::string& path, bool additive);
		void quad(texture_handle texture, bool additive, float x, float y, float w, float h, const float colour[4], float u0, float v0, float u1, float v1);
		std::span<const std::unique_ptr<cnt_archive>> m_archives;
		render_device& m_device;
		pipeline_handle m_alpha, m_additive;
		vertex_layout_handle m_vao;
		vertex_buffer_handle m_vbo;
		texture_handle m_white;
		int m_width = 1, m_height = 1;
		std::map<std::string, texture_handle> m_textures;
		// Where a picture's art is (pixels, x0 y0 x1 y1, of its width and height): most pictures
		// hold a wide band with black above and below inside their 640x480.
		struct art_box { float x0 = 0, y0 = 0, x1 = 1, y1 = 1, width = 1, height = 1; };
		std::map<std::string, art_box> m_boxes;
	};
}
