#include <openrayman/game/menu.h>
#include <openrayman/game/dialog.h>
#include <openrayman/game/input.h>
#include <openrayman/game/interpreter.h>
#include <openrayman/game/saves.h>
#include <openrayman/game/ui_text.h>
#include <algorithm>
#include <memory>
#include <vector>

namespace openrayman::game
{
	namespace
	{
		constexpr int name_columns = 8;
		constexpr int name_actions = 5;
	}

	std::string_view menu_name_editor::letters() const
	{
		return m_accents ? menu_name_accents : "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-'";
	}

	void menu_name_editor::bind(interpreter& vm, input& keys, std::uint32_t controller)
	{
		auto previous_input = vm.on_input_condition;
		vm.on_input_condition = [this, &vm, &keys, controller, previous_input](std::uint32_t actor, unsigned condition, std::uint32_t action) -> std::optional<bool> {
			if(m_active && actor == controller && menu_name_screen(vm, controller)) {
				if(action == keys.action(7)) return false;
				if(action == keys.action(8) || action == keys.action(9)) {
					const auto wanted = action == keys.action(8) ? request::back : request::done;
					if(condition != 45 || m_request != wanted) return false;
					if(wanted == request::done && !write_menu_name(vm, controller, m_draft)) return false;
					m_request = request::none;
					return true;
				}
			}
			return previous_input ? previous_input(actor, condition, action) : std::nullopt;
		};
		auto previous_reflex = vm.skip_reflex;
		vm.skip_reflex = [this, &vm, controller, previous_reflex](std::uint32_t actor) {
			if(previous_reflex && previous_reflex(actor)) return true;
			return m_active && actor == controller && menu_name_screen(vm, controller);
		};
	}

	bool menu_name_editor::update(interpreter& vm, const input& keys, std::uint32_t controller, bool overwrite)
	{
		const auto x = keys.pad_axis(0, 4), y = keys.pad_axis(0, 5);
		const std::array held{keys.key(0xCB) || x < -16384, keys.key(0xCD) || x > 16384,
			keys.key(0xC8) || y < -16384, keys.key(0xD0) || y > 16384,
			keys.pad_button(0, 10), keys.pad_button(0, 11),
			keys.key(0x1C) || keys.key(0x9C) || keys.pad_button(0, start_button), keys.key(1)};
		const auto before = m_held;
		m_held = held;
		if(!sync(vm, controller, overwrite)) return false;

		auto pressed = [&](int key) { return held[key] && !before[key]; };
		// Moving through the grid (pad, stick or arrow keys) or a pad's A/B shows it.
		if(pressed(0) || pressed(1) || pressed(2) || pressed(3) || pressed(4) || pressed(5)) {
			// The press that brings the grid up only does that: A would type the selected letter,
			// B delete one, before the player has seen the grid.
			if(!m_grid) { m_grid = true; return true; }
		}
		const int count = int(letters().size());
		const int rows = (count + name_columns - 1) / name_columns;
		int row = m_selected < count ? m_selected / name_columns : rows;
		int column = row == rows ? m_selected - count : m_selected % name_columns;
		row = (row + int(pressed(3)) - int(pressed(2)) + rows + 1) % (rows + 1);
		const int columns = row == rows ? name_actions : std::min(name_columns, count - row * name_columns);
		column = (std::min(column, columns - 1) + int(pressed(1)) - int(pressed(0)) + columns) % columns;
		const int selected = (row == rows ? count : row * name_columns) + column;
		if(selected != m_selected) vm.play_sound(menu_move_sound, 0, 119, -1);
		m_selected = selected;
		if(pressed(4)) activate_key();
		if(pressed(5)) {
			if(m_draft.empty()) m_request = request::back;
			else erase();
		}
		if(pressed(6) && !trim_menu_name(m_draft).empty()) m_request = request::done;
		if(pressed(7)) m_request = request::back;
		return true;
	}

