#include "test_util.h"
#include <openrayman/actor.h>
#include <openrayman/game/dialog.h>
#include <openrayman/game/first_visit.h>
#include <openrayman/game/input.h>
#include <openrayman/game/handlers.h>
#include <openrayman/game/animation_player.h>
#include <openrayman/game/interpreter.h>
#include <openrayman/game/menu.h>
#include <openrayman/game/options.h>
#include <openrayman/game/saves.h>
#include <openrayman/game/sound_slots.h>
#include <openrayman/game/ui_text.h>
#include <doctest/doctest.h>
#include <random>
#include <fstream>

using namespace openrayman;

TEST_CASE("real data: failed Load clears the paging hands")
{
	auto dir=real_game_dir(); if(!dir) return; auto data=game_data::locate(*dir); REQUIRE(data);
	auto files=load_level_files(*data,"Menu"); auto header=read_level_header(files); scene tree(files.memory,header);
	game::live_memory memory(files.memory); game::interpreter vm(memory,header.main_actor->address());
	game::register_handlers(vm); game::register_dialog_handlers(vm); game::set_dialog_resolver(vm,files);
	auto root=std::filesystem::temp_directory_path()/("openrayman-load-fail-test-"+std::to_string(std::random_device{}())); vm.save_folder=root.string();
	for(unsigned i=1;i<=6;++i) game::write_save_slot(root,*dir,i,{}, {}, "RAY",0);
	for(unsigned i=1;i<=6;++i) { std::ofstream damaged(root/("Slot"+std::to_string(i))/"General.sav",std::ios::binary|std::ios::trunc); damaged << "damaged"; }
	auto session=std::make_shared<game::save_session>(); game::install_save_handlers(vm,files,header,tree,*dir,session);
	std::vector<std::uint32_t> actors; for(const auto& n:tree.nodes()) if(n.type==super_object_type::actor) actors.push_back(n.at.address());
	vm.set_actors(actors); game::input keys(memory,read_input_actions(files)); const auto controller=tree.node(6).at.address();
	game::menu_back_entry back; game::install_menu_back_routing(vm,keys,controller);
	vm.before_think=[&](std::uint32_t actor) {return actor==controller && back.update(vm,keys,controller);};
	const auto behaviour=[&]{ const auto mind=memory.u32(memory.u32(memory.u32(controller+4)+0xC));
		return (memory.u32(memory.u32(mind+4)+8)-memory.u32(memory.u32(memory.u32(mind))))/12; };
	const auto hands=[&]{ for(const auto& image:vm.particles().screen_images()) if(image.slot==21 || image.slot==22) return true; return false; };
	bool saw_hand=false, failed=false, returned=false; int enter_at=-1;
	for(int tick=0;tick<1800;++tick) {
		if(tick==550) { REQUIRE(game::script_menu_entry(vm,controller,1,false)); game::select_script_menu_entry(vm,controller,1,false); }
		if(behaviour()==10 && hands()) saw_hand=true;
		if(!failed && behaviour()==25) { failed=true; enter_at=tick+60; }
		if(failed && tick>enter_at && behaviour()!=25) { returned=true; CHECK_FALSE(hands()); break; }
		keys.set_key(0x1c,tick==240 || tick==600 || tick==750 || tick==enter_at); keys.step();
		game::step(vm,actors,[](std::uint32_t,const std::exception& e){FAIL(e.what());});
	}
	CHECK(saw_hand); CHECK(failed); CHECK(returned);
	std::filesystem::remove_all(root);
}

