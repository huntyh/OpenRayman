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
		void update(interpreter& vm, bool blocked);
		void reset() { m_prompt_until = 0; m_running = false; }
		bool prompting(std::uint64_t now) const { return now < m_prompt_until; }
		bool running() const { return m_running; }

	private:
		std::uint64_t m_prompt_until = 0;
		bool m_running = false;
		std::uint32_t m_last_confirm = 0;
		std::uint32_t m_murfy_behaviours = 0;
		std::vector<std::uint32_t> m_murfy_actors;
	};
}