	bool menu_name_editor::sync(interpreter& vm, std::uint32_t controller, bool overwrite)
	{
		const bool naming = !overwrite && menu_name_screen(vm, controller);
		if(!naming) {
			m_active = false;
			m_resume = overwrite;
			m_request = request::none;
			return false;
		}
		if(!m_active) {
			m_active = true;
			if(!m_resume) {
				m_draft.clear();
				m_selected = 0;
				m_accents = false;
				m_grid = m_prefer_grid;
			}
			m_resume = false;
		}
		return true;
	}

	void menu_name_editor::type(std::string_view utf8)
	{
		if(!m_active) return;
		append_menu_name(m_draft, utf8);
		m_grid = false;
	}

	void menu_name_editor::erase()
	{
		if(m_active && !m_draft.empty()) m_draft.pop_back();
	}

	void menu_name_editor::activate_key()
	{
		const auto page = letters();
		if(m_selected < int(page.size())) {
			if(m_draft.size() < menu_name_limit) m_draft += page[m_selected];
			return;
		}
		switch(m_selected - int(page.size())) {
		case 0:
			m_accents = !m_accents;
			m_selected = 0;
			break;
		case 1: append_menu_name(m_draft, " "); break;
		case 2: erase(); break;
		case 3:
			if(!trim_menu_name(m_draft).empty()) m_request = request::done;
			break;
		case 4: m_request = request::back; break;
		}
	}

	void menu_name_editor::point(int slot, bool activate)
	{
		const int key = slot - first_key_slot;
		if(key < 0 || key >= int(letters().size()) + name_actions) return;
		m_selected = key;
		if(activate) activate_key();
	}

	screen_text menu_name_editor::slots(unsigned language, glyph_device device) const
	{
		screen_text result;
		auto tr = [language, device](ui_key key) { return ui_text(key, language, device); };
		if(!m_grid) {
			// Keyboard: just the name and how to finish it, centred on the screen.
			result.set(0, 500, keyboard_name_y - 80, "/C:" + tr(ui_key::name_title), 255, 16);
			result.set(1, 500, keyboard_name_y, "/C:" + m_draft, 255, name_size);
			result.set_field(1, 7, 3); // the name being typed is yellow, like a selected entry
			result.set(2, 500, keyboard_name_y + 140, "/C:" + tr(ui_key::name_hint), 255, 11);
			return result;
		}
		result.set(0, 500, 85, "/C:" + tr(ui_key::name_title), 255, 16);
		result.set(1, 500, name_y, "/C:" + m_draft, 255, name_size);
		result.set_field(1, 7, 3);
		// Pad: only the pad's buttons (the keyboard's Enter line shows without the grid).
		result.set(2, 500, 790, "/C:" + tr(ui_key::name_pad_hint), 255, 11);
		auto key = [&](int i, float centre, float y, std::string label, float size) {
			const auto metrics = screen_slot_metrics(size);
			float width = 0;
			for(char ch : label) width += float(ch == ' ' ? metrics.space : metrics.advance);
			const auto slot = std::size_t(i + first_key_slot);
			result.set(slot, centre - width / 2, y, std::move(label), 255, size);
			result.set_field(slot, 7, i == m_selected ? 3.0f : 1.0f);
			result.set_field(slot, 1, i == m_selected ? 1.0f : 0.0f);
		};
		const auto page = letters();
		for(int i = 0; i < int(page.size()); ++i)
			key(i, 115.0f + float(i % name_columns) * 110, 280.0f + float(i / name_columns) * 68, std::string(1, page[i]), 18);
		const ui_key actions[] = {m_accents ? ui_key::name_letters : ui_key::name_accents,
			ui_key::name_space, ui_key::name_delete, ui_key::name_done, ui_key::back};
		for(int i = 0; i < name_actions; ++i)
			key(int(page.size()) + i, 100.0f + float(i) * 200, 660, tr(actions[i]), 10);
		return result;
	}

