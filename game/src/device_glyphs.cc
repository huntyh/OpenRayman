// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#include <openrayman/game/device_glyphs.h>
#include <openrayman/game/dialog.h>

#include <algorithm>
#include <array>
#include <cstdlib>

namespace openrayman::game
{
	namespace
	{
		// Single data table mapping each gameplay/menu control to its gamepad icon sequence.
		constexpr glyph_icon icons_jump[] = { glyph_icon::south };
		constexpr glyph_icon icons_shoot[] = { glyph_icon::east };
		constexpr glyph_icon icons_strafe[] = { glyph_icon::west, glyph_icon::lt, glyph_icon::rt };
		constexpr glyph_icon icons_camera_left[] = { glyph_icon::lb };
		constexpr glyph_icon icons_camera_right[] = { glyph_icon::rb };
		constexpr glyph_icon icons_camera_look[] = { glyph_icon::lb, glyph_icon::plus, glyph_icon::rb };
		constexpr glyph_icon icons_camera_end[] = { glyph_icon::stick_r_press };
		constexpr glyph_icon icons_j_action[] = { glyph_icon::north };
		constexpr glyph_icon icons_help[] = { glyph_icon::select };
		constexpr glyph_icon icons_move[] = { glyph_icon::stick_l, glyph_icon::dpad };
		constexpr glyph_icon icons_move_up[] = { glyph_icon::stick_l_up, glyph_icon::dpad_up };
		constexpr glyph_icon icons_move_down[] = { glyph_icon::stick_l_down, glyph_icon::dpad_down };
		constexpr glyph_icon icons_move_left[] = { glyph_icon::stick_l_left, glyph_icon::dpad_left };
		constexpr glyph_icon icons_move_right[] = { glyph_icon::stick_l_right, glyph_icon::dpad_right };
		constexpr glyph_icon icons_confirm[] = { glyph_icon::south };
		constexpr glyph_icon icons_cancel[] = { glyph_icon::east };
		constexpr glyph_icon icons_pause[] = { glyph_icon::start };

		constexpr std::array<std::span<const glyph_icon>, std::size_t(control_action::count)> action_glyph_table{{
			icons_jump,
			icons_shoot,
			icons_strafe,
			icons_strafe,       // dive (same pad inputs as strafe: action 12)
			icons_camera_left,
			icons_camera_right,
			icons_camera_look,
			icons_camera_end,   // camera_end (End): Right Stick click on pad (ours, user, 2026-12-13)
			icons_j_action,
			icons_help,         // help (F1): Select / View / Create / Minus on pad (ours, user, 2026-12-07)
			icons_move,
			icons_move_up,
			icons_move_down,
			icons_move_left,
			icons_move_right,
			icons_confirm,
			icons_confirm,      // confirm_space: Space for menus/dialogue/skip -> South (A)
			icons_cancel,
			icons_pause,
		}};

		// Keyboard keycap icon sequences per control action (language-specific letter keys handled in control_glyphs).
		constexpr glyph_icon kb_a[] = { glyph_icon::key_a };
		constexpr glyph_icon kb_q[] = { glyph_icon::key_q };
		constexpr glyph_icon kb_w[] = { glyph_icon::key_w };
		constexpr glyph_icon kb_z[] = { glyph_icon::key_z };
		constexpr glyph_icon kb_y[] = { glyph_icon::key_y };
		constexpr glyph_icon kb_j[] = { glyph_icon::key_j };
		constexpr glyph_icon kb_0[] = { glyph_icon::key_0 };
		constexpr glyph_icon kb_space[] = { glyph_icon::key_space };
		constexpr glyph_icon kb_ctrl[] = { glyph_icon::key_ctrl };
		constexpr glyph_icon kb_enter[] = { glyph_icon::key_enter };
		constexpr glyph_icon kb_escape[] = { glyph_icon::key_escape };
		constexpr glyph_icon kb_end[] = { glyph_icon::key_end, glyph_icon::key_e };
		constexpr glyph_icon kb_f1[] = { glyph_icon::key_f1 };
		constexpr glyph_icon kb_arrows[] = { glyph_icon::key_arrows };
		constexpr glyph_icon kb_arrow_up[] = { glyph_icon::key_arrow_up };
		constexpr glyph_icon kb_arrow_down[] = { glyph_icon::key_arrow_down };
		constexpr glyph_icon kb_arrow_left[] = { glyph_icon::key_arrow_left };
		constexpr glyph_icon kb_arrow_right[] = { glyph_icon::key_arrow_right };

