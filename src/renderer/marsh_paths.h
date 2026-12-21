#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <string_view>

namespace openrayman
{
	// Ours (docs/IMPROVEMENTS.md, #250): where the camera goes in the two marsh levels that end in the
	// open, a point about every 30 units, from our own recordings of playthroughs (tools/r2record.py
	// and the engine's F10). Each forest picture's place is right for the angle this path sees it at.
	namespace marsh
	{
		inline constexpr std::array<float, 3> ski_10_path[] = {
			{ 484, -95, -26 }, { 474, -124, -26 }, { 444, -135, -26 }, { 416, -121, -26 }, { 419, -89, -26 }, { 435, -62, -26 },
			{ 467, -58, -26 }, { 514, -109, -26 }, { 542, -120, -26 }, { 1, -15, -24 }, { 11, -44, -26 }, { 15, -77, -26 },
			{ 14, -107, -26 }, { 19, -138, -26 }, { 22, -169, -25 }, { 33, -199, -26 }, { 43, -229, -26 }, { 67, -252, -26 },
			{ 101, -257, -25 }, { 131, -264, -27 }, { 165, -262, -26 }, { 198, -260, -22 }, { 228, -268, -26 }, { 256, -280, -26 },
			{ 284, -297, -24 }, { 314, -301, -27 }, { 344, -309, -26 }, { 374, -305, -26 }, { 403, -295, -26 }, { 433, -283, -27 },
			{ 457, -261, -26 }, { 465, -231, -26 }, { 466, -200, -26 }, { 456, -171, -26 },
		};
		inline constexpr std::array<float, 3> ski_60_path[] = {
			{ -2822, -4841, -3504 }, { -2837, -4870, -3503 }, { -2842, -4902, -3503 }, { -2843, -4934, -3503 }, { -2843, -4966, -3503 }, { -2825, -4990, -3503 },
			{ -2800, -5009, -3503 }, { -2772, -5019, -3498 }, { -2742, -5028, -3501 }, { -2712, -5020, -3503 }, { -2701, -4990, -3503 }, { -2711, -4960, -3503 },
			{ -2694, -4935, -3503 }, { -2664, -4930, -3503 }, { -2633, -4923, -3503 }, { -2602, -4921, -3503 }, { -2571, -4919, -3503 }, { -2540, -4919, -3503 },
			{ -2509, -4924, -3503 }, { -2487, -4948, -3503 }, { -2474, -4975, -3503 }, { -2474, -5005, -3503 }, { -2477, -5038, -3503 }, { -2478, -5070, -3503 },
			{ -2485, -5099, -3503 }, { -2481, -5132, -3503 }, { -2462, -5158, -3503 }, { -2430, -5164, -3503 }, { -2399, -5167, -3503 }, { -2370, -5159, -3503 },
			{ -2337, -5160, -3503 }, { -2310, -5144, -3503 }, { -2294, -5118, -3503 }, { -2284, -5089, -3499 }, { -2273, -5053, -3500 },
		};

		inline std::span<const std::array<float, 3>> camera_path(std::string_view level)
		{
			if(level == "Ski_10") return ski_10_path;
			if(level == "Ski_60") return ski_60_path;
			return {};
		}

		using point = std::array<float, 3>;

		// The sine of the angle a picture at `centre` is seen at from `eye`, to the side its `right`
		// (unit length) points to; and how far off it is.
		struct sight { float side, distance; };
		inline sight seen(const point& centre, const point& right, const point& eye)
		{
			float along = 0, square = 0;
			for(std::size_t i = 0; i < 3; i++)
			{
				const float to = centre[i] - eye[i];
				along += to * right[i];
				square += to * to;
			}
			const float distance = std::sqrt(square);
			return { distance > 1e-3f ? along / distance : 0.0f, distance };
		}

		// The angle (as its sine) and distance the path sees a picture at, the nearer stretches counting more.
		inline sight usual_sight(std::span<const point> path, const point& centre, const point& right)
		{
			float side = 0, distance = 0, total = 0;
			for(const point& p : path)
				if(const sight s = seen(centre, right, p); s.distance < 300.0f)
				{
					const float weight = 1.0f / (std::max(s.distance, 40.0f) * std::max(s.distance, 40.0f));
					side += s.side * weight;
					distance += s.distance * weight;
					total += weight;
				}
			return total > 0 ? sight{ side / total, distance / total } : sight{ 0.0f, 0.0f };
		}

		// How far a picture shifts along its `right` for a camera at `eye`: along with a camera that
		// moves sideways, so it seems further off. Only the angle counts, so heading straight for it
		// leaves it in place; never more than 30 units, less close by.
		inline float side_shift(const point& centre, const point& right, float usual, const point& eye)
		{
			const sight s = seen(centre, right, eye);
			return std::min(30.0f, s.distance * 0.25f) * (usual - s.side);
		}

		// How much further along the line of sight a picture at `distance` stands, so that it grows at
		// three quarters of the usual rate when approached. At its usual distance it isn't moved; never
		// more than 25 units, less close by.
		inline float push_back(float distance, float usual)
		{
			if(usual <= 0)
				return 0.0f;
			const float most = std::min(25.0f, distance * 0.5f);
			return std::clamp(0.25f * (usual - distance), -most, most);
		}
	}
}
