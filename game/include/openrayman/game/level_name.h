// OpenRayman is free software under the GNU General Public License, version 3.
#pragma once

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace openrayman::game
{
	// A script may name an entrance behind the level: "rodeo_40$01", "Plum_00$01$00" (0x4054D0 and
	// 0x404D00 cut the name at the first $; docs/formats/scripts.md). A load uses only the level.
	inline std::string_view plain_level_name(std::string_view request)
	{
		return request.substr(0, request.find('$'));
	}

	// The numbers behind it: number << 16 | part, 0 without any.
	inline std::uint32_t named_entrance(std::string_view request)
	{
		std::uint32_t numbers[2] = {};
		for(auto& number : numbers)
		{
			const auto at = request.find('$');
			if(at == request.npos) break;
			request.remove_prefix(at + 1);
			number = std::uint32_t(std::atoi(std::string(request).c_str()));
		}
		return numbers[0] << 16 | (numbers[1] & 0xFFFF);
	}

	// What the game remembers of it (0x404D00 into 0x50063C): the first number only counts when the
	// word wasn't zero before, so Rodeo_10's "rodeo_40$01" leaves 0.
	inline std::uint32_t remembered_entrance(std::uint32_t before, std::string_view request)
	{
		const std::uint32_t named = named_entrance(request);
		return before ? named : named & 0xFFFF;
	}

	// Which of Game.dsb's levels a script's request means; upper and lower case are the same.
	inline std::optional<std::size_t> requested_level(const std::vector<std::string>& levels, std::string_view request)
	{
		const auto same = [name = plain_level_name(request)](const std::string& level) {
			return std::ranges::equal(level, name, [](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); });
		};
		const auto found = std::ranges::find_if(levels, same);
		if(found == levels.end()) return std::nullopt;
		return std::size_t(found - levels.begin());
	}
}
