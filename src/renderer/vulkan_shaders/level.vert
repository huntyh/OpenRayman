// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#version 450
#extension GL_GOOGLE_include_directive : require
#include "level_parameters.glsl"
#include "coordinates.glsl"

// Keep the shading calculations in sync with the level shader in gl_shaders.cc.
layout(location = 0) in vec3 a_position;
layout(location = 1) in vec2 a_uv;
layout(location = 2) in vec3 a_normal;
layout(location = 3) in vec4 a_uv_bounds;
layout(location = 4) in vec4 a_color; // the game's lights summed, worked out at load (static geometry)
layout(location = 5) in vec4 a_cull;  // xyz: the object's bounding-sphere centre; w 1 when known
// 0: a soft stand-in light from above. 1: the game's lights, from a_color. 2: the game's
// lights, from the u_light_* list below (actors, which move between lights). 3: unlit.
// The game's luminosity setting, as an offset from its middle (0.5): it brightens surfaces
// and strengthens the lights on them.
vec4 lit(vec4 sum)
{
	// As the game turns light into vertex colours: doubled, then clamped, so a surface is
	// fully lit at half and never brighter than its texture.
	vec3 color = clamp(2.0 * (u_luminosity + u_material_ambient.rgb + sum.rgb * (u_luminosity + u_material_diffuse.rgb)), 0.0, 1.0);
	// Lights also make surfaces more or less see-through (water, the waterfall's edges).
	float alpha = clamp(2.0 * (u_material_ambient.a + sum.a * u_material_diffuse.a), 0.0, 1.0);
	return vec4(color, alpha);
}
layout(location = 0) out vec2 v_uv;
layout(location = 1) out vec3 v_local_position;
layout(location = 2) out vec3 v_world_position;
layout(location = 3) flat out vec4 v_uv_bounds;
layout(location = 4) out vec4 v_light;
layout(location = 5) out float v_distance;
layout(location = 6) out vec3 v_sky_direction;
layout(location = 7) flat out float v_culled;
void main()
{
	vec4 world = u_model * vec4(a_position, 1.0);
	vec3 normal = mat3(u_model) * a_normal;
	normal = dot(normal, normal) > 1e-12 ? normalize(normal) : vec3(0.0); // a zero normal: no N.L light, not NaN
	if(u_lighting == 3)
		v_light = vec4(1.0);
	else if(u_lighting == 4)
		v_light = u_material_diffuse;
	else if(u_lighting == 5)
		v_light = a_color; // as given: particle tints, collision overlay and backdrop
	else if(u_lighting == 1)
		v_light = lit(a_color);
	else if(u_lighting == 2)
	{
		vec4 sum = a_color; // saved vertex colours initialize the light sum (0x42AAE0)
		for(int i = 0; i < u_light_count; i++)
		{
			float strength = 1.0;
			if(u_light_kind[i] == 1)
				strength = max(0.0, -dot(normal, u_light_vector[i]));
			else if(u_light_kind[i] >= 2)
			{
				vec3 to = u_light_vector[i] - world.xyz;
				float d = length(to);
				vec2 range = u_light_range[i];
				vec2 range2 = range * range;
				float falloff = d <= range.x || range2.y <= range2.x ? 1.0 : clamp((range2.y - d * d) / (range2.y - range2.x), 0.0, 1.0);
				strength = falloff * (d > 1e-5 && u_light_kind[i] == 2 ? max(0.0, dot(normal, to / d)) : 1.0);
			}
			sum += u_light_color[i] * strength;
		}
		v_light = lit(sum);
	}
	else
	{
		// Stand-in lighting, to compare with: a soft light from above, so shapes are readable.
		vec3 sun = normalize(vec3(0.3, 0.2, 0.9));
		v_light = vec4(vec3(0.6 + 0.4 * abs(dot(normal, sun))), 1.0);
	}
	v_uv = a_uv;
	v_local_position = a_position;
	v_world_position = world.xyz;
	v_uv_bounds = a_uv_bounds;
	vec3 fog_world = (u_fog_model * world).xyz;
	v_distance = dot(fog_world - u_camera, u_camera_forward);
	// The eye taken off the model's place first: what is left is small, and exact.
	v_sky_direction = mat3(u_model) * a_position + (u_model[3].xyz - u_sky_eye);
	// 0x42AF70: with a fog on, an object whose bounding-sphere centre lies at or past the
	// fog's infinite distance from the camera isn't drawn at all (straight-line distance).
	v_culled = 0.0;
	if(u_fog_infinite > 0.0 && a_cull.w > 0.5)
		v_culled = distance((u_fog_model * u_model * vec4(a_cull.xyz, 1.0)).xyz, u_camera) >= u_fog_infinite ? 1.0 : 0.0;
	// From the eye: some levels lie 18000 units out, where the rounding of the whole product is wider
	// than the gap between close surfaces, and they flickered (Rodeo_40; user, 2026-12-26).
	gl_Position = vulkan_clip(u_view_projection * vec4(v_sky_direction, 1.0));
}
