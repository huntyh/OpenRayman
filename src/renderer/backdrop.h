#pragma once

#include <openrayman/geometry.h>

#include <span>
#include <string_view>

namespace openrayman
{
	// Renderer improvements, selected explicitly per level. These are not asset flags.
	struct backdrop_recipe
	{
		std::string_view level;
		std::span<const std::size_t> sectors, skies;
		vec3 anchor;
		float parallax;
	};

	inline constexpr std::size_t jail_10_backdrop[] = { 7 }, jail_10_skies[] = { 2, 3, 4 };
	inline constexpr std::size_t jail_20_backdrop[] = { 0 };
	inline constexpr backdrop_recipe backdrop_recipes[] = {
		{ "Jail_10", jail_10_backdrop, jail_10_skies, { -101.584f, 139.372f, 541.117f }, 0.1f },
		// Sector 0 contains only the sky shell and distant valley cards. The chute,
		// its exit and all actors remain in the normal pass.
		{ "Jail_20", jail_20_backdrop, {}, { 393.22f, 321.303f, 275.931f }, 0.1f },
	};

	struct angular_sky_recipe
	{
		std::string_view level;
		const char* texture_path;
		float repeats_per_turn, drift;
	};

	inline constexpr angular_sky_recipe menu_sky = {
		"Menu", "textures_foret/foret_sky_txy.gf", 10.0f, 0.5f, // drift 2.5x the first try: a wild storm over the abyss (huntyh, 2026-11-24)
	};
}
