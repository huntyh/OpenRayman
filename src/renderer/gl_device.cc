// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#include <renderer/gl_device.h>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_log.h>
#include <SDL3/SDL_surface.h>

namespace openrayman
{
	namespace
	{
		void log_drawable_format()
		{
			int red, green, blue, alpha, depth;
			if(SDL_GL_GetAttribute(SDL_GL_RED_SIZE, &red) && SDL_GL_GetAttribute(SDL_GL_GREEN_SIZE, &green)
				&& SDL_GL_GetAttribute(SDL_GL_BLUE_SIZE, &blue) && SDL_GL_GetAttribute(SDL_GL_ALPHA_SIZE, &alpha)
				&& SDL_GL_GetAttribute(SDL_GL_DEPTH_SIZE, &depth))
				SDL_Log("GL drawable: RGBA %d/%d/%d/%d bits, depth %d bits", red, green, blue, alpha, depth);
		}
	}

	const char* vsync_name(vsync_mode mode)
	{
		return mode == vsync_mode::on ? "on" : mode == vsync_mode::strict ? "strict" : "off";
	}

	gl_device::~gl_device()
	{
		if(m_context)
		{
			end_gpu_timer();
			if(m_gpu_queries[0])
				glDeleteQueries(GLsizei(m_gpu_queries.size()), m_gpu_queries.data());
			SDL_GL_DestroyContext(m_context);
		}
		if(m_window)
			SDL_DestroyWindow(m_window);
	}

	bool gl_device::open(const char* title, int width, int height)
	{
		m_window = SDL_CreateWindow(title, width, height,
			SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
		if(!m_window)
			return false;

		// Desktop GL first, except on mobile, where only OpenGL ES is requested.
#if defined(SDL_PLATFORM_ANDROID) || defined(SDL_PLATFORM_IOS)
		const gl::api attempts[] = { gl::api::gles30 };
#else
		const gl::api attempts[] = { gl::api::desktop_gl33, gl::api::gles30 };
#endif
		SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
		for(gl::api api : attempts)
		{
			const bool desktop = api == gl::api::desktop_gl33;
			SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, desktop ? SDL_GL_CONTEXT_PROFILE_CORE : SDL_GL_CONTEXT_PROFILE_ES);
			SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
			SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, desktop ? 3 : 0);
			m_context = SDL_GL_CreateContext(m_window);
			if(!m_context)
				continue;

			const auto load = reinterpret_cast<GLADloadfunc>(SDL_GL_GetProcAddress);
			const int loaded = desktop ? gladLoadGL(load) : gladLoadGLES2(load);
			if(loaded && (desktop ? GLAD_GL_VERSION_3_3 : GLAD_GL_ES_VERSION_3_0)
				&& glGetString && glViewport && glDepthMask && glColorMask && glClearColor && glClear
				&& glEnable && glDisable && glScissor && glPixelStorei && glReadPixels)
			{
				m_api = api;
				m_gpu_timer_available = desktop && glGenQueries && glDeleteQueries && glBeginQuery
					&& glEndQuery && glGetQueryObjectiv && glGetQueryObjectui64v;
				SDL_Log("OpenGL: %s / %s", glGetString(GL_VERSION), glGetString(GL_RENDERER));
				log_drawable_format();
				return true;
			}
			SDL_GL_DestroyContext(m_context);
			m_context = nullptr;
			SDL_SetError("Could not load %s entry points", desktop ? "OpenGL 3.3" : "OpenGL ES 3.0");
		}
		return false;
	}

	void gl_device::set_vsync(vsync_mode mode) const
	{
		// Fall back to strict vsync if the driver refuses the adaptive interval.
		const bool adaptive = mode == vsync_mode::on && SDL_GL_SetSwapInterval(-1);
		if(!adaptive)
			SDL_GL_SetSwapInterval(mode == vsync_mode::off ? 0 : 1);
		int interval = 0;
		SDL_GL_GetSwapInterval(&interval);
		SDL_Log("Vsync %s (swap interval %d%s)", vsync_name(mode), interval,
			mode == vsync_mode::on && interval == 1 ? ", the driver has no adaptive vsync" : "");
	}

	drawable_extent gl_device::drawable_size() const
	{
		drawable_extent size;
		SDL_GetWindowSizeInPixels(m_window, &size.width, &size.height);
		return size;
	}

	drawable_extent gl_device::begin_frame() const
	{
		const auto size = drawable_size();
		glViewport(0, 0, size.width, size.height);
		return size;
	}

	void gl_device::clear_frame(float red, float green, float blue) const
	{
		glClearColor(red, green, blue, 1.0f);
		// A draw pass can leave depth writes disabled. Restore both masks for the frame clear.
		glDepthMask(GL_TRUE);
		glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
		glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
	}

	void gl_device::clear_depth()
	{
		glDepthMask(GL_TRUE);
		glClear(GL_DEPTH_BUFFER_BIT);
	}

	void gl_device::clear_colour_rect(int x, int y, int width, int height, float red, float green, float blue) const
	{
		glEnable(GL_SCISSOR_TEST);
		glScissor(x, y, width, height);
		glClearColor(red, green, blue, 1.0f);
		glClear(GL_COLOR_BUFFER_BIT);
		glDisable(GL_SCISSOR_TEST);
	}

	SDL_Surface* gl_device::read_rgba8(drawable_extent size) const
	{
		auto* surface = SDL_CreateSurface(size.width, size.height, SDL_PIXELFORMAT_RGBA32);
		if(surface)
		{
			glPixelStorei(GL_PACK_ALIGNMENT, 1);
			glReadPixels(0, 0, size.width, size.height, GL_RGBA, GL_UNSIGNED_BYTE, surface->pixels);
			SDL_FlipSurface(surface, SDL_FLIP_VERTICAL);
		}
		return surface;
	}

	void gl_device::present() const
	{
		SDL_GL_SwapWindow(m_window);
	}

	std::chrono::nanoseconds gl_device::begin_gpu_timer()
	{
		std::chrono::nanoseconds elapsed{};
		if(!m_gpu_timer_available)
			return elapsed;
		if(!m_gpu_queries[0])
			glGenQueries(GLsizei(m_gpu_queries.size()), m_gpu_queries.data());

		const int slots = int(m_gpu_queries.size());
		while(m_gpu_queries_pending > 0)
		{
			const int oldest = (m_gpu_query_next - m_gpu_queries_pending + slots) % slots;
			const GLuint query = m_gpu_queries[std::size_t(oldest)];
			GLint ready = 0;
			glGetQueryObjectiv(query, GL_QUERY_RESULT_AVAILABLE, &ready);
			if(!ready)
				break;
			GLuint64 ns = 0;
			glGetQueryObjectui64v(query, GL_QUERY_RESULT, &ns);
			elapsed += std::chrono::nanoseconds(ns);
			m_gpu_queries_pending--;
		}
		if(m_gpu_queries_pending < slots)
		{
			glBeginQuery(GL_TIME_ELAPSED, m_gpu_queries[std::size_t(m_gpu_query_next)]);
			m_gpu_timing = true;
		}
		return elapsed;
	}

	void gl_device::end_gpu_timer()
	{
		if(!m_gpu_timing)
			return;
		glEndQuery(GL_TIME_ELAPSED);
		m_gpu_query_next = (m_gpu_query_next + 1) % int(m_gpu_queries.size());
		m_gpu_queries_pending++;
		m_gpu_timing = false;
	}
}
