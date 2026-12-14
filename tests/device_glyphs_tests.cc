// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#include <openrayman/game/device_glyphs.h>
#include <openrayman/game/dialog.h>
#include <openrayman/game/input.h>
#include <openrayman/game/handlers.h>
#include <openrayman/game/interpreter.h>
#include <openrayman/game/live_memory.h>
#include <openrayman/game/menu.h>
#include <openrayman/game/screen_text.h>
#include <openrayman/game/ui_text.h>
#include <openrayman/game_data.h>
#include <openrayman/level_header.h>
#include <openrayman/memory_image.h>
#include <openrayman/scene.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <cstdlib>
#include <doctest/doctest.h>

using namespace openrayman::game;

namespace
{
	std::string tok(glyph_icon icon)
	{
		return "/g" + std::to_string(int(icon)) + ":";
	}
}

TEST_CASE("device glyphs: control words map across all five languages")
{
	// English (0, QWERTY)
	CHECK(control_for_word("A", 0, 200) == control_action::jump);
	CHECK(control_for_word("Space", 0, 200) == control_action::confirm_space);
	CHECK(control_for_word("Space", 0, 400) == control_action::confirm_space);
	CHECK(control_for_word("Space", 0, 200, 514) == control_action::shoot);
	CHECK(control_for_word("Space", 0, 200, -1, "press /o200:Space/o400: to shoot.") == control_action::shoot);
	CHECK(control_for_word("Space", 0, 200, -1, "Press /o200:Space/o400: to continue.") == control_action::confirm_space);
	CHECK(control_for_word("Ctrl", 0, 200) == control_action::strafe);
	CHECK(control_for_word("Z", 0, 200) == control_action::dive);
	CHECK(control_for_word("Q", 0, 200) == control_action::camera_left);
	CHECK(control_for_word("W", 0, 200) == control_action::camera_right);
	CHECK(control_for_word("0", 0, 200) == control_action::camera_look);
	CHECK(control_for_word("End", 0, 200) == control_action::camera_end);
	CHECK(control_for_word("J", 0, 200) == control_action::j_action);
	CHECK(control_for_word("F1", 0, 200) == control_action::help);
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
	CHECK(control_for_word("Space", 1, 200, 514) == control_action::shoot);
	CHECK(control_for_word("Espace", 1, 200) == control_action::confirm_space);
	CHECK(control_for_word("W", 1, 200) == control_action::dive);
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
	CHECK(control_for_word("Espacio", 2, 200) == control_action::confirm_space);
	CHECK(control_for_word("Spazio", 3, 200, 514) == control_action::shoot);
	CHECK(control_for_word("Spazio", 3, 200) == control_action::confirm_space);
	CHECK(control_for_word("Invio", 3, 400) == control_action::confirm);
	CHECK(control_for_word("fine", 3, 200) == control_action::camera_end);
	CHECK(control_for_word("Gi\xf9", 3, 200) == control_action::move_down);
	CHECK(control_for_word("Q", 2, 200, 528) == control_action::camera_left);
	CHECK(control_for_word("Q", 2, 200, 213) == control_action::jump);
	CHECK(control_for_word("Q", 3, 200, 213) == control_action::jump);
	// Spanish conjunction "y" must never match as German dive key.
	CHECK_FALSE(control_for_word("y", 2, 200));
	CHECK_FALSE(control_for_word("y", 2, 400));

	// German (4, QWERTZ)
	CHECK(control_for_word("A", 4, 200) == control_action::jump);
	CHECK(control_for_word("Y", 4, 200) == control_action::dive);
	CHECK(control_for_word("STRG", 4, 200) == control_action::strafe);
	CHECK(control_for_word("Eingabe", 4, 200) == control_action::confirm);
	CHECK(control_for_word("Leertaste", 4, 200) == control_action::confirm_space);
	CHECK(control_for_word("Ende", 4, 200) == control_action::camera_end);
	CHECK(control_for_word("Hoch", 4, 200) == control_action::move_up);
	CHECK(control_for_word("Runter", 4, 200) == control_action::move_down);
	CHECK(control_for_word("Links", 4, 200) == control_action::move_left);
	CHECK(control_for_word("Rechts", 4, 200) == control_action::move_right);

	// All 8 shooting/action-11 string IDs map Space/Spazio to shoot (East), never confirm_space (South).
	for(int shoot_id : {258, 259, 475, 514, 555, 561, 566, 571})
	{
		CHECK(control_for_word("Space", 0, 200, shoot_id) == control_action::shoot);
		CHECK(control_for_word("Spazio", 3, 200, shoot_id) == control_action::shoot);
	}
	// Non-shoot string IDs map Space to confirm_space (South on pad).
	CHECK(control_for_word("Space", 0, 200, 665) == control_action::confirm_space);

	// Ordinary words and wrong banks stay untouched.
	CHECK_FALSE(control_for_word("Rayman", 0, 200));
	CHECK_FALSE(control_for_word("A", 0, 400));
	CHECK_FALSE(control_for_word("F1", 0, 400));
	CHECK_FALSE(control_for_word("End", 0, 400));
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
	CHECK(control_glyphs(control_action::dive).size() == 3);

	auto look = control_glyphs(control_action::camera_look);
	REQUIRE(look.size() == 3);
	CHECK(look[0] == glyph_icon::lb);
	CHECK(look[1] == glyph_icon::plus);
	CHECK(look[2] == glyph_icon::rb);

	// Enter and non-shooting Space both map to South (A) on gamepads; shooting Space maps to East (B).
	REQUIRE(control_glyphs(control_action::confirm, glyph_device::xbox).size() == 1);
	CHECK(control_glyphs(control_action::confirm, glyph_device::xbox)[0] == glyph_icon::south);
	REQUIRE(control_glyphs(control_action::confirm_space, glyph_device::xbox).size() == 1);
	CHECK(control_glyphs(control_action::confirm_space, glyph_device::xbox)[0] == glyph_icon::south);
	REQUIRE(control_glyphs(control_action::shoot, glyph_device::xbox).size() == 1);
	CHECK(control_glyphs(control_action::shoot, glyph_device::xbox)[0] == glyph_icon::east);

	// F1 maps to Select on gamepads and F1 keycap on keyboard; End maps to Right Stick click on gamepads and [End][E] on keyboard.
	REQUIRE(control_glyphs(control_action::help, glyph_device::xbox).size() == 1);
	CHECK(control_glyphs(control_action::help, glyph_device::xbox)[0] == glyph_icon::select);
	REQUIRE(control_glyphs(control_action::help, glyph_device::playstation).size() == 1);
	CHECK(control_glyphs(control_action::help, glyph_device::playstation)[0] == glyph_icon::select);
	REQUIRE(control_glyphs(control_action::help, glyph_device::nintendo_switch).size() == 1);
	CHECK(control_glyphs(control_action::help, glyph_device::nintendo_switch)[0] == glyph_icon::select);
	REQUIRE(control_glyphs(control_action::help, glyph_device::steam_deck).size() == 1);
	CHECK(control_glyphs(control_action::help, glyph_device::steam_deck)[0] == glyph_icon::select);
	for(auto dev : {glyph_device::xbox, glyph_device::playstation, glyph_device::nintendo_switch, glyph_device::steam_deck})
	{
		auto cam_end = control_glyphs(control_action::camera_end, dev);
		REQUIRE(cam_end.size() == 1);
		CHECK(cam_end[0] == glyph_icon::stick_r_press);
	}
	REQUIRE(control_glyphs(control_action::help, glyph_device::keyboard).size() == 1);
	CHECK(control_glyphs(control_action::help, glyph_device::keyboard)[0] == glyph_icon::key_f1);
	auto kb_end = control_glyphs(control_action::camera_end, glyph_device::keyboard);
	REQUIRE(kb_end.size() == 2);
	CHECK(kb_end[0] == glyph_icon::key_end);
	CHECK(kb_end[1] == glyph_icon::key_e);

	// Keyboard letter keycaps follow per-language layouts (EN QWERTY, FR AZERTY, DE QWERTZ).
	CHECK(control_glyphs(control_action::jump, glyph_device::keyboard, 0)[0] == glyph_icon::key_a);
	CHECK(control_glyphs(control_action::jump, glyph_device::keyboard, 1)[0] == glyph_icon::key_q);
	CHECK(control_glyphs(control_action::dive, glyph_device::keyboard, 0)[0] == glyph_icon::key_z);
	CHECK(control_glyphs(control_action::dive, glyph_device::keyboard, 1)[0] == glyph_icon::key_w);
	CHECK(control_glyphs(control_action::dive, glyph_device::keyboard, 4)[0] == glyph_icon::key_y);
	CHECK(control_glyphs(control_action::camera_left, glyph_device::keyboard, 1)[0] == glyph_icon::key_a);
	CHECK(control_glyphs(control_action::camera_right, glyph_device::keyboard, 1)[0] == glyph_icon::key_z);

	// Positional Switch mapping: south=B, east=A, west=Y, north=X.
	CHECK(glyph_asset_for(glyph_device::nintendo_switch, glyph_icon::south)->path == "switch/switch_button_b.png");
	CHECK(glyph_asset_for(glyph_device::nintendo_switch, glyph_icon::east)->path == "switch/switch_button_a.png");
	CHECK(glyph_asset_for(glyph_device::nintendo_switch, glyph_icon::west)->path == "switch/switch_button_y.png");
	CHECK(glyph_asset_for(glyph_device::nintendo_switch, glyph_icon::north)->path == "switch/switch_button_x.png");
	CHECK(glyph_asset_for(glyph_device::xbox, glyph_icon::south)->path == "xbox/xbox_button_a.png");
	CHECK(glyph_asset_for(glyph_device::xbox, glyph_icon::select)->path == "xbox/xbox_button_view.png");
	CHECK(glyph_asset_for(glyph_device::playstation, glyph_icon::south)->path == "playstation/playstation_button_cross.png");
	CHECK(glyph_asset_for(glyph_device::playstation, glyph_icon::select)->path == "playstation/playstation5_button_create.png");
	CHECK(glyph_asset_for(glyph_device::nintendo_switch, glyph_icon::select)->path == "switch/switch_button_minus.png");
	CHECK(glyph_asset_for(glyph_device::steam_deck, glyph_icon::south)->path == "steamdeck/steamdeck_button_a.png");
	CHECK(glyph_asset_for(glyph_device::steam_deck, glyph_icon::select)->path == "steamdeck/steamdeck_button_view.png");
	CHECK_FALSE(glyph_asset_for(glyph_device::keyboard, glyph_icon::south));
	CHECK_FALSE(glyph_asset_for(glyph_device::keyboard, glyph_icon::select));
	CHECK_FALSE(glyph_asset_for(glyph_device::xbox, glyph_icon::key_a));
	CHECK(glyph_asset_for(glyph_device::keyboard, glyph_icon::key_0)->path == "keyboard/keyboard_num0.png");
	CHECK(glyph_asset_for(glyph_device::keyboard, glyph_icon::key_e)->path == "keyboard/keyboard_e.png");
	CHECK(glyph_asset_for(glyph_device::xbox, glyph_icon::stick_r_press)->path == "xbox/xbox_stick_r_press.png");
	CHECK(glyph_asset_for(glyph_device::playstation, glyph_icon::stick_r_press)->path == "playstation/playstation_stick_r_press.png");
	CHECK(glyph_asset_for(glyph_device::nintendo_switch, glyph_icon::stick_r_press)->path == "switch/switch_stick_r_press.png");
	CHECK(glyph_asset_for(glyph_device::steam_deck, glyph_icon::stick_r_press)->path == "steamdeck/steamdeck_stick_r_press.png");
	CHECK(glyph_asset_for(glyph_device::keyboard, glyph_icon::key_enter)->path == "keyboard/keyboard_enter.png");
	CHECK(glyph_asset_for(glyph_device::keyboard, glyph_icon::key_space)->path == "keyboard/keyboard_space.png");
	CHECK(glyph_asset_for(glyph_device::keyboard, glyph_icon::key_arrows)->path == "keyboard/keyboard_arrows.png");

	for(auto dev : {glyph_device::xbox, glyph_device::playstation, glyph_device::nintendo_switch, glyph_device::steam_deck})
		for(int i = 0; i < int(glyph_icon::key_a); ++i)
		{
			auto asset = glyph_asset_for(dev, glyph_icon(i));
			REQUIRE(asset);
			CHECK_FALSE(asset->path.empty());
			CHECK(asset->aspect > 0.3f);
			CHECK(asset->aspect < 1.5f);
		}
	for(int i = int(glyph_icon::key_a); i < int(glyph_icon::count); ++i)
	{
		auto asset = glyph_asset_for(glyph_device::keyboard, glyph_icon(i));
		REQUIRE(asset);
		CHECK_FALSE(asset->path.empty());
		CHECK(asset->aspect >= 1.0f);
		CHECK(asset->aspect <= 1.7f);
	}

	CHECK(parse_glyph_device("keyboard") == glyph_device::keyboard);
	CHECK(parse_glyph_device("Xbox") == glyph_device::xbox);
	CHECK(parse_glyph_device("playstation") == glyph_device::playstation);
	CHECK(parse_glyph_device("switch") == glyph_device::nintendo_switch);
	CHECK(parse_glyph_device("steamdeck") == glyph_device::steam_deck);
	CHECK_FALSE(parse_glyph_device("atari"));
}

