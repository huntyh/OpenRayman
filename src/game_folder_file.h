// OpenRayman is free software under the GNU General Public License, version 3.
#pragma once
#include <SDL3/SDL.h>
#include <filesystem>

inline std::filesystem::path game_folder_file()
{
	char* pref = SDL_GetPrefPath("OpenRayman", "OpenRayman");
	if(!pref) return {};
	auto path = std::filesystem::path(reinterpret_cast<const char8_t*>(pref)) / "game_folder.txt";
	SDL_free(pref);
	return path;
}
