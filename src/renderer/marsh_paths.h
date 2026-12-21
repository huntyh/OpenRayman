#pragma once

#include <array>
#include <span>
#include <string_view>

namespace openrayman
{
	// Ours (docs/IMPROVEMENTS.md, #250): where the camera goes in the two marsh levels that end in the
	// open, a point about every 30 units, from our own recordings of playthroughs (tools/r2record.py
	// and the engine's F10). The forest pictures stand where the level frames them for a camera on this
	// path; away from it they follow the camera most of the way, as far scenery does. Chase_10 and
	// Chase_22 frame theirs closely, from 60 units off, so there they stay put.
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

		// How far the pictures move with a camera at `eye`: most of the way from the stretch of path
		// it is nearest to. The nearer a point is the more it counts, softly within 30 units, so this
		// changes smoothly everywhere.
		inline std::array<float, 3> follow(std::span<const std::array<float, 3>> path, const std::array<float, 3>& eye)
		{
			constexpr float share = 0.65f, soft = 30.0f;
			std::array<double, 3> sum{};
			double total = 0;
			for(const auto& p : path)
			{
				double square = double(soft) * soft;
				for(std::size_t i = 0; i < 3; i++) square += double(eye[i] - p[i]) * double(eye[i] - p[i]);
				const double weight = 1.0 / (square * square);
				for(std::size_t i = 0; i < 3; i++) sum[i] += p[i] * weight;
				total += weight;
			}
			std::array<float, 3> shift{};
			if(total > 0)
				for(std::size_t i = 0; i < 3; i++) shift[i] = share * (eye[i] - float(sum[i] / total));
			return shift;
		}
	}
}