TEST_CASE("device glyphs: text rewriting covers keyboard keycaps, pads, cleanup and typing reveal")
{
	const std::string sample = "/o400:press /o200:A/o400: to jump. press /o200:Space/o400: to shoot. Keep /o200:F1/o400: pressed.";
	auto kb = rewrite_control_text(sample, 100, glyph_device::keyboard, 0, 514);
	CHECK(kb.prepared == "/o400:press /o200:" + tok(glyph_icon::key_a) + "/o400: to jump. press /o200:"
		+ tok(glyph_icon::key_space) + "/o400: to shoot. Keep /o200:" + tok(glyph_icon::key_f1) + "/o400: pressed.");
	// Original visible chars: 55; "Space"(5)->1, "F1"(2)->1 => 50.
	CHECK(kb.revealed == 50);

	auto pad = rewrite_control_text(sample, 100, glyph_device::xbox, 0, 514);
	// On pad, A->south(/g0:), shoot Space->east(/g1:), F1->select(/g9:).
	CHECK(pad.prepared == "/o400:press /o200:/g0:/o400: to jump. press /o200:/g1:/o400: to shoot. Keep /o200:/g9:/o400: pressed.");
	// "Space"(5)->1, "F1"(2)->1 => 50.
	CHECK(pad.revealed == 50);

	// Mid-typing reveal: after "press A to jump. press S" (24 chars), the shoot glyph is revealed.
	auto mid = rewrite_control_text(sample, 24, glyph_device::xbox, 0, 514);
	CHECK(mid.revealed == 24);

	// Non-shooting Space (confirm/continue) maps to South (/g0:) on pad and [Space] on keyboard.
	const std::string cont_space = "/o400:Press /o200:Space/o400: to continue.";
	CHECK(rewrite_control_text(cont_space, 100, glyph_device::xbox, 0).prepared
		== "/o400:Press /o200:/g0:/o400: to continue.");
	CHECK(rewrite_control_text(cont_space, 100, glyph_device::keyboard, 0).prepared
		== "/o400:Press /o200:" + tok(glyph_icon::key_space) + "/o400: to continue.");

	// Trailing punctuation inside /o200: (non-English ID 489) and spaces (ID 404) are preserved.
	auto esc = rewrite_control_text("/o400:press /o200:ESC.:", 50, glyph_device::playstation, 1);
	CHECK(esc.prepared == "/o400:press /o200:/g8:.:");
	auto esc_kb = rewrite_control_text("/o400:press /o200:ESC.:", 50, glyph_device::keyboard, 1);
	CHECK(esc_kb.prepared == "/o400:press /o200:" + tok(glyph_icon::key_escape) + ".:");
	auto enter_sp = rewrite_control_text("/C:press /O200:Enter /O0:to save.", 50, glyph_device::xbox, 0);
	CHECK(enter_sp.prepared == "/C:press /O200:/g0: /O0:to save.");

	// Redundant button words around replaced glyphs are cleaned up across EN, FR, ES and DE.
	const std::string en387 = "/C:/O400:Saved/L:Press the /O200:Enter /O400:button /L:to continue";
	CHECK(rewrite_control_text(en387, 100, glyph_device::keyboard, 0, 387).prepared
		== "/C:/O400:Saved/L:Press /O200:" + tok(glyph_icon::key_enter) + "/O400:/L:to continue");
	CHECK(rewrite_control_text(en387, 100, glyph_device::xbox, 0, 387).prepared
		== "/C:/O400:Saved/L:Press /O200:/g0:/O400:/L:to continue");
	const std::string fr387 = "/C:Sauvee/L:Pressez le bouton /O400:Enter/O0:/L:pour continuer.";
	CHECK(rewrite_control_text(fr387, 100, glyph_device::keyboard, 1, 387).prepared
		== "/C:Sauvee/L:Pressez /O400:" + tok(glyph_icon::key_enter) + "/O0:/L:pour continuer.");
	const std::string es387 = "/C:/O400:Grabada/L:Pulsa /O200:Intro /O400:bot\xf3n /L:para continuar";
	CHECK(rewrite_control_text(es387, 100, glyph_device::xbox, 2, 387).prepared
		== "/C:/O400:Grabada/L:Pulsa /O200:/g0:/O400:/L:para continuar");
	const std::string es213 = "/o400:Activa y deja/l:pulsado el bot\xf3n /o200:Q/o400:.";
	CHECK(rewrite_control_text(es213, 100, glyph_device::keyboard, 2, 213).prepared
		== "/o400:Activa y deja/l:pulsado /o200:" + tok(glyph_icon::key_a) + "/o400:.");
	const std::string de665 = "/c:/o200:Weiter mit /o200:Enter/o200: Knopf.";
	CHECK(rewrite_control_text(de665, 100, glyph_device::keyboard, 4, 665).prepared
		== "/c:/o200:Weiter mit /o200:" + tok(glyph_icon::key_enter) + "/o200:.");
	// DE 433 keeps "-Knopf" intact so both pad ("den [Select]-Knopf") and keyboard ("den [F1]-Knopf") read naturally.
	const std::string de433 = "/O400:indem Du den /o200:F1/O400:-Knopf dr\xfc" "ckst.";
	CHECK(rewrite_control_text(de433, 100, glyph_device::xbox, 4, 433).prepared
		== "/O400:indem Du den /o200:/g9:/O400:-Knopf dr\xfc" "ckst.");
	CHECK(rewrite_control_text(de433, 100, glyph_device::keyboard, 4, 433).prepared
		== "/O400:indem Du den /o200:" + tok(glyph_icon::key_f1) + "/O400:-Knopf dr\xfc" "ckst.");

	// /o400: does NOT carry across /L: to accidentally match ordinary words (EN ID 329, ES ID 526).
	const std::string id329 = "/o400:From here, we can let you/l:enter /o200:other worlds/o400:.";
	CHECK(rewrite_control_text(id329, 100, glyph_device::xbox, 0, 329).prepared == id329);
	CHECK(rewrite_control_text(id329, 100, glyph_device::keyboard, 0, 329).prepared == id329);
	const std::string id526 = "/o400:Repite esta maniobra/L:hasta que llegues/L:arriba.:";
	CHECK(rewrite_control_text(id526, 100, glyph_device::xbox, 2, 526).prepared == id526);
	CHECK(rewrite_control_text(id526, 100, glyph_device::keyboard, 2, 526).prepared == id526);

	// Our own ui_text hints follow the active device across all 5 languages (Enter keycap on keyboard, South on pad).
	for(unsigned lang = 0; lang < 5; ++lang)
	{
		auto cont_pad = rewrite_control_text(ui_text(ui_key::continue_hint, lang, glyph_device::xbox), 200, glyph_device::xbox, lang);
		CHECK(cont_pad.prepared.find("/g0:") != std::string::npos);
		auto cont_kb = rewrite_control_text(ui_text(ui_key::continue_hint, lang, glyph_device::keyboard), 200, glyph_device::keyboard, lang);
		CHECK(cont_kb.prepared.find(tok(glyph_icon::key_enter)) != std::string::npos);
		auto name_kb = rewrite_control_text(ui_text(ui_key::name_hint, lang, glyph_device::keyboard), 200, glyph_device::keyboard, lang);
		CHECK(name_kb.prepared.find(tok(glyph_icon::key_enter)) != std::string::npos);
		// Unhighlighted grid label "Space" stays plain text.
		auto space_lbl = ui_text(ui_key::name_space, lang, glyph_device::keyboard);
		CHECK(rewrite_control_text(space_lbl, 200, glyph_device::keyboard, lang).prepared == space_lbl);
		auto pad_hint = ui_text(ui_key::name_pad_hint, lang, glyph_device::playstation);
		CHECK(pad_hint.find("/g0:=") != std::string::npos);
		CHECK(pad_hint.find("/g1:=") != std::string::npos);
		CHECK(pad_hint.find("/g8:=") != std::string::npos);
	}
}