		// Kenney Input Prompts 1.5A (Double/128px): relative path and aspect ratio.
		// Pad icons use a shared 104 px reference height; keyboard keycaps crop tightly so wide
		// keys (Space, Ctrl, Arrows) keep uniform keycap height with A/Esc/F1.
		constexpr std::size_t pad_icon_count = std::size_t(glyph_icon::key_a);
		constexpr std::size_t keyboard_icon_count = std::size_t(glyph_icon::count) - pad_icon_count;
		using family_assets = std::array<glyph_asset, pad_icon_count>;

		constexpr std::array<glyph_asset, keyboard_icon_count> keyboard_assets{{
			{"keyboard/keyboard_a.png", 1.0000f},
			{"keyboard/keyboard_q.png", 1.0000f},
			{"keyboard/keyboard_w.png", 1.0000f},
			{"keyboard/keyboard_z.png", 1.0000f},
			{"keyboard/keyboard_y.png", 1.0000f},
			{"keyboard/keyboard_j.png", 1.0000f},
			{"keyboard/keyboard_num0.png", 1.0000f},
			{"keyboard/keyboard_space.png", 1.6250f},
			{"keyboard/keyboard_ctrl.png", 1.3000f},
			{"keyboard/keyboard_enter.png", 1.0000f},
			{"keyboard/keyboard_escape.png", 1.0000f},
			{"keyboard/keyboard_end.png", 1.0000f},
			{"keyboard/keyboard_e.png", 1.0000f},
			{"keyboard/keyboard_f1.png", 1.0000f},
			{"keyboard/keyboard_arrows.png", 1.4706f},
			{"keyboard/keyboard_arrow_up.png", 1.0000f},
			{"keyboard/keyboard_arrow_down.png", 1.0000f},
			{"keyboard/keyboard_arrow_left.png", 1.0000f},
			{"keyboard/keyboard_arrow_right.png", 1.0000f},
		}};

		constexpr family_assets xbox_assets{{
			{"xbox/xbox_button_a.png", 1.0000f},
			{"xbox/xbox_button_b.png", 1.0000f},
			{"xbox/xbox_button_x.png", 1.0000f},
			{"xbox/xbox_button_y.png", 1.0000f},
			{"xbox/xbox_lb.png", 1.0000f},
			{"xbox/xbox_rb.png", 1.0000f},
			{"xbox/xbox_lt.png", 1.0000f},
			{"xbox/xbox_rt.png", 1.0000f},
			{"xbox/xbox_button_menu.png", 1.0000f},
			{"xbox/xbox_button_view.png", 1.0000f},
			{"xbox/xbox_stick_l.png", 1.0000f},
			{"xbox/xbox_stick_l_up.png", 1.0000f},
			{"xbox/xbox_stick_l_down.png", 1.0000f},
			{"xbox/xbox_stick_l_left.png", 1.0962f},
			{"xbox/xbox_stick_l_right.png", 1.0962f},
			{"xbox/xbox_dpad.png", 1.0000f},
			{"xbox/xbox_dpad_up_outline.png", 1.0000f},
			{"xbox/xbox_dpad_down_outline.png", 1.0000f},
			{"xbox/xbox_dpad_left_outline.png", 1.0000f},
			{"xbox/xbox_dpad_right_outline.png", 1.0000f},
			{"flair_plus.png", 0.4615f},
			{"xbox/xbox_stick_r_press.png", 1.0000f},
		}};

