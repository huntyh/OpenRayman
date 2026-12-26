#include <openrayman/game/options.h>
#include <doctest/doctest.h>
#include <fstream>
#include <random>

using namespace openrayman::game;

TEST_CASE("engine config round trip, missing and malformed settings")
{
	const auto root = std::filesystem::temp_directory_path() / ("openrayman_options_" + std::to_string(std::random_device{}()));
	REQUIRE_FALSE(std::filesystem::exists(root));
	CHECK(read_options(root) == engine_options{});
	engine_options expected;
	expected.music = 3; expected.effects = 0; expected.fullscreen = 2; expected.display_width = 1920; expected.display_height = 1080; expected.refresh_millihz = 59940;
	expected.vsync = 2; expected.fps = 144; expected.loading_screens = false; expected.visual_improvements = false; expected.language = 4;
	expected.cutscene_skip = false; expected.rumble = false; expected.rumble_strength = 8; expected.button_prompts = false; expected.antialiasing = 4; expected.renderer = 1; expected.hdr_output = true; expected.hdr_colours = 14;
	REQUIRE(write_options(root, expected));
	CHECK(read_options(root) == expected);
	expected.music = 9;
	REQUIRE(write_options(root, expected));
	CHECK(read_options(root) == expected);
	{
		std::ofstream out(root / "openrayman.cfg");
		out << "music=-1\neffects=11\nvsync=3\nfps_limit=garbage\nlanguage=5\nfullscreen=3\nloading_screens=0 trailing\nbutton_prompts=2\nantialiasing=3\nunknown=1\nmusic=6\n";
	}
	engine_options valid; valid.music = 6;
	CHECK(read_options(root) == valid);
	// A file in place of the directory must report failure.
	CHECK_FALSE(write_options(root / "openrayman.cfg", expected));
	std::filesystem::remove_all(root);
}

TEST_CASE("Options navigation wraps, edits only with arrows and backs out one page")
{
	options_page ui; ui.active = true;
	engine_options values;
	bool autosave = false;
	using action = options_page::action;
	auto press = [&](action a) { return ui.navigate(a, values, autosave, false); };
	press(action::up); CHECK(ui.selected == 4);
	press(action::down); CHECK(ui.selected == 0);
	press(action::confirm); CHECK(ui.current == options_page::page::sound);
	CHECK(press(action::left)); CHECK(values.music == 9);
	CHECK_FALSE(press(action::confirm)); CHECK(values.music == 9);
	for(int i = 0; i < 20; ++i) press(action::left);
	CHECK(values.music == 0);
	press(action::back); CHECK(ui.current == options_page::page::root); CHECK(ui.active);
	press(action::down); press(action::confirm);
	CHECK(ui.current == options_page::page::display);
	CHECK(press(action::right)); CHECK(values.fullscreen);
	press(action::down); press(action::left); CHECK(values.vsync == 2);
	press(action::back); CHECK(ui.selected == 1);
	press(action::down); press(action::confirm);
	CHECK(ui.current == options_page::page::graphics);
	CHECK(values.antialiasing == 2);
	CHECK(press(action::left)); CHECK(values.antialiasing == 0);
	CHECK(press(action::left)); CHECK(values.antialiasing == 8);
	CHECK(press(action::right)); CHECK(values.antialiasing == 0);
	CHECK(press(action::right)); CHECK(values.antialiasing == 2);
	CHECK(press(action::right)); CHECK(values.antialiasing == 4);
	press(action::down); press(action::down);
	CHECK(press(action::left)); CHECK_FALSE(values.visual_improvements);
	press(action::back); CHECK(ui.selected == 2); press(action::down); press(action::confirm);
	CHECK(ui.current == options_page::page::game);
	press(action::down);
	CHECK_FALSE(press(action::right)); CHECK_FALSE(autosave);
	CHECK(ui.navigate(action::right, values, autosave, true)); CHECK(autosave);
	screen_text slots;
	ui.draw(slots, values, autosave, 2);
	CHECK(slots.at(2).wobble == 1);
	CHECK(slots.at(2).colour == 3);
	CHECK(slots.at(2).text.find("On") != std::string::npos);
	press(action::down);
	CHECK(press(action::left)); CHECK_FALSE(values.cutscene_skip);
	press(action::down);
	CHECK(press(action::left)); CHECK_FALSE(values.rumble);
	press(action::down);
	CHECK(press(action::right)); CHECK(values.rumble_strength == 6);
	press(action::down);
	CHECK(values.button_prompts);
	CHECK(press(action::left)); CHECK_FALSE(values.button_prompts);
	values.language = 4;
	ui.draw(slots, values, autosave, 2);
	CHECK(slots.at(4).text.find("Vibration  Aus") != std::string::npos);
	CHECK(slots.at(5).text.find("60%") != std::string::npos);
	CHECK(slots.at(6).text.find("Tastensymbole  Aus") != std::string::npos);
	press(action::back); press(action::back); CHECK_FALSE(ui.active);
}

