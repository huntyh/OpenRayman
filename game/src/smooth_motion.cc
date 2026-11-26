// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.

#include <openrayman/game/smooth_motion.h>

#include <algorithm>
#include <array>
#include <cmath>

namespace openrayman::game
{
	namespace
	{
		struct quat { float x = 0, y = 0, z = 0, w = 1; };

		struct decomposed
		{
			float rotation[3][3]{};
			std::array<float, 3> scale{};
			bool reflected = false;
			bool valid = false;
		};

		decomposed decompose_axes(const affine& a)
		{
			decomposed out;
			for(int c = 0; c < 3; ++c)
			{
				const float x = a.m[0][c], y = a.m[1][c], z = a.m[2][c];
				const float len2 = x * x + y * y + z * z;
				if(!std::isfinite(len2))
					return out;
				const float len = std::sqrt(len2);
				if(len < 1e-6f)
					return out;
				out.scale[std::size_t(c)] = len;
				const float inv = 1.0f / len;
				out.rotation[0][c] = x * inv;
				out.rotation[1][c] = y * inv;
				out.rotation[2][c] = z * inv;
			}
			const auto& r = out.rotation;
			const float det =
				r[0][0] * (r[1][1] * r[2][2] - r[1][2] * r[2][1]) -
				r[0][1] * (r[1][0] * r[2][2] - r[1][2] * r[2][0]) +
				r[0][2] * (r[1][0] * r[2][1] - r[1][1] * r[2][0]);
			if(!std::isfinite(det) || std::fabs(det) < 1e-4f)
				return out;
			if(det < 0.0f)
			{
				out.reflected = true;
				out.scale[2] = -out.scale[2];
				for(int row = 0; row < 3; ++row)
					out.rotation[row][2] = -out.rotation[row][2];
			}
			out.valid = true;
			return out;
		}

		quat normalize_quat(quat q)
		{
			const float len2 = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
			if(!std::isfinite(len2) || len2 <= 1e-12f)
				return {};
			const float inv = 1.0f / std::sqrt(len2);
			return { q.x * inv, q.y * inv, q.z * inv, q.w * inv };
		}

		quat matrix_to_quat(const float r[3][3])
		{
			quat q;
			const float trace = r[0][0] + r[1][1] + r[2][2];
			if(trace > 0.0f)
			{
				const float s = std::sqrt(std::max(0.0f, trace + 1.0f)) * 2.0f;
				q.w = 0.25f * s;
				q.x = (r[2][1] - r[1][2]) / s;
				q.y = (r[0][2] - r[2][0]) / s;
				q.z = (r[1][0] - r[0][1]) / s;
			}
			else if(r[0][0] > r[1][1] && r[0][0] > r[2][2])
			{
				const float s = std::sqrt(std::max(0.0f, 1.0f + r[0][0] - r[1][1] - r[2][2])) * 2.0f;
				q.w = (r[2][1] - r[1][2]) / s;
				q.x = 0.25f * s;
				q.y = (r[0][1] + r[1][0]) / s;
				q.z = (r[0][2] + r[2][0]) / s;
			}
			else if(r[1][1] > r[2][2])
			{
				const float s = std::sqrt(std::max(0.0f, 1.0f + r[1][1] - r[0][0] - r[2][2])) * 2.0f;
				q.w = (r[0][2] - r[2][0]) / s;
				q.x = (r[0][1] + r[1][0]) / s;
				q.y = 0.25f * s;
				q.z = (r[1][2] + r[2][1]) / s;
			}
			else
			{
				const float s = std::sqrt(std::max(0.0f, 1.0f + r[2][2] - r[0][0] - r[1][1])) * 2.0f;
				q.w = (r[1][0] - r[0][1]) / s;
				q.x = (r[0][2] + r[2][0]) / s;
				q.y = (r[1][2] + r[2][1]) / s;
				q.z = 0.25f * s;
			}
			return normalize_quat(q);
		}

