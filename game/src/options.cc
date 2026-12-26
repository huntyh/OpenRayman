#include <openrayman/game/options.h>
#include <openrayman/game/ui_text.h>
#include <algorithm>
#include <charconv>
#include <fstream>
#include <optional>

namespace openrayman::game
{
	// Each row's label is the ui_key of the same number (tr(static_cast<ui_key>(entry.id))): keep the
	// two enums' first entries in the same order.
	static_assert(int(option_id::sound) == int(ui_key::sound));
	static_assert(int(option_id::display) == int(ui_key::display));
	static_assert(int(option_id::game) == int(ui_key::game));
	static_assert(int(option_id::back) == int(ui_key::back));
	static_assert(int(option_id::music) == int(ui_key::music));
	static_assert(int(option_id::effects) == int(ui_key::effects));
	static_assert(int(option_id::fullscreen) == int(ui_key::fullscreen));
	static_assert(int(option_id::display_mode) == int(ui_key::display_mode));
	static_assert(int(option_id::vsync) == int(ui_key::vsync));
	static_assert(int(option_id::fps) == int(ui_key::fps));
	static_assert(int(option_id::loading) == int(ui_key::loading));
	static_assert(int(option_id::language) == int(ui_key::language));
	static_assert(int(option_id::autosave) == int(ui_key::autosave));
	static_assert(int(option_id::visual_improvements) == int(ui_key::visual_improvements));
	static_assert(int(option_id::cutscene_skip) == int(ui_key::cutscene_skip));
	static_assert(int(option_id::rumble) == int(ui_key::rumble));
	static_assert(int(option_id::rumble_strength) == int(ui_key::rumble_strength));
	static_assert(int(option_id::antialiasing) == int(ui_key::antialiasing));
	static_assert(int(option_id::renderer) == int(ui_key::renderer));
	static_assert(int(option_id::graphics) == int(ui_key::graphics));
	static_assert(int(option_id::button_prompts) == int(ui_key::button_prompts));
	static_assert(int(option_id::hdr) == int(ui_key::hdr));
	static_assert(int(option_id::hdr_colours) == int(ui_key::hdr_colours));

