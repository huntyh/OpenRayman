// OpenRayman is free software under the GNU General Public License, version 3.
#include "model.h"
#include <openrayman/game_data.h>
#include <algorithm>
#include <array>
#include <charconv>
#include <cctype>

using namespace openrayman;
using namespace openrayman::game;
namespace launcher
{
	std::optional<fs::path> find_game(std::span<const fs::path> candidates)
	{
		for(const auto& folder : candidates)
			try { if(!folder.empty() && game_data::locate(folder)) return fs::absolute(folder); }
			catch(const std::exception&) {}
		return {};
	}
	std::optional<fs::path> find_game(const fs::path& explicit_folder, const fs::path& executable_folder,
		const fs::path& saved_folder, const fs::path& gog_folder)
	{
		const fs::path candidates[] = {explicit_folder, executable_folder, executable_folder.parent_path(), saved_folder, gog_folder};
		return find_game(candidates);
	}
	static std::optional<std::array<unsigned, 3>> version(std::string_view text)
	{
		std::array<unsigned, 3> parts{};
		for(std::size_t i = 0; i < parts.size(); ++i)
		{
			const auto end = text.find('.');
			if((i == 2) != (end == text.npos)) return {};
			auto part = text.substr(0, end);
			if(part.empty() || (part.size() > 1 && part.front() == '0')) return {};
			auto result = std::from_chars(part.data(), part.data() + part.size(), parts[i]);
			if(result.ec != std::errc{} || result.ptr != part.data() + part.size()) return {};
			if(end != text.npos) text.remove_prefix(end + 1);
		}
		return parts;
	}
	bool newer(std::string_view tag, std::string_view built)
	{
		if(!tag.starts_with("v")) return false;
		auto a = version(tag.substr(1)), b = version(built);
		return a && b && *a > *b;
	}

	// Read one bounded JSON object. Unknown values are validated and skipped, including nested
	// objects, so tag_name in an asset or embedded in a string cannot be mistaken for a release.
	class json
	{
		std::string_view rest;
		void whitespace() { while(!rest.empty() && std::string_view(" \t\r\n").find(rest.front()) != rest.npos) rest.remove_prefix(1); }
		bool take(char c) { whitespace(); if(rest.empty() || rest.front() != c) return false; rest.remove_prefix(1); return true; }
		bool literal(std::string_view word) { if(!rest.starts_with(word)) return false; rest.remove_prefix(word.size()); return true; }
		bool digits() { auto n = rest.size(); while(!rest.empty() && rest.front() >= '0' && rest.front() <= '9') rest.remove_prefix(1); return rest.size() != n; }
		bool number()
		{
			if(rest.starts_with("-")) rest.remove_prefix(1);
			if(rest.starts_with("0")) rest.remove_prefix(1);
			else if(!digits()) return false;
			if(rest.starts_with(".")) { rest.remove_prefix(1); if(!digits()) return false; }
			if(rest.starts_with("e") || rest.starts_with("E")) {
				rest.remove_prefix(1);
				if(rest.starts_with("+") || rest.starts_with("-")) rest.remove_prefix(1);
				if(!digits()) return false;
			}
			return true;
		}
	public:
		explicit json(std::string_view s) : rest(s) {}
		bool string(std::string& out)
		{
			if(!take('"')) return false;
			while(!rest.empty())
			{
				unsigned char c = rest.front(); rest.remove_prefix(1);
				if(c == '"') return true;
				if(c < 32) return false;
				if(c == '\\')
				{
					if(rest.empty()) return false;
					c = rest.front(); rest.remove_prefix(1);
					switch(c)
					{
					case '"': case '\\': case '/': break;
					case 'b': c = '\b'; break; case 'f': c = '\f'; break;
					case 'n': c = '\n'; break; case 'r': c = '\r'; break; case 't': c = '\t'; break;
					case 'u': {
						if(rest.size() < 4) return false;
						unsigned code = 0;
						auto p = std::from_chars(rest.data(), rest.data()+4, code, 16);
						if(p.ec != std::errc{} || p.ptr != rest.data()+4) return false;
						rest.remove_prefix(4);
						// Only ASCII is needed for tags and URLs; non-ASCII escapes cannot match them.
						c = code < 128 ? static_cast<unsigned char>(code) : 0xff;
						break;
					}
					default: return false;
					}
				}
				out += char(c);
			}
			return false;
		}
		bool value(int depth)
		{
			if(depth > 32) return false;
			whitespace();
			if(rest.empty()) return false;
			if(rest.front() == '"') { std::string ignored; return string(ignored); }
			if(take('{')) {
				if(take('}')) return true;
				do { std::string key; if(!string(key) || !take(':') || !value(depth+1)) return false; } while(take(','));
				return take('}');
			}
			if(take('[')) {
				if(take(']')) return true;
				do { if(!value(depth+1)) return false; } while(take(','));
				return take(']');
			}
			return literal("true") || literal("false") || literal("null") || number();
		}
		std::optional<release> read()
		{
			release result; bool tag = false, url = false;
			if(!take('{')) return {};
			do {
				std::string key;
				if(!string(key) || !take(':')) return {};
				if(key == "tag_name") { if(tag || !string(result.tag)) return {}; tag = true; }
				else if(key == "html_url") { if(url || !string(result.url)) return {}; url = true; }
				else if(!value(1)) return {};
			} while(take(','));
			if(!take('}')) return {};
			whitespace();
			if(!rest.empty() || !tag || !url || !result.tag.starts_with("v") || !version(std::string_view(result.tag).substr(1))) return {};
			if(!result.url.starts_with("https://github.com/huntyh/OpenRayman/") ||
				std::ranges::any_of(result.url, [](unsigned char c) { return c <= 32 || c >= 127 || c == '\\'; })) return {};
			return result;
		}
	};
	std::optional<release> parse_release(std::string_view answer)
	{
		if(answer.size() > 1024 * 1024) return {};
		return json(answer).read();
	}