TEST_CASE("real data: Enter on a failed Load goes back to the main menu; New Game there is ours from its first tick")
{
	auto dir=real_game_dir(); if(!dir) return; auto data=game_data::locate(*dir); REQUIRE(data);
	auto files=load_level_files(*data,"Menu"); auto header=read_level_header(files); scene tree(files.memory,header);
	game::live_memory memory(files.memory); game::interpreter vm(memory,header.main_actor->address());
	game::register_handlers(vm); game::register_dialog_handlers(vm); game::set_dialog_resolver(vm,files);
	auto root=std::filesystem::temp_directory_path()/("openrayman-load-fail-name-"+std::to_string(std::random_device{}())); vm.save_folder=root.string();
	for(unsigned i=1;i<=6;++i) game::write_save_slot(root,*dir,i,{}, {}, "RAY",0);
	for(unsigned i=1;i<=6;++i) { std::ofstream damaged(root/("Slot"+std::to_string(i))/"General.sav",std::ios::binary|std::ios::trunc); damaged << "damaged"; }
	auto session=std::make_shared<game::save_session>(); game::install_save_handlers(vm,files,header,tree,*dir,session);
	std::vector<std::uint32_t> actors; for(const auto& n:tree.nodes()) if(n.type==super_object_type::actor) actors.push_back(n.at.address());
	vm.set_actors(actors); game::input keys(memory,read_input_actions(files)); const auto controller=tree.node(6).at.address();
	game::menu_back_entry back; game::install_menu_back_routing(vm,keys,controller);
	game::menu_name_editor editor; editor.bind(vm,keys,controller);
	const auto overwrite=[&]{ return session->confirmation && (session->confirmation_kind==1 || session->confirmation_kind==2); };
	vm.before_think=[&](std::uint32_t actor) {
		if(actor!=controller) return false;
		if(editor.update(vm,keys,controller,overwrite())) return false;
		return back.update(vm,keys,controller); };
	const auto behaviour=[&]{ const auto mind=memory.u32(memory.u32(memory.u32(controller+4)+0xC));
		return (memory.u32(memory.u32(mind+4)+8)-memory.u32(memory.u32(memory.u32(mind))))/12; };
	const auto reflex=[&]{ const auto mind=memory.u32(memory.u32(memory.u32(controller+4)+0xC));
		return (memory.u32(memory.u32(mind+8)+8)-memory.u32(memory.u32(memory.u32(mind)+4)))/12; };
	bool failed=false, menu=false; int enter_at=-1, again=-1, opened=-1;
	for(int tick=0;tick<2600 && opened<0;++tick) {
		if(tick==550) { REQUIRE(game::script_menu_entry(vm,controller,1,false)); game::select_script_menu_entry(vm,controller,1,false); }
		if(!failed && behaviour()==25) { failed=true; enter_at=tick+60; }
		// The press that closes the error only closes it: the main menu, not New Game's name screen.
		if(failed && tick>enter_at && again<0 && behaviour()!=25) { menu=true; again=tick+120; }
		if(failed && again<0) CHECK(reflex()!=2);
		keys.set_key(0x1c,tick==240 || tick==600 || tick==750 || tick==enter_at || tick==again); keys.step();
		game::step(vm,actors,[](std::uint32_t,const std::exception& e){FAIL(e.what());});
		editor.sync(vm,controller,overwrite());
		if(menu && tick<again) { CHECK(reflex()!=2); CHECK_FALSE(game::menu_name_screen(vm,controller)); }
		// The stock name line ("AAA") must never show: the editor is on whenever the letter reflex is.
		if(failed && reflex()==2) CHECK(editor.active());
		if(game::menu_name_screen(vm,controller)) { opened=tick; CHECK(editor.active()); }
	}
	CHECK(failed); CHECK(menu); CHECK(opened>again);
	// The game's English error reads "gale"; we correct it.
	const auto english=game::make_dialog_resolver(memory,files,0);
	for(int id : {390,391,392}) { const auto text=english(id); REQUIRE(text); CHECK(text->find("The game can't")!=std::string::npos); }
	std::error_code ignored; std::filesystem::remove_all(root,ignored);
}
TEST_CASE("real data: the main and pause menus drop the Site entry, close the gap and show the version")
{
	auto dir=real_game_dir(); if(!dir) return; auto data=game_data::locate(*dir); REQUIRE(data);
	// The main menu at start, the main menu from a game (Esc in the Hall of Doors: var24), the pause menu.
	for(int variant : {0, 1, 2}) {
		const bool pause=variant==2;
		INFO("variant ",variant);
		auto files=load_level_files(*data,pause ? "Learn_10" : "Menu"); auto header=read_level_header(files); scene tree(files.memory,header);
		game::live_memory memory(files.memory); game::interpreter vm(memory,header.main_actor->address());
		game::register_handlers(vm); game::register_dialog_handlers(vm); game::set_dialog_resolver(vm,files);
		auto root=(std::filesystem::temp_directory_path() / "openrayman-tests")/("site-entry-"+std::to_string(std::random_device{}())); vm.save_folder=root.string();
		auto session=std::make_shared<game::save_session>(); game::install_save_handlers(vm,files,header,tree,*dir,session);
		std::vector<std::uint32_t> actors; for(const auto& n:tree.nodes()) if(n.type==super_object_type::actor) actors.push_back(n.at.address());
		if(pause) game::apply_revisit_state(vm,tree,"Learn_10");
		vm.set_actors(actors); game::input keys(memory,read_input_actions(files));
		std::uint32_t controller=pause ? 0 : tree.node(6).at.address();
		const int site=pause ? 3 : 4, selected=pause ? 16 : 17;
		if(variant==1) vm.menu_request[0]=1; // as a game leaves it (343) before the Menu loads: not the boot menu
		bool shown=false;
		auto tick=[&](int key) {
			if(key) keys.set_key(key,true); keys.step(); game::step(vm,actors);
			if(pause && !controller && vm.paused()) controller=vm.screen_text().at(0).owner;
			shown=game::drop_site_entry(vm,controller,pause);
			game::show_menu_version(vm.screen_text(),shown);
			if(key) keys.set_key(key,false);
		};
		for(int i=0;i<450;++i) tick(pause ? (i>=240 && i<245 ? 1 : 0) : (i==240 && variant==0 ? 0x1c : 0)); // the boot menu asks for the language first
		REQUIRE(controller); REQUIRE(shown);
		if(!pause) { const auto first=game::resolve_dialog_value(vm,game::value::of(game::value_type::id,variant==1 ? 0x16C : 0x166)); REQUIRE(first); CHECK(vm.screen_text().at(0).text==*first); }
		CHECK_FALSE(vm.screen_text().at(std::size_t(site)).used);
		CHECK(vm.screen_text().at(game::version_slot).used);
		CHECK(vm.screen_text().at(game::version_slot).text.starts_with("OpenRayman "));
		// Five rows, a step apart and centred where the six were.
		std::vector<float> rows; for(int i=0;i<6;++i) if(i!=site) { REQUIRE(vm.screen_text().at(std::size_t(i)).used); rows.push_back(vm.screen_text().at(std::size_t(i)).y); }
		const float top=pause ? 250.0f : 300.0f;
		for(std::size_t i=0;i<rows.size();++i) CHECK(rows[i]==doctest::Approx(top+100.0f*float(i)));
		// Down from the entry above it lands on the one below it.
		REQUIRE(game::select_script_menu_entry(vm,controller,site-1,pause));
		for(int i=0;i<60;++i) tick(i>=5 && i<25 ? 0xd0 : 0);
		CHECK(vm.get_variable(controller,unsigned(selected)).as_int()==site+1);
		std::error_code ignored; std::filesystem::remove_all(root,ignored);
	}
}
TEST_CASE("Accented capitals typed with Shift become the font's accented letters")
{
	// UTF-8 for capital and small A/O/U/N with accents (Hungarian, German, Spanish keyboards).
	for(auto [capital, small] : {std::pair{"Á", "á"}, {"Ö", "ö"}, {"Ü", "ü"}, {"Ñ", "ñ"}, {"É", "é"}}) {
		std::string upper, lower; game::append_menu_name(upper, capital); game::append_menu_name(lower, small);
		CHECK_FALSE(lower.empty()); CHECK(upper == lower);
	}
}
TEST_CASE("Every custom UI key has five translations and Options follows the language")
{
	for(const auto& row : game::ui_translations()) for(auto text : row) CHECK_FALSE(text.empty());
	for(unsigned language = 0; language < 5; ++language) {
		game::options_page page; game::engine_options options; options.language = int(language);
		game::screen_text slots; page.draw(slots,options,false,0);
		CHECK(slots.at(1).text == "/C:" + game::ui_text(game::ui_key::sound,language));
		CHECK(slots.at(1).size == 20);
		game::save_session session; session.confirmation_kind = 4;
		auto prompt = game::confirmation_slots(session,language);
		CHECK(prompt.at(0).text == "/C:" + game::ui_text(game::ui_key::delete_question,language));
		CHECK(prompt.at(2).text == game::ui_text(game::ui_key::yes,language));
		CHECK(game::ui_text(game::ui_key::name_hint,language).find("/O200:") != std::string::npos);
	}
}

