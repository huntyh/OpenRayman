// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#pragma once
#include <SDL3/SDL.h>
#include <memory>
#include <string>

// Our own mouse pointer, the glove in data/cursor, for the game and the launcher. Without its
// pictures the system's pointer stays. SDL picks the picture for the display's scale.
inline void use_pointer_cursor()
{
	using surface = std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)>;
	const char* base = SDL_GetBasePath();
	const std::string folder = std::string(base ? base : "") + "data/cursor/pointer_";
	surface picture(SDL_LoadPNG((folder + "36.png").c_str()), SDL_DestroySurface);
	if(!picture)
	{
		SDL_Log("Mouse pointer not loaded: %s", SDL_GetError());
		return;
	}
	for(const char* larger : { "54.png", "72.png", "108.png" })
		if(surface image(SDL_LoadPNG((folder + larger).c_str()), SDL_DestroySurface); image)
			SDL_AddSurfaceAlternateImage(picture.get(), image.get()); // keeps its own reference
	// The fingertip. SDL frees the pointer when it quits.
	if(SDL_Cursor* cursor = SDL_CreateColorCursor(picture.get(), 7, 1)) SDL_SetCursor(cursor);
	else SDL_Log("Mouse pointer not made: %s", SDL_GetError());
}
