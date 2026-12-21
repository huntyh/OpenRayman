#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace openrayman
{
	// Ours (docs/IMPROVEMENTS.md, #250): the marsh levels' forest backdrop is a plain white picture
	// whose alpha holds the drawing: light, dimmed by pale far trees and blocked by dark leaves in
	// front. That comes apart into three things that multiply back into it: how much the leaves let
	// through (red), how much the far trees do (green), and the glow behind (blue). What a nearer
	// thing covered is filled in from around it, so a layer that slides shows no second copy of
	// another one's outline. Alpha keeps the picture itself. All values are 0..1.
	namespace marsh
	{
		struct plane
		{
			int width = 0, height = 0;
			std::vector<float> at;
			float operator()(int x, int y) const
			{
				return at[std::size_t(std::clamp(y, 0, height - 1)) * std::size_t(width) + std::size_t(std::clamp(x, 0, width - 1))];
			}
		};

		// Known texels (weight 1) stay; the holes take the average of what is known around them, from
		// ever coarser halvings of the picture.
		inline plane fill_holes(const plane& value, const plane& weight)
		{
			const int w = value.width, h = value.height;
			plane out = value;
			if(w <= 1 && h <= 1)
				return out;
			plane half{ (w + 1) / 2, (h + 1) / 2, {} }, known;
			half.at.assign(std::size_t(half.width) * std::size_t(half.height), 0.0f);
			known = half;
			for(int y = 0; y < h; y++)
				for(int x = 0; x < w; x++)
				{
					const std::size_t to = std::size_t(y / 2) * std::size_t(half.width) + std::size_t(x / 2);
					half.at[to] += value(x, y) * weight(x, y);
					known.at[to] += weight(x, y);
				}
			for(std::size_t i = 0; i < half.at.size(); i++)
				if(known.at[i] > 0)
				{
					half.at[i] /= known.at[i];
					known.at[i] = std::min(known.at[i], 1.0f);
				}
			const plane low = fill_holes(half, known);
			for(int y = 0; y < h; y++)
				for(int x = 0; x < w; x++)
				{
					const float fx = std::max((float(x) - 0.5f) / 2, 0.0f), fy = std::max((float(y) - 0.5f) / 2, 0.0f);
					const int x0 = int(fx), y0 = int(fy);
					const float ax = fx - float(x0), ay = fy - float(y0);
					const float up = (low(x0, y0) * (1 - ax) + low(x0 + 1, y0) * ax) * (1 - ay)
						+ (low(x0, y0 + 1) * (1 - ax) + low(x0 + 1, y0 + 1) * ax) * ay;
					const float k = weight(x, y);
					out.at[std::size_t(y) * std::size_t(w) + std::size_t(x)] = value(x, y) * k + up * (1 - k);
				}
			return out;
		}

		// Two panels that don't belong together, one ending where row `seam` starts: towards the join each
		// takes on more of the other's mirror image, until they are the same there.
		inline void join(plane& picture, int seam)
		{
			const plane before = picture;
			constexpr int reach = 14;
			for(int y = std::max(seam - reach, 0); y < std::min(seam + reach, picture.height); y++)
			{
				const int mirror = 2 * seam - 1 - y;
				const float away = (std::abs(float(y) + 0.5f - float(seam)) - 0.5f) / float(reach); // 0 at the join
				const float other = 0.5f * (1 - away) * (1 - away) * (1 + 2 * away);
				for(int x = 0; x < picture.width; x++)
					picture.at[std::size_t(y) * std::size_t(picture.width) + std::size_t(x)] = before(x, y) * (1 - other) + before(x, mirror) * other;
			}
		}

		// RGBA texels of the layers of a picture given as its alpha.
		inline std::vector<std::uint8_t> layers(const plane& picture)
		{
			const int w = picture.width, h = picture.height;
			const std::size_t count = picture.at.size();
			// The leaves and the soft texels round them, which belong to neither side.
			plane open = picture, bright = picture;
			for(int y = 0; y < h; y++)
				for(int x = 0; x < w; x++)
				{
					bool leaf = false;
					for(int dy = -2; dy <= 2 && !leaf; dy++)
						for(int dx = -2; dx <= 2 && !leaf; dx++)
							leaf = dx * dx + dy * dy <= 4 && picture(x + dx, y + dy) < 0.52f;
					const std::size_t i = std::size_t(y) * std::size_t(w) + std::size_t(x);
					open.at[i] = leaf ? 0.0f : 1.0f;
					bright.at[i] = !leaf && picture.at[i] > 0.88f ? 1.0f : 0.0f;
				}
			plane glow = fill_holes(picture, bright);
			for(std::size_t i = 0; i < count; i++)
				glow.at[i] = std::clamp(std::max(glow.at[i], picture.at[i]), 0.9f, 1.0f);
			plane trees = picture;
			for(std::size_t i = 0; i < count; i++)
				trees.at[i] = std::min(picture.at[i] / glow.at[i], 1.0f);
			const plane through = trees;
			trees = fill_holes(trees, open);
			std::vector<std::uint8_t> out(count * 4);
			auto byte = [](float v) { return std::uint8_t(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
			for(std::size_t i = 0; i < count; i++)
			{
				const float middle = std::max({ trees.at[i], through.at[i], 0.01f });
				out[i * 4] = byte(through.at[i] / middle);
				out[i * 4 + 1] = byte(middle);
				out[i * 4 + 2] = byte(glow.at[i]);
				out[i * 4 + 3] = byte(picture.at[i]);
			}
			return out;
		}
	}
}
