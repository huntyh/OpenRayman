// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#include <renderer/gl_device.h>
#include <renderer/submission_state.h>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_log.h>
#include <SDL3/SDL_surface.h>

#include <algorithm>
#include <cassert>

namespace openrayman
{
	namespace
	{
		// GL 4.6 and EXT/ARB_texture_filter_anisotropic use the same enums.
		constexpr GLenum max_anisotropy = 0x84FF, texture_max_anisotropy = 0x84FE;

		// Clear errors left by earlier calls, so the next glGetError speaks only of what follows. A
		// lost context can report one forever, so give up after a few.
		void drain_gl_errors()
		{
			for(int i = 0; i < 16 && glGetError() != GL_NO_ERROR; i++) {}
		}

		GLint wrap_mode(texture_wrap wrap)
		{
			switch(wrap)
			{
				case texture_wrap::repeat: return GL_REPEAT;
				case texture_wrap::mirrored_repeat: return GL_MIRRORED_REPEAT;
				default: return GL_CLAMP_TO_EDGE;
			}
		}

		void upload_rgba8(GLint level, rgba8_image image)
		{
			glTexImage2D(GL_TEXTURE_2D, level, GL_RGBA8, GLsizei(image.width), GLsizei(image.height),
				0, GL_RGBA, GL_UNSIGNED_BYTE, image.pixels.data());
		}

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
			destroy_scene_target();
			glUseProgram(0);
			for(const auto& shader : m_shaders)
				if(shader.name)
					glDeleteProgram(shader.name);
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
				if((desktop && loaded >= GLAD_MAKE_VERSION(4, 6))
					|| SDL_GL_ExtensionSupported("GL_EXT_texture_filter_anisotropic")
					|| SDL_GL_ExtensionSupported("GL_ARB_texture_filter_anisotropic"))
				{
					glGetFloatv(max_anisotropy, &m_anisotropy);
					m_anisotropy = std::clamp(m_anisotropy, 1.0f, 16.0f);
				}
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

	void gl_device::destroy_scene_target()
	{
		if(m_scene_fbo)
		{
			glDeleteFramebuffers(1, &m_scene_fbo);
			glDeleteRenderbuffers(1, &m_scene_colour);
			glDeleteRenderbuffers(1, &m_scene_depth);
			m_scene_fbo = m_scene_colour = m_scene_depth = 0;
		}
		if(m_resolve_fbo)
		{
			glDeleteFramebuffers(1, &m_resolve_fbo);
			glDeleteRenderbuffers(1, &m_resolve_colour);
			m_resolve_fbo = m_resolve_colour = 0;
		}
	}

	void gl_device::resize_scene_target(drawable_extent size, int requested)
	{
		destroy_scene_target();
		m_scene_size = size;
		m_requested_samples = requested;
		if(requested == 0)
			return;

		GLint max_samples = 0;
		glGetIntegerv(GL_MAX_SAMPLES, &max_samples);
		int effective = 0;
		for(int samples = requested; samples >= 2; samples /= 2)
		{
			if(samples > max_samples)
				continue;
			glGenFramebuffers(1, &m_scene_fbo);
			glBindFramebuffer(GL_FRAMEBUFFER, m_scene_fbo);
			auto attach = [&](GLenum attachment, GLenum format, GLuint& buffer) {
				glGenRenderbuffers(1, &buffer);
				glBindRenderbuffer(GL_RENDERBUFFER, buffer);
				drain_gl_errors(); // an older error must not read as this allocation failing
				glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, format, size.width, size.height);
				if(glGetError() != GL_NO_ERROR)
					return 0;
				GLint actual = 0;
				glGetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_SAMPLES, &actual);
				glFramebufferRenderbuffer(GL_FRAMEBUFFER, attachment, GL_RENDERBUFFER, buffer);
				return actual;
			};
			const int colour_samples = attach(GL_COLOR_ATTACHMENT0, GL_RGBA8, m_scene_colour);
			const int depth_samples = attach(GL_DEPTH_ATTACHMENT, GL_DEPTH_COMPONENT24, m_scene_depth);
			// A driver may round a count up to the next one it supports (2x as 4x): GL allows "at least".
			if(colour_samples >= 2 && colour_samples == depth_samples &&
				glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE)
			{
				effective = colour_samples;
				break;
			}
			destroy_scene_target();
		}

