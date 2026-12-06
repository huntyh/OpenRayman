// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#pragma once

#include <renderer/shader_parameters.h>
#include <cstddef>
#include <cstdint>

namespace openrayman
{
	struct alignas(16) level_view_uniforms
	{
		alignas(16) glm::mat4 view_projection{};
		alignas(16) glm::vec4 camera{};
		alignas(16) glm::vec4 camera_forward{};
		alignas(16) glm::vec4 sky_eye{};
		alignas(4) float fog_infinite{};
		alignas(4) float luminosity{};
		std::array<float, 2> padding{};
		bool operator==(const level_view_uniforms&) const = default;
	};
	static_assert(offsetof(level_view_uniforms, view_projection) == 0);
	static_assert(offsetof(level_view_uniforms, camera) == 64);
	static_assert(offsetof(level_view_uniforms, camera_forward) == 80);
	static_assert(offsetof(level_view_uniforms, sky_eye) == 96);
	static_assert(offsetof(level_view_uniforms, fog_infinite) == 112);
	static_assert(offsetof(level_view_uniforms, luminosity) == 116);
	static_assert(sizeof(level_view_uniforms) == 128);

	struct alignas(16) level_draw_uniforms
	{
		alignas(16) glm::mat4 model{};
		alignas(16) glm::mat4 fog_model{};
		// std140 rounds scalar and vector arrays up to a 16-byte element stride.
		alignas(16) std::array<glm::ivec4, level_light_parameters::capacity> light_kind{};
		alignas(16) glm::vec4 material_ambient{};
		alignas(16) glm::vec4 material_diffuse{};
		alignas(16) std::array<glm::vec4, level_light_parameters::capacity> light_vector{};
		alignas(16) std::array<glm::vec4, level_light_parameters::capacity> light_color{};
		alignas(16) std::array<glm::vec4, level_light_parameters::capacity> light_range{};
		alignas(16) glm::vec4 sky_haze_color{};
		alignas(16) glm::vec4 well{};
		alignas(16) glm::vec4 falls{};
		alignas(16) glm::vec4 fog_color{};
		alignas(16) glm::vec4 fog{};
		alignas(8) glm::vec2 uv_offset{};
		alignas(8) glm::vec2 lake{};
		alignas(8) glm::vec2 star_floor{};
		alignas(8) glm::vec2 swirl{};
		alignas(4) std::int32_t lighting{};
		alignas(4) std::int32_t light_count{};
		alignas(4) float alpha_cut{};
		alignas(4) std::int32_t alpha_to_coverage{};
		alignas(4) float edge_clamp{};
		alignas(4) float lightning{};
		alignas(4) float sky_haze{};
		alignas(4) float angular_sky{};
		alignas(4) float twinkle{};
		alignas(4) float additive{};
		alignas(4) float light_alpha{};
		alignas(4) float sharpen{};
		alignas(4) float part_alpha{};
		std::array<float, 3> padding{};
		// Ours: a green mist over a box of the level, fading out round it (docs/IMPROVEMENTS.md).
		alignas(16) glm::vec4 mist_color{};
		alignas(16) glm::vec4 mist{};     // near, far, cover at near and at far, as fog
		alignas(16) glm::vec4 mist_min{}; // the box's low corner, fade margin
		alignas(16) glm::vec4 mist_max{}; // its high corner, enabled
		// Ours: laser beams as line lights (docs/IMPROVEMENTS.md).
		alignas(16) glm::vec4 beam_info{};  // count, falloff radius, reach, strength
		alignas(16) glm::vec4 beam_color{};
		alignas(16) std::array<glm::vec4, 8> beam_a{};
		alignas(16) std::array<glm::vec4, 8> beam_b{};
		alignas(16) glm::vec4 falls_second{}; // ours: a second fall's foot (enabled, x, y)
	};
	static_assert(offsetof(level_draw_uniforms, model) == 0);
	static_assert(offsetof(level_draw_uniforms, fog_model) == 64);
	static_assert(offsetof(level_draw_uniforms, light_kind) == 128);
	static_assert(offsetof(level_draw_uniforms, material_ambient) == 256);
	static_assert(offsetof(level_draw_uniforms, material_diffuse) == 272);
	static_assert(offsetof(level_draw_uniforms, light_vector) == 288);
	static_assert(offsetof(level_draw_uniforms, light_color) == 416);
	static_assert(offsetof(level_draw_uniforms, light_range) == 544);
	static_assert(offsetof(level_draw_uniforms, sky_haze_color) == 672);
	static_assert(offsetof(level_draw_uniforms, well) == 688);
	static_assert(offsetof(level_draw_uniforms, falls) == 704);
	static_assert(offsetof(level_draw_uniforms, fog_color) == 720);
	static_assert(offsetof(level_draw_uniforms, fog) == 736);
	static_assert(offsetof(level_draw_uniforms, uv_offset) == 752);
	static_assert(offsetof(level_draw_uniforms, lake) == 760);
	static_assert(offsetof(level_draw_uniforms, star_floor) == 768);
	static_assert(offsetof(level_draw_uniforms, swirl) == 776);
	static_assert(offsetof(level_draw_uniforms, lighting) == 784);
	static_assert(offsetof(level_draw_uniforms, light_count) == 788);
	static_assert(offsetof(level_draw_uniforms, alpha_cut) == 792);
	static_assert(offsetof(level_draw_uniforms, alpha_to_coverage) == 796);
	static_assert(offsetof(level_draw_uniforms, edge_clamp) == 800);
	static_assert(offsetof(level_draw_uniforms, lightning) == 804);
	static_assert(offsetof(level_draw_uniforms, sky_haze) == 808);
	static_assert(offsetof(level_draw_uniforms, angular_sky) == 812);
	static_assert(offsetof(level_draw_uniforms, twinkle) == 816);
	static_assert(offsetof(level_draw_uniforms, mist_color) == 848);
	static_assert(offsetof(level_draw_uniforms, mist_max) == 896);
	static_assert(offsetof(level_draw_uniforms, beam_info) == 912);
	static_assert(offsetof(level_draw_uniforms, beam_a) == 944);
	static_assert(offsetof(level_draw_uniforms, beam_b) == 1072);
	static_assert(offsetof(level_draw_uniforms, falls_second) == 1200);
	static_assert(offsetof(level_draw_uniforms, additive) == 820);
	static_assert(offsetof(level_draw_uniforms, light_alpha) == 824);
	static_assert(offsetof(level_draw_uniforms, sharpen) == 828);
	static_assert(offsetof(level_draw_uniforms, part_alpha) == 832);
	static_assert(sizeof(level_draw_uniforms) == 1216);
}
