#include "test_util.h"
#include <openrayman/save_file.h>
#include <openrayman/binary_reader.h>
#include <openrayman/error.h>
#include <openrayman/file.h>
#include <openrayman/game_data.h>
#include <openrayman/game/saves.h>
#include <openrayman/game/level_fade.h>
#include <openrayman/game/skip_fade.h>
#include <openrayman/game/dialogue_button.h>
#include <openrayman/game/startup_splash.h>
#include <openrayman/game/first_visit.h>
#include <openrayman/game/animation_player.h>
#include <openrayman/game/menu.h>
#include <openrayman/game/ui_text.h>
#include <chrono>
#include <random>

#include <doctest/doctest.h>
#include <algorithm>
#include <fstream>

using namespace openrayman;

TEST_CASE("language setting survives restart and rejects invalid files")
{
	const auto folder = std::filesystem::temp_directory_path() /
		("openrayman_language_test_" + std::to_string(std::random_device{}()));
	REQUIRE_FALSE(std::filesystem::exists(folder));
	CHECK_FALSE(game::read_language(folder));
	for(unsigned language = 0; language < 5; ++language)
	{
		REQUIRE(game::write_language(folder, language));
		CHECK(game::read_language(folder) == language);
	}
	CHECK_FALSE(game::write_language(folder, 5));
	CHECK(game::read_language(folder) == 4);
	{ std::ofstream file(folder / "language.txt"); file << "2 garbage"; }
	CHECK_FALSE(game::read_language(folder));
	std::filesystem::remove_all(folder);
}

// Synthetic wrapping only, no game data or implementation of the dictionary encoder.
static std::vector<std::byte> wrap(std::uint32_t length, const std::vector<unsigned>& tokens)
{
	unsigned sum = 0;
	for(auto v : tokens) sum += v;
	bytes out;
	out.u8(std::uint8_t(sum) ^ 0x53).u32(length ^ 0x54555657u);
	unsigned counter = 0x57;
	for(auto v : tokens)
	{
		unsigned reversed = 0;
		for(unsigned b = 0; b < 8; ++b) reversed |= (((counter & 255) >> b) & 1) << (7 - b);
		out.u8(std::uint8_t(v ^ reversed ^ 0xb9));
		++counter;
	}
	return out.data;
}

TEST_CASE("save slot folders past the game's three are found")
{
	const auto root = std::filesystem::temp_directory_path() / ("openrayman_slots_" + std::to_string(std::random_device{}()));
	std::filesystem::create_directories(root / "Slot4");
	std::filesystem::create_directories(root / "Slot12");
	CHECK(save_slot_folder(root, 4) == root / "Slot4");
	CHECK(save_slot_folder(root, 12) == root / "Slot12");
	CHECK_THROWS_AS(save_slot_folder(root, 0), format_error);
	CHECK_THROWS_AS(save_slot_folder(root, 5), format_error); // missing folder
	std::filesystem::remove_all(root);
}

TEST_CASE("save wrapping: dictionary reuse, patches, final block and validation")
{
	auto full = save_file::decode(wrap(8, { 17, 0 }));
	CHECK(full.bytes.size() == 8);
	CHECK(std::ranges::all_of(full.bytes, [](auto b) { return b == std::byte(17); }));
	auto partial = save_file::decode(wrap(11, { 17, 1, 99, 17, 2, 88, 3 }));
	REQUIRE(partial.bytes.size() == 11);
	CHECK(partial.bytes[0] == std::byte(99));
	CHECK(partial.bytes[8] == std::byte(99));
	CHECK(partial.bytes[9] == std::byte(88));
	CHECK(partial.bytes[10] == std::byte(17));
	CHECK(partial.checksum == 0);
	CHECK(save_file::decode(wrap(0, {})).bytes.empty());
	std::vector<unsigned> many;
	for(unsigned i = 0; i < 150; ++i) { many.push_back(17); many.push_back(0); }
	auto long_save = save_file::decode(wrap(1200, many));
	CHECK(long_save.bytes.size() == 1200);
	CHECK(std::ranges::all_of(long_save.bytes, [](auto b) { return b == std::byte(17); }));
	auto corrupt = wrap(8, {17, 0}); corrupt[0] ^= std::byte(1);
	CHECK_THROWS_AS(save_file::decode(corrupt), format_error);
	CHECK_THROWS_AS(save_file::decode(wrap(8, {17, 255, 1})), format_error);
	CHECK_THROWS_AS(save_file::decode(wrap(7, {17, 0})), format_error);
	CHECK_THROWS_AS(save_file::decode(wrap(8, {17, 0, 9})), format_error);
	CHECK_THROWS_AS(save_file::decode(wrap(8, {17})), format_error);
	CHECK_THROWS_AS(save_file::decode(wrap(0xffffffffu, {})), format_error);
	CHECK_THROWS_AS(save_file::decode(std::span<const std::byte>{}), format_error);
}

TEST_CASE("save encoder round trips")
{
	std::mt19937 random(12345);
	for(std::size_t size : {0u, 1u, 7u, 8u, 9u, 196u, 1200u})
	{
		std::vector<std::byte> plain(size);
		for(auto& b : plain) b = std::byte(random() & 255);
		auto decoded = save_file::decode(save_file::encode(plain));
		CHECK(decoded.bytes == plain);
		CHECK(decoded.checksum == 0);
	}
}

TEST_CASE("real data: registry layout and generated mock restoration")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto game = game_data::locate(*dir); REQUIRE(game);
	auto files = load_level_files(*game, "Learn_10");
	auto h = read_level_header(files);
	scene tree(files.memory, h);
	auto registry = read_save_registry(files.memory, h, tree);
	CHECK(registry.general_size == 196);
	REQUIRE(registry.general.size() == 55);
	CHECK(registry.general[8].offset == 11);
	CHECK(registry.general[8].element == 44);
	CHECK(registry.general[52].offset == 187);
	CHECK(registry.general[52].element == 0);
	REQUIRE(registry.level.size() == 2);
	CHECK(registry.level[0].node == 71);
	game::live_memory source(files.memory);
	game::interpreter original(source, h.placements.front().super_object.address());
	std::vector<std::uint32_t> actors;
	for(const auto& a : h.placements) actors.push_back(a.super_object.address());
	for(auto bit : game::revisit_story_bits) REQUIRE(original.set_story_bit(actors, bit));
	game::apply_revisit_state(original, tree, "Learn_10");
	auto general = game::capture_save_entries(source, registry.general, registry.general_size);
	auto level = game::capture_save_entries(source, registry.level, registry.level_size);
	auto folder = std::filesystem::current_path() / "mock_save_test";
	std::filesystem::create_directories(folder);
	save_file::write(folder / "General.sav", general);
	save_file::write(folder / "Learn_10_0.sav", level);
	save_file decoded_general(folder / "General.sav");
	save_file decoded_level(folder / "Learn_10_0.sav");
	std::filesystem::remove(folder / "General.sav");
	std::filesystem::remove(folder / "Learn_10_0.sav");
	std::filesystem::remove(folder);
	game::live_memory target(files.memory);
	game::interpreter restored(target, h.placements.front().super_object.address());
	game::apply_save_entries(restored, tree, registry.level, decoded_level.bytes, registry.level_size);
	game::apply_save_entries(restored, tree, registry.general, decoded_general.bytes, registry.general_size);
	CHECK(restored.removed(tree.node(71).at.address()));
	CHECK(game::capture_save_entries(target, registry.general, registry.general_size) == general);
	CHECK(game::capture_save_entries(target, registry.level, registry.level_size) == level);
}
#include <openrayman/game/handlers.h>
#include <openrayman/game/animation_player.h>
#include <openrayman/game/dialog.h>
#include <openrayman/game/input.h>
#include <openrayman/brain.h>

TEST_CASE("save slot publication preserves other levels, clears a new game and rejects unsafe destinations")
{
	auto root = (std::filesystem::temp_directory_path() / "openrayman-tests") / ("write-test-" + std::to_string(std::random_device{}()));
	auto forbidden = root / "game";
	std::vector<std::byte> general{std::byte(12), std::byte(30)};
	game::write_save_slot(root, forbidden, 1, general, {{"Learn_10", {std::byte(3)}}}, "RAY", 250);
	CHECK(save_file(root / "Slot1/General.sav").bytes == general);
	CHECK_THROWS_AS(save_file::write(root / "Slot1", general), format_error);
	game::write_save_slot(root, forbidden, 1, general, {{"Learn_30", {std::byte(1)}}}, "ABC", 300);
	CHECK(save_file(root / "Slot1/Learn_10_0.sav").bytes == std::vector<std::byte>{std::byte(3)});
	CHECK(save_file(root / "Slot1/Learn_30_0.sav").bytes == std::vector<std::byte>{std::byte(1)});
	// --save and ORTOOL_SAVE take the slot's own label, so their next save keeps it (a --save run
	// renamed the user's TES to the default RAY, 2026-11-27). No label file: "RAY", 0.
	CHECK(game::save_slot_label(root, 1) == std::pair<std::string, unsigned>{"ABC", 300});
	CHECK(game::save_slot_label(root, 9) == std::pair<std::string, unsigned>{"RAY", 0});
	const std::string long_name = "OL\xe9-01 D'RAY";
	REQUIRE(long_name.size() == 12);
	game::write_save_slot(root, forbidden, 2, general, {}, long_name, 999);
	CHECK(game::save_slot_label(root, 2) == std::pair<std::string, unsigned>{long_name, 999});
	{
		std::ifstream label(root / "Slot2/slot.txt", std::ios::binary);
		std::string line; std::getline(label, line);
		CHECK(line == "OL\xc3\xa9-01 D'RAY");
	}
	{
		std::ofstream legacy(root / "Slot2/slot.txt");
		legacy << "OLD\n502\n";
	}
	CHECK(game::save_slot_label(root, 2) == std::pair<std::string, unsigned>{"OLD", 502});
	// The game has no slot limit of its own: a New Game with three used slots saves into slot 4
	// (user, 2026-11-21). Only 0 and numbers past our bound are refused.
	game::write_save_slot(root, forbidden, 4, general, {{"Menu", {}}}, "FOR", 0, true);
	CHECK(save_file(root / "Slot4/General.sav").bytes == general);
	CHECK_THROWS(game::write_save_slot(root, forbidden, 0, {}, {}, "BAD", 0));
	CHECK_THROWS(game::write_save_slot(root, forbidden, game::max_save_slots + 1, {}, {}, "BAD", 0));
	CHECK_THROWS(game::write_save_slot(root, forbidden, 1, {}, {{"../escape", {}}}, "BAD", 0));
	CHECK(save_file(root / "Slot1/General.sav").bytes == general);
	CHECK_THROWS(game::write_save_slot(forbidden / "saves", forbidden, 1, {}, {}, "BAD", 0));
	CHECK_FALSE(std::filesystem::exists(forbidden));
	game::write_save_slot(root, forbidden, 1, {}, {{"Menu", {}}}, "NEW", 0, true);
	CHECK_FALSE(std::filesystem::exists(root / "Slot1/Learn_10_0.sav"));
	CHECK(save_file(root / "Slot1/General.sav").bytes.empty());
	std::filesystem::remove_all(root);
}

