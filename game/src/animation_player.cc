#include <cmath>
#include <openrayman/game/animation_player.h>
#include <openrayman/game/profiler.h>
#include <openrayman/animation.h>
#include <openrayman/error.h>

#include <array>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <format>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace openrayman::game
{
	void select_zone_groups(live_memory& m, std::uint32_t actor)
	{
		if(!actor || !m.contains(actor, 0x18))
			return;
		std::uint32_t data = m.u32(actor);
		std::uint32_t set = m.u32(actor + 0x14);
		if(!data || !set || !m.contains(data, 0x18) || !m.contains(set, 0x30))
			return;
		std::uint32_t family = m.u32(data + 0x14);
		if(!family || !m.contains(family, 0x14))
			return;
		std::uint32_t current = m.u32(data + data_3d::current_state);
		std::uint32_t state = m.u32(family + 0x10);
		std::uint32_t ordinal = 0;
		while(state && state != current && m.contains(state, 4) && ordinal < 65535)
		{
			state = m.u32(state);
			ordinal++;
		}
		// 0x40C9F0 indexes each collection by the state's position in the family list.
		constexpr std::uint32_t collections[] = { 0x10, 0x18, 0x14, 0x1C };
		constexpr std::uint32_t selected[] = { 0x20, 0x2C, 0x24, 0x28 };
		for(int kind = 0; kind < 4; kind++)
		{
			std::uint32_t collection = m.u32(set + collections[kind]);
			std::uint32_t entry = collection && m.contains(collection, 4) ? m.u32(collection) : 0;
			for(std::uint32_t i = 0; entry && i < ordinal && m.contains(entry, 4); i++)
				entry = m.u32(entry);
			std::uint32_t group = entry && m.contains(entry, 8) ? m.u32(entry + 4) : 0;
			m.write<std::uint32_t>(set + selected[kind], group);
		}
	}

	namespace
	{
		// A transition: next, target state, state to play on the way (0x4199B0, 0x42DE30, 0x4194B0).
		constexpr std::uint32_t transition_next = 0x00, transition_target = 0x04, transition_via = 0x08;
		// u8: 1 = the state on the way starts where the old animation was, in proportion (0x415210,
		// used at 0x40FB5A).
		constexpr std::uint32_t transition_keeps_place = 0x0C;
		// The animation reference: u16 frame count, u8 the animation's own speed (the engine does not
		// play by it: the state's rate does, see docs/formats/animation.md), events and their count.
		constexpr std::uint32_t reference_frames = 0x00, reference_events = 0x04, reference_event_count = 0x1A;
		// An event (12 bytes): descriptor, u16 frame at +6, u16 part at +8. Its descriptor: u32 id,
		// u8 type at +4, u8 start gate at +6 (0xFF: never from the playhead).
		constexpr std::uint32_t event_size = 12, event_frame = 6, event_part = 8;
		constexpr std::uint32_t descriptor_type = 4, descriptor_start_gate = 6, descriptor_rearm_gate = 7;
		constexpr std::uint8_t event_marker = 3; // type 3, ids 6..13: arm marker id - 6 (0x41AFB0)
		constexpr std::uint8_t event_sound_type = 0; // type 0: play the sound event at +0

		// Each actor's countdown per event of its current state's animation (the exe keeps them in an
		// array at 3D data +0x78, 0x41A930), keyed by the 3D data. They are loaded from each event's
		// descriptor +6 (start gate) when a state starts and live on across the animation's loops.
		std::unordered_map<std::uint32_t, std::vector<std::uint8_t>>& event_gates()
		{
			static std::unordered_map<std::uint32_t, std::vector<std::uint8_t>> gates;
			return gates;
		}

		// Sounds a state change set off (leaving_events), played at the actor's next animation update,
		// which has the sound queue at hand.
		std::unordered_map<std::uint32_t, std::vector<std::uint32_t>>& leaving_sounds()
		{
			static std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> sounds;
			return sounds;
		}

		// 0x41AA20: leaving a state fires its animation's events gated 0xFF (never from the frames)
		// unless the new state's animation starts with the same event among its own 0xFF ones (the
		// exe compares only that leading run). Looping sounds stop this way: Rayman's helicopter
		// carries the stop for its whirr.
		void leaving_events(live_memory& m, std::uint32_t data, std::uint32_t from, std::uint32_t to)
		{
			auto events_of = [&](std::uint32_t state, std::uint8_t& count) {
				std::uint32_t reference = state ? m.u32(state + state::animation) : 0;
				std::uint32_t events = reference ? m.u32(reference + reference_events) : 0;
				count = events ? m.u8(reference + reference_event_count) : 0;
				return events;
			};
			std::uint8_t old_count = 0, new_count = 0;
			std::uint32_t old_events = events_of(from, old_count);
			std::uint32_t new_events = events_of(to, new_count);
			for(std::uint8_t i = 0; i < old_count; i++)
			{
				std::uint32_t descriptor = m.u32(old_events + i * event_size);
				if(!descriptor || m.u8(descriptor + descriptor_start_gate) != 0xFF)
					continue;
				bool kept = false;
				for(std::uint8_t k = 0; k < new_count && !kept; k++)
				{
					std::uint32_t other = m.u32(new_events + k * event_size);
					if(!other || m.u8(other + descriptor_start_gate) != 0xFF)
						break;
					kept = m.u32(other) == m.u32(descriptor);
				}
				if(!kept && m.u8(descriptor + descriptor_type) == event_sound_type && m.u32(descriptor))
					leaving_sounds()[data].push_back(m.u32(descriptor));
			}
		}

		void load_event_gates(live_memory& m, std::uint32_t data, std::uint32_t s)
		{
			std::uint32_t reference = s ? m.u32(s + state::animation) : 0;
			std::uint32_t events = reference ? m.u32(reference + reference_events) : 0;
			std::uint8_t count = events ? m.u8(reference + reference_event_count) : 0;
			std::vector<std::uint8_t>& gates = event_gates()[data];
			gates.assign(count, 0);
			for(std::uint8_t i = 0; i < count; i++)
				if(std::uint32_t descriptor = m.u32(events + i * event_size))
					gates[i] = m.u8(descriptor + descriptor_start_gate);
		}

		// 0x41ACB0 / 0x41AE80: whether an event fires this pass. A countdown of 0 fires and reloads
		// from the descriptor's +7 (rearm gate); 1..254 skip and count down; 0xFF never fires from
		// the frames. Rayman's panting in his run (gates 4, 5) first comes on the 5th pass, then
		// every 6th.
		bool event_fires(live_memory& m, std::uint32_t data, std::uint8_t i, std::uint32_t descriptor)
		{
			// An animation that was already playing when the level loaded (no state start here)
			// takes its countdowns from the descriptors the first time; left at 0 they fired the
			// big-nosed fliers' 0xFF-gated stop at the end of every pass and silenced their buzz.
			if(!event_gates().contains(data))
				load_event_gates(m, data, m.u32(data + data_3d::current_state));
			std::vector<std::uint8_t>& gates = event_gates()[data];
			if(i >= gates.size())
				gates.resize(i + 1u, 0);
			std::uint8_t& gate = gates[i];
			if(gate == 0xFF)
				return false;
			if(gate > 0)
			{
				gate--;
				return false;
			}
			gate = m.u8(descriptor + descriptor_rearm_gate);
			return true;
		}

		// Plays the events of the current state's animation from the cursor (3D data +0x77) up to
		// `frame`, all of them with `to_end` (0x41ACB0, 0x41AE80): markers, and sounds (type 0, their
		// descriptor's +0 is the event the .snd files wrote), each when its gate lets it.
		void play_events(live_memory& m, std::uint32_t data, std::uint32_t frame, bool to_end, const part_point& point, const event_sound& sound)
		{
			std::uint32_t s = m.u32(data + data_3d::current_state);
			std::uint32_t reference = s ? m.u32(s + state::animation) : 0;
			std::uint32_t events = reference ? m.u32(reference + reference_events) : 0;
			if(!events)
				return;
			std::uint8_t count = m.u8(reference + reference_event_count);
			std::uint8_t i = m.u8(data + data_3d::event_cursor);
			for(; i < count; i++)
			{
				std::uint32_t e = events + i * event_size;
				if(!to_end && m.read<std::uint16_t>(e + event_frame) > frame)
					break;
				std::uint32_t descriptor = m.u32(e);
				if(!descriptor || !event_fires(m, data, i, descriptor))
					continue;
				if(m.u8(descriptor + descriptor_type) == event_sound_type)
				{
					if(sound && m.u32(descriptor))
						sound(m.u32(descriptor));
					continue;
				}
				if(m.u8(descriptor + descriptor_type) != event_marker)
					continue;
				std::uint32_t id = m.u32(descriptor);
				if(id < 6 || id > 13)
					continue;
				// 0x4189C0: the bit, and the point it came with: the world position of the event's
				// part (+8, an index into the parts, one per channel), posed at the event's frame.
				// Rayman's shoot animation arms marker 0 from his hand (part 11).
				m.write<std::uint8_t>(data + data_3d::markers, std::uint8_t(m.u8(data + data_3d::markers) | 1u << (id - 6)));
				std::array<float, 3> at = point ? point(reference, m.read<std::uint16_t>(e + event_frame), m.read<std::uint16_t>(e + event_part)) : std::array<float, 3>{};
				for(int k = 0; k < 3; k++)
					m.write<float>(data + data_3d::marker_point + std::uint32_t(k) * 4, at[std::size_t(k)]);
			}
			m.write<std::uint8_t>(data + data_3d::event_cursor, to_end ? 0 : i);
		}

		std::uint16_t frame_count(const live_memory& m, std::uint32_t s)
		{
			std::uint32_t reference = s ? m.u32(s + state::animation) : 0;
			return reference ? m.read<std::uint16_t>(reference + reference_frames) : 0;
		}

		// The frames per second the animation plays at (3D data +0xE0). Every state the game starts
		// takes its own rate there (0x40EC23 reads state +0x29, 0x418790 stores it; 0x40FD30 and
		// 0x40FE70 do the same); our memory image is the level's saved one, where the 3D data
		// constructor's 0 (0x418213) still stands, so the first use takes the state's rate.
		std::uint8_t rate_of(live_memory& m, std::uint32_t data, std::uint32_t s)
		{
			std::uint8_t rate = m.u8(data + data_3d::playback_rate);
			if(!rate && s)
				m.write<std::uint8_t>(data + data_3d::playback_rate, rate = m.u8(s + state::rate));
			return rate;
		}

		// `at` is the frame it starts on (0 unless a transition keeps the place); `quiet` is
		// procedure 75's number (0x40E9E0's third argument).
		void start(live_memory& m, std::uint32_t data, std::uint32_t s, std::uint32_t actor, std::uint16_t at = 0, std::uint32_t elapsed = 0, bool quiet = false)
		{
			if(std::uint32_t from = m.u32(data + data_3d::current_state); from && from != s)
				leaving_events(m, data, from, s);
			m.write<std::uint32_t>(data + data_3d::current_state, s);
			select_zone_groups(m, actor);
			m.write<std::uint32_t>(data + data_3d::next_state, s);
			m.write<std::uint8_t>(data + data_3d::playback_rate, m.u8(s + state::rate));
			// How many more times it plays before moving on (0x40ED75; counted down at 0x40EA4F).
			m.write<std::uint8_t>(data + data_3d::loops, m.u8(s + state::repeats));
			m.write<std::uint16_t>(data + data_3d::frame, at);
			m.write<std::uint32_t>(data + data_3d::elapsed, elapsed);
			m.write<std::uint8_t>(data + data_3d::changed, 0);
			m.write<std::uint8_t>(data + data_3d::finished, 0);
			m.write<std::uint8_t>(data + data_3d::reached_end, 0);
			m.write<std::uint8_t>(data + data_3d::event_cursor, 0);
			load_event_gates(m, data, s);
			if(!at && !quiet)
				return;
			std::uint32_t reference = m.u32(s + state::animation);
			std::uint32_t events = reference ? m.u32(reference + reference_events) : 0;
			std::uint8_t count = events ? m.u8(reference + reference_event_count) : 0;
			std::vector<std::uint8_t>& gates = event_gates()[data];
			std::uint8_t i = 0;
			for(; i < count && i < gates.size(); i++)
			{
				std::uint32_t e = events + i * event_size;
				std::uint16_t frame = m.read<std::uint16_t>(e + event_frame);
				if(!quiet)
				{
					// 0x41A930: starting further in, the events before that frame are passed over.
					if(frame >= at)
						break;
					continue;
				}
				// 0x40EC2E: a quiet start gives each sound event up to the start frame a countdown
				// (its own start gate, at least 1), so it stays silent this pass; markers still arm.
				if(frame > at)
					break;
				std::uint32_t descriptor = m.u32(e);
				if(descriptor && m.u8(descriptor + descriptor_type) == event_sound_type && !gates[i])
					gates[i] = 1;
			}
			if(!quiet)
				m.write<std::uint8_t>(data + data_3d::event_cursor, i);
		}

		// The motion the animation's frames carry, for the dynamics (base +0x54, 0x412060 via
		// 0x40FF90): each frame record names a vector (u16 +2, 0xFFFF none) in the bank. The frames
		// played this tick (after `before` up to the current one; only the current one when it
		// didn't advance or the state changed) are averaged and times the rate: units per second in
		// the actor's own axes. Rayman's ledge climb moves him up and onto the ledge with it.
		void animation_motion(live_memory& m, const animation_bank& bank, std::uint32_t actor, std::uint32_t data, std::uint32_t state_before, int before)
		{
			std::uint32_t dynamics = m.u32(actor + 8);
			std::uint32_t b = dynamics && m.contains(dynamics, 4) ? m.u32(dynamics) : 0;
			if(!b || !m.contains(b, 0x60))
				return;
			std::array<float, 3> sum{};
			std::uint32_t s = m.u32(data + data_3d::current_state);
			std::uint32_t reference = s ? m.u32(s + state::animation) : 0;
			std::uint16_t index = reference ? m.read<std::uint16_t>(reference + 0x18) : 0xFFFF;
			if(index < bank.animations.size())
			{
				const animation& a = bank.animations[index];
				int now = m.read<std::uint16_t>(data + data_3d::frame);
				int from = s == state_before && before < now ? before + 1 : now;
				int count = 0;
				for(int f = from; f <= now; f++, count++)
				{
					std::size_t at = std::size_t(a.start_frames) + std::size_t(f);
					if(f >= a.frames || at >= bank.frames.size())
						continue;
					std::uint16_t v = bank.frames[at].vector;
					if(v != 0xFFFF && v < bank.vectors.size())
						for(int i = 0; i < 3; i++)
							sum[std::size_t(i)] += bank.vectors[v][std::size_t(i)];
				}
				float rate = m.u8(data + data_3d::playback_rate);
				for(float& c : sum)
					c = count ? c / float(count) * rate : 0;
			}
			for(int i = 0; i < 3; i++)
				m.write<float>(b + 0x54 + std::uint32_t(i) * 4, sum[std::size_t(i)]);
		}
	}

	bool change_state(live_memory& m, std::uint32_t data, std::uint32_t target, bool again, std::uint32_t clock, bool direct, std::uint32_t actor, bool quiet)
	{
		std::uint32_t current = m.u32(data + data_3d::current_state);
		if(!target || (target == m.u32(data + data_3d::requested_state) && !again))
			return true;
		// The game would take any number; here a script handing over something that isn't a state
		// (often a handler we don't have yet, reading 0 or a stray number) stops at the script.
		if(!m.contains(target, state::after + 4))
			throw format_error(std::format("0x{:X} is not a state", target));
		std::uint32_t play = target;
		std::uint16_t at = 0;
		std::uint32_t elapsed = 0;
		if(!direct && current)
		{
			std::uint32_t via = 0;
			for(std::uint32_t t = m.u32(current + state::transitions); t; t = m.u32(t + transition_next))
			{
				if(m.u32(t + transition_target) == target)
				{
					via = m.u32(t + transition_via);
					// 0x40FB5A: a transition marked so carries the place over: the frame and the time
					// into the animation, both times new length / old length. Rayman's standing throw
					// hands over to the running one this way when he starts to move mid-throw.
					std::uint16_t old_frames = frame_count(m, current), new_frames = via ? frame_count(m, via) : 0;
					if(m.u8(t + transition_keeps_place) == 1 && old_frames && new_frames)
					{
						at = std::uint16_t(std::min<std::uint32_t>(std::uint32_t(m.read<std::uint16_t>(data + data_3d::frame)) * new_frames / old_frames, new_frames - 1u));
						elapsed = std::uint32_t(std::uint64_t(m.u32(data + data_3d::elapsed)) * new_frames / old_frames);
					}
					break;
				}
			}
			if(via)
				play = via;
			else
			{
				std::uint32_t count = m.u32(current + state::forbidden_count);
				std::uint32_t f = m.u32(current + state::forbidden);
				for(std::uint32_t i = 0; f && i < count; i++, f = m.u32(f))
					if(m.u32(f + 4) == target)
						return false;
				if(m.u8(current + state::transitions_only) == 1)
					return false;
			}
		}
		m.write<std::uint32_t>(data + data_3d::previous_state, current);
		m.write<std::uint32_t>(data + data_3d::requested_state, target);
		m.write<std::uint32_t>(data + data_3d::changed_at, clock);
		start(m, data, play, actor, at, elapsed, quiet);
		return true;
	}

	void forget_animation_events(std::uint32_t data)
	{
		event_gates().erase(data);
		leaving_sounds().erase(data);
	}

	void rearm_animation_events(const live_memory& m, std::uint32_t actor)
	{
		if(const std::uint32_t data = actor && m.contains(actor, 4) ? m.u32(actor) : 0)
			event_gates().erase(data);
	}

	std::size_t install_level_events(live_memory& m, const animation_bank& bank)
	{
		// A new level: no countdowns or leaving sounds carry over (the addresses repeat on a reload).
		event_gates().clear();
		leaving_sounds().clear();
		if(!bank.events_at)
			return 0;
		std::size_t written = 0;
		for(std::size_t i = 0; i < bank.level_events.size(); i++)
		{
			std::uint32_t at = bank.events_at->address() + std::uint32_t(bank.fix_events + i) * event_size;
			if(!m.contains(at, event_size))
				break;
			const animation_bank::level_event& e = bank.level_events[i];
			m.write<std::uint32_t>(at, e.descriptor);
			std::memcpy(m.span(at + 4, 8).data(), e.rest.data(), 8);
			written++;
		}
		return written;
	}

	void play_animation(live_memory& m, std::uint32_t data, std::uint32_t ms, const part_point& point, std::uint32_t actor, const event_sound& sound)
	{
		if(auto left = leaving_sounds().find(data); left != leaving_sounds().end())
		{
			if(sound)
				for(std::uint32_t event : left->second)
					sound(event);
			leaving_sounds().erase(left);
		}
		std::uint32_t s = m.u32(data + data_3d::current_state);
		std::uint32_t reference = s ? m.u32(s + state::animation) : 0;
		if(!reference)
			return;
		// 0x40E82A: a playback rate of 0 freezes the animation - its frame and marker bits stay.
		std::uint8_t rate = rate_of(m, data, s);
		if(!rate)
			return;
		// A state that played out with no passes left and nothing after it holds its last frame:
		// the exe sets +0x8E then (0x40E800) and stops updating the animation until a state starts
		// (0x40A5C0, 0x40FD30). Looping it showed the first frame of Rayman's ledge climb, the
		// hanging pose, for the ticks before his script moved on.
		if(m.u8(data + data_3d::finished) && !m.u32(s + state::after) && !m.u8(data + data_3d::loops))
			return;
		// Markers last one tick (0x40E841). "Ran out" (+0x8F) is recomputed every tick (0x40EF1B):
		// set while the last frame holds, for one tick, before the next pass or state starts.
		m.write<std::uint8_t>(data + data_3d::markers, 0);
		bool held_end = m.u8(data + data_3d::reached_end) != 0;
		m.write<std::uint8_t>(data + data_3d::reached_end, 0);
		std::uint16_t frames = frame_count(m, s);
		std::uint32_t elapsed = m.u32(data + data_3d::elapsed) + ms;
		// The frame the game shows is (clock 3D data +0xBC difference) x rate / 1000 (0x40E8E3);
		// here +0xC0 counts the same difference up, so the frame is the same without the phase.
		std::uint32_t frame = elapsed * rate / 1000;
		if(frames && frame >= frames)
		{
			if(!held_end)
			{
				// The tick it runs out: the rest of this pass's events, and the last frame holds so
				// the scripts see condition 106 with this state still current (0x40E800, 0x40E945).
				// Moving on at once let the next state's first tick look finished: Rayman's hand
				// return after a throw was cut after one tick.
				play_events(m, data, 0, true, point, sound);
				m.write<std::uint8_t>(data + data_3d::finished, 1);
				m.write<std::uint8_t>(data + data_3d::reached_end, 1);
				m.write<std::uint32_t>(data + data_3d::elapsed, elapsed);
				m.write<std::uint16_t>(data + data_3d::frame, std::uint16_t(frames - 1));
				return;
			}
			// The tick after: the next pass or the next state.
			std::uint8_t loops = m.u8(data + data_3d::loops);
			std::uint32_t after = m.u32(s + state::after);
			if(loops)
				m.write<std::uint8_t>(data + data_3d::loops, std::uint8_t(loops - 1));
			else if(after && after != s)
			{
				start(m, data, after, actor);
				play_events(m, data, 0, false, point, sound);
				return;
			}
			else if(after == s)
				// 0x40E9E0: a state that follows itself starts over, its passes counted again.
				m.write<std::uint8_t>(data + data_3d::loops, m.u8(s + state::repeats));
			// Another pass starts: our +0x8E marked the end of the one before (for conditions 77 and
			// 106); left set, the check at the top froze the last pass on its first frame once no pass
			// was left (0x40E9E0 clears it whenever a pass or state starts).
			m.write<std::uint8_t>(data + data_3d::finished, 0);
			// Loop: keep the time past the end.
			std::uint32_t length = std::uint32_t(frames) * 1000 / rate;
			elapsed = length ? elapsed % length : 0;
			frame = elapsed * rate / 1000;
		}
		m.write<std::uint32_t>(data + data_3d::elapsed, elapsed);
		m.write<std::uint16_t>(data + data_3d::frame, std::uint16_t(frame));
		play_events(m, data, frame, false, point, sound);
	}

	void seek_animation(live_memory& m, std::uint32_t data, std::int32_t frame)
	{
		const auto s = m.u32(data + data_3d::current_state);
		const auto count = frame_count(m, s);
		if(!count) return;
		if(frame == -32768) frame = std::rand() % count;
		frame = std::clamp(frame, 0, int(count) - 1);
		const auto rate = rate_of(m, data, s);
		m.write<std::uint16_t>(data + data_3d::frame, std::uint16_t(frame));
		m.write<std::uint32_t>(data + data_3d::elapsed, rate ? std::uint32_t(frame) * 1000 / rate : 0);
		m.write<std::uint8_t>(data + data_3d::finished, 0);
		m.write<std::uint8_t>(data + data_3d::reached_end, 0);
		// 0x40FD30 sets the last event frame (+0xC8) to frame - 1: the events before the new frame are
		// passed over, not fired (walking them counted their sound gates down and armed their markers
		// with no point). The ones at the frame fire on the next update.
		std::uint8_t cursor = 0;
		const std::uint32_t reference = s ? m.u32(s + state::animation) : 0;
		if(const std::uint32_t events = reference ? m.u32(reference + reference_events) : 0)
			for(const std::uint8_t total = m.u8(reference + reference_event_count);
				cursor < total && m.read<std::uint16_t>(events + cursor * event_size + event_frame) < std::uint32_t(frame); ++cursor) {}
		m.write<std::uint8_t>(data + data_3d::event_cursor, cursor);
	}

	void set_playback_rate(live_memory& m, std::uint32_t data, std::uint8_t rate)
	{
		// 0x418790: with a new rate above 1 the clock (+0xBC in the game, the time into the animation
		// here) is re-based by old / new, so the frame stays where it is; a rate of 1 or less only
		// gets stored.
		std::uint8_t old = rate_of(m, data, m.u32(data + data_3d::current_state));
		if(rate > 1)
			m.write<std::uint32_t>(data + data_3d::elapsed,
				std::uint32_t(std::uint64_t(m.u32(data + data_3d::elapsed)) * old / rate));
		m.write<std::uint8_t>(data + data_3d::playback_rate, rate);
	}
}

