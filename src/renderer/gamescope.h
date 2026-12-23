// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#pragma once

#include <bit>
#include <cstdint>
#include <optional>

namespace openrayman::gamescope
{
	// Whether the game runs under gamescope (Steam's console mode on Linux, the Steam Deck) through
	// its X server, where SDL knows nothing about HDR.
	bool running();

	// How bright gamescope shows ordinary windows on an HDR screen, in nits: Steam's slider, which
	// it keeps as a property of its first X server. Nothing when it can't be read.
	std::optional<float> sdr_white_nits();

	// The property holds the bits of a float; nothing for values no screen has.
	inline std::optional<float> nits_from_property(unsigned long value)
	{
		const float nits = std::bit_cast<float>(std::uint32_t(value & 0xFFFFFFFFul));
		return nits >= 10.0f && nits <= 10000.0f ? std::optional(nits) : std::nullopt; // false for NaN too
	}
}