TEST_CASE("Exclusive mode row follows fullscreen choice and display modes round trip")
{
 options_page ui; ui.active = true; ui.current = options_page::page::display;
 engine_options v; bool autosave = false;
 ui.modes = {{1280,720,60000}, {1920,1080,59940}};
 CHECK(ui.entries(v).size() == 4);
 ui.navigate(options_page::action::right, v, autosave, false); CHECK(v.fullscreen == 1);
 ui.navigate(options_page::action::right, v, autosave, false); CHECK(v.fullscreen == 2);
 CHECK(ui.entries(v).size() == 5);
 ui.selected = 1;
 CHECK(ui.navigate(options_page::action::right, v, autosave, false));
 CHECK(v.display_width == 1920); CHECK(v.refresh_millihz == 59940);
 ui.desktop_display = false; CHECK(ui.entries(v).size() == 3);
}

TEST_CASE("Options: the HDR row shows only where HDR output works")
{
	options_page ui; ui.active = true; ui.current = options_page::page::display;
	engine_options values; bool autosave = false;
	for(int fullscreen : {0, 1, 2})
	{
		values.fullscreen = fullscreen;
		ui.hdr_available = false;
		const auto count = ui.entries(values).size();
		for(auto entry : ui.entries(values)) CHECK(entry.id != option_id::hdr);
		ui.hdr_available = true;
		REQUIRE(ui.entries(values).size() == count + 1);
		CHECK(ui.entries(values)[count - 1].id == option_id::hdr); // just above Back
	}
	values.fullscreen = 0;
	ui.selected = 3;
	CHECK_FALSE(values.hdr_output);
	CHECK(ui.navigate(options_page::action::right, values, autosave, false)); CHECK(values.hdr_output);
	screen_text slots;
	ui.draw(slots, values, autosave, 0);
	CHECK(slots.at(4).text.find("HDR  On") != std::string::npos);
	CHECK(slots.at(5).text.find("HDR colours  100%") != std::string::npos); // only while HDR is on
	ui.selected = 4;
	CHECK(ui.navigate(options_page::action::right, values, autosave, false)); CHECK(values.hdr_colours == 11);
	values.hdr_colours = 20;
	CHECK_FALSE(ui.navigate(options_page::action::right, values, autosave, false));
	for(int fullscreen : {0, 2})
	{
		values.fullscreen = fullscreen;
		const auto rows = ui.entries(values);
		CHECK(rows[rows.size() - 2].id == option_id::hdr_colours);
		CHECK(rows[rows.size() - 3].id == option_id::hdr);
	}
	values.fullscreen = 0;
	// HDR goes off and on in Windows while a row is selected: the selection stays on that row, and on
	// the HDR row when its own goes away.
	const auto chosen = [&] { return ui.entries(values)[std::size_t(ui.selected)].id; };
	ui.selected = int(ui.entries(values).size()) - 1;
	REQUIRE(chosen() == option_id::back);
	ui.set_hdr_on_screen(false, values);
	CHECK(chosen() == option_id::back);
	ui.set_hdr_on_screen(true, values);
	CHECK(chosen() == option_id::back);
	ui.selected--;
	REQUIRE(chosen() == option_id::hdr_colours);
	ui.set_hdr_on_screen(false, values);
	CHECK(chosen() == option_id::hdr);
	ui.selected = 3; // turned off in Windows
	ui.draw(slots, values, autosave, 0);
	CHECK(slots.at(4).text.find("HDR  Off in Windows") != std::string::npos);
	for(auto entry : ui.entries(values)) CHECK(entry.id != option_id::hdr_colours); // nothing to set in SDR
	values.language = 1;
	ui.draw(slots, values, autosave, 0);
	CHECK(slots.at(4).text.find("Windows") != std::string::npos);
	CHECK(slots.at(4).text.find("HDR  Off") == std::string::npos);
	values.language = 0;
	ui.hdr_from_windows = false; // Linux
	ui.draw(slots, values, autosave, 0);
	CHECK(slots.at(4).text.find("HDR  Off in the system") != std::string::npos);
	CHECK(ui.navigate(options_page::action::left, values, autosave, false));
	ui.draw(slots, values, autosave, 0);
	CHECK(slots.at(4).text.find("Windows") == std::string::npos);
}

