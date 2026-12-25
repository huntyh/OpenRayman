// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#include <renderer/gl_device.h>
#include <renderer/submission_state.h>

#include <cassert>
#include <glm/gtc/type_ptr.hpp>

namespace openrayman
{
	namespace
	{
		const char* quad_vertex = R"(
			uniform vec4 u_rect; // x0, y0, x1, y1 in clip space
			out vec2 v_uv;
			void main()
			{
				vec2 corner = vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1));
				v_uv = vec2(corner.x, 1.0 - corner.y);
				gl_Position = vec4(mix(u_rect.xy, u_rect.zw, corner), 0.0, 1.0);
			}
		)";

		// Draws the texture over a checkerboard so transparent areas are visible.
		const char* browser_fragment = R"(
			in vec2 v_uv;
			out vec4 o_color;
			uniform sampler2D u_texture;
			void main()
			{
				vec2 cell = floor(gl_FragCoord.xy / 8.0);
				vec3 background = mix(vec3(0.30), vec3(0.42), mod(cell.x + cell.y, 2.0));
				vec4 texel = texture(u_texture, v_uv);
				o_color = vec4(mix(background, texel.rgb, texel.a), 1.0);
			}
		)";

		// Transparent profiler overlay.
		const char* profiler_fragment = R"(
			in vec2 v_uv;
			out vec4 o_color;
			uniform sampler2D u_texture;
			void main() { o_color = texture(u_texture, v_uv); }
		)";

		const char* dialog_vertex = R"(
				layout(location=0) in vec2 position;
				layout(location=1) in vec4 colour;
				layout(location=2) in vec2 uv;
				out vec4 v_colour; out vec2 v_uv;
				void main() { gl_Position = vec4(position.x / 320.0 - 1.0, 1.0 - position.y / 240.0, 0, 1); v_colour = clamp(colour, 0.0, 1.0); v_uv = uv; }
			)";

		const char* loading_vertex = R"(
				layout(location=0) in vec2 position;
				layout(location=1) in vec4 colour;
				layout(location=2) in vec2 uv;
				uniform vec2 size;
				out vec4 v_colour; out vec2 v_uv;
				void main() { gl_Position = vec4(position.x / size.x * 2.0 - 1.0, 1.0 - position.y / size.y * 2.0, 0, 1); v_colour = colour; v_uv = uv; }
			)";

		const char* image_fragment = R"(
				in vec4 v_colour; in vec2 v_uv; out vec4 colour;
				uniform sampler2D image;
				void main() { colour = texture(image, v_uv) * v_colour; }
			)";

		const char* level_vertex = R"(
			layout(location = 0) in vec3 a_position;
			layout(location = 1) in vec2 a_uv;
			layout(location = 2) in vec3 a_normal;
			layout(location = 3) in vec4 a_uv_bounds;
			layout(location = 4) in vec4 a_color; // the game's lights summed, worked out at load (static geometry)
			layout(location = 5) in vec4 a_cull;  // xyz: the object's bounding-sphere centre; w 1 when known
			uniform float u_fog_infinite;
			uniform mat4 u_view_projection;
			uniform mat4 u_model;
			uniform mat4 u_fog_model; // undo the renderer-only sky stretch for the game's distance fog
			uniform vec3 u_camera;
			uniform vec3 u_camera_forward; // fog goes by depth along the view, like the game's (Glide's W)
			// 0: a soft stand-in light from above. 1: the game's lights, from a_color. 2: the game's
			// lights, from the u_light_* list below (actors, which move between lights). 3: unlit.
			uniform int u_lighting;
			const int max_lights = 8;
			uniform int u_light_count;
			uniform int u_light_kind[max_lights];    // 0 ambient, 1 parallel, 2 spherical, 3 spherical painting
			uniform vec4 u_material_ambient, u_material_diffuse; // the surface's own colours and alpha
			// The game's luminosity setting, as an offset from its middle (0.5): it brightens surfaces
			// and strengthens the lights on them.
			uniform float u_luminosity;
			vec4 lit(vec4 sum)
			{
				// As the game turns light into vertex colours: doubled, then clamped, so a surface is
				// fully lit at half and never brighter than its texture.
				vec3 color = clamp(2.0 * (u_luminosity + u_material_ambient.rgb + sum.rgb * (u_luminosity + u_material_diffuse.rgb)), 0.0, 1.0);
				// Lights also make surfaces more or less see-through (water, the waterfall's edges).
				float alpha = clamp(2.0 * (u_material_ambient.a + sum.a * u_material_diffuse.a), 0.0, 1.0);
				return vec4(color, alpha);
			}
			uniform vec3 u_light_vector[max_lights]; // parallel: the way it shines; spherical: its position
			uniform vec4 u_light_color[max_lights];
			uniform vec2 u_light_range[max_lights];  // spherical: near, far
			out vec2 v_uv;
			out vec3 v_local_position;
			out vec3 v_world_position;
			flat out vec4 v_uv_bounds;
			out vec4 v_light;
			out float v_distance;
			out vec3 v_sky_direction;
			uniform vec3 u_sky_eye;
			flat out float v_culled;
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
				v_sky_direction = mat3(u_model) * a_position + (u_model[3].xyz - u_sky_eye);
				// 0x42AF70: with a fog on, an object whose bounding-sphere centre lies at or past the
				// fog's infinite distance from the camera isn't drawn at all (straight-line distance).
				v_culled = 0.0;
				if(u_fog_infinite > 0.0 && a_cull.w > 0.5)
					v_culled = distance((u_fog_model * u_model * vec4(a_cull.xyz, 1.0)).xyz, u_camera) >= u_fog_infinite ? 1.0 : 0.0;
				gl_Position = u_view_projection * vec4(v_sky_direction, 1.0); // as in level.vert
			}
		)";

		// Hard-edged alpha (leaves, ferns) is cut out; soft alpha is blended in a second pass.
		const char* level_fragment = R"(
			in vec2 v_uv;
			in vec3 v_local_position;
			in vec3 v_world_position;
			uniform vec3 u_camera;
			uniform vec3 u_sky_eye;
			in vec4 v_light;
			in float v_distance;
			in vec3 v_sky_direction;
			flat in float v_culled;
			flat in vec4 v_uv_bounds;
			out vec4 o_color;
			uniform sampler2D u_texture;
			uniform float u_alpha_cut;
			uniform bool u_alpha_to_coverage;
			uniform float u_edge_clamp;
			uniform float u_lightning;
			uniform float u_sky_haze;
			uniform vec3 u_sky_haze_color;
			uniform vec2 u_uv_offset; // scrolling textures (water, mist, clouds)
			uniform float u_angular_sky; // texture repeats per turn (0 uses the mesh UVs)
			uniform vec4 u_well; // star depth: enabled, depth scale, slow drift u, v; zero for all other surfaces
			uniform vec2 u_lake; // the star lake's ripples: enabled, seconds
			uniform float u_twinkle; // the star layers' stars twinkle (Learn_10's well)
			uniform vec4 u_beam_info, u_beam_color, u_beam_a[8], u_beam_b[8]; // ours: laser beams and shots as lights
			uniform vec4 u_mist_color, u_mist, u_mist_min, u_mist_max; // ours: green mist over a box, fading round it
			uniform vec4 u_falls; // the Hall's river below the waterfall: enabled, the fall's foot (x, y), seconds
			uniform vec4 u_falls_second; // a second fall's foot: enabled, x, y
			uniform vec2 u_star_floor; // Hall of Doors: the star field's lowest height, texture tiles per world unit (0: follow the mesh)
			// Ours (docs/IMPROVEMENTS.md): the star texture of the portal well and the Hall of Doors lake
			// is seen as layers lying below the surface. Each pixel follows the view ray through the
			// surface down to each layer, so the stars slide against the camera as it moves, like deep
			// space seen through a hole. The texture coordinates' change per world unit comes from the
			// screen derivatives, so it works on any surface (the well's floor and walls alike).
			// The lake's surface: a sideways bend of the view (xy, in texture units) and a brightness factor.
			vec3 lake_ripple(vec2 uv)
			{
				float t = u_lake.y;
				vec2 p = uv * 6.2831853;
				float a = sin(dot(p, vec2(3.0, 2.0)) + t * 0.9) + 0.6 * sin(dot(p, vec2(-2.0, 5.0)) + t * 1.3);
				float b = sin(dot(p, vec2(-4.0, 1.0)) + t * 0.7) + 0.6 * sin(dot(p, vec2(1.0, -6.0)) + t * 1.1);
				float shimmer = 1.0 + 0.1 * sin(dot(p, vec2(5.0, 3.0)) - t * 1.6) * sin(dot(p, vec2(-3.0, 4.0)) + t * 1.2);
				return vec3(vec2(a, b) * 0.006, shimmer);
			}
			// The shimmer brightens and dims only the stars, not the dark sky between them.
			float star_shimmer(vec3 c, float shimmer)
			{
				return mix(1.0, shimmer, smoothstep(0.25, 0.7, max(c.r, max(c.g, c.b))));
			}
			// A smooth random phase across the texture (value noise, no cell edges), so each star
			// twinkles on its own; callers apply it only to bright texels (the stars), the dark sky stays still.
			float twinkle_at(vec2 at, float t)
			{
				vec2 g = at * 12.0, i = floor(g), f = fract(g);
				f = f * f * (3.0 - 2.0 * f);
				float h00 = fract(sin(dot(i, vec2(12.9898, 78.233))) * 43758.5453);
				float h10 = fract(sin(dot(i + vec2(1.0, 0.0), vec2(12.9898, 78.233))) * 43758.5453);
				float h01 = fract(sin(dot(i + vec2(0.0, 1.0), vec2(12.9898, 78.233))) * 43758.5453);
				float h11 = fract(sin(dot(i + vec2(1.0, 1.0), vec2(12.9898, 78.233))) * 43758.5453);
				float seed = mix(mix(h00, h10, f.x), mix(h01, h11, f.x), f.y);
				return 0.7 + 0.5 * sin(t * 1.8 + seed * 12.566);
			}
			// The star texture without its repeating pattern: each tile of it gets its own random shift,
			// quarter-turn and mirroring, and the four tiles around a point are faded into each other
			// near their edges. Taking the brightest of them keeps the stars bright (the sky between is
			// black), so the joins don't show.
			vec4 scrambled(vec2 st, vec2 dx, vec2 dy)
			{
				vec2 cell = floor(st), f = fract(st);
				vec4 best = vec4(0.0);
				for(int j = 0; j < 4; j++)
				{
					vec2 corner = vec2(float(j & 1), float(j >> 1));
					vec2 c = cell + corner;
					float h1 = fract(sin(dot(c, vec2(127.1, 311.7))) * 43758.5453);
					float h2 = fract(sin(dot(c, vec2(269.5, 183.3))) * 43758.5453);
					float h3 = fract(sin(dot(c, vec2(419.2, 371.9))) * 43758.5453);
					int turn = int(h3 * 4.0);
					mat2 r = turn == 0 ? mat2(1.0, 0.0, 0.0, 1.0) : turn == 1 ? mat2(0.0, 1.0, -1.0, 0.0)
						: turn == 2 ? mat2(-1.0, 0.0, 0.0, -1.0) : mat2(0.0, -1.0, 1.0, 0.0);
					if(h1 > 0.5)
						r = r * mat2(-1.0, 0.0, 0.0, 1.0);
					// Each corner's tile owns the square of one tile around that corner point, at full
					// strength, and fades out only in a narrow band at its borders (half-way lines).
					vec2 w2 = mix(1.0 - f, f, corner);
					float w = smoothstep(0.4, 0.6, w2.x) * smoothstep(0.4, 0.6, w2.y);
					vec4 s = textureGrad(u_texture, r * st + vec2(h1, h2), r * dx, r * dy);
					best = max(best, s * w);
				}
				// Between the stars: the texture's average haze, not each tile's (see level.frag).
				return best;
			}
			// One star layer's colour, twinkling when u_twinkle is on.
			vec3 star_layer(vec2 st, vec2 dx, vec2 dy)
			{
				vec3 c = scrambled(st, dx, dy).rgb;
				if(u_twinkle > 0.5)
					c *= mix(1.0, twinkle_at(st, u_lake.y), smoothstep(0.25, 0.7, max(c.r, max(c.g, c.b))));
				return c;
			}
		)" R"(
			// (Split in two: MSVC limits one string literal to about 16 KB.)
			// The overlay's stars twinkle each on its own, and a soft band of light glides slowly over
			// the water: a few cells of the texture brighten together as it passes.
			vec4 lake_overlay(vec2 uv, vec2 uv_dx, vec2 uv_dy)
			{
				vec3 r = lake_ripple(uv);
				vec2 at = uv + r.xy;
				vec4 texel = scrambled(at, uv_dx, uv_dy);
				float t = u_lake.y;
				float twinkle = twinkle_at(at, t);
				vec2 p = at * 6.2831853;
				float sheen = pow(max(0.0, sin(dot(p, vec2(0.7, 0.4)) - t * 0.35)), 12.0) * 0.6;
				float star = smoothstep(0.25, 0.7, max(texel.r, max(texel.g, texel.b)) * texel.a);
				float glow = mix(1.0, (0.4 + 0.6 * twinkle + sheen) * r.z, star);
				return vec4(texel.rgb * glow, texel.a);
			}
			// Ours (docs/IMPROVEMENTS.md): Water_20's starry void. The game puts one star picture on walls
			// close round the slides, where it slides past and stretches; here those walls are windows onto
			// three shells of stars far away, found by the direction looked in. The two behind turn slowly
			// about the way the slides run, the farthest most; the nearest only shifts a little as one moves.
			float star_tiles(vec2 uv, vec2 dx, vec2 dy)
			{
				// As scrambled() does, for the see-through picture, which is twice as wide as high: its tiles
				// are only mirrored, never turned.
				vec2 cell = floor(uv), f = fract(uv);
				float best = 0.0;
				for(int j = 0; j < 4; j++)
				{
					vec2 corner = vec2(float(j & 1), float(j >> 1));
					vec2 w2 = mix(1.0 - f, f, corner);
					float w = smoothstep(0.4, 0.6, w2.x) * smoothstep(0.4, 0.6, w2.y);
					if(w <= 0.0)
						continue;
					vec2 c = cell + corner;
					vec4 h = fract(sin(vec4(dot(c, vec2(127.1, 311.7)), dot(c, vec2(269.5, 183.3)), dot(c, vec2(419.2, 371.9)), dot(c, vec2(97.3, 233.1)))) * 43758.5453);
					vec2 m = vec2(h.z > 0.5 ? 1.0 : -1.0, h.w > 0.5 ? 1.0 : -1.0);
					best = max(best, w * textureGrad(u_texture, m * uv + h.xy, m * dx, m * dy).a);
				}
				return best;
			}
			float star_shell(vec3 d, float scale, float seed)
			{
				// Laid on the six sides of a cube by angle, so the stars keep their size and shape all round.
				float sum = 0.0;
				for(int i = 0; i < 3; i++)
				{
					vec3 q = i == 0 ? d : i == 1 ? d.yzx : d.zxy;
					vec2 at = atan(q.yz, vec2(max(abs(q.x), 1e-4))) * scale * vec2(0.5, 1.0);
					vec2 dx = dFdx(at), dy = dFdy(at);
					float w = smoothstep(-0.06, 0.02, abs(q.x) - max(abs(q.y), abs(q.z)));
					if(w <= 0.0)
						continue;
					vec2 uv = at + seed + float(i) * 17.0 + (q.x > 0.0 ? 0.0 : 41.0);
					float star = star_tiles(uv, dx, dy) * w;
					star = max(star - 0.03, 0.0) * (0.5 + 0.5 * twinkle_at(uv * 0.25, u_lake.y)); // the picture's own dark is not quite clear
					sum = max(sum, star);
				}
				return sum;
			}
			float star_sky()
			{
				vec3 ray = normalize(v_world_position - u_camera);
				const vec3 axis = vec3(0.14, -0.93, 0.34);
				const vec3 near = vec3(1.0 / 2500.0, 1.0 / 7000.0, 0.0); // one over each shell's radius
				const vec3 scale = vec3(2.2, 3.6, 5.6);
				const vec3 weight = vec3(1.0, 0.7, 0.5);
				vec3 angle = vec3(0.0, u_well.zw);
				float dark = 1.0;
				for(int i = 0; i < 3; i++)
				{
					vec3 e = u_camera * near[i];
					float b = dot(e, ray);
					vec3 d = normalize(e + ray * (sqrt(max(b * b + 1.0 - dot(e, e), 0.0)) - b));
					float c = cos(angle[i]), s = sin(angle[i]);
					d = d * c + cross(axis, d) * s + axis * dot(axis, d) * (1.0 - c);
					dark *= 1.0 - clamp(star_shell(d, scale[i], float(i) * 7.3) * weight[i], 0.0, 1.0);
				}
				return 1.0 - dark;
			}
			vec3 star_depth(vec2 uv, vec2 uv_dx, vec2 uv_dy)
			{
				vec3 dp1 = dFdx(v_world_position), dp2 = dFdy(v_world_position);
				vec3 n = cross(dp1, dp2);
				if(dot(n, n) < 1e-12)
					return textureGrad(u_texture, uv, uv_dx, uv_dy).rgb;
				n = normalize(n);
				vec3 view = normalize(v_world_position - u_camera);
				if(dot(n, view) > 0.0)
					n = -n; // facing the camera
				float det = dot(n, cross(dp1, dp2));
				vec3 to_u = (cross(dp2, n) * uv_dx.x + cross(n, dp1) * uv_dy.x) / det;
				vec3 to_v = (cross(dp2, n) * uv_dx.y + cross(n, dp1) * uv_dy.y) / det;
				float slant = max(dot(-view, n), 0.2);
				const vec3 depth = vec3(2.0, 8.0, 25.0);   // world units below the surface
				const vec3 scale = vec3(1.0, 1.45, 2.1);   // farther layers: finer stars
				const vec3 weight = vec3(1.0, 0.6, 0.45);
				// The Hall of Doors lake (u_lake.x): slow ripples bend the view down to the stars, the
				// deeper layers more, and the surface shimmers faintly. Nothing flows; it moves in place.
				vec2 ripple = vec2(0.0);
				float shimmer = 1.0;
				if(u_lake.x > 0.5)
				{
					vec3 r = lake_ripple(uv);
					ripple = r.xy;
					shimmer = r.z;
				}
				vec3 sum = vec3(0.0);
				if(u_star_floor.y > 0.0)
				{
					// The Hall's star field is a bowl whose sides curve up into view. Instead of its
					// surface, every pixel of it is a window: the view ray goes on down to flat star
					// planes below the bowl's lowest point, which reach as far as the eye can see.
					for(int i = 0; i < 3; i++)
					{
						float plane = u_star_floor.x - depth[i] * u_well.y;
						float down = max(-view.z, 0.03);
						vec3 hit = v_world_position + view * ((v_world_position.z - plane) / down);
						vec2 at = hit.xy * u_star_floor.y + ripple * float(i + 1);
						vec2 drift = u_well.zw * float(i);
						vec2 st = at * scale[i] + drift + u_uv_offset;
						sum += star_layer(st, dFdx(st), dFdy(st)) * weight[i];
					}
					return sum * star_shimmer(sum, shimmer);
				}
				for(int i = 0; i < 3; i++)
				{
					vec3 step = view * (depth[i] * u_well.y / slant);
					vec2 at = uv + vec2(dot(to_u, step), dot(to_v, step)) + ripple * float(i + 1);
					vec2 drift = u_well.zw * float(i);
					sum += star_layer(at * scale[i] + drift, uv_dx * scale[i], uv_dy * scale[i]) * weight[i];
				}
				return sum * star_shimmer(sum, shimmer);
			}
			uniform vec2 u_swirl; // optional pause-funnel centre: enabled, animation seconds
			uniform vec4 u_fog_color;
			uniform float u_fog_infinite;
			uniform vec4 u_fog;       // near, far, how much fog covers at near and at far (0..1)
			uniform float u_additive; // additive surfaces fade out in fog instead of taking its colour
			uniform float u_light_alpha; // see-through surfaces: the lights' alpha counts
			// Ours: screen objects (the intro's Ubisoft logo) stretch small cut-out textures over the
			// screen, and bilinear filtering smears their edges over many pixels. Where the alpha
			// jumps from one texel to the next (a hard edge in the picture) and the texture is
			// magnified, redraw the edge about one pixel wide at the filtered alpha's half-way line.
			// Soft gradients in the picture are left as they are.
			uniform float u_sharpen;
			uniform float u_part_alpha; // the actor's transparency level (procedures 11 and 12), 0..1
			float sharpened(float a, vec2 uv)
			{
				vec2 texels = fwidth(uv * vec2(textureSize(u_texture, 0)));
				float per_pixel = max(max(texels.x, texels.y), 1e-5); // texels a pixel covers
				float change = fwidth(a);
				float hard = smoothstep(0.25, 0.5, change / per_pixel) * (1.0 - smoothstep(0.75, 1.0, per_pixel));
				float w = max(change, 1e-4) * 0.75;
				return mix(a, smoothstep(0.5 - w, 0.5 + w, a), hard);
			}
			void main()
			{
				// A triangle that stays within one copy of its texture keeps half a texel inside
				// that copy's edges, so filtering doesn't bring in the opposite edge as a line.
				// From afar the smaller mipmap copies are used, whose texels are larger, so the margin
				// follows the mip level in use (rounded up, as trilinear filtering blends two levels).
				vec2 uv = v_uv;
				vec2 uv_dx = dFdx(v_uv), uv_dy = dFdy(v_uv);
				// 2: nothing outside the bounds shows (the shadow blob), instead of clamping to its edge
				// texels, which stretched the blob's middle row and column out along the actor's axes.
				if(u_edge_clamp > 1.5 && (any(lessThan(v_uv, v_uv_bounds.xy)) || any(greaterThan(v_uv, v_uv_bounds.zw))))
					discard;
				if(u_edge_clamp > 0.5)
				{
					vec2 size = vec2(textureSize(u_texture, 0));
					vec2 dx = uv_dx * size, dy = uv_dy * size;
					float lod = max(0.0, ceil(0.5 * log2(max(max(dot(dx, dx), dot(dy, dy)), 1e-8))));
					vec2 extent = v_uv_bounds.zw - v_uv_bounds.xy;
					vec2 half_texel = min(0.5 * exp2(lod) / size, 0.5 * extent);
					uv = clamp(uv, v_uv_bounds.xy + half_texel, v_uv_bounds.zw - half_texel);
				}
				// The level of detail comes from the unclamped coordinates, so clamping doesn't change it.
				// Scrolling textures tile seamlessly, so their offset goes on after the clamp.
				float core_fade = 1.0;
				float polar_mix = 0.0;
				vec2 polar_uv = vec2(0.0), polar_dx = vec2(0.0), polar_dy = vec2(0.0);
				if(u_swirl.x > 0.5)
				{
					// The pause funnel narrows along local +Y. Its mesh maps the texture about as
					// U = 0.24 (r - 1.37) along it and V = -8 turns - 0.156 r around it (read from its
					// vertices near the tip: 8 repeats a turn, V falling as the angle grows, the lines
					// twisting outward), but ring by ring, so the pinch shows seams. Near the axis the
					// same mapping is computed smoothly per pixel and cross-faded in: the funnel's own
					// spiral without the seams, carried by the same scroll (u_uv_offset). The point
					// itself, where every line meets, fades dark.
					float radius = length(v_local_position.xz);
					float turn = atan(v_local_position.z, v_local_position.x) / 6.2831853;
					// Plus a little more twist towards the point, the same way, so the lines keep curling.
					float inward = 1.0 - smoothstep(0.0, 3.0, radius);
					polar_uv = vec2(0.24 * (radius - 1.37), -8.0 * turn - 0.156 * radius + 0.8 * inward * inward);
					// The angle jumps by a whole turn across one line; its derivatives must not.
					polar_dx = dFdx(polar_uv);
					polar_dy = dFdy(polar_uv);
					polar_dx.y += 8.0 * round(dFdx(turn));
					polar_dy.y += 8.0 * round(dFdy(turn));
					polar_mix = 1.0 - smoothstep(1.5, 4.0, radius);
					core_fade = mix(0.35, 1.0, smoothstep(0.0, 1.4, radius));
				}
				if(u_angular_sky > 0.0)
				{
					// The shell gives coverage. Only the direction of the ray locates the clouds.
					const float radians_per_turn = 6.2831853;
					vec3 ray = normalize(v_world_position - u_sky_eye);
					float horizontal = length(ray.xy);
					float turn = horizontal > 1e-5 ? atan(ray.y, ray.x) / radians_per_turn : 0.0;
					float elevation = atan(ray.z, max(horizontal, 1e-5));
					uv = vec2(turn, -elevation / radians_per_turn) * u_angular_sky;
					// A whole turn wraps across the seam. Keep that jump out of mip selection.
					uv_dx = dFdx(uv);
					uv_dy = dFdy(uv);
					uv_dx.x -= u_angular_sky * round(dFdx(turn));
					uv_dy.x -= u_angular_sky * round(dFdy(turn));
				}
		)" R"(
				vec4 texel = textureGrad(u_texture, uv + u_uv_offset, uv_dx, uv_dy);
				if(u_falls.x > 0.5)
				{
					// The water spreads out from the waterfall's foot: the texture laid in rings around
					// it (8 repeats a turn, the seam behind the fall), moving outward over time.
					vec2 foot = u_falls.yz;
					if(u_falls_second.x > 0.5 && distance(v_world_position.xy, u_falls_second.yz) < distance(v_world_position.xy, foot))
						foot = u_falls_second.yz; // the nearer of two falls (Learn_60's tar)
					vec2 d = v_world_position.xy - foot;
					float turn = atan(-d.x, -d.y) / 6.2831853;
					vec2 fuv = vec2(turn * 8.0, length(d) / 8.0 - u_falls.w * 0.25);
					vec2 fdx = dFdx(fuv), fdy = dFdy(fuv);
					fdx.x -= 8.0 * round(dFdx(turn));
					fdy.x -= 8.0 * round(dFdy(turn));
					if(u_falls_second.w > 0.5)
					{
						// Ours: Learn_60's tar. Dark tar with soft ripples spreading out from the fall's foot
						// (every 1.6 units, at 1.2 units a second), fading out by 9 units so the splat's own
						// outline melts into the lake. The original scrolled the stream picture over the splat.
						// Not perfect circles (user, 2026-12-07): each ring bends around the fall, more the
						// further out, the bends drift over time, and its strength varies around and ring to ring.
						float r = length(d), t = u_falls.w, a = atan(d.y, d.x);
						float wobble = smoothstep(0.0, 1.5, r) * (0.15 + 0.09 * r) * (0.5 * sin(3.0 * a + 0.6 * t + 0.9 * r) + 0.3 * sin(5.0 * a - 0.9 * t - 1.3 * r) + 0.2 * sin(7.0 * a + 0.4 * t + 2.1 * r));
						float wave = r + wobble - t * 1.2, index = floor(wave / 1.6);
						float strength = 0.45 + 0.55 * (0.5 + 0.5 * sin(2.0 * a + 1.7 * index + 1.3 * sin(2.3 * index) + 0.3 * t));
						float ring = pow(0.5 + 0.5 * cos(wave * 6.2831853 / 1.6), 4.0) * strength;
						float fade = 1.0 - smoothstep(2.0, 9.0, r);
						texel = vec4(mix(vec3(0.015, 0.03, 0.035), vec3(0.10, 0.32, 0.30), ring * 0.7), fade);
					}
					else
						texel = textureGrad(u_texture, fuv, fdx, fdy);
				}
				if(polar_mix > 0.0)
					texel = mix(texel, textureGrad(u_texture, polar_uv + u_uv_offset, polar_dx, polar_dy), polar_mix);
				if(u_well.x > 4.5 && u_well.x < 5.5)
				{
					// Ours (docs/IMPROVEMENTS.md): the morbid green liquid (Bast_20/22, Morb_00) sloshes and
					// drifts instead of lying still: a slow drift (u_well.zw), a larger, slower cousin of the
					// Hall of Doors lake's ripple bending it, and a faint glow that swells and fades.
					vec2 luv = uv + u_uv_offset + u_well.zw;
					vec2 p = u_well.y > 0.0 ? v_world_position.xy * (6.2831853 / 8.0) : luv * 6.2831853; // gentle water: world-space phase, so neighbouring pieces and layers match
					float t = u_lake.y;
					vec2 bend = vec2(sin(dot(p, vec2(2.0, 1.0)) + t * 0.6) + 0.5 * sin(dot(p, vec2(-1.0, 3.0)) + t * 0.9),
						sin(dot(p, vec2(-3.0, 1.0)) + t * 0.5) + 0.5 * sin(dot(p, vec2(1.0, -2.0)) + t * 0.8)) * 0.02 * (u_well.y > 0.0 ? u_well.y : 1.0);
					texel = textureGrad(u_texture, luv + bend, uv_dx, uv_dy);
					texel.rgb *= 1.0 + 0.12 * (u_well.y > 0.0 ? u_well.y : 1.0) * sin(dot(p, vec2(2.0, 3.0)) - t * 1.1) * sin(dot(p, vec2(-3.0, 2.0)) + t * 0.7);
				}
				else if(u_well.x > 1.5 && u_well.x < 2.5)
					texel = lake_overlay(uv + u_uv_offset, uv_dx, uv_dy);
				else if(u_well.x > 0.0 && u_well.x < 1.5)
					texel.rgb = star_depth(uv + u_uv_offset, uv_dx, uv_dy);
				if(u_well.x > 9.5)
					texel = vec4(1.0, 1.0, 1.0, star_sky());
				if(u_sharpen > 0.5)
					texel.a = sharpened(texel.a, v_uv);
				if(v_culled > 0.5)
					discard;
				if(u_well.x > 8.5 && u_well.x < 9.5)
				{
					// Ours (docs/IMPROVEMENTS.md): a marsh forest backdrop, white light seen through dark leaves (red),
					// past pale trees (green, halfway back) from a glow (blue): the last two slide behind the leaves.
					vec2 slide = u_well.yz;
					texel = vec4(1.0, 1.0, 1.0, textureGrad(u_texture, v_uv, uv_dx, uv_dy).r
						* textureGrad(u_texture, v_uv + slide * 0.5, uv_dx, uv_dy).g
						* textureGrad(u_texture, v_uv + slide, uv_dx, uv_dy).b);
					// Its foot melts into the gloom, where the picture's leaves stop in mid-air.
					texel.a *= 1.0 - smoothstep(u_well.w, 0.93, v_uv.y);
				}
				float alpha = texel.a * (u_light_alpha > 0.5 && u_well.x < 9.5 ? v_light.a : 1.0) * u_part_alpha;
				if(!u_alpha_to_coverage && alpha < u_alpha_cut)
					discard;
				vec3 color = texel.rgb * v_light.rgb;
				if(u_well.x > 5.5)
				{
					// Ours (docs/IMPROVEMENTS.md): the pirates' lanterns' yellow holes glow in a flame's
					// colour (as in vulkan_shaders/level.frag).
					float lum = dot(texel.rgb, vec3(0.3, 0.59, 0.11));
					float warm = smoothstep(0.4, 0.65, lum) * smoothstep(0.1, 0.3, min(texel.r, texel.g) - texel.b);
					float t = u_lake.y;
					// One gentle flicker for the whole face (a grid of cells showed as squares), an even glow
					// with the texture only shaping each hole's soft edge (its texels showed as blocks).
					float flicker = 1.0 + 0.06 * sin(t * 7.3) * sin(t * 3.1) + 0.03 * sin(t * 13.7);
					color = mix(color, vec3(1.0, 0.82, 0.42) * 1.15 * flicker, warm);
				}
				if(u_well.x > 6.5 && u_well.x < 7.5 && abs(v_local_position.z - 0.01) < 0.015)
				{
					// Ours (docs/IMPROVEMENTS.md): a tower laser's glow on the floor, one flat quad (local x 0..0.92
					// along the beam, y -0.37..0.35 across, z 0.01; the beam's own planes lie elsewhere), fades
					// out towards its ends and sides instead of ending in a hard-edged strip.
					float along = clamp(v_local_position.x / 0.92, 0.0, 1.0);
					float across = clamp((v_local_position.y + 0.37) / 0.72, 0.0, 1.0);
					float fade = smoothstep(0.0, 0.35, along) * smoothstep(0.0, 0.35, 1.0 - along)
						* smoothstep(0.0, 0.5, across) * smoothstep(0.0, 0.5, 1.0 - across);
					color *= fade * 0.8;
				}
				if(u_beam_info.x > 0.5 && u_additive < 0.5)
				{
					// Ours: laser beams and Rayman's shots light what is near them (floor, walls, actors), with a soft
					// falloff (radius a.w, gone by |b.w|), stronger on surfaces that face it. A beam is a line from a to b
					// in u_beam_color; a shot (b.w below 0) is a point at a with its colour in b, and lights only the side
					// of a surface it is on, so it doesn't shine through walls.
					vec3 bn = cross(dFdx(v_world_position), dFdy(v_world_position));
					bn = dot(bn, bn) > 1e-12 ? normalize(bn) : vec3(0.0, 0.0, 1.0);
					if(dot(bn, u_camera - v_world_position) < 0.0) bn = -bn;
					float glow = 0.0;
					vec3 lit = vec3(0.0);
					for(int i = 0; i < 8; i++)
					{
						if(float(i) >= u_beam_info.x) break;
						bool point = u_beam_b[i].w < 0.0;
						vec3 to = u_beam_a[i].xyz - v_world_position;
						if(!point)
						{
							vec3 ab = u_beam_b[i].xyz - u_beam_a[i].xyz;
							to += ab * clamp(-dot(to, ab) / max(dot(ab, ab), 1e-6), 0.0, 1.0);
						}
						float radius = u_beam_a[i].w, reach = abs(u_beam_b[i].w), d2 = dot(to, to);
						if(d2 >= reach * reach) continue;
						float d = sqrt(d2);
						float facing = d > 1e-4 ? dot(bn, to / d) : 1.0;
						float falloff = exp(-d2 / (2.0 * radius * radius)) * (1.0 - smoothstep(reach * 0.6, reach, d));
						falloff *= point ? smoothstep(-0.5, 0.8, facing) : 0.35 + 0.65 * abs(facing);
						glow += falloff;
						lit += falloff * (point ? u_beam_b[i].xyz : u_beam_color.rgb * u_beam_info.w);
					}
					// Many at one spot don't add up past one full light.
					color += (texel.rgb + 0.04) * lit / max(glow, 1.0);
				}
				if(u_well.x > 9.5)
					color = texel.rgb; // the far stars: no light of the walls they are seen through
				if(u_sky_haze > 0.0)
				{
					// Z is up: fade over the lowest 12 degrees, independent of camera pitch.
					float elevation = v_sky_direction.z / max(length(v_sky_direction), 1e-5);
					float haze = u_sky_haze * (1.0 - smoothstep(0.0, 0.207912, elevation));
					// Brightening cards fade away in haze rather than painting fog-coloured rectangles.
					color = u_additive > 0.5 || u_lightning > 0.5 ? color * (1.0 - haze) : mix(color, u_sky_haze_color, haze);
				}
				if(u_fog.y > u_fog.x)
				{
					float fog = mix(u_fog.z, u_fog.w, clamp((v_distance - u_fog.x) / (u_fog.y - u_fog.x), 0.0, 1.0));
					vec3 fog_color = u_fog_color.rgb;
					if(u_mist_max.w > 0.5)
					{
						// Ours: the green mist over a box (a room of green liquid), fading in and out over the
						// margin round its walls instead of switching at the sector's edge.
						vec3 p = v_world_position;
						vec3 outside = max(max(u_mist_min.xyz - p, p - u_mist_max.xyz), 0.0);
						vec3 inside = min(p - u_mist_min.xyz, u_mist_max.xyz - p);
						float d = dot(outside, outside) > 0.0 ? length(outside) : -min(min(inside.x, inside.y), inside.z);
						float amount = clamp(0.5 - d / (2.0 * u_mist_min.w), 0.0, 1.0);
						float mist = mix(u_mist.z, u_mist.w, clamp((v_distance - u_mist.x) / (u_mist.y - u_mist.x), 0.0, 1.0));
						fog = mix(fog, mist, amount);
						fog_color = mix(fog_color, u_mist_color.rgb, amount);
					}
					if(u_fog_infinite > 0.0 && v_distance > u_fog_infinite) fog = 1.0;
					color = u_additive > 0.5 ? color * (1.0 - fog) : mix(color, fog_color, fog);
				}
				if(u_lightning > 0.5)
				{
					// Brighten the existing sky, preserving its cloud pattern. Fade over the
					// outer fifth of the card, using unclamped coordinates.
					const float edge_width = 0.20;
					vec2 edge = min(v_uv, vec2(1.0) - v_uv);
					float fade = smoothstep(0.0, edge_width, edge.x) * smoothstep(0.0, edge_width, edge.y);
					// The dark sky needs extra gain for a visible flash when brightening by
					// its existing colour. The animation's alpha still controls the pulse.
					const float gain = 4.0;
					color *= alpha * fade * gain;
				}
				if(core_fade < 1.0)
				{
					color *= core_fade;
					alpha = mix(1.0, alpha, core_fade); // a dark opaque tip, rather than a transparent hole
				}
				o_color = vec4(color, !u_alpha_to_coverage && u_alpha_cut > 0.25 ? 1.0 : alpha);
			}
		)";
	}

	void gl_device::prepare_shader(shader_id id)
	{
		auto& shader = m_shaders[std::size_t(id)];
		if(shader.name)
			return;

		const char* vertex = nullptr;
		const char* fragment = nullptr;
		switch(id)
		{
			case shader_id::browser: vertex = quad_vertex; fragment = browser_fragment; break;
			case shader_id::profiler: vertex = quad_vertex; fragment = profiler_fragment; break;
			case shader_id::loading: vertex = loading_vertex; fragment = image_fragment; break;
			case shader_id::dialog: vertex = dialog_vertex; fragment = image_fragment; break;
			case shader_id::level: vertex = level_vertex; fragment = level_fragment; break;
			default: assert(false); return;
		}
		shader.name = gl::create_program(m_api, vertex, fragment);
		const bool quad = id == shader_id::browser || id == shader_id::profiler;
		shader.sampler = glGetUniformLocation(shader.name, (quad || id == shader_id::level) ? "u_texture" : "image");
		if(quad)
			shader.rect = glGetUniformLocation(shader.name, "u_rect");
		if(id == shader_id::loading)
			shader.extent = glGetUniformLocation(shader.name, "size");
		if(id == shader_id::level)
			prepare_level_uniforms(shader.name);
		use_shader(id);
		submission::Uniform1i(shader.sampler, 0);
	}

	void gl_device::use_shader(shader_id id)
	{
		const auto& shader = m_shaders[std::size_t(id)];
		assert(shader.name);
		m_bound_pipeline = {};
		submission::UseProgram(shader.name);
		m_bound_shader = id;
	}

	void gl_device::set_quad_rect(const glm::vec4& rect) const
	{
		assert(m_bound_shader == shader_id::browser || m_bound_shader == shader_id::profiler);
		submission::Uniform4fv(m_shaders[std::size_t(m_bound_shader)].rect, 1, glm::value_ptr(rect));
	}

	void gl_device::set_loading_extent(const glm::vec2& size) const
	{
		assert(m_bound_shader == shader_id::loading);
		submission::Uniform2fv(m_shaders[std::size_t(shader_id::loading)].extent, 1, glm::value_ptr(size));
	}

	void gl_device::set_dialog_sampler() const
	{
		assert(m_bound_shader == shader_id::dialog);
		submission::Uniform1i(m_shaders[std::size_t(shader_id::dialog)].sampler, 0);
	}

	void gl_device::prepare_level_uniforms(GLuint program)
	{
		m_level_uniforms.additive = glGetUniformLocation(program, "u_additive");
		m_level_uniforms.alpha_cut = glGetUniformLocation(program, "u_alpha_cut");
		m_level_uniforms.alpha_to_coverage = glGetUniformLocation(program, "u_alpha_to_coverage");
		m_level_uniforms.angular_sky = glGetUniformLocation(program, "u_angular_sky");
		m_level_uniforms.camera = glGetUniformLocation(program, "u_camera");
		m_level_uniforms.camera_forward = glGetUniformLocation(program, "u_camera_forward");
		m_level_uniforms.edge_clamp = glGetUniformLocation(program, "u_edge_clamp");
		m_level_uniforms.falls = glGetUniformLocation(program, "u_falls");
		m_level_uniforms.falls_second = glGetUniformLocation(program, "u_falls_second");
		m_level_uniforms.beam_info = glGetUniformLocation(program, "u_beam_info");
		m_level_uniforms.beam_color = glGetUniformLocation(program, "u_beam_color");
		m_level_uniforms.beam_a = glGetUniformLocation(program, "u_beam_a");
		m_level_uniforms.beam_b = glGetUniformLocation(program, "u_beam_b");
		m_level_uniforms.mist_color = glGetUniformLocation(program, "u_mist_color");
		m_level_uniforms.mist = glGetUniformLocation(program, "u_mist");
		m_level_uniforms.mist_min = glGetUniformLocation(program, "u_mist_min");
		m_level_uniforms.mist_max = glGetUniformLocation(program, "u_mist_max");
		m_level_uniforms.fog = glGetUniformLocation(program, "u_fog");
		m_level_uniforms.fog_color = glGetUniformLocation(program, "u_fog_color");
		m_level_uniforms.fog_infinite = glGetUniformLocation(program, "u_fog_infinite");
		m_level_uniforms.fog_model = glGetUniformLocation(program, "u_fog_model");
		m_level_uniforms.lake = glGetUniformLocation(program, "u_lake");
		m_level_uniforms.light_alpha = glGetUniformLocation(program, "u_light_alpha");
		m_level_uniforms.light_color = glGetUniformLocation(program, "u_light_color");
		m_level_uniforms.light_count = glGetUniformLocation(program, "u_light_count");
		m_level_uniforms.light_kind = glGetUniformLocation(program, "u_light_kind");
		m_level_uniforms.light_range = glGetUniformLocation(program, "u_light_range");
		m_level_uniforms.light_vector = glGetUniformLocation(program, "u_light_vector");
		m_level_uniforms.lighting = glGetUniformLocation(program, "u_lighting");
		m_level_uniforms.lightning = glGetUniformLocation(program, "u_lightning");
		m_level_uniforms.luminosity = glGetUniformLocation(program, "u_luminosity");
		m_level_uniforms.material_ambient = glGetUniformLocation(program, "u_material_ambient");
		m_level_uniforms.material_diffuse = glGetUniformLocation(program, "u_material_diffuse");
		m_level_uniforms.model = glGetUniformLocation(program, "u_model");
		m_level_uniforms.part_alpha = glGetUniformLocation(program, "u_part_alpha");
		m_level_uniforms.sharpen = glGetUniformLocation(program, "u_sharpen");
		m_level_uniforms.sky_eye = glGetUniformLocation(program, "u_sky_eye");
		m_level_uniforms.sky_haze = glGetUniformLocation(program, "u_sky_haze");
		m_level_uniforms.sky_haze_color = glGetUniformLocation(program, "u_sky_haze_color");
		m_level_uniforms.star_floor = glGetUniformLocation(program, "u_star_floor");
		m_level_uniforms.swirl = glGetUniformLocation(program, "u_swirl");
		m_level_uniforms.twinkle = glGetUniformLocation(program, "u_twinkle");
		m_level_uniforms.uv_offset = glGetUniformLocation(program, "u_uv_offset");
		m_level_uniforms.view_projection = glGetUniformLocation(program, "u_view_projection");
		m_level_uniforms.well = glGetUniformLocation(program, "u_well");
	}

	void gl_device::set_level_additive(float value) const
	{
		assert(m_bound_shader == shader_id::level);
		submission::Uniform1f(m_level_uniforms.additive, value);
	}

	void gl_device::set_level_alpha_cut(float value) const
	{
		assert(m_bound_shader == shader_id::level);
		submission::Uniform1f(m_level_uniforms.alpha_cut, value);
	}

	void gl_device::set_level_angular_sky(float value) const
	{
		assert(m_bound_shader == shader_id::level);
		submission::Uniform1f(m_level_uniforms.angular_sky, value);
	}

	void gl_device::set_level_camera(const glm::vec3& value) const
	{
		assert(m_bound_shader == shader_id::level);
		submission::Uniform3fv(m_level_uniforms.camera, 1, glm::value_ptr(value));
	}

	void gl_device::set_level_camera_forward(const glm::vec3& value) const
	{
		assert(m_bound_shader == shader_id::level);
		submission::Uniform3fv(m_level_uniforms.camera_forward, 1, glm::value_ptr(value));
	}

	void gl_device::set_level_edge_clamp(float value) const
	{
		assert(m_bound_shader == shader_id::level);
		submission::Uniform1f(m_level_uniforms.edge_clamp, value);
	}

	void gl_device::set_level_beams(const glm::vec4& info, const glm::vec4& color, const std::array<glm::vec4, 8>& a, const std::array<glm::vec4, 8>& b) const
	{
		assert(m_bound_shader == shader_id::level);
		submission::Uniform4fv(m_level_uniforms.beam_info, 1, glm::value_ptr(info));
		submission::Uniform4fv(m_level_uniforms.beam_color, 1, glm::value_ptr(color));
		submission::Uniform4fv(m_level_uniforms.beam_a, 8, glm::value_ptr(a[0]));
		submission::Uniform4fv(m_level_uniforms.beam_b, 8, glm::value_ptr(b[0]));
	}

	void gl_device::set_level_mist(const glm::vec4& color, const glm::vec4& fog, const glm::vec4& low, const glm::vec4& high) const
	{
		assert(m_bound_shader == shader_id::level);
		submission::Uniform4fv(m_level_uniforms.mist_color, 1, glm::value_ptr(color));
		submission::Uniform4fv(m_level_uniforms.mist, 1, glm::value_ptr(fog));
		submission::Uniform4fv(m_level_uniforms.mist_min, 1, glm::value_ptr(low));
		submission::Uniform4fv(m_level_uniforms.mist_max, 1, glm::value_ptr(high));
	}

	void gl_device::set_level_falls(const glm::vec4& value) const
	{
		assert(m_bound_shader == shader_id::level);
		submission::Uniform4fv(m_level_uniforms.falls, 1, glm::value_ptr(value));
	}

	void gl_device::set_level_falls_second(const glm::vec4& value) const
	{
		assert(m_bound_shader == shader_id::level);
		submission::Uniform4fv(m_level_uniforms.falls_second, 1, glm::value_ptr(value));
	}

	void gl_device::set_level_fog(const glm::vec4& value) const
	{
		assert(m_bound_shader == shader_id::level);
		submission::Uniform4fv(m_level_uniforms.fog, 1, glm::value_ptr(value));
	}

	void gl_device::set_level_fog_color(const glm::vec4& value) const
	{
		assert(m_bound_shader == shader_id::level);
		submission::Uniform4fv(m_level_uniforms.fog_color, 1, glm::value_ptr(value));
	}

	void gl_device::set_level_fog_infinite(float value) const
	{
		assert(m_bound_shader == shader_id::level);
		submission::Uniform1f(m_level_uniforms.fog_infinite, value);
	}

	void gl_device::set_level_fog_model(const glm::mat4& value) const
	{
		assert(m_bound_shader == shader_id::level);
		submission::UniformMatrix4fv(m_level_uniforms.fog_model, 1, GL_FALSE, glm::value_ptr(value));
	}

	void gl_device::set_level_lake(const glm::vec2& value) const
	{
		assert(m_bound_shader == shader_id::level);
		submission::Uniform2fv(m_level_uniforms.lake, 1, glm::value_ptr(value));
	}

	void gl_device::set_level_light_alpha(float value) const
	{
		assert(m_bound_shader == shader_id::level);
		submission::Uniform1f(m_level_uniforms.light_alpha, value);
	}

	void gl_device::set_level_lighting(level_lighting value) const
	{
		assert(m_bound_shader == shader_id::level);
		submission::Uniform1i(m_level_uniforms.lighting, int(value));
	}

	void gl_device::set_level_lightning(float value) const
	{
		assert(m_bound_shader == shader_id::level);
		submission::Uniform1f(m_level_uniforms.lightning, value);
	}

	void gl_device::set_level_luminosity(float value) const
	{
		assert(m_bound_shader == shader_id::level);
		submission::Uniform1f(m_level_uniforms.luminosity, value);
	}

	void gl_device::set_level_material_ambient(const glm::vec4& value) const
	{
		assert(m_bound_shader == shader_id::level);
		submission::Uniform4fv(m_level_uniforms.material_ambient, 1, glm::value_ptr(value));
	}

	void gl_device::set_level_material_diffuse(const glm::vec4& value) const
	{
		assert(m_bound_shader == shader_id::level);
		submission::Uniform4fv(m_level_uniforms.material_diffuse, 1, glm::value_ptr(value));
	}

	void gl_device::set_level_model(const glm::mat4& value) const
	{
		assert(m_bound_shader == shader_id::level);
		submission::UniformMatrix4fv(m_level_uniforms.model, 1, GL_FALSE, glm::value_ptr(value));
	}

	void gl_device::set_level_part_alpha(float value) const
	{
		assert(m_bound_shader == shader_id::level);
		submission::Uniform1f(m_level_uniforms.part_alpha, value);
	}

	void gl_device::set_level_sharpen(float value) const
	{
		assert(m_bound_shader == shader_id::level);
		submission::Uniform1f(m_level_uniforms.sharpen, value);
	}

	void gl_device::set_level_sky_eye(const glm::vec3& value) const
	{
		assert(m_bound_shader == shader_id::level);
		submission::Uniform3fv(m_level_uniforms.sky_eye, 1, glm::value_ptr(value));
	}

	void gl_device::set_level_sky_haze(float value) const
	{
		assert(m_bound_shader == shader_id::level);
		submission::Uniform1f(m_level_uniforms.sky_haze, value);
	}

	void gl_device::set_level_sky_haze_color(const glm::vec3& value) const
	{
		assert(m_bound_shader == shader_id::level);
		submission::Uniform3fv(m_level_uniforms.sky_haze_color, 1, glm::value_ptr(value));
	}

	void gl_device::set_level_star_floor(const glm::vec2& value) const
	{
		assert(m_bound_shader == shader_id::level);
		submission::Uniform2fv(m_level_uniforms.star_floor, 1, glm::value_ptr(value));
	}

	void gl_device::set_level_swirl(const glm::vec2& value) const
	{
		assert(m_bound_shader == shader_id::level);
		submission::Uniform2fv(m_level_uniforms.swirl, 1, glm::value_ptr(value));
	}

	void gl_device::set_level_twinkle(float value) const
	{
		assert(m_bound_shader == shader_id::level);
		submission::Uniform1f(m_level_uniforms.twinkle, value);
	}

	void gl_device::set_level_uv_offset(const glm::vec2& value) const
	{
		assert(m_bound_shader == shader_id::level);
		submission::Uniform2fv(m_level_uniforms.uv_offset, 1, glm::value_ptr(value));
	}

	void gl_device::set_level_view_projection(const glm::mat4& value) const
	{
		assert(m_bound_shader == shader_id::level);
		submission::UniformMatrix4fv(m_level_uniforms.view_projection, 1, GL_FALSE, glm::value_ptr(value));
	}

	void gl_device::set_level_well(const glm::vec4& value) const
	{
		assert(m_bound_shader == shader_id::level);
		submission::Uniform4fv(m_level_uniforms.well, 1, glm::value_ptr(value));
	}

	void gl_device::set_level_lights(const level_light_parameters& lights) const
	{
		set_level_sharpen(lights.sharpen ? 1.0f : 0.0f);
		submission::Uniform1i(m_level_uniforms.light_count, lights.count);
		if(lights.count == 0)
			return;
		submission::Uniform1iv(m_level_uniforms.light_kind, lights.count, lights.kind.data());
		submission::Uniform3fv(m_level_uniforms.light_vector, lights.count, glm::value_ptr(lights.vector[0]));
		submission::Uniform4fv(m_level_uniforms.light_color, lights.count, glm::value_ptr(lights.color[0]));
		submission::Uniform2fv(m_level_uniforms.light_range, lights.count, glm::value_ptr(lights.range[0]));
	}
}
