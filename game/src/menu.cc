#include <openrayman/game/menu.h>
#include <openrayman/game/dialog.h>
#include <openrayman/game/input.h>
#include <openrayman/game/interpreter.h>
#include <openrayman/game/saves.h>
#include <openrayman/game/ui_text.h>

namespace openrayman::game
{
	void install_menu_back_routing(interpreter& vm, input& keys, std::uint32_t controller)
	{
		auto previous = vm.on_input_condition;
		vm.on_input_condition = [&vm, &keys, controller, previous](std::uint32_t actor, unsigned condition, std::uint32_t action) -> std::optional<bool> {
			if(previous) if(auto result = previous(actor, condition, action)) return result;
			if(actor != controller || condition != 45 || (action != keys.action(7) && action != keys.action(8))) return std::nullopt;
			auto& m = vm.memory();
			const auto mind = m.u32(m.u32(m.u32(controller + 4) + 0xC));
			const auto list = m.u32(m.u32(m.u32(mind)));
			const auto current = m.u32(m.u32(mind + 4) + 8);
			bool page = false;
			for(unsigned i : {3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u, 12u, 13u, 14u})
				if(current == list + i * 12) { page = true; break; }
			if(!page || m.read<std::int32_t>(keys.action(7) + input_action::counter) != 1) return std::nullopt;
			return action == keys.action(8);
		};
	}
	bool menu_back_entry::select(interpreter& vm, std::uint32_t controller, bool back)
	{
		if(!active || selected == back) return false;
		selected = back;
		const auto row = std::size_t(vm.get_variable(controller, 17).as_int());
		const auto marked = back ? slot : row;
		if(marked >= screen_text::slot_count) return false;
		vm.screen_text().set_field(row, 7, back ? 1.0f : 3.0f);
		vm.screen_text().set_field(row, 1, back ? 0.0f : 1.0f);
		vm.set_variable(controller, 53, value::integer(500));
		vm.set_variable(controller, 54, value::integer(int(vm.screen_text().at(marked).y)));
		return true;
	}
	bool menu_back_entry::update(interpreter& vm, input& keys, std::uint32_t controller)
	{
		auto& m = vm.memory();
		const auto mind = m.u32(m.u32(m.u32(controller + 4) + 0xC));
		const auto list = m.u32(m.u32(m.u32(mind)));
		const auto current = m.u32(m.u32(mind + 4) + 8);
		const auto reflex = m.u32(m.u32(mind + 8) + 8);
		const auto reflexes = m.u32(m.u32(m.u32(mind) + 4));
		// 7: save-slot list; 8: name; 10: load; 13/14: delete variants. Other
		// pages either have their own Back or cannot be left (first language choice).
		const bool page = current == list + 7 * 12 || current == list + 8 * 12 || current == list + 10 * 12 || current == list + 13 * 12 || current == list + 14 * 12;
		const bool ready = reflex == reflexes || reflex == reflexes + 2 * 12 || reflex == reflexes + 6 * 12;
		const bool up = keys.key(0xC8) || keys.pad_axis(0, 5) < -16384;
		const bool down = keys.key(0xD0) || keys.pad_axis(0, 5) > 16384;
		const bool up_pressed = up && !up_down, down_pressed = down && !down_down;
		up_down = up; down_down = down;
		if(current != behaviour) { selected = false; behaviour = current; }
		// Ours: the Delete lists show every save (saves.cc, on_delete_list), five a page. The script
		// counts their pages from the save count, which reads one more there, so with 5, 10, ... saves
		// the last page would hold only a position past the end (the user's phantom "RAY",
		// 2026-11-25). Keep the last page to (saves - 1) / 5, as Load's.
		// The Load list reads the same var30 without setting it again, so leaving Delete puts back
		// the script's own count, (saves - 1) / 5 (the user's Load list stuck on one page, 2026-11-26).
		const bool deleting = current == list + 13 * 12 || current == list + 14 * 12;
		// The rows' own test, whether the save count reaches a row's position, reads var25, which the
		// script counts only when it opens a list (function 265 adds the one there). After a page flip
		// or a delete it reuses the old count: keep var25 one more while the Delete list is in use
		// (var55 4), and the plain count after.
		if(!vm.save_folder.empty())
		{
			// The list is built on the tick Delete is chosen, from the count the main menu holds: so
			// raise it while Delete is the highlighted main-menu entry too (behaviour 11 with saves,
			// 1/2 before; row 2 of its six). On the main menu only the highlighted entry counts: var55
			// stays 4 after leaving Delete, and Load opened from there must see the plain count.
			const bool main_menu = (current == list + 1 * 12 || current == list + 2 * 12 || current == list + 11 * 12) && vm.get_variable(controller, 21).as_int() == 6;
			const bool delete_mode = main_menu ? vm.get_variable(controller, 17).as_int() == 2 : vm.get_variable(controller, 55).as_int() == 4;
			if(delete_mode || delete_count_raised)
			{
				const int saves = int(save_order(vm.save_folder).size());
				vm.set_variable(controller, 25, value::integer(delete_mode && saves > 0 ? saves + 1 : saves));
				delete_count_raised = delete_mode;
			}
		}
		if(deleting && vm.get_variable(controller, 55).as_int() == 4 && !vm.save_folder.empty())
		{
			const int saves = int(save_order(vm.save_folder).size());
			const int last_page = saves >= 1 ? (saves - 1) / 5 : 0;
			if(vm.get_variable(controller, 30).as_int() > last_page)
			{
				vm.set_variable(controller, 30, value::integer(last_page));
				delete_pages_lowered = true;
			}
		}
		else if(!deleting && delete_pages_lowered)
		{
			delete_pages_lowered = false;
			if(!vm.save_folder.empty())
			{
				const int saves = int(save_order(vm.save_folder).size());
				vm.set_variable(controller, 30, value::integer(saves >= 1 ? (saves - 1) / 5 : 0));
			}
		}
		active = page && ready;
		const bool naming = active && menu_name_screen(vm, controller);
		if(!naming && hint_visible) { vm.screen_text().set_field(6, 0, 0); hint_visible = false; }
		if(!active) { selected = false; hold_until_released = false; vm.screen_text().set_field(slot, 0, 0); return false; }
		if(hold_until_released) {
			if(up || down) return true;
			hold_until_released = false;
		}
		const int row = vm.get_variable(controller, 17).as_int();
		bool skip = false;
		if(selected) {
			if(keys.key(1)) {
				select(vm, controller, false);
				return false; // deliver the physical Esc press on this tick
			}
			if(keys.key(0x1C) || keys.key(0x39) || keys.pad_button(0, 10)) {
				select(vm, controller, false);
				// Next input tick delivers exactly the Esc action used by this page.
				keys.pulse_key(1);
				skip = true;
			} else if(up_pressed || down_pressed) {
				select(vm, controller, false);
				if(!naming) {
					int target = -1;
					for(int i = 0; i < vm.get_variable(controller, 21).as_int(); ++i)
						if(script_menu_entry(vm, controller, i, false)) { target = i; if(down_pressed) break; }
					if(target >= 0) select_script_menu_entry(vm, controller, target, false);
				}
				vm.play_sound(menu_move_sound, 0, 119, -1); skip = true; hold_until_released = true;
			} else skip = true;
		} else if(up_pressed || down_pressed) {
			bool last = true, first = true;
			for(int i = 0; i < vm.get_variable(controller, 21).as_int(); ++i)
				if(script_menu_entry(vm, controller, i, false)) { if(i > row) last = false; if(i < row) first = false; }
			// On the name screen up/down cycle the letter, so they never move to Back there
			// (Esc or the mouse still reach it).
			if(!naming && ((down_pressed && last) || (up_pressed && first))) {
				select(vm, controller, true); vm.play_sound(menu_move_sound, 0, 119, -1); skip = true; hold_until_released = true;
			}
		}
		vm.screen_text().set(slot, 500, naming ? 920.0f : 850.0f, "/C:" + ui_text(ui_key::back, vm.language), 255,
			vm.get_variable(controller, 2).as_float(), controller);
		vm.screen_text().set_field(slot, 7, selected ? 3.0f : 1.0f);
		vm.screen_text().set_field(slot, 1, selected ? 1.0f : 0.0f);
		if(naming) {
			const auto old = vm.screen_text().at(8);
			if(old.used) {
				const auto hint = ui_text(ui_key::name_hint, vm.language);
				const auto split = hint.find("/L:");
				vm.screen_text().set(8, old.x, old.y, "/C:" + hint.substr(0,split), old.alpha, 12, controller);
				vm.screen_text().set(6, old.x, old.y + 60, "/C:" + hint.substr(split+3), old.alpha, 12, controller);
				hint_visible = true;
			}
		}
		return skip;
	}
}
