// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#pragma once

#include <renderer/gl.h>
#include <renderer/render_device.h>
#include <renderer/shader_parameters.h>
#include <SDL3/SDL_video.h>
#include <glm/glm.hpp>

#include <array>
#include <chrono>
#include <vector>

struct SDL_Surface;

namespace openrayman
{
	// Owns the window target and its current GL context. Renderer resources must die first.
	class gl_device final : public render_device
	{
	public:
		gl_device() = default;
		~gl_device() override;
		gl_device(const gl_device&) = delete;
		gl_device& operator=(const gl_device&) = delete;

		bool open(const char* title, int width, int height);
		SDL_Window* window() const override { return m_window; }
		void set_vsync(vsync_mode mode) const override;

		void prepare_shader(shader_id shader) override;
		void use_shader(shader_id shader) override;
		// Pipelines reference a vertex layout and are released with it.
		pipeline_handle create_pipeline(const pipeline_desc& desc) override;
		void bind_pipeline(pipeline_handle pipeline, blend_submission blend = blend_submission::changed) override;
		void set_quad_rect(const glm::vec4& clip_rect) const override;
		void set_loading_extent(const glm::vec2& size) const override;
		void set_dialog_sampler() const override;
		void draw(int first_vertex, int count) const override;
		// Pass-level blend transitions are counted even when a pass issues no draws.
		void apply_pipeline_blend(pipeline_handle pipeline) override;

		void set_level_additive(float value) const override;
		void set_level_alpha_cut(float value) const override;
		void set_level_angular_sky(float value) const override;
		void set_level_camera(const glm::vec3& value) const override;
		void set_level_camera_forward(const glm::vec3& value) const override;
		void set_level_edge_clamp(float value) const override;
		void set_level_falls(const glm::vec4& value) const override;
		void set_level_falls_second(const glm::vec4& value) const override;
		void set_level_beams(const glm::vec4& info, const glm::vec4& color, const std::array<glm::vec4, 8>& a, const std::array<glm::vec4, 8>& b) const override;
		void set_level_mist(const glm::vec4& color, const glm::vec4& fog, const glm::vec4& low, const glm::vec4& high) const override;
		void set_level_fog(const glm::vec4& value) const override;
		void set_level_fog_color(const glm::vec4& value) const override;
		void set_level_fog_infinite(float value) const override;
		void set_level_fog_model(const glm::mat4& value) const override;
		void set_level_lake(const glm::vec2& value) const override;
		void set_level_light_alpha(float value) const override;
		void set_level_lighting(level_lighting value) const override;
		void set_level_lightning(float value) const override;
		void set_level_luminosity(float value) const override;
		void set_level_material_ambient(const glm::vec4& value) const override;
		void set_level_material_diffuse(const glm::vec4& value) const override;
		void set_level_model(const glm::mat4& value) const override;
		void set_level_part_alpha(float value) const override;
		void set_level_sharpen(float value) const override;
		void set_level_sky_eye(const glm::vec3& value) const override;
		void set_level_sky_haze(float value) const override;
		void set_level_sky_haze_color(const glm::vec3& value) const override;
		void set_level_star_floor(const glm::vec2& value) const override;
		void set_level_swirl(const glm::vec2& value) const override;
		void set_level_twinkle(float value) const override;
		void set_level_uv_offset(const glm::vec2& value) const override;
		void set_level_view_projection(const glm::mat4& value) const override;
		void set_level_well(const glm::vec4& value) const override;
		void set_level_lights(const level_light_parameters& lights) const override;

		drawable_extent drawable_size() const override;
		drawable_extent begin_frame(std::optional<int> scene_samples) override;
		bool multisampled_scene() const override { return m_scene_active; }
		void resolve_scene() override;
		void clear_frame(float red, float green, float blue) override;
		void clear_depth() override;
		// Rectangle coordinates start at the bottom left of the drawable.
		void clear_colour_rect(int x, int y, int width, int height, float red, float green, float blue) override;
		// Returns a top-down RGBA8 surface owned by the caller, or null on allocation failure.
		SDL_Surface* read_rgba8(drawable_extent size, int shrink = 1) const override;
		void present() const override;