		constexpr family_assets playstation_assets{{
			{"playstation/playstation_button_cross.png", 1.0000f},
			{"playstation/playstation_button_circle.png", 1.0000f},
			{"playstation/playstation_button_square.png", 1.0000f},
			{"playstation/playstation_button_triangle.png", 1.0000f},
			{"playstation/playstation_trigger_l1.png", 0.8462f},
			{"playstation/playstation_trigger_r1.png", 0.8462f},
			{"playstation/playstation_trigger_l2.png", 1.0000f},
			{"playstation/playstation_trigger_r2.png", 1.0000f},
			{"playstation/playstation5_button_options.png", 0.4615f},
			{"playstation/playstation5_button_create.png", 0.5385f},
			{"playstation/playstation_stick_l.png", 1.0000f},
			{"playstation/playstation_stick_l_up.png", 1.0000f},
			{"playstation/playstation_stick_l_down.png", 1.0000f},
			{"playstation/playstation_stick_l_left.png", 1.0962f},
			{"playstation/playstation_stick_l_right.png", 1.0962f},
			{"playstation/playstation_dpad.png", 1.0000f},
			{"playstation/playstation_dpad_up_outline.png", 1.0000f},
			{"playstation/playstation_dpad_down_outline.png", 1.0000f},
			{"playstation/playstation_dpad_left_outline.png", 1.0000f},
			{"playstation/playstation_dpad_right_outline.png", 1.0000f},
			{"flair_plus.png", 0.4615f},
			{"playstation/playstation_stick_r_press.png", 1.0000f},
		}};

		// Switch buttons mapped by physical position: south=B, east=A, west=Y, north=X.
		constexpr family_assets switch_assets{{
			{"switch/switch_button_b.png", 1.0000f},
			{"switch/switch_button_a.png", 1.0000f},
			{"switch/switch_button_y.png", 1.0000f},
			{"switch/switch_button_x.png", 1.0000f},
			{"switch/switch_button_l.png", 0.9231f},
			{"switch/switch_button_r.png", 0.9231f},
			{"switch/switch_button_zl.png", 0.8462f},
			{"switch/switch_button_zr.png", 0.8462f},
			{"switch/switch_button_plus.png", 1.0000f},
			{"switch/switch_button_minus.png", 1.0000f},
			{"switch/switch_stick_l.png", 1.0000f},
			{"switch/switch_stick_l_up.png", 1.0000f},
			{"switch/switch_stick_l_down.png", 1.0000f},
			{"switch/switch_stick_l_left.png", 1.0962f},
			{"switch/switch_stick_l_right.png", 1.0962f},
			{"switch/switch_dpad.png", 1.0000f},
			{"switch/switch_dpad_up_outline.png", 1.0000f},
			{"switch/switch_dpad_down_outline.png", 1.0000f},
			{"switch/switch_dpad_left_outline.png", 1.0000f},
			{"switch/switch_dpad_right_outline.png", 1.0000f},
			{"flair_plus.png", 0.4615f},
			{"switch/switch_stick_r_press.png", 1.0000f},
		}};

		constexpr family_assets steam_deck_assets{{
			{"steamdeck/steamdeck_button_a.png", 1.0000f},
			{"steamdeck/steamdeck_button_b.png", 1.0000f},
			{"steamdeck/steamdeck_button_x.png", 1.0000f},
			{"steamdeck/steamdeck_button_y.png", 1.0000f},
			{"steamdeck/steamdeck_button_l1.png", 1.0000f},
			{"steamdeck/steamdeck_button_r1.png", 1.0000f},
			{"steamdeck/steamdeck_button_l2.png", 1.0000f},
			{"steamdeck/steamdeck_button_r2.png", 1.0000f},
			{"steamdeck/steamdeck_button_options.png", 0.8462f},
			{"steamdeck/steamdeck_button_view.png", 0.8462f},
			{"steamdeck/steamdeck_stick_l.png", 1.0000f},
			{"steamdeck/steamdeck_stick_l_up.png", 1.0000f},
			{"steamdeck/steamdeck_stick_l_down.png", 1.0000f},
			{"steamdeck/steamdeck_stick_l_left.png", 1.0962f},
			{"steamdeck/steamdeck_stick_l_right.png", 1.0962f},
			{"steamdeck/steamdeck_dpad.png", 1.0000f},
			{"steamdeck/steamdeck_dpad_up_outline.png", 1.0000f},
			{"steamdeck/steamdeck_dpad_down_outline.png", 1.0000f},
			{"steamdeck/steamdeck_dpad_left_outline.png", 1.0000f},
			{"steamdeck/steamdeck_dpad_right_outline.png", 1.0000f},
			{"flair_plus.png", 0.4615f},
			{"steamdeck/steamdeck_stick_r_press.png", 1.0000f},
		}};