TEST_CASE("The butterfly perches where each menu draws its selected text")
{
	// Expected places come from each layout's own numbers, not from the measuring helper.
	using page = game::options_page::page;
	for(unsigned language = 0; language < 5; ++language) {
		INFO("language ", language);
		// Options: every row of every page is centred, so the butterfly sits at x 500 on row_y.
		for(page current : {page::root, page::sound, page::display, page::graphics, page::game}) {
			game::options_page ui; ui.active = true; ui.current = current;
			game::engine_options options; options.language = int(language);
			game::screen_text slots; ui.draw(slots, options, false, 0);
			int rows = 0;
			for(std::size_t row = 0; row + 1 < 11 && slots.at(row + 1).used; ++row, ++rows) {
				const auto [x, y] = game::menu_perch(slots, row + 1, false, ui.row_y(row, options));
				CHECK(std::abs(x - 500) <= 2);
				CHECK(y == ui.row_y(row, options));
			}
			CHECK(rows >= 2);
		}
		// Yes/No: drawn from x 390 and 560 (left edges), so each perch lies inside its word.
		game::save_session session; session.confirmation_kind = 4;
		const auto prompt = game::confirmation_slots(session, language);
		const auto advance = game::screen_slot_metrics(prompt.at(2).size).advance;
		const auto [yes_x, yes_y] = game::menu_perch(prompt, 2);
		const auto [no_x, no_y] = game::menu_perch(prompt, 3);
		CHECK(yes_x > 390); CHECK(yes_x < 390 + int(prompt.at(2).text.size()) * advance);
		CHECK(no_x > 560); CHECK(no_x < 560 + int(prompt.at(3).text.size()) * advance);
		CHECK(yes_y == 580); CHECK(no_y == 580);
	}
	// Name grid: key i is centred at 115 + 110 * column, on row 280 + 68 * row (8 columns).
	game::menu_name_editor editor;
	editor.show_grid(true);
	for(int key : {0, 1, 7, 8, 12, 25}) {
		editor.point(game::menu_name_editor::first_key_slot + key, false);
		const auto [x, y] = editor.butterfly(0);
		CHECK(std::abs(x - (115 + 110 * (key % 8))) <= 2);
		CHECK(y == 280 + 68 * (key / 8));
	}
	// Typing: on the last letter of the centred name, half a letter in from its right end.
	game::screen_text name;
	name.set(1, 500, 460, "/C:RAYMAN", 255, 25);
	const auto letter = game::screen_slot_metrics(name.at(1).display_size()).advance;
	const auto [last_x, last_y] = game::menu_perch(name, 1, true);
	CHECK(std::abs(last_x - (500 + 3 * letter - letter / 2)) <= 2);
	CHECK(last_y == 460);
	// Nothing drawn in the slot: the caller's row height, not the middle of the screen.
	CHECK(game::menu_perch(game::screen_text{}, 5, false, 437) == std::pair{500, 437});
}

TEST_CASE("real data: Menu strings, font encoding and script sound relocation")
{
	auto dir=real_game_dir(); if(!dir) return; auto data=game_data::locate(*dir); REQUIRE(data);
	auto files=load_level_files(*data,"Menu"); auto header=read_level_header(files); scene tree(files.memory,header);
	game::live_memory memory(files.memory); game::interpreter vm(memory,header.main_actor->address());
	game::register_handlers(vm); game::register_dialog_handlers(vm); game::set_dialog_resolver(vm,files);
	game::apply_sound_slots(memory,*data,"Menu");
	// The first confirm and movement nodes identified in node 6's bytecode.
	CHECK(memory.u32(0x7923e7c) == game::menu_confirm_sound);
	// Menu.snd's slots point at sound node parameters, not sound descriptors.
	unsigned confirm_count=0, move_count=0;
	for(const auto& pair:read_snd(*data->resolve("World/Levels/Menu/Menu.snd")))
		for(auto block:files.memory.blocks()) if(block->contains(pair.slot)) {
			const auto reference=files.memory.read_u32({block,pair.slot-block->base});
			if(reference==0x66c03d0) {CHECK(pair.event==game::menu_confirm_sound); ++confirm_count;}
			if(reference==0x66c03f0) {CHECK(pair.event==game::menu_move_sound); ++move_count;}
		}
	CHECK(confirm_count>0); CHECK(move_count>0);
	// Simulate the stock letter writer caching an English label before switching.
	game::remember_text_slot_source(vm,0,game::value::of(game::value_type::id,0x166));
	game::put_text_slot_source_char(vm,0,3,'X');
	for(unsigned language:{1u,2u,3u,4u,0u}) {
		vm.language=std::uint8_t(language);
		auto label=game::resolve_dialog_value(vm,game::value::of(game::value_type::id,0x166)); REQUIRE(label);
		CHECK(label == game::make_dialog_resolver(memory,files,language)(0x166));
	}
	const auto font = game::screen_slot_font_actor(files);
	const auto list = memory.u32(memory.u32(font) + 0x10), entries = memory.u32(list + 4);
	CHECK(memory.u32(entries+12*0x14+4)!=0); // comma used to compose the cedilla
	for(unsigned language=0;language<5;++language) {
		for(std::size_t key=0;key<std::size_t(game::ui_key::count);++key) {
			auto text=game::ui_text(game::ui_key(key),language);
			for(unsigned char byte:text) if(byte>127) {
				INFO("language ",language," key ",key," byte ",unsigned(byte));
				auto glyph=game::screen_slot_glyph_index(byte); REQUIRE(glyph);
				CHECK(memory.u32(entries + unsigned(*glyph)*0x14 + 4) != 0);
			}
		}
	}
	auto french=game::make_dialog_resolver(memory,files,1)(0x5031); REQUIRE(french);
	CHECK(game::screen_slot_glyph_index(0xE7) == game::screen_slot_glyph_index('C'));
	for(int bank : {0, 200, 400, 600}) {
		for(unsigned char byte : std::string(game::menu_name_accents) + "-'") {
			const auto glyph = game::screen_slot_glyph_index(byte, bank);
			REQUIRE(glyph);
			CHECK(memory.u32(entries + unsigned(*glyph)*0x14 + 4) != 0);
		}
	}
}

TEST_CASE("Save name grid, overwrite prompt and full save rows fit the menu canvas")
{
	game::menu_name_editor editor;
	game::save_session session;
	session.confirmation_kind = 1;
	session.confirmation_name = "OL\xe9-01 D'RAY";
	game::screen_text rows;
	rows.set(1, 500, 220, "/c:/o400:ABCDEFGHIJKL/o200: 100.0% /o400:31;12;25 23=59", 255, 20);
	rows.set(2, 500, 320, "/c:ABCDEFGHIJKL/o200: 100.0 /o400:31;12;25 23=59", 255, 20);
	rows.set_field(1, 4, 35); // selection normally enlarges the row
	CHECK(rows.at(1).text.starts_with("/c:/o400:"));
	CHECK(rows.at(2).text.find("100.0%") != std::string::npos);
	CHECK(rows.at(1).display_size() == rows.at(2).display_size());
	for(int width : {1600, 2000}) {
		const int height = width == 1600 ? 1200 : 1125;
		const float left = (width - height * 4 / 3) / 2.0f;
		auto check = [&](const game::screen_text& slots) {
			for(const auto& slot : slots.all()) {
				const auto bounds = game::screen_slot_rectangle(slot, width, height);
				if(bounds.width == 0) continue;
				CHECK(bounds.x >= left);
				CHECK(bounds.x + bounds.width <= width - left);
				CHECK(bounds.y >= 0);
				CHECK(bounds.y + bounds.height <= height);
			}
		};
		check(rows);
		for(unsigned language = 0; language < 5; ++language) {
			for(bool grid : {false, true}) { editor.show_grid(grid); check(editor.slots(language)); }
			check(game::confirmation_slots(session, language));
		}
	}
}