TEST_CASE("real data: scripted new game saves successfully and registered fields round trip")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data, "Menu");
	auto header = read_level_header(files);
	scene tree(files.memory, header);
	auto registry = read_save_registry(files.memory, header, tree);
	game::live_memory memory(files.memory);
	game::interpreter vm(memory, header.main_actor->address());
	game::register_handlers(vm);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	auto root = (std::filesystem::temp_directory_path() / "openrayman-tests") / ("script-test-" + std::to_string(std::random_device{}()));
	vm.save_folder = root.string();
	auto session = std::make_shared<game::save_session>();
	game::install_save_handlers(vm, files, header, tree, *dir, session);
	std::vector<std::uint32_t> actors;
	for(const auto& n : tree.nodes()) if(n.type == super_object_type::actor) actors.push_back(n.at.address());
	vm.set_actors(actors);
	game::input keys(memory, read_input_actions(files));
	for(unsigned tick = 0; tick < 1000; ++tick)
	{
		keys.set_key(0x1C, tick == 240 || tick == 600 || tick == 900);
		keys.step();
		game::step(vm, actors, [](std::uint32_t, const std::exception& e) { FAIL(e.what()); });
	}
	INFO(session->error);
	REQUIRE(session->slot == 1);
	CHECK(vm.get_variable(tree.node(6).at.address(), 33).as_int() == 1);
	// Autosave answers neither the Quit confirmation nor the save-before-quitting question.
	session->autosave = true;
	auto menu = tree.node(6).at.address();
	vm.set_variable(menu, 55, game::value::integer(6));
	vm.set_variable(menu, 40, game::value::integer(0));
	CHECK(vm.on_screen_text(menu, game::value::of(game::value_type::id, 0x5043)));
	vm.set_variable(menu, 40, game::value::integer(1));
	// Quitting always asks, even with autosave on.
	CHECK(vm.on_screen_text(menu, game::value::of(game::value_type::id, 0x5043)));
	session->automatic_actor = 0;
	REQUIRE(std::filesystem::exists(root / "Slot1/General.sav"));
	// The new-game save contains the general values the executable resets on continue.
	for(auto so : actors) vm.reset_variables(so, 0);
	for(const auto& e : registry.general)
		if(e.standard_offset == 0x21u) memory.write<std::uint8_t>(e.address, 15);
	auto expected = game::capture_save_entries(memory, registry.general, registry.general_size);
	auto written = save_file(root / "Slot1/General.sav").bytes;
	for(std::size_t i = 0; i < expected.size(); ++i)
	{
		INFO("general byte ", i);
		CHECK(written[i] == expected[i]);
	}
	// Load through the public --save path into another level's independently built registry.
	auto learn = load_level_files(*data, "Learn_10");
	auto learn_header = read_level_header(learn);
	scene learn_tree(learn.memory, learn_header);
	auto learn_registry = read_save_registry(learn.memory, learn_header, learn_tree);
	game::live_memory restored_memory(learn.memory);
	game::interpreter restored(restored_memory, learn_header.main_actor->address());
	game::load_save_slot(restored, root, learn, learn_header, learn_tree, 1);
	CHECK(game::capture_save_entries(restored_memory, learn_registry.general, learn_registry.general_size) == expected);
	// Current-state writing includes scalar, reversed-array and packed always/placed actor bits.
	auto script = restored_memory.allocate(24);
	restored_memory.write<std::uint32_t>(script, 90);
	restored_memory.write<std::uint8_t>(script + 7, std::uint8_t(node_type::function));
	restored_memory.write<std::uint32_t>(script + 8, 1);
	restored_memory.write<std::uint8_t>(script + 14, 1);
	restored_memory.write<std::uint8_t>(script + 15, std::uint8_t(node_type::integer));
	restored.save_folder = root.string();
	game::install_save_handlers(restored, learn, learn_header, learn_tree, *dir, session);
	for(const auto& e : learn_registry.general)
		if(!e.standard_offset) restored_memory.write<std::uint8_t>(e.address, 77);
	for(const auto& e : learn_registry.level) restored_memory.write<std::uint8_t>(e.address, 1);
	game::value result;
	CHECK(restored.eval(learn_header.main_actor->address(), script, result) == script + 16);
	REQUIRE(result.as_int() == 1);
	CHECK(save_file(root / "Slot1/General.sav").bytes == game::capture_save_entries(restored_memory, learn_registry.general, learn_registry.general_size));
	CHECK(save_file(root / "Slot1/Learn_10_0.sav").bytes == game::capture_save_entries(restored_memory, learn_registry.level, learn_registry.level_size));
	// 91 loads the slot: General.sav back into memory now, the level files for the next level change.
	auto saved_general = game::capture_save_entries(restored_memory, learn_registry.general, learn_registry.general_size);
	for(const auto& e : learn_registry.general)
		if(!e.standard_offset) restored_memory.write<std::uint8_t>(e.address, 33);
	session->levels.clear();
	restored_memory.write<std::uint32_t>(script, 91);
	CHECK(restored.eval(learn_header.main_actor->address(), script, result) == script + 16);
	CHECK(result.as_int() == 1);
	CHECK(game::capture_save_entries(restored_memory, learn_registry.general, learn_registry.general_size) == saved_general);
	CHECK(session->loaded);
	CHECK(session->levels.contains("Learn_10"));
	restored_memory.write<std::uint32_t>(script + 8, 3);
	CHECK(restored.eval(learn_header.main_actor->address(), script, result) == script + 16);
	CHECK(result.as_int() == 0); // an empty slot can't be loaded
	restored_memory.write<std::uint32_t>(script, 90);
	// The scripts' numbers are list positions (0x4081D0): one past the end makes a new save in the
	// lowest free slot (New Game passes count + 1), which becomes position 1, the newest.
	std::filesystem::last_write_time(root / "Slot1/General.sav", std::filesystem::file_time_type::clock::now() - std::chrono::hours(1));
	restored_memory.write<std::uint32_t>(script + 8, 2);
	CHECK(restored.eval(learn_header.main_actor->address(), script, result) == script + 16);
	CHECK(result.as_int() == 1);
	CHECK(game::save_order(root) == std::vector<unsigned>{ 2, 1 });
	// 91 position 2 is now Slot1, the older one.
	restored_memory.write<std::uint32_t>(script, 91);
	CHECK(restored.eval(learn_header.main_actor->address(), script, result) == script + 16);
	CHECK(result.as_int() == 1);
	CHECK(session->slot == 1);
	// 92 deletes the position its argument names, also when the Menu's (row + 1) + page * 5 arrives
	// as a real (the user's "save slot does not exist", 2026-11-25): real 1.0 is the newest, Slot2.
	restored_memory.write<std::uint32_t>(script, 92);
	restored_memory.write<float>(script + 8, 1.0f);
	restored_memory.write<std::uint8_t>(script + 15, std::uint8_t(node_type::real));
	CHECK(restored.eval(learn_header.main_actor->address(), script, result) == script + 16);
	CHECK(result.as_int() == 1);
	CHECK_FALSE(std::filesystem::exists(root / "Slot2/General.sav"));
	CHECK(std::filesystem::exists(root / "Slot1/General.sav"));
	// A position past the end deletes nothing.
	restored_memory.write<float>(script + 8, 2.0f);
	CHECK(restored.eval(learn_header.main_actor->address(), script, result) == script + 16);
	CHECK(result.as_int() == 0);
	std::filesystem::remove_all(root);
}

TEST_CASE("real data: Hall of Doors prompt writes the active slot and reports success")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data, "Mapmonde");
	auto header = read_level_header(files);
	scene tree(files.memory, header);
	game::live_memory memory(files.memory);
	game::interpreter vm(memory, header.main_actor->address());
	game::register_handlers(vm);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	auto root = (std::filesystem::temp_directory_path() / "openrayman-tests") / ("hall-test-" + std::to_string(std::random_device{}()));
	game::write_save_slot(root, *dir, 2, {}, {}, "RAY", 0);
	vm.save_folder = root.string();
	bool automatic = false;
	SUBCASE("original prompts") {}
	SUBCASE("autosave") { automatic = true; }
	unsigned active = 2;
	SUBCASE("started without a save: a new slot, slots 1 and 2 stay as they are")
	{
		active = 0;
		game::write_save_slot(root, *dir, 1, {}, {}, "RAY", 0);
	}
	const auto written = root / (active ? "Slot2" : "Slot3");
	REQUIRE(game::write_autosave(root, 2, automatic));
	auto session = std::make_shared<game::save_session>(); session->slot = active;
	game::install_save_handlers(vm, files, header, tree, *dir, session);
	game::input keys(memory, read_input_actions(files));
	auto prompt = tree.node(89).at.address();
	vm.set_variable(prompt, 0, game::value::integer(1));
	vm.set_variable(tree.node(90).at.address(), 1, game::value::integer(0));
	keys.step(); vm.think(prompt);
	CHECK(vm.paused());
	CHECK(vm.get_variable(prompt, 7).as_int() == 1);
	if(automatic)
	{
		// A direction held during arrival can toggle the script's choice to No.
		// Autosave must restore Yes before supplying its confirmation.
		vm.set_variable(prompt, 7, game::value::integer(0));
		CHECK(vm.on_screen_text(prompt, game::value::of(game::value_type::id, 0x190)));
		CHECK(vm.get_variable(prompt, 7).as_int() == 1);
	}
	keys.set_key(0x1C, !automatic); keys.step(); vm.think(prompt);
	INFO(session->error);
	CHECK(vm.get_variable(prompt, 8).as_int() == 1);
	auto registry = read_save_registry(files.memory, header, tree);
	CHECK(save_file(written / "General.sav").bytes == game::capture_save_entries(memory, registry.general, registry.general_size));
	CHECK(std::filesystem::exists(written / "Mapmonde_0.sav"));
	if(!active)
		for(const char* other : { "Slot1", "Slot2" })
		{
			CHECK(save_file(root / other / "General.sav").bytes.empty());
			CHECK_FALSE(std::filesystem::exists(root / other / "Mapmonde_0.sav"));
		}
	if(automatic)
	{
		CHECK(session->saving_ticks == 270);
		CHECK_FALSE(vm.screen_text().at(9).used);
		for(unsigned tick = 0; tick < 30; ++tick) { vm.next_tick(); keys.step(); vm.think(prompt); }
		CHECK_FALSE(vm.paused());
		CHECK(session->automatic_actor == 0);
	}
	std::filesystem::remove_all(root);
}

TEST_CASE("real data: Hall No cover expires after the script fade regardless of prompt time")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data, "Mapmonde");
	auto header = read_level_header(files);
	scene tree(files.memory, header);
	game::live_memory memory(files.memory);
	game::interpreter vm(memory, header.main_actor->address());
	game::register_handlers(vm);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	auto root = (std::filesystem::temp_directory_path() / "openrayman-tests") / ("hall-no-test-" + std::to_string(std::random_device{}()));
	std::filesystem::create_directories(root / "Slot1");
	vm.save_folder = root.string();
	auto prompt = tree.node(89).at.address();
	std::vector actors{prompt};
	vm.set_actors(actors);
	vm.set_variable(prompt, 0, game::value::integer(1));
	vm.set_variable(tree.node(90).at.address(), 1, game::value::integer(0));
	vm.set_variable(tree.node(90).at.address(), 5, game::value::of(game::value_type::actor, tree.node(7).data->address()));
	game::input keys(memory, read_input_actions(files));
	auto tick = [&] { keys.step(); game::step(vm, actors); };
	tick();
	REQUIRE(vm.paused());
	// Stay at the question for three seconds: No creates a rectangle before
	// procedure 306 rewinds the paused clock (0x409F00).
	for(int i = 0; i < 180; ++i) tick();
	// Supply the selection to the isolated prompt actor (movement normally
	// comes from Rayman's input update, which this fixture does not run).
	vm.set_variable(prompt, 7, game::value::integer(0));
	REQUIRE(vm.get_variable(prompt, 7).as_int() == 0);
	keys.set_key(0x1C, true); tick();
	keys.set_key(0x1C, false);
	REQUIRE_FALSE(vm.paused());
	bool saw_cover = false;
	for(const auto& rectangle : vm.particles().screen_rectangles()) saw_cover |= rectangle.alpha >= 254;
	CHECK(saw_cover);
	// This door uses 20 * frame_ms hold, then 254 / frame_ms fade steps.
	// Allow 40 ticks (667 ms) for both and the behaviour transitions.
	for(int i = 0; i < 40; ++i) tick();
	CHECK(vm.particles().screen_rectangles().empty());
	CHECK(vm.removed(prompt));
	std::filesystem::remove_all(root);
}