TEST_CASE("device glyphs: layout advances by glyph width on both dialog and slot paths")
{
	// Generated dialog path (gamepad: stick + dpad)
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

	// Generated dialog path (keyboard: wide keycaps advance proportionally wider than square keys)
	dialog_text kb_dlg;
	kb_dlg.prepared = "/o400:Use /o800:p/o400:!";
	kb_dlg.revealed = 100;
	kb_dlg.widths.fill(0.4f);
	kb_dlg.default_scale = 1.0f;
	kb_dlg.screen = true;
	apply_device_glyphs(kb_dlg, glyph_device::keyboard, 0);
	auto kb_layout = layout_dialog(kb_dlg);
	REQUIRE(kb_layout.glyphs.size() == 6);
	REQUIRE(kb_layout.glyphs[4].icon);
	CHECK(*kb_layout.glyphs[4].icon == glyph_icon::key_arrows);
	CHECK(kb_layout.glyphs[4].advance == doctest::Approx(dialog_glyph_advance(glyph_device::keyboard, glyph_icon::key_arrows)));
	CHECK(dialog_glyph_advance(glyph_device::keyboard, glyph_icon::key_space)
		> dialog_glyph_advance(glyph_device::keyboard, glyph_icon::key_ctrl));
	CHECK(dialog_glyph_advance(glyph_device::keyboard, glyph_icon::key_ctrl)
		> dialog_glyph_advance(glyph_device::keyboard, glyph_icon::key_a));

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

	// Hit rectangle stays valid and centred for both keyboard ([Enter] keycap) and pad ([A] button),
	// and preserves plain text width when use_glyphs=false (Button prompts Off).
	screen_text st;
	st.set(0, 500, 660, "/C:Press /O200:Enter/O-1:", 255, 16);
	auto r_kb = screen_slot_rectangle(st.at(0), 960, 720, glyph_device::keyboard, 0);
	auto r_pad = screen_slot_rectangle(st.at(0), 960, 720, glyph_device::xbox, 0);
	auto r_off = screen_slot_rectangle(st.at(0), 960, 720, glyph_device::xbox, 0, false);
	CHECK(r_kb.width > 0);
	CHECK(r_pad.width > 0);
	CHECK(r_off.width > r_pad.width);
	CHECK(r_kb.x + r_kb.width * 0.5f == doctest::Approx(480.0f));
	CHECK(r_pad.x + r_pad.width * 0.5f == doctest::Approx(480.0f));
	CHECK(r_off.x + r_off.width * 0.5f == doctest::Approx(480.0f));
}

