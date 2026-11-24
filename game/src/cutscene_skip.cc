// OpenRayman is free software under the GNU General Public License, version 3.
#include <openrayman/game/cutscene_skip.h>
#include <openrayman/game/dialog.h>
#include <openrayman/game/input.h>
#include <openrayman/game/interpreter.h>

#include <algorithm>

namespace openrayman::game
{
	namespace
	{
		std::uint32_t mind_of(interpreter& vm, std::uint32_t so)
		{
			const auto actor = vm.actor_of(so);
			const auto brain = actor ? vm.memory().u32(actor + 0xC) : 0;
			return brain ? vm.memory().u32(brain) : 0;
		}

		std::uint32_t normal_behaviour(interpreter& vm, std::uint32_t so)
		{
			const auto mind = mind_of(vm, so);
			const auto normal = mind ? vm.memory().u32(mind + 4) : 0;
			return normal ? vm.memory().u32(normal + 8) : 0;
		}

		constexpr unsigned behaviour_size = 12;
	}

	void cutscene_skip::bind(interpreter& vm, const input& keys, const level_files& files)
	{
		reset();
		const auto* scripts = files.name == "Learn_10" ? files.memory.find({0x0d, 1}) : nullptr;
		m_murfy_behaviours = scripts ? scripts->base + 0x22D74 : 0;
		m_murfy_actors.clear();
		if(m_murfy_behaviours)
			for(auto so : vm.actors())
			{
				const auto mind = mind_of(vm, so);
				const auto model = mind ? vm.memory().u32(mind) : 0;
				const auto list = model ? vm.memory().u32(model) : 0;
				if(list && vm.memory().u32(list) == m_murfy_behaviours)
					m_murfy_actors.push_back(so);
			}
		const auto space = keys.action(21);
		const auto first_choice_key = keys.action(2), last_choice_key = keys.action(9);
		const auto previous = vm.on_input_condition;
		vm.on_input_condition = [this, &vm, previous, space, first_choice_key, last_choice_key]
			(std::uint32_t actor, unsigned condition, std::uint32_t action) -> std::optional<bool>
		{
			if(m_running && action && (condition == 44 || condition == 45) &&
				(action == space || (action >= first_choice_key && action <= last_choice_key)))
			{
				const auto page = dialog_page_state(vm, actor);
				if(page != dialog_page::absent)
				{
					// Murfy's behaviour 3 reveals the page. Behaviour 10 consumes a fresh
					// Space press at rule 0d/01 +0x25990 and advances its numbered page.
					const auto behaviour = normal_behaviour(vm, actor);
					const bool revealing = behaviour == m_murfy_behaviours + 3 * behaviour_size;
					const bool waiting = behaviour == m_murfy_behaviours + 10 * behaviour_size;
					if(action == space && (revealing || waiting))
					{
						if(waiting && condition == 45 && page == dialog_page::ready &&
							vm.memory().u8(action + input_action::enabled) && vm.clock() != m_last_confirm)
						{
							m_last_confirm = vm.clock();
							return true;
						}
					}
					else reset();
				}
			}
			return previous ? previous(actor, condition, action) : std::nullopt;
		};
	}

	bool cutscene_skip::available(interpreter& vm) const
	{
		// Procedure 314 (0x46BD40 -> 0x404E70) covers the final letterboxed cues after Rayman unlocks.
		const auto& view = vm.world_view_bounds();
		if(view.top > 0 || view.bottom < 1000) return true;
		// Procedure 174 (0x4698A0): the scene directors set both the animation and brain locks.
		constexpr std::uint32_t scene_lock = 0x2000 | 0x10000;
		const auto actor = vm.actor_of(vm.main_actor());
		const auto& memory = vm.memory();
		const auto standard = actor ? memory.u32(actor + 4) : 0;
		if(standard && (memory.u32(standard + 0x24) & scene_lock) == scene_lock) return true;
		return std::ranges::any_of(m_murfy_actors, [&](auto murfy) {
			if(!vm.active(murfy)) return false;
			const auto behaviour = normal_behaviour(vm, murfy);
			return (behaviour == m_murfy_behaviours + 3 * behaviour_size || behaviour == m_murfy_behaviours + 10 * behaviour_size) &&
				!vm.get_variable(vm.main_actor(), 16).as_int();
		});
	}

	void cutscene_skip::press(std::uint64_t now)
	{
		if(m_running || prompting(now))
		{
			m_running = !m_running;
			m_prompt_until = 0;
			m_last_confirm = 0;
		}
		else m_prompt_until = now + 3000;
	}

	void cutscene_skip::hold(bool down, std::uint64_t now)
	{
		if(!down) { m_hold_start = 0; m_hold_used = false; return; }
		if(m_hold_used) return;
		if(m_running) { m_running = false; m_hold_used = true; return; }
		if(!m_hold_start) m_hold_start = now;
		m_prompt_until = now + 3000;
		if(now - m_hold_start >= hold_ms)
		{
			m_running = true; m_hold_used = true;
			m_prompt_until = 0; m_hold_start = 0; m_last_confirm = 0;
		}
	}

	float cutscene_skip::hold_progress(std::uint64_t now) const
	{
		return m_hold_start ? std::min(1.0f, float(now - m_hold_start) / float(hold_ms)) : 0.0f;
	}

	void cutscene_skip::update(interpreter& vm, bool blocked)
	{
		if((m_running || m_prompt_until) &&
			(blocked || vm.paused() || vm.quit_requested || !vm.level_request.empty() || !available(vm)))
			reset();
	}
}