TEST_CASE("autosave preference is asked once, persists both choices and fades the indicator")
{
	auto root = (std::filesystem::temp_directory_path() / "openrayman-tests") / ("autosave-test-" + std::to_string(std::random_device{}()));
	CHECK_FALSE(game::read_autosave(root, 1));
	game::save_session session;
	session.slot = 1;
	session.question = true;
	game::update_save_ui(session, root, false, true, false);
	CHECK(session.choice);
	game::update_save_ui(session, root, false, false, true);
	CHECK_FALSE(session.question);
	CHECK(session.autosave == true);
	CHECK(game::read_autosave(root, 1) == true);
	// Yes shows the saving Lum with its explanation until Enter is pressed again.
	CHECK(session.explaining);
	for(unsigned tick = 0; tick < 300; ++tick) game::update_save_ui(session, root, false, false, false);
	CHECK(game::saving_alpha(session) == 1);
	game::update_save_ui(session, root, false, false, true);
	CHECK_FALSE(session.explaining);
	game::update_save_ui(session, root, false, false, false);
	CHECK(game::saving_alpha(session) < 1);
	// Per save: another slot keeps its own choice (none yet), and forgetting one leaves the other.
	CHECK_FALSE(game::read_autosave(root, 2));
	REQUIRE(game::write_autosave(root, 2, false));
	CHECK(game::read_autosave(root, 1) == true);
	CHECK(game::read_autosave(root, 2) == false);
	game::forget_autosave(root, 1);
	CHECK_FALSE(game::read_autosave(root, 1));
	CHECK(game::read_autosave(root, 2) == false);
	{ std::ofstream out(root / "autosave_Slot2.txt"); out << "1 garbage"; }
	CHECK_FALSE(game::read_autosave(root, 2));
	session.saving_ticks = 150;
	CHECK(game::saving_alpha(session) == 1);
	for(unsigned tick = 0; tick < 120; ++tick) game::update_save_ui(session, root, false, false, false);
	CHECK(game::saving_alpha(session) == 1);
	for(unsigned tick = 0; tick < 15; ++tick) game::update_save_ui(session, root, false, false, false);
	CHECK(game::saving_alpha(session) == doctest::Approx(0.5));
	for(unsigned tick = 0; tick < 15; ++tick) game::update_save_ui(session, root, false, false, false);
	CHECK(game::saving_alpha(session) == 0);
	std::filesystem::remove_all(root);
}

TEST_CASE("real data: slot occupancy and deletion use the selected save root")
{
 auto dir = real_game_dir(); if(!dir) return;
 auto data = game_data::locate(*dir); REQUIRE(data);
 auto files = load_level_files(*data,"Menu"); auto header = read_level_header(files); scene tree(files.memory,header);
 game::live_memory memory(files.memory); game::interpreter vm(memory,header.main_actor->address()); game::register_handlers(vm);
 auto root = std::filesystem::temp_directory_path() / ("openrayman-slot-handler-test-" + std::to_string(std::random_device{}()));
 game::write_save_slot(root,*dir,2,{}, {}, "ABC",0); vm.save_folder=root.string();
 auto session=std::make_shared<game::save_session>(); session->slot=2;
 game::install_save_handlers(vm,files,header,tree,*dir,session);
 auto script=memory.allocate(24); memory.write<std::uint8_t>(script+7,std::uint8_t(node_type::function));
 memory.write<std::uint32_t>(script+8,2); memory.write<std::uint8_t>(script+14,1); memory.write<std::uint8_t>(script+15,std::uint8_t(node_type::integer));
 auto invoke=[&](unsigned id, std::uint32_t arg) { memory.write(script,id); memory.write<std::uint32_t>(script+8,arg); game::value out; vm.eval(header.main_actor->address(),script,out); return out.as_int(); };
 // 258 and 92 both take list positions (the newest save first, see save_order; 0x404E20 walks the list).
 CHECK(invoke(258,1)==1); CHECK(invoke(258,2)==0); CHECK(invoke(92,1)==1); CHECK(session->slot==0); CHECK(invoke(258,1)==0);
 CHECK_FALSE(std::filesystem::exists(root/"Slot2"));
 game::write_save_slot(root,*dir,1,{}, {}, "ONE",0); game::write_save_slot(root,*dir,3,{}, {}, "THR",0);
 REQUIRE(game::write_autosave(root,3,true));
 const auto order=game::save_order(root); const auto one=std::find(order.begin(),order.end(),1u); REQUIRE(one!=order.end());
 CHECK(invoke(92,std::uint32_t(one-order.begin())+1)==1); CHECK(invoke(258,1)==1); CHECK(invoke(258,2)==0); CHECK_FALSE(std::filesystem::exists(root/"Slot3"));
 // A save copied over from Windows with its name in another case still counts.
 std::filesystem::rename(root/"Slot1"/"General.sav", root/"Slot1"/"GENERAL.SAV");
 CHECK(game::save_order(root)==std::vector<unsigned>{ 1 }); CHECK(invoke(258,1)==1);
 std::ifstream name(root/"Slot1"/"slot.txt"); std::string text; std::getline(name,text); name.close(); CHECK(text=="THR");
 CHECK(game::read_autosave(root,1)==true); CHECK_FALSE(game::read_autosave(root,3));
 std::filesystem::remove_all(root);
}

TEST_CASE("real data: erase packs saves and keeps the active slot")
{
 auto dir = real_game_dir(); if(!dir) return;
 auto data = game_data::locate(*dir); REQUIRE(data);
 auto files = load_level_files(*data, "Menu"); auto header = read_level_header(files); scene tree(files.memory, header);
 for(unsigned erased : {1u, 2u, 3u})
 {
  game::live_memory memory(files.memory); game::interpreter vm(memory, header.main_actor->address()); game::register_handlers(vm);
  auto root = std::filesystem::temp_directory_path() / ("openrayman-erase-" + std::to_string(std::random_device{}()));
  for(unsigned i = 1; i <= 3; ++i)
   game::write_save_slot(root, *dir, i, { }, {}, i == 1 ? "ONE" : i == 2 ? "TWO" : "THR", i * 100, true);
  REQUIRE(game::write_autosave(root, 3, true));
  auto date = std::filesystem::last_write_time(root / "Slot3" / "General.sav");
  vm.save_folder = root.string(); auto session = std::make_shared<game::save_session>();
  session->slot = 3; session->settings_slot = 3; session->autosave = true;
  game::install_save_handlers(vm, files, header, tree, *dir, session);
  auto script = memory.allocate(24); memory.write<std::uint8_t>(script + 7, std::uint8_t(node_type::function));
  const auto order = game::save_order(root); const auto at = std::find(order.begin(), order.end(), erased); REQUIRE(at != order.end());
  memory.write<std::uint32_t>(script, 92); memory.write<std::uint32_t>(script + 8, std::uint32_t(at - order.begin()) + 1); // a list position
  memory.write<std::uint8_t>(script + 14, 1); memory.write<std::uint8_t>(script + 15, std::uint8_t(node_type::integer));
  auto invoke = [&] { game::value out; vm.eval(header.main_actor->address(), script, out); return out.as_int(); };
  CHECK(invoke() == 1); CHECK_FALSE(std::filesystem::exists(root / "Slot3"));
  CHECK(session->slot == (erased == 3 ? 0 : erased));
  if(erased != 3)
  {
   std::ifstream info(root / ("Slot" + std::to_string(erased)) / "slot.txt"); std::string name; unsigned completion = 0;
   std::getline(info, name); info >> completion;
   CHECK(name == "THR"); CHECK(completion == 300);
   CHECK(std::filesystem::last_write_time(root / ("Slot" + std::to_string(erased)) / "General.sav") == date);
   CHECK(game::read_autosave(root, erased) == true);
  }
  memory.write<std::uint32_t>(script + 8, 3); CHECK(invoke() == 0);
  CHECK_FALSE(std::filesystem::exists(root / "Slot3"));
  std::filesystem::remove_all(root);
 }
}

TEST_CASE("real data: replacement confirmations feed Yes and Esc No through the script input hook")
{
 auto dir = real_game_dir(); if(!dir) return;
 auto data = game_data::locate(*dir); REQUIRE(data);
 auto files = load_level_files(*data, "Menu"); auto header = read_level_header(files); scene tree(files.memory, header);
 game::live_memory memory(files.memory); game::interpreter vm(memory, header.main_actor->address());
 game::register_handlers(vm); game::register_dialog_handlers(vm); game::set_dialog_resolver(vm, files);
 vm.save_folder = ((std::filesystem::temp_directory_path() / "openrayman-tests") / "confirmation-test").string();
 auto session = std::make_shared<game::save_session>();
 game::install_save_handlers(vm, files, header, tree, *dir, session);
 auto actor = tree.node(6).at.address(); auto action = read_input_actions(files).first.address() + 9 * input_action_size;
 for(int kind : {1,2,3,4,5,6}) {
  for(bool yes : {false,true}) {
   vm.set_variable(actor,55,game::value::integer(kind));
   REQUIRE(vm.on_screen_text(actor, game::value::of(game::value_type::id,0x5043)));
   CHECK(session->confirmation); CHECK_FALSE(session->confirmation_choice);
   CHECK(vm.on_input_condition(actor,45,action) == false);
   game::update_save_ui(*session, vm.save_folder, false, false, false);
   game::update_save_ui(*session, vm.save_folder, yes, false, yes, !yes);
   CHECK(vm.on_input_condition(actor,45,action) == true);
   CHECK(vm.get_variable(actor,41).as_int() == int(yes)); CHECK(session->confirmation_submitted);
   CHECK(vm.skip_reflex(actor));
   CHECK(vm.on_input_condition(actor,45,action) == false); // one supplied press only
   session->confirmation = false;
  }
 }
}

TEST_CASE("real data: overwrite replacement follows the original Yes write and Esc No branches")
{
 auto dir = real_game_dir(); if(!dir) return;
 auto data = game_data::locate(*dir); REQUIRE(data);
 const std::string duplicate = "OL\xe9-01 D'RAY";
 enum class answer { no, yes, failed_write };
 for(auto outcome : {answer::no, answer::yes, answer::failed_write}) {
  const bool yes = outcome != answer::no;
  const bool wrote = outcome == answer::yes;
  auto files = load_level_files(*data,"Menu"); auto header = read_level_header(files); scene tree(files.memory,header);
  game::live_memory memory(files.memory); game::interpreter vm(memory,header.main_actor->address());
  game::register_handlers(vm); game::register_dialog_handlers(vm); game::set_dialog_resolver(vm,files);
  auto root = (std::filesystem::temp_directory_path() / "openrayman-tests") / ("overwrite-test-" + std::to_string(std::random_device{}()));
  game::write_save_slot(root,*dir,1,{},{{"Menu",{}}},duplicate,123,true);
  game::write_save_slot(root,*dir,2,{},{{"Menu",{}}},"OL\xe9-01 D'RAZ",456,true);
  vm.save_folder = root.string(); auto session = std::make_shared<game::save_session>();
  // Treat the isolated save fixture as a protected directory to make the writer fail.
  game::install_save_handlers(vm,files,header,tree,outcome == answer::failed_write ? root : *dir,session);
  std::vector<std::uint32_t> actors; for(const auto& n : tree.nodes()) if(n.type == super_object_type::actor) actors.push_back(n.at.address());
  vm.set_actors(actors); game::input keys(memory,read_input_actions(files)); bool seen = false;
  const auto controller = tree.node(6).at.address();
  game::menu_name_editor editor;
  editor.bind(vm, keys, controller);
  vm.before_think = [&](std::uint32_t actor) {
   if(actor == controller) editor.update(vm, keys, controller, session->confirmation);
   return false;
  };
  for(int tick=0; tick<1400; ++tick) {
   if(tick==750) { REQUIRE(editor.active()); editor.type("ol\xc3\x89-01 d'ray"); }
   keys.set_key(0x1c,tick==240 || tick==600 || tick==900 || (yes && tick==1200));
   keys.set_key(0xcb,yes && tick>=1100 && tick<1350); keys.set_key(1,!yes && tick==1100); keys.step();
   game::update_save_ui(*session,root,keys.key(0xcb),false,keys.key(0x1c),keys.key(1));
   game::step(vm,actors,[](std::uint32_t,const std::exception& e){ FAIL(e.what()); });
   if(tick==1000) {
    CHECK(session->confirmation); CHECK_FALSE(session->confirmation_choice); seen = session->confirmation;
    CHECK(session->confirmation_name == duplicate);
    CHECK(session->name == "RAY");
   }
  }
  CHECK(seen); CHECK_FALSE(session->confirmation);
  CHECK(game::save_slot_label(root, 1) == std::pair<std::string, unsigned>{duplicate, wrote ? 0u : 123u});
  CHECK(game::save_slot_label(root, 2) == std::pair<std::string, unsigned>{"OL\xe9-01 D'RAZ", 456});
  CHECK(session->name == (wrote ? duplicate : "RAY")); CHECK(session->first_save == false);
  CHECK(session->slot == (wrote ? 1u : 0u));
  CHECK(session->error.empty() == (outcome != answer::failed_write));
  if(!yes) {
   CHECK(editor.active());
   CHECK(editor.slots(0).at(1).text == "/C:" + duplicate);
  }
  std::filesystem::remove_all(root);
 }
}

