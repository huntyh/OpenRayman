#pragma once
#include <cstdint>
namespace openrayman::game
{
	class interpreter;
	class input;
	// Route Escape on script sub-pages to their own Backspace action.
	void install_menu_back_routing(interpreter& vm, input& keys, std::uint32_t controller);
	inline constexpr std::uint32_t menu_move_sound = 29, menu_confirm_sound = 28;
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
		bool hint_visible = false;
		bool delete_pages_lowered = false; // the Delete list lowered the last page (var30): restore it after
		bool delete_count_raised = false;  // the Delete list counts one save more (var25): restore it after
	};
}
