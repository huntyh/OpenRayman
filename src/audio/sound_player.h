#pragma once

#include <openrayman/bnm_bank.h>
#include <openrayman/game_data.h>
#include <SDL3/SDL_audio.h>

#include <array>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <string>
#include <map>
#include <mutex>
#include <optional>
#include <random>
#include <thread>
#include <vector>

namespace openrayman
{
	class sound_player
	{
	public:
		explicit sound_player(const game_data& game);
		~sound_player();
		sound_player(const sound_player&) = delete;
		sound_player& operator=(const sound_player&) = delete;

		bool available() const { return m_stream != nullptr; }
		// `selector` picks among a variant set by the source's ground (-1: the set's default).
		// `once`: a rapid repeat (the same source and event asked again within 100 ms) is skipped while
		// the earlier voice still plays. Animation sound events
		// fire on every pass of their loop, and a one-frame loop (Ly's cage in Bast_22, gates 0/0)
		// passes every 2 ticks: stacked, ~33 copies of cage_ly.wav took all 32 voices, drowning and
		// cutting off every other effect (user's F10, 2026-12-01). Footsteps (0.4 s apart) still overlap.
		void request(std::uint32_t id, std::uint32_t source, float gain, float pan, std::int32_t selector = -1, bool once = false, float reach = 1.0f);
		// `reach`: our fade towards the distance where an actor goes to sleep. A loop follows it; a
		// one-shot keeps the one it started with, or a mushroom's bounce fell silent at once, as it
		// throws Rayman past that distance (user, 2026-12-26).
		void place(std::uint32_t source, float gain, float pan, float reach = 1.0f);
		// How long the sample this event plays is really heard (bnm_bank::audible_seconds), so a rumble
		// ends with it. Nothing for a loop, a set of samples or an event that plays nothing.
		std::optional<float> audible_seconds(std::uint32_t id);
		void stop_all();
		void stop_effects();
		void stop_source(std::uint32_t source, bool all_voices = false);
		void set_paused(bool paused);
		void pause_group(bool pause);
		// Everything this player sends out, music and effects (0..1): the loading screen fades it.
		void set_master_gain(float gain) { if(m_stream) SDL_SetAudioStreamGain(m_stream, gain); }
		// A cutscene skip runs minutes of scripts in a moment while the music plays on in real time.
		// At its end, music the scripts asked for meanwhile starts at once instead of waiting for
		// the scene's segment to run out.
		void begin_skip();
		void end_skip();
		// Moves the music on by this much playing time without sounding it, segment transitions
		// and fades included: what the skip jumped over beyond the time that really passed.
		void advance_music(double seconds);
		void set_volumes(float music, float effects, const std::map<std::uint32_t, std::int32_t>& sources);

	private:
		std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint64_t> m_last_request; // (source, event) -> ms
		struct voice
		{
			std::vector<std::int16_t> samples;
			std::uint32_t event = 0;
			std::uint32_t source = 0;
			unsigned channels = 0;
			double position = 0;
			double step = 1;
			float volume = 1;
			float gain = 1; // reach included
			float reach = 1;
			float pan = 0;
			bool loop = false;
			bool plays_out = false; // its event lets it finish when it is stopped (bnm_event::plays_out)
			unsigned suspended = 0;
			float source_gain = 1; // its actor's volume factor, looked up once per feed() call
		};

		struct music_segment
		{
			std::vector<std::int16_t> samples;
			std::string name;
			unsigned channels = 0;
			unsigned rate = 0;
			float volume = 1;
		};
		struct theme
		{
			std::uint32_t id = 0, event = 0, restart = 0, cycles = 0;
			float volume = 1;
			std::vector<std::array<std::uint32_t, 6>> entries;
			std::vector<std::shared_ptr<const music_segment>> segments; // null: could not be loaded
			std::shared_ptr<const music_segment> tail;
		};
		struct segment_ref
		{
			std::string name;
			float volume = 1;
		};
		// A theme waiting for the loader thread: its segments named, not decoded yet.
		struct theme_job
		{
			theme next;
			std::vector<std::optional<segment_ref>> segments;
			std::optional<segment_ref> tail;
			std::uint64_t serial = 0;
		};
		std::optional<segment_ref> segment_of(std::uint32_t id, unsigned depth = 0);
		std::shared_ptr<const music_segment> load_music_segment(const std::optional<segment_ref>& ref);
		void load_themes();
		void request_theme(std::uint32_t id, std::uint32_t event, float volume);
		void install_theme(theme next);
		void start_theme(theme next);
		void next_music_segment();
		void log_music(const std::shared_ptr<const music_segment>& segment, int index);

		const bnm_bank* bank(std::uint32_t id);
		void resolve(std::uint32_t id, std::uint32_t event, std::uint32_t source,
			float gain, float pan, float volume, double pitch, std::int32_t selector, unsigned depth, float reach);
		static void SDLCALL feed(void* self, SDL_AudioStream* stream, int additional, int total);

		const game_data& m_game;
		SDL_AudioStream* m_stream = nullptr;
		std::map<std::uint32_t, bnm_bank> m_banks;
		std::map<std::uint32_t, std::optional<float>> m_audible; // event -> audible_seconds, measured once
		std::mutex m_mutex;
		float m_music_gain = 1, m_effects_gain = 1;
		std::map<std::uint32_t, std::int32_t> m_source_factors;
		std::vector<voice> m_voices;
		unsigned m_pause_group = 1;
		theme m_theme;
		std::unique_ptr<theme> m_pending_theme;
		int m_music_index = -1, m_repeat_index = -1;
		std::uint32_t m_repeat = 0, m_cycles = 0;
		double m_music_position = 0;
		std::uint64_t m_music_frames = 0;
		std::uint32_t m_fade_remaining = 0;
		bool m_music_tail = false, m_music_log = false;
		bool m_cut_to_next = false;
		std::uint64_t m_skip_serial = 0;
		// A cutscene skip runs: one-shot samples (voices, effects) aren't started, or the minutes of
		// scene they belong to would all sound at once when the volume comes back (card 187).
		bool m_skipping = false;
		// The loader thread and its one waiting job (a newer request replaces it); the serial drops
		// themes that a stop or a newer request made stale while they were decoding.
		std::thread m_loader;
		std::mutex m_job_mutex;
		std::condition_variable m_job_ready;
		std::optional<theme_job> m_job;
		bool m_quit = false;
		std::uint64_t m_theme_serial = 0;
		std::uint32_t m_loading_theme = 0, m_loading_event = 0;
		std::map<std::string, std::shared_ptr<const music_segment>> m_segment_cache;
		std::mt19937 m_random{ std::random_device{}() };
	};
}