TEST_CASE("real data: keyboard and pad grid names reach the scripted new game save")
{
 auto dir=real_game_dir(); if(!dir) return; auto data=game_data::locate(*dir); REQUIRE(data);
 for(bool pad : {false, true}) {
 auto files=load_level_files(*data,"Menu"); auto header=read_level_header(files); scene tree(files.memory,header);
 game::live_memory memory(files.memory); game::interpreter vm(memory,header.main_actor->address());
 game::register_handlers(vm); game::register_dialog_handlers(vm); game::set_dialog_resolver(vm,files);
 auto root=(std::filesystem::temp_directory_path() / "openrayman-tests")/("typed-name-test-"+std::to_string(std::random_device{}())); vm.save_folder=root.string();
 auto session=std::make_shared<game::save_session>(); game::install_save_handlers(vm,files,header,tree,*dir,session);
 std::vector<std::uint32_t> actors; for(const auto& n:tree.nodes()) if(n.type==super_object_type::actor) actors.push_back(n.at.address());
 vm.set_actors(actors); game::input keys(memory,read_input_actions(files)); auto controller=tree.node(6).at.address();
 game::menu_name_editor editor;
 editor.prefer_grid(pad); // a pad press opened the screen, as in the game
 editor.bind(vm, keys, controller);
 vm.before_think = [&](std::uint32_t actor) {
  if(actor == controller) editor.update(vm, keys, controller, session->confirmation);
  return false;
 };
 const std::string expected = pad ? "A\xe0" : "OL\xe9-01 D'RAY";
 for(int tick=0;tick<1050;++tick) {
  keys.set_key(0x1c,tick==240 || tick==600 || (!pad && (tick==750 || tick==900)));
  keys.set_pad_button(0,10,pad && (tick==760 || tick==780 || tick==820 || tick==860));
  keys.set_pad_button(0,11,pad && tick==770);
  keys.set_pad_button(0,game::menu_name_editor::start_button,pad && (tick==750 || tick==900));
  keys.set_pad_axis(0,5,pad && tick==800 ? -32768 : 0);
  keys.set_pad_axis(0,4,pad && tick==840 ? 32767 : 0);
  keys.step();
  game::step(vm,actors,[](std::uint32_t,const std::exception& e){FAIL(e.what());});
  if(tick==751) {
   REQUIRE(game::menu_name_screen(vm,controller));
   REQUIRE(editor.active());
   CHECK(editor.slots(0).at(1).text == "/C:");
   if(!pad) {
    editor.type("  ole\xcc\x81-01 d'rax");
    editor.erase();
    editor.type("y9");
   }
  }
  if(pad && tick==770) CHECK(editor.slots(0).at(1).text == "/C:");
  if(tick==880) CHECK(editor.slots(0).at(1).text == "/C:" + expected);
 }
 REQUIRE(session->slot==1); CHECK(session->name==expected);
 CHECK(game::save_slot_label(root,1) == std::pair<std::string, unsigned>{expected, 0});
 CHECK_FALSE(game::menu_name_screen(vm,controller)); std::filesystem::remove_all(root);
 }
}

TEST_CASE("real data: pointer selection skips disabled Menu entries and virtual presses have release edges")
{
 auto dir=real_game_dir(); if(!dir) return; auto data=game_data::locate(*dir); REQUIRE(data);
 auto files=load_level_files(*data,"Menu"); auto header=read_level_header(files); scene tree(files.memory,header);
 game::live_memory memory(files.memory); game::interpreter vm(memory,header.main_actor->address());
 game::register_handlers(vm); game::register_dialog_handlers(vm); game::set_dialog_resolver(vm,files);
 vm.save_folder=((std::filesystem::temp_directory_path() / "openrayman-tests")/"pointer-empty-test").string();
 auto session=std::make_shared<game::save_session>(); game::install_save_handlers(vm,files,header,tree,*dir,session);
 std::vector<std::uint32_t> actors; for(const auto& n:tree.nodes()) if(n.type==super_object_type::actor) actors.push_back(n.at.address());
 vm.set_actors(actors); game::input keys(memory,read_input_actions(files)); auto controller=tree.node(6).at.address();
 for(int tick=0;tick<600;++tick) { keys.set_key(0x1c,tick==240); keys.step(); game::step(vm,actors); }
 CHECK(game::script_menu_entry(vm,controller,0,false)); CHECK_FALSE(game::script_menu_entry(vm,controller,1,false));
 CHECK_FALSE(game::select_script_menu_entry(vm,controller,1,false));
 REQUIRE(game::select_script_menu_entry(vm,controller,3,false));
 CHECK(vm.get_variable(controller,17).as_int()==3); CHECK(vm.screen_text().at(3).colour==3); CHECK(vm.screen_text().at(0).colour==1);
 CHECK_FALSE(game::select_script_menu_entry(vm,controller,3,false));
 keys.pulse_key(0x1c); keys.pulse_key(0x1c);
 keys.step(); CHECK(keys.key(0x1c)); keys.step(); CHECK_FALSE(keys.key(0x1c)); keys.step(); CHECK(keys.key(0x1c)); keys.step(); CHECK_FALSE(keys.key(0x1c));
 keys.set_key(0x1c,true); keys.pulse_key(0x1c); keys.step(); keys.step(); CHECK(keys.key(0x1c));
 keys.release_all(); keys.step(); CHECK_FALSE(keys.key(0x1c));
}

TEST_CASE("real data: pointer pause selection and Abandon Esc return through the pause controller")
{
 auto dir=real_game_dir(); if(!dir) return; auto data=game_data::locate(*dir); REQUIRE(data);
 auto files=load_level_files(*data,"Learn_10"); auto header=read_level_header(files); scene tree(files.memory,header);
 game::live_memory memory(files.memory); game::interpreter vm(memory,header.main_actor->address());
 game::register_handlers(vm); game::register_dialog_handlers(vm); game::set_dialog_resolver(vm,files);
 vm.save_folder=((std::filesystem::temp_directory_path() / "openrayman-tests")/"pause-pointer-empty-test").string(); auto session=std::make_shared<game::save_session>();
 game::install_save_handlers(vm,files,header,tree,*dir,session);
 std::vector<std::uint32_t> actors; for(const auto& n:tree.nodes()) if(n.type==super_object_type::actor) actors.push_back(n.at.address());
 game::apply_revisit_state(vm,tree,"Learn_10");
 vm.set_actors(actors); game::input keys(memory,read_input_actions(files));
 for(int tick=0;tick<450;++tick) { keys.set_key(1,tick>=240 && tick<245); keys.step(); game::step(vm,actors); }
 REQUIRE(vm.paused()); auto owner=vm.screen_text().at(0).owner; REQUIRE(owner!=0);
 CHECK(game::script_menu_entry(vm,owner,0,true)); CHECK_FALSE(game::script_menu_entry(vm,owner,1,true));
 REQUIRE(game::select_script_menu_entry(vm,owner,4,true)); CHECK(vm.get_variable(owner,16).as_int()==4);
 keys.pulse_key(0x1c);
 for(int tick=0;tick<80;++tick) { keys.step(); game::update_save_ui(*session,vm.save_folder,false,false,keys.key(0x1c),false); game::step(vm,actors); }
 REQUIRE(session->confirmation); CHECK(session->confirmation_variable==77); CHECK_FALSE(session->confirmation_choice);
 keys.pulse_key(1);
 for(int tick=0;tick<80;++tick) { keys.step(); game::update_save_ui(*session,vm.save_folder,false,false,false,keys.key(1)); game::step(vm,actors); }
 CHECK_FALSE(session->confirmation); CHECK(vm.paused()); CHECK(vm.level_request.empty()); CHECK(vm.get_variable(owner,77).as_int()==0);
}

TEST_CASE("real data: abandoning asks once: Yes saves and abandons, No abandons, Cancel stays")
{
 auto dir=real_game_dir(); if(!dir) return; auto data=game_data::locate(*dir); REQUIRE(data);
 // 0: Yes (Left from No, Enter), 1: No (Enter), 2: Cancel by Esc, 3: Cancel by cursor (Right, Enter).
 for(int answer : {0,1,2,3}) {
  INFO("answer ",answer);
  auto files=load_level_files(*data,"Learn_10"); auto header=read_level_header(files); scene tree(files.memory,header);
  game::live_memory memory(files.memory); game::interpreter vm(memory,header.main_actor->address());
  game::register_handlers(vm); game::register_dialog_handlers(vm); game::set_dialog_resolver(vm,files);
  auto root=(std::filesystem::temp_directory_path() / "openrayman-tests")/("abandon-test-"+std::to_string(std::random_device{}()));
  game::write_save_slot(root,*dir,1,{}, {}, "ONE",0);
  REQUIRE(game::write_autosave(root,1,true));
  vm.save_folder=root.string(); auto session=std::make_shared<game::save_session>(); session->slot=1;
  game::install_save_handlers(vm,files,header,tree,*dir,session);
  std::vector<std::uint32_t> actors; for(const auto& n:tree.nodes()) if(n.type==super_object_type::actor) actors.push_back(n.at.address());
  game::apply_revisit_state(vm,tree,"Learn_10"); vm.set_actors(actors); game::input keys(memory,read_input_actions(files));
  auto tick=[&] { keys.step(); game::update_save_ui(*session,root,keys.key(0xcb),keys.key(0xcd),keys.key(0x1c),keys.key(1)); game::step(vm,actors); };
  for(int i=0;i<450;++i) { keys.set_key(1,i>=240 && i<245); tick(); }
  REQUIRE(vm.paused()); auto owner=vm.screen_text().at(0).owner; REQUIRE(owner);
  REQUIRE(game::select_script_menu_entry(vm,owner,4,true)); keys.pulse_key(0x1c);
  for(int i=0;i<80;++i) tick();
  REQUIRE(session->confirmation); REQUIRE(session->confirmation_kind==8); CHECK_FALSE(session->confirmation_choice);
  if(answer==0) { keys.pulse_key(0xcb); tick(); keys.pulse_key(0x1c); }
  else if(answer==1) keys.pulse_key(0x1c);
  else if(answer==2) keys.pulse_key(1);
  else { keys.pulse_key(0xcd); tick(); CHECK(session->confirmation_cancel); keys.pulse_key(0x1c); }
  for(int i=0;i<120;++i) tick();
  const bool abandoned = answer<2;
  CHECK((std::filesystem::file_size(root/"Slot1/General.sav")>12)==(answer==0));
  CHECK(session->slot==(abandoned ? 0u : 1u));
  if(abandoned) CHECK(vm.level_request=="menu"); else { CHECK(vm.level_request.empty()); CHECK(vm.paused()); CHECK_FALSE(session->confirmation); }
  std::filesystem::remove_all(root);
 }
}

TEST_CASE("real data: story bits live in the general block")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data, "Menu");
	auto header = read_level_header(files);
	scene tree(files.memory, header);
	auto registry = read_save_registry(files.memory, header, tree);
	game::live_memory memory(files.memory);
	game::interpreter vm(memory, header.main_actor->address());
	std::vector<std::uint32_t> fix;
	for(const auto& placed : header.placements) fix.push_back(placed.super_object.address());
	auto before = game::capture_save_entries(memory, registry.general, registry.general_size);
	vm.set_story_bit(fix, 1396);
	CHECK(game::story_has(vm.story_words(fix), 1396));
	auto after = game::capture_save_entries(memory, registry.general, registry.general_size);
	CHECK(before != after);
	// New Game after playing: the Menu inherited 1396 from the game it was reached from. The boot
	// snapshot New Game carries on must not hold it (full Lum HUD, Learn_10 as a revisit, user 2026-11-20).
	auto inherited = vm.story_words(fix);
	for(auto& w : inherited) w = 0;
	inherited[(1396 - 1) / 32] = 1u << ((1396 - 1) % 32);
	auto boot = game::capture_boot_general(vm, fix, inherited, registry);
	CHECK(boot == before);
	CHECK(game::story_has(vm.story_words(fix), 1396)); // the live Menu keeps the bit
	CHECK(game::capture_save_entries(memory, registry.general, registry.general_size) == after);
}