TEST_CASE("real data: the name editor takes over on the tick the screen opens; the grid follows the device")
{
	auto dir=real_game_dir(); if(!dir) return; auto data=game_data::locate(*dir); REQUIRE(data);
	for(bool pad : {false, true}) {
	auto files=load_level_files(*data,"Menu"); auto header=read_level_header(files); scene tree(files.memory,header);
	game::live_memory memory(files.memory); game::interpreter vm(memory,header.main_actor->address());
	game::register_handlers(vm); game::register_dialog_handlers(vm); game::set_dialog_resolver(vm,files);
	auto root=(std::filesystem::temp_directory_path() / "openrayman-tests")/("grid-test-"+std::to_string(std::random_device{}())); vm.save_folder=root.string();
	auto session=std::make_shared<game::save_session>(); game::install_save_handlers(vm,files,header,tree,*dir,session);
	std::vector<std::uint32_t> actors; for(const auto& n:tree.nodes()) if(n.type==super_object_type::actor) actors.push_back(n.at.address());
	vm.set_actors(actors); game::input keys(memory,read_input_actions(files)); auto controller=tree.node(6).at.address();
	game::menu_name_editor editor;
	editor.bind(vm, keys, controller);
	vm.before_think=[&](std::uint32_t actor) { if(actor == controller) editor.update(vm, keys, controller, false); return false; };
	editor.prefer_grid(pad);
	int opened = -1;
	for(int tick=0;tick<760 && opened < 0;++tick) {
		keys.set_key(0x1c,tick==240 || tick==600); keys.step();
		game::step(vm,actors,[](std::uint32_t,const std::exception& e){FAIL(e.what());});
		editor.sync(vm, controller, false); // as the frontend does after every tick
		if(game::menu_name_screen(vm,controller)) { opened = tick; CHECK(editor.active()); }
	}
	REQUIRE(opened >= 0);
	CHECK(editor.grid() == pad);
	CHECK((editor.slots(0).at(game::menu_name_editor::first_key_slot).used) == pad);
	// An arrow key (or the pad) brings the grid up; typing on a keyboard puts it away.
	keys.set_key(0xd0,true); keys.step(); game::step(vm,actors); keys.set_key(0xd0,false); keys.step(); game::step(vm,actors);
	CHECK(editor.grid());
	{ // The butterfly perches on the selected key, not beside it.
		const auto text=editor.slots(0); const auto [bx,by]=editor.butterfly(0);
		bool on_key=false;
		for(std::size_t i=game::menu_name_editor::first_key_slot;i<game::screen_text::slot_count;++i) {
			if(!text.at(i).used || text.at(i).colour!=3) continue;
			const auto r=game::screen_slot_rectangle(text.at(i),1000,750);
			on_key=float(bx)>=r.x && float(bx)<=r.x+r.width && by==int(text.at(i).y);
		}
		CHECK(on_key);
	}
	editor.type("ray");
	CHECK_FALSE(editor.grid());
	CHECK(editor.slots(0).at(1).text == "/C:RAY");
	{ // Typing: the butterfly perches on the name's last letter.
		const auto text=editor.slots(0); const auto r=game::screen_slot_rectangle(text.at(1),1000,750); const auto [bx,by]=editor.butterfly(0);
		CHECK(float(bx)>r.x+r.width*0.6f); CHECK(float(bx)<r.x+r.width); CHECK(by==int(text.at(1).y));
	}
	std::error_code ignored; std::filesystem::remove_all(root, ignored);
	}
}

TEST_CASE("real data: Esc, empty-draft B and grid Back leave name entry without saving")
{
	enum class leave { escape, pad, grid };
	for(auto route : {leave::escape, leave::pad, leave::grid}) {
	auto dir=real_game_dir(); if(!dir) return; auto data=game_data::locate(*dir); REQUIRE(data);
	auto files=load_level_files(*data,"Menu"); auto header=read_level_header(files); scene tree(files.memory,header);
	game::live_memory memory(files.memory); game::interpreter vm(memory,header.main_actor->address());
	game::register_handlers(vm); game::register_dialog_handlers(vm); game::set_dialog_resolver(vm,files);
	auto root=(std::filesystem::temp_directory_path() / "openrayman-tests")/("back-test-"+std::to_string(std::random_device{}())); vm.save_folder=root.string();
	auto session=std::make_shared<game::save_session>(); game::install_save_handlers(vm,files,header,tree,*dir,session);
	std::vector<std::uint32_t> actors; for(const auto& n:tree.nodes()) if(n.type==super_object_type::actor) actors.push_back(n.at.address());
	vm.set_actors(actors); game::input keys(memory,read_input_actions(files)); auto controller=tree.node(6).at.address();
	game::menu_back_entry back;
	game::menu_name_editor editor;
	editor.prefer_grid(route != leave::escape); // the pad routes start from a pad press, as in the game
	game::install_menu_back_routing(vm, keys, controller);
	editor.bind(vm, keys, controller);
	vm.before_think=[&](std::uint32_t actor) {
		if(actor != controller) return false;
		editor.update(vm, keys, controller, session->confirmation);
		return back.update(vm, keys, controller);
	};
	bool seen=false;
	for(int tick=0;tick<1100;++tick) {
		keys.set_key(0x1c,tick==240 || tick==600);
		keys.set_key(1,route==leave::escape && tick==920);
		keys.set_pad_button(0,11,route==leave::pad && tick==920);
		keys.step();
		if(route==leave::grid && tick==920) {
			const auto slots = editor.slots(vm.language);
			int target = -1;
			for(int i = game::menu_name_editor::first_key_slot; i < int(game::screen_text::slot_count); ++i)
				if(slots.at(i).text == game::ui_text(game::ui_key::back, vm.language)) target = i;
			REQUIRE(target >= 0);
			editor.point(target, true);
		}
		game::step(vm,actors,[](std::uint32_t,const std::exception& e){FAIL(e.what());});
		if(tick==500) CHECK_FALSE(back.active);
		if(tick==800) { REQUIRE(editor.active()); CHECK_FALSE(back.active); seen=true; }
	}
	CHECK(seen); CHECK_FALSE(game::menu_name_screen(vm,controller)); CHECK_FALSE(back.active); CHECK_FALSE(editor.active());
	CHECK(session->slot==0); CHECK_FALSE(std::filesystem::exists(root/"Slot1"));
	std::error_code ignored; std::filesystem::remove_all(root, ignored); // as the other tests here do
	}
}