		// Lowercase single-byte Latin-1 (game string encoding).
		unsigned char lower_latin1(unsigned char c)
		{
			if(c >= 'A' && c <= 'Z') return static_cast<unsigned char>(c + 0x20);
			if(c >= 0xC0 && c <= 0xDE && c != 0xD7) return static_cast<unsigned char>(c + 0x20);
			return c;
		}

		bool iequals(std::string_view a, std::string_view b)
		{
			if(a.size() != b.size()) return false;
			for(std::size_t i = 0; i < a.size(); ++i)
				if(lower_latin1(static_cast<unsigned char>(a[i])) != lower_latin1(static_cast<unsigned char>(b[i])))
					return false;
			return true;
		}

		bool istarts_with(std::string_view s, std::string_view prefix)
		{
			return s.size() >= prefix.size() && iequals(s.substr(0, prefix.size()), prefix);
		}

		bool iends_with(std::string_view s, std::string_view suffix)
		{
			return s.size() >= suffix.size() && iequals(s.substr(s.size() - suffix.size()), suffix);
		}

		bool icontains(std::string_view haystack, std::string_view needle)
		{
			if(needle.empty() || haystack.size() < needle.size()) return false;
			for(std::size_t i = 0; i + needle.size() <= haystack.size(); ++i)
				if(iequals(haystack.substr(i, needle.size()), needle))
					return true;
			return false;
		}

		bool is_trailing_punctuation(char c)
		{
			return c == ' ' || c == '.' || c == ',' || c == ':' || c == '!' || c == '?';
		}

		// Verified across all 3,330 localized strings + 70 levels: these 8 IDs name Space for
		// shooting / action 11 (throw forward, speed up shell, toss sphere -> pad East / B).
		bool is_shoot_space_id(int text_id)
		{
			switch(text_id)
			{
			case 258: case 259: case 475: case 514:
			case 555: case 561: case 566: case 571:
				return true;
			default:
				return false;
			}
		}

		control_action space_action_for(int text_id, std::string_view context)
		{
			if(is_shoot_space_id(text_id)) return control_action::shoot;
			if(text_id >= 0) return control_action::confirm_space;
			if(!context.empty())
			{
				static constexpr std::string_view confirm_cues[] = {
					"continu", "skip", "passer", "saltar", "salta", "prosegu",
					"weiter", "fortfahr", "berspring", "confirm", "valid", "page",
				};
				for(std::string_view cue : confirm_cues)
					if(icontains(context, cue))
						return control_action::confirm_space;

				static constexpr std::string_view shoot_cues[] = {
					"shoot", "shot", "fire", "throw", "toss", "faster",
					"tir", "lancer", "jeter", "accel",
					"dispar", "lanz", "arroj", "tirar",
					"spara", "colpir", "pugno", "lanci",
					"schie", "schu", "werf", "wirf", "schneller",
				};
				for(std::string_view cue : shoot_cues)
					if(icontains(context, cue))
						return control_action::shoot;
			}
			return control_action::confirm_space;
		}

		float icon_aspect(glyph_device device, glyph_icon icon)
		{
			const glyph_device resolved = is_keyboard_icon(icon)
				? glyph_device::keyboard
				: (device == glyph_device::keyboard ? glyph_device::xbox : device);
			if(auto asset = glyph_asset_for(resolved, icon)) return asset->aspect;
			return 1.0f;
		}
	}

	std::span<const glyph_icon> control_glyphs(control_action action)
	{
		const auto index = std::size_t(action);
		if(index >= action_glyph_table.size()) return {};
		return action_glyph_table[index];
	}