	std::pair<int, int> menu_name_editor::butterfly(unsigned language) const
	{
		// On the selected key with the grid; typing, on the name's last letter, where the next one
		// goes (user, 2026-12-01). An empty name: the middle of its line.
		const auto text = slots(language); // the action row's labels differ in width per language
		if(m_grid) return menu_perch(text, std::size_t(first_key_slot + m_selected));
		if(m_draft.empty()) return {500, draft_y()};
		return menu_perch(text, 1, true);
	}

	namespace
	{
		struct menu_layout { unsigned count, text, x, y, state, target_x, target_y, selected, butterfly_x, butterfly_y; };
		// Main menu: node 6 of Menu; pause: Fix's controller at 04/00 +0x13E64 (docs/formats/menu.md).
		constexpr menu_layout main_layout{21, 11, 12, 13, 14, 15, 16, 17, 53, 54};
		constexpr menu_layout pause_layout{17, 9, 10, 11, 12, 13, 14, 16, 46, 47};
		constexpr std::uint32_t site_text = 0x16A;
		constexpr int entry_step = 100;
	}

	std::pair<int, int> menu_perch(const screen_text& text, std::size_t slot, bool last_letter, int fallback_y)
	{
		if(slot >= screen_text::slot_count || !text.at(slot).used) return {500, fallback_y};
		const auto& s = text.at(slot);
		// Measured in the menu's own 1000 x 750 space (4:3, so no letterboxing): x then lines up
		// with the slot's y, which is already in that space. Any other size would scale x only.
		const auto bounds = screen_slot_rectangle(s, 1000, 750);
		if(bounds.width <= 0) return {500, int(s.y)};
		if(!last_letter) return {int(bounds.x + bounds.width / 2), int(s.y)};
		const float letter = float(screen_slot_metrics(s.display_size()).advance);
		return {int(bounds.x + bounds.width - std::min(letter, bounds.width) / 2), int(s.y)};
	}

	bool drop_site_entry(interpreter& vm, std::uint32_t controller, bool pause)
	{
		if(!controller) return false;
		const auto& l = pause ? pause_layout : main_layout;
		auto& m = vm.memory();
		const int count = vm.get_variable(controller, l.count).as_int();
		if(count < 2 || count > 8) return false;
		auto element = [&](unsigned variable, int i) -> std::uint32_t {
			const auto array = vm.get_variable(controller, variable);
			if(array.type != value_type::buffer || !m.contains(array.word(), 8) || i < 0 || i >= m.u8(array.word() + 4)) return 0;
			return array.word() + 8 + unsigned(i) * 4;
		};
		int site = -1;
		for(int i = 0; i < count && site < 0; ++i)
			if(const auto at = element(l.text, i); at && m.u32(at) == site_text) site = i;
		if(site < 0) return false;
		const auto state = element(l.state, site);
		if(!state) return false;
		if(m.read<std::int32_t>(state) != 0) {
			// The script has (re)built the menu: hide the entry and close the gap, once per build,
			// only over the script's own layout (entries a step apart).
			const auto first = element(l.y, 0);
			if(!first) return false;
			const int top = m.read<std::int32_t>(first);
			for(int i = 0; i < count; ++i) {
				const auto y = element(l.y, i);
				if(!y || m.read<std::int32_t>(y) != top + i * entry_step) return false;
			}
			m.write<std::int32_t>(state, 0);
			vm.screen_text().remove(std::size_t(site));
			// On the main menu (entry 0 is New Game, 0x166) with at least one save, leave `top`
			// (250) open for our Continue entry so all six rows sit evenly at 250..750.
			const auto first_text = element(l.text, 0);
			const bool has_continue = !pause && first_text && m.u32(first_text) == 0x166u
				&& !vm.save_folder.empty() && !save_order(vm.save_folder).empty();
			int row = 0;
			for(int i = 0; i < count; ++i) {
				if(i == site) continue;
				const int y = top + (has_continue ? entry_step : entry_step / 2) + row++ * entry_step;
				m.write<std::int32_t>(element(l.y, i), y);
				if(const auto target = element(l.target_y, i)) m.write<std::int32_t>(target, y);
				if(i < int(screen_text::slot_count) && vm.screen_text().at(std::size_t(i)).used)
					vm.screen_text().move(std::size_t(i), vm.screen_text().at(std::size_t(i)).x, float(y));
			}
			// The butterfly heads for the selected entry's new place.
			const int selected = vm.get_variable(controller, l.selected).as_int();
			if(const auto target = element(l.target_y, selected == site ? 0 : selected))
				vm.set_variable(controller, l.butterfly_y, value::integer(m.read<std::int32_t>(target)));
		}
		return vm.screen_text().at(0).used;
	}

