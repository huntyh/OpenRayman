// OpenRayman is free software under the GNU General Public License, version 3.
#include "model.h"
#include "test_util.h"
#include <doctest/doctest.h>
#include <openrayman/game_data.h>
#include <fstream>

using namespace launcher;
using namespace openrayman;
using namespace openrayman::game;

TEST_CASE("launcher checks command line, executable, parent, saved and GOG in order")
{
	const auto root = fs::current_path() / "launcher_candidates_test";
	const auto explicit_folder = root / "explicit";
	const auto executable = root / "parent" / "bin";
	const auto saved = root / "saved";
	const auto gog = root / "gog";
	const fs::path order[] = {explicit_folder, executable, executable.parent_path(), saved, gog};
	for(const auto& folder : order) {
		fs::create_directories(folder);
		// A valid empty DSB, made of just its encryption key. No original data is copied.
		std::ofstream file(folder / "Game.dsb", std::ios::binary);
		constexpr char key[4] = {};
		file.write(key, sizeof(key));
	}
	for(const auto& folder : order) {
		CHECK(find_game(explicit_folder, executable, saved, gog) == folder);
		fs::remove(folder / "Game.dsb");
	}
	CHECK_FALSE(find_game(explicit_folder, executable, saved, gog));
	for(const auto& folder : order) fs::remove(folder);
	fs::remove(root);
}

TEST_CASE("launcher finds the first valid game folder")
{
	auto game = real_game_dir();
	if(!game) return;
	auto data = game_data::locate(*game);
	REQUIRE(data);
	const fs::path first[] = {{}, *game / "not-a-game", *game, data->data_dir()};
	CHECK(find_game(first) == fs::absolute(*game));
	const fs::path second[] = {data->data_dir(), *game};
	CHECK(find_game(second) == fs::absolute(data->data_dir()));
	const fs::path bad[] = {{}, *game / "not-a-game"};
	CHECK_FALSE(find_game(bad));
}

TEST_CASE("launcher shares the UTF-8 game-folder file")
{
	const auto file = fs::current_path() / "launcher_folder_test.txt";
	const fs::path folder = fs::path(u8"Rayman éñ 日本語");
	REQUIRE(write_game_folder(file,folder));
	CHECK(read_game_folder(file) == folder);
	fs::remove(file);
	CHECK_FALSE(read_game_folder(file));
}

TEST_CASE("launcher compares numeric release versions")
{
	CHECK(newer("v0.10.0","0.9.0"));
	CHECK(newer("v1.0.0","0.99.99"));
	CHECK_FALSE(newer("v0.9.0","0.9.0"));
	CHECK_FALSE(newer("v0.8.9","0.9.0"));
	for(auto tag : {"0.10.0","v1.2","v1.2.3.4","v1.2.3-beta","v-1.0.0","v1.02.3","v999999999999.0.0","v1..3"})
		CHECK_FALSE(newer(tag,"0.1.0"));
}
TEST_CASE("launcher parses only valid release answers")
{
	auto result = parse_release(R"({"assets":[{"tag_name":"v9.9.9"}],"tag_name":"v0.10.0","html_url":"https://github.com/huntyh/OpenRayman/releases/tag/v0.10.0","body":"quoted \"text\"","draft":false})");
	REQUIRE(result);
	CHECK(result->tag == "v0.10.0");
	for(auto answer : {"", "{}", "[]", "{\"tag_name\":null}", "{\"tag_name\":\"v1.0.0\",\"html_url\":\"https://evil.example/\"}",
		"{\"tag_name\":\"v1.0.0\",\"html_url\":\"https://github.com/huntyh/OpenRayman.evil/\"}",
		"{\"tag_name\":\"v1.0.0\",\"html_url\":\"https://github.com/huntyh/OpenRayman/\",\"bad\":[1,]}",
		"{\"tag_name\":\"v1.0.0\",\"tag_name\":\"v2.0.0\",\"html_url\":\"https://github.com/huntyh/OpenRayman/\"}"})
		CHECK_FALSE(parse_release(answer));
	CHECK_FALSE(parse_release(std::string(1024*1024+1,' ')));
}
TEST_CASE("launcher pages share settings and return to main")
{
	model menu;
	engine_options values;
	values.language = 0;
	menu.options.vulkan_available = true;
	menu.show(page::home);
	using action = options_page::action;
	CHECK(menu.rows(values).size() == 8);
	for(int i = 1; i <= 6; ++i) {
		menu.selected = i;
		CHECK(menu.navigate(action::confirm,values) == command::none);
		CHECK(int(menu.current) == i);
		CHECK(menu.rows(values).size() >= 2);
		menu.navigate(action::up,values);
		CHECK(menu.selected == int(menu.rows(values).size())-1);
		menu.navigate(action::confirm,values);
		CHECK(menu.current == page::home);
		CHECK(menu.selected == i);
	}
	menu.show(page::sound);
	CHECK(menu.navigate(action::left,values) == command::save);
	CHECK(values.music == 9);
	menu.show(page::display);
	values.fullscreen = 2;
	CHECK(menu.rows(values).size() == 6);
	menu.selected = 4;
	CHECK(menu.navigate(action::right,values) == command::none);
	values.renderer = 1;
	CHECK(menu.navigate(action::right,values) == command::save);
	CHECK(values.hdr_output);
	// The setting is on, the screen's HDR may not be: the row says so, as in the game.
	auto hdr_row = [&] {
		std::string all;
		for(const auto& row : menu.rows(values)) all += row.text + "|";
		return all;
	};
	values.language = 0;
	CHECK(hdr_row().find("HDR  On|") != std::string::npos);
	menu.selected = int(menu.rows(values).size()) - 1;
	menu.set_hdr_on_screen(false, values);
	CHECK(menu.selected == int(menu.rows(values).size()) - 1); // still on Back
	CHECK(hdr_row().find("HDR  Off in Windows|") != std::string::npos);
	menu.show(page::game);
	CHECK(menu.rows(values).size() == 6);
	menu.show(page::updates);
	CHECK(menu.navigate(action::confirm,values) == command::toggle_updates);
	menu.latest = release{"v1.0.0","https://github.com/huntyh/OpenRayman/releases/latest"};
	menu.selected = 1;
	CHECK(menu.navigate(action::confirm,values) == command::open_release);
	// The line about it can be clicked, where it is shown.
	CHECK(menu.on_notice(480,665));
	CHECK_FALSE(menu.on_notice(480,620)); // Quit, on the first page
	CHECK_FALSE(menu.on_notice(20,665));
	menu.show(page::home);
	CHECK(menu.on_notice(480,665));
	menu.show(page::sound);
	CHECK_FALSE(menu.on_notice(480,665));
	menu.show(page::home);
	menu.latest.reset();
	CHECK_FALSE(menu.on_notice(480,665));
}
TEST_CASE("launcher translations cover all five languages")
{
	for(unsigned language = 0; language < 5; ++language) {
		for(int key = int(ui_key::launcher_play); key < int(ui_key::count); ++key)
			CHECK_FALSE(ui_text(ui_key(key),language).empty());
		model menu;
		engine_options values;
		values.language = int(language);
		for(int p = 0; p <= int(page::updates); ++p) {
			menu.show(page(p));
			CHECK_FALSE(menu.title(language).empty());
			for(auto row : menu.rows(values)) CHECK_FALSE(row.text.empty());
		}
	}
}