namespace openrayman::game
{
	std::optional<affine> global_placement(const live_memory& m, std::uint32_t super_object)
	{
		if(!super_object || !m.contains(super_object + 0x24, 4))
			return std::nullopt;
		std::uint32_t at = m.u32(super_object + 0x24);
		if(!at || !m.contains(at, 0x58))
			return std::nullopt;
		transform t;
		t.type = m.u32(at);
		for(int i = 0; i < 3; i++)
			t.position[std::size_t(i)] = m.f32(at + 4 + std::uint32_t(i) * 4);
		for(int i = 0; i < 9; i++)
		{
			t.rotation[std::size_t(i)] = m.f32(at + 0x10 + std::uint32_t(i) * 4);
			t.matrix[std::size_t(i)] = m.f32(at + 0x34 + std::uint32_t(i) * 4);
		}
		return affine::from(t);
	}

	void set_global_placement(live_memory& m, std::uint32_t super_object, const affine& a)
	{
		if(!super_object || !m.contains(super_object + 0x24, 4))
			return;
		std::uint32_t at = m.u32(super_object + 0x24);
		if(!at || !m.contains(at, 0x58))
			return;
		m.write<std::uint32_t>(at, 4);
		for(int r = 0; r < 3; r++)
			m.write<float>(at + 4 + std::uint32_t(r) * 4, a.m[r][3]);
		for(int c = 0; c < 3; c++)
		{
			// Stored transposed (the game multiplies row vectors). The drawn copy (+0x34) takes
			// rotation and scale together. The rotation copy (+0x10) takes the direction only,
			// unit length: procedures that turn the actor (set_axes) keep the scale in the old
			// rotation's basis, so a scaled rotation copy made the scale vanish at the first
			// turn (Jail_20's fan, node 30, grew from 0.3 to 1 when its wake region was entered
			// and reset it, card 160).
			const float length = std::sqrt(a.m[0][c] * a.m[0][c] + a.m[1][c] * a.m[1][c] + a.m[2][c] * a.m[2][c]);
			const float unit = length > 1e-6f ? 1.0f / length : 1.0f;
			for(int r = 0; r < 3; r++)
			{
				m.write<float>(at + 0x10 + std::uint32_t(c * 3 + r) * 4, a.m[r][c] * unit);
				m.write<float>(at + 0x34 + std::uint32_t(c * 3 + r) * 4, a.m[r][c]);
			}
		}
	}

