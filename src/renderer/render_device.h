// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#pragma once

#include <renderer/render_handles.h>
#include <SDL3/SDL_video.h>
#include <glm/glm.hpp>
#include <chrono>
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

	// Shared frame and 2D drawing operations. Level submission still uses gl_device.
	class render_device
	{
	public:
		virtual ~render_device() = default;
		virtual SDL_Window* window() const = 0;
		virtual void set_vsync(vsync_mode mode) const = 0;
		virtual void prepare_shader(shader_id shader) = 0;
		virtual void use_shader(shader_id shader) = 0;
		virtual pipeline_handle create_pipeline(const pipeline_desc& desc) = 0;
		virtual void bind_pipeline(pipeline_handle pipeline, blend_submission blend = blend_submission::changed) = 0;
		virtual void set_quad_rect(const glm::vec4& clip_rect) const = 0;
		virtual void set_loading_extent(const glm::vec2& size) const = 0;
		virtual void set_dialog_sampler() const = 0;
		virtual void draw(int first_vertex, int count) const = 0;
		virtual drawable_extent drawable_size() const = 0;
		virtual drawable_extent begin_frame(int scene_samples) = 0;
		virtual void resolve_scene() = 0;
		virtual void clear_frame(float red, float green, float blue) = 0;
		virtual void clear_colour_rect(int x, int y, int width, int height, float red, float green, float blue) = 0;
		virtual SDL_Surface* read_rgba8(drawable_extent size) const = 0;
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
		virtual std::chrono::nanoseconds begin_gpu_timer() = 0;
		virtual void end_gpu_timer() = 0;
	};
}