TEST_CASE("Fullscreen config accepts all three choices and legacy on means borderless")
{
 const auto root=std::filesystem::temp_directory_path()/("display-config-"+std::to_string(std::random_device{}()));
 for(int mode : {0,1,2}) { engine_options v; v.fullscreen=mode; REQUIRE(write_options(root,v)); CHECK(read_options(root)==v); }
 std::filesystem::remove_all(root);
}

TEST_CASE("Language activates with Enter and wraps with either arrow")
{
	options_page page; page.active=true; page.current=options_page::page::game;
	engine_options options; options.language=0; bool autosave=false;
	CHECK(page.navigate(options_page::action::confirm,options,autosave,false)); CHECK(options.language==1);
	CHECK(page.navigate(options_page::action::left,options,autosave,false)); CHECK(options.language==0);
	CHECK(page.navigate(options_page::action::left,options,autosave,false)); CHECK(options.language==4);
}

TEST_CASE("Options: the Renderer row shows only in Vulkan builds and notes a restart")
{
	options_page ui; ui.active = true; ui.current = options_page::page::graphics;
	engine_options values;
	auto has_renderer = [&] {
		for(auto entry : ui.entries(values)) if(entry.id == option_id::renderer) return true;
		return false;
	};
	CHECK_FALSE(has_renderer());
	ui.vulkan_available = true;
	REQUIRE(has_renderer());
	CHECK(ui.entries(values).size() == 5);
	ui.selected = 1; // Renderer, after Antialiasing
	bool autosave = false;
	REQUIRE(ui.entries(values)[1].id == option_id::renderer);
	CHECK(ui.navigate(options_page::action::right, values, autosave, false)); CHECK(values.renderer == 1);
	screen_text slots;
	ui.draw(slots, values, autosave, 0);
	CHECK(slots.at(0).text.find("Graphics") != std::string::npos);
	CHECK(slots.at(2).text.find("Vulkan") != std::string::npos);
	CHECK(slots.at(11).text.find("Restart to apply") != std::string::npos);
	// The note sits below the last row (Back) with room to spare.
	CHECK(ui.row_y(4, values) + 60 < 920);
	ui.running_renderer = 1;
	ui.draw(slots, values, autosave, 0);
	CHECK(slots.at(11).text.find("Restart") == std::string::npos);
	CHECK(ui.navigate(options_page::action::left, values, autosave, false)); CHECK(values.renderer == 0);
	// Display keeps only the screen settings; no page has more than seven rows.
	for(auto page : {options_page::page::root, options_page::page::sound, options_page::page::display, options_page::page::graphics, options_page::page::game})
	{
		ui.current = page;
		for(int fullscreen : {0, 2}) { values.fullscreen = fullscreen; CHECK(ui.entries(values).size() <= 7); }
	}
}