		quat slerp_quat(quat a, quat b, float alpha)
		{
			float d = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
			if(d < 0.0f)
			{
				d = -d;
				b = { -b.x, -b.y, -b.z, -b.w };
			}
			if(d > 0.9995f)
			{
				return normalize_quat({
					a.x + (b.x - a.x) * alpha,
					a.y + (b.y - a.y) * alpha,
					a.z + (b.z - a.z) * alpha,
					a.w + (b.w - a.w) * alpha
				});
			}
			const float theta = std::acos(std::clamp(d, -1.0f, 1.0f));
			const float sin_theta = std::sin(theta);
			const float w0 = std::sin((1.0f - alpha) * theta) / sin_theta;
			const float w1 = std::sin(alpha * theta) / sin_theta;
			return normalize_quat({
				a.x * w0 + b.x * w1,
				a.y * w0 + b.y * w1,
				a.z * w0 + b.z * w1,
				a.w * w0 + b.w * w1
			});
		}

		void quat_to_matrix(const quat& q, float out[3][3])
		{
			const float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
			const float xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
			const float xw = q.x * q.w, yw = q.y * q.w, zw = q.z * q.w;
			out[0][0] = 1.0f - 2.0f * (yy + zz);
			out[0][1] = 2.0f * (xy - zw);
			out[0][2] = 2.0f * (xz + yw);
			out[1][0] = 2.0f * (xy + zw);
			out[1][1] = 1.0f - 2.0f * (xx + zz);
			out[1][2] = 2.0f * (yz - xw);
			out[2][0] = 2.0f * (xz - yw);
			out[2][1] = 2.0f * (yz + xw);
			out[2][2] = 1.0f - 2.0f * (xx + yy);
		}
	}

	bool placement_jumped(const affine& from, const affine& to, float max_jump)
	{
		const float dx = to.m[0][3] - from.m[0][3];
		const float dy = to.m[1][3] - from.m[1][3];
		const float dz = to.m[2][3] - from.m[2][3];
		const float dist2 = dx * dx + dy * dy + dz * dz;
		if(!std::isfinite(dist2))
			return true;
		return max_jump >= 0.0f && dist2 > max_jump * max_jump;
	}

	bool camera_turned_sharply(const affine& from, const affine& to)
	{
		const std::array<float, 3> a{ -from.m[0][1], -from.m[1][1], -from.m[2][1] };
		const std::array<float, 3> b{ -to.m[0][1], -to.m[1][1], -to.m[2][1] };
		const float la = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
		const float lb = std::sqrt(b[0] * b[0] + b[1] * b[1] + b[2] * b[2]);
		if(!std::isfinite(la) || !std::isfinite(lb) || la < 1e-4f || lb < 1e-4f)
			return true;
		const float cosine = (a[0] * b[0] + a[1] * b[1] + a[2] * b[2]) / (la * lb);
		return !std::isfinite(cosine) || cosine < 0.70710678f; // > 45 degrees in one tick
	}

	affine blend_placement(const affine& from, const affine& to, float alpha, float max_jump)
	{
		if(!std::isfinite(alpha) || alpha >= 1.0f || from == to)
			return to;
		if(placement_jumped(from, to, max_jump))
			return to;
		if(alpha <= 0.0f)
			return from;

		affine out;
		for(int r = 0; r < 3; ++r)
			out.m[std::size_t(r)][3] = from.m[std::size_t(r)][3] + (to.m[std::size_t(r)][3] - from.m[std::size_t(r)][3]) * alpha;

		const decomposed a = decompose_axes(from);
		const decomposed b = decompose_axes(to);
		if(!a.valid || !b.valid)
		{
			// Zero-scaled or degenerate axes (for example an actor scaling up from 0): blend linearly.
			for(int r = 0; r < 3; ++r)
				for(int c = 0; c < 3; ++c)
				{
					const float v = from.m[std::size_t(r)][std::size_t(c)] +
						(to.m[std::size_t(r)][std::size_t(c)] - from.m[std::size_t(r)][std::size_t(c)]) * alpha;
					if(!std::isfinite(v))
						return to;
					out.m[std::size_t(r)][std::size_t(c)] = v;
				}
			return out;
		}
		if(a.reflected != b.reflected)
			return to;

		const quat q = slerp_quat(matrix_to_quat(a.rotation), matrix_to_quat(b.rotation), alpha);
		float rot[3][3]{};
		quat_to_matrix(q, rot);
		for(int c = 0; c < 3; ++c)
		{
			const float sc = a.scale[std::size_t(c)] + (b.scale[std::size_t(c)] - a.scale[std::size_t(c)]) * alpha;
			for(int r = 0; r < 3; ++r)
				out.m[std::size_t(r)][std::size_t(c)] = rot[r][c] * sc;
		}
		return out;
	}
}
