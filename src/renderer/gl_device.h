// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#pragma once

#include <renderer/gl.h>
#include <SDL3/SDL_video.h>

#include <array>
#include <chrono>

struct SDL_Surface;

namespace openrayman
{
	enum class vsync_mode { on, strict, off };
	const char* vsync_name(vsync_mode mode);

	struct drawable_extent
	{
		int width = 0, height = 0;
	};

	// Owns the window target and its current GL context. Renderer resources must die first.
	class gl_device
	{
	public:
		gl_device() = default;
		~gl_device();
		gl_device(const gl_device&) = delete;
		gl_device& operator=(const gl_device&) = delete;

		bool open(const char* title, int width, int height);
		SDL_Window* window() const { return m_window; }
		gl::api shader_api() const { return m_api; }
		void set_vsync(vsync_mode mode) const;

		drawable_extent drawable_size() const;
		drawable_extent begin_frame() const;
		void clear_frame(float red, float green, float blue) const;
		static void clear_depth();
		// Rectangle coordinates start at the bottom left of the drawable.
		void clear_colour_rect(int x, int y, int width, int height, float red, float green, float blue) const;
		// Returns a top-down RGBA8 surface owned by the caller, or null on allocation failure.
		SDL_Surface* read_rgba8(drawable_extent size) const;
		void present() const;

		// Collects completed samples without waiting, then starts a new sample if a slot is free.
		std::chrono::nanoseconds begin_gpu_timer();
		void end_gpu_timer();

	private:
		SDL_Window* m_window = nullptr;
		SDL_GLContext m_context = nullptr;
		gl::api m_api = gl::api::desktop_gl33;
		std::array<GLuint, 4> m_gpu_queries{};
		int m_gpu_query_next = 0, m_gpu_queries_pending = 0;
		bool m_gpu_timer_available = false, m_gpu_timing = false;
	};
}
