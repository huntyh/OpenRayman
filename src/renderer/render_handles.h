// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#pragma once

#include <compare>
#include <cstddef>
#include <cstdint>
#include <span>

namespace openrayman
{
	class gl_device;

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
		constexpr explicit render_handle(std::uint32_t name) : m_name(name) {}
		std::uint32_t m_name = 0;
	};

	using texture_handle = render_handle<struct texture_tag>;
	using vertex_buffer_handle = render_handle<struct vertex_buffer_tag>;
	using index_buffer_handle = render_handle<struct index_buffer_tag>;
	using vertex_layout_handle = render_handle<struct vertex_layout_tag>;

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
}
