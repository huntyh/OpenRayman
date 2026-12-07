// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#include <openrayman/game/device_glyphs.h>
#include <openrayman/game/dialog.h>
#include <openrayman/game/live_memory.h>
#include <openrayman/game/menu.h>
#include <openrayman/game/screen_text.h>
#include <openrayman/game/ui_text.h>
#include <openrayman/game_data.h>
#include <openrayman/memory_image.h>

#include <cstdlib>
#include <doctest/doctest.h>

using namespace openrayman::game;

TEST_CASE("device glyphs: control words map across all five languages")
{
	// English (0, QWERTY)
	CHECK(control_for_word("A", 0, 200) == control_action::jump);
	CHECK(control_for_word("Space", 0, 200) == control_action::shoot);
	CHECK(control_for_word("Ctrl", 0, 200) == control_action::strafe);
	CHECK(control_for_word("Z", 0, 200) == control_action::strafe);
	CHECK(control_for_word("Q", 0, 200) == control_action::camera_left);
	CHECK(control_for_word("W", 0, 200) == control_action::camera_right);
	CHECK(control_for_word("0", 0, 200) == control_action::camera_look);
	CHECK(control_for_word("J", 0, 200) == control_action::j_action);
	CHECK(control_for_word("Enter", 0, 200) == control_action::confirm);
	CHECK(control_for_word("enter", 0, 400) == control_action::confirm);
	CHECK(control_for_word("ESC", 0, 200) == control_action::pause);
	CHECK(control_for_word("p", 0, 800) == control_action::move);
	CHECK(control_for_word("Up", 0, 200) == control_action::move_up);
	CHECK(control_for_word("Down", 0, 200) == control_action::move_down);
	CHECK(control_for_word("Left", 0, 400) == control_action::move_left);
	CHECK(control_for_word("Right", 0, 400) == control_action::move_right);

	// French (1, AZERTY)
	CHECK(control_for_word("Q", 1, 200) == control_action::jump);
	CHECK(control_for_word("Space", 1, 200) == control_action::shoot);
	CHECK(control_for_word("W", 1, 200) == control_action::strafe);
	CHECK(control_for_word("A", 1, 200) == control_action::camera_left);
	CHECK(control_for_word("Z", 1, 200) == control_action::camera_right);
	CHECK(control_for_word("Entree", 1, 200) == control_action::confirm);
	CHECK(control_for_word("Entr\xe9" "e", 1, 200) == control_action::confirm);
	CHECK(control_for_word("Haut", 1, 200) == control_action::move_up);
	CHECK(control_for_word("Bas", 1, 200) == control_action::move_down);
	CHECK(control_for_word("Gauche", 1, 200) == control_action::move_left);
	CHECK(control_for_word("Droite", 1, 200) == control_action::move_right);

	// Spanish (2) and Italian (3)
	CHECK(control_for_word("Intro", 2, 200) == control_action::confirm);
	CHECK(control_for_word("Spazio", 3, 200) == control_action::shoot);
	CHECK(control_for_word("Invio", 3, 400) == control_action::confirm);
	CHECK(control_for_word("Gi\xf9", 3, 200) == control_action::move_down);
	CHECK(control_for_word("Q", 2, 200, 528) == control_action::camera_left);
	CHECK(control_for_word("Q", 2, 200, 213) == control_action::jump);
	CHECK(control_for_word("Q", 3, 200, 213) == control_action::jump);
	// Spanish conjunction "y" must never match as German dive key.
	CHECK_FALSE(control_for_word("y", 2, 200));
	CHECK_FALSE(control_for_word("y", 2, 400));

	// German (4, QWERTZ)
	CHECK(control_for_word("A", 4, 200) == control_action::jump);
	CHECK(control_for_word("Y", 4, 200) == control_action::strafe);
	CHECK(control_for_word("STRG", 4, 200) == control_action::strafe);
	CHECK(control_for_word("Hoch", 4, 200) == control_action::move_up);
	CHECK(control_for_word("Runter", 4, 200) == control_action::move_down);
	CHECK(control_for_word("Links", 4, 200) == control_action::move_left);
	CHECK(control_for_word("Rechts", 4, 200) == control_action::move_right);

	// Unmapped keys and ordinary words stay untouched.
	CHECK_FALSE(control_for_word("F1", 0, 200));
	CHECK_FALSE(control_for_word("End", 0, 200));
	CHECK_FALSE(control_for_word("Ende", 4, 200));
	CHECK_FALSE(control_for_word("fine", 3, 200));
	CHECK_FALSE(control_for_word("Rayman", 0, 200));
	CHECK_FALSE(control_for_word("A", 0, 400));
	CHECK_FALSE(control_for_word("p", 0, 200));
}

