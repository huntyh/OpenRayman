// OpenRayman is free software under the GNU General Public License, version 3.
#pragma once

#include <cstdint>
#include <vector>

namespace openrayman { struct level_files; }

namespace openrayman::game
{
	class interpreter;
	class input;

	class cutscene_skip
	{
	public:
		static constexpr int ticks_per_batch = 32;
		void bind(interpreter& vm, const input& keys, const level_files& files);
		bool available(interpreter& vm) const;
		void press(std::uint64_t now);
		// Enter or the pad's A, fed every frame while a cutscene can be skipped: held for
		// hold_ms it starts the skip, a fresh press stops one (user, 2026-11-25).
		static constexpr std::uint64_t hold_ms = 1500;
		void hold(bool down, std::uint64_t now);
		float hold_progress(std::uint64_t now) const;
		void update(interpreter& vm, bool blocked);
		void reset() { m_prompt_until = 0; m_running = false; m_hold_start = 0; m_hold_used = true; }
		bool prompting(std::uint64_t now) const { return now < m_prompt_until; }
		bool running() const { return m_running; }

	private:
		std::uint64_t m_prompt_until = 0;
		bool m_running = false;
		std::uint64_t m_hold_start = 0;
		bool m_hold_used = false; // this press already started or stopped a skip: wait for release
		std::uint32_t m_last_confirm = 0;
		std::uint32_t m_murfy_behaviours = 0;
		std::vector<std::uint32_t> m_murfy_actors;
	};
}
