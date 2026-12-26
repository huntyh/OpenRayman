// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#pragma once

#include <array>
#include <renderer/render_handles.h>
#include <renderer/shader_parameters.h>
#include <SDL3/SDL_video.h>
#include <glm/glm.hpp>
#include <chrono>
#include <optional>
#include <stdexcept>

struct SDL_Surface;

namespace openrayman
{
	struct drawable_extent
	{
		int width = 0, height = 0;
	};

	class render_device_error : public std::runtime_error
	{
		using std::runtime_error::runtime_error;
	};

	// Shared frame, 2D and level submission operations.
	class render_device
	{
	public:
		virtual ~render_device() = default;
		virtual SDL_Window* window() const = 0;
		virtual void set_vsync(vsync_mode mode) const = 0;
		// Vulkan only: draw the level into a float scene and tone-map it (bright glows get a soft
		// shoulder instead of clipping). Follows Visual improvements; OPENRAYMAN_HDR=0/1 overrides it.
		virtual void set_scene_hdr(bool) const {}
		// Vulkan only: real HDR output, where Windows has HDR on for the window's screen. White level
		// and peak come from Windows' own calibration. OPENRAYMAN_HDR_OUTPUT=0/1 overrides it.
		virtual void set_hdr_output(bool) const {}
		// Colour strength of HDR output: 1 as it is, more is more colourful.
		virtual void set_hdr_colours(float) const {}
		virtual bool hdr_output_available() const { return false; }
		virtual void prepare_shader(shader_id shader) = 0;
		virtual void use_shader(shader_id shader) = 0;
		virtual pipeline_handle create_pipeline(const pipeline_desc& desc) = 0;
		virtual void bind_pipeline(pipeline_handle pipeline, blend_submission blend = blend_submission::changed) = 0;
		virtual void set_quad_rect(const glm::vec4& clip_rect) const = 0;
		virtual void set_loading_extent(const glm::vec2& size) const = 0;
		virtual void set_dialog_sampler() const = 0;
		virtual void draw(int first_vertex, int count) const = 0;
		virtual drawable_extent drawable_size() const = 0;
		// A level passes its requested sample count (0 for off). A 2D-only frame passes nullopt.
		virtual drawable_extent begin_frame(std::optional<int> scene_samples) = 0;
		virtual void resolve_scene() = 0;
		virtual void clear_frame(float red, float green, float blue) = 0;
		virtual void clear_colour_rect(int x, int y, int width, int height, float red, float green, float blue) = 0;
		// shrink > 1 asks for a smaller picture (size / shrink). A backend may return the full size
		// instead; Vulkan scales on the GPU so the read stays small (Shift+F10's pictures).
		virtual SDL_Surface* read_rgba8(drawable_extent size, int shrink = 1) const = 0;
		virtual void present() const = 0;
		virtual texture_handle create_texture(rgba8_image base, texture_sampler sampler = {},
			std::span<const rgba8_image> mips = {}) const = 0;
		virtual void destroy_texture(texture_handle texture) const = 0;
		virtual void use_texture_unit_zero() const = 0;
		virtual void bind_texture(texture_handle texture) const = 0;
		virtual vertex_buffer_handle create_vertex_buffer() const = 0;
		virtual vertex_layout_handle create_vertex_layout(vertex_buffer_handle buffer = {}, std::size_t stride = 0,
			std::span<const vertex_attribute> attributes = {}) = 0;
		virtual void destroy_vertex_buffer(vertex_buffer_handle buffer) const = 0;
		virtual void destroy_vertex_layout(vertex_layout_handle layout) = 0;
		virtual void bind_vertex_buffer(vertex_buffer_handle buffer) const = 0;
		virtual void bind_vertex_layout(vertex_layout_handle layout) = 0;
		virtual void set_vertex_data(std::span<const std::byte> bytes, buffer_usage usage) const = 0;