TEST_CASE("device glyphs: control sequences and per-device assets")
{
	auto move = control_glyphs(control_action::move);
	REQUIRE(move.size() == 2);
	CHECK(move[0] == glyph_icon::stick_l);
	CHECK(move[1] == glyph_icon::dpad);

	auto strafe = control_glyphs(control_action::strafe);
	REQUIRE(strafe.size() == 3);
	CHECK(strafe[0] == glyph_icon::west);
	CHECK(strafe[1] == glyph_icon::lt);
	CHECK(strafe[2] == glyph_icon::rt);

	auto look = control_glyphs(control_action::camera_look);
	REQUIRE(look.size() == 3);
	CHECK(look[0] == glyph_icon::lb);
	CHECK(look[1] == glyph_icon::plus);
	CHECK(look[2] == glyph_icon::rb);

	// Positional Switch mapping: south=B, east=A, west=Y, north=X.
	CHECK(glyph_asset_for(glyph_device::nintendo_switch, glyph_icon::south)->path == "switch/switch_button_b.png");
	CHECK(glyph_asset_for(glyph_device::nintendo_switch, glyph_icon::east)->path == "switch/switch_button_a.png");
	CHECK(glyph_asset_for(glyph_device::nintendo_switch, glyph_icon::west)->path == "switch/switch_button_y.png");
	CHECK(glyph_asset_for(glyph_device::nintendo_switch, glyph_icon::north)->path == "switch/switch_button_x.png");
	CHECK(glyph_asset_for(glyph_device::xbox, glyph_icon::south)->path == "xbox/xbox_button_a.png");
	CHECK(glyph_asset_for(glyph_device::playstation, glyph_icon::south)->path == "playstation/playstation_button_cross.png");
	CHECK(glyph_asset_for(glyph_device::steam_deck, glyph_icon::south)->path == "steamdeck/steamdeck_button_a.png");
	CHECK_FALSE(glyph_asset_for(glyph_device::keyboard, glyph_icon::south));

	for(auto dev : {glyph_device::xbox, glyph_device::playstation, glyph_device::nintendo_switch, glyph_device::steam_deck})
		for(int i = 0; i < int(glyph_icon::count); ++i)
		{
			auto asset = glyph_asset_for(dev, glyph_icon(i));
			REQUIRE(asset);
			CHECK_FALSE(asset->path.empty());
			CHECK(asset->aspect > 0.3f);
			CHECK(asset->aspect < 1.5f);
		}

	CHECK(parse_glyph_device("keyboard") == glyph_device::keyboard);
	CHECK(parse_glyph_device("Xbox") == glyph_device::xbox);
	CHECK(parse_glyph_device("playstation") == glyph_device::playstation);
	CHECK(parse_glyph_device("switch") == glyph_device::nintendo_switch);
	CHECK(parse_glyph_device("steamdeck") == glyph_device::steam_deck);
	CHECK_FALSE(parse_glyph_device("atari"));
}

