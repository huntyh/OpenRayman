// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#version 450
#extension GL_GOOGLE_include_directive : require
#include "level_parameters.glsl"

// Keep the shading calculations in sync with the level shader in gl_shaders.cc.
layout(location = 0) in vec2 v_uv;
layout(location = 1) in vec3 v_local_position;
layout(location = 2) in vec3 v_world_position;
layout(location = 4) in vec4 v_light;
layout(location = 5) in float v_distance;
layout(location = 6) in vec3 v_sky_direction;
layout(location = 7) flat in float v_culled;
layout(location = 3) flat in vec4 v_uv_bounds;
layout(location = 0) out vec4 o_color;
layout(set = 0, binding = 0) uniform sampler2D u_texture;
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
// The shimmer brightens and dims only the stars: on the dark sky between them its two crossed
// waves showed as a faint checkerboard of lighter and darker patches.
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
	float star = smoothstep(0.25, 0.7, max(texel.r, max(texel.g, texel.b)) * texel.a); // alpha too: the overlay is bright where it is see-through
	// Brightness only, 0.52..1.12 of the texel, never its alpha: the big glows went
	// black in the middle when the twinkle took their alpha down (user, 2026-11-27).
	float glow = mix(1.0, (0.4 + 0.6 * twinkle + sheen) * r.z, star);
	return vec4(texel.rgb * glow, texel.a);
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
// Ours: screen objects (the intro's Ubisoft logo) stretch small cut-out textures over the
// screen, and bilinear filtering smears their edges over many pixels. Where the alpha
// jumps from one texel to the next (a hard edge in the picture) and the texture is
// magnified, redraw the edge about one pixel wide at the filtered alpha's half-way line.
// Soft gradients in the picture are left as they are.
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
	vec3 world_dx = dFdx(v_world_position), world_dy = dFdy(v_world_position);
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
	if(u_sharpen > 0.5)
		texel.a = sharpened(texel.a, v_uv);
	if(v_culled > 0.5)
		discard;
	if(u_well.x > 8.5 && u_well.x < 9.5)
	{
		// Ours (docs/IMPROVEMENTS.md): a marsh forest backdrop, white with the picture in its alpha, seen
		// as three slices of that alpha lying 8, 25 and 60 units (u_well.yzw) behind the card: the faint
		// tree masses nearest, the bright sunlit core furthest. Each slice is looked up where the view ray
		// meets its depth, sideways only (the card's panels are stacked, so up and down would cross into
		// the next panel's texture). The card's surface directions come from the screen derivatives.
		vec3 across = cross(world_dx, world_dy);
		float area = dot(across, across);
		if(area > 1e-12)
		{
			vec3 grad_u = (uv_dx.x * cross(world_dy, across) + uv_dy.x * cross(across, world_dx)) / area;
			vec3 grad_v = (uv_dx.y * cross(world_dy, across) + uv_dy.y * cross(across, world_dx)) / area;
			vec3 facing = across * inversesqrt(area);
			vec3 ray = normalize(v_world_position - u_camera);
			if(dot(facing, ray) > 0.0) facing = -facing;
			vec3 side = cross(vec3(0.0, 0.0, 1.0), facing);
			side = dot(side, side) > 1e-6 ? normalize(side) : vec3(0.0);
			float steep = max(-dot(ray, facing), 0.5);
			float cuts[4] = float[4](0.0, 0.35, 0.7, 1.0);
			float depths[3] = float[3](u_well.y, u_well.z, u_well.w);
			float clear = 1.0;
			for(int k = 0; k < 3; k++)
			{
				vec3 shift = side * dot(ray * (depths[k] / steep), side);
				vec2 at = uv + vec2(dot(grad_u, shift), dot(grad_v, shift));
				float a = any(lessThan(at, v_uv_bounds.xy)) || any(greaterThan(at, v_uv_bounds.zw))
					? 0.0 : textureGrad(u_texture, at, uv_dx, uv_dy).a;
				float a0 = min(a, cuts[k]), a1 = min(a, cuts[k + 1]);
				clear *= a0 < 0.999 ? (1.0 - a1) / (1.0 - a0) : 1.0;
			}
			texel.a = 1.0 - clear;
		}
	}
	float alpha = texel.a * (u_light_alpha > 0.5 ? v_light.a : 1.0) * u_part_alpha;
	if(u_alpha_to_coverage == 0 && alpha < u_alpha_cut)
		discard;
	vec3 color = texel.rgb * v_light.rgb;
	if(u_well.x > 5.5)
	{
		// Ours (docs/IMPROVEMENTS.md): the pirates' lanterns' yellow holes glow. The texture's warm
		// yellow parts ignore the light round them and glow evenly in a flame's colour.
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
		// Ours: laser beams light what is near them (floor, walls, Rayman): each a line light with a
		// soft falloff (radius u_beam_info.y, gone by .z), stronger on surfaces that face it.
		vec3 bn = cross(dFdx(v_world_position), dFdy(v_world_position));
		bn = dot(bn, bn) > 1e-12 ? normalize(bn) : vec3(0.0, 0.0, 1.0);
		float glow = 0.0;
		for(int i = 0; i < 8; i++)
		{
			if(float(i) >= u_beam_info.x) break;
			vec3 a = u_beam_a[i].xyz, ab = u_beam_b[i].xyz - a;
			float h = clamp(dot(v_world_position - a, ab) / max(dot(ab, ab), 1e-6), 0.0, 1.0);
			vec3 to = a + ab * h - v_world_position;
			float d = length(to);
			if(d >= u_beam_info.z) continue;
			float falloff = exp(-d * d / (2.0 * u_beam_info.y * u_beam_info.y)) * (1.0 - smoothstep(u_beam_info.z * 0.6, u_beam_info.z, d));
			glow += falloff * (d > 1e-4 ? 0.35 + 0.65 * abs(dot(bn, to / d)) : 1.0);
		}
		color += (texel.rgb + 0.04) * u_beam_color.rgb * u_beam_info.w * min(glow, 1.0);
	}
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
	o_color = vec4(color, u_alpha_to_coverage == 0 && u_alpha_cut > 0.25 ? 1.0 : alpha);
}