TEST_CASE("device glyphs: hit area includes the wrapped second line")
{
	screen_text slots;
	slots.set(0, 800, 200, "ABC /g0:DE", 255, 16);
	const auto& slot = slots.at(0);
	const auto metrics = screen_slot_metrics(slot.display_size());
	auto bounds = screen_slot_rectangle(slot, 1000, 1000);
	CHECK(bounds.x == doctest::Approx(800));
	CHECK(bounds.width <= 180);
	CHECK(bounds.height == doctest::Approx(metrics.line_height + metrics.height));
}

TEST_CASE("dialog reflow joins single breaks and retains an empty paragraph line")
{
	dialog_text text;
	text.prepared = "A/L:B CC DD/L:/L:/g0:";
	text.revealed = int(text.prepared.size());
	text.widths.fill(1);
	text.default_scale = text.line_height = 1;
	text.max_width = 5;
	text.max_lines = 4; // Keeping A separate would need five lines.
	auto layout = layout_dialog(text);
	REQUIRE(layout.glyphs.size() >= 3);
	CHECK(layout.glyphs[2].byte == 'B');
	CHECK(layout.glyphs[2].y == 0);
	CHECK(layout.glyphs.back().y == 3);
}

TEST_CASE("device glyphs: synthetic fallback, layout re-wraps or shrinks overflowing lines to stay inside the box")
{
	if(const char* dir = std::getenv("OPENRAYMAN_GAME_DIR"); dir && *dir) return;
	// Pass A1: box has spare vertical room -> wraps at word boundary without shrinking.
	{
		dialog_text dlg;
		dlg.prepared = "/o400:press /o200:Ctrl/o400: to strafe and lock on";
		dlg.revealed = 200;
		dlg.widths.fill(0.4f);
		dlg.line_height = 0.45f;
		dlg.default_scale = 1.0f;
		dlg.screen = true;
		dlg.max_width = 7.5f;
		dlg.max_lines = 3;
		apply_device_glyphs(dlg, glyph_device::xbox, 0);
		auto layout = layout_dialog(dlg);
		CHECK(layout.width <= dlg.max_width + 1e-3f);
		float max_y = 0;
		for(const auto& g : layout.glyphs)
		{
			CHECK(g.x + g.advance <= dlg.max_width + 1e-3f);
			CHECK(g.scale == doctest::Approx(1.0f));
			max_y = std::max(max_y, g.y);
		}
		CHECK(max_y > 0.1f); // wrapped onto a second line
	}

	// Pass B: box line limit is full (2 lines max, line 0 already full) -> shrinks line 1 in place.
	{
		dialog_text dlg;
		dlg.prepared = "/o400:you can point the camera/L:with /o200:Ctrl/o400:, /o200:Q/o400:, /o200:0/o400:, /o200:End/o400: and /o200:W/o400:.";
		dlg.revealed = 200;
		dlg.widths.fill(0.4f);
		dlg.line_height = 0.45f;
		dlg.default_scale = 1.0f;
		dlg.screen = true;
		dlg.x = 140; dlg.y = 843; dlg.z = 16;
		particles::screen_rectangle box{};
		box.first = {14.0f, 80.6f, 0.0f};
		box.second = {94.0f, 92.4f, 0.0f};
		box.alpha = 200;
		apply_device_glyphs(dlg, glyph_device::xbox, 0);
		fit_dialog_to_boxes(dlg, std::span<const particles::screen_rectangle>(&box, 1));
		CHECK(dlg.max_lines == 2);
		CHECK(dlg.max_width > 9.5f);
		CHECK(dlg.max_width < 10.2f);
		auto layout = layout_dialog(dlg);
		CHECK(layout.width <= dlg.max_width + 1e-3f);
		bool shrunk_line1 = false;
		for(const auto& g : layout.glyphs)
		{
			CHECK(g.x + g.advance <= dlg.max_width + 1e-3f);
			CHECK(g.y <= 0.45f + 1e-3f); // stayed 2 lines inside the 2-line box
			if(g.y > 0.1f && g.scale < 0.99f)
			{
				CHECK(g.scale >= 0.70f);
				shrunk_line1 = true;
			}
		}
		CHECK(shrunk_line1);
	}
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
		auto check_has = [&](int id, glyph_device dev, std::string_view token) {
			auto raw = resolve(id);
			REQUIRE(raw);
			auto rw = rewrite_control_text(*raw, int(raw->size()), dev, lang, id);
			CHECK(rw.prepared.find(token) != std::string::npos);
		};
		// Move (/o800:p -> stick_l+dpad on pad, arrows keycap on kb) and Jump in Hall of Doors (ID 470).
		check_has(470, glyph_device::xbox, "/g10:/g15:");
		check_has(470, glyph_device::xbox, "/g0:");
		check_has(470, glyph_device::keyboard, tok(glyph_icon::key_arrows));
		check_has(470, glyph_device::keyboard, tok(lang == 1 ? glyph_icon::key_q : glyph_icon::key_a));
		// Helicopter jump (ID 213, including ES/IT Q typo -> A/South).
		check_has(213, glyph_device::xbox, "/g0:");
		check_has(213, glyph_device::keyboard, tok(lang == 1 ? glyph_icon::key_q : glyph_icon::key_a));
		// Shoot (ID 258 -> east on pad, space keycap on keyboard).
		check_has(258, glyph_device::xbox, "/g1:");
		check_has(258, glyph_device::keyboard, tok(glyph_icon::key_space));
		// Strafe/lock (ID 471 -> west, lt, rt on pad; ctrl keycap on keyboard).
		check_has(471, glyph_device::xbox, "/g2:/g6:/g7:");
		check_has(471, glyph_device::keyboard, tok(glyph_icon::key_ctrl));
		// Camera tutorial (ID 528 -> End is [End][E] on keyboard, Right Stick click on pads; 0 is Num0).
		check_has(528, glyph_device::xbox, "/g2:/g6:/g7:");
		check_has(528, glyph_device::xbox, "/g4:");
		check_has(528, glyph_device::xbox, "/g4:/g20:/g5:");
		check_has(528, glyph_device::xbox, tok(glyph_icon::stick_r_press));
		check_has(528, glyph_device::xbox, "/g5:");
		check_has(528, glyph_device::keyboard, tok(glyph_icon::key_ctrl));
		check_has(528, glyph_device::keyboard, tok(glyph_icon::key_0));
		check_has(528, glyph_device::keyboard, tok(glyph_icon::key_end) + tok(glyph_icon::key_e));
		// Learn_10 tutorial (ID 512, 514 -> F1 is Select /g9: on pads and F1 keycap on keyboard).
		check_has(512, glyph_device::xbox, "/g9:");
		check_has(512, glyph_device::playstation, "/g9:");
		check_has(512, glyph_device::nintendo_switch, "/g9:");
		check_has(512, glyph_device::steam_deck, "/g9:");
		check_has(512, glyph_device::keyboard, tok(glyph_icon::key_f1));
		check_has(514, glyph_device::xbox, "/g0:");
		check_has(514, glyph_device::xbox, "/g1:");
		check_has(514, glyph_device::xbox, "/g9:");
		check_has(514, glyph_device::playstation, "/g9:");
		check_has(514, glyph_device::nintendo_switch, "/g9:");
		check_has(514, glyph_device::steam_deck, "/g9:");
		{
			auto raw514 = resolve(514);
			REQUIRE(raw514);
			auto pad514 = rewrite_control_text(*raw514, int(raw514->size()), glyph_device::xbox, lang, 514);
			CHECK(pad514.prepared.find("F1") == std::string::npos);
		}
		check_has(514, glyph_device::keyboard, tok(glyph_icon::key_space));
		check_has(514, glyph_device::keyboard, tok(glyph_icon::key_f1));
		// Yellow Lum hint (ID 522 -> EN names J /g3:, FR/ES/IT/DE name F1 /g9: on pad).
		check_has(522, glyph_device::xbox, lang == 0 ? "/g3:" : "/g9:");
		check_has(522, glyph_device::keyboard, tok(lang == 0 ? glyph_icon::key_j : glyph_icon::key_f1));
		// Swim/dive/resurface (ID 530 -> dive is Z/W/Y keycap on keyboard, strafe on pad).
		check_has(530, glyph_device::xbox, "/g10:/g15:");
		check_has(530, glyph_device::xbox, "/g2:/g6:/g7:");
		check_has(530, glyph_device::xbox, "/g0:");
		check_has(530, glyph_device::keyboard, tok(lang == 1 ? glyph_icon::key_w : (lang == 4 ? glyph_icon::key_y : glyph_icon::key_z)));
		// J action (ID 521 -> north on pad, J keycap on keyboard).
		check_has(521, glyph_device::xbox, "/g3:");
		check_has(521, glyph_device::keyboard, tok(glyph_icon::key_j));
		// Confirm + pause (ID 489 -> south+start on pad, enter+esc keycaps on keyboard).
		check_has(489, glyph_device::xbox, "/g0:");
		check_has(489, glyph_device::xbox, "/g8:");
		check_has(489, glyph_device::keyboard, tok(glyph_icon::key_enter));
		check_has(489, glyph_device::keyboard, tok(glyph_icon::key_escape));
		// Raycap score screen (ID 665 -> south on pad, enter keycap on keyboard; DE drops " Knopf").
		check_has(665, glyph_device::xbox, "/g0:");
		check_has(665, glyph_device::keyboard, tok(glyph_icon::key_enter));
		// Save error (ID 390 -> works in all 5 languages when glyphs on; shipped DE raw text stays unmodified when off).
		check_has(390, glyph_device::xbox, "/g0:");
		check_has(390, glyph_device::keyboard, tok(glyph_icon::key_enter));
		if(lang == 4)
		{
			auto raw390 = resolve(390);
			REQUIRE(raw390);
			CHECK(raw390->find("/O400Enter") != std::string::npos);
			screen_text slots;
			slots.set(0, 500, 350, *raw390, 255, 15);
			auto off = screen_slot_dialog(slots.at(0));
			const auto original = layout_dialog(off);
			prepare_dialog_prompts(off, {}, glyph_device::xbox, lang, false);
			CHECK(off.prepared == *raw390);
			CHECK(off.max_width == 0);
			const auto rendered = layout_dialog(off);
			REQUIRE_FALSE(original.glyphs.empty());
			REQUIRE(rendered.glyphs.size() == original.glyphs.size());
			for(std::size_t i = 0; i < original.glyphs.size(); ++i)
			{
				CHECK_FALSE(rendered.glyphs[i].icon);
				CHECK(rendered.glyphs[i].byte == original.glyphs[i].byte);
				CHECK(rendered.glyphs[i].index == original.glyphs[i].index);
			}
		}
		// Universal Knowledge (ID 433 -> F1 keycap on keyboard, Select glyph on pad).
		check_has(433, glyph_device::keyboard, tok(glyph_icon::key_f1));
		check_has(433, glyph_device::xbox, "/g9:");
		{
			auto raw433 = resolve(433);
			REQUIRE(raw433);
			CHECK(rewrite_control_text(*raw433, int(raw433->size()), glyph_device::xbox, lang, 433).prepared.find("F1") == std::string::npos);
		}

		// Every string mentioning F1 across all five languages maps to Select (/g9:) on pads and F1 keycap on keyboard.
		for(int id = 0; id < 700; ++id)
		{
			auto raw = resolve(id);
			if(!raw) continue;
			if(raw->find("F1") != std::string::npos || raw->find("f1") != std::string::npos)
			{
				CAPTURE(lang);
				CAPTURE(id);
				CAPTURE(*raw);
				auto pad = rewrite_control_text(*raw, int(raw->size()), glyph_device::xbox, lang, id);
				auto kb = rewrite_control_text(*raw, int(raw->size()), glyph_device::keyboard, lang, id);
				CHECK(pad.prepared.find("/g9:") != std::string::npos);
				CHECK(pad.prepared.find("F1") == std::string::npos);
				CHECK(kb.prepared.find(tok(glyph_icon::key_f1)) != std::string::npos);
				CHECK(kb.prepared.find("F1") == std::string::npos);
			}
		}

		// Non-control story strings stay untouched on both keyboard and pad.
		for(int story_id : {1, 10, 329, 526})
		{
			auto raw = resolve(story_id);
			REQUIRE(raw);
			CHECK(rewrite_control_text(*raw, int(raw->size()), glyph_device::xbox, lang, story_id).prepared == *raw);
			CHECK(rewrite_control_text(*raw, int(raw->size()), glyph_device::keyboard, lang, story_id).prepared == *raw);
		}
	}
}

