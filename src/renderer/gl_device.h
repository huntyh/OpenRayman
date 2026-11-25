// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#pragma once

#include <renderer/gl.h>
#include <renderer/render_handles.h>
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
		drawable_extent begin_frame(int scene_samples);
		bool multisampled_scene() const { return m_scene_active; }
		void set_alpha_to_coverage(bool enabled);
		void resolve_scene();
		GLint uniform_location(GLuint program, const char* name) const;
		void set_uniform_int(GLint location, int value) const;
		void clear_frame(float red, float green, float blue) const;
		static void clear_depth();
		// Rectangle coordinates start at the bottom left of the drawable.
		void clear_colour_rect(int x, int y, int width, int height, float red, float green, float blue) const;
		// Returns a top-down RGBA8 surface owned by the caller, or null on allocation failure.
		SDL_Surface* read_rgba8(drawable_extent size) const;
		void present() const;

		// Trilinear sampling generates mipmaps if no explicit levels follow the base image.
		// Supply explicit levels in order, from the first reduced image down to 1x1.
		texture_handle create_texture(rgba8_image base, texture_sampler sampler = {},
			std::span<const rgba8_image> mips = {}) const;
		void destroy_texture(texture_handle texture) const;
		void set_texture_wrap(texture_handle texture, texture_wrap u, texture_wrap v) const;
		void use_texture_unit_zero() const;
		void bind_texture(texture_handle texture) const;

		vertex_buffer_handle create_vertex_buffer() const;
		index_buffer_handle create_index_buffer() const;
		// An empty layout is for gl_VertexID draws. Defining attributes binds the layout and buffer.
		vertex_layout_handle create_vertex_layout(vertex_buffer_handle buffer = {}, std::size_t stride = 0,
			std::span<const vertex_attribute> attributes = {}) const;
		void destroy_vertex_buffer(vertex_buffer_handle buffer) const;
		void destroy_index_buffer(index_buffer_handle buffer) const;
		void destroy_vertex_layout(vertex_layout_handle layout) const;
		void bind_vertex_buffer(vertex_buffer_handle buffer) const;
		void bind_index_buffer(index_buffer_handle buffer) const;
		void bind_vertex_layout(vertex_layout_handle layout) const;

		// Uploads use the current binding. In GL the index binding belongs to the active layout.
		void set_vertex_data(std::span<const std::byte> bytes, buffer_usage usage) const;
		void update_vertex_data(std::size_t offset, std::span<const std::byte> bytes) const;
		void stream_indices(std::span<const std::uint32_t> indices) const;
		void draw(primitive mode, int first_vertex, int count) const;
		void draw_indexed_triangles(std::size_t first_index, int count) const;

		// Collects completed samples without waiting, then starts a new sample if a slot is free.
		std::chrono::nanoseconds begin_gpu_timer();
		void end_gpu_timer();

	private:
		void resize_scene_target(drawable_extent size, int requested);
		void destroy_scene_target();

		SDL_Window* m_window = nullptr;
		SDL_GLContext m_context = nullptr;
		gl::api m_api = gl::api::desktop_gl33;
		drawable_extent m_scene_size;
		int m_requested_samples = 0;
		GLuint m_scene_fbo = 0, m_scene_colour = 0, m_scene_depth = 0;
		GLuint m_resolve_fbo = 0, m_resolve_colour = 0;
		bool m_scene_active = false, m_alpha_to_coverage = false;
		float m_anisotropy = 1.0f;
		std::array<GLuint, 4> m_gpu_queries{};
		int m_gpu_query_next = 0, m_gpu_queries_pending = 0;
		bool m_gpu_timer_available = false, m_gpu_timing = false;
	};
}
