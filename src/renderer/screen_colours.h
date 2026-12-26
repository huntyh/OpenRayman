// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#pragma once

#include <array>
#include <cmath>
#include <optional>

struct SDL_Window;

namespace openrayman
{
	// The red, green and blue a screen makes, as CIE 1931 x, y.
	struct screen_primaries
	{
		std::array<float, 2> red{}, green{}, blue{};
	};

	inline constexpr screen_primaries bt709_primaries{{0.64f, 0.33f}, {0.30f, 0.60f}, {0.15f, 0.06f}};
	inline constexpr screen_primaries p3_primaries{{0.680f, 0.320f}, {0.265f, 0.690f}, {0.150f, 0.060f}};

	using colour_matrix = std::array<std::array<double, 3>, 3>; // rows

	inline colour_matrix inverse(const colour_matrix& m)
	{
		const auto minor = [&](int r, int c) {
			const int r1 = (r + 1) % 3, r2 = (r + 2) % 3, c1 = (c + 1) % 3, c2 = (c + 2) % 3;
			return m[r1][c1] * m[r2][c2] - m[r1][c2] * m[r2][c1];
		};
		const double determinant = m[0][0] * minor(0, 0) + m[0][1] * minor(0, 1) + m[0][2] * minor(0, 2);
		colour_matrix out{};
		for(int r = 0; r < 3; r++)
			for(int c = 0; c < 3; c++)
				out[r][c] = minor(c, r) / determinant;
		return out;
	}

	// Linear RGB of these primaries to XYZ, where equal parts make D65 white.
	inline colour_matrix rgb_to_xyz(const screen_primaries& primaries)
	{
		colour_matrix m{};
		const std::array columns{primaries.red, primaries.green, primaries.blue};
		for(int c = 0; c < 3; c++)
		{
			const double x = columns[c][0], y = columns[c][1];
			m[0][c] = x / y;
			m[1][c] = 1;
			m[2][c] = (1 - x - y) / y;
		}
		constexpr double x = 0.3127, y = 0.3290;
		const std::array white{x / y, 1.0, (1 - x - y) / y};
		const auto back = inverse(m);
		for(int c = 0; c < 3; c++)
		{
			const double amount = back[c][0] * white[0] + back[c][1] * white[1] + back[c][2] * white[2];
			for(auto& row : m) row[c] *= amount;
		}
		return m;
	}

	// Linear RGB meant for a screen with these primaries, as linear BT.709 (scRGB). White and greys
	// stay as they are; colours BT.709 can't hold get negative parts.
	inline colour_matrix to_bt709(const screen_primaries& primaries)
	{
		const auto from = rgb_to_xyz(primaries), to = inverse(rgb_to_xyz(bt709_primaries));
		colour_matrix out{};
		for(int r = 0; r < 3; r++)
			for(int c = 0; c < 3; c++)
				for(int k = 0; k < 3; k++)
					out[r][c] += to[r][k] * from[k][c];
		return out;
	}

	// Whether these can be a real screen's: some drivers and EDIDs report zeros or nonsense.
	inline bool believable(const screen_primaries& p)
	{
		for(const auto& [x, y] : {p.red, p.green, p.blue})
			if(!(x > 0 && y > 0.01f && x + y <= 1.0f)) return false;
		const float area = std::abs((p.green[0] - p.red[0]) * (p.blue[1] - p.red[1]) -
			(p.blue[0] - p.red[0]) * (p.green[1] - p.red[1])) / 2;
		const auto shares = rgb_to_xyz(p)[1]; // a copy: a range-for over the temporary's row would dangle
		for(const auto share : shares) // white must lie between them
			if(!(share > 0.01)) return false;
		return area > 0.07f && area < 0.25f && // BT.709 has 0.112, BT.2020 0.212
			p.red[0] > p.green[0] && p.red[0] > p.blue[0] && p.green[1] > p.red[1] && p.green[1] > p.blue[1];
	}

	// The system's handle of the screen the window is on, to notice a change; null outside Windows.
	void* screen_of(SDL_Window* window);
	// What that screen reports as its primaries; nothing outside Windows or when it's unusable.
	std::optional<screen_primaries> read_primaries(void* screen);
}