	void show_menu_version(screen_text& text, bool show)
	{
		if(!show) { if(text.at(version_slot).used) text.remove(version_slot); return; }
		const std::string label = "OpenRayman " OPENRAYMAN_VERSION;
		constexpr float size = 8;
		const auto metrics = screen_slot_metrics(size);
		float width = 0;
		for(char ch : label) width += float(ch == ' ' ? metrics.space : metrics.advance);
		if(text.at(version_slot).used && text.at(version_slot).text == label) return;
		text.set(version_slot, 985 - width, 960, label, 160, size);
	}

	void install_menu_back_routing(interpreter& vm, input& keys, std::uint32_t controller)
	{
		auto previous = vm.on_input_condition;
		// The press that closes a failed Load's "can't be loaded" (behaviour 25) is the one the
		// main menu it switches to would read again on the same tick (a behaviour change restarts
		// the script, 0x469600) and take as New Game. Ours: it counts once, so the player lands on
		// the main menu (user, 2026-11-30).
		auto spent = std::make_shared<std::pair<std::uint32_t, std::uint32_t>>(0, 0); // action, clock
		vm.on_input_condition = [&vm, &keys, controller, previous, spent](std::uint32_t actor, unsigned condition, std::uint32_t action) -> std::optional<bool> {
			if(previous) if(auto result = previous(actor, condition, action)) return result;
			if(actor != controller || condition != 45 || !action) return std::nullopt;
			auto& m = vm.memory();
			const auto mind = m.u32(m.u32(m.u32(controller + 4) + 0xC));
			const auto list = m.u32(m.u32(m.u32(mind)));
			const auto current = m.u32(m.u32(mind + 4) + 8);
			const bool pressed = m.read<std::int32_t>(action + input_action::counter) == 1;
			// Only on the tick the error took it (the restart), so nothing carries over.
			if(pressed && current == list + 25 * 12) *spent = {action, vm.clock()};
			else if(pressed && *spent == std::pair{action, vm.clock()}) return false;
			if(action != keys.action(7) && action != keys.action(8)) return std::nullopt;
			bool page = false;
			for(unsigned i : {3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u, 12u, 13u, 14u})
				if(current == list + i * 12) { page = true; break; }
			if(!page || m.read<std::int32_t>(keys.action(7) + input_action::counter) != 1) return std::nullopt;
			return action == keys.action(8);
		};
	}

	bool pause_knowledge_open(interpreter& vm, std::uint32_t controller)
	{
		if(!controller) return false;
		auto& m = vm.memory();
		auto word = [&](std::uint32_t at) { return at && m.contains(at, 4) ? m.u32(at) : 0u; };
		auto field = [&](std::uint32_t base, std::uint32_t offset) { return base ? word(base + offset) : 0u; };
		const auto actor = field(controller, 4), brain = field(actor, 0xC), mind = word(brain), model = word(mind);
		if(!model) return false;
		const auto list = word(word(model));
		const auto normal = field(field(mind, 4), 8);
		return list && normal == list + 10 * 12;
	}

