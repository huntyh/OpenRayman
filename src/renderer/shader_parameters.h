// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#pragma once

#include <array>
#include <glm/glm.hpp>

namespace openrayman
{
	enum class level_lighting { stand_in, scenery, actors, unlit, material_tint, vertex_colour };

	// The lights a part is drawn with, as the shader takes them.
	struct level_light_parameters
	{
		static constexpr int capacity = 8;
		int count = 0;
		std::array<int, capacity> kind{};
		std::array<glm::vec3, capacity> vector{};
		std::array<glm::vec4, capacity> color{};
		std::array<glm::vec2, capacity> range{};
		bool sharpen = false; // redraw stretched screen cut-outs crisply
	};
}
