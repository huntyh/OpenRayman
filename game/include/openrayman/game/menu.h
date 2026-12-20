#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <openrayman/game/device_glyphs.h>
namespace openrayman::game
{
	class interpreter;
	class input;
	class screen_text;
	// Route Escape on script sub-pages to their own Backspace action.
	void install_menu_back_routing(interpreter& vm, input& keys, std::uint32_t controller);
	// True while Fix's pause/F1 controller (04/00 +0x13E64) is in behaviour 10 (Knowledge of the World).
	bool pause_knowledge_open(interpreter& vm, std::uint32_t controller);
	// Holds Fix's pause/F1 controller in behaviour 11 until F1 (action 23) is released after closing
	// Knowledge of the World (behaviour 10), so a normal press or hold closes once instead of
	// immediately re-entering behaviour 12 on behaviour 1's F1-held rule (card #38).
	void install_pause_input_routing(interpreter& vm, input& keys, std::uint32_t controller);
	inline constexpr std::uint32_t menu_move_sound = 29, menu_confirm_sound = 28;
	class menu_name_editor
	{
	public:
		static constexpr unsigned start_button = 41; // Frontend mapping while the editor is open.
		// Name line height: high above the letter grid (pads), mid-screen with the keyboard (user, 2026-11-30).
		static constexpr int name_y = 165, keyboard_name_y = 460, name_size = 25, first_key_slot = 4;
		int draft_y() const { return m_grid ? name_y : keyboard_name_y; }
		// Where the butterfly lands: on the selected key with the grid, else after the name.
		std::pair<int, int> butterfly(unsigned language) const;
		void bind(interpreter& vm, input& keys, std::uint32_t controller);
		bool update(interpreter& vm, const input& keys, std::uint32_t controller, bool overwrite);
		// Switch on (or off) as soon as the script has opened (or left) its name screen. Called
		// after each tick, so the stock three-letter screen is never drawn in between.
		bool sync(interpreter& vm, std::uint32_t controller, bool overwrite);
		bool active() const { return m_active; }
		// The letter grid is for pads (ours): it shows when the editor opens after pad input, or
		// once the pad or the arrow keys are used; typing on a keyboard hides it again.
		void prefer_grid(bool pad) { m_prefer_grid = pad; }
		bool grid() const { return m_grid; }
		void show_grid(bool on) { m_grid = on; }
		void type(std::string_view utf8);
		void erase();
		screen_text slots(unsigned language, glyph_device device = glyph_device::keyboard) const;
		void point(int slot, bool activate);
	private:
		std::string_view letters() const;
		void activate_key();
		enum class request { none, done, back };
		std::string m_draft;
		std::array<bool, 8> m_held{};
		int m_selected = 0;
		bool m_active = false, m_accents = false, m_resume = false;
		bool m_grid = false, m_prefer_grid = false;
		request m_request = request::none;
	};
	// Ours (user, 2026-11-30): the main and pause menus drop their "Site Rayman2" entry (text
	// 0x16A, shown as our version), and the entries below it move up so the column stays centred.
	// The entry keeps its index, so the scripts' own branches are unchanged; state 0 hides it and
	// takes it out of navigation. Call after each tick. True while that menu's entries are on
	// screen (where the version then shows in the corner).
	bool drop_site_entry(interpreter& vm, std::uint32_t controller, bool pause);
	// The version line for the menus' lower-right corner (slot version_slot).
	inline constexpr std::size_t version_slot = 45;
	void show_menu_version(screen_text& text, bool show);
	// Where the menu butterfly (or the pause menu's Lum) aims to perch on a slot's text: its centre
	// at the slot's height, as the scripts aim it at their entries; it then sits on top of the text.
	// last_letter: over the text's last letter instead (a name being typed).
	// fallback_y: the height to aim at when the slot holds nothing (the row it would be drawn on).
	std::pair<int, int> menu_perch(const screen_text& text, std::size_t slot, bool last_letter = false, int fallback_y = 500);
	// Adds a virtual last row without changing the scripts' save-slot arrays.
	class menu_back_entry
	{
	public:
		static constexpr int slot = 7;
		bool active = false, selected = false;
		bool update(interpreter& vm, input& keys, std::uint32_t controller);
		bool select(interpreter& vm, std::uint32_t controller, bool back);
	private:
		std::uint32_t behaviour = 0;
		bool up_down = false, down_down = false;
		// A move into or out of Back hides the press from the script until it is let go: the stick
		// and d-pad (axis 5) read as held, so the script would take the next tick as its own press.
		bool hold_until_released = false;
		bool delete_pages_lowered = false; // the Delete list lowered the last page (var30): restore it after
		bool delete_count_raised = false;  // the Delete list counts one save more (var25): restore it after
	};
	// Adds a virtual top "Continue" row on the main menu (behaviour 11) when at least one save
	// exists in our save folder. Selected by default when the main menu opens; confirming it loads
	// the newest save (list position 1) through the same behaviour-15 path as the Load list.
	class menu_continue_entry
	{
	public:
		static constexpr int slot = 44;
		bool active = false, selected = false;
		bool sync(interpreter& vm, std::uint32_t controller);
		bool update(interpreter& vm, input& keys, std::uint32_t controller);
		bool select(interpreter& vm, std::uint32_t controller, bool on);
	private:
		std::uint32_t behaviour = 0;
		bool up_down = false, down_down = false, confirm_down = false;
		bool hold_until_released = false;
	};
}
