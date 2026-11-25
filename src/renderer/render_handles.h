// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#pragma once

#include <compare>
#include <cstddef>
#include <cstdint>
#include <span>

namespace openrayman
{
	enum class vsync_mode { on, strict, off };
	const char* vsync_name(vsync_mode mode);

	class gl_device;
#if defined(OPENRAYMAN_VULKAN) && OPENRAYMAN_VULKAN
	class vulkan_device;
#endif

	// Context-local references. Only the device can create or destroy the underlying resource.
	template<class Tag>
	class render_handle
	{
	public:
		constexpr render_handle() = default;
		constexpr explicit operator bool() const { return m_name != 0; }
		constexpr auto operator<=>(const render_handle&) const = default;

	private:
		friend class gl_device;
#if defined(OPENRAYMAN_VULKAN) && OPENRAYMAN_VULKAN
		friend class vulkan_device;
#endif
		constexpr explicit render_handle(std::uint32_t name) : m_name(name) {}
		std::uint32_t m_name = 0;
	};

	using texture_handle = render_handle<struct texture_tag>;
	using vertex_buffer_handle = render_handle<struct vertex_buffer_tag>;
	using index_buffer_handle = render_handle<struct index_buffer_tag>;
	using vertex_layout_handle = render_handle<struct vertex_layout_tag>;
	using pipeline_handle = render_handle<struct pipeline_tag>;

	enum class texture_wrap { clamp_to_edge, repeat, mirrored_repeat };
	enum class texture_min_filter { linear, trilinear };
	enum class texture_mag_filter { nearest, linear };

	struct texture_sampler
	{
		texture_min_filter min = texture_min_filter::linear;
		texture_mag_filter mag = texture_mag_filter::nearest;
		texture_wrap u = texture_wrap::clamp_to_edge;
		texture_wrap v = texture_wrap::clamp_to_edge;
		bool anisotropic = false;
	};

	struct rgba8_image
	{
		std::uint32_t width, height;
		std::span<const std::uint8_t> pixels; // rows ordered top to bottom
	};

	// All current layouts use interleaved floats.
	struct vertex_attribute
	{
		unsigned location;
		int components;
		std::size_t offset;
	};

	enum class buffer_usage { static_draw, stream_draw };
	enum class primitive { triangles, triangle_strip };

	enum class shader_id { browser, profiler, loading, dialog, level, count };
	enum class pipeline_blend { opaque, alpha, additive, lightning, count };
	enum class pipeline_cull { none, keep_ccw, keep_cw, count };
	enum class depth_compare { disabled, less, equal };

	struct raster_state
	{
		pipeline_blend blend = pipeline_blend::opaque;
		pipeline_cull cull = pipeline_cull::none;
		depth_compare depth = depth_compare::disabled;
		bool depth_write = false;
		bool colour_write = true;
		bool alpha_to_coverage = false;
		// GL polygon offset factor and units. Both zero disables depth bias.
		float depth_slope_bias = 0.0f, depth_constant_bias = 0.0f;
		bool operator==(const raster_state&) const = default;
	};

	struct pipeline_desc
	{
		shader_id shader;
		vertex_layout_handle layout;
		primitive topology;
		raster_state raster;
		bool operator==(const pipeline_desc&) const = default;
	};

	// Repeat the original blend submissions at pass or batch boundaries in the uncached path.
	enum class blend_submission { changed, pass, batch };
}