TEST_CASE("real data: a new game's general block has starting health and no story from a previous game")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data, "Menu");
	auto header = read_level_header(files);
	scene tree(files.memory, header);
	auto registry = read_save_registry(files.memory, header, tree);
	game::live_memory memory(files.memory);
	game::interpreter vm(memory, header.main_actor->address());
	std::vector<std::uint32_t> fix;
	for(const auto& placed : header.placements) fix.push_back(placed.super_object.address());
	auto clean = game::new_game_general(vm, registry);
	// The menu reached from a played game: health and story carried over (user, 2026-11-20).
	vm.set_story_bit(fix, 1091);
	vm.set_story_bit(fix, 1396);
	bool health = false;
	for(const auto& e : registry.general)
		if(e.standard_offset && (*e.standard_offset == 0x21 || *e.standard_offset == 0x22))
		{
			auto standard = memory.u32(e.actor.address() + 4);
			memory.write<std::uint8_t>(standard + *e.standard_offset, 77);
			health = true;
		}
	CHECK(health);
	auto fresh = game::new_game_general(vm, registry);
	CHECK(fresh == clean);
	for(const auto& e : registry.general)
		if(e.standard_offset && *e.standard_offset == 0x21) CHECK(fresh[e.offset] == std::byte(15));
}

TEST_CASE("save before abandoning: Yes, No and Cancel centred at even steps in every language")
{
 game::save_session session; session.confirmation = true; session.confirmation_kind = 8;
 for(unsigned language = 0; language < 5; ++language) {
  INFO("language ", language);
  const auto slots = game::confirmation_slots(session, language);
  float right_edge = -1e9f; const float centres[] = {250, 500, 750}; int k = 0;
  for(std::size_t slot : {std::size_t(2), std::size_t(3), std::size_t(5)}) {
   const auto box = game::screen_slot_rectangle(slots.at(slot), 1000, 750);
   REQUIRE(box.width > 0);
   CHECK(box.x + box.width / 2 == doctest::Approx(centres[k++]).epsilon(0.01));
   CHECK(box.x > right_edge + 30); // a clear gap, left to right
   CHECK(box.x >= 0); CHECK(box.x + box.width <= 1000);
   right_edge = box.x + box.width;
  }
 }
}

TEST_CASE("real data: Cancel on the in-game menu's abandon question closes it (the Hall's Esc menu)")
{
 auto dir=real_game_dir(); if(!dir) return; auto data=game_data::locate(*dir); REQUIRE(data);
 auto files=load_level_files(*data,"Menu"); auto header=read_level_header(files); scene tree(files.memory,header);
 game::live_memory memory(files.memory); game::interpreter vm(memory,header.main_actor->address());
 game::register_handlers(vm); game::register_dialog_handlers(vm); game::set_dialog_resolver(vm,files);
 auto root=(std::filesystem::temp_directory_path() / "openrayman-tests")/("menu-cancel-"+std::to_string(std::random_device{}()));
 vm.save_folder=root.string(); auto session=std::make_shared<game::save_session>(); session->slot=1;
 game::install_save_handlers(vm,files,header,tree,*dir,session);
 const auto actor=tree.node(6).at.address();
 vm.set_variable(actor,55,game::value::integer(5)); // the in-game menu's Abandon
 REQUIRE(vm.on_screen_text(actor,game::value::of(game::value_type::id,0x5043)));
 REQUIRE(session->confirmation); CHECK(session->confirmation_kind==8);
 const auto confirm=read_input_actions(files).first.address()+9*input_action_size;
 // Right twice from No: Cancel, then Enter.
 game::update_save_ui(*session,root,false,true,false,false); game::update_save_ui(*session,root,false,false,false,false);
 CHECK(session->confirmation_cancel);
 game::update_save_ui(*session,root,false,false,true,false);
 REQUIRE(session->confirmation_answer.has_value());
 CHECK_FALSE(vm.on_input_condition(actor,45,confirm).value_or(true)); // kind 8 -> 9, nothing handed over yet
 auto handed=vm.on_input_condition(actor,45,confirm); // the script's next check gets "No"
 REQUIRE(handed); CHECK(*handed); CHECK(vm.get_variable(actor,41).as_int()==0);
 for(int i=0;i<3;++i) game::update_save_ui(*session,root,false,false,false,false);
 CHECK_FALSE(session->confirmation); CHECK(session->slot==1u);
 std::filesystem::remove_all(root);
}

TEST_CASE("real data: Cancel in the Hall's Esc menu puts the menu back; arrows and Abandon work after")
{
 auto dir=real_game_dir(); if(!dir) return; auto data=game_data::locate(*dir); REQUIRE(data);
 auto files=load_level_files(*data,"Menu"); auto header=read_level_header(files); scene tree(files.memory,header);
 game::live_memory memory(files.memory); game::interpreter vm(memory,header.main_actor->address());
 game::register_handlers(vm); game::register_dialog_handlers(vm); game::set_dialog_resolver(vm,files);
 auto root=(std::filesystem::temp_directory_path() / "openrayman-tests")/("menu-cancel-"+std::to_string(std::random_device{}()));
 game::write_save_slot(root,*dir,1,{}, {}, "ONE",0);
 vm.save_folder=root.string(); auto session=std::make_shared<game::save_session>(); session->slot=1;
 game::install_save_handlers(vm,files,header,tree,*dir,session);
 std::vector<std::uint32_t> actors; for(const auto& n:tree.nodes()) if(n.type==super_object_type::actor) actors.push_back(n.at.address());
 vm.menu_request={3,99,0,0}; // arriving by Esc from the Hall
 vm.set_actors(actors); game::input keys(memory,read_input_actions(files));
 const auto menu=tree.node(6).at.address();
 auto tick=[&] { keys.step(); game::update_save_ui(*session,root,keys.key(0xcb),keys.key(0xcd),keys.key(0x1c),keys.key(1)); game::step(vm,actors); };
 auto press=[&](int key, int ticks) { keys.pulse_key(key); for(int i=0;i<ticks;++i) tick(); };
 auto behaviour=[&] { auto& m=vm.memory(); auto mind=m.u32(m.u32(m.u32(menu+4)+0xC)); return std::pair{m.u32(m.u32(mind+4)+8), m.u32(m.u32(mind+8)+8)}; };
 for(int i=0;i<400;++i) tick();
 const auto in_menu=behaviour();
 REQUIRE(game::select_script_menu_entry(vm,menu,5,false)); // Abandon
 press(0x1c,60);
 REQUIRE(session->confirmation); REQUIRE(session->confirmation_kind==8);
 press(0xcd,10); REQUIRE(session->confirmation_cancel); // No -> Cancel
 press(0x1c,100);
 CHECK_FALSE(session->confirmation); CHECK(session->slot==1u); CHECK(vm.level_request.empty());
 CHECK(behaviour()==in_menu); CHECK(vm.get_variable(menu,55).as_int()==0);
 CHECK(vm.get_variable(menu,17).as_int()==5); CHECK(vm.get_variable(menu,54).as_int()==750); // cursor on Abandon
 press(0xc8,30); CHECK(vm.get_variable(menu,17).as_int()==4); CHECK_FALSE(session->confirmation);
 press(0xd0,30); CHECK(vm.get_variable(menu,17).as_int()==5); CHECK_FALSE(session->confirmation);
 press(0x1c,60); CHECK(session->confirmation); CHECK(session->confirmation_kind==8); // Abandon asks again
 std::filesystem::remove_all(root);
}

TEST_CASE("real data: No in the Hall's Esc menu goes to the main menu without a frame of the old list")
{
 auto dir=real_game_dir(); if(!dir) return; auto data=game_data::locate(*dir); REQUIRE(data);
 auto files=load_level_files(*data,"Menu"); auto header=read_level_header(files); scene tree(files.memory,header);
 game::live_memory memory(files.memory); game::interpreter vm(memory,header.main_actor->address());
 game::register_handlers(vm); game::register_dialog_handlers(vm); game::set_dialog_resolver(vm,files);
 auto root=(std::filesystem::temp_directory_path() / "openrayman-tests")/("menu-no-"+std::to_string(std::random_device{}()));
 game::write_save_slot(root,*dir,1,{}, {}, "ONE",0);
 vm.save_folder=root.string(); auto session=std::make_shared<game::save_session>(); session->slot=1;
 game::install_save_handlers(vm,files,header,tree,*dir,session);
 std::vector<std::uint32_t> actors; for(const auto& n:tree.nodes()) if(n.type==super_object_type::actor) actors.push_back(n.at.address());
 vm.menu_request={3,99,0,0}; vm.set_actors(actors); game::input keys(memory,read_input_actions(files));
 const auto menu=tree.node(6).at.address();
 auto tick=[&] { keys.step(); game::update_save_ui(*session,root,keys.key(0xcb),keys.key(0xcd),keys.key(0x1c),keys.key(1)); game::step(vm,actors); };
 for(int i=0;i<400;++i) tick();
 REQUIRE(game::select_script_menu_entry(vm,menu,5,false)); keys.pulse_key(0x1c); for(int i=0;i<60;++i) tick();
 REQUIRE(session->confirmation);
 keys.pulse_key(0x1c); // No (the default)
 // While our question is up it covers the menu; once it's gone the old in-game list (SAVE...) must be too.
 for(int i=0;i<40;++i) { tick(); if(!session->confirmation) CHECK(vm.screen_text().at(0).text != "/C:SAVE"); }
 CHECK_FALSE(session->confirmation); CHECK(vm.screen_text().at(0).text == "/C:NEW GAME"); CHECK(session->slot==0u);
 std::filesystem::remove_all(root);
}

TEST_CASE("Continue label exists in all five languages and fits 4:3 and widescreen")
{
 // VM language order: 0 English, 1 French, 2 Spanish, 3 Italian, 4 German.
 constexpr const char* expected[5] = { "Continue", "Continuer", "Continuar", "Continua", "Fortsetzen" };
 for(unsigned language = 0; language < 5; ++language)
 {
  INFO("language ", language);
  const auto label = game::ui_text(game::ui_key::continue_game, language);
  CHECK(label == expected[language]);
  game::screen_text slots;
  slots.set(game::menu_continue_entry::slot, 500.0f, 250.0f, "/C:" + label, 255, 20.0f);
  slots.set_field(game::menu_continue_entry::slot, 1, 1.0f);
  for(int width : {1600, 2000})
  {
   const int height = width == 1600 ? 1200 : 1125;
   const float left = (width - height * 4 / 3) / 2.0f;
   const auto r = game::screen_slot_rectangle(slots.at(game::menu_continue_entry::slot), width, height);
   CHECK(r.width > 0);
   CHECK(r.x >= left);
   CHECK(r.x + r.width <= width - left);
   CHECK(r.y >= 0);
   CHECK(r.y + r.height <= height);
  }
 }
}