	void step(interpreter& vm, std::span<const std::uint32_t> super_objects, const step_error& on_error)
	{
		profiler::add(profiler::counter::ticks);
		if(vm.restart_requested) vm.restart_level();
		vm.camera_motion().cut_this_tick = false;
		vm.next_tick();
		vm.particles().begin_tick();
		live_memory& m = vm.memory();
		// Cameras (actors with a camera object, actor +0x10) think after everyone else, so what
		// other actors ask of them this frame (the portal naming itself the target) is in place
		// when the camera commits.
		auto is_camera = [&](std::uint32_t self) {
			std::uint32_t actor = vm.actor_of(self);
			return actor && m.contains(actor + 0x10, 4) && m.u32(actor + 0x10) != 0;
		};
		auto think = [&](std::uint32_t self) {
			if(vm.on_update) vm.on_update(self);
			// 0x40A5C0 stamps an active actor before its brain/animation/mechanics update.
			std::uint32_t actor = vm.actor_of(self);
			std::uint32_t standard = actor ? m.u32(actor + 4) : 0;
			if(standard)
				m.write(standard + 0x18, vm.frame_number());
			profiler::working_on.store(self, std::memory_order_relaxed);
			profiler::scope timed(profiler::zone::brains);
			profiler::add(profiler::counter::actors);
			struct cost
			{
				interpreter& vm; std::uint32_t self;
				std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
				~cost() { if(vm.think_costs) (*vm.think_costs)[self] += (std::chrono::steady_clock::now() - start).count(); }
			} measured{ vm, self };
			if(!on_error)
			{
				vm.think(self);
				return;
			}
			try
			{
				vm.think(self);
			}
			catch(const std::exception& e)
			{
				on_error(self, e);
			}
		};
		// Each actor thinks and then moves before the next one (0x412230: brain 0x4120D0, then
		// mechanics 0x412150), so the camera solves for where Rayman is this tick, not the last.
		// Procedure 91 (0x45C1A0) can unstamp an actor so it runs again later in the same tick
		// (Rayman's behaviour 7 waits for his grapple shot to finish first); 0x40E800 computes the
		// animation frame from the unchanged frame clock, so a rerun must not advance the animation
		// a second time.
		std::unordered_set<std::uint32_t> animated;
		auto advance = [&](std::uint32_t self) {
			std::uint32_t actor = vm.actor_of(self);
			std::uint32_t data = actor ? m.u32(actor) : 0;
			// Custom bit 14 (0x2000) freezes the animation of an actor whose super object has
			// children (0x40A5C0; the exe hangs each part's super object under the actor, so any actor
			// with a body), unless bit 24 (0x800000) asks for it anyway. Scripts set it next to
			// procedure 312 to put actors away: the end-of-level Rayman (Learn_10 node 2) would
			// otherwise call "Hey!" from his hiding place through his animation's sound events.
			std::uint32_t standard = actor ? m.u32(actor + 0x04) : 0;
			std::uint32_t custom = standard ? m.u32(standard + 0x24) : 0;
			// The same pass also stops the animation of an actor out of view (0x800) that thinks only in
			// view (0x1000) or carries bit 0 (0x1), and of one with bit 18 (0x40000) whose standard
			// block flags it at +0x29 (0x80): the Menu's three Globox kids sleep out of view there and
			// stay silent in the real game, where ours squeaked all the time (card 104).
			const bool far_frozen = (custom & 0x40000) && standard && (m.u8(standard + 0x29) & 0x80);
			const bool other_frozen = (custom & 0x2000) || ((custom & 0x800) && (custom & 0x1001) && !vm.far_only_lifted(self));
			// Ours (Visual improvements, card 245): actors with a distance limit stay drawn from afar,
			// so the far gate no longer stops their animation there (the Learn_30 Globox kids danced
			// frozen in place). Brain and movement keep the gate, and the far animation stays silent.
			const bool far_animates = far_frozen && !other_frozen && vm.visual_improvements;
			const bool frozen = (other_frozen || (far_frozen && !far_animates)) && !(custom & 0x800000);
			if(data && !vm.removed(self) && !frozen && animated.insert(self).second)
			{
				// Where a part of the actor is at a frame of an animation: the channel's pose, through
				// its parents, placed where the actor is (the parts' super objects the game keeps).
				auto part_at = [&](std::uint32_t reference, std::uint16_t frame, std::uint16_t part) {
					std::array<float, 3> out{};
					auto placed = global_placement(m, self);
					if(!placed)
						return out;
					affine world = *placed;
					const animation_bank* bank = vm.animations();
					std::uint16_t index = reference ? m.read<std::uint16_t>(reference + 0x18) : 0xFFFF;
					if(bank && index < bank->animations.size())
					{
						try
						{
							// The part is the channel with that id (Rayman's shoot animation 171: id 11, a
							// channel showing nothing, 1.49 ahead and 0.84 up at frame 4).
							std::vector<channel_pose> channels = pose(*bank, index, frame);
							auto found = std::ranges::find(channels, std::int16_t(part), &channel_pose::id);
							std::optional<std::size_t> c;
							if(found != channels.end())
								c = std::size_t(found - channels.begin());
							affine local;
							for(std::size_t steps = 0; c && *c < channels.size() && steps <= channels.size(); steps++, c = channels[*c].parent)
								local = channels[*c].local * local;
							if(found != channels.end())
								world = world * local;
						}
						catch(const std::exception&)
						{
						}
					}
					return std::array<float, 3>{ world.m[0][3], world.m[1][3], world.m[2][3] };
				};
				profiler::scope timed(profiler::zone::animation);
				std::uint32_t state_before = m.u32(data + data_3d::current_state);
				int before = m.read<std::uint16_t>(data + data_3d::frame);
				const bool silent = far_animates && !(custom & 0x800000);
				play_animation(m, data, vm.frame_ms(), part_at, actor, [&](std::uint32_t event) { if(!silent) vm.play_sound(event, self, 0, vm.ground_sound_type(self)); });
				if(actor && vm.animations() && !silent)
					animation_motion(m, *vm.animations(), actor, data, state_before, before);
				if(vm.on_animated) vm.on_animated(self);
			}
			if(actor && !vm.removed(self) && vm.mechanics_runs(self))
			{
				profiler::working_on.store(self, std::memory_order_relaxed);
				// The game camera is moved by its own mechanics (0x4359D0), not the actors' physics.
				camera_state& camera = vm.camera_motion();
				if(camera.valid && self == camera.super_object)
				{
					profiler::scope timed(profiler::zone::camera);
					world_collision camera_objects(actor_collision_triangles(vm, self), true);
					move_camera(m, self, camera, vm.frame_ms(), vm.world(), &camera_objects);
				}
				else
				{
					profiler::scope timed(profiler::zone::mechanics);
					move_actor(m, self, actor, vm.frame_ms(), vm.world(), &vm);
				}
			}
		};
		auto update = [&](std::uint32_t self, bool player = false) {
			const auto actor = vm.actor_of(self);
			const auto standard = actor ? m.u32(actor + 4) : 0;
			// 0x40AA10/0x40A7C0 require active-world membership (mask 4), not just an
			// enabled brain. A script may rely on sector wake for its entire horizontal
			// range: Bast_20's piranhas only compare Rayman's height before catching him.
			if(!standard || !vm.active(self, player) || m.u32(standard + 0x18) == vm.frame_number()) return;
			// Paused (procedure 306): only the actors marked to run in the pause (custom bit
			// 0x100000, the menu's) go on; the passes test it before anything else of the actor.
			if(vm.paused() && !(m.u32(standard + 0x24) & 0x100000)) return;
			// The same three passes (0x40AA10, 0x40A7C0, 0x40AB90) set the "far" flag just before
			// each actor's update: standard +0x29 bit 0x80 when the actor carries any of the custom
			// bits 0x4C0000 and its Manhattan distance to the main actor is at least the byte at
			// standard +0x33; the main actor's own is cleared. 0x412230 and 0x40A5C0 read it: far
			// actors with 0x80000 don't think, with 0x400000 don't move, with 0x40000 don't animate.
			// Learn_10's hanging cage (node 53, 90) wakes with Rayman's sector but only starts
			// swinging and calling for help once he is that near.
			if(self == vm.main_actor())
				m.write<std::uint8_t>(standard + 0x29, m.u8(standard + 0x29) & 0x7F);
			else if(m.u32(standard + 0x24) & 0x4C0000)
			{
				auto here = global_placement(m, self), main = global_placement(m, vm.main_actor());
				if(here && main)
				{
					float distance = 0;
					for(int axis = 0; axis < 3; axis++)
						distance += std::abs(here->m[axis][3] - main->m[axis][3]);
					std::uint8_t flags = m.u8(standard + 0x29);
					// Ours: lifted far actors keep running (interpreter::run_far); the bit is only the engine's.
					const bool far = float(m.u8(standard + 0x33)) <= distance &&
						!(vm.far_pause_lifted(self) && vm.shows_something(self));
					m.write<std::uint8_t>(standard + 0x29, far ? flags | 0x80 : flags & 0x7F);
					vm.follow_motion(vm.gate_motions, vm.frozen_by_gate, self,
						{ here->m[0][3], here->m[1][3], here->m[2][3] }, far, (flags & 0x80) != 0);
				}
			}
			// Our first-look step (interpreter::first_look): one step past the far gate.
			// Spent only on a frame where the far flag is all that holds the brain (not, say, the
			// "thinks only in view" bits on the wake frame, before the renderer has looked).
			const std::uint8_t gated = m.u8(standard + 0x29);
			bool first = false;
			if(vm.first_look && (gated & 0x80) && (m.u32(standard + 0x24) & 0x80000) && !vm.first_look_done.contains(self) &&
				vm.shows_something(self))
			{
				m.write<std::uint8_t>(standard + 0x29, gated & 0x7F);
				first = vm.brain_runs(self);
				if(!first) m.write<std::uint8_t>(standard + 0x29, gated);
			}
			if(first || (!(gated & 0x80) && vm.brain_runs(self)))
				vm.first_look_done.insert(self); // stepped now, or thinks normally anyway
			think(self);
			if(first && !vm.removed(self)) m.write<std::uint8_t>(standard + 0x29, m.u8(standard + 0x29) | 0x80);
			advance(self);
			if(!vm.removed(self)) vm.update_moved_actor_sector(self);
		};
		vm.apply_pending_main_actor();
		vm.update_activation(super_objects);
		// Snapshot traversal: a script may restore another actor during this pass.
		auto order = vm.run_order;
		// 0x40A7C0 traverses carriers before children. Keep the equivalent order for
		// script attachments while placements remain world-space in our renderer.
		for(std::size_t pass = 0; !vm.attachments().empty() && pass < vm.attachments().size(); ++pass)
			for(std::size_t i = 0; i < order.size(); ++i)
				if(auto it = vm.attachments().find(order[i]); it != vm.attachments().end())
					if(auto parent = std::ranges::find(order, it->second.actor); parent != order.end() && std::size_t(parent - order.begin()) > i)
						std::rotate(order.begin() + i, parent, parent + 1);
		for(std::uint32_t self : order)
			if(!is_camera(self)) update(self);
		// Actors the scripts created, after the level's own (the game links them into the dynamic
		// world as they come). One made this tick by an actor before them already thinks now.
		for(std::size_t i = 0; i < vm.generated().slots().size(); i++)
		{
			const generated_actors::slot& s = vm.generated().slots()[i];
			if(s.creator && vm.active(s.super_object))
			{
				std::uint32_t self = s.super_object;
				update(self);
			}
		}
		// Procedure 84 can explicitly activate an actor during this tick.
		for(std::uint32_t self : super_objects)
			if(!is_camera(self)) update(self);
		for(std::uint32_t self : super_objects)
			if(is_camera(self)) update(self, true);
		// The exe retains these objects in its screen pass even after their scripts stop
		// updating their coordinates. Reproject after the camera has moved this tick.
		if(auto camera = global_placement(m, vm.camera_motion().super_object))
			for(auto& [self, object] : vm.screen_objects())
				if(!vm.removed(self))
					if(auto placed = global_placement(m, self))
					{
						// Its own orientation: what it had when it became a screen object, or what
						// its scripts gave it since we last drew it.
						bool moved = !object.placed;
						for(int r = 0; r < 3 && !moved; r++)
							for(int c = 0; c < 3; c++)
								moved = moved || std::abs(placed->m[r][c] - object.shown.m[r][c]) > 1e-4f;
						if(moved)
							object.own = *placed;
						object.shown = screen_object_placement(*camera, object.at, object.own);
						object.placed = true;
						// Only the position and the drawn matrix (+0x34) change. The rotation copy
						// (+0x10) stays the object's own: procedure 173 builds the drawn matrix from
						// it every tick (the pause menu's Lum pulses this way), and with our turned,
						// scaled matrix written there each tick's scale and turn piled up on the last
						// until the Lum had no width left.
						if(std::uint32_t at = m.u32(self + 0x24); at && m.contains(at, 0x58))
						{
							m.write<std::uint32_t>(at, 4);
							for(int r = 0; r < 3; r++)
							{
								m.write<float>(at + 4 + std::uint32_t(r) * 4, object.shown.m[r][3]);
								for(int c = 0; c < 3; c++)
									m.write<float>(at + 0x34 + std::uint32_t(c * 3 + r) * 4, object.shown.m[r][c]);
							}
						}
					}
		// The pool's sweep (0x40C2F0, from 0x40ADEF): a generated actor whose custom bits carry
		// 0x20000 goes once its animation has played out with nothing after it (0x410310: 3D data
		// +0x8E, and no other state waiting). Rayman's shot ends this way after its fading state.
		for(std::uint32_t self : vm.generated().alive())
		{
			std::uint32_t actor = vm.actor_of(self);
			std::uint32_t standard = actor ? m.u32(actor + 0x04) : 0;
			std::uint32_t data = actor ? m.u32(actor) : 0;
			if(!standard || !data || !(m.u32(standard + 0x24) & 0x20000))
				continue;
			// Played out for good: the marker 0x40E800 sets only when no pass is left and nothing
			// comes after (our +0x8E also marks each pass of a loop, for conditions 77 and 106).
			std::uint32_t state = m.u32(data + data_3d::current_state);
			if(state && m.u8(data + data_3d::finished) && !m.u32(state + state::after) && !m.u8(data + data_3d::loops)
				&& state == m.u32(data + data_3d::next_state))
			{
				vm.remove(self);
				vm.generated().release(self);
			}
		}
		profiler::working_on.store(0, std::memory_order_relaxed); // no actor past here: a hang in drawing names none
		profiler::scope timed(profiler::zone::particles);
		vm.particles().set_paused(vm.effects_paused);
		vm.particles().update(vm.clock() / 1000.0, vm.frame_ms() / 1000.0);
		vm.screen_text().step(float(vm.frame_ms() / 1000.0));
	}
}