TEST_CASE("real data: device glyphs fit Learn_10 tutorial boxes and screen slots across languages and devices")
{
	const char* dir = std::getenv("OPENRAYMAN_GAME_DIR");
	if(!dir || !*dir) return;
	auto game = openrayman::game_data::locate(dir);
	REQUIRE(game);
	auto files = openrayman::load_level_files(*game, "Learn_10");
	live_memory live(files.memory);

	const auto header = openrayman::read_level_header(files);
	openrayman::scene tree(files.memory, header);
	const auto rayman = header.placements.at(0).super_object.address();
	const auto global = tree.node(6).at.address(), murfy = tree.node(42).at.address();
	struct tutorial_page { dialog_text text; std::vector<particles::screen_rectangle> boxes; };
	std::map<int, tutorial_page> pages;
	auto tutorial = [&](int lines) {
		live_memory memory(files.memory);
		interpreter vm(memory, rayman);
		register_handlers(vm);
		register_dialog_handlers(vm);
		auto resolve = make_dialog_resolver(memory, files);
		set_dialog_resolver(vm, [resolve](int id) -> std::optional<std::string> {
			if(id == 0x11e) return "Test/e9:";
			return resolve(id);
		});
		for(auto so : {global, murfy})
			memory.write<std::uint8_t>(memory.u32(vm.actor_of(so) + 4) + 0x29, 4);
		vm.think(global); // Procedure 352 and the Fix width table (ID 0x4e2b).
		vm.set_variable(murfy, 33, value::integer(0));
		vm.set_variable(murfy, 5, value::integer(lines));
		vm.think(murfy); // Behaviour 0 computes the text anchor and both box corners.
		auto mind = memory.u32(memory.u32(vm.actor_of(murfy) + 0xC));
		auto behaviours = memory.u32(memory.u32(memory.u32(mind)));
		vm.set_variable(murfy, 21, value::integer(255));
		vm.set_variable(murfy, 32, value::integer(0));
		vm.set_variable(murfy, 34, value::integer(1));
		vm.change_behaviour(memory.u32(mind + 4), behaviours + 3 * 12, false);
		vm.think(murfy); // Behaviour 3 draws particle 110 and generates the page.
		auto dialogs = visible_dialogs(vm);
		auto page = std::ranges::find(dialogs, murfy, &dialog_text::creator);
		REQUIRE(page != dialogs.end());
		REQUIRE(page->screen);
		REQUIRE(page->widths[0] != page->widths['A' - ' ']);
		REQUIRE_FALSE(vm.particles().screen_rectangles().empty());
		return tutorial_page{*page, vm.particles().screen_rectangles()};
	};

	constexpr int dialog_ids[] = {
		178, 213, 214, 258, 259, 433, 466, 467, 470, 471, 474, 475, 478, 482,
		488, 489, 492, 499, 512, 514, 521, 522, 523, 525, 527, 528, 530, 554,
		555, 561, 565, 566, 571, 575, 594,
	};
	constexpr int slot_ids[] = {
		375, 376, 387, 388, 389, 390, 391, 392, 404, 405, 406, 407, 408, 409, 410, 665,
	};
	constexpr glyph_device devices[] = {
		glyph_device::keyboard, glyph_device::xbox, glyph_device::playstation,
		glyph_device::nintendo_switch, glyph_device::steam_deck,
	};

	auto count_lines = [](std::string_view s) {
		int n = 1;
		for(std::size_t i = 0; i + 2 < s.size(); ++i)
			if(s[i] == '/' && (s[i + 1] == 'l' || s[i + 1] == 'L') && s[i + 2] == ':') ++n;
		return n;
	};

	for(unsigned lang = 0; lang < 5; ++lang)
	{
		auto resolve = make_dialog_resolver(live, files, lang);
		for(glyph_device dev : devices)
		{
			for(int id : dialog_ids)
			{
				auto raw = resolve(id);
				REQUIRE(raw);
				const int nlines = count_lines(*raw);
				if(!pages.contains(nlines)) pages.emplace(nlines, tutorial(nlines));
				const auto& page = pages.at(nlines);
				auto dlg = page.text;
				dlg.prepared = *raw;
				dlg.revealed = int(raw->size());
				dlg.text_id = id;
				prepare_dialog_prompts(dlg, page.boxes, dev, lang, true);
				REQUIRE(dlg.max_lines == nlines);
				auto layout = layout_dialog(dlg);

				CAPTURE(lang);
				CAPTURE(int(dev));
				CAPTURE(id);
				CHECK(layout.width <= dlg.max_width + 1e-3f);
				for(const auto& g : layout.glyphs)
				{
					if(!g.icon && g.byte == ' ') continue;
					CHECK(g.x + g.advance <= dlg.max_width + 1e-3f);
				}
			}
			for(int id : slot_ids)
			{
				auto raw = resolve(id);
				REQUIRE(raw);
				screen_text slots;
				slots.set(0, 500, id == 665 ? 920 : 350, *raw, 255, id == 665 ? 10 : 15);
				auto dlg = screen_slot_dialog(slots.at(0));
				dlg.text_id = id;
				prepare_dialog_prompts(dlg, {}, dev, lang, true);
				auto layout = layout_dialog(dlg);

				CAPTURE(lang);
				CAPTURE(int(dev));
				CAPTURE(id);
				CHECK(layout.width <= dlg.max_width + 1e-3f);
				for(const auto& g : layout.glyphs)
				{
					if(!g.icon && g.byte == ' ') continue;
					CHECK(g.x + g.advance <= dlg.max_width + 1e-3f);
				}
			}
		}
	}
}

