// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#pragma once

#if OPENRAYMAN_VULKAN
#include <renderer/render_handles.h>
#include <vulkan/vulkan.h>
#include <algorithm>
#include <optional>

namespace openrayman::vulkan
{
	inline VkPresentModeKHR choose_present_mode(vsync_mode vsync, std::span<const VkPresentModeKHR> modes)
	{
		const auto requested = vsync == vsync_mode::off ? VK_PRESENT_MODE_IMMEDIATE_KHR :
			vsync == vsync_mode::on ? VK_PRESENT_MODE_FIFO_RELAXED_KHR : VK_PRESENT_MODE_FIFO_KHR;
		return std::ranges::find(modes, requested) != modes.end() ? requested : VK_PRESENT_MODE_FIFO_KHR;
	}

	struct colour_target
	{
		VkFormat surface;
		VkFormat attachment;
		VkImageUsageFlags swap_usage;

		bool intermediate() const { return swap_usage == VK_IMAGE_USAGE_TRANSFER_DST_BIT; }
	};

	inline std::optional<colour_target> choose_colour_target(std::span<const VkSurfaceFormatKHR> formats,
		VkImageUsageFlags supported)
	{
		constexpr auto direct = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
		constexpr auto copy = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
		const auto offers = [&](VkFormat format) {
			return std::ranges::any_of(formats, [&](const auto& entry) {
				return entry.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR &&
					(entry.format == format || entry.format == VK_FORMAT_UNDEFINED);
			});
		};
		for(const auto format : {VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM})
		{
			if(offers(format) && (supported & direct) == direct) return colour_target{format, format, direct};
			if(offers(format) && (supported & copy)) return colour_target{format, format, copy};
		}
		// A raw copy to a same-size sRGB format preserves the already composed SDR bytes.
		if(supported & copy)
		{
			if(offers(VK_FORMAT_B8G8R8A8_SRGB))
				return colour_target{VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_B8G8R8A8_UNORM, copy};
			if(offers(VK_FORMAT_R8G8B8A8_SRGB))
				return colour_target{VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_R8G8B8A8_UNORM, copy};
		}
		return std::nullopt;
	}

	// The surface format for real HDR output: scRGB (float, linear light) or else HDR10. Offered only
	// with VK_EXT_swapchain_colorspace, by drivers on systems that can show it.
	inline std::optional<VkSurfaceFormatKHR> choose_hdr_target(std::span<const VkSurfaceFormatKHR> formats,
		VkImageUsageFlags supported)
	{
		if(!(supported & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)) return std::nullopt;
		for(const auto wanted : {VkSurfaceFormatKHR{VK_FORMAT_R16G16B16A16_SFLOAT, VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT},
			VkSurfaceFormatKHR{VK_FORMAT_A2B10G10R10_UNORM_PACK32, VK_COLOR_SPACE_HDR10_ST2084_EXT},
			VkSurfaceFormatKHR{VK_FORMAT_A2R10G10B10_UNORM_PACK32, VK_COLOR_SPACE_HDR10_ST2084_EXT}})
			if(std::ranges::any_of(formats, [&](const auto& entry) {
				return entry.format == wanted.format && entry.colorSpace == wanted.colorSpace;
			}))
				return wanted;
		return std::nullopt;
	}
}
#endif
