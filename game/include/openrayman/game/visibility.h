// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#pragma once

#include <openrayman/geometry.h>

#include <array>
#include <cstdint>

namespace openrayman::game
{
	class interpreter;

	struct visibility_plane
	{
		vec3 normal;
		float offset;
	};

	// Inward-facing left, right, bottom, top and near planes, in world space.
	using visibility_frustum = std::array<visibility_plane, 5>;

	// The depth plane passes through the eye with a unit normal pointing forward.
	void update_visibility(interpreter& vm, const visibility_frustum& frustum, const visibility_plane& depth);
	void update_camera_visibility(interpreter& vm, std::uint32_t camera, float aspect);
}