		// GLES requires identical colour formats for a multisample resolve. Resolve to RGBA8
		// first so the window can use a different format (e.g. RGB565).
		if(effective && m_api == gl::api::gles30)
		{
			glGenFramebuffers(1, &m_resolve_fbo);
			glBindFramebuffer(GL_FRAMEBUFFER, m_resolve_fbo);
			glGenRenderbuffers(1, &m_resolve_colour);
			glBindRenderbuffer(GL_RENDERBUFFER, m_resolve_colour);
			drain_gl_errors();
			glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, size.width, size.height);
			const bool stored = glGetError() == GL_NO_ERROR;
			glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, m_resolve_colour);
			if(!stored || glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
			{
				destroy_scene_target();
				effective = 0;
			}
		}

		glBindRenderbuffer(GL_RENDERBUFFER, 0);
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
		SDL_Log("MSAA: requested %dx, using %d samples (%dx%d)", requested, effective, size.width, size.height);
	}

	drawable_extent gl_device::begin_frame(std::optional<int> level_samples)
	{
		const int scene_samples = level_samples.value_or(0);
		m_bound_pipeline = {};
		const auto size = drawable_size();
		if(size.width > 0 && size.height > 0)
		{
			if(scene_samples != m_requested_samples ||
				(scene_samples && (size.width != m_scene_size.width || size.height != m_scene_size.height)))
				resize_scene_target(size, scene_samples);
			if(m_scene_fbo)
			{
				glBindFramebuffer(GL_FRAMEBUFFER, m_scene_fbo);
				m_scene_active = true;
			}
		}
		glViewport(0, 0, size.width, size.height);
		return size;
	}

	void gl_device::set_alpha_to_coverage(bool enabled)
	{
		enabled = enabled && m_scene_active;
		if(enabled == m_alpha_to_coverage)
			return;
		m_alpha_to_coverage = enabled;
		if(enabled)
			glEnable(GL_SAMPLE_ALPHA_TO_COVERAGE);
		else
			glDisable(GL_SAMPLE_ALPHA_TO_COVERAGE);
	}

	void gl_device::resolve_scene()
	{
		if(!m_scene_active)
			return;
		m_bound_pipeline = {};
		set_alpha_to_coverage(false);
		auto blit_colour = [this] {
			const auto [w, h] = m_scene_size;
			glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
		};
		glBindFramebuffer(GL_DRAW_FRAMEBUFFER, m_resolve_fbo);
		blit_colour();
		if(m_resolve_fbo)
		{
			glBindFramebuffer(GL_READ_FRAMEBUFFER, m_resolve_fbo);
			glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
			blit_colour();
		}
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
		m_scene_active = false;
	}

	pipeline_handle gl_device::create_pipeline(const pipeline_desc& desc)
	{
		assert(desc.layout && m_shaders[std::size_t(desc.shader)].name);
		for(std::size_t i = 0; i < m_pipelines.size(); ++i)
		{
			if(!m_pipelines[i].layout)
			{
				m_pipelines[i] = desc;
				return pipeline_handle(std::uint32_t(i + 1));
			}
		}
		m_pipelines.push_back(desc);
		return pipeline_handle(std::uint32_t(m_pipelines.size()));
	}

	void gl_device::apply_blend(pipeline_blend blend, blend_submission mode)
	{
		const bool enabled = blend != pipeline_blend::opaque;
		const bool was_enabled = m_raster.blend != pipeline_blend::opaque;
		const auto* scope = submission::active;
		if(mode == blend_submission::pass || was_enabled != enabled || (scope && scope->blend_enabled == -1))
			submission::EnableBlend(enabled);
		if(enabled && (mode != blend_submission::changed || blend != m_raster.blend ||
			(scope && scope->blend_dst == 0)))
		{
			const GLenum src = blend == pipeline_blend::lightning ? GL_DST_COLOR : GL_SRC_ALPHA;
			const GLenum dst = blend == pipeline_blend::additive || blend == pipeline_blend::lightning
				? GL_ONE : GL_ONE_MINUS_SRC_ALPHA;
			submission::BlendFunc(src, dst);
		}
		// Lightning shares the additive destination factor and its submission counter.
		submission::blending(blend == pipeline_blend::lightning ? int(pipeline_blend::additive) : int(blend));
		m_raster.blend = blend;
	}

	void gl_device::apply_pipeline_blend(pipeline_handle pipeline)
	{
		assert(pipeline);
		const auto blend = m_pipelines[pipeline.m_name - 1].raster.blend;
		if(blend != m_raster.blend)
			m_bound_pipeline = {};
		apply_blend(blend, blend_submission::pass);
	}

	void gl_device::bind_pipeline(pipeline_handle pipeline, blend_submission blend)
	{
		assert(pipeline);
		if(pipeline == m_bound_pipeline && blend == blend_submission::changed)
			return;
		const auto& desc = m_pipelines[pipeline.m_name - 1];
		assert(desc.layout);
		if(m_bound_shader != desc.shader)
			use_shader(desc.shader);
		if(m_bound_layout != desc.layout)
			bind_vertex_layout(desc.layout);
		const auto& raster = desc.raster;
		apply_blend(raster.blend, blend);
		if(raster.depth != m_raster.depth)
		{
			if(raster.depth == depth_compare::disabled)
				glDisable(GL_DEPTH_TEST);
			else
			{
				glEnable(GL_DEPTH_TEST);
				glDepthFunc(raster.depth == depth_compare::equal ? GL_EQUAL : GL_LESS);
			}
			m_raster.depth = raster.depth;
		}
		if(raster.depth_write != m_raster.depth_write)
		{
			glDepthMask(raster.depth_write);
			m_raster.depth_write = raster.depth_write;
		}
		if(raster.colour_write != m_raster.colour_write)
		{
			glColorMask(raster.colour_write, raster.colour_write, raster.colour_write, raster.colour_write);
			m_raster.colour_write = raster.colour_write;
		}
		if(raster.cull != m_raster.cull)
		{
			if(raster.cull == pipeline_cull::none)
				glDisable(GL_CULL_FACE);
			else
			{
				glEnable(GL_CULL_FACE);
				glCullFace(GL_BACK);
				glFrontFace(raster.cull == pipeline_cull::keep_ccw ? GL_CCW : GL_CW);
			}
			m_raster.cull = raster.cull;
		}
		if(raster.depth_slope_bias != m_raster.depth_slope_bias || raster.depth_constant_bias != m_raster.depth_constant_bias)
		{
			if(raster.depth_slope_bias == 0 && raster.depth_constant_bias == 0)
				glDisable(GL_POLYGON_OFFSET_FILL);
			else
			{
				glEnable(GL_POLYGON_OFFSET_FILL);
				glPolygonOffset(raster.depth_slope_bias, raster.depth_constant_bias);
			}
			m_raster.depth_slope_bias = raster.depth_slope_bias;
			m_raster.depth_constant_bias = raster.depth_constant_bias;
		}
		const bool coverage = raster.alpha_to_coverage && m_scene_active;
		set_alpha_to_coverage(coverage);
		if(desc.shader == shader_id::level && coverage != m_level_coverage)
		{
			// Cut-outs return filtered alpha to GL's multisample coverage instead of discarding at 0.5.
			submission::Uniform1i(m_level_uniforms.alpha_to_coverage, coverage);
			m_level_coverage = coverage;
		}
		m_bound_pipeline = pipeline;
	}

	void gl_device::draw(int first_vertex, int count) const
	{
		assert(m_bound_pipeline);
		const auto& desc = m_pipelines[m_bound_pipeline.m_name - 1];
		assert(desc.layout == m_bound_layout && desc.shader == m_bound_shader);
		submission::DrawArrays(desc.topology == primitive::triangles ? GL_TRIANGLES : GL_TRIANGLE_STRIP,
			first_vertex, count);
	}

	void gl_device::clear_frame(float red, float green, float blue)
	{
		m_bound_pipeline = {};
		glClearColor(red, green, blue, 1.0f);
		// A draw pass can leave depth writes disabled. Restore both masks for the frame clear.
		glDepthMask(GL_TRUE);
		glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
		m_raster.depth_write = true;
		m_raster.colour_write = true;
		glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
	}

	void gl_device::clear_depth()
	{
		m_bound_pipeline = {};
		glDepthMask(GL_TRUE);
		m_raster.depth_write = true;
		glClear(GL_DEPTH_BUFFER_BIT);
	}

	void gl_device::clear_colour_rect(int x, int y, int width, int height, float red, float green, float blue)
	{
		if(!m_raster.colour_write)
		{
			m_bound_pipeline = {};
			glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
			m_raster.colour_write = true;
		}
		glEnable(GL_SCISSOR_TEST);
		glScissor(x, y, width, height);
		glClearColor(red, green, blue, 1.0f);
		glClear(GL_COLOR_BUFFER_BIT);
		glDisable(GL_SCISSOR_TEST);
	}

	SDL_Surface* gl_device::read_rgba8(drawable_extent size, int) const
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

	texture_handle gl_device::create_texture(rgba8_image base, texture_sampler sampler,
		std::span<const rgba8_image> mips) const
	{
		GLuint name = 0;
		glGenTextures(1, &name);
		const texture_handle texture(name);
		bind_texture(texture);
		glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
		upload_rgba8(0, base);
		const bool trilinear = sampler.min == texture_min_filter::trilinear;
		if(trilinear && mips.empty())
			glGenerateMipmap(GL_TEXTURE_2D);
		for(std::size_t i = 0; i < mips.size(); ++i)
			upload_rgba8(GLint(i + 1), mips[i]);
		// A supplied chain may stop before 1x1: without this GL calls the texture incomplete (black);
		// Vulkan likewise samples only the levels given (maxLod).
		if(!mips.empty()) glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, GLint(mips.size()));
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, trilinear ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, sampler.mag == texture_mag_filter::linear ? GL_LINEAR : GL_NEAREST);
		if(sampler.anisotropic && m_anisotropy > 1.0f)
			glTexParameterf(GL_TEXTURE_2D, texture_max_anisotropy, m_anisotropy);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap_mode(sampler.u));
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap_mode(sampler.v));
		return texture;
	}

	void gl_device::destroy_texture(texture_handle texture) const
	{
		const GLuint name = texture.m_name;
		glDeleteTextures(1, &name);
	}

	void gl_device::set_texture_wrap(texture_handle texture, texture_wrap u, texture_wrap v) const
	{
		bind_texture(texture);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap_mode(u));
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap_mode(v));
	}

	void gl_device::use_texture_unit_zero() const
	{
		glActiveTexture(GL_TEXTURE0);
	}

	void gl_device::bind_texture(texture_handle texture) const
	{
		submission::BindTexture(GL_TEXTURE_2D, texture.m_name);
	}

	vertex_buffer_handle gl_device::create_vertex_buffer() const
	{
		GLuint name = 0;
		glGenBuffers(1, &name);
		return vertex_buffer_handle(name);
	}

	index_buffer_handle gl_device::create_index_buffer() const
	{
		GLuint name = 0;
		glGenBuffers(1, &name);
		return index_buffer_handle(name);
	}

	vertex_layout_handle gl_device::create_vertex_layout(vertex_buffer_handle buffer, std::size_t stride,
		std::span<const vertex_attribute> attributes)
	{
		GLuint name = 0;
		glGenVertexArrays(1, &name);
		const vertex_layout_handle layout(name);
		if(!attributes.empty())
		{
			bind_vertex_layout(layout);
			bind_vertex_buffer(buffer);
			for(const auto& attribute : attributes)
			{
				glEnableVertexAttribArray(attribute.location);
				glVertexAttribPointer(attribute.location, attribute.components, GL_FLOAT, GL_FALSE,
					GLsizei(stride), reinterpret_cast<const void*>(attribute.offset));
			}
		}
		return layout;
	}

	void gl_device::destroy_vertex_buffer(vertex_buffer_handle buffer) const
	{
		const GLuint name = buffer.m_name;
		glDeleteBuffers(1, &name);
	}

	void gl_device::destroy_index_buffer(index_buffer_handle buffer) const
	{
		const GLuint name = buffer.m_name;
		glDeleteBuffers(1, &name);
	}

	void gl_device::destroy_vertex_layout(vertex_layout_handle layout)
	{
		for(auto& pipeline : m_pipelines)
			if(pipeline.layout == layout)
				pipeline.layout = {};
		if(m_bound_layout == layout)
		{
			m_bound_layout = {};
			m_bound_pipeline = {};
		}
		const GLuint name = layout.m_name;
		glDeleteVertexArrays(1, &name);
	}

	void gl_device::bind_vertex_buffer(vertex_buffer_handle buffer) const
	{
		submission::BindBuffer(GL_ARRAY_BUFFER, buffer.m_name);
	}

	void gl_device::bind_index_buffer(index_buffer_handle buffer) const
	{
		submission::BindBuffer(GL_ELEMENT_ARRAY_BUFFER, buffer.m_name);
	}

	void gl_device::bind_vertex_layout(vertex_layout_handle layout)
	{
		if(layout != m_bound_layout)
			m_bound_pipeline = {};
		submission::BindVertexArray(layout.m_name);
		m_bound_layout = layout;
	}

	void gl_device::set_vertex_data(std::span<const std::byte> bytes, buffer_usage usage) const
	{
		glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(bytes.size()), bytes.data(),
			usage == buffer_usage::static_draw ? GL_STATIC_DRAW : GL_STREAM_DRAW);
	}

	void gl_device::override_vertex_range(std::size_t offset, std::span<const std::byte> bytes, bool) const
	{
		glBufferSubData(GL_ARRAY_BUFFER, GLintptr(offset), GLsizeiptr(bytes.size()), bytes.data());
	}

	void gl_device::stream_indices(std::span<const std::uint32_t> indices) const
	{
		glBufferData(GL_ELEMENT_ARRAY_BUFFER, GLsizeiptr(indices.size_bytes()), indices.data(), GL_STREAM_DRAW);
	}

	void gl_device::draw_indexed_triangles(std::size_t first_index, int count) const
	{
		assert(m_bound_pipeline);
		const auto& desc = m_pipelines[m_bound_pipeline.m_name - 1];
		assert(desc.topology == primitive::triangles && desc.layout == m_bound_layout && desc.shader == m_bound_shader);
		submission::DrawElements(GL_TRIANGLES, count, GL_UNSIGNED_INT,
			reinterpret_cast<const void*>(first_index * sizeof(std::uint32_t)));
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
