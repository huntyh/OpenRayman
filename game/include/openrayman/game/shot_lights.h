// OpenRayman is free software under the GNU General Public License, version 3.
#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace openrayman::game
{
	// Ours, with Visual improvements: Rayman's shots light what is near them, in their own colour and
	// further with more power (user, 2026-12-21). The shot's script shows one of four pictures by its
	// charge and the story (docs/formats/generated.md), and that picture tells the light.
	struct shot_light
	{
		std::array<float, 3> at{};
		std::array<float, 3> color{}; // times its strength
		float radius = 0;             // how softly it falls off
		float reach = 0;              // gone from here on
	};

	enum class shot_kind { white, silver, gold, mega };

	// The shot a texture belongs to, if it is one of the four.
	inline std::optional<shot_kind> shot_kind_of(std::string_view texture)
	{
		std::string name(texture);
		std::ranges::transform(name, name.begin(), [](unsigned char c) { return char(std::tolower(c)); });
		constexpr std::array<std::string_view, 4> pictures{ "shoot_white", "shoot_silver", "shoot_gold", "shoot_mega" };
		for(std::size_t i = 0; i < pictures.size(); ++i)
			if(name.find(pictures[i]) != std::string::npos)
				return shot_kind(i);
		return std::nullopt;
	}

	// The light of a whole shot. Colours follow the pictures' own average colour.
	inline shot_light light_of(shot_kind kind)
	{
		switch(kind)
		{
			case shot_kind::white: return { {}, { 0.90f, 0.97f, 1.05f }, 1.3f, 4.0f };
			case shot_kind::silver: return { {}, { 0.22f, 1.75f, 1.95f }, 1.8f, 5.5f };
			case shot_kind::gold: return { {}, { 2.50f, 1.30f, 0.25f }, 2.2f, 7.0f };
			default: return { {}, { 3.00f, 2.70f, 1.10f }, 3.0f, 9.5f };
		}
	}

	class shot_lights
	{
	public:
		// However fast Rayman shoots, no more lights than this, so their cost has a ceiling.
		static constexpr std::size_t capacity = 6;
		// At full strength they were a little too much (user, 2026-12-25).
		static constexpr float strength = 0.75f;
		// A shot that ends at full size (it hit something) flashes out this long; one that faded away
		// has nothing left to flash.
		static constexpr double flash_seconds = 0.18;

		struct shot
		{
			std::uint32_t id = 0;         // its super object
			std::uint64_t generation = 0; // the pool reuses super objects
			shot_kind kind = shot_kind::white;
			std::array<float, 3> at{};
			float size = 1;               // 1 in flight, down to 0 as it fades
			bool charged = false;         // held before it was let go: brighter and further
		};

		void clear() { m_flashes.clear(); m_last.clear(); }

		// The lights now, strongest first. `seconds` is the game's own time; when it stands still
		// (a pause) so do the flashes, and when it goes back everything starts over.
		std::vector<shot_light> update(std::span<const shot> shots, double seconds)
		{
			if(seconds < m_seconds)
				clear();
			m_seconds = seconds;
			for(const shot& old : m_last)
				if(old.size > 0.05f && std::ranges::none_of(shots, [&](const shot& s) { return s.id == old.id && s.generation == old.generation; }))
					m_flashes.push_back({ old, seconds });
			std::erase_if(m_flashes, [&](const flash& f) { return seconds - f.since >= flash_seconds; });
			m_last.assign(shots.begin(), shots.end());

			std::vector<shot_light> lights;
			lights.reserve(shots.size() + m_flashes.size());
			auto add = [&](const shot& s, float size) {
				if(size <= 0.02f)
					return;
				shot_light l = light_of(s.kind);
				l.at = s.at;
				const float more = s.charged ? 1.3f : 1.0f;
				for(float& c : l.color)
					c *= size * strength * more;
				l.radius *= more;
				l.reach *= more;
				lights.push_back(l);
			};
			for(const shot& s : shots)
				add(s, std::clamp(s.size, 0.0f, 1.0f));
			for(const flash& f : m_flashes)
			{
				const float left = float(1 - (seconds - f.since) / flash_seconds);
				add(f.from, std::clamp(f.from.size, 0.0f, 1.0f) * left * left);
			}
			std::ranges::stable_sort(lights, std::ranges::greater{}, [](const shot_light& l) { return (l.color[0] + l.color[1] + l.color[2]) * l.reach; });
			if(lights.size() > capacity)
				lights.resize(capacity);
			return lights;
		}

	private:
		struct flash { shot from; double since = 0; };
		std::vector<shot> m_last;
		std::vector<flash> m_flashes;
		double m_seconds = 0;
	};
}
