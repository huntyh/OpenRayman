// OpenRayman is free software under the GNU General Public License, version 3.
#include "model.h"
#include "artwork.h"
#include "update.h"
#include "game_folder_file.h"
#include "pointer_cursor.h"
#include <openrayman/game/saves.h>
#include <SDL3/SDL_main.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <fstream>
#include <future>
#include <map>
#include <memory>
#include <thread>

using namespace launcher;
using namespace openrayman;
using namespace openrayman::game;
using action = options_page::action;

static std::string utf8(const fs::path& path)
{
	auto bytes = path.u8string();
	return {bytes.begin(), bytes.end()};
}
static fs::path path_from(const char* bytes) { return fs::path(reinterpret_cast<const char8_t*>(bytes)); }
static std::string native_text(ui_key key, unsigned language)
{
	constexpr unsigned columns[] = {0,1,3,4,2};
	return std::string(ui_translations()[std::size_t(key)][columns[language]]);
}
static int system_language()
{
	int result = 0, count = 0;
	if(auto** locales = SDL_GetPreferredLocales(&count)) {
		if(count && locales[0]->language) {
			std::string_view lang = locales[0]->language;
			if(lang == "fr") result = 1;
			else if(lang == "es") result = 2;
			else if(lang == "it") result = 3;
			else if(lang == "de") result = 4;
		}
		SDL_free(locales);
	}
	return result;
}
static void message(ui_key key, unsigned language, SDL_Window* window, const char* detail = nullptr)
{
	auto text = native_text(key,language);
	if(detail) text += "\n" + std::string(detail);
	SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION,"OpenRayman",text.c_str(),window);
}
static std::optional<fs::path> choose_folder(unsigned language, SDL_Window* window, const fs::path& old)
{
	for(;;) {
		// Shared with the dialog, which may still answer after we stopped waiting for it.
		struct result { std::optional<fs::path> folder; std::string error; std::atomic<bool> done = false; };
		auto shared = std::make_shared<result>();
		auto& choice = *shared;
		auto location = utf8(old);
		SDL_ShowOpenFolderDialog([](void* context, const char* const* files, int) {
			std::unique_ptr<std::shared_ptr<result>> owner(static_cast<std::shared_ptr<result>*>(context));
			auto& result = **owner;
			// No list at all is an error (Linux without a dialog program, for example), an empty
			// one is Cancel.
			if(!files) result.error = SDL_GetError();
			else if(files[0]) result.folder = path_from(files[0]);
			result.done.store(true);
		}, new std::shared_ptr<result>(shared), window, location.empty() ? nullptr : location.c_str(), false);
		while(!choice.done.load()) {
			SDL_PumpEvents();
			if(SDL_HasEvent(SDL_EVENT_QUIT)) return {}; // left in the queue: the main loop ends on it too
			SDL_Delay(20);
		}
		if(!choice.error.empty()) message(ui_key::launcher_choose,language,window,(choice.error + "\nopenrayman-launcher --game <folder>").c_str());
		if(!choice.folder) return {};
		const fs::path candidates[] = {*choice.folder};
		if(auto found = find_game(candidates)) return found;
		message(ui_key::launcher_invalid,language,window);
	}
}
static bool play(const fs::path& base, const fs::path& folder)
{
#ifdef _WIN32
	auto executable = utf8(base / "openrayman.exe");
#else
	auto executable = utf8(base / "openrayman");
	// An AppImage is unmounted when the launcher ends, with the game still running from it. Starting
	// the image file again gives the game a mount of its own (packaging/linux/AppRun).
	if(const char* image = std::getenv("APPIMAGE"); image && *image) executable = image;
#endif
	auto game = utf8(folder);
	const char* args[] = {executable.c_str(),"--game",game.c_str(),nullptr};
	auto* process = SDL_CreateProcess(args,false);
	if(!process) return false;
	SDL_DestroyProcess(process);
	return true;
}
static constexpr float first_row = 160, row_step = 60, row_height = 36;
static void draw(SDL_Renderer* renderer, artwork& art, const model& menu, const engine_options& values, bool on_notice = false)
{
	art.background();
	art.text(menu.title(unsigned(values.language)),65,46,850,true);
	auto rows = menu.rows(values);
	for(int i = 0; i < int(rows.size()); ++i) {
		float y = first_row + i*row_step;
		art.text(rows[i].text,y,row_height,830,i == menu.selected);
	}
	if(menu.notice()) {
		auto notice = ui_text(ui_key::launcher_release,unsigned(values.language));
		notice.replace(notice.find("%s"),2,menu.latest->tag.substr(1));
		const float grown = on_notice ? 3.0f : 0.0f; // it grows under the pointer
		art.text(notice,model::notice_y - grown / 2,model::notice_height + grown,830,true);
	}
	SDL_RenderPresent(renderer);
}
static bool update_preference(const fs::path& file)
{
	std::ifstream in(file);
	for(std::string line; std::getline(in,line);) {
		if(!line.empty() && line.back() == '\r') line.pop_back();
		if(line == "updates=0") return false;
	}
	return true;
}
// Whether the launcher's screen is in HDR now, so the row doesn't say On while the system has it
// off (user, 2026-12-23). It can change while the launcher is open.
static void look_at_hdr(model& menu, SDL_Window* window, const engine_options& values)
{
#ifndef _WIN32
	menu.options.hdr_from_windows = false;
#endif
	// SDL can't tell for X11 windows (Steam's console mode on Linux among them): show the setting.
	const char* driver = SDL_GetCurrentVideoDriver();
	menu.set_hdr_on_screen((driver && std::string_view(driver) == "x11") ||
		SDL_GetBooleanProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_HDR_ENABLED_BOOLEAN, false), values);
}
static void modes(model& menu, SDL_Window* window)
{
	if(!window) return;
	int count = 0;
	if(auto** list = SDL_GetFullscreenDisplayModes(SDL_GetDisplayForWindow(window),&count)) {
		menu.options.modes.clear();
		for(int i = 0; i < count; ++i) {
			auto* m = list[i];
			options_page::display_mode mode{m->w,m->h,int(std::lround(m->refresh_rate*1000))};
			if(std::ranges::find(menu.options.modes,mode) == menu.options.modes.end()) menu.options.modes.push_back(mode);
		}
		SDL_free(list);
	}
}