	static constexpr std::array names{page::home, page::sound, page::display, page::graphics, page::game, page::folder, page::updates};
	static constexpr std::array<std::string_view, 7> page_names{"main","sound","display","graphics","game","folder","updates"};
	static constexpr std::array main_keys{ui_key::launcher_play, ui_key::sound, ui_key::display, ui_key::graphics, ui_key::game, ui_key::launcher_folder, ui_key::launcher_updates, ui_key::launcher_quit};
	std::optional<page> parse_page(std::string_view name)
	{
		auto found = std::ranges::find(page_names, name);
		if(found == page_names.end()) return {};
		return names[found - page_names.begin()];
	}
	static_assert(int(page::sound) == int(options_page::page::sound));
	static_assert(int(page::display) == int(options_page::page::display));
	static_assert(int(page::graphics) == int(options_page::page::graphics));
	static_assert(int(page::game) == int(options_page::page::game));
	void model::show(page target)
	{
		current = target; selected = 0;
		options.launcher = true;
		if(target >= page::sound && target <= page::game)
			options.current = static_cast<options_page::page>(target);
		options.selected = 0;
	}
	void model::set_hdr_on_screen(bool on, const engine_options& values)
	{
		const bool display = current == page::display;
		if(display) options.selected = selected;
		options.set_hdr_on_screen(on, values);
		if(display) selected = options.selected;
	}
	std::string model::title(unsigned lang) const
	{
		if(current == page::home) return "OpenRayman";
		return ui_text(main_keys[static_cast<std::size_t>(current)], lang);
	}
	std::vector<row> model::rows(const engine_options& values) const
	{
		unsigned lang = unsigned(std::max(values.language, 0));
		auto tr = [lang](ui_key key) { return ui_text(key, lang); };
		std::vector<row> result;
		if(current == page::home)
			for(auto key : main_keys) result.push_back({tr(key)});
		else if(current == page::folder) result = {{tr(ui_key::launcher_choose)}, {tr(ui_key::back)}};
		else if(current == page::updates) {
			result.push_back({tr(ui_key::launcher_check) + "  " + tr(updates ? ui_key::on : ui_key::off)});
			if(updates && latest) result.push_back({tr(ui_key::launcher_open_release)});
			result.push_back({tr(ui_key::back)});
		}
		else {
			screen_text slots;
			options.draw(slots, values, false, 0);
			for(std::size_t i = 1; i <= options.entries(values).size(); ++i)
				result.push_back({slots.at(i).text.substr(3)});
		}
		return result;
	}
	command model::navigate(options_page::action input, engine_options& values)
	{
		using action = options_page::action;
		int count = int(rows(values).size());
		selected = std::clamp(selected, 0, count - 1);
		if(input == action::up) selected = (selected + count - 1) % count;
		else if(input == action::down) selected = (selected + 1) % count;
		else if(input == action::back || (current != page::home && selected == count-1 && input == action::confirm)) {
			if(current == page::home) return command::quit;
			auto previous = current; show(page::home); selected = int(previous);
		}
		else if(current == page::home && input == action::confirm) {
			if(selected == 0) return command::play;
			if(selected == 7) return command::quit;
			show(names[selected]);
		}
		else if(current == page::folder && input == action::confirm) return command::choose;
		else if(current == page::updates && selected == 0) return command::toggle_updates;
		else if(current == page::updates && selected == 1 && input == action::confirm && latest) return command::open_release;
		else if(current >= page::sound && current <= page::game) {
			options.selected = selected;
			bool unused = false;
			if(input == action::confirm) input = action::right;
			if(options.navigate(input, values, unused, false)) return command::save;
		}
		return command::none;
	}
}
