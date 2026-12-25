// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#include <camera.h>

#include <doctest/doctest.h>

TEST_CASE("the view turns evenly far from the origin")
{
	// Rodeo_40 lies 18000 units out: looking at eye + forward rounded the direction there, and the
	// picture shook as the camera turned (user, 2026-12-26).
	const glm::vec3 eye(-1678.1f, -18211.3f, -8045.5f);
	for(int i = 0; i < 100; ++i)
	{
		const float yaw = -2.97f + float(i) * 0.00035f;
		const glm::vec3 forward = glm::normalize(glm::vec3(glm::cos(yaw), glm::sin(yaw), -0.024f));
		const glm::mat4 view = openrayman::view_from(eye, forward, glm::vec3(0, 0, 1));
		const glm::vec3 seen(-view[0][2], -view[1][2], -view[2][2]);
		CHECK(glm::length(seen - forward) < 1e-5f); // a pixel at 1440p is 7e-4
		CHECK(glm::length(glm::vec3(view * glm::vec4(eye, 1.0f))) < 0.01f);
	}
}