TEST_CASE("real data: Load and Delete Back return through the same branch as Esc")
{
	auto dir=real_game_dir(); if(!dir) return; auto data=game_data::locate(*dir); REQUIRE(data);
	for(int entry:{1,2}) for(bool loaded:{false,true}) {
		std::uint32_t escaped=0;
		for(bool use_back:{false,true}) {
			INFO("entry ",entry," use Back ",use_back);
			auto files=load_level_files(*data,"Menu"); auto header=read_level_header(files); scene tree(files.memory,header);
			game::live_memory memory(files.memory); game::interpreter vm(memory,header.main_actor->address());
			game::register_handlers(vm); game::register_dialog_handlers(vm); game::set_dialog_resolver(vm,files);
			auto root=std::filesystem::temp_directory_path()/("openrayman-list-back-test-"+std::to_string(std::random_device{}())); vm.save_folder=root.string();
			game::write_save_slot(root,*dir,1,{}, {}, "ONE",0);
			game::write_save_slot(root,*dir,2,{}, {}, "TWO",0);
			auto session=std::make_shared<game::save_session>(); game::install_save_handlers(vm,files,header,tree,*dir,session);
			if(loaded) session->slot=1;
			std::vector<std::uint32_t> actors; for(const auto& n:tree.nodes()) if(n.type==super_object_type::actor) actors.push_back(n.at.address());
			vm.set_actors(actors); game::input keys(memory,read_input_actions(files)); const auto controller=tree.node(6).at.address();
			game::menu_back_entry back;
			game::install_menu_back_routing(vm,keys,controller);
			vm.before_think=[&](std::uint32_t actor) {return actor==controller && back.update(vm,keys,controller);};
			for(int tick=0;tick<1300;++tick) {
				if(tick==550) {
					REQUIRE(game::script_menu_entry(vm,controller,entry,false));
					game::select_script_menu_entry(vm,controller,entry,false);
					CHECK(vm.get_variable(controller,17).as_int()==entry);
				}
				if(tick==950) {
					const auto mind=memory.u32(memory.u32(memory.u32(controller+4)+0xC));
					INFO("entry ",entry," behaviour ",(memory.u32(memory.u32(mind+4)+8)-memory.u32(memory.u32(memory.u32(mind))))/12," confirmation ",session->confirmation);
					REQUIRE(back.active); if(use_back) REQUIRE(back.select(vm,controller,true));
				}
				keys.set_key(0x1c,tick==240 || tick==600 || (use_back && tick==1000));
				keys.set_key(1,!use_back && tick==1000); keys.step();
				game::step(vm,actors,[](std::uint32_t,const std::exception& e){FAIL(e.what());});
			}
			CHECK_FALSE(back.active); CHECK_FALSE(session->confirmation); CHECK(session->slot==(loaded ? 1u : 0u));
			CHECK(vm.level_request.empty());
			CHECK(std::filesystem::exists(root/"Slot1/General.sav"));
			const auto mind=memory.u32(memory.u32(memory.u32(controller+4)+0xC));
			const auto behaviour=memory.u32(memory.u32(mind+4)+8);
			if(use_back) CHECK(behaviour==escaped); else escaped=behaviour;
			std::filesystem::remove_all(root);
		}
	}
}

TEST_CASE("real data: the Menu's 'game loaded successfully' is skipped and its Enter pressed for the player")
{
	auto dir=real_game_dir(); if(!dir) return; auto data=game_data::locate(*dir); REQUIRE(data);
	auto files=load_level_files(*data,"Menu"); auto header=read_level_header(files); scene tree(files.memory,header);
	game::live_memory memory(files.memory); game::interpreter vm(memory,header.main_actor->address());
	game::register_handlers(vm);
	auto root=std::filesystem::temp_directory_path()/("openrayman-loaded-test-"+std::to_string(std::random_device{}())); vm.save_folder=root.string();
	auto session=std::make_shared<game::save_session>(); game::install_save_handlers(vm,files,header,tree,*dir,session);
	const auto controller=tree.node(6).at.address();
	const auto confirm=read_input_actions(files).first.address()+9*input_action_size;
	// Menu behaviour 10/12 shows text 0x184 after function 91, then behaviour 15 waits for Enter.
	CHECK(vm.on_screen_text(controller,game::value::of(game::value_type::id,0x184)));
	CHECK_FALSE(vm.on_input_condition(controller,45,confirm).has_value()); // the showing behaviour isn't answered
	const auto mind=memory.u32(memory.u32(memory.u32(controller+4)+0xC));
	const auto intelligence=memory.u32(mind+4);
	memory.write<std::uint32_t>(intelligence+8,memory.u32(intelligence+8)+12); // behaviour 15 now runs
	CHECK(vm.on_input_condition(controller,45,confirm)==std::optional<bool>(true));
	CHECK_FALSE(vm.on_input_condition(controller,45,confirm).has_value()); // once
	std::filesystem::remove_all(root);
}

TEST_CASE("real data: a failed Delete shows the game's error and Enter goes back")
{
	auto dir=real_game_dir(); if(!dir) return; auto data=game_data::locate(*dir); REQUIRE(data);
	auto files=load_level_files(*data,"Menu"); auto header=read_level_header(files); scene tree(files.memory,header);
	game::live_memory memory(files.memory); game::interpreter vm(memory,header.main_actor->address());
	game::register_handlers(vm); game::register_dialog_handlers(vm); game::set_dialog_resolver(vm,files);
	auto root=std::filesystem::temp_directory_path()/("openrayman-delete-fail-test-"+std::to_string(std::random_device{}())); vm.save_folder=root.string();
	game::write_save_slot(root,*dir,1,{}, {}, "RAY",0);
	game::write_save_slot(root,*dir,2,{}, {}, "TWO",0);
	auto session=std::make_shared<game::save_session>(); game::install_save_handlers(vm,files,header,tree,*dir,session);
	session->slot=1; // a loaded game: the menu offers Save, Load, Delete, ..., Abandon (user, 2026-11-25)
	std::vector<std::uint32_t> actors; for(const auto& n:tree.nodes()) if(n.type==super_object_type::actor) actors.push_back(n.at.address());
	vm.set_actors(actors); game::input keys(memory,read_input_actions(files)); const auto controller=tree.node(6).at.address();
	game::menu_back_entry back; game::install_menu_back_routing(vm,keys,controller);
	vm.before_think=[&](std::uint32_t actor) {return actor==controller && back.update(vm,keys,controller);};
	const auto behaviour=[&]{ const auto mind=memory.u32(memory.u32(memory.u32(controller+4)+0xC));
		return (memory.u32(memory.u32(mind+4)+8)-memory.u32(memory.u32(memory.u32(mind))))/12; };
	bool asked=false, failed=false; int enter_at=-1;
	for(int tick=0;tick<2600;++tick) {
		if(tick==550) { REQUIRE(game::script_menu_entry(vm,controller,2,false)); game::select_script_menu_entry(vm,controller,2,false); }
		if(!asked && session->confirmation) {
			asked=true; std::filesystem::remove_all(root/"Slot1"); std::filesystem::remove_all(root/"Slot2"); // 92 fails now
			game::update_save_ui(*session,root,false,false,false); session->confirmation_choice=true;
			game::update_save_ui(*session,root,false,false,true);
		}
		if(asked && !failed && behaviour()==26) { failed=true; enter_at=tick+60; }
		const bool enter=tick==240 || tick==600 || (!asked && tick>=700 && tick%100==0) || tick==enter_at;
		keys.set_key(0x1c,enter); keys.step();
		game::step(vm,actors,[](std::uint32_t,const std::exception& e){FAIL(e.what());});
	}
	INFO("behaviour ",behaviour()," confirmation ",session->confirmation);
	CHECK(asked); CHECK(failed);
	CHECK(behaviour()!=26);          // Enter left the error screen
	CHECK_FALSE(session->confirmation);
	std::filesystem::remove_all(root);
}

