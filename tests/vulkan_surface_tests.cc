// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#include <renderer/gamescope.h>
#include <renderer/vulkan_surface.h>
#include <doctest/doctest.h>
#include <array>

using namespace openrayman;

TEST_CASE("Vulkan present modes follow the vsync setting")
{
	constexpr std::array modes = {VK_PRESENT_MODE_MAILBOX_KHR, VK_PRESENT_MODE_FIFO_KHR,
		VK_PRESENT_MODE_FIFO_RELAXED_KHR, VK_PRESENT_MODE_IMMEDIATE_KHR};
	CHECK(vulkan::choose_present_mode(vsync_mode::strict, modes) == VK_PRESENT_MODE_FIFO_KHR);
	CHECK(vulkan::choose_present_mode(vsync_mode::on, modes) == VK_PRESENT_MODE_FIFO_RELAXED_KHR);
	CHECK(vulkan::choose_present_mode(vsync_mode::off, modes) == VK_PRESENT_MODE_IMMEDIATE_KHR);
	constexpr std::array fallback = {VK_PRESENT_MODE_MAILBOX_KHR, VK_PRESENT_MODE_FIFO_KHR};
	CHECK(vulkan::choose_present_mode(vsync_mode::on, fallback) == VK_PRESENT_MODE_FIFO_KHR);
	CHECK(vulkan::choose_present_mode(vsync_mode::off, fallback) == VK_PRESENT_MODE_FIFO_KHR);
}

TEST_CASE("Vulkan surface selection preserves UNORM composition and readback")
{
	constexpr auto nonlinear = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
	constexpr std::array formats = {VkSurfaceFormatKHR{VK_FORMAT_B8G8R8A8_SRGB, nonlinear},
		VkSurfaceFormatKHR{VK_FORMAT_R8G8B8A8_UNORM, nonlinear}};
	constexpr auto colour = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
	const auto direct = vulkan::choose_colour_target(formats, colour | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
	REQUIRE(direct);
	CHECK(direct->surface == VK_FORMAT_R8G8B8A8_UNORM);
	CHECK(direct->attachment == direct->surface);
	CHECK_FALSE(direct->intermediate());

	const auto copy = vulkan::choose_colour_target(formats, colour | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
	REQUIRE(copy);
	CHECK(copy->surface == VK_FORMAT_R8G8B8A8_UNORM);
	CHECK(copy->intermediate());
	CHECK_FALSE(vulkan::choose_colour_target(formats, colour));

	const auto srgb = vulkan::choose_colour_target(std::span(formats).first(1), VK_IMAGE_USAGE_TRANSFER_DST_BIT);
	REQUIRE(srgb);
	CHECK(srgb->surface == VK_FORMAT_B8G8R8A8_SRGB);
	CHECK(srgb->attachment == VK_FORMAT_B8G8R8A8_UNORM);
	CHECK(srgb->intermediate());
	CHECK_FALSE(vulkan::choose_colour_target(std::span(formats).first(1), colour | VK_IMAGE_USAGE_TRANSFER_SRC_BIT));

	constexpr std::array any = {VkSurfaceFormatKHR{VK_FORMAT_UNDEFINED, nonlinear}};
	const auto undefined = vulkan::choose_colour_target(any, colour | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
	REQUIRE(undefined);
	CHECK(undefined->surface == VK_FORMAT_B8G8R8A8_UNORM);
}

TEST_CASE("Vulkan HDR surface selection prefers scRGB and needs a colour attachment")
{
	constexpr auto colour = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
	constexpr std::array formats = {VkSurfaceFormatKHR{VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR},
		VkSurfaceFormatKHR{VK_FORMAT_A2B10G10R10_UNORM_PACK32, VK_COLOR_SPACE_HDR10_ST2084_EXT},
		VkSurfaceFormatKHR{VK_FORMAT_R16G16B16A16_SFLOAT, VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT}};
	const auto best = vulkan::choose_hdr_target(formats, colour);
	REQUIRE(best);
	CHECK(best->format == VK_FORMAT_R16G16B16A16_SFLOAT);
	const auto hdr10 = vulkan::choose_hdr_target(std::span(formats).first(2), colour);
	REQUIRE(hdr10);
	CHECK(hdr10->colorSpace == VK_COLOR_SPACE_HDR10_ST2084_EXT);
	CHECK_FALSE(vulkan::choose_hdr_target(std::span(formats).first(1), colour));
	CHECK_FALSE(vulkan::choose_hdr_target(formats, VK_IMAGE_USAGE_TRANSFER_DST_BIT));
}

TEST_CASE("gamescope's white level is read from the bits of its X property")
{
	// The user's TV: Steam's brightness setting at 336 nits.
	CHECK(gamescope::nits_from_property(1135090074ul).value_or(0) == doctest::Approx(336.2f));
	CHECK_FALSE(gamescope::nits_from_property(0));
	CHECK_FALSE(gamescope::nits_from_property(0x7FC00000ul)); // not a number
}