TEST_CASE("device glyphs: text rewriting preserves keyboard text, punctuation and typing reveal")
{
	const std::string sample = "/o400:press /o200:A/o400: to jump. press /o200:Space/o400: to shoot.";
	auto kb = rewrite_control_text(sample, 20, glyph_device::keyboard, 0);
	CHECK(kb.prepared == sample);
	CHECK(kb.revealed == 20);

	auto pad = rewrite_control_text(sample, 100, glyph_device::xbox, 0);
	CHECK(pad.prepared == "/o400:press /o200:/g0:/o400: to jump. press /o200:/g1:/o400: to shoot.");
	// Original visible chars: "press A to jump. press Space to shoot." = 38; "Space" (5) -> 1 glyph => 34.
	CHECK(pad.revealed == 34);

	// Mid-typing reveal: after "press A to jump. press S" (24 chars), the shoot glyph is revealed.
	auto mid = rewrite_control_text(sample, 24, glyph_device::xbox, 0);
	CHECK(mid.revealed == 24);

	// Trailing punctuation inside /o200: (as in non-English ID 489) and spaces (ID 404) are preserved.
	auto esc = rewrite_control_text("/o400:press /o200:ESC.:", 50, glyph_device::playstation, 1);
	CHECK(esc.prepared == "/o400:press /o200:/g8:.:");
	auto enter_sp = rewrite_control_text("/C:press /O200:Enter /O0:to save.", 50, glyph_device::xbox, 0);
	CHECK(enter_sp.prepared == "/C:press /O200:/g0: /O0:to save.");

	// /o400: does NOT carry across /L: to accidentally match ordinary words (EN ID 329, ES ID 526).
	const std::string id329 = "/o400:From here, we can let you/l:enter /o200:other worlds/o400:.";
	CHECK(rewrite_control_text(id329, 100, glyph_device::xbox, 0, 329).prepared == id329);
	const std::string id526 = "/o400:Repite esta maniobra/L:hasta que llegues/L:arriba.:";
	CHECK(rewrite_control_text(id526, 100, glyph_device::xbox, 2, 526).prepared == id526);

	// Our own ui_text hints follow the active device across all 5 languages.
	for(unsigned lang = 0; lang < 5; ++lang)
	{
		auto cont = rewrite_control_text(ui_text(ui_key::continue_hint, lang, glyph_device::xbox), 200, glyph_device::xbox, lang);
		CHECK(cont.prepared.find("/g0:") != std::string::npos);
		auto pad_hint = ui_text(ui_key::name_pad_hint, lang, glyph_device::playstation);
		CHECK(pad_hint.find("/g0:=") != std::string::npos);
		CHECK(pad_hint.find("/g1:=") != std::string::npos);
		CHECK(pad_hint.find("/g8:=") != std::string::npos);
	}
}

TEST_CASE("device glyphs: layout advances by glyph width on both dialog and slot paths")
{
	// Generated dialog path
	dialog_text dlg;
	dlg.prepared = "/o400:Use /o800:p/o400:!";
	dlg.revealed = 100;
	dlg.widths.fill(0.4f);
	dlg.default_scale = 1.0f;
	dlg.screen = true;
	apply_device_glyphs(dlg, glyph_device::xbox, 0);
	auto layout = layout_dialog(dlg);
	// "Use " (4) + stick_l (1) + dpad (1) + "!" (1) = 7 items.
	REQUIRE(layout.glyphs.size() == 7);
	CHECK_FALSE(layout.glyphs[3].icon);
	REQUIRE(layout.glyphs[4].icon);
	REQUIRE(layout.glyphs[5].icon);
	CHECK(*layout.glyphs[4].icon == glyph_icon::stick_l);
	CHECK(*layout.glyphs[5].icon == glyph_icon::dpad);
	CHECK(layout.glyphs[4].screen_colour == 200);
	const float stick_adv = dialog_glyph_advance(glyph_device::xbox, glyph_icon::stick_l);
	const float dpad_adv = dialog_glyph_advance(glyph_device::xbox, glyph_icon::dpad);
	CHECK(layout.glyphs[4].advance == doctest::Approx(stick_adv));
	CHECK(layout.glyphs[5].x == doctest::Approx(layout.glyphs[4].x + stick_adv));
	CHECK(layout.glyphs[6].x == doctest::Approx(layout.glyphs[5].x + dpad_adv));
	CHECK(layout.width == doctest::Approx(5 * 0.4f + stick_adv + dpad_adv));

	// Narrower icons advance less than full circular buttons (PlayStation Options vs Cross).
	CHECK(dialog_glyph_advance(glyph_device::playstation, glyph_icon::start)
		< dialog_glyph_advance(glyph_device::playstation, glyph_icon::south));

	// Screen-slot path
	dialog_text slot_dlg;
	slot_dlg.prepared = "/C:Press /O200:Enter/O-1:";
	slot_dlg.revealed = 100;
	slot_dlg.screen = true;
	slot_dlg.z = 16;
	slot_dlg.tint = std::array<float, 4>{1, 1, 1, 1};
	auto metrics = screen_slot_metrics(16);
	slot_dlg.widths.fill(float(metrics.advance));
	slot_dlg.widths[0] = float(metrics.space);
	slot_dlg.default_scale = 1.0f;
	apply_device_glyphs(slot_dlg, glyph_device::playstation, 0);
	auto slot_layout = layout_dialog(slot_dlg);
	// "Press " (6) + south (1) = 7 items.
	REQUIRE(slot_layout.glyphs.size() == 7);
	REQUIRE(slot_layout.glyphs[6].icon);
	CHECK(*slot_layout.glyphs[6].icon == glyph_icon::south);
	const float expected_adv = slot_glyph_advance(glyph_device::playstation, glyph_icon::south, float(metrics.height));
	CHECK(slot_layout.glyphs[6].advance == doctest::Approx(expected_adv));
	CHECK(slot_layout.width == doctest::Approx(5 * float(metrics.advance) + float(metrics.space) + expected_adv));

	// Hit rectangle stays valid and shrinks when "Enter" becomes a single glyph.
	screen_text st;
	st.set(0, 500, 660, "/C:Press /O200:Enter/O-1:", 255, 16);
	auto r_kb = screen_slot_rectangle(st.at(0), 960, 720, glyph_device::keyboard, 0);
	auto r_pad = screen_slot_rectangle(st.at(0), 960, 720, glyph_device::xbox, 0);
	CHECK(r_pad.width > 0);
	CHECK(r_pad.width < r_kb.width);
	CHECK(r_pad.x + r_pad.width * 0.5f == doctest::Approx(480.0f));
}