TEST_CASE("real data: Delete removes the chosen save among six, with one loaded")
{
	auto dir=real_game_dir(); if(!dir) return; auto data=game_data::locate(*dir); REQUIRE(data);
	auto files=load_level_files(*data,"Menu"); auto header=read_level_header(files); scene tree(files.memory,header);
	game::live_memory memory(files.memory); game::interpreter vm(memory,header.main_actor->address());
	game::register_handlers(vm); game::register_dialog_handlers(vm); game::set_dialog_resolver(vm,files);
	auto root=std::filesystem::temp_directory_path()/("openrayman-delete-six-test-"+std::to_string(std::random_device{}())); vm.save_folder=root.string();
	const char* names[]={"RAY","AAA","8AA","9AA","98C","TES"};
	for(unsigned i=0;i<6;++i) game::write_save_slot(root,*dir,i+1,{}, {}, names[i],0);
	auto session=std::make_shared<game::save_session>(); game::install_save_handlers(vm,files,header,tree,*dir,session);
	session->slot=1;
	std::vector<std::uint32_t> actors; for(const auto& n:tree.nodes()) if(n.type==super_object_type::actor) actors.push_back(n.at.address());
	vm.set_actors(actors); game::input keys(memory,read_input_actions(files)); const auto controller=tree.node(6).at.address();
	game::menu_back_entry back; game::install_menu_back_routing(vm,keys,controller);
	vm.before_think=[&](std::uint32_t actor) {return actor==controller && back.update(vm,keys,controller);};
	bool asked=false;
	for(int tick=0;tick<2600;++tick) {
		if(tick==550) { REQUIRE(game::script_menu_entry(vm,controller,2,false)); game::select_script_menu_entry(vm,controller,2,false); }
		if(!asked && session->confirmation) {
			asked=true;
			INFO("row var17 ",vm.get_variable(controller,17).as_int()," page var31 type ",vm.get_variable(controller,31).type," word ",vm.get_variable(controller,31).word());
			game::update_save_ui(*session,root,false,false,false); session->confirmation_choice=true;
			game::update_save_ui(*session,root,false,false,true);
		}
		const bool enter=tick==240 || tick==600 || (!asked && tick>=700 && tick%100==0);
		keys.set_key(0x1c,enter); keys.step();
		game::step(vm,actors,[](std::uint32_t,const std::exception& e){FAIL(e.what());});
	}
	INFO("error: ",session->error);
	CHECK(asked);
	CHECK(session->error.empty());
	unsigned left=0; for(unsigned i=1;i<=6;++i) left+=std::filesystem::exists(root/("Slot"+std::to_string(i))/"General.sav");
	CHECK(left==5);
	std::filesystem::remove_all(root);
}

TEST_CASE("real data: with five saves the Delete list has no extra page past the last save")
{
	auto dir=real_game_dir(); if(!dir) return; auto data=game_data::locate(*dir); REQUIRE(data);
	for(unsigned count : {5u, 6u}) {
	INFO(count," saves");
	auto files=load_level_files(*data,"Menu"); auto header=read_level_header(files); scene tree(files.memory,header);
	game::live_memory memory(files.memory); game::interpreter vm(memory,header.main_actor->address());
	game::register_handlers(vm); game::register_dialog_handlers(vm); game::set_dialog_resolver(vm,files);
	auto root=std::filesystem::temp_directory_path()/("openrayman-delete-pages-test-"+std::to_string(std::random_device{}())); vm.save_folder=root.string();
	const char* names[]={"RAY","AAA","8AA","9AA","98C","TES","SEV"};
	for(unsigned i=0;i<count;++i) game::write_save_slot(root,*dir,i+1,{}, {}, names[i],0);
	auto session=std::make_shared<game::save_session>(); game::install_save_handlers(vm,files,header,tree,*dir,session);
	std::vector<std::uint32_t> actors; for(const auto& n:tree.nodes()) if(n.type==super_object_type::actor) actors.push_back(n.at.address());
	vm.set_actors(actors); game::input keys(memory,read_input_actions(files)); const auto controller=tree.node(6).at.address();
	game::menu_back_entry back; game::install_menu_back_routing(vm,keys,controller);
	vm.before_think=[&](std::uint32_t actor) {return actor==controller && back.update(vm,keys,controller);};
	int listed=-1, max_page=0, load_last_page=-1, load_max_page=0;
	for(int tick=0;tick<2600;++tick) {
		if(tick==550) { REQUIRE(game::script_menu_entry(vm,controller,2,false)); game::select_script_menu_entry(vm,controller,2,false); }
		if(listed<0 && tick>600 && back.active) listed=tick;
		const int t=listed<0 ? -1 : tick-listed;
		if(t>=0 && t<500) max_page=std::max(max_page,vm.get_variable(controller,31).as_int());
		// Then Esc back to the main menu, into Load, and right twice there: Load must page as before
		// (Delete's lowered page count used to stay, and Load was stuck on one page, 2026-11-26).
		if(t==700) { REQUIRE(game::script_menu_entry(vm,controller,1,false)); game::select_script_menu_entry(vm,controller,1,false); }
		if(t>=760) { load_last_page=vm.get_variable(controller,30).as_int(); load_max_page=std::max(load_max_page,vm.get_variable(controller,31).as_int()); }
		keys.set_key(0xCD, (t>=100 && t<115) || (t>=300 && t<315) || (t>=900 && t<915) || (t>=1100 && t<1115)); // right, twice in each list
		keys.set_key(0x01, t>=500 && t<510); // Esc leaves Delete
		keys.set_key(0x1c, tick==240 || tick==600 || t==750); keys.step();
		game::step(vm,actors,[](std::uint32_t,const std::exception& e){FAIL(e.what());});
	}
	CHECK(listed>0);
	CHECK(max_page==(count==5 ? 0 : 1)); // every save is listed (ours): five fit on the first page, a 6th needs a second
	CHECK(load_last_page==(count==5 ? 0 : 1)); // Load pages as before after a visit to Delete
	CHECK(load_max_page==(count==5 ? 0 : 1));
	std::filesystem::remove_all(root);
	}
}

TEST_CASE("real data: the controller's A turns dialogue pages only while asked, and stays jump")
{
	auto dir=real_game_dir(); if(!dir) return; auto data=game_data::locate(*dir); REQUIRE(data);
	auto files=load_level_files(*data,"Mapmonde");
	game::live_memory memory(files.memory);
	game::input keys(memory,read_input_actions(files));
	auto counter=[&](std::size_t action) { return memory.read<std::int32_t>(keys.action(action)+input_action::counter); };
	keys.set_pad_button(0,11,true); keys.step();
	CHECK(counter(10)>0);   // A jumps
	CHECK(counter(21)<0);   // but doesn't turn a page
	keys.set_extra_button(21,0,11,true); keys.step();
	CHECK(counter(10)>0);   // still jumps (the Hall's doors)
	CHECK(counter(21)==1);  // and turns the page
	keys.set_extra_button(21,0,11,false); keys.step();
	CHECK(counter(21)<0);
}

