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
		strafe,       // action 12: Ctrl / Z (strafe, lock on, centre camera, dive, stabilize)
		camera_left,  // Q (A in French)
		camera_right, // W (Z in French)
		camera_look,  // Num0 (LB + RB together)
		j_action,     // J
		move,         // /o800:p (arrows)
		move_up,
		move_down,
		move_left,
		move_right,
		confirm,      // Enter (South in menus)
		cancel,       // Back (East in menus)
		pause,        // Esc (Start)
		count,
	};

	enum class glyph_icon : std::uint8_t
	{
		south = 0,
		east,
		west,
		north,
		lb,
		rb,
		lt,
		rt,
		start,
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
		count,
	};

	struct glyph_asset
	{
		std::string_view path; // relative to data/glyphs/
		float aspect = 1.0f;   // visual width / standard glyph height
	};

	// Pad glyph sequence for a control action (one table of bindings).
	std::span<const glyph_icon> control_glyphs(control_action action);

	// Asset path and aspect ratio for an icon on a gamepad family; empty for keyboard.
	std::optional<glyph_asset> glyph_asset_for(glyph_device device, glyph_icon icon);

	// Map a highlighted key word (in game single-byte Latin-1 encoding) to a control action.
	// language uses the VM order: 0=EN, 1=FR, 2=ES, 3=IT, 4=DE.
	// bank is the immediately preceding /o<bank>: code (200, 400, or 800).
	std::optional<control_action> control_for_word(std::string_view word, unsigned language, int bank = 200, int text_id = -1);

	// Parse OPENRAYMAN_GLYPHS values (keyboard, xbox, playstation, switch, steamdeck).
	std::optional<glyph_device> parse_glyph_device(std::string_view name);

	struct rewritten_control_text
	{
		std::string prepared;
		int revealed = 0;
	};

	// Replace highlighted control words and /o800:p symbols with inline /g<icon>: tokens for a gamepad.
	// Leaves text untouched when device is keyboard.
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