		// A vertex override covers draws for one mesh. Restore passes the original bytes for GL.
		virtual void apply_pipeline_blend(pipeline_handle pipeline) = 0;
		virtual bool multisampled_scene() const = 0;
		virtual void clear_depth() = 0;
		virtual void set_texture_wrap(texture_handle texture, texture_wrap u, texture_wrap v) const = 0;
		virtual index_buffer_handle create_index_buffer() const = 0;
		virtual void destroy_index_buffer(index_buffer_handle buffer) const = 0;
		virtual void bind_index_buffer(index_buffer_handle buffer) const = 0;
		virtual void override_vertex_range(std::size_t offset, std::span<const std::byte> bytes, bool restore) const = 0;
		virtual void stream_indices(std::span<const std::uint32_t> indices) const = 0;
		virtual void draw_indexed_triangles(std::size_t first_index, int count) const = 0;

		virtual void set_level_additive(float value) const = 0;
		virtual void set_level_alpha_cut(float value) const = 0;
		virtual void set_level_angular_sky(float value) const = 0;
		virtual void set_level_camera(const glm::vec3& value) const = 0;
		virtual void set_level_camera_forward(const glm::vec3& value) const = 0;
		virtual void set_level_edge_clamp(float value) const = 0;
		virtual void set_level_falls(const glm::vec4& value) const = 0;
		// A second fall's foot for the same radial mapping (Learn_60's two tar falls): enabled, x, y.
		virtual void set_level_falls_second(const glm::vec4& value) const = 0;
		// Ours: colour, fog (near, far, cover near/far), box low corner + fade margin, high corner + enabled.
		// Ours: up to 8 lights, laser beams and Rayman's shots. info: count, -, -, the beams' strength; color: the
		// beams'. A beam runs from a to b; a shot is at a, its colour in b. a.w: falloff radius, b.w: reach,
		// negative for a shot.
		virtual void set_level_beams(const glm::vec4& info, const glm::vec4& color, const std::array<glm::vec4, 8>& a, const std::array<glm::vec4, 8>& b) const = 0;
		virtual void set_level_mist(const glm::vec4& color, const glm::vec4& fog, const glm::vec4& low, const glm::vec4& high) const = 0;
		virtual void set_level_fog(const glm::vec4& value) const = 0;
		virtual void set_level_fog_color(const glm::vec4& value) const = 0;
		virtual void set_level_fog_infinite(float value) const = 0;
		virtual void set_level_fog_model(const glm::mat4& value) const = 0;
		virtual void set_level_lake(const glm::vec2& value) const = 0;
		virtual void set_level_light_alpha(float value) const = 0;
		virtual void set_level_lighting(level_lighting value) const = 0;
		virtual void set_level_lightning(float value) const = 0;
		virtual void set_level_luminosity(float value) const = 0;
		virtual void set_level_material_ambient(const glm::vec4& value) const = 0;
		virtual void set_level_material_diffuse(const glm::vec4& value) const = 0;
		virtual void set_level_model(const glm::mat4& value) const = 0;
		virtual void set_level_part_alpha(float value) const = 0;
		virtual void set_level_sharpen(float value) const = 0;
		virtual void set_level_sky_eye(const glm::vec3& value) const = 0;
		virtual void set_level_sky_haze(float value) const = 0;
		virtual void set_level_sky_haze_color(const glm::vec3& value) const = 0;
		virtual void set_level_star_floor(const glm::vec2& value) const = 0;
		virtual void set_level_swirl(const glm::vec2& value) const = 0;
		virtual void set_level_twinkle(float value) const = 0;
		virtual void set_level_uv_offset(const glm::vec2& value) const = 0;
		// For positions relative to the sky eye (set_level_sky_eye): the two always change together.
		virtual void set_level_view_projection(const glm::mat4& value) const = 0;
		virtual void set_level_well(const glm::vec4& value) const = 0;
		virtual void set_level_lights(const level_light_parameters& lights) const = 0;

		virtual std::chrono::nanoseconds begin_gpu_timer() = 0;
		virtual void end_gpu_timer() = 0;
	};
}