	std::span<const glyph_icon> control_glyphs(control_action action, glyph_device device, unsigned language)
	{
		if(device != glyph_device::keyboard)
			return control_glyphs(action);

		switch(action)
		{
		case control_action::jump:         return language == 1 ? std::span<const glyph_icon>(kb_q) : std::span<const glyph_icon>(kb_a);
		case control_action::shoot:        return kb_space;
		case control_action::strafe:       return kb_ctrl;
		case control_action::dive:
			if(language == 1) return kb_w;
			if(language == 4) return kb_y;
			return kb_z;
		case control_action::camera_left:  return language == 1 ? std::span<const glyph_icon>(kb_a) : std::span<const glyph_icon>(kb_q);
		case control_action::camera_right: return language == 1 ? std::span<const glyph_icon>(kb_z) : std::span<const glyph_icon>(kb_w);
		case control_action::camera_look:  return kb_0;
		case control_action::camera_end:   return kb_end;
		case control_action::j_action:     return kb_j;
		case control_action::help:         return kb_f1;
		case control_action::move:         return kb_arrows;
		case control_action::move_up:      return kb_arrow_up;
		case control_action::move_down:    return kb_arrow_down;
		case control_action::move_left:    return kb_arrow_left;
		case control_action::move_right:   return kb_arrow_right;
		case control_action::confirm:      return kb_enter;
		case control_action::confirm_space:return kb_space;
		case control_action::cancel:       return kb_escape;
		case control_action::pause:        return kb_escape;
		case control_action::count:        break;
		}
		return {};
	}

	std::optional<glyph_asset> glyph_asset_for(glyph_device device, glyph_icon icon)
	{
		const auto index = std::size_t(icon);
		if(index >= std::size_t(glyph_icon::count)) return std::nullopt;
		if(device == glyph_device::keyboard)
		{
			if(!is_keyboard_icon(icon)) return std::nullopt;
			return keyboard_assets[index - pad_icon_count];
		}
		if(is_keyboard_icon(icon)) return std::nullopt;
		switch(device)
		{
		case glyph_device::keyboard: return std::nullopt;
		case glyph_device::xbox: return xbox_assets[index];
		case glyph_device::playstation: return playstation_assets[index];
		case glyph_device::nintendo_switch: return switch_assets[index];
		case glyph_device::steam_deck: return steam_deck_assets[index];
		}
		return std::nullopt;
	}

	std::optional<control_action> control_for_word(std::string_view word, unsigned language, int bank,
		int text_id, std::string_view context)
	{
		if(word.empty()) return std::nullopt;
		if(bank == 800)
			return iequals(word, "p") ? std::optional(control_action::move) : std::nullopt;
		if(bank != 200 && bank != 400) return std::nullopt;

		// Confirm, Space and direction words appear in both /o200: and /o400: menu/hint spans.
		if(iequals(word, "enter") || iequals(word, "entree") || iequals(word, "entr\xe9" "e")
			|| iequals(word, "eingabe") || iequals(word, "intro") || iequals(word, "invio"))
			return control_action::confirm;
		if(iequals(word, "space") || iequals(word, "espace") || iequals(word, "leertaste")
			|| iequals(word, "espacio") || iequals(word, "spazio"))
			return space_action_for(text_id, context);
		if(iequals(word, "up") || iequals(word, "haut") || iequals(word, "arriba")
			|| iequals(word, "su") || iequals(word, "hoch"))
			return control_action::move_up;
		if(iequals(word, "down") || iequals(word, "bas") || iequals(word, "abajo")
			|| iequals(word, "gi\xf9") || iequals(word, "runter"))
			return control_action::move_down;
		if(iequals(word, "left") || iequals(word, "gauche") || iequals(word, "izquierda")
			|| iequals(word, "sinistra") || iequals(word, "links"))
			return control_action::move_left;
		if(iequals(word, "right") || iequals(word, "droite") || iequals(word, "derecha")
			|| iequals(word, "destra") || iequals(word, "rechts"))
			return control_action::move_right;

		if(bank != 200) return std::nullopt;

		if(iequals(word, "ctrl") || iequals(word, "strg"))
			return control_action::strafe;
		if(word == "0")
			return control_action::camera_look;
		if(iequals(word, "end") || iequals(word, "ende") || iequals(word, "fine"))
			return control_action::camera_end;
		if(iequals(word, "j"))
			return control_action::j_action;
		if(iequals(word, "f1"))
			return control_action::help;
		if(iequals(word, "esc"))
			return control_action::pause;

		// Single-letter keys follow each translation's keyboard layout:
		// FR (1) is AZERTY (Q=jump, W=dive/action12, A=cam left, Z=cam right),
		// DE (4) is QWERTZ (A=jump, Y=dive/action12, Q=cam left, W=cam right),
		// EN (0), ES (2), IT (3) are QWERTY (A=jump, Z=dive/action12, Q=cam left, W=cam right).
		if(language == 1)
		{
			if(iequals(word, "q")) return control_action::jump;
			if(iequals(word, "w")) return control_action::dive;
			if(iequals(word, "a")) return control_action::camera_left;
			if(iequals(word, "z")) return control_action::camera_right;
		}
		else
		{
			if(iequals(word, "a")) return control_action::jump;
			if(iequals(word, "q"))
			{
				// Shipped ES/IT string 213 left the French Q in place of A for Jump.
				if(text_id == 213 && (language == 2 || language == 3))
					return control_action::jump;
				return control_action::camera_left;
			}
			if(iequals(word, "w")) return control_action::camera_right;
			if(language == 4 && iequals(word, "y")) return control_action::dive;
			if(language != 4 && iequals(word, "z")) return control_action::dive;
		}
		return std::nullopt;
	}