TEST_CASE("real data: main menu shows Continue only with a save and loads the newest save")
{
 auto dir = real_game_dir(); if(!dir) return;
 auto data = game_data::locate(*dir); REQUIRE(data);
 auto files = load_level_files(*data, "Menu");
 auto header = read_level_header(files);
 scene tree(files.memory, header);
 auto registry = read_save_registry(files.memory, header, tree);

 auto make_general = [&](bool finished, std::int32_t portal) {
  game::live_memory tmp_mem(files.memory);
  game::interpreter tmp_vm(tmp_mem, header.main_actor->address());
  std::vector<std::uint32_t> fix;
  for(const auto& placed : header.placements) fix.push_back(placed.super_object.address());
  if(finished)
  {
   for(auto bit : game::revisit_story_bits) REQUIRE(tmp_vm.set_story_bit(fix, bit));
   // Global controller (node 3 in Menu) var67 is the saved Hall of Doors portal.
   tmp_vm.set_variable(tree.node(3).at.address(), 67, game::value::integer(portal));
  }
  return game::capture_save_entries(tmp_mem, registry.general, registry.general_size);
 };

 // 0: no save; 1: newest is progressed (Enter); 2: newest is progressed (Pad A);
 // 3: newest is fresh (starts Jail_10); 4: Hall Esc menu (no Continue).
 for(int mode : {0, 1, 2, 3, 4})
 {
  INFO("mode ", mode);
  game::live_memory memory(files.memory);
  game::interpreter vm(memory, header.main_actor->address());
  game::register_handlers(vm);
  game::register_dialog_handlers(vm);
  game::set_dialog_resolver(vm, files);
  auto root = (std::filesystem::temp_directory_path() / "openrayman-tests")
   / ("continue-test-" + std::to_string(mode) + "-" + std::to_string(std::random_device{}()));
  std::filesystem::create_directories(root);
  if(mode == 1 || mode == 2 || mode == 4)
  {
   game::write_save_slot(root, *dir, 1, make_general(false, 0), {}, "OLDER", 100, true);
   game::write_save_slot(root, *dir, 2, make_general(true, 7), {{"Learn_10", {std::byte(3)}}}, "NEWEST", 500, true);
   const auto now = std::filesystem::file_time_type::clock::now();
   std::filesystem::last_write_time(root / "Slot1/General.sav", now - std::chrono::hours(2));
   std::filesystem::last_write_time(root / "Slot2/General.sav", now - std::chrono::minutes(1));
  }
  else if(mode == 3)
  {
   game::write_save_slot(root, *dir, 1, make_general(true, 3), {}, "OLD", 500, true);
   game::write_save_slot(root, *dir, 2, make_general(false, 0), {}, "FRESH", 0, true);
   const auto now = std::filesystem::file_time_type::clock::now();
   std::filesystem::last_write_time(root / "Slot1/General.sav", now - std::chrono::hours(2));
   std::filesystem::last_write_time(root / "Slot2/General.sav", now - std::chrono::minutes(1));
  }
  vm.save_folder = root.string();
  auto session = std::make_shared<game::save_session>();
  game::install_save_handlers(vm, files, header, tree, *dir, session);
  std::vector<std::uint32_t> actors;
  for(const auto& n : tree.nodes()) if(n.type == super_object_type::actor) actors.push_back(n.at.address());
  if(mode == 4) { vm.menu_request = {3, 99, 0, 0}; session->slot = 2; }
  vm.set_actors(actors);
  game::input keys(memory, read_input_actions(files));
  const auto controller = tree.node(6).at.address();
  game::menu_back_entry back;
  game::menu_continue_entry cont;
  game::install_menu_back_routing(vm, keys, controller);
  vm.before_think = [&](std::uint32_t actor) {
   if(actor != controller) return false;
   if(back.update(vm, keys, controller)) return true;
   return cont.update(vm, keys, controller);
  };
  auto tick = [&] {
   keys.step();
   game::step(vm, actors, [](std::uint32_t, const std::exception& e) { FAIL(e.what()); });
   game::drop_site_entry(vm, controller, false);
   cont.sync(vm, controller);
  };
  for(int i = 0; i < 450; ++i)
  {
   keys.set_key(0x1C, mode != 4 && i == 240); // pass language prompt
   tick();
  }
  if(mode == 0 || mode == 4)
  {
   CHECK_FALSE(cont.active);
   CHECK_FALSE(cont.selected);
   CHECK_FALSE(vm.screen_text().at(game::menu_continue_entry::slot).used);
   // Five rows centred at 300..700 (unchanged without Continue).
   const int rows[] = {0, 1, 2, 3, 5};
   for(int r = 0; r < 5; ++r) CHECK(vm.screen_text().at(std::size_t(rows[r])).y == doctest::Approx(300.0f + 100.0f * r));
   CHECK(vm.screen_text().at(0).colour == 3);
   CHECK(vm.screen_text().at(0).wobble == 1);
  }
  else
  {
   REQUIRE(cont.active);
   REQUIRE(cont.selected);
   const auto& cslot = vm.screen_text().at(game::menu_continue_entry::slot);
   CHECK(cslot.used);
   CHECK(cslot.text == "/C:Continue");
   CHECK(cslot.y == doctest::Approx(250.0f));
   CHECK(cslot.colour == 3);
   CHECK(cslot.wobble == 1);
   CHECK(vm.get_variable(controller, 53).as_int() == 500);
   CHECK(vm.get_variable(controller, 54).as_int() == 250);
   // Script entries 0,1,2,3,5 sit evenly at 350..750 with New Game un-highlighted.
   const int rows[] = {0, 1, 2, 3, 5};
   for(int r = 0; r < 5; ++r) CHECK(vm.screen_text().at(std::size_t(rows[r])).y == doctest::Approx(350.0f + 100.0f * r));
   CHECK(vm.screen_text().at(0).colour == 1);
   CHECK(vm.screen_text().at(0).wobble == 0);
   // Confirm Continue with Enter or Pad A (button 10 in menus).
   if(mode == 2) keys.set_pad_button(0, 10, true);
   else keys.set_key(0x1C, true);
   tick();
   keys.set_key(0x1C, false);
   keys.set_pad_button(0, 10, false);
   for(int i = 0; i < 10 && vm.level_request.empty(); ++i) tick();
   CHECK(session->slot == 2u);
   CHECK(session->loaded);
   if(mode == 3)
   {
    CHECK(session->name == "FRESH");
    CHECK(vm.level_request == "jail_10");
   }
   else
   {
    CHECK(session->name == "NEWEST");
    CHECK(session->levels.contains("Learn_10"));
    CHECK(vm.level_request == "mapmonde");
    CHECK(vm.menu_request[0] == 7);
    std::vector<std::uint32_t> fix;
    for(const auto& placed : header.placements) fix.push_back(placed.super_object.address());
    CHECK(game::story_has(vm.story_words(fix), 1133));
    CHECK(game::story_has(vm.story_words(fix), 1396));
   }
  }
  std::error_code ignored;
  std::filesystem::remove_all(root, ignored);
 }
}

TEST_CASE("real data: moving past Continue reaches New Game, Load and other entries")
{
 auto dir = real_game_dir(); if(!dir) return;
 auto data = game_data::locate(*dir); REQUIRE(data);
 auto files = load_level_files(*data, "Menu");
 auto header = read_level_header(files);
 scene tree(files.memory, header);
 game::live_memory memory(files.memory);
 game::interpreter vm(memory, header.main_actor->address());
 game::register_handlers(vm);
 game::register_dialog_handlers(vm);
 game::set_dialog_resolver(vm, files);
 auto root = (std::filesystem::temp_directory_path() / "openrayman-tests")
  / ("continue-nav-test-" + std::to_string(std::random_device{}()));
 game::write_save_slot(root, *dir, 1, {}, {}, "ONE", 100, true);
 game::write_save_slot(root, *dir, 2, {}, {}, "TWO", 200, true);
 vm.save_folder = root.string();
 auto session = std::make_shared<game::save_session>();
 game::install_save_handlers(vm, files, header, tree, *dir, session);
 std::vector<std::uint32_t> actors;
 for(const auto& n : tree.nodes()) if(n.type == super_object_type::actor) actors.push_back(n.at.address());
 vm.set_actors(actors);
 game::input keys(memory, read_input_actions(files));
 const auto controller = tree.node(6).at.address();
 game::menu_back_entry back;
 game::menu_continue_entry cont;
 game::menu_name_editor editor;
 game::install_menu_back_routing(vm, keys, controller);
 editor.bind(vm, keys, controller);
 vm.before_think = [&](std::uint32_t actor) {
  if(actor != controller) return false;
  const bool naming = editor.update(vm, keys, controller, session->confirmation);
  if(back.update(vm, keys, controller)) return true;
  if(naming) return false;
  return cont.update(vm, keys, controller);
 };
 auto tick = [&] {
  keys.step();
  game::step(vm, actors, [](std::uint32_t, const std::exception& e) { FAIL(e.what()); });
  editor.sync(vm, controller, session->confirmation);
  game::drop_site_entry(vm, controller, false);
  cont.sync(vm, controller);
 };
 for(int i = 0; i < 450; ++i) { keys.set_key(0x1C, i == 240); tick(); }
 REQUIRE(cont.active);
 REQUIRE(cont.selected);

 // Arrow Down moves from Continue to New Game (row 0, y=350).
 keys.set_key(0xD0, true); for(int i = 0; i < 5; ++i) tick();
 keys.set_key(0xD0, false); for(int i = 0; i < 5; ++i) tick();
 CHECK_FALSE(cont.selected);
 CHECK(vm.get_variable(controller, 17).as_int() == 0);
 CHECK(vm.screen_text().at(0).colour == 3);
 CHECK(vm.screen_text().at(game::menu_continue_entry::slot).colour == 1);
 CHECK(vm.get_variable(controller, 54).as_int() == 350);

 // Arrow Up from New Game returns to Continue.
 keys.set_key(0xC8, true); for(int i = 0; i < 5; ++i) tick();
 keys.set_key(0xC8, false); for(int i = 0; i < 5; ++i) tick();
 CHECK(cont.selected);
 CHECK(vm.get_variable(controller, 54).as_int() == 250);

 // Pad d-pad/stick Down moves from Continue -> New Game -> Load.
 keys.set_pad_axis(0, 5, 32767); for(int i = 0; i < 5; ++i) tick();
 keys.set_pad_axis(0, 5, 0); for(int i = 0; i < 5; ++i) tick();
 CHECK_FALSE(cont.selected);
 CHECK(vm.get_variable(controller, 17).as_int() == 0);
 keys.set_pad_axis(0, 5, 32767); for(int i = 0; i < 5; ++i) tick();
 keys.set_pad_axis(0, 5, 0); for(int i = 0; i < 5; ++i) tick();
 CHECK(vm.get_variable(controller, 17).as_int() == 1); // Load

 // Confirming Load opens the Load list and hides Continue.
 keys.pulse_key(0x1C);
 for(int i = 0; i < 60; ++i) tick();
 CHECK(back.active);
 CHECK_FALSE(cont.active);
 CHECK_FALSE(vm.screen_text().at(game::menu_continue_entry::slot).used);

 // Esc returns to main menu on Load (Continue visible again, unselected).
 keys.pulse_key(1);
 for(int i = 0; i < 60; ++i) tick();
 CHECK_FALSE(back.active);
 CHECK(cont.active);
 CHECK_FALSE(cont.selected);
 CHECK(vm.get_variable(controller, 17).as_int() == 1);

 // Mouse hover onto Continue, then onto New Game, then Enter opens New Game name editor.
 CHECK(cont.select(vm, controller, true));
 CHECK(cont.selected);
 CHECK(vm.get_variable(controller, 54).as_int() == 250);
 CHECK(cont.select(vm, controller, false));
 CHECK(game::select_script_menu_entry(vm, controller, 0, false));
 keys.pulse_key(0x1C);
 for(int i = 0; i < 60; ++i) tick();
 CHECK(editor.active());
 CHECK_FALSE(cont.active);

 // Esc leaves name editor back to main menu on New Game without writing a save.
 keys.pulse_key(1);
 for(int i = 0; i < 80; ++i) tick();
 CHECK_FALSE(editor.active());
 CHECK(cont.active);
 CHECK_FALSE(cont.selected);
 CHECK(vm.get_variable(controller, 17).as_int() == 0);

 std::error_code ignored;
 std::filesystem::remove_all(root, ignored);
}