	namespace
	{
		struct setting { const char* name; int engine_options::*member; int low, high; };
		constexpr setting integers[] = {{"rumble_strength", &engine_options::rumble_strength, 0, 10}, {"hdr_colours", &engine_options::hdr_colours, 5, 20}, {"music", &engine_options::music, 0, 10}, {"effects", &engine_options::effects, 0, 10},
			{"fullscreen", &engine_options::fullscreen, 0, 2},
			{"display_width", &engine_options::display_width, 0, 32768}, {"display_height", &engine_options::display_height, 0, 32768},
			{"refresh_millihz", &engine_options::refresh_millihz, 0, 1000000}, {"vsync", &engine_options::vsync, 0, 2}, {"fps_limit", &engine_options::fps, 0, 1000}, {"language", &engine_options::language, -1, 4}, {"renderer", &engine_options::renderer, 0, 1}};
		constexpr option_entry root[] = {{option_id::sound}, {option_id::display}, {option_id::graphics}, {option_id::game}, {option_id::back}};
		constexpr option_entry sound[] = {{option_id::music}, {option_id::effects}, {option_id::back}};
		constexpr int sample_counts[] = {0, 2, 4, 8};
		// Display: how the window and frames reach the screen. Graphics: how the picture is drawn.
		constexpr option_entry display[] = {{option_id::fullscreen}, {option_id::vsync}, {option_id::fps}, {option_id::back}};
		constexpr option_entry exclusive[] = {{option_id::fullscreen}, {option_id::display_mode}, {option_id::vsync}, {option_id::fps}, {option_id::back}};
		constexpr option_entry display_hdr[] = {{option_id::fullscreen}, {option_id::vsync}, {option_id::fps}, {option_id::hdr}, {option_id::back}};
		constexpr option_entry exclusive_hdr[] = {{option_id::fullscreen}, {option_id::display_mode}, {option_id::vsync}, {option_id::fps}, {option_id::hdr}, {option_id::back}};
		constexpr option_entry display_hdr_on[] = {{option_id::fullscreen}, {option_id::vsync}, {option_id::fps}, {option_id::hdr}, {option_id::hdr_colours}, {option_id::back}};
		constexpr option_entry exclusive_hdr_on[] = {{option_id::fullscreen}, {option_id::display_mode}, {option_id::vsync}, {option_id::fps}, {option_id::hdr}, {option_id::hdr_colours}, {option_id::back}};
		constexpr option_entry graphics[] = {{option_id::antialiasing}, {option_id::loading}, {option_id::visual_improvements}, {option_id::back}};
		constexpr option_entry graphics_vulkan[] = {{option_id::antialiasing}, {option_id::renderer}, {option_id::loading}, {option_id::visual_improvements}, {option_id::back}};
		constexpr option_entry launcher_game[] = {{option_id::language}, {option_id::cutscene_skip}, {option_id::rumble}, {option_id::rumble_strength}, {option_id::button_prompts}, {option_id::back}};
		constexpr option_entry game[] = {{option_id::language}, {option_id::autosave}, {option_id::cutscene_skip}, {option_id::rumble}, {option_id::rumble_strength}, {option_id::button_prompts}, {option_id::back}};
	}
	std::optional<std::filesystem::path> read_game_folder(const std::filesystem::path& file)
	{
		std::ifstream in(file);
		std::string line;
		if(std::getline(in, line) && !line.empty())
			return std::filesystem::path(reinterpret_cast<const char8_t*>(line.c_str()));
		return std::nullopt;
	}
	bool write_game_folder(const std::filesystem::path& file, const std::filesystem::path& folder)
	{
		std::ofstream out(file);
		auto utf8 = folder.u8string();
		out << std::string(utf8.begin(), utf8.end()) << "\n";
		out.close();
		return bool(out);
	}
	engine_options read_options(const std::filesystem::path& root)
	{
		engine_options result;
		std::ifstream in(root / "openrayman.cfg");
		for(std::string line; std::getline(in, line);)
		{
			auto equals = line.find('=');
			if(equals == std::string::npos) continue;
			auto key = line.substr(0, equals), number = line.substr(equals + 1);
			if(!number.empty() && number.back() == '\r') number.pop_back();
			int value = 0;
			auto parsed = std::from_chars(number.data(), number.data() + number.size(), value);
			if(parsed.ec != std::errc{} || parsed.ptr != number.data() + number.size()) continue;
			for(auto s : integers) if(key == s.name && value >= s.low && value <= s.high) result.*(s.member) = value;
			if(key == "antialiasing" && std::ranges::find(sample_counts, value) != std::end(sample_counts))
				result.antialiasing = value;
			if(value != 0 && value != 1) continue;
			if(key == "loading_screens") result.loading_screens = value != 0;
			if(key == "visual_improvements") result.visual_improvements = value != 0;
			if(key == "cutscene_skip") result.cutscene_skip = value != 0;
			if(key == "rumble") result.rumble = value != 0;
			if(key == "hdr_output") result.hdr_output = value != 0;
			if(key == "button_prompts") result.button_prompts = value != 0;
		}
		return result;
	}
	bool write_options(const std::filesystem::path& root, const engine_options& values)
	{
		std::error_code ec;
		std::filesystem::create_directories(root, ec);
		if(ec) return false;
		const auto temporary = root / "openrayman.cfg.tmp";
		std::ofstream out(temporary, std::ios::trunc);
		for(auto s : integers) out << s.name << '=' << values.*(s.member) << '\n';
		out << "antialiasing=" << values.antialiasing << '\n';
		out << "loading_screens=" << values.loading_screens << '\n';
		out << "visual_improvements=" << values.visual_improvements << '\n';
		out << "cutscene_skip=" << values.cutscene_skip << '\n';
		out << "rumble=" << values.rumble << '\n';
		out << "hdr_output=" << values.hdr_output << '\n';
		out << "button_prompts=" << values.button_prompts << '\n';
		out.close();
		if(!out) return false;
		// copy_file replaces the old file only after the complete staging file was closed.
		std::filesystem::copy_file(temporary, root / "openrayman.cfg", std::filesystem::copy_options::overwrite_existing, ec);
		if(ec) return false;
		std::filesystem::remove(temporary, ec);
		return true;
	}
	std::span<const option_entry> options_page::entries(const engine_options& values) const
	{
		switch(current) { case page::sound: return sound; case page::display: if(!desktop_display) return std::span(display).subspan(1); if((hdr_available || launcher) && values.hdr_output && hdr_on_screen && (!launcher || values.renderer == 1)) return values.fullscreen == 2 ? std::span<const option_entry>(exclusive_hdr_on) : std::span<const option_entry>(display_hdr_on); if(hdr_available || launcher) return values.fullscreen == 2 ? std::span<const option_entry>(exclusive_hdr) : std::span<const option_entry>(display_hdr); return values.fullscreen == 2 ? std::span<const option_entry>(exclusive) : std::span<const option_entry>(display); case page::graphics: return vulkan_available ? std::span<const option_entry>(graphics_vulkan) : std::span<const option_entry>(graphics); case page::game: return launcher ? std::span<const option_entry>(launcher_game) : std::span<const option_entry>(game); default: return root; }
	}
	void options_page::set_hdr_on_screen(bool on, const engine_options& values)
	{
		const auto before = entries(values);
		const auto row = std::size_t(std::max(selected, 0));
		const auto id = row < before.size() ? std::optional(before[row].id) : std::nullopt;
		hdr_on_screen = on;
		const auto after = entries(values);
		if(!id || after.empty() || (row < after.size() && after[row].id == *id)) return;
		// Its colours' row went away: the HDR row above it.
		const auto same = std::ranges::find(after, *id == option_id::hdr_colours ? option_id::hdr : *id, &option_entry::id);
		selected = same != after.end() ? int(same - after.begin()) : int(after.size()) - 1;
	}
	int options_page::row_y(std::size_t row, const engine_options& values) const
	{
		const auto count = entries(values).size();
		return 350 + int(row) * (count > 7 ? 76 : count > 6 ? 90 : 100);
	}
	bool options_page::navigate(action input, engine_options& v, bool& autosave, bool has_slot)
	{
		const int count = int(entries(v).size());
		if(count == 0) return false;
		// The page can shrink under the cursor (the display page loses rows when the mode changes).
		selected = std::clamp(selected, 0, count - 1);
		if(input == action::up) { selected = (selected + count - 1) % count; return false; }
		if(input == action::down) { selected = (selected + 1) % count; return false; }
		auto id = entries(v)[std::size_t(selected)].id;
		// Language is an action as well as a left/right value row.
		if(input == action::confirm && id == option_id::language) input = action::right;
		if(input == action::back || (input == action::confirm && id == option_id::back))
		{
			if(current == page::root) active = false;
			else { selected = current == page::sound ? 0 : current == page::display ? 1 : current == page::graphics ? 2 : 3; current = page::root; }
			return false;
		}
		if(input == action::confirm)
		{
			if(id == option_id::sound) current = page::sound;
			else if(id == option_id::display) current = page::display;
			else if(id == option_id::graphics) current = page::graphics;
			else if(id == option_id::game) current = page::game;
			else return false;
			selected = 0; return false;
		}
		if(input != action::left && input != action::right) return false;
		const int delta = input == action::left ? -1 : 1;
		auto before = v;
		switch(id)
		{
		case option_id::music: v.music = std::clamp(v.music + delta, 0, 10); break;
		case option_id::effects: v.effects = std::clamp(v.effects + delta, 0, 10); break;
		case option_id::fullscreen: v.fullscreen = (v.fullscreen + delta + 3) % 3; break;
		case option_id::display_mode:
			if(!modes.empty()) {
				auto it = std::find(modes.begin(), modes.end(), display_mode{v.display_width, v.display_height, v.refresh_millihz});
				int at = it == modes.end() ? 0 : int(it - modes.begin());
				const auto mode = modes[std::size_t((at + delta + int(modes.size())) % int(modes.size()))];
				v.display_width = mode.width; v.display_height = mode.height; v.refresh_millihz = mode.refresh_millihz;
			} break;
		case option_id::vsync: v.vsync = (v.vsync + delta + 3) % 3; break;
		case option_id::fps:
		{
			constexpr int rates[] = {0, 30, 60, 90, 120, 144, 165, 240};
			auto at = std::lower_bound(std::begin(rates), std::end(rates), v.fps);
			int index = at == std::end(rates) ? 7 : int(at - std::begin(rates));
			v.fps = rates[(index + delta + 8) % 8]; break;
		}
		case option_id::loading: v.loading_screens = !v.loading_screens; break;
		case option_id::antialiasing:
		{
			auto at = std::ranges::find(sample_counts, v.antialiasing);
			const int index = int(at - std::begin(sample_counts));
			v.antialiasing = sample_counts[(index + delta + 4) % 4];
			break;
		}
		case option_id::renderer: v.renderer = 1 - v.renderer; break;
		case option_id::visual_improvements: v.visual_improvements = !v.visual_improvements; break;
		case option_id::cutscene_skip: v.cutscene_skip = !v.cutscene_skip; break;
		case option_id::rumble: v.rumble = !v.rumble; break;
		case option_id::rumble_strength: v.rumble_strength = std::clamp(v.rumble_strength + delta, 0, 10); break;
		case option_id::hdr: if(!launcher || v.renderer == 1) v.hdr_output = !v.hdr_output; break;
		case option_id::hdr_colours: v.hdr_colours = std::clamp(v.hdr_colours + delta, 5, 20); break;
		case option_id::button_prompts: v.button_prompts = !v.button_prompts; break;
		case option_id::language: v.language = (std::max(v.language, 0) + delta + 5) % 5; break;
		case option_id::autosave: if(has_slot) { autosave = !autosave; return true; } break;
		default: break;
		}
		return !(before == v);
	}
	void options_page::draw(screen_text& slots, const engine_options& v, bool autosave, unsigned slot) const
	{
		slots.clear();
		const unsigned language = unsigned(std::max(v.language, 0));
		auto tr = [language](ui_key key) { return ui_text(key, language); };
		auto title = current == page::sound ? ui_key::sound_title : current == page::display ? ui_key::display_title : current == page::graphics ? ui_key::graphics_title : current == page::game ? ui_key::game_title : ui_key::options;
		slots.set(0, 500, 100, "/C:" + tr(title), 255, 20);
		int row = 0;
		for(auto entry : entries(v))
		{
			std::string value;
			switch(entry.id)
			{
			case option_id::music: value = std::to_string(v.music * 10) + "%"; break;
			case option_id::effects: value = std::to_string(v.effects * 10) + "%"; break;
			case option_id::fullscreen: value = tr(v.fullscreen == 0 ? ui_key::windowed : v.fullscreen == 1 ? ui_key::borderless : ui_key::exclusive); break;
			case option_id::display_mode: value = v.display_width ? std::to_string(v.display_width) + "x" + std::to_string(v.display_height) + " " + std::to_string(v.refresh_millihz / 1000) + "." + std::to_string(1000 + (v.refresh_millihz % 1000)).substr(1) + " Hz" : tr(ui_key::desktop); break;
			case option_id::vsync: value = tr(v.vsync == 0 ? ui_key::on : v.vsync == 1 ? ui_key::strict : ui_key::off); break;
			case option_id::fps: value = v.fps ? std::to_string(v.fps) : tr(ui_key::off); break;
			case option_id::loading: value = tr(v.loading_screens ? ui_key::on : ui_key::off); break;
			case option_id::antialiasing: value = v.antialiasing ? std::to_string(v.antialiasing) + "x" : tr(ui_key::off); break;
			case option_id::renderer: value = v.renderer ? "Vulkan" : "OpenGL"; break;
			case option_id::visual_improvements: value = tr(v.visual_improvements ? ui_key::on : ui_key::off); break;
			case option_id::cutscene_skip: value = tr(v.cutscene_skip ? ui_key::on : ui_key::off); break;
			case option_id::rumble: value = tr(v.rumble ? ui_key::on : ui_key::off); break;
			case option_id::rumble_strength: value = std::to_string(v.rumble_strength * 10) + "%"; break;
			case option_id::hdr: value = tr(launcher && v.renderer == 0 ? ui_key::needs_vulkan : !v.hdr_output ? ui_key::off : hdr_on_screen ? ui_key::on :
				hdr_from_windows ? ui_key::off_in_windows : ui_key::off_in_system); break;
			case option_id::hdr_colours: value = std::to_string(v.hdr_colours * 10) + "%"; break;
			case option_id::button_prompts: value = tr(v.button_prompts ? ui_key::on : ui_key::off); break;
			case option_id::language: value = ui_language_name(language); break;
			case option_id::autosave: value = tr(slot ? (autosave ? ui_key::on : ui_key::off) : ui_key::no_save); break;
			default: break;
			}
			const auto index = std::size_t(++row);
			auto label = tr(static_cast<ui_key>(entry.id)) + (value.empty() ? "" : "  " + value);
			float size = 20;
			for(; size > 7; size -= 0.5f) {
				auto metrics = screen_slot_metrics(size); int width = 0;
				for(char c : label) width += c == ' ' ? metrics.space : metrics.advance;
				if(width <= 720) break;
			}
			slots.set(index, 500, float(row_y(index - 1, v)), "/C:" + label, 255, size);
			slots.set_field(index, 7, row - 1 == selected ? 3.0f : 1.0f);
			slots.set_field(index, 1, row - 1 == selected ? 1.0f : 0.0f);
		}
		if(!error.empty()) slots.set(11, 500, 920, "/C:/O200:" + error, 255, 8);
		else if(!launcher && current == page::graphics && vulkan_available && v.renderer != running_renderer)
			slots.set(11, 500, 920, "/C:/O200:" + tr(ui_key::restart_to_apply), 255, 8);
	}
}

