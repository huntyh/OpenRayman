// OpenRayman is free software under the GNU General Public License, version 3.
#pragma once

#include <openrayman/game/shot_lights.h>

#include <cmath>
#include <map>

namespace openrayman::game
{
	// Ours, with Visual improvements: Lums cast a little light in their own colour (user, 2026-12-25).
	// A level has dozens, so only the nearest few light their surroundings, fading in and out as
	// others come nearer.

	// The colour a glow picture shines in, if it is a Lum's (its additive halo, "_ad"; the solid
	// core is a picture of its own). Each picture's own average colour, the yellow ones made less
	// orange, as their core looks. A Lum at rest shows a "lums_corps" halo, a flying one an
	// animated one of three pictures, gra01 to gra03 with a letter for the colour.
	inline std::optional<std::array<float, 3>> lum_glow_of(std::string_view texture)
	{
		std::string name(texture);
		std::ranges::transform(name, name.begin(), [](unsigned char c) { return char(std::tolower(c)); });
		struct glow { std::string_view picture; std::array<float, 3> color; };
		constexpr std::array<glow, 13> glows{ {
			{ "lums_corps_ad_", { 1.0f, 0.72f, 0.12f } },
			{ "lums_corps_orange_ad_", { 1.0f, 0.56f, 0.05f } },
			{ "lums_corps_rouge_ad_", { 1.0f, 0.10f, 0.06f } },
			{ "lums_corps_bleu_ad_", { 0.08f, 0.45f, 1.0f } },
			{ "lums_corpsvert_ad_", { 0.45f, 1.0f, 0.10f } },
			{ "lums_corps_mauve_ad_", { 1.0f, 0.30f, 0.93f } },
			{ "lums_corps_blanc_ad_", { 0.45f, 0.85f, 1.0f } },
			{ "j_my_ad", { 1.0f, 0.78f, 0.15f } },
			{ "r_my_ad", { 1.0f, 0.15f, 0.12f } },
			{ "b_my_ad", { 0.12f, 0.60f, 1.0f } },
			{ "v_my_ad", { 0.25f, 1.0f, 0.45f } },
			{ "_lum_my_ad", { 1.0f, 0.42f, 1.0f } },
			{ "_lumbl_my_ad", { 1.0f, 0.42f, 1.0f } },
		} };
		for(const glow& g : glows)
			if(name.find(g.picture) != std::string::npos && (g.picture.starts_with("lums_") || name.find("gra0") != std::string::npos))
				return g.color;
		return std::nullopt;
	}

	class lum_lights
	{
	public:
		static constexpr std::size_t capacity = 5;
		static constexpr float strength = 0.6f;
		static constexpr float farthest = 32.0f;     // from the camera; fades from two thirds of it
		static constexpr float fade_seconds = 0.35f; // a Lum's light coming or going

		struct lum
		{
			std::uint64_t id = 0;
			std::array<float, 3> color{};
			std::array<float, 3> at{};
			float size = 1; // half the halo's width
		};

		void clear() { m_shown.clear(); m_started = false; }

		// The lights now, strongest first. `eye` and `forward` are the camera's; Lums behind it
		// don't count. `seconds` is the game's own time.
		std::vector<shot_light> update(std::span<const lum> lums, const std::array<float, 3>& eye, const std::array<float, 3>& forward, double seconds)
		{
			// The first time, after a pause in the drawing, or when the camera cuts, they are simply there.
			const bool restart = !m_started || seconds < m_seconds || seconds - m_seconds > 1.0 ||
				std::hypot(eye[0] - m_eye[0], eye[1] - m_eye[1], eye[2] - m_eye[2]) > 8.0f;
			m_started = true;
			m_eye = eye;
			const float step = restart ? 1.0f : float((seconds - m_seconds) / fade_seconds);
			m_seconds = seconds;
			if(restart)
				m_shown.clear();

			std::vector<std::pair<float, std::size_t>> near;
			for(std::size_t i = 0; i < lums.size(); ++i)
			{
				const std::array<float, 3> to{ lums[i].at[0] - eye[0], lums[i].at[1] - eye[1], lums[i].at[2] - eye[2] };
				const float distance = std::hypot(to[0], to[1], to[2]);
				if(distance < farthest && to[0] * forward[0] + to[1] * forward[1] + to[2] * forward[2] > -reach_of(lums[i]))
					near.push_back({ distance, i });
			}
			std::ranges::sort(near);
			std::map<std::uint64_t, float> shown;
			std::vector<std::pair<float, std::size_t>> lit;
			for(std::size_t rank = 0; rank < near.size(); ++rank)
			{
				const auto [distance, i] = near[rank];
				const float goal = rank < capacity ? std::clamp((farthest - distance) / (farthest / 3), 0.0f, 1.0f) : 0.0f;
				const auto before = m_shown.find(lums[i].id);
				const float from = before != m_shown.end() ? before->second : restart ? goal : 0.0f;
				const float now = from + std::clamp(goal - from, -step, step);
				if(now <= 0)
					continue;
				shown[lums[i].id] = now;
				lit.push_back({ now, i });
			}
			m_shown = std::move(shown);
			std::ranges::stable_sort(lit, std::ranges::greater{}, &std::pair<float, std::size_t>::first);
			if(lit.size() > capacity)
				lit.resize(capacity);
			std::vector<shot_light> lights;
			for(const auto& [amount, i] : lit)
			{
				const lum& l = lums[i];
				shot_light light{ l.at, l.color, reach_of(l) * 0.36f, reach_of(l) };
				for(float& c : light.color)
					c *= strength * amount;
				lights.push_back(light);
			}
			return lights;
		}

	private:
		// A yellow Lum's halo is 1.1 wide each way; small and large ones follow, within limits.
		static float reach_of(const lum& l) { return 8.0f * std::clamp(std::sqrt(l.size / 1.1f), 0.6f, 1.4f); }

		std::map<std::uint64_t, float> m_shown;
		std::array<float, 3> m_eye{};
		double m_seconds = 0;
		bool m_started = false;
	};
}