TEST_CASE("real data: gamepad Back/Select reaches the F1 actions (22 and 23), including holding")
{
	auto dir=real_game_dir(); if(!dir) return; auto data=game_data::locate(*dir); REQUIRE(data);
	auto files=load_level_files(*data,"Learn_10");
	game::live_memory memory(files.memory);
	game::input keys(memory,read_input_actions(files));
	auto counter=[&](std::size_t action) { return memory.read<std::int32_t>(keys.action(action)+input_action::counter); };

	keys.set_extra_button(22,0,game::input::select_button,true);
	keys.set_extra_button(23,0,game::input::select_button,true);
	keys.step();
	CHECK(counter(22)<0);
	CHECK(counter(23)<0);

	// Pressing Back/Select triggers press edge (counter == 1) on both F1 actions.
	keys.set_pad_button(0,game::input::select_button,true);
	keys.step();
	CHECK(counter(22)==1);
	CHECK(counter(23)==1);

	// Holding keeps incrementing the counter (needed for holding 1.5 s at a Murfy stone).
	for(int tick=2; tick<=5; ++tick)
	{
		keys.step();
		CHECK(counter(22)==tick);
		CHECK(counter(23)==tick);
	}

	// Releasing triggers release edge (counter == -1), then counts down.
	keys.set_pad_button(0,game::input::select_button,false);
	keys.step();
	CHECK(counter(22)==-1);
	CHECK(counter(23)==-1);
	keys.step();
	CHECK(counter(22)==-2);
	CHECK(counter(23)==-2);

	// Keyboard F1 (DirectInput 0x3B) still works independently alongside the pad route.
	keys.set_key(0x3B,true);
	keys.step();
	CHECK(counter(22)==1);
	CHECK(counter(23)==1);
	keys.set_pad_button(0,game::input::select_button,true);
	keys.step();
	keys.set_pad_button(0,game::input::select_button,false);
	keys.step();
	CHECK(counter(22)==3);
	CHECK(counter(23)==3);
	keys.set_key(0x3B,false);
	keys.step();
	CHECK(counter(22)==-1);
	CHECK(counter(23)==-1);
}

TEST_CASE("real data: the Delete list shows every save, the newest first in yellow")
{
	auto dir=real_game_dir(); if(!dir) return; auto data=game_data::locate(*dir); REQUIRE(data);
	auto files=load_level_files(*data,"Menu"); auto header=read_level_header(files); scene tree(files.memory,header);
	game::live_memory memory(files.memory); game::interpreter vm(memory,header.main_actor->address());
	game::register_handlers(vm); game::register_dialog_handlers(vm); game::set_dialog_resolver(vm,files);
	auto root=std::filesystem::temp_directory_path()/("openrayman-delete-all-test-"+std::to_string(std::random_device{}())); vm.save_folder=root.string();
	const char* names[]={"RAY","AAA","8AA","9AA","OL\xe9-01 D'RAY"};
	for(unsigned i=0;i<5;++i) game::write_save_slot(root,*dir,i+1,{}, {}, names[i],i == 4 ? 1000 : 0);
	// Newest first: make the slots' file times differ.
	const auto now=std::filesystem::file_time_type::clock::now();
	for(unsigned i=0;i<5;++i) std::filesystem::last_write_time(root/("Slot"+std::to_string(i+1))/"General.sav",now-std::chrono::minutes(10-i));
	auto session=std::make_shared<game::save_session>(); game::install_save_handlers(vm,files,header,tree,*dir,session);
	std::vector<std::uint32_t> actors; for(const auto& n:tree.nodes()) if(n.type==super_object_type::actor) actors.push_back(n.at.address());
	vm.set_actors(actors); game::input keys(memory,read_input_actions(files)); const auto controller=tree.node(6).at.address();
	game::menu_back_entry back; game::install_menu_back_routing(vm,keys,controller);
	vm.before_think=[&](std::uint32_t actor) {return actor==controller && back.update(vm,keys,controller);};
	std::vector<std::string> rows;
	for(int tick=0;tick<1000;++tick) {
		if(tick==550) { REQUIRE(game::script_menu_entry(vm,controller,2,false)); game::select_script_menu_entry(vm,controller,2,false); }
		if(tick==900) {
			for(std::size_t s=1;s<=5;++s) rows.push_back(vm.screen_text().at(s).used ? vm.screen_text().at(s).text : std::string());
			CHECK(vm.screen_text().at(1).display_size() == 13);
		}
		keys.set_key(0x1c, tick==240 || tick==600); keys.step();
		game::step(vm,actors,[](std::uint32_t,const std::exception& e){FAIL(e.what());});
	}
	REQUIRE(rows.size()==5);
	CHECK(rows[0].starts_with("/C:/o400:OL\xe9-01 D'RAY/o200: 100.0% /o400:"));
	CHECK(rows[1].starts_with("/C:9AA/o200:"));
	CHECK(rows[4].starts_with("/C:RAY/o200:"));        // and the oldest still fits
	std::filesystem::remove_all(root);
}