TEST_CASE("device glyphs: End camera reset accepts both E key and Right Stick click")
{
	const char* dir = std::getenv("OPENRAYMAN_GAME_DIR");
	if(!dir || !*dir) return;
	auto game = openrayman::game_data::locate(dir);
	REQUIRE(game);
	auto files = openrayman::load_level_files(*game, "Learn_10");
	live_memory live(files.memory);
	input keys(live, openrayman::read_input_actions(files));
	keys.set_extra_key(19, 0x12, true);
	keys.set_extra_key(120, 0x12, true);
	keys.set_extra_button(19, 0, input::camera_reset_button, true);
	keys.set_extra_button(120, 0, input::camera_reset_button, true);

	auto counter = [&](std::size_t idx) { return live.read<std::int32_t>(keys.action(idx) + openrayman::input_action::counter); };

	// E key (0x12) triggers both action 19 and action 120.
	keys.set_key(0x12, true);
	keys.step();
	CHECK(counter(19) == 1);
	CHECK(counter(120) == 1);
	keys.set_key(0x12, false);
	keys.step();
	CHECK(counter(19) == -1);
	CHECK(counter(120) == -1);

	// Right stick click (camera_reset_button) triggers both action 19 and action 120.
	keys.set_pad_button(0, input::camera_reset_button, true);
	keys.step();
	CHECK(counter(19) == 1);
	CHECK(counter(120) == 1);
	keys.set_pad_button(0, input::camera_reset_button, false);
	keys.step();
	CHECK(counter(19) == -1);
	CHECK(counter(120) == -1);

	// Original End key (0xCF) still works independently.
	keys.set_key(0xCF, true);
	keys.step();
	CHECK(counter(19) == 1);
	CHECK(counter(120) == 1);
	keys.set_key(0xCF, false);
	keys.step();
	CHECK(counter(19) == -1);
	CHECK(counter(120) == -1);
}