TEST_CASE("Hall of Doors portal mapping covers mid-level, shared-cutscene and pre-Hall levels (#238)")
{
 auto with_bits = [](std::initializer_list<std::uint32_t> bits) {
  std::vector<std::uint32_t> words(45, 0);
  for(auto bit : bits)
   if(bit >= 1 && (bit - 1) / 32 < words.size())
    words[(bit - 1) / 32] |= 1u << ((bit - 1) % 32);
  return words;
 };
 const auto pre_hall = with_bits({1089, 1091});
 const auto unlocked = with_bits({1133});

 // Pre-Hall: no level maps to a Hall portal until bit 1133 is set.
 CHECK_FALSE(game::hall_portal_for_level("Jail_10", pre_hall));
 CHECK_FALSE(game::hall_portal_for_level("Jail_20", pre_hall));
 CHECK_FALSE(game::hall_portal_for_level("Learn_10", pre_hall));
 CHECK_FALSE(game::hall_portal_for_level("Ski_10", pre_hall));

 // Non-door levels stay unmapped even after the Hall is unlocked.
 CHECK_FALSE(game::hall_portal_for_level("Jail_10", unlocked));
 CHECK_FALSE(game::hall_portal_for_level("Jail_20", unlocked));
 CHECK_FALSE(game::hall_portal_for_level("Menu", unlocked));
 CHECK_FALSE(game::hall_portal_for_level("Mapmonde", unlocked));
 CHECK_FALSE(game::hall_portal_for_level("Bonux", unlocked));
 CHECK_FALSE(game::hall_portal_for_level("Raycap", unlocked));

 // Direct Hall-door levels (case-insensitive) and their sub-levels.
 CHECK(game::hall_portal_for_level("Learn_10", unlocked) == 3);
 CHECK(game::hall_portal_for_level("learn_30", unlocked) == 10);
 CHECK(game::hall_portal_for_level("Bast_22", unlocked) == 10);
 CHECK(game::hall_portal_for_level("Learn_60", unlocked) == 10);
 CHECK(game::hall_portal_for_level("Ski_10", unlocked) == 25);
 CHECK(game::hall_portal_for_level("Ski_60", unlocked) == 25);
 CHECK(game::hall_portal_for_level("Vulca_20", unlocked) == 135);
 CHECK(game::hall_portal_for_level("Chase_22", unlocked) == 15);
 CHECK(game::hall_portal_for_level("Ly_10", unlocked) == 20);
 CHECK(game::hall_portal_for_level("poloc_10", unlocked) == 160);
 CHECK(game::hall_portal_for_level("Rodeo_60", unlocked) == 55);
 CHECK(game::hall_portal_for_level("Bast_09", unlocked) == 130);
 CHECK(game::hall_portal_for_level("Cask_30", unlocked) == 130);
 CHECK(game::hall_portal_for_level("GLob_20", unlocked) == 210);
 CHECK(game::hall_portal_for_level("Whale_10", unlocked) == 45);
 CHECK(game::hall_portal_for_level("Plum_20", unlocked) == 195);
 CHECK(game::hall_portal_for_level("poloc_20", unlocked) == 195);
 CHECK(game::hall_portal_for_level("Nave_20", unlocked) == 80);
 CHECK(game::hall_portal_for_level("Seat_11", unlocked) == 40);
 CHECK(game::hall_portal_for_level("Earth_30", unlocked) == 95);
 CHECK(game::hall_portal_for_level("Ly_20", unlocked) == 115);
 CHECK(game::hall_portal_for_level("Helic_30", unlocked) == 105);
 CHECK(game::hall_portal_for_level("poloc_30", unlocked) == 105);
 CHECK(game::hall_portal_for_level("Morb_20", unlocked) == 118);
 CHECK(game::hall_portal_for_level("Ball", unlocked) == 12);
 CHECK(game::hall_portal_for_level("Mine_10", unlocked) == 12);
 CHECK(game::hall_portal_for_level("poloc_40", unlocked) == 12);
 CHECK(game::hall_portal_for_level("Batam_20", unlocked) == 140);
 CHECK(game::hall_portal_for_level("Astro_10", unlocked) == 140);
 CHECK(game::hall_portal_for_level("Rhop_10", unlocked) == 145);

 // Shared cutscenes follow Mapmonde node 5 behaviour 0's story-bit routing.
 CHECK(game::hall_portal_for_level("Batam_10", with_bits({1133})) == 15);
 CHECK(game::hall_portal_for_level("Batam_10", with_bits({1133, 1097})) == 80);
 CHECK(game::hall_portal_for_level("Batam_10", with_bits({1133, 1097, 1131})) == 118);
 CHECK(game::hall_portal_for_level("nego_10", with_bits({1133})) == 160);
 CHECK(game::hall_portal_for_level("nego_10", with_bits({1133, 1008})) == 195);
 CHECK(game::hall_portal_for_level("nego_10", with_bits({1133, 1008, 1010})) == 105);
 CHECK(game::hall_portal_for_level("nego_10", with_bits({1133, 1008, 1010, 1011})) == 12);
}

TEST_CASE("real data: mid-level and Hall saves load into Mapmonde at the right portal; Jail_20 keeps jail_10 (#238)")
{
 auto dir = real_game_dir(); if(!dir) return;
 auto data = game_data::locate(*dir); REQUIRE(data);
 auto root = (std::filesystem::temp_directory_path() / "openrayman-tests")
  / ("hall-portal-load-" + std::to_string(std::random_device{}()));
 std::filesystem::create_directories(root);

 auto invoke_save = [&](const std::string& level_name, unsigned slot, bool set_hall_unlocked, std::size_t mapmonde_door_node = 0) {
  auto files = load_level_files(*data, level_name);
  auto header = read_level_header(files);
  scene tree(files.memory, header);
  game::live_memory memory(files.memory);
  game::interpreter vm(memory, header.main_actor->address());
  game::register_handlers(vm);
  game::register_dialog_handlers(vm);
  game::set_dialog_resolver(vm, files);
  vm.save_folder = root.string();
  auto session = std::make_shared<game::save_session>();
  session->slot = slot;
  session->name = "TST";
  game::install_save_handlers(vm, files, header, tree, *dir, session);
  const auto global = vm.super_object_of(header.fix_actors[2].address());
  REQUIRE(global != 0);
  if(set_hall_unlocked)
   REQUIRE(vm.set_story_bit(std::span{&global, 1}, 1133));
  vm.set_variable(global, 67, game::value::integer(0)); // stale/unset portal before saving
  if(mapmonde_door_node)
   vm.set_variable(tree.node(90).at.address(), 5, game::value::of(game::value_type::actor, tree.node(mapmonde_door_node).data->address()));
  auto script = memory.allocate(24);
  memory.write<std::uint32_t>(script, 90);
  memory.write<std::uint8_t>(script + 7, std::uint8_t(node_type::function));
  memory.write<std::uint32_t>(script + 8, 0); // active slot
  memory.write<std::uint8_t>(script + 14, 1);
  memory.write<std::uint8_t>(script + 15, std::uint8_t(node_type::integer));
  game::value out;
  REQUIRE(vm.eval(header.main_actor->address(), script, out) == script + 16);
  REQUIRE(out.as_int() == 1);
  return vm.get_variable(global, 67).as_int();
 };

 // Run Menu's Continue (load_save_position) or Load (function 91 -> behaviour 15) for slot 1.
 auto run_menu_load = [&](bool use_continue) {
  auto files = load_level_files(*data, "Menu");
  auto header = read_level_header(files);
  scene tree(files.memory, header);
  game::live_memory memory(files.memory);
  game::interpreter vm(memory, header.main_actor->address());
  game::register_handlers(vm);
  game::register_dialog_handlers(vm);
  game::set_dialog_resolver(vm, files);
  vm.save_folder = root.string();
  auto session = std::make_shared<game::save_session>();
  game::install_save_handlers(vm, files, header, tree, *dir, session);
  std::vector<std::uint32_t> actors;
  for(const auto& n : tree.nodes()) if(n.type == super_object_type::actor) actors.push_back(n.at.address());
  vm.set_actors(actors);
  game::input keys(memory, read_input_actions(files));
  const auto controller = tree.node(6).at.address();
  game::menu_back_entry back;
  game::menu_continue_entry cont;
  game::install_menu_back_routing(vm, keys, controller);
  vm.before_think = [&](std::uint32_t actor) {
   if(actor != controller) return false;
   if(back.update(vm, keys, controller)) return true;
   return cont.update(vm, keys, controller);
  };
  auto tick = [&] {
   keys.step();
   game::step(vm, actors, [](std::uint32_t, const std::exception& e) { FAIL(e.what()); });
   game::drop_site_entry(vm, controller, false);
   cont.sync(vm, controller);
  };
  for(int i = 0; i < 450; ++i) { keys.set_key(0x1C, i == 240); tick(); }
  REQUIRE(cont.active);
  if(use_continue)
  {
   REQUIRE(cont.selected);
   keys.pulse_key(0x1C);
   for(int i = 0; i < 20 && vm.level_request.empty(); ++i) tick();
  }
  else
  {
   // Move from Continue -> New Game -> Load, open Load list, confirm slot 1.
   REQUIRE(cont.select(vm, controller, false));
   REQUIRE(game::select_script_menu_entry(vm, controller, 1, false));
   keys.pulse_key(0x1C);
   for(int i = 0; i < 60; ++i) tick();
   REQUIRE(back.active);
   keys.pulse_key(0x1C);
   for(int i = 0; i < 60 && vm.level_request.empty(); ++i) tick();
  }
  return std::pair{vm.level_request, vm.menu_request[0]};
 };

 // 1. Mid-level save in Ski_10 writes var67 = 25 (Marshes of Awakening) and loads Mapmonde at portal 25.
 CHECK(invoke_save("Ski_10", 1, true) == 25);
 CHECK(game::save_slot_level(root, 1) == "Ski_10");
 {
  const auto [level, portal] = run_menu_load(true);
  CHECK(level == "mapmonde");
  CHECK(portal == 25);
 }
 {
  const auto [level, portal] = run_menu_load(false);
  CHECK(level == "mapmonde");
  CHECK(portal == 25);
 }

 // 2. Older/synthetic Learn_30 save with stale var67 = 0 in General.sav still loads Mapmonde at portal 10 via slot.txt.
 {
  auto files = load_level_files(*data, "Menu");
  auto header = read_level_header(files);
  scene tree(files.memory, header);
  auto registry = read_save_registry(files.memory, header, tree);
  game::live_memory tmp(files.memory);
  game::interpreter tmp_vm(tmp, header.main_actor->address());
  const auto global = tmp_vm.super_object_of(header.fix_actors[2].address());
  REQUIRE(tmp_vm.set_story_bit(std::span{&global, 1}, 1133));
  tmp_vm.set_variable(global, 67, game::value::integer(0));
  auto general = game::capture_save_entries(tmp, registry.general, registry.general_size);
  game::write_save_slot(root, *dir, 1, general, {}, "OLD", 150, true, "Learn_30");
  const auto [level, portal] = run_menu_load(true);
  CHECK(level == "mapmonde");
  CHECK(portal == 10);
 }

 // 3. Save in Mapmonde (arrival/autosave) stores the active door (actor 90.var5 = door 9, Marshes) in var67.
 CHECK(invoke_save("Mapmonde", 1, true, 9) == 25);
 {
  const auto [level, portal] = run_menu_load(true);
  CHECK(level == "mapmonde");
  CHECK(portal == 25);
 }

 // 4. Pre-Hall save in Jail_20 (bit 1133 clear) keeps loading jail_10 and does not redirect to mapmonde.
 CHECK(invoke_save("Jail_20", 1, false) == 0);
 CHECK(game::save_slot_level(root, 1) == "Jail_20");
 {
  const auto [level, portal] = run_menu_load(true);
  CHECK(level == "jail_10");
  CHECK(portal == 0);
 }
 {
  const auto [level, portal] = run_menu_load(false);
  CHECK(level == "jail_10");
  CHECK(portal == 0);
 }

 std::error_code ignored;
 std::filesystem::remove_all(root, ignored);
}

TEST_CASE("short black fade for save loads and picture-less transitions (#239)")
{
 game::level_fade fade;
 CHECK_FALSE(fade.active());
 CHECK_FALSE(fade.scripts_paused());
 CHECK_FALSE(fade.ready_to_load());
 CHECK(fade.alpha() == doctest::Approx(0.0f));
 CHECK(fade.audio_gain() == doctest::Approx(1.0f));

 // Normal Load / Continue: 0.2 s fade to black -> load while black -> 0.3 s fade in.
 fade.begin();
 CHECK(fade.active());
 CHECK(fade.scripts_paused());
 CHECK_FALSE(fade.ready_to_load());
 CHECK(fade.alpha() == doctest::Approx(0.0f));
 CHECK(fade.audio_gain() == doctest::Approx(1.0f));

 fade.advance(0.1f);
 CHECK(fade.scripts_paused());
 CHECK_FALSE(fade.ready_to_load());
 CHECK(fade.alpha() == doctest::Approx(0.5f));
 CHECK(fade.audio_gain() == doctest::Approx(0.5f));

 fade.frame_presented();
 CHECK_FALSE(fade.ready_to_load());
 fade.advance(0.1f);
 CHECK_FALSE(fade.ready_to_load());
 CHECK(fade.audio_gain() == 0);
 fade.advance(1.0f);
 CHECK_FALSE(fade.ready_to_load());
 fade.frame_presented();
 CHECK(fade.ready_to_load());
 CHECK(fade.scripts_paused());
 CHECK(fade.alpha() == doctest::Approx(1.0f));
 CHECK(fade.audio_gain() == doctest::Approx(0.0f));

 // Stays at peak black until the engine finishes loading the new level.
 fade.advance(0.05f);
 CHECK(fade.ready_to_load());
 CHECK(fade.alpha() == doctest::Approx(1.0f));

 fade.finish_load();
 CHECK(fade.active());
 CHECK_FALSE(fade.scripts_paused());
 CHECK_FALSE(fade.ready_to_load());
 CHECK(fade.alpha() == doctest::Approx(1.0f));
 CHECK(fade.audio_gain() == doctest::Approx(0.0f));

 fade.advance(0.15f);
 CHECK(fade.active());
 CHECK(fade.alpha() == doctest::Approx(0.5f));
 CHECK(fade.audio_gain() == doctest::Approx(0.5f));

 fade.advance(0.15f);
 CHECK_FALSE(fade.active());
 CHECK(fade.alpha() == doctest::Approx(0.0f));
 CHECK(fade.audio_gain() == doctest::Approx(1.0f));

 // Already-black entry (cutscene skip ended with a picture-less level change): present black, then 0.3 s fade in.
 fade.begin(true);
 CHECK_FALSE(fade.ready_to_load());
 CHECK(fade.audio_gain() == 0);
 fade.frame_presented();
 CHECK(fade.ready_to_load());
 CHECK(fade.alpha() == doctest::Approx(1.0f));
 fade.finish_load();
 CHECK(fade.active());
 CHECK_FALSE(fade.ready_to_load());
 CHECK(fade.alpha() == doctest::Approx(1.0f));
 fade.advance(0.3f);
 CHECK_FALSE(fade.active());

 // Negative dt is clamped and reset clears mid-fade state.
 fade.begin();
 fade.advance(-1.0f);
 CHECK(fade.alpha() == doctest::Approx(0.0f));
 fade.reset();
 CHECK_FALSE(fade.active());
}

