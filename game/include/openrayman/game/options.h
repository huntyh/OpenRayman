#pragma once
#include <openrayman/game/screen_text.h>
#include <filesystem>
#include <span>
#include <string>

namespace openrayman::game
{
	struct engine_options
	{
		int music = 10, effects = 10, vsync = 0, fps = 0;
		int fullscreen = 0; // 0 windowed, 1 borderless, 2 exclusive (old 1 stays borderless)
		int display_width = 0, display_height = 0, refresh_millihz = 0;
		bool loading_screens = true, visual_improvements = true;
		bool cutscene_skip = true, rumble = true, button_prompts = true;
		int rumble_strength = 5;
		int antialiasing = 2; // requested MSAA sample count; 2x by default (user, 2026-11-25)
		int renderer = 0; // 0 OpenGL, 1 Vulkan (taken at the next start; --renderer and OPENRAYMAN_RENDERER override it)
		bool hdr_output = false; // Vulkan, on a screen with HDR on in Windows (user, 2026-12-22)
		int hdr_colours = 10; // colour strength of HDR output in tenths; 10 leaves the colours as they are (user, 2026-12-26)
		int language = -1; // -1: use the existing language preference/prompt
		bool operator==(const engine_options&) const = default;
	};
	engine_options read_options(const std::filesystem::path& root);
	bool write_options(const std::filesystem::path& root, const engine_options& options);
	std::optional<std::filesystem::path> read_game_folder(const std::filesystem::path& file);
	bool write_game_folder(const std::filesystem::path& file, const std::filesystem::path& folder);

	enum class option_id { sound, display, game, back, music, effects, fullscreen, display_mode, vsync, fps, loading, language, autosave, visual_improvements, cutscene_skip, rumble, rumble_strength, antialiasing, renderer, graphics, button_prompts, hdr, hdr_colours };
	struct option_entry { option_id id; };
	// Future entries belong here: cutscene bars #5, widescreen/HDR #43, controller #101.
	class options_page
	{
	public:
		enum class page { root, sound, display, graphics, game };
		enum class action { up, down, left, right, confirm, back };
		page current = page::root;
		int selected = 0;
		bool active = false;
		std::string error;
		struct display_mode { int width, height, refresh_millihz; bool operator==(const display_mode&) const = default; };
		std::vector<display_mode> modes;
		bool launcher = false; // No save slot or running renderer in the launcher.
		bool desktop_display = true;
		bool vulkan_available = false; // the build has the Vulkan renderer: show the Renderer row
		bool hdr_available = false; // Vulkan is running on a screen with HDR on: show the HDR row
		bool hdr_on_screen = true; // false: the system has HDR off now, so On has no effect and the row says so
		bool hdr_from_windows = true; // false: that system isn't Windows, and the row doesn't name it
		int running_renderer = 0; // the renderer this run uses; a different choice shows "restart to apply"
		std::span<const option_entry> entries(const engine_options& values) const;
		// Changes hdr_on_screen, which shows or hides a row, and keeps the selection on the row it is on.
		void set_hdr_on_screen(bool on, const engine_options& values);
		int row_y(std::size_t row, const engine_options& values) const;
		// Returns true when a setting changed. Back at root closes the page.
		bool navigate(action input, engine_options& values, bool& autosave, bool has_slot);
		void draw(screen_text& slots, const engine_options& values, bool autosave, unsigned slot) const;
	};
}
