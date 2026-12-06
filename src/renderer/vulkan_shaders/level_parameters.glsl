// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.

const int max_lights = 8;

layout(std140, set = 1, binding = 0) uniform LevelView
{
    layout(offset = 0) mat4 u_view_projection;
    layout(offset = 64) vec3 u_camera;
    layout(offset = 80) vec3 u_camera_forward;
    layout(offset = 96) vec3 u_sky_eye;
    layout(offset = 112) float u_fog_infinite;
    layout(offset = 116) float u_luminosity;
};

layout(std140, set = 1, binding = 1) uniform LevelDraw
{
    layout(offset = 0) mat4 u_model;
    layout(offset = 64) mat4 u_fog_model;
    layout(offset = 128) int u_light_kind[max_lights];
    layout(offset = 256) vec4 u_material_ambient;
    layout(offset = 272) vec4 u_material_diffuse;
    layout(offset = 288) vec3 u_light_vector[max_lights];
    layout(offset = 416) vec4 u_light_color[max_lights];
    layout(offset = 544) vec2 u_light_range[max_lights];
    layout(offset = 672) vec3 u_sky_haze_color;
    layout(offset = 688) vec4 u_well;
    layout(offset = 704) vec4 u_falls;
    layout(offset = 720) vec4 u_fog_color;
    layout(offset = 736) vec4 u_fog;
    layout(offset = 752) vec2 u_uv_offset;
    layout(offset = 760) vec2 u_lake;
    layout(offset = 768) vec2 u_star_floor;
    layout(offset = 776) vec2 u_swirl;
    layout(offset = 784) int u_lighting;
    layout(offset = 788) int u_light_count;
    layout(offset = 792) float u_alpha_cut;
    layout(offset = 796) int u_alpha_to_coverage;
    layout(offset = 800) float u_edge_clamp;
    layout(offset = 804) float u_lightning;
    layout(offset = 808) float u_sky_haze;
    layout(offset = 812) float u_angular_sky;
    layout(offset = 816) float u_twinkle;
    layout(offset = 820) float u_additive;
    layout(offset = 824) float u_light_alpha;
    layout(offset = 828) float u_sharpen;
    layout(offset = 832) float u_part_alpha;
    layout(offset = 848) vec4 u_mist_color;
    layout(offset = 864) vec4 u_mist;
    layout(offset = 880) vec4 u_mist_min;
    layout(offset = 896) vec4 u_mist_max;
    layout(offset = 912) vec4 u_beam_info;
    layout(offset = 928) vec4 u_beam_color;
    layout(offset = 944) vec4 u_beam_a[8];
    layout(offset = 1072) vec4 u_beam_b[8];
    layout(offset = 1200) vec4 u_falls_second;
};
