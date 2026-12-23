// OpenRayman is free software under the GNU General Public License, version 3.
#pragma once
#include <SDL3/SDL.h>
#include <openrayman/game_data.h>
#include <map>

namespace launcher
{
	class artwork
	{
	public:
		artwork(SDL_Renderer* renderer, const openrayman::game_data& game);
		~artwork();
		artwork(const artwork&) = delete;
		void background();
		void text(std::string_view label, float y, float height, float max_width, bool selected);
	private:
		SDL_Renderer* renderer;
		SDL_Texture* picture = nullptr;
		std::map<int, SDL_Texture*> glyphs;
	};
}