TEST_CASE("startup Ubi Soft splash screen timing and skip (#243)")
{
 game::startup_splash splash;
 CHECK_FALSE(splash.active());
 CHECK(splash.at == game::startup_splash::phase::none);
 CHECK(splash.alpha() == doctest::Approx(0.0f));

 // Normal 2.25 s cycle: 0.25 s fade in, 1.75 s hold, 0.25 s fade out.
 splash.begin();
 CHECK(splash.active());
 CHECK(splash.at == game::startup_splash::phase::fade_in);
 CHECK(splash.alpha() == doctest::Approx(0.0f));

 splash.advance(0.125f);
 CHECK(splash.at == game::startup_splash::phase::fade_in);
 CHECK(splash.alpha() == doctest::Approx(0.5f));

 splash.advance(0.125f);
 CHECK(splash.at == game::startup_splash::phase::hold);
 CHECK(splash.alpha() == doctest::Approx(1.0f));

 splash.advance(1.0f);
 CHECK(splash.at == game::startup_splash::phase::hold);
 CHECK(splash.alpha() == doctest::Approx(1.0f));

 splash.advance(0.75f);
 CHECK(splash.at == game::startup_splash::phase::fade_out);
 CHECK(splash.alpha() == doctest::Approx(1.0f));

 splash.advance(0.125f);
 CHECK(splash.at == game::startup_splash::phase::fade_out);
 CHECK(splash.alpha() == doctest::Approx(0.5f));

 splash.advance(0.125f);
 CHECK_FALSE(splash.active());
 CHECK(splash.at == game::startup_splash::phase::none);
 CHECK(splash.alpha() == doctest::Approx(0.0f));

 // Advancing across phase boundaries carries leftover time.
 splash.begin();
 splash.advance(0.5f);
 CHECK(splash.at == game::startup_splash::phase::hold);
 CHECK(splash.alpha() == doctest::Approx(1.0f));
 splash.advance(1.625f);
 CHECK(splash.at == game::startup_splash::phase::fade_out);
 CHECK(splash.alpha() == doctest::Approx(0.5f));
 splash.advance(1.0f);
 CHECK_FALSE(splash.active());

 // Skip immediately dismisses from any phase.
 splash.begin();
 splash.advance(0.1f);
 splash.skip();
 CHECK_FALSE(splash.active());
 CHECK(splash.alpha() == doctest::Approx(0.0f));

 splash.begin();
 splash.advance(1.0f);
 CHECK(splash.at == game::startup_splash::phase::hold);
 splash.skip();
 CHECK_FALSE(splash.active());

 splash.begin();
 splash.advance(2.1f);
 CHECK(splash.at == game::startup_splash::phase::fade_out);
 splash.skip();
 CHECK_FALSE(splash.active());

 // Negative dt is clamped and reset clears mid-splash state.
 splash.begin();
 splash.advance(-1.0f);
 CHECK(splash.at == game::startup_splash::phase::fade_in);
 CHECK(splash.alpha() == doctest::Approx(0.0f));
 splash.reset();
 CHECK_FALSE(splash.active());
}

TEST_CASE("real data: Continue appears on the very first tick the main menu entries exist (#147)")
{
 auto dir = real_game_dir(); if(!dir) return;
 auto data = game_data::locate(*dir); REQUIRE(data);
 auto files = load_level_files(*data, "Menu");
 auto header = read_level_header(files);
 scene tree(files.memory, header);

 for(bool saved_language : {false, true})
 {
  INFO("saved_language ", saved_language);
  game::live_memory memory(files.memory);
  game::interpreter vm(memory, header.main_actor->address());
  game::register_handlers(vm);
  game::register_dialog_handlers(vm);
  game::set_dialog_resolver(vm, files);
  auto root = (std::filesystem::temp_directory_path() / "openrayman-tests")
   / ("continue-first-tick-" + std::to_string(saved_language) + "-" + std::to_string(std::random_device{}()));
  game::write_save_slot(root, *dir, 1, {}, {}, "ONE", 100, true);
  vm.save_folder = root.string();
  auto session = std::make_shared<game::save_session>();
  game::install_save_handlers(vm, files, header, tree, *dir, session);
  std::vector<std::uint32_t> actors;
  for(const auto& n : tree.nodes()) if(n.type == super_object_type::actor) actors.push_back(n.at.address());
  if(saved_language)
  {
   std::vector<std::uint32_t> fix;
   for(const auto& placed : header.placements) fix.push_back(placed.super_object.address());
   REQUIRE(vm.set_story_bit(fix, 1006));
  }
  vm.set_actors(actors);
  game::input keys(memory, read_input_actions(files));
  const auto controller = tree.node(6).at.address();
  game::menu_back_entry back;
  game::menu_continue_entry cont;
  game::install_menu_back_routing(vm, keys, controller);
  vm.before_think = [&](std::uint32_t actor) {
   if(actor != controller) return false;
   if(back.update(vm, keys, controller)) return true;
   return cont.update(vm, keys, controller);
  };
  auto main_menu_visible = [&] {
   const auto& slot0 = vm.screen_text().at(0);
   return slot0.used && slot0.alpha != 0 && slot0.text == "/C:NEW GAME";
  };
  auto tick = [&] {
   keys.step();
   game::step(vm, actors, [](std::uint32_t, const std::exception& e) { FAIL(e.what()); });
   game::drop_site_entry(vm, controller, false);
   cont.sync(vm, controller);
  };

  // 1. Initial main menu appearance (behaviour 1 -> 11 or behaviour 0 -> 11):
  // on the very first tick NEW GAME exists, Continue must already exist and be selected.
  bool saw_initial = false;
  for(int i = 0; i < 450; ++i)
  {
   keys.set_key(0x1C, !saved_language && i == 240);
   tick();
   if(main_menu_visible())
   {
    const auto& cslot = vm.screen_text().at(game::menu_continue_entry::slot);
    if(!saw_initial)
    {
     saw_initial = true;
     CHECK(cont.active);
     CHECK(cont.selected);
     CHECK(cslot.used);
     CHECK(cslot.alpha == 255);
     CHECK(cslot.text == "/C:Continue");
     CHECK(cslot.y == doctest::Approx(250.0f));
     CHECK(cslot.colour == 3);
     CHECK(vm.screen_text().at(0).y == doctest::Approx(350.0f));
     CHECK(vm.screen_text().at(0).colour == 1);
     CHECK(vm.get_variable(controller, 54).as_int() == 250);
    }
    // Never drops out on any subsequent tick (including across meta_action_0 -> behaviour 11).
    CHECK(cslot.used);
    CHECK(cslot.alpha == 255);
   }
  }
  REQUIRE(saw_initial);

  // 2. Open Load submenu, then press Esc to return to the main menu (behaviour 10 -> 11).
  REQUIRE(cont.select(vm, controller, false));
  REQUIRE(game::select_script_menu_entry(vm, controller, 1, false));
  keys.pulse_key(0x1C);
  for(int i = 0; i < 60; ++i) tick();
  REQUIRE(back.active);
  REQUIRE_FALSE(main_menu_visible());
  REQUIRE_FALSE(vm.screen_text().at(game::menu_continue_entry::slot).used);

  keys.pulse_key(1); // Esc from Load
  bool saw_return = false;
  for(int i = 0; i < 60; ++i)
  {
   tick();
   if(main_menu_visible())
   {
    const auto& cslot = vm.screen_text().at(game::menu_continue_entry::slot);
    if(!saw_return)
    {
     saw_return = true;
     CHECK(cont.active);
     CHECK_FALSE(cont.selected);
     CHECK(cslot.used);
     CHECK(cslot.alpha == 255);
     CHECK(cslot.text == "/C:Continue");
     CHECK(cslot.y == doctest::Approx(250.0f));
     CHECK(cslot.colour == 1);
     CHECK(vm.screen_text().at(0).y == doctest::Approx(350.0f));
     CHECK(vm.screen_text().at(1).y == doctest::Approx(450.0f));
     CHECK(vm.screen_text().at(1).colour == 3);
     CHECK(vm.screen_text().at(game::menu_back_entry::slot).alpha == 0);
    }
    CHECK(cslot.used);
    CHECK(cslot.alpha == 255);
   }
  }
  REQUIRE(saw_return);

  std::error_code ignored;
  std::filesystem::remove_all(root, ignored);
 }
}

TEST_CASE("every cutscene skip fades to black before it runs, not only the first")
{
	game::skip_fade fade;
	for(int skip = 0; skip < 3; skip++)
	{
		float last = 0;
		int frames = 0;
		while(fade.darken(1 / 60.0f))
		{
			CHECK(fade.darkness() > last);
			last = fade.darkness();
			frames++;
		}
		CHECK(frames >= 12); // 0.2 s
		CHECK(frames <= 13);
		CHECK(last == 1.0f); // a black frame was shown before the fast-forward
		CHECK_FALSE(fade.darken(1 / 60.0f));
		fade.finish(false);
		CHECK(fade.darkness() == 1.0f);
		for(int i = 0; i < 20; i++) fade.lighten(1 / 60.0f, false);
		CHECK(fade.at == game::skip_fade::phase::none);
	}

	// Stopped halfway it turns back from there, and a skip during that picks up again from there.
	for(int i = 0; i < 6; i++) fade.darken(1 / 60.0f);
	const float half = fade.darkness();
	fade.lighten(0, false);
	CHECK(fade.darkness() == doctest::Approx(half));
	fade.darken(0);
	CHECK(fade.darkness() == doctest::Approx(half));

	fade.finish(true); // into another level
	fade.lighten(1, true);
	CHECK(fade.darkness() == 1.0f);

	// A skip stopped while the screen is black (another window, a key) comes back by itself.
	fade = {};
	while(fade.darken(1 / 60.0f)) {}
	REQUIRE(fade.at == game::skip_fade::phase::black);
	for(int i = 0; i < 20; i++) fade.lighten(1 / 60.0f, false);
	CHECK(fade.darkness() == 0.0f);
}

TEST_CASE("the A press that closes the last dialogue page doesn't jump")
{
	game::dialogue_button a;
	auto r = a.update(false, false, true); // playing: A jumps
	CHECK(r.jump);
	CHECK_FALSE(r.page);
	r = a.update(true, true, true); // that jump starts a talk: it doesn't turn the first page
	CHECK_FALSE(r.page);
	a.update(true, true, false);

	r = a.update(true, true, true); // turns (and closes) the page
	CHECK(r.page);
	CHECK_FALSE(r.jump);
	r = a.update(false, false, true); // the talk is over, A still held
	CHECK_FALSE(r.page);
	CHECK_FALSE(r.jump);
	a.update(false, false, false);
	r = a.update(false, false, true); // a new press jumps again
	CHECK(r.jump);
	a.update(false, false, false);

	// A letterboxed scene where Rayman can already move: A does both, as before.
	a.update(true, false, false);
	r = a.update(true, false, true);
	CHECK(r.page);
	CHECK(r.jump);
}
