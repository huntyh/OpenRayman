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

	enum class sky_mapping { mesh_uv, spherical };

	struct angular_sky_recipe
	{
		std::string_view level;
		const char* texture_path;
		float repeats_per_turn, drift;
		sky_mapping mapping;
		std::span<const std::size_t> sectors{}; // empty includes all sky geometry using this texture
		bool rises = false; // the clouds drift upward instead of turning about the viewer
	};

	inline constexpr char forest_clouds[] = "textures_foret/foret_sky_txy.gf";
	inline constexpr char beach_clouds[] = "textures_beach/beach_sky2_txy.gf";
	// Plum_00 also uses the tile on the red ceiling of a lit shaft (sector 44).
	inline constexpr std::size_t plum_00_skies[] = { 30, 31, 48 };
	inline constexpr angular_sky_recipe angular_sky_recipes[] = {
		// The menu's clouds rise from the bottom of the screen, as in the game (user, 2026-11-24).
		{ "Menu", forest_clouds, 10, 1.0f, sky_mapping::spherical, {}, true },
		{ "Astro_10", beach_clouds, 6, 1.0f, sky_mapping::spherical },
		{ "Astro_10", "textures_cinematique_rhop/vortex_sky2nzw_txy.gf", 8, 1.0f, sky_mapping::spherical },
		{ "Ball", forest_clouds, 8, 0.33f, sky_mapping::spherical },
		{ "Bast_09", beach_clouds, 6, 1.0f, sky_mapping::spherical },
		{ "Bast_10", beach_clouds, 6, 1.0f, sky_mapping::spherical },
		{ "Batam_10", beach_clouds, 6, 0.6f, sky_mapping::spherical },
		{ "Batam_20", beach_clouds, 6, 0.6f, sky_mapping::spherical },
		{ "Boat01", beach_clouds, 8, 0.33f, sky_mapping::spherical },
		{ "Boat02", beach_clouds, 8, 0.2f, sky_mapping::spherical },
		// Earth_20 uses the tile in small interior openings. Ly_20's cloud layer is valley fog.
		{ "Earth_20", beach_clouds, 0, 1.0f, sky_mapping::mesh_uv },
		{ "Ly_20", "textures_background/nuages_txy_aaa.gf", 0, 1.0f, sky_mapping::mesh_uv },
		// Not Jail_10: its lightning cards are drawn to match the storm clouds as authored, and the
		// remapped clouds no longer lined up with them (user, 2026-11-24).
		{ "Jail_20", beach_clouds, 6, 1.0f, sky_mapping::spherical },
		{ "Learn_10", forest_clouds, 8, 1.0f, sky_mapping::spherical },
		{ "Learn_30", beach_clouds, 8, 1.0f, sky_mapping::spherical },
		{ "Learn_31", beach_clouds, 6, 1.0f, sky_mapping::spherical },
		{ "Learn_40", forest_clouds, 8, 0.33f, sky_mapping::spherical },
		{ "Learn_60", forest_clouds, 8, 0.6f, sky_mapping::spherical },
		{ "Mapmonde", beach_clouds, 8, 0.6f, sky_mapping::spherical },
		{ "Mine_10", beach_clouds, 8, 1.0f, sky_mapping::spherical },
		{ "Nave_10", beach_clouds, 6, 1.0f, sky_mapping::spherical },
		{ "Plum_00", forest_clouds, 8, 1.0f, sky_mapping::spherical, plum_00_skies },
		{ "Plum_10", forest_clouds, 8, 1.0f, sky_mapping::spherical },
		{ "Rhop_10", beach_clouds, 8, 0.2f, sky_mapping::spherical },
		{ "Rodeo_10", beach_clouds, 6, 1.0f, sky_mapping::spherical },
		{ "Rodeo_60", beach_clouds, 6, 1.0f, sky_mapping::spherical },
		{ "Rodeo_60", forest_clouds, 8, 1.0f, sky_mapping::spherical },
		{ "Vulca_20", beach_clouds, 6, 1.0f, sky_mapping::spherical },
		{ "Water_10", beach_clouds, 8, 1.0f, sky_mapping::spherical },
		{ "Whale_00", beach_clouds, 6, 1.0f, sky_mapping::spherical },
		{ "Whale_05", beach_clouds, 6, 1.0f, sky_mapping::spherical },
		{ "Whale_10", beach_clouds, 6, 1.0f, sky_mapping::spherical },
		{ "ile_10", forest_clouds, 8, 0.6f, sky_mapping::spherical },
	};
}
