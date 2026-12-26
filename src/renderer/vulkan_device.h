// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#pragma once

#if OPENRAYMAN_VULKAN
#include <renderer/render_device.h>
#include <memory>

namespace openrayman
{
	class vulkan_device final : public render_device
	{
	public:
		vulkan_device();
		~vulkan_device() override;
		void open(const char* title, int width, int height, vsync_mode mode);

		SDL_Window* window() const override;
		void set_vsync(vsync_mode mode) const override;
		void prepare_shader(shader_id shader) override;
		void use_shader(shader_id) override {}
		pipeline_handle create_pipeline(const pipeline_desc& desc) override;
		void bind_pipeline(pipeline_handle pipeline, blend_submission blend = blend_submission::changed) override;
		void set_quad_rect(const glm::vec4& clip_rect) const override;
		void set_loading_extent(const glm::vec2& size) const override;
		void set_dialog_sampler() const override {}
		void draw(int first_vertex, int count) const override;
		drawable_extent drawable_size() const override;
		drawable_extent begin_frame(std::optional<int> scene_samples) override;
		void resolve_scene() override;
		void clear_frame(float red, float green, float blue) override;
		void clear_colour_rect(int x, int y, int width, int height, float red, float green, float blue) override;
		SDL_Surface* read_rgba8(drawable_extent size, int shrink = 1) const override;
		void present() const override;
		texture_handle create_texture(rgba8_image base, texture_sampler sampler = {},
			std::span<const rgba8_image> mips = {}) const override;
		void destroy_texture(texture_handle texture) const override;
		void use_texture_unit_zero() const override {}
		void bind_texture(texture_handle texture) const override;
		vertex_buffer_handle create_vertex_buffer() const override;
		vertex_layout_handle create_vertex_layout(vertex_buffer_handle buffer = {}, std::size_t stride = 0,
			std::span<const vertex_attribute> attributes = {}) override;
		void destroy_vertex_buffer(vertex_buffer_handle buffer) const override;
		void destroy_vertex_layout(vertex_layout_handle layout) override;
		void bind_vertex_buffer(vertex_buffer_handle buffer) const override;
		void bind_vertex_layout(vertex_layout_handle) override {}
		void set_vertex_data(std::span<const std::byte> bytes, buffer_usage usage) const override;
		void apply_pipeline_blend(pipeline_handle) override {}
		bool multisampled_scene() const override;
		void clear_depth() override;
		void set_texture_wrap(texture_handle texture, texture_wrap u, texture_wrap v) const override;
		index_buffer_handle create_index_buffer() const override;
		void destroy_index_buffer(index_buffer_handle buffer) const override;
		void bind_index_buffer(index_buffer_handle buffer) const override;
		void override_vertex_range(std::size_t offset, std::span<const std::byte> bytes, bool restore) const override;
		void stream_indices(std::span<const std::uint32_t> indices) const override;
		void draw_indexed_triangles(std::size_t first_index, int count) const override;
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
		void set_scene_hdr(bool on) const override;
		void set_hdr_output(bool on) const override;
		void set_hdr_colours(float strength) const override;
		bool hdr_output_available() const override;
		void set_level_uv_offset(const glm::vec2& value) const override;
		void set_level_view_projection(const glm::mat4& value) const override;
		void set_level_well(const glm::vec4& value) const override;
		void set_level_lights(const level_light_parameters& lights) const override;
		std::chrono::nanoseconds begin_gpu_timer() override;
		void end_gpu_timer() override;

	private:
		struct state;
		std::unique_ptr<state> m;
	};
}
#endif