TEST_CASE("real data: F1 Knowledge of the World opens, pages with 0x1C, ignores text hover, and closes once (card #38)")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data, "Chase_10");
	auto header = read_level_header(files);
	scene tree(files.memory, header);
	animation_bank bank = read_animation_bank(files);
	game::live_memory memory(files.memory);
	REQUIRE(header.main_actor);
	game::interpreter vm(memory, header.main_actor->address());
	game::register_handlers(vm);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(game::world_collision(static_collision(files.memory, tree, true), memory));
	vm.set_animations(&bank);
	{
		std::vector<std::uint32_t> always_wake;
		for(const auto& so : header.always_wake) always_wake.push_back(so.address());
		vm.set_always_wake(std::move(always_wake));
	}
	game::install_level_events(memory, bank);
	game::apply_sound_slots(memory, *data, "Chase_10");
	for(const auto& e : read_actors(files.memory, tree, bank).actors)
		game::set_global_placement(memory, tree.node(e.node).at.address(), e.world);

	std::vector<std::uint32_t> fix_actors;
	for(const auto& placed : header.placements) fix_actors.push_back(placed.super_object.address());
	for(std::uint32_t bit : game::start_story_bits("Chase_10", false)) vm.set_story_bit(fix_actors, bit);
	// 50 yellow Lums + story bit 1399 (Knowledge unlocked) -> 2 pages unlocked.
	for(std::uint32_t bit = 1; bit <= 50; ++bit) vm.set_story_bit(fix_actors, bit);
	vm.set_story_bit(fix_actors, 1399);

	std::vector<std::uint32_t> actors;
	for(const auto& n : tree.nodes())
		if(n.type == super_object_type::actor) actors.push_back(n.at.address());
	vm.set_actors(actors);
	game::apply_revisit_state(vm, tree, "Chase_10");

	const auto* fix_objects = files.memory.find({0x04, 0}); REQUIRE(fix_objects);
	const std::uint32_t pause_actor = fix_objects->base + 0x13E64;
	std::uint32_t controller = 0;
	for(auto so : actors) if(vm.actor_of(so) == pause_actor) { controller = so; break; }
	REQUIRE(controller != 0);

	game::input keys(memory, read_input_actions(files));
	game::install_pause_input_routing(vm, keys, controller);

	const auto behaviour_of = [&](std::uint32_t so) {
		const auto mind = memory.u32(memory.u32(memory.u32(so + 4) + 0xC));
		const auto list = memory.u32(memory.u32(memory.u32(mind)));
		return (memory.u32(memory.u32(mind + 4) + 8) - list) / 12;
	};
	const auto rayman = header.main_actor->address();
	const auto step_tick = [&] {
		keys.step();
		game::step(vm, actors, [](std::uint32_t, const std::exception& e) { FAIL(e.what()); });
	};

	// 1. Settle into gameplay, then hold F1 (DirectInput 0x3B) until Knowledge of the World opens.
	bool saw_zoom = false, saw_thinking = false;
	int opened_tick = -1;
	for(int tick = 0; tick < 250; ++tick)
	{
		keys.set_key(0x3B, tick >= 120 && tick < 230);
		step_tick();
		if(behaviour_of(controller) == 12) saw_zoom = true;
		if(behaviour_of(rayman) == 42) saw_thinking = true;
		if(opened_tick < 0 && behaviour_of(controller) == 10) opened_tick = tick;
	}
	CHECK(saw_zoom);
	CHECK(saw_thinking);
	REQUIRE(opened_tick >= 120);
	CHECK(game::pause_knowledge_open(vm, controller));
	CHECK(vm.paused());
	CHECK(vm.effects_paused);

	// Slots 0..3 hold the page body, rank title, Lum counter, and page arrows; none are hover-selectable menu rows.
	for(int slot = 0; slot < 4; ++slot)
	{
		CHECK(vm.screen_text().at(std::size_t(slot)).used);
		CHECK_FALSE(vm.screen_text().at(std::size_t(slot)).text.empty());
		CHECK_FALSE(game::script_menu_entry(vm, controller, slot, true));
	}
	const int page_initial = vm.get_variable(controller, 67).as_int();
	REQUIRE(page_initial >= 2);
	const std::string text_initial = vm.screen_text().at(0).text;
	CHECK(vm.screen_text().at(2).text.find("LUMS") != std::string::npos);
	// Every page starts at x 80. Its actor also draws the gauges, whose counters keep to the screen's
	// edges in a wide window; a page has more than one line, so it is no counter and stays put.
	CHECK(vm.screen_text().at(0).x == 80);
	CHECK(game::has_line_break(vm.screen_text().at(0).text));

	// 2. Keyboard Left turns to previous page and queues sound event 0x0000001C (Menu1.wav).
	vm.take_sounds();
	bool played_page_sound = false;
	for(int tick = 0; tick < 20; ++tick)
	{
		keys.set_key(0xCB, tick < 3);
		step_tick();
		for(const auto& s : vm.take_sounds())
			if(s.event == 0x0000001Cu && s.procedure == 119) played_page_sound = true;
	}
	CHECK(played_page_sound);
	CHECK(vm.get_variable(controller, 67).as_int() == page_initial - 1);
	CHECK(vm.screen_text().at(0).text != text_initial);

	// 3. Gamepad Right (via knowledge_right_button routed onto action 4) turns back and plays 0x0000001C.
	keys.set_extra_button(4, 0, game::input::knowledge_right_button, true);
	played_page_sound = false;
	for(int tick = 0; tick < 20; ++tick)
	{
		keys.set_pad_button(0, game::input::knowledge_right_button, tick < 3);
		step_tick();
		for(const auto& s : vm.take_sounds())
			if(s.event == 0x0000001Cu && s.procedure == 119) played_page_sound = true;
	}
	keys.set_extra_button(4, 0, game::input::knowledge_right_button, false);
	CHECK(played_page_sound);
	CHECK(vm.get_variable(controller, 67).as_int() == page_initial);
	CHECK(vm.screen_text().at(0).text == text_initial);

	// 4. Pressing and holding F1 while open closes once and stays in behaviour 11 until F1 is released
	// (no close-and-reopen or thinking-mode jerk).
	for(int tick = 0; tick < 25; ++tick)
	{
		keys.set_key(0x3B, true);
		step_tick();
		CHECK_FALSE(vm.paused());
		CHECK_FALSE(vm.effects_paused);
		CHECK_FALSE(game::pause_knowledge_open(vm, controller));
		CHECK(behaviour_of(controller) == 11);
		CHECK(behaviour_of(rayman) != 42);
	}
	keys.set_key(0x3B, false);
	step_tick();
	step_tick();
	CHECK(behaviour_of(controller) == 1);

	// 5. Releasing and holding F1 again opens Knowledge of the World again, and Esc closes it once.
	int reopened_tick = -1;
	for(int tick = 0; tick < 130; ++tick)
	{
		keys.set_key(0x3B, tick < 115);
		step_tick();
		if(reopened_tick < 0 && behaviour_of(controller) == 10) reopened_tick = tick;
	}
	REQUIRE(reopened_tick >= 0);
	CHECK(vm.paused());
	for(int tick = 0; tick < 15; ++tick)
	{
		keys.set_key(0x01, tick < 10); // Esc held 10 ticks, then released
		step_tick();
		CHECK_FALSE(vm.paused());
		CHECK_FALSE(game::pause_knowledge_open(vm, controller));
	}
	CHECK(behaviour_of(controller) == 1);

	// 6. The press that closes it stays with the screen: pad button 11 (B in a menu) doesn't make
	// Rayman jump, 10 (A) and Space don't shoot, whether tapped or held. A new press works again.
	const auto shots = [&] { return vm.generated().alive().size(); };
	for(const int length : { 1, 12 })
		for(int way = 0; way < 3; ++way)
		{
			CAPTURE(way); CAPTURE(length);
			const auto press = [&](bool down) {
				if(way == 2) keys.set_key(0x39, down);
				else keys.set_pad_button(0, way == 0 ? 11 : 10, down);
			};
			for(int tick = 0; tick < 150; ++tick) { keys.set_key(0x3B, tick < 115); step_tick(); }
			REQUIRE(game::pause_knowledge_open(vm, controller));
			auto last = shots();
			const auto fired = [&] { const auto now = shots(); const bool more = now > last; last = now; return more; };
			for(int tick = 0; tick < 60; ++tick)
			{
				press(tick < length);
				step_tick();
				CHECK_FALSE(vm.paused());
				CHECK(behaviour_of(rayman) != 24); // his jump
				CHECK_FALSE(fired());
			}
			bool acted = false;
			for(int tick = 0; tick < 90; ++tick)
			{
				press(tick < 3);
				step_tick();
				acted |= way == 0 ? behaviour_of(rayman) == 24 : fired();
			}
			CHECK(acted);
			for(int tick = 0; tick < 240; ++tick) step_tick(); // land, let the shot go
		}
}
