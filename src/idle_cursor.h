// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#pragma once
#include <cstdint>

// While playing, the mouse pointer goes away when the mouse hasn't been used for a while, and comes
// back with it. Menus take the mouse, so there it stays. Over a loading screen it never shows.
struct idle_cursor
{
	static constexpr std::uint64_t wait_ms = 2500;
	static constexpr std::uint64_t repeat_ms = 1000;
	std::uint64_t last_use = 0;
	std::uint64_t last_hide = 0;

	// `now` in milliseconds. A motion event without movement (windows get one when they open or
	// change) isn't use.
	void moved(std::uint64_t now, float dx, float dy)
	{
		if(dx != 0.0f || dy != 0.0f) last_use = now;
	}
	void used(std::uint64_t now) { last_use = now; }

	// Without the focus the pointer is on its way to another window, so it stays.
	bool visible(std::uint64_t now, bool focused, bool menu, bool loading = false) const
	{
		if(!focused) return true;
		return !loading && (menu || now - last_use < wait_ms);
	}

	// Whether to ask the desktop once more to hide the pointer. SDL asks once, and on Hyprland the
	// pointer once stayed until the mouse moved (user, 2026-12-25).
	bool hide_again(std::uint64_t now)
	{
		if(now - last_hide < repeat_ms) return false;
		last_hide = now;
		return true;
	}
};
