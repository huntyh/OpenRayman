#pragma once

#include <openrayman/geometry.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <string_view>

namespace openrayman
{
	// Visual improvements: the portals that spin in the eyes of the dream keeper's skull, and mirrored
	// in Rayman's, are flat cards standing partly inside the heads (Ski_10 actor 67, object 21), so the
	// heads cut into them. They're drawn this much closer to the camera along the line of sight, the
	// same size on the screen: in front of their own head, still behind what stands before it
	// (user, 2026-12-26). 0 for any other part. The same object, over a hundred times larger, is the
	// portal of the scene itself: that one stays where it is.
	inline float eye_portal_pull(std::string_view level, std::size_t node, std::size_t object, float scale)
	{
		const auto same = [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); };
		if(!std::ranges::equal(level, std::string_view("Ski_10"), same) || node != 67 || object != 21 || scale > 2.0f)
			return 0.0f;
		return scale > 0.4f ? 0.6f : 0.3f; // the skull's; Rayman's
	}

	// How much a card at `at` shrinks towards the eye point to come `pull` closer. 1 (not at all) seen
	// from behind, so it never shows through the back of the head: its front looks along its own -Y.
	inline float pulled_scale(const vec3& at, const vec3& y_axis, const vec3& eye, float pull)
	{
		const float x = eye[0] - at[0], y = eye[1] - at[1], z = eye[2] - at[2];
		const float distance = std::sqrt(x * x + y * y + z * z);
		if(pull <= 0.0f || distance < 1e-4f || x * y_axis[0] + y * y_axis[1] + z * y_axis[2] >= 0.0f)
			return 1.0f;
		return std::max(0.5f, 1.0f - pull / distance);
	}
}
