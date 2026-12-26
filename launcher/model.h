// OpenRayman is free software under the GNU General Public License, version 3.
#pragma once
#include <openrayman/game/options.h>
#include <openrayman/game/ui_text.h>
#include <filesystem>
#include <optional>
#include <vector>

namespace launcher
{
	namespace fs = std::filesystem;
	std::optional<fs::path> find_game(std::span<const fs::path> candidates);
	std::optional<fs::path> find_game(const fs::path& explicit_folder, const fs::path& executable_folder,
		const fs::path& saved_folder, const fs::path& gog_folder);
	bool newer(std::string_view tag, std::string_view version);
	struct release { std::string tag, url; };
	std::optional<release> parse_release(std::string_view answer);

	enum class page { home, sound, display, graphics, game, folder, updates };
	enum class command { none, play, choose, toggle_updates, open_release, quit, save };
	struct row { std::string text; };
	struct model
	{
		page current = page::home;
		int selected = 0;
		openrayman::game::options_page options;
		bool updates = true;
		std::optional<release> latest;
		std::vector<row> rows(const openrayman::game::engine_options& values) const;
		std::string title(unsigned language) const;
		// The line under the rows that tells of a newer version. A click on it opens its page.
		static constexpr float notice_y = 655, notice_height = 24;
		bool notice() const { return updates && latest && (current == page::home || current == page::updates); }
		bool on_notice(float x, float y) const { return notice() && x >= 160 && x < 800 && y >= notice_y - 10 && y < notice_y + notice_height + 10; }
		command navigate(openrayman::game::options_page::action input, openrayman::game::engine_options& values);
		void show(page target);
		void set_hdr_on_screen(bool on, const openrayman::game::engine_options& values); // the selection stays on its row
	};
	std::optional<page> parse_page(std::string_view name);
}