int main(int argc, char** argv)
{
	fs::path explicit_game, screenshot;
	page initial = page::home;
	int language_override = -1, width = 1280, height = 720;
	try {
		for(int i = 1; i < argc; ++i) {
			std::string_view arg = argv[i];
			if(i+1 >= argc) return 2;
			const char* value = argv[++i];
			if(arg == "--game") explicit_game = path_from(value);
			else if(arg == "--screenshot") screenshot = path_from(value);
			else if(arg == "--page") { auto parsed = parse_page(value); if(!parsed) return 2; initial = *parsed; }
			else if(arg == "--language") { language_override = std::stoi(value); if(language_override < 0 || language_override > 4) return 2; }
			else if(arg == "--window-size") {
				std::string size = value; auto x = size.find('x'); if(x == size.npos) return 2;
				width = std::stoi(size.substr(0,x)); height = std::stoi(size.substr(x+1));
				if(width < 320 || height < 240 || width > 8192 || height > 8192) return 2;
			} else return 2;
		}
		if(!screenshot.empty()) SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER,"dummy",SDL_HINT_OVERRIDE);
		if(!SDL_Init(SDL_INIT_VIDEO | (screenshot.empty() ? SDL_INIT_GAMEPAD : 0))) return 1;
		struct quit_sdl { ~quit_sdl() { SDL_Quit(); } } quit;
		const char* base_path = SDL_GetBasePath();
		if(!base_path) return 1;
		auto base = path_from(base_path);
		if(base.filename().empty()) base = base.parent_path();
		auto root = save_root();
		auto values = read_options(root);
		int language = language_override >= 0 ? language_override : values.language < 0 ? system_language() : values.language;
		values.language = language;
		// Screenshot runs never touch SDL's platform preference path (Windows resolves the
		// actual roaming profile through the shell, regardless of an APPDATA override).
		fs::path folder_file = screenshot.empty() ? game_folder_file() : fs::path{};
		auto saved = folder_file.empty() ? std::optional<fs::path>{} : read_game_folder(folder_file);
		auto folder = find_game(explicit_game,base,saved.value_or(fs::path{}),gog_folder());
		if(!folder) {
			if(!screenshot.empty()) return 1;
			message(ui_key::launcher_choose,unsigned(language),nullptr);
			folder = choose_folder(unsigned(language),nullptr,{});
			if(!folder) return 0;
		}
		if(screenshot.empty() && !write_game_folder(folder_file,*folder))
			message(ui_key::save_error,unsigned(language),nullptr);
		model menu;
		menu.options.vulkan_available = OPENRAYMAN_VULKAN != 0;
		menu.show(initial);
		// Beside openrayman.cfg: the program's own folder may be read-only.
		auto config = root / "launcher.cfg";
		menu.updates = screenshot.empty() ? update_preference(config) : true;

		using window_ptr = std::unique_ptr<SDL_Window,decltype(&SDL_DestroyWindow)>;
		using renderer_ptr = std::unique_ptr<SDL_Renderer,decltype(&SDL_DestroyRenderer)>;
		using surface_ptr = std::unique_ptr<SDL_Surface,decltype(&SDL_DestroySurface)>;
		window_ptr window(nullptr,SDL_DestroyWindow);
		surface_ptr surface(nullptr,SDL_DestroySurface);
		renderer_ptr renderer(nullptr,SDL_DestroyRenderer);
		if(!screenshot.empty()) {
			surface.reset(SDL_CreateSurface(width,height,SDL_PIXELFORMAT_RGBA32));
			if(surface) renderer.reset(SDL_CreateSoftwareRenderer(surface.get()));
		} else {
			window.reset(SDL_CreateWindow("OpenRayman",width,height,SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY));
			if(window) renderer.reset(SDL_CreateRenderer(window.get(),nullptr));
			use_pointer_cursor();
		}
		if(!renderer) return 1;
		SDL_SetRenderLogicalPresentation(renderer.get(),960,720,SDL_LOGICAL_PRESENTATION_LETTERBOX);
		auto art = std::make_unique<artwork>(renderer.get(),*game_data::locate(*folder));
		if(!screenshot.empty()) {
			draw(renderer.get(),*art,menu,values);
			return SDL_SaveBMP(surface.get(),utf8(screenshot).c_str()) ? 0 : 1;
		}
		modes(menu,window.get());
		std::future<std::optional<release>> pending;
		auto request_update = [&] {
			std::promise<std::optional<release>> promise;
			pending = promise.get_future();
			std::thread([promise = std::move(promise)]() mutable { promise.set_value(check_update()); }).detach();
		};
		if(menu.updates) request_update();
		bool running = true, on_notice = false;
		auto navigate = [&](action input) {
			// Read the latest engine config before modifying a single setting. Keep the system
			// language as the effective value without persisting it until a language row changes.
			auto fresh = read_options(root);
			auto before = fresh;
			if(fresh.language < 0) fresh.language = language;
			auto effective = fresh;
			auto cmd = menu.navigate(input,fresh);
			if(cmd == command::save) {
				if(fresh.language == effective.language) fresh.language = before.language;
				if(!write_options(root,fresh)) message(ui_key::save_error,unsigned(language),window.get());
				if(fresh.language >= 0) language = fresh.language;
			} else if(cmd == command::quit) running = false;
			else if(cmd == command::play) {
				if(play(base,*folder)) running = false;
				else message(ui_key::launcher_start_error,unsigned(language),window.get(),SDL_GetError());
			} else if(cmd == command::choose) {
				if(auto chosen = choose_folder(unsigned(language),window.get(),*folder)) {
					folder = chosen;
					if(!write_game_folder(folder_file,*folder)) message(ui_key::save_error,unsigned(language),window.get());
					art = std::make_unique<artwork>(renderer.get(),*game_data::locate(*folder));
				}
			} else if(cmd == command::toggle_updates) {
				menu.updates = !menu.updates;
				std::error_code ignored; fs::create_directories(root,ignored);
				std::ofstream out(config,std::ios::trunc); out << "updates=" << menu.updates << "\n"; out.close();
				if(!out) message(ui_key::save_error,unsigned(language),window.get());
				if(menu.updates && !pending.valid()) request_update();
				if(!menu.updates) menu.latest.reset();
			} else if(cmd == command::open_release && menu.latest) SDL_OpenURL(menu.latest->url.c_str());
			values = read_options(root);
			if(values.language >= 0) language = values.language;
			values.language = language;
		};
		std::map<SDL_JoystickID,SDL_Gamepad*> pads;
		std::map<SDL_JoystickID,std::pair<int,int>> sticks;
		auto open_pad = [&](SDL_JoystickID id) { if(!pads.contains(id)) if(auto* pad = SDL_OpenGamepad(id)) pads[id] = pad; };
		int count = 0;
		if(auto* ids = SDL_GetGamepads(&count)) {
			for(int i = 0; i < count; ++i) open_pad(ids[i]);
			SDL_free(ids);
		}
		while(running) {
			if(pending.valid() && pending.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
				auto latest = pending.get();
				if(menu.updates) menu.latest = std::move(latest);
			}
			SDL_Event event;
			while(running && SDL_PollEvent(&event)) {
				switch(event.type) {
				case SDL_EVENT_QUIT: running = false; break;
				case SDL_EVENT_WINDOW_DISPLAY_CHANGED: modes(menu,window.get()); break;
				case SDL_EVENT_KEY_DOWN:
					switch(event.key.key) {
					case SDLK_UP: navigate(action::up); break; case SDLK_DOWN: navigate(action::down); break;
					case SDLK_LEFT: navigate(action::left); break; case SDLK_RIGHT: navigate(action::right); break;
					case SDLK_RETURN: case SDLK_KP_ENTER: if(!event.key.repeat) navigate(action::confirm); break;
					case SDLK_ESCAPE: if(!event.key.repeat) navigate(action::back); break;
					} break;
				case SDL_EVENT_MOUSE_MOTION: case SDL_EVENT_MOUSE_BUTTON_DOWN: {
					SDL_ConvertEventToRenderCoordinates(renderer.get(),&event);
					float x = event.type == SDL_EVENT_MOUSE_MOTION ? event.motion.x : event.button.x;
					float y = event.type == SDL_EVENT_MOUSE_MOTION ? event.motion.y : event.button.y;
					on_notice = menu.on_notice(x,y);
					if(on_notice && event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_LEFT) {
						SDL_OpenURL(menu.latest->url.c_str());
						break;
					}
					int row = int((y-first_row+10)/row_step);
					if(x >= 0 && x < 960 && y >= first_row-10 && row >= 0 && row < int(menu.rows(values).size())) {
						menu.selected = row;
						if(event.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
							if(event.button.button == SDL_BUTTON_LEFT) {
								bool setting = menu.current >= page::sound && menu.current <= page::game && row < int(menu.rows(values).size())-1;
								navigate(setting && x < 480 ? action::left : action::confirm);
							} else if(event.button.button == SDL_BUTTON_RIGHT) navigate(action::back);
						}
					} break;
				}
				case SDL_EVENT_GAMEPAD_ADDED: open_pad(event.gdevice.which); break;
				case SDL_EVENT_GAMEPAD_REMOVED:
					if(auto it = pads.find(event.gdevice.which); it != pads.end()) { SDL_CloseGamepad(it->second); pads.erase(it); }
					sticks.erase(event.gdevice.which); break;
				case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
					switch(event.gbutton.button) {
					case SDL_GAMEPAD_BUTTON_DPAD_UP: navigate(action::up); break;
					case SDL_GAMEPAD_BUTTON_DPAD_DOWN: navigate(action::down); break;
					case SDL_GAMEPAD_BUTTON_DPAD_LEFT: navigate(action::left); break;
					case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: navigate(action::right); break;
					case SDL_GAMEPAD_BUTTON_SOUTH: navigate(action::confirm); break;
					case SDL_GAMEPAD_BUTTON_EAST: navigate(action::back); break;
					} break;
				case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
					auto axis = event.gaxis.axis;
					if(axis != SDL_GAMEPAD_AXIS_LEFTX && axis != SDL_GAMEPAD_AXIS_LEFTY) break;
					auto& state = sticks[event.gaxis.which];
					int& old = axis == SDL_GAMEPAD_AXIS_LEFTX ? state.first : state.second;
					int next = event.gaxis.value > 18000 ? 1 : event.gaxis.value < -18000 ? -1 : 0;
					if(next && next != old) navigate(axis == SDL_GAMEPAD_AXIS_LEFTX ? (next > 0 ? action::right : action::left) : (next > 0 ? action::down : action::up));
					old = next; break;
				}
				}
			}
			look_at_hdr(menu,window.get(),values);
			if(running) draw(renderer.get(),*art,menu,values,on_notice);
			SDL_Delay(16);
		}
		for(auto [id,pad] : pads) SDL_CloseGamepad(pad);
		return 0;
	} catch(const std::exception& e) { SDL_Log("Launcher: %s",e.what()); return 1; }
}