	std::optional<glyph_device> parse_glyph_device(std::string_view name)
	{
		if(iequals(name, "keyboard") || iequals(name, "kb")) return glyph_device::keyboard;
		if(iequals(name, "xbox")) return glyph_device::xbox;
		if(iequals(name, "playstation") || iequals(name, "ps")) return glyph_device::playstation;
		if(iequals(name, "switch") || iequals(name, "nintendo") || iequals(name, "nintendo_switch"))
			return glyph_device::nintendo_switch;
		if(iequals(name, "steamdeck") || iequals(name, "steam_deck") || iequals(name, "steam-deck") || iequals(name, "steam"))
			return glyph_device::steam_deck;
		return std::nullopt;
	}

	rewritten_control_text rewrite_control_text(std::string_view prepared, int revealed,
		glyph_device device, unsigned language, int text_id)
	{
		if(prepared.empty())
			return {std::string(prepared), revealed};

		// Shipped German string 390 omits the colon in "/O400Enter"; normalize here so turning
		// Button prompts Off leaves the shipped game text completely unmodified.
		std::string fixed_storage;
		if(const auto at = prepared.find("/O400Enter"); at != std::string_view::npos)
		{
			fixed_storage.assign(prepared);
			fixed_storage.insert(at + 5, 1, ':');
			prepared = fixed_storage;
		}

		std::string out;
		out.reserve(prepared.size() + 32);
		int pending_bank = -1;
		std::size_t cmd_out_start = std::string::npos;
		int cmd_orig_vis = 0;
		bool trim_button_after = false;
		std::size_t trailing_space_out = std::string::npos;
		int trailing_space_orig_vis = 0;
		int orig_vis = 0;
		int new_vis = 0;

		auto advance_plain = [&](std::string_view s) {
			const int len = int(s.size());
			const int shown = std::clamp(revealed - orig_vis, 0, len);
			orig_vis += len;
			new_vis += shown;
			out.append(s);
		};

		auto trim_before_cmd = [&](std::size_t drop) {
			out.erase(cmd_out_start - drop, drop);
			cmd_out_start -= drop;
			const int shown = std::clamp(revealed - (cmd_orig_vis - int(drop)), 0, int(drop));
			new_vis = std::max(0, new_vis - shown);
		};

		for(std::size_t i = 0; i < prepared.size();)
		{
			if(prepared[i] == '/')
			{
				const auto end = prepared.find(':', i + 1);
				if(end == std::string_view::npos || i + 1 >= prepared.size())
				{
					out.append(prepared.substr(i));
					break;
				}
				const char code = char(lower_latin1(static_cast<unsigned char>(prepared[i + 1])));
				if(code == 'o')
				{
					std::string num(prepared.substr(i + 2, end - (i + 2)));
					pending_bank = std::atoi(num.c_str());
					cmd_out_start = out.size();
					cmd_orig_vis = orig_vis;
				}
				else
				{
					pending_bank = -1;
					cmd_out_start = std::string::npos;
					trim_button_after = false;
					trailing_space_out = std::string::npos;
					if(code == 'g')
					{
						if(orig_vis < revealed) ++new_vis;
						++orig_vis;
					}
				}
				out.append(prepared.substr(i, end - i + 1));
				i = end + 1;
				continue;
			}

			const auto next = prepared.find('/', i);
			std::string_view chunk = prepared.substr(i, next == std::string_view::npos ? prepared.size() - i : next - i);
			i += chunk.size();

			const int bank = pending_bank;
			pending_bank = -1;

			// Drop redundant "button"/"botón"/"Knopf" right after a replaced Enter glyph
			// (EN/ES IDs 387-392, DE ID 665).
			if(trim_button_after)
			{
				trim_button_after = false;
				std::size_t drop = 0;
				bool drop_trailing_space = false;
				if(istarts_with(chunk, "button ")) { drop = 7; drop_trailing_space = true; }
				else if(istarts_with(chunk, "bot\xf3n ")) { drop = 6; drop_trailing_space = true; }
				else if(istarts_with(chunk, " knopf") && (chunk.size() == 6 || is_trailing_punctuation(chunk[6])))
				{
					drop = 6;
				}
				if(drop > 0)
				{
					orig_vis += int(drop);
					chunk.remove_prefix(drop);
					if(drop_trailing_space && trailing_space_out != std::string::npos && trailing_space_out < out.size())
					{
						out.erase(trailing_space_out, 1);
						if(trailing_space_orig_vis < revealed && new_vis > 0) --new_vis;
					}
				}
				trailing_space_out = std::string::npos;
				if(chunk.empty()) continue;
			}

			if(bank == 200 || bank == 400 || bank == 800)
			{
				std::size_t lead = 0;
				while(lead < chunk.size() && chunk[lead] == ' ') ++lead;
				std::size_t end = chunk.size();
				while(end > lead && is_trailing_punctuation(chunk[end - 1])) --end;
				const auto core = chunk.substr(lead, end - lead);
				if(auto action = control_for_word(core, language, bank, text_id, prepared))
				{
					const auto icons = control_glyphs(*action, device, language);
					if(!icons.empty())
					{
						// Drop redundant words immediately before the replaced keycap/button
						// (EN 387-392 "Press the", FR 387-392/404-405 "le bouton", ES 213 "el botón").
						if(lead == 0 && cmd_out_start != std::string::npos)
						{
							const std::string_view before(out.data(), cmd_out_start);
							if(*action == control_action::confirm)
							{
								if(iends_with(before, "press the ")) trim_before_cmd(4);
								else if(iends_with(before, "le bouton ")) trim_before_cmd(10);
							}
							else if(*action == control_action::jump)
							{
								if(iends_with(before, "el bot\xf3n ")) trim_before_cmd(9);
							}
						}
						advance_plain(chunk.substr(0, lead));
						const int orig_len = int(core.size());
						const int new_len = int(icons.size());
						if(revealed >= orig_vis + orig_len)
							new_vis += new_len;
						else if(revealed > orig_vis)
							new_vis += std::max(1, (revealed - orig_vis) * new_len / orig_len);
						orig_vis += orig_len;
						for(glyph_icon icon : icons)
						{
							out += "/g";
							out += std::to_string(int(icon));
							out += ':';
						}
						const auto tail = chunk.substr(end);
						if(*action == control_action::confirm)
						{
							trim_button_after = true;
							if(tail == " ")
							{
								trailing_space_out = out.size();
								trailing_space_orig_vis = orig_vis;
							}
							else
								trailing_space_out = std::string::npos;
						}
						advance_plain(tail);
						continue;
					}
				}
			}
			advance_plain(chunk);
		}
		return {std::move(out), new_vis};
	}

	void apply_device_glyphs(dialog_text& text, glyph_device device, unsigned language)
	{
		text.device = device;
		auto rewritten = rewrite_control_text(text.prepared, text.revealed, device, language, text.text_id);
		text.prepared = std::move(rewritten.prepared);
		text.revealed = rewritten.revealed;
	}

	float dialog_glyph_quad_width(glyph_device device, glyph_icon icon)
	{
		return icon_aspect(device, icon) * dialog_glyph_local_height * dialog_screen_y_to_x;
	}

	float dialog_glyph_advance(glyph_device device, glyph_icon icon)
	{
		return dialog_glyph_quad_width(device, icon) + dialog_glyph_padding;
	}

	float slot_glyph_quad_width(glyph_device device, glyph_icon icon, float glyph_height)
	{
		return icon_aspect(device, icon) * glyph_height * 0.75f;
	}

	float slot_glyph_advance(glyph_device device, glyph_icon icon, float glyph_height)
	{
		return slot_glyph_quad_width(device, icon, glyph_height) + glyph_height * slot_glyph_pad_ratio;
	}
}
