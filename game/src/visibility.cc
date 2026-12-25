// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#include <openrayman/game/visibility.h>

#include <openrayman/game/animation_player.h>

#include <algorithm>
#include <cmath>

namespace openrayman::game
{
	namespace
	{
		float dot(const vec3& a, const vec3& b)
		{
			return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
		}

		vec3 cross(const vec3& a, const vec3& b)
		{
			return { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] };
		}
	}

	void update_visibility(interpreter& vm, const visibility_frustum& frustum, const visibility_plane& depth)
	{
		auto& memory = vm.memory();
		std::array<float, 5> lengths{};
		for(std::size_t i = 0; i < frustum.size(); ++i)
			lengths[i] = std::sqrt(dot(frustum[i].normal, frustum[i].normal));

		// Refresh custom bit 12 after the brains, so scripts see the previous tick's result.
		// This is the renderer's sphere/plane approximation of 0x45C450.
		auto update = [&](std::uint32_t so) {
			const auto actor = vm.actor_of(so);
			const auto standard = actor && memory.contains(actor + 4, 4) ? memory.u32(actor + 4) : 0;
			if(!standard || !memory.contains(standard + 0x24, 4))
				return;
			const auto bits = memory.u32(standard + 0x24);
			const auto sphere = memory.contains(so + 0x34, 4) ? memory.u32(so + 0x34) : 0;
			bool outside = false, out_of_frustum = false;
			float fade = 1;
			if(sphere && memory.contains(sphere, 0x10))
				if(auto placement = global_placement(memory, so))
				{
					const auto center = placement->apply({ memory.f32(sphere), memory.f32(sphere + 4), memory.f32(sphere + 8) });
					const float radius = memory.f32(sphere + 0xC) * placement->uniform_scale();
					for(std::size_t i = 0; i < frustum.size() && !outside; ++i)
						outside = lengths[i] > 0 &&
							dot(frustum[i].normal, center) + frustum[i].offset < -radius * lengths[i];
					out_of_frustum = outside;
					// 0x45C450 -> 0x413750/0x413770, 0x41EE90: the near edge of the sphere
					// (camera depth minus radius) against the actor's own far limit (+0x2B).
					// Past the fade start (+0x2A) the actor fades linearly to nothing at the
					// limit (0x501520, 1 - (d - far + fade) / fade), and only beyond it is it
					// out of view. A cut without the fade made these actors pop (card 245).
					if(!outside && (bits & 0x200000) && memory.contains(standard + 0x2A, 2))
					{
						const float limit = memory.u8(standard + 0x2B);
						const float start = memory.u8(standard + 0x2A);
						const float d = dot(depth.normal, center) + depth.offset - radius;
						if(limit > 0)
						{
							outside = d > limit;
							if(!outside && start < limit && d > start)
								fade = 1 - (d - start) / (limit - start);
						}
					}
				}
			memory.write<std::uint32_t>(standard + 0x24, outside ? bits | 0x800u : bits & ~0x800u);
			// Out of view by distance alone (interpreter::far_only): in the frustum, past its own limit.
			if(outside && !out_of_frustum) vm.far_only.insert(so);
			else vm.far_only.erase(so);
			// Was it moving when its own limit paused it? (interpreter::frozen_in_motion)
			if(bits & 0x200000)
				if(auto placement = global_placement(memory, so))
					vm.follow_motion(vm.limit_motions, vm.frozen_by_limit, so,
						{ placement->m[0][3], placement->m[1][3], placement->m[2][3] },
						outside && !vm.far_only_lifted(so), (bits & 0x800u) != 0); // a lifted one runs on: not frozen
			if(fade < 1) vm.distance_alpha[so] = std::max(fade, 0.0f);
			else vm.distance_alpha.erase(so);
		};
		for(auto so : vm.actors()) update(so);
		for(auto so : vm.generated().alive()) update(so);
	}

	void update_camera_visibility(interpreter& vm, std::uint32_t camera, float aspect)
	{
		const auto pose = global_placement(vm.memory(), camera);
		if(!pose || aspect <= 0)
			return;
		const auto& m = pose->m;
		const vec3 eye{ m[0][3], m[1][3], m[2][3] };
		vec3 forward{ -m[0][1], -m[1][1], -m[2][1] };
		const vec3 top{ m[0][2], m[1][2], m[2][2] };
		const float forward_length = std::sqrt(dot(forward, forward));
		if(forward_length < 1e-4f)
			return;
		for(float& component : forward) component /= forward_length;
		vec3 right = cross(forward, top);
		const float right_length = std::sqrt(dot(right, right));
		if(right_length < 1e-4f)
			return;
		for(float& component : right) component /= right_length;
		const vec3 up = cross(right, forward);

		// Same perspective as the playing renderer (0.9 radians vertical, near 0.1).
		const float vertical = std::tan(0.45f);
		auto side = [&](const vec3& axis, float slope, float sign) {
			vec3 normal;
			for(std::size_t i = 0; i < normal.size(); ++i)
				normal[i] = slope * forward[i] + sign * axis[i];
			return visibility_plane{ normal, -dot(normal, eye) };
		};
		update_visibility(vm, {
			side(right, vertical * aspect, 1), side(right, vertical * aspect, -1),
			side(up, vertical, 1), side(up, vertical, -1),
			visibility_plane{ forward, -dot(forward, eye) - 0.1f }
		}, { forward, -dot(forward, eye) });
	}
}