TEST_CASE("device glyphs: real game string tables across all five languages")
{
	const char* dir = std::getenv("OPENRAYMAN_GAME_DIR");
	if(!dir || !*dir) return;
	auto game = openrayman::game_data::locate(dir);
	REQUIRE(game);
	auto files = openrayman::load_level_files(*game, "Learn_10");
	live_memory live(files.memory);

	for(unsigned lang = 0; lang < 5; ++lang)
	{
		auto resolve = make_dialog_resolver(live, files, lang);
		auto check_has = [&](int id, std::string_view token) {
			auto raw = resolve(id);
			REQUIRE(raw);
			auto rw = rewrite_control_text(*raw, int(raw->size()), glyph_device::xbox, lang, id);
			CHECK(rw.prepared.find(token) != std::string::npos);
		};
		// Move (/o800:p -> stick_l + dpad) and Jump (south) in Hall of Doors (ID 470).
		check_has(470, "/g9:/g14:");
		check_has(470, "/g0:");
		// Helicopter jump (ID 213, including ES/IT Q typo).
		check_has(213, "/g0:");
		// Shoot (ID 258 -> east).
		check_has(258, "/g1:");
		// Strafe/lock (ID 471 -> west, lt, rt).
		check_has(471, "/g2:/g6:/g7:");
		// Camera tutorial (ID 528 -> strafe, lb, lb+plus+rb, rb).
		check_has(528, "/g2:/g6:/g7:");
		check_has(528, "/g4:");
		check_has(528, "/g4:/g19:/g5:");
		check_has(528, "/g5:");
		// Swim/dive/resurface (ID 530 -> move, strafe, jump).
		check_has(530, "/g9:/g14:");
		check_has(530, "/g2:/g6:/g7:");
		check_has(530, "/g0:");
		// J action (ID 521 -> north).
		check_has(521, "/g3:");
		// Confirm + pause (ID 489 -> south + start).
		check_has(489, "/g0:");
		check_has(489, "/g8:");

		// Non-control story strings stay untouched.
		for(int story_id : {1, 10, 329, 433, 526})
		{
			auto raw = resolve(story_id);
			REQUIRE(raw);
			auto rw = rewrite_control_text(*raw, int(raw->size()), glyph_device::xbox, lang, story_id);
			CHECK(rw.prepared == *raw);
		}
	}
}