	void install_pause_input_routing(interpreter& vm, input& keys, std::uint32_t controller)
	{
		if(!controller) return;
		auto previous = vm.on_input_condition;
		// Fix's pause/F1 controller (04/00 +0x13E64) closes Knowledge of the World (behaviour 10)
		// on F1 pressed-this-frame (condition 45, action 23 = 06/00 +0xC9C) and returns through
		// behaviours 2 -> 0 -> 11 -> 1. Behaviour 11 only waits for Esc (action 7) and an unbound
		// action (action 48, 06/00 +0xEF4) to be released, not F1, so behaviour 1's F1-held rule
		// (condition 44, action 23) immediately re-triggers behaviour 12 while the closing key is
		// still down (card #38). Hold behaviour 11 on action 48 until action 23 is released.
		auto f1_closing = std::make_shared<bool>(false);
		// The press that closes a paused screen counts for the screen only. The controller resumes
		// the game in the middle of a tick, and Rayman thinks after it in the same tick, so he still
		// saw that press as new: B (the back button) made him jump and A or Space shoot (user,
		// 2026-12-23). Ours: the confirm, back, jump and shoot actions held when the game resumes
		// don't reach the others until they are let go. Moving stays live.
		struct resume_presses { bool was_paused = false; std::vector<std::uint32_t> spent; };
		auto resumed = std::make_shared<resume_presses>();
		vm.on_input_condition = [&vm, &keys, controller, previous, f1_closing, resumed](std::uint32_t actor, unsigned condition, std::uint32_t action) -> std::optional<bool> {
			const auto held = [&vm](std::uint32_t at) {
				return vm.memory().contains(at + input_action::counter, 4) ? vm.memory().read<std::int32_t>(at + input_action::counter) : -2;
			};
			// The tick after the release (-1) still counts, so letting go doesn't fire a charged shot.
			std::erase_if(resumed->spent, [&](std::uint32_t at) { return held(at) < -1; });
			if(vm.paused())
				resumed->was_paused = true;
			else if(resumed->was_paused)
			{
				resumed->was_paused = false;
				for(const std::size_t i : { 8u, 9u, 10u, 11u, 15u, 21u, 103u, 104u })
					if(const auto at = keys.action(i); at && held(at) > 0) resumed->spent.push_back(at);
			}
			if(previous) if(auto result = previous(actor, condition, action)) return result;
			if(actor != controller && std::ranges::find(resumed->spent, action) != resumed->spent.end())
				return condition == 46; // not held
			if(actor != controller || !action) return std::nullopt;
			auto& m = vm.memory();
			auto word = [&](std::uint32_t at) { return at && m.contains(at, 4) ? m.u32(at) : 0u; };
			auto field = [&](std::uint32_t base, std::uint32_t offset) { return base ? word(base + offset) : 0u; };
			const auto a = field(controller, 4), brain = field(a, 0xC), mind = word(brain), model = word(mind);
			const auto list = model ? word(word(model)) : 0u;
			const auto current = field(field(mind, 4), 8);
			if(!list || !current) return std::nullopt;
			const auto f1 = keys.action(23);
			if(!f1 || !m.contains(f1 + input_action::counter, 4)) return std::nullopt;
			const std::int32_t f1_counter = m.read<std::int32_t>(f1 + input_action::counter);
			if(f1_counter < 0) *f1_closing = false;
			if(current == list + 10 * 12 && condition == 45 && action == f1 && f1_counter == 1)
				*f1_closing = true;
			if(*f1_closing && f1_counter > 0)
			{
				if(current == list + 11 * 12 && condition == 46 && action == keys.action(48))
					return false;
				if(current == list + 1 * 12 && condition == 44 && action == f1)
					return false;
			}
			return std::nullopt;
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
		// 7: save-slot list; 10: load; 13/14: delete variants. Other
		// pages either have their own Back or cannot be left (first language choice).
		const bool page = current == list + 7 * 12 || current == list + 10 * 12 || current == list + 13 * 12 || current == list + 14 * 12;
		const bool ready = reflex == reflexes || reflex == reflexes + 6 * 12;
		const bool up = keys.key(0xC8) || keys.pad_axis(0, 5) < -16384;
		const bool down = keys.key(0xD0) || keys.pad_axis(0, 5) > 16384;
		const bool up_pressed = up && !up_down, down_pressed = down && !down_down;
		up_down = up; down_down = down;
		if(current != behaviour) {
			// Reflex 6 draws the Load list's paging pictures in slots 21/22. The
			// script clears them on Back, but not when Load succeeds or fails.
			if(behaviour == list + 10 * 12)
				vm.particles().take_screen_images(21, 22);
			selected = false; behaviour = current;
		}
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
		const auto texts_var = vm.get_variable(controller, 11);
		const bool main_menu_drawn = texts_var.type == value_type::buffer && m.contains(texts_var.word(), 12)
			&& m.u32(texts_var.word() + 8) == 0x166u;
		active = page && ready && !main_menu_drawn;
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
				int target = -1;
				for(int i = 0; i < vm.get_variable(controller, 21).as_int(); ++i)
					if(script_menu_entry(vm, controller, i, false)) { target = i; if(down_pressed) break; }
				if(target >= 0) select_script_menu_entry(vm, controller, target, false);
				vm.play_sound(menu_move_sound, 0, 119, -1); skip = true; hold_until_released = true;
			} else skip = true;
		} else if(up_pressed || down_pressed) {
			bool last = true, first = true;
			for(int i = 0; i < vm.get_variable(controller, 21).as_int(); ++i)
				if(script_menu_entry(vm, controller, i, false)) { if(i > row) last = false; if(i < row) first = false; }
			if((down_pressed && last) || (up_pressed && first)) {
				select(vm, controller, true); vm.play_sound(menu_move_sound, 0, 119, -1); skip = true; hold_until_released = true;
			}
		}
		vm.screen_text().set(slot, 500, 850.0f, "/C:" + ui_text(ui_key::back, vm.language), 255,
			vm.get_variable(controller, 2).as_float(), controller);
		vm.screen_text().set_field(slot, 7, selected ? 3.0f : 1.0f);
		vm.screen_text().set_field(slot, 1, selected ? 1.0f : 0.0f);
		return skip;
	}

	namespace
	{
		struct menu_controller_state
		{
			std::uint32_t list = 0;
			std::uint32_t reflexes = 0;
			std::uint32_t current = 0;
			std::uint32_t reflex = 0;
		};

		menu_controller_state read_menu_controller(interpreter& vm, std::uint32_t controller)
		{
			auto& m = vm.memory();
			auto word = [&](std::uint32_t at) { return at && m.contains(at, 4) ? m.u32(at) : 0u; };
			auto field = [&](std::uint32_t base, std::uint32_t offset) { return base ? word(base + offset) : 0u; };
			const auto actor = field(controller, 4), brain = field(actor, 0xC), mind = word(brain), model = word(mind);
			if(!model) return {};
			return {
				word(word(model)),
				word(field(model, 4)),
				field(field(mind, 4), 8),
				field(field(mind, 8), 8),
			};
		}

		// True as soon as the main menu's entries are visibly drawn on screen (including during
		// the 100 ms meta_action_0(var4) wait in behaviours 1, 3, 10 and 14 before they switch
		// to behaviour 11 / reflex 0, card #147), except while the confirmation overlay (behaviour 9)
		// leaves the entries behind it.
		bool main_menu_entries_with_saves(interpreter& vm, std::uint32_t controller, const menu_controller_state& st)
		{
			if(!st.list || !st.reflexes) return false;
			if(st.current == st.list + 9 * 12) return false;
			if(vm.get_variable(controller, 21).as_int() != 6) return false;
			auto& m = vm.memory();
			const auto texts = vm.get_variable(controller, 11);
			if(texts.type != value_type::buffer || !m.contains(texts.word(), 16)
				|| m.u32(texts.word() + 8) != 0x166u || m.u32(texts.word() + 12) != 0x167u)
				return false;
			if(!vm.screen_text().at(0).used || vm.screen_text().at(0).alpha == 0)
				return false;
			return !vm.save_folder.empty() && !save_order(vm.save_folder).empty();
		}

		// True once the main menu is actually accepting input in behaviour 11 / reflex 0.
		bool main_menu_interactive(const menu_controller_state& st)
		{
			return st.list && st.reflexes && st.current == st.list + 11 * 12 && st.reflex == st.reflexes;
		}
	}

	bool menu_continue_entry::sync(interpreter& vm, std::uint32_t controller)
	{
		if(!controller) return false;
		const auto st = read_menu_controller(vm, controller);
		const bool show = main_menu_entries_with_saves(vm, controller, st);
		const bool entered = st.current != behaviour;
		const std::uint32_t previous = behaviour;
		behaviour = st.current;
		if(!show)
		{
			active = false;
			selected = false;
			hold_until_released = false;
			if(vm.screen_text().at(slot).used) vm.screen_text().remove(slot);
			return false;
		}
		const bool became_active = !active;
		active = true;
		// Returning from Load/Delete draws the main menu before switching out of behaviour 10/14;
		// clear the sub-page's Back row immediately so it doesn't linger during meta_action_0(var4).
		if(vm.screen_text().at(menu_back_entry::slot).used)
			vm.screen_text().set_field(menu_back_entry::slot, 0, 0);
		const float y = vm.screen_text().at(0).used ? vm.screen_text().at(0).y - float(entry_step) : 250.0f;
		// Select Continue by default whenever the main menu opens fresh (var17 == 0 and not
		// returning from New Game's Back, which leaves the cursor on New Game).
		const bool from_name_back = previous == st.list + 8 * 12 || st.current == st.list + 8 * 12;
		if((entered || became_active) && vm.get_variable(controller, 17).as_int() == 0 && !from_name_back)
		{
			selected = true;
			vm.screen_text().set_field(0, 7, 1.0f);
			vm.screen_text().set_field(0, 1, 0.0f);
			vm.set_variable(controller, 53, value::integer(500));
			vm.set_variable(controller, 54, value::integer(int(y)));
		}
		vm.screen_text().set(slot, 500.0f, y, "/C:" + ui_text(ui_key::continue_game, vm.language), 255,
			vm.get_variable(controller, 2).as_float(), controller);
		vm.screen_text().set_field(slot, 7, selected ? 3.0f : 1.0f);
		vm.screen_text().set_field(slot, 1, selected ? 1.0f : 0.0f);
		return true;
	}

	bool menu_continue_entry::select(interpreter& vm, std::uint32_t controller, bool on)
	{
		if(!active || selected == on) return false;
		selected = on;
		const auto row = std::size_t(vm.get_variable(controller, 17).as_int());
		const auto marked = on ? std::size_t(slot) : row;
		if(row >= screen_text::slot_count || marked >= screen_text::slot_count) return false;
		vm.screen_text().set_field(row, 7, on ? 1.0f : 3.0f);
		vm.screen_text().set_field(row, 1, on ? 0.0f : 1.0f);
		vm.screen_text().set_field(slot, 7, on ? 3.0f : 1.0f);
		vm.screen_text().set_field(slot, 1, on ? 1.0f : 0.0f);
		vm.set_variable(controller, 53, value::integer(500));
		vm.set_variable(controller, 54, value::integer(int(vm.screen_text().at(marked).y)));
		return true;
	}

	bool menu_continue_entry::update(interpreter& vm, input& keys, std::uint32_t controller)
	{
		const bool up = keys.key(0xC8) || keys.pad_axis(0, 5) < -16384;
		const bool down = keys.key(0xD0) || keys.pad_axis(0, 5) > 16384;
		const bool confirm = keys.key(0x1C) || keys.key(0x9C) || keys.key(0x39) || keys.pad_button(0, 10);
		const bool up_pressed = up && !up_down;
		const bool down_pressed = down && !down_down;
		const bool confirm_pressed = confirm && !confirm_down;
		up_down = up;
		down_down = down;
		confirm_down = confirm;

		if(!sync(vm, controller)) return false;
		// While the previous behaviour is still finishing meta_action_0(var4) before switching
		// to behaviour 11 / reflex 0, keep Continue displayed without blocking the script tick.
		if(!main_menu_interactive(read_menu_controller(vm, controller))) return false;

		if(hold_until_released)
		{
			if(up || down) return true;
			hold_until_released = false;
		}

		const int row = vm.get_variable(controller, 17).as_int();
		if(selected)
		{
			if(confirm_pressed)
			{
				auto& m = vm.memory();
				const auto mind = m.u32(m.u32(m.u32(controller + 4) + 0xC));
				const auto list = m.u32(m.u32(m.u32(mind)));
				const auto reflexes = m.u32(m.u32(m.u32(mind) + 4));
				const auto normal = m.u32(mind + 4);
				const auto reflex = m.u32(mind + 8);
				const int count = vm.get_variable(controller, 21).as_int();
				selected = false;
				active = false;
				vm.screen_text().remove(slot);
				for(int i = 0; i < count && i < int(screen_text::slot_count); ++i)
					vm.screen_text().set_field(std::size_t(i), 0, 0);
				vm.play_sound(menu_confirm_sound, 0, 119, -1);
				vm.set_variable(controller, 53, value::integer(500));
				vm.set_variable(controller, 54, value::integer(500));
				vm.set_variable(controller, 24, value::integer(1));
				vm.set_variable(controller, 55, value::integer(3));
				const bool ok = vm.load_save_position && vm.load_save_position(1);
				vm.set_variable(controller, 33, value::integer(ok ? 1 : 0));
				if(ok)
				{
					if(vm.on_screen_text) vm.on_screen_text(controller, value::of(value_type::id, 0x184));
					if(normal) vm.change_behaviour(normal, list + 15 * 12, false);
					if(reflex) vm.change_behaviour(reflex, reflexes + 1 * 12, false);
					behaviour = list + 15 * 12;
				}
				else
				{
					const float size = vm.get_variable(controller, 2).as_float();
					const auto error_text = resolve_dialog_value(vm, value::of(value_type::id, 0x187)).value_or("");
					vm.screen_text().set(8, 100.0f, 400.0f, error_text, 255, size, controller);
					vm.screen_text().set_field(8, 2, 0);
					if(normal) vm.change_behaviour(normal, list + 25 * 12, false);
					if(reflex) vm.change_behaviour(reflex, reflexes + 1 * 12, false);
					behaviour = list + 25 * 12;
				}
				return true;
			}
			if(down_pressed)
			{
				int target = -1;
				for(int i = 0; i < vm.get_variable(controller, 21).as_int(); ++i)
					if(script_menu_entry(vm, controller, i, false)) { target = i; break; }
				if(target >= 0) vm.set_variable(controller, 17, value::integer(target));
				select(vm, controller, false);
				vm.play_sound(menu_move_sound, 0, 119, -1);
				hold_until_released = true;
			}
			return true;
		}
		if(up_pressed)
		{
			bool first = true;
			for(int i = 0; i < row; ++i)
				if(script_menu_entry(vm, controller, i, false)) { first = false; break; }
			if(first)
			{
				select(vm, controller, true);
				vm.play_sound(menu_move_sound, 0, 119, -1);
				hold_until_released = true;
				return true;
			}
		}
		return false;
	}
}
