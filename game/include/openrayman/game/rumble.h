#pragma once
#include <cstdint>
#include <optional>

namespace openrayman::game
{
	class interpreter;

	enum class rumble_moment { hit, death, landing, cage };
	struct rumble_effect { std::uint16_t low, high; std::uint32_t milliseconds; };
	rumble_effect scaled_rumble(rumble_moment moment, int strength, float intensity = 1.0f);
	int rumble_priority(rumble_moment moment);

	// Learn_10 measured 15.83 for a tap, 19.19 for a held jump and 31.18 for a 12-unit drop.
	inline constexpr float landing_threshold = 22.0f; // units/second downward
	float landing_intensity(float downward_speed);

	struct rumble_sample
	{
		int health = 0;
		bool dying = false;
		int cages_freed_total = 0, cages_freed_chapter = 0;
	};

	struct rumble_event { rumble_moment moment; float intensity = 1.0f; };
	rumble_sample sample_rumble(interpreter& vm, std::uint32_t rayman, std::uint32_t world);
	std::optional<rumble_event> detect_rumble(rumble_sample before, rumble_sample after, float landing_speed);
}
