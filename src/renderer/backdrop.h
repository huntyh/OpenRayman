#pragma once

#include <openrayman/geometry.h>

#include <optional>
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
		// The clouds' own speed as a part of the game's, the haze at the horizon, and the lowest height
		// the sky follows the eye down to (the anchor's own height when unset).
		float sky_drift = 0.07f, sky_haze = 0.3f;
		std::optional<float> sky_floor{};
	};

	inline constexpr std::size_t jail_10_backdrop[] = { 7 }, jail_10_skies[] = { 2, 3, 4 };
	inline constexpr std::size_t jail_20_backdrop[] = { 0 };
	// Sector 3 is the same mountain/valley panorama as Jail_10's sector 7 (mount1-4_nz,
	// vallee_*; 48 triangles, scaled 0.4). Anchor: where the ship cutscene's camera starts.
	// Sector 2 is the cloud shell, 17 to 80 units above that camera: it came closer as the camera moved
	// and, drawn with the world, covered the mountains' tops (user, 2026-12-24).
	inline constexpr std::size_t batam_10_backdrop[] = { 3 }, batam_10_skies[] = { 2 };
	// Sector 21 is one bowl of mountain and valley pictures (mount1/2/4_nz, vallee_*; 20 triangles)
	// round the finish, its rim 45 units from it: flat pictures sliding past (user, 2026-12-25). It is
	// seen from sectors 10 and 11 only. Anchor: the finish
	// itself; any further back, the bowl's rim no longer reaches behind the leaves.
	inline constexpr std::size_t ly_10_backdrop[] = { 21 };
	inline constexpr backdrop_recipe backdrop_recipes[] = {
		{ "Jail_10", jail_10_backdrop, jail_10_skies, { -101.584f, 139.372f, 541.117f }, 0.1f, 0.07f, 0.3f, 350.0f }, // the sea shell lies below 383, the ship's above 483
		// Sector 0 contains only the sky shell and distant valley cards. The chute,
		// its exit and all actors remain in the normal pass.
		{ "Jail_20", jail_20_backdrop, {}, { 393.22f, 321.303f, 275.931f }, 0.1f },
		{ "Batam_10", batam_10_backdrop, batam_10_skies, { -13.236f, -73.517f, 136.352f }, 0.02f, 1.0f, 0.0f },
		{ "Ly_10", ly_10_backdrop, {}, { -5264.5f, -8558.2f, -8288.6f }, 0.02f },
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
	inline constexpr angular_sky_recipe angular_sky_recipes[] = {
		// The menu's clouds rise from the bottom of the screen, as in the game (user, 2026-11-24).
		{ "Menu", forest_clouds, 10, 1.0f, sky_mapping::spherical, {}, true },
		// The levels keep their authored skies (user, 2026-12-05): in the game their clouds pan
		// from left to right across the sky mesh; the spherical mapping (card 174, 995c557) made
		// them swirl about the viewer like the menu's and changed how the levels look. The
		// per-level entries and the survey are in that commit and docs/formats/geometry.md.
	};
}
