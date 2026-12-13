// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace openrayman::game
{
	struct dialog_text;

	enum class glyph_device : std::uint8_t
	{
		keyboard = 0,
		xbox,
		playstation,
		nintendo_switch,
		steam_deck,
	};

	enum class control_action : std::uint8_t
	{
		jump = 0,
		shoot,
		strafe,        // action 12: Ctrl / STRG (strafe, lock on, centre camera, stabilize)
		dive,          // action 12: Z (EN/ES/IT), W (FR), Y (DE) (dive underwater, descend)
		camera_left,   // Q (A in French)
		camera_right,  // W (Z in French)
		camera_look,   // Num0 (LB + RB together)
		camera_end,    // End / Ende / fine (End + E on keyboard; Right Stick click on pad)
		j_action,      // J
		help,          // F1 (keyboard keycap; Select / View / Create / Minus on pad)
		move,          // /o800:p (arrows)
		move_up,
		move_down,
		move_left,
		move_right,
		confirm,       // Enter (South on pad, Enter keycap on keyboard)
		confirm_space, // Non-shooting Space (South on pad, Space keycap on keyboard)
		cancel,        // Back (East in menus)
		pause,         // Esc (Start on pad, Esc keycap on keyboard)
		count,
	};

	enum class glyph_icon : std::uint8_t
	{
		// Gamepad icons (0..21)
		south = 0,
		east,
		west,
		north,
		lb,
		rb,
		lt,
		rt,
		start,
		select,
		stick_l,
		stick_l_up,
		stick_l_down,
		stick_l_left,
		stick_l_right,
		dpad,
		dpad_up,
		dpad_down,
		dpad_left,
		dpad_right,
		plus,
		stick_r_press,
		// Keyboard keycap icons (22..40)
		key_a,
		key_q,
		key_w,
		key_z,
		key_y,
		key_j,
		key_0,
		key_space,
		key_ctrl,
		key_enter,
		key_escape,
		key_end,
		key_e,
		key_f1,
		key_arrows,
		key_arrow_up,
		key_arrow_down,
		key_arrow_left,
		key_arrow_right,
		count,
	};

	constexpr bool is_keyboard_icon(glyph_icon icon)
	{
		return icon >= glyph_icon::key_a && icon < glyph_icon::count;
	}

	struct glyph_asset
	{
		std::string_view path; // relative to data/glyphs/
		float aspect = 1.0f;   // visual width / standard glyph height
	};

	// Pad glyph sequence for a control action (one table of bindings).
	std::span<const glyph_icon> control_glyphs(control_action action);

	// Device-aware glyph sequence for a control action (language uses VM order: 0=EN, 1=FR, 2=ES, 3=IT, 4=DE).
	// Returns an empty span when the device has no glyph equivalent (e.g. End on gamepads).
	std::span<const glyph_icon> control_glyphs(control_action action, glyph_device device, unsigned language = 0);

	// Asset path and aspect ratio for an icon on a device (pad families for pad icons, keyboard for key_* icons).
	std::optional<glyph_asset> glyph_asset_for(glyph_device device, glyph_icon icon);

	// Map a highlighted key word (in game single-byte Latin-1 encoding) to a control action.
	// language uses the VM order: 0=EN, 1=FR, 2=ES, 3=IT, 4=DE.
	// bank is the immediately preceding /o<bank>: code (200, 400, or 800).
	// context (optional full prepared string) helps disambiguate Space when text_id < 0.
	std::optional<control_action> control_for_word(std::string_view word, unsigned language, int bank = 200,
		int text_id = -1, std::string_view context = {});

	// Parse OPENRAYMAN_GLYPHS values (keyboard, xbox, playstation, switch, steamdeck).
	std::optional<glyph_device> parse_glyph_device(std::string_view name);

	struct rewritten_control_text
	{
		std::string prepared;
		int revealed = 0;
	};

	// Replace highlighted control words and /o800:p symbols with inline /g<icon>: tokens for the active device
	// (gamepad icons on pads, keycap icons on keyboard; leaves unmapped pad keys like End as text).
	rewritten_control_text rewrite_control_text(std::string_view prepared, int revealed,
		glyph_device device, unsigned language, int text_id = -1);

	// Update a dialog_text copy in place for layout/rendering on the active device.
	void apply_device_glyphs(dialog_text& text, glyph_device device, unsigned language);

	// Shared layout metrics between layout_dialog and dialog_renderer.
	// Generated dialog letters are 0.4019 local units tall, bank-800 p is 0.5225.
	inline constexpr float dialog_glyph_local_height = 0.48f;
	inline constexpr float dialog_glyph_padding = 0.06f;
	// (2400 * tan(0.75) / tan(0.5625)) / 3200: screen-camera Y-to-X magnification ratio.
	inline constexpr float dialog_screen_y_to_x = 1.1083318f;
	inline constexpr float slot_glyph_pad_ratio = 0.10f;

	float dialog_glyph_quad_width(glyph_device device, glyph_icon icon);
	float dialog_glyph_advance(glyph_device device, glyph_icon icon);
	float slot_glyph_quad_width(glyph_device device, glyph_icon icon, float glyph_height);
	float slot_glyph_advance(glyph_device device, glyph_icon icon, float glyph_height);
}
