// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#pragma once

#include <cstdint>
#include <array>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <span>
#include <openrayman/game/device_glyphs.h>
#include <openrayman/game/particles.h>
#include <openrayman/game/screen_text.h>
#include <vector>

namespace openrayman { struct level_files; }

namespace openrayman::game
{
	class interpreter;
	struct value;
	std::optional<std::string> resolve_dialog_value(interpreter& vm, const value& v);
	// Procedures 505/507: the string a screen text slot shows, and one letter written into it.
	void remember_text_slot_source(interpreter& vm, std::size_t slot, const value& text);
	bool menu_name_screen(interpreter& vm, std::uint32_t controller);
	inline constexpr std::size_t menu_name_limit = 12;
	inline constexpr std::string_view menu_name_accents =
		"\xdf\xe0\xe1\xe4\xe8\xe9\xec\xed\xf1\xf2\xf3\xf5\xf6\xf9\xfa\xfc\xe7";
	// The draft and the script use one menu byte per cell. Committed keyboard input is UTF-8.
	void append_menu_name(std::string& draft, std::string_view utf8, std::size_t limit = menu_name_limit);
	std::string_view trim_menu_name(std::string_view name);
	std::string filter_menu_name(std::string_view utf8, std::size_t limit = menu_name_limit);
	std::string menu_name_utf8(std::string_view name);
	bool write_menu_name(interpreter& vm, std::uint32_t controller, std::string_view menu_bytes);
	void put_text_slot_source_char(interpreter& vm, std::size_t slot, std::size_t at, char c);

	// Object-list index selected by the dialog renderer (0x409720), before bounds checking.
	std::optional<int> dialog_glyph_index(std::uint8_t byte, int offset = 0);

	struct dialog_screen_projection { float x, y, unit_x, unit_y; };
	// Dedicated screen camera, in 640x480 reference pixels (0x4052C0 / 0x475680).
	dialog_screen_projection project_dialog_screen(float x, float y, float depth);

	struct dialog_text
	{
		std::string text;
		std::string prepared; // whole source, for measuring the unrevealed portion
		std::uint32_t template_actor = 0;
		std::array<float, 256> widths{};
		std::vector<float> scales;
		float line_height = 2, default_scale = 0;
		int revealed = 0;
		float x = 0, y = 0, z = 0;
		bool screen = false;
		std::uint32_t creator = 0;
		// Slot sprites use a white-to-tint gradient; pulse expands both vertical edges.
		std::optional<std::array<float, 4>> tint;
		float pulse = 0;
		// Screen-slot character selection is one-based; zero disables it.
		unsigned flash_character = 0;
		float flash_pulse = 0;
		// The text actor's own transparency (procedures 11/12 on its super object): its script
		// fades each narration box in and out.
		float alpha = 1;
		// Ours: a counter of the edge HUD (a screen slot set up by the actor that draws the gauge).
		bool edge = false;
		// Source string ID (-1 when not from a localized ID table) and active glyph device.
		int text_id = -1;
		glyph_device device = glyph_device::keyboard;
		// Optional bounding box constraints (local units for generated dialogs, slot units for tinted
		// screen slots). 0 leaves that axis unconstrained. Filled by fit_dialog_to_boxes().
		float max_width = 0;
		int max_lines = 0;
	};

	struct dialog_glyph
	{
		int index = 0;
		std::uint8_t byte = 0;
		float x = 0, y = 0, scale = 1, advance = 1;
		bool revealed = false;
		int screen_colour = -1; // inline /O code, or slot default
		bool flashing = false;
		std::optional<glyph_icon> icon;
	};
	struct dialog_layout
	{
		std::vector<dialog_glyph> glyphs;
		float width = 0;
		bool centred = false;
	};
	// Layout is in the text actor's local units. The renderer supplies the screen projection.
	dialog_layout layout_dialog(const dialog_text& text);
	// More than one line (the texts' /l: command): never a counter of the edge HUD.
	bool has_line_break(std::string_view text);

	// Set max_width / max_lines for a screen dialog from its enclosing screen rectangle (or screen
	// bounds when no box encloses it). No-op for world-space dialogs.
	void fit_dialog_to_boxes(dialog_text& text, std::span<const particles::screen_rectangle> boxes);

	dialog_text screen_slot_dialog(const screen_text::slot& slot);
	void prepare_dialog_prompts(dialog_text& text, std::span<const particles::screen_rectangle> boxes,
		glyph_device device, unsigned language, bool enabled);

	struct menu_rectangle { float x, y, width, height; };
	struct menu_target { menu_rectangle bounds; int entry; std::uint32_t owner = 0; bool value = false; };
	struct menu_hit { std::size_t target; bool right; };
	menu_rectangle screen_slot_rectangle(const screen_text::slot& slot, int width, int height,
		glyph_device device = glyph_device::keyboard, unsigned language = 0, bool use_glyphs = true);
	std::optional<menu_hit> hit_test_menu(std::span<const menu_target> targets, float x, float y);
	bool script_menu_entry(interpreter& vm, std::uint32_t owner, int entry, bool pause);
	bool select_script_menu_entry(interpreter& vm, std::uint32_t owner, int entry, bool pause);

	// The loader must provide the selected language's text IDs. Bytes are kept in game encoding.
	using dialog_resolver = std::function<std::optional<std::string>(std::int32_t)>;
	class live_memory;
	dialog_resolver make_dialog_resolver(live_memory& memory, const openrayman::level_files& files, unsigned language = 0);
	void register_dialog_handlers(interpreter& vm);
	void set_dialog_resolver(interpreter& vm, dialog_resolver resolver);
	void set_dialog_resolver(interpreter& vm, const openrayman::level_files& files, unsigned language = 0);
	std::vector<dialog_text> visible_dialogs(interpreter& vm);
	enum class dialog_page { absent, showing, ready };
	dialog_page dialog_page_state(interpreter& vm, std::uint32_t creator);
	// Any speech page on screen, still typing out or waiting at its blue arrow (event 9).
	bool dialog_showing(interpreter& vm);

	// Ours: a page shows and Rayman can't move (his var16, the control flag Murfy's pages clear), or a
	// level's own script waits on its page (interpreter::page_waits): the pad's A turns it. During a
	// Murfy hint he plays on and A must still jump (user, 2026-11-25). Never on a ride that reads the
	// jump button itself (interpreter::jump_read_elsewhere): var16 is the ride's then, not his.
	bool page_holds_player(interpreter& vm);
	// Such a page also takes the pad's jump button, so the press that turns it isn't a jump.
	bool page_takes_jump(interpreter& vm);
	// What to set interpreter::jump_action to: the jump action, or none in the Hall of Doors. Its player
	// isn't the main actor but reads the button as Rayman does, so there the pages do take the press.
	std::uint32_t ridden_jump_action(std::string_view level, std::uint32_t jump);
}
