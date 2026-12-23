// OpenRayman is free software under the GNU General Public License, version 3.
#include "artwork.h"
#include <openrayman/actor.h>
#include <openrayman/cnt_archive.h>
#include <openrayman/gf_texture.h>
#include <openrayman/game/screen_text.h>
#include <algorithm>
#include <memory>

using namespace openrayman;
namespace launcher
{
	static SDL_Texture* texture(SDL_Renderer* renderer, const gf_texture& image)
	{
		auto* surface = SDL_CreateSurfaceFrom(int(image.width), int(image.height), SDL_PIXELFORMAT_RGBA32,
			const_cast<std::uint8_t*>(image.rgba.data()), int(image.width * 4));
		if(!surface) return nullptr;
		auto* result = SDL_CreateTextureFromSurface(renderer, surface);
		SDL_DestroySurface(surface);
		if(result) SDL_SetTextureBlendMode(result, SDL_BLENDMODE_BLEND);
		return result;
	}
	artwork::artwork(SDL_Renderer* r, const game_data& data) : renderer(r)
	{
		std::vector<std::unique_ptr<cnt_archive>> archives;
		for(const auto& path : data.texture_archives())
			try { archives.push_back(std::make_unique<cnt_archive>(path)); }
			catch(const std::exception& e) { SDL_Log("Launcher archive: %s", e.what()); }
		for(const auto& archive : archives)
			if(auto* entry = archive->find("VigLoadMisc06.gf"))
				try { picture = texture(r, decode_gf(archive->read(*entry))); }
				catch(const std::exception& e) { SDL_Log("Launcher picture: %s", e.what()); }
		try
		{
			// The same initial object list supplies the screen-slot font in the engine. Resolve
			// actual material names from Fix instead of assuming alphabet filenames match bytes.
			auto files = load_level_files(data, "Menu");
			auto address = game::screen_slot_font_actor(files);
			std::vector<actor_object> objects;
			for(const auto* block : files.memory.blocks())
				if(address >= block->base && std::uint64_t(address) < std::uint64_t(block->base) + block->data.size())
					if(auto actor = files.memory.follow({block, address - block->base}))
						if(auto list = files.memory.follow(*actor + 0x10))
							objects = read_object_list(files.memory, *list);
			for(unsigned byte = 33; byte < 256; ++byte)
			{
				auto index = game::screen_slot_glyph_index(std::uint8_t(byte));
				if(!index || glyphs.contains(*index) || *index < 0 || std::size_t(*index) >= objects.size()) continue;
				try {
					auto physical = objects[*index].physical_object;
					if(!physical) continue;
					auto at = physical_object_geometry(files.memory, *physical);
					if(!at) continue;
					auto object = read_geometric_object(files.memory, *at);
					if(object.elements.empty() || !object.elements[0].material || !object.elements[0].material->texture) continue;
					const auto& info = *object.elements[0].material->texture;
					for(const auto& archive : archives)
						if(auto* entry = archive->find(info.cnt_path())) {
							auto image = decode_gf(archive->read(*entry));
							apply_color_key(info, image.rgba);
							if(auto* t = texture(r, image)) glyphs.emplace(*index, t);
							break;
						}
				} catch(const std::exception&) {}
			}
		}
		catch(const std::exception& e) { SDL_Log("Launcher font: %s", e.what()); }
		SDL_Log("Launcher: %zu glyphs, picture %s", glyphs.size(), picture ? "loaded" : "missing");
	}
	artwork::~artwork()
	{
		for(auto [index, t] : glyphs) SDL_DestroyTexture(t);
		if(picture) SDL_DestroyTexture(picture);
	}
	void artwork::background()
	{
		SDL_SetRenderDrawColor(renderer, 8, 12, 24, 255);
		SDL_RenderClear(renderer);
		if(!picture || glyphs.empty()) return;
		// The picture fills the whole window, not only the 4:3 area the rows are laid out in, and
		// is cropped rather than stretched. Its art has a black border inside the 640x480 file.
		int width = 0, height = 0;
		SDL_RendererLogicalPresentation mode;
		SDL_GetRenderLogicalPresentation(renderer, &width, &height, &mode);
		SDL_SetRenderLogicalPresentation(renderer, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
		int output_w = 0, output_h = 0;
		SDL_GetCurrentRenderOutputSize(renderer, &output_w, &output_h);
		float file_w, file_h; SDL_GetTextureSize(picture, &file_w, &file_h);
		SDL_FRect art{file_w * 6 / 640, file_h * 41 / 480, file_w * 628 / 640, file_h * 398 / 480};
		if(output_w > 0 && output_h > 0)
		{
			const float scale = std::max(output_w / art.w, output_h / art.h);
			const float w = output_w / scale, h = output_h / scale;
			art = {art.x + (art.w - w) / 2, art.y + (art.h - h) / 2, w, h};
			SDL_SetTextureColorMod(picture, 105, 105, 115); // darker, so the rows stay readable
			SDL_RenderTexture(renderer, picture, &art, nullptr);
		}
		SDL_SetRenderLogicalPresentation(renderer, width, height, mode);
	}
	static std::string fallback(std::string_view text)
	{
		std::string result;
		for(unsigned char c : text) {
			// SDL's debug font does not guarantee Latin-1 coverage. Preserve readability.
			if(c >= 192) {
				constexpr std::string_view latin = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
				c = latin[c-192];
			}
			result += c < 128 ? char(c) : '?';
		}
		return result;
	}
	void artwork::text(std::string_view label, float y, float height, float max_width, bool selected)
	{
		auto get = [&](unsigned char c) -> SDL_Texture* {
			auto i = game::screen_slot_glyph_index(c);
			auto found = i ? glyphs.find(*i) : glyphs.end();
			return found == glyphs.end() ? nullptr : found->second;
		};
		bool complete = !glyphs.empty() && std::ranges::all_of(label, [&](unsigned char c) { return c == ' ' || get(c); });
		const SDL_FColor bottom = selected ? SDL_FColor{1,1,120/255.f,1} : SDL_FColor{110/255.f,190/255.f,1,1};
		if(!complete) {
			auto ascii = fallback(label);
			float scale = std::min(height / 8, max_width / std::max(8.f, float(ascii.size()) * 8));
			SDL_SetRenderDrawColorFloat(renderer, bottom.r, bottom.g, bottom.b, 1);
			// Scale the debug glyphs by drawing to a small target-independent surface.
			auto* surface = SDL_CreateSurface(int(std::max<std::size_t>(1, ascii.size()) * 8), 8, SDL_PIXELFORMAT_RGBA32);
			if(!surface) return;
			auto* soft = SDL_CreateSoftwareRenderer(surface);
			if(soft) {
				SDL_SetRenderDrawColor(soft, 0,0,0,0); SDL_RenderClear(soft);
				SDL_SetRenderDrawColorFloat(soft, bottom.r,bottom.g,bottom.b,1);
				SDL_RenderDebugText(soft,0,0,ascii.c_str()); SDL_RenderPresent(soft);
				if(auto* t = SDL_CreateTextureFromSurface(renderer,surface)) {
					SDL_FRect rect{(960-surface->w*scale)/2,y,surface->w*scale,8*scale};
					SDL_SetTextureScaleMode(t, SDL_SCALEMODE_NEAREST);
					SDL_RenderTexture(renderer,t,nullptr,&rect); SDL_DestroyTexture(t);
				}
				SDL_DestroyRenderer(soft);
			}
			SDL_DestroySurface(surface);
			return;
		}
		// The engine's 640x480 slot proportions, uniformly scaled to the launcher canvas.
		auto metrics = game::screen_slot_metrics(15);
		float advance = height * (metrics.advance * 0.64f) / (metrics.height * 0.48f);
		float space = advance * metrics.space / metrics.advance;
		float width = 0;
		for(unsigned char c : label) width += c == ' ' ? space : advance;
		float factor = std::min(1.f, max_width / std::max(width,1.f));
		advance *= factor; space *= factor; height *= factor; width *= factor;
		float x = (960-width)/2;
		auto quad = [&](SDL_Texture* t,float x0,float y0,float w,float h) {
			SDL_FColor top{1,1,1,1};
			SDL_Vertex vertices[] = {{{x0,y0},top,{0,0}},{{x0+w,y0},top,{1,0}},{{x0+w,y0+h},bottom,{1,1}},
				{{x0,y0},top,{0,0}},{{x0+w,y0+h},bottom,{1,1}},{{x0,y0+h},bottom,{0,1}}};
			SDL_RenderGeometry(renderer,t,vertices,6,nullptr,0);
		};
		for(unsigned char c : label) {
			if(c == ' ') { x += space; continue; }
			float offset = float(game::screen_slot_punctuation_offset(c,int(height)));
			quad(get(c),x,y+offset,advance,height);
			if((c == 0xe7 || c == 0xc7) && get(',')) quad(get(','),x+advance*.17f,y+height*.8f,advance*.65f,height*.65f);
			x += advance;
		}
	}
}