		// Trilinear sampling generates mipmaps if no explicit levels follow the base image.
		// Supply explicit levels in order, from the first reduced image down to 1x1.
		texture_handle create_texture(rgba8_image base, texture_sampler sampler = {},
			std::span<const rgba8_image> mips = {}) const override;
		void destroy_texture(texture_handle texture) const override;
		void set_texture_wrap(texture_handle texture, texture_wrap u, texture_wrap v) const override;
		void use_texture_unit_zero() const override;
		void bind_texture(texture_handle texture) const override;

		vertex_buffer_handle create_vertex_buffer() const override;
		index_buffer_handle create_index_buffer() const override;
		// An empty layout is for gl_VertexID draws. Defining attributes binds the layout and buffer.
		vertex_layout_handle create_vertex_layout(vertex_buffer_handle buffer = {}, std::size_t stride = 0,
			std::span<const vertex_attribute> attributes = {}) override;
		void destroy_vertex_buffer(vertex_buffer_handle buffer) const override;
		void destroy_index_buffer(index_buffer_handle buffer) const override;
		void destroy_vertex_layout(vertex_layout_handle layout) override;
		void bind_vertex_buffer(vertex_buffer_handle buffer) const override;
		void bind_index_buffer(index_buffer_handle buffer) const override;
		void bind_vertex_layout(vertex_layout_handle layout) override;

		// Uploads use the current binding. In GL the index binding belongs to the active layout.
		void set_vertex_data(std::span<const std::byte> bytes, buffer_usage usage) const override;
		void override_vertex_range(std::size_t offset, std::span<const std::byte> bytes, bool restore) const override;
		void stream_indices(std::span<const std::uint32_t> indices) const override;
		void draw_indexed_triangles(std::size_t first_index, int count) const override;

		// Collects completed samples without waiting, then starts a new sample if a slot is free.
		std::chrono::nanoseconds begin_gpu_timer() override;
		void end_gpu_timer() override;

	private:
		void resize_scene_target(drawable_extent size, int requested);
		void destroy_scene_target();
		void apply_blend(pipeline_blend blend, blend_submission mode);
		void set_alpha_to_coverage(bool enabled);
		void prepare_level_uniforms(GLuint program);
		struct level_uniforms
		{
			GLint additive = -1;
			GLint alpha_cut = -1;
			GLint alpha_to_coverage = -1;
			GLint angular_sky = -1;
			GLint camera = -1;
			GLint camera_forward = -1;
			GLint edge_clamp = -1;
			GLint falls = -1;
			GLint falls_second = -1;
			GLint mist_color = -1, mist = -1, mist_min = -1, mist_max = -1;
			GLint beam_info = -1, beam_color = -1, beam_a = -1, beam_b = -1;
			GLint fog = -1;
			GLint fog_color = -1;
			GLint fog_infinite = -1;
			GLint fog_model = -1;
			GLint lake = -1;
			GLint light_alpha = -1;
			GLint light_color = -1;
			GLint light_count = -1;
			GLint light_kind = -1;
			GLint light_range = -1;
			GLint light_vector = -1;
			GLint lighting = -1;
			GLint lightning = -1;
			GLint luminosity = -1;
			GLint material_ambient = -1;
			GLint material_diffuse = -1;
			GLint model = -1;
			GLint part_alpha = -1;
			GLint sharpen = -1;
			GLint sky_eye = -1;
			GLint sky_haze = -1;
			GLint sky_haze_color = -1;
			GLint star_floor = -1;
			GLint swirl = -1;
			GLint twinkle = -1;
			GLint uv_offset = -1;
			GLint view_projection = -1;
			GLint well = -1;
		};
		level_uniforms m_level_uniforms;
		bool m_level_coverage = false;

		struct shader_program
		{
			GLuint name = 0;
			GLint sampler = -1;
			GLint rect = -1;
			GLint extent = -1;
		};
		std::array<shader_program, std::size_t(shader_id::count)> m_shaders{};
		std::vector<pipeline_desc> m_pipelines;
		pipeline_handle m_bound_pipeline;
		shader_id m_bound_shader = shader_id::count;
		vertex_layout_handle m_bound_layout;
		// These are GL's initial raster state. Frame and in-pass clears update the write masks.
		raster_state m_raster{.depth_write = true};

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
