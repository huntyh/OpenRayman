// OpenRayman engine entry point.
//
// Phase 2: opens a window, finds the Rayman 2 data and shows a level's static geometry with a
// free-fly camera. The Phase 0 texture browser and music player are still there (T, M).

#define SDL_MAIN_USE_CALLBACKS 1
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include "game_folder_file.h"
#include "idle_cursor.h"
#include "pointer_cursor.h"

#include <chrono>

#include <audio/music_player.h>
#include <audio/sound_player.h>
#include <camera.h>
#include <info.h>
#include <renderer/gl_device.h>
#if OPENRAYMAN_VULKAN
#include <renderer/vulkan_device.h>
#endif
#include <renderer/dialog_renderer.h>
#include <renderer/loading_screen.h>
#include <openrayman/file.h>
#include <renderer/eye_portals.h>
#include <renderer/level_renderer.h>
#include <game_trace.h>

#include <openrayman/actor.h>
#include <openrayman/game/saves.h>
#include <openrayman/game/options.h>
#include <openrayman/game/animation_player.h>
#include <openrayman/game/cutscene_skip.h>
#include <openrayman/game/lum_lights.h>
#include <openrayman/game/shot_lights.h>
#include <openrayman/game/skip_fade.h>
#include <openrayman/game/level_fade.h>
#include <openrayman/game/level_name.h>
#include <openrayman/game/startup_splash.h>
#include <openrayman/game/rumble.h>
#include <openrayman/game/first_visit.h>
#include <openrayman/game/gameplay_fixes.h>
#include <openrayman/game/handlers.h>
#include <openrayman/game/dialog.h>
#include <openrayman/game/dialogue_button.h>
#include <openrayman/game/interpreter.h>
#include <openrayman/game/input.h>
#include <openrayman/game/live_memory.h>
#include <openrayman/game/profiler.h>
#include <openrayman/game/sound_slots.h>
#include <openrayman/game/menu.h>
#include <openrayman/game/ui_text.h>
#include <openrayman/game/smooth_motion.h>
#include <openrayman/game/pose_improvements.h>
#include <openrayman/game/visibility.h>
#include <openrayman/game/sound_placement.h>
#include <openrayman/animation.h>
#include <openrayman/brain.h>
#include <openrayman/cnt_archive.h>
#include <openrayman/collision.h>
#include <openrayman/input.h>
#include <openrayman/game_data.h>
#include <openrayman/geometry.h>
#include <openrayman/gf_texture.h>
#include <openrayman/level_header.h>
#include <openrayman/light.h>
#include <openrayman/memory_image.h>
#include <openrayman/scene.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>
#include <set>
#include <string>
#include <vector>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace fs = std::filesystem;
using namespace openrayman;

// Where recordings, screenshots and hangs.txt go: beside the program, except in an AppImage, which is
// mounted read-only; there it is our folder in the user's data, which also holds SaveGame.
static fs::path output_folder()
{
	if(const char* image = std::getenv("APPIMAGE"); image && *image)
	{
		try { return openrayman::game::save_root().parent_path(); }
		catch(const std::exception&) {}
	}
	const char* program = SDL_GetBasePath();
	return program ? program : ".";
}

// A watchdog for hangs that don't come on demand (user, 2026-11-25: F10 once froze Learn_31 for
// good, once not). When no frame has finished for 3 s it appends to hangs.txt beside the exe where
// the main loop is (the innermost profiler zone), the actor it was working on, the level and tick;
// and how long the stall lasted if the loop comes back. A cutscene skip's batches show up too.
namespace hang_watch
{
	std::atomic<std::uint64_t> beats{ 0 }, tick{ 0 };
	std::atomic<bool> recording{ false }, stop{ false };
	std::mutex level_mutex;
	std::string level;
	std::thread watcher;

	void set_level(const std::string& name)
	{
		std::lock_guard lock(level_mutex);
		level = name;
	}

	void write(const std::string& line)
	{
		SDL_Log("%s", line.c_str());
		std::ofstream(output_folder() / "hangs.txt", std::ios::app) << line << std::endl;
	}

	void start()
	{
		watcher = std::thread([] {
			using clock = std::chrono::steady_clock;
			std::uint64_t seen = beats.load();
			auto changed = clock::now();
			bool reported = false;
			while(!stop.load())
			{
				std::this_thread::sleep_for(std::chrono::milliseconds(250));
				const std::uint64_t now_beats = beats.load();
				const auto now = clock::now();
				const double stalled = std::chrono::duration<double>(now - changed).count();
				if(now_beats != seen)
				{
					if(reported) write(std::format("hang: the main loop came back after {:.1f} s", stalled));
					seen = now_beats; changed = now; reported = false;
				}
				// Not before the first frame: start-up (SDL, the game data, the first level) is no hang.
				else if(!reported && seen != 0 && stalled > 3.0)
				{
					std::string name;
					{
						std::lock_guard lock(level_mutex);
						name = level;
					}
					const auto stamp = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
					write(std::format("hang {:%Y-%m-%d %H:%M:%S}: no frame for {:.1f} s in zone '{}', actor {:#x}, level {}, tick {}, recording {}",
						stamp, stalled, game::profiler::name(game::profiler::zone(game::profiler::innermost.load())),
						game::profiler::working_on.load(), name, tick.load(), recording.load()));
					reported = true;
				}
			}
		});
	}

	void finish()
	{
		stop = true;
		if(watcher.joinable()) watcher.join();
	}
}

namespace
{
	void save_small_picture(SDL_Surface* full, const fs::path& path, bool shrink);

	// Shift+F10's pictures: the main thread only reads the frame back from the GPU; shrinking it
	// and writing the file happen here, on a worker, so the game doesn't stall 15 times a second.
	// If the disk falls behind, pictures are dropped rather than piling up.
	class picture_saver
	{
	public:
		void add(SDL_Surface* full, fs::path path, bool shrink)
		{
			{
				std::lock_guard guard(m_lock);
				if(m_queue.size() >= 8)
				{
					SDL_DestroySurface(full);
					return;
				}
				m_queue.push_back({ full, std::move(path), shrink });
			}
			if(!m_worker.joinable())
				m_worker = std::thread([this] { run(); });
			m_wake.notify_one();
		}
		~picture_saver()
		{
			{
				std::lock_guard guard(m_lock);
				m_stopping = true;
			}
			m_wake.notify_one();
			if(m_worker.joinable())
				m_worker.join();
		}

	private:
		void run()
		{
			for(;;)
			{
				job_t job;
				{
					std::unique_lock guard(m_lock);
					m_wake.wait(guard, [&] { return m_stopping || !m_queue.empty(); });
					if(m_queue.empty())
						return; // stopping, and everything queued is written
					job = std::move(m_queue.front());
					m_queue.pop_front();
				}
				save_small_picture(job.full, job.path, job.shrink);
				SDL_DestroySurface(job.full);
			}
		}
		std::mutex m_lock;
		std::condition_variable m_wake;
		struct job_t { SDL_Surface* full = nullptr; fs::path path; bool shrink = false; };
		std::deque<job_t> m_queue;
		bool m_stopping = false;
		std::thread m_worker;
	};

	struct texture_ref
	{
		const cnt_archive* archive;
		const cnt_entry* entry;
	};

	struct app
	{
		// Destroy the render resources below before the device tears down the current context.
		std::unique_ptr<render_device> device;
		bool running_vulkan = false; // the device is Vulkan (Options shows "restart to apply" when the choice differs)
		SDL_Window* window() const { return device->window(); }

		~app() { release_renderer(); }

		void release_renderer()
		{
			if(!device) return;
			dialog_overlay.reset();
			loading.reset();
			level.reset();
			if(vao) device->destroy_vertex_layout(vao);
			if(texture) device->destroy_texture(texture);
			if(profile_texture) device->destroy_texture(profile_texture);
			if(recording_texture) device->destroy_texture(recording_texture);
			vao = {};
			texture = {};
			profile_texture = {};
			recording_texture = {};
			device.reset();
		}

		game::engine_options options;
		game::options_page options_ui;
		game::menu_back_entry menu_back;
		game::menu_continue_entry menu_continue;
		std::uint32_t menu_camera_anchor = 0;
		game::screen_text options_previous_text;
		std::array<bool, 6> options_keys{};
		bool options_releasing = false;
		std::uint8_t options_previous_language = 0; // the language when our Options page opened
		std::vector<game::particles::screen_image> options_hidden_images; // pause HUD icons under our page
		bool name_input_active = false;
		game::menu_name_editor name_editor;
		std::uint32_t menu_controller = 0;
		std::uint32_t pause_controller = 0; // Fix's in-game menu (04/00 +0x13E64), 0 on the Menu level
		std::optional<SDL_FingerID> menu_finger;
		float finger_x = 0, finger_y = 0;
		bool finger_moved = false;
		vertex_layout_handle vao;
		pipeline_handle browser_pipeline, profiler_pipeline;

		// Vsync (--vsync, F9): on waits for the monitor but shows a late frame at once instead of a
		// whole refresh later (adaptive, where the driver offers it; plain vsync where not), strict
		// always waits, off never does. --fps-limit caps the frame rate (0: no cap); with adaptive sync
		// monitors a cap a little under the refresh rate keeps the monitor following every frame.
		vsync_mode vsync = vsync_mode::on;
		int fps_limit = 0;
		Uint64 next_frame_ns = 0;
		// The profiler (game/profiler.h): F8 shows its last report, drawn into a texture,
		// OPENRAYMAN_PROFILE=<file.csv> logs one row a second. The GPU's time comes from timer
		// queries (desktop OpenGL only), read a few frames later so asking never stalls.
		bool show_profile = false;
		std::ofstream profile_log;
		texture_handle profile_texture;
		texture_handle recording_texture; // one red pixel: the F10 recording mark
		int profile_width = 0, profile_height = 0;
		Uint64 frame_started_ns = 0;

		std::optional<game_data> game;
		std::vector<std::unique_ptr<cnt_archive>> archives;
		std::vector<texture_ref> textures;
		std::size_t texture_index = 0;
		texture_handle texture;
		std::uint32_t texture_width = 0, texture_height = 0;
		std::string texture_error;

		std::unique_ptr<music_player> music;
		// The sounds the scripts and animations ask for, and the actors that asked (their voices
		// follow where they are).
		std::unique_ptr<sound_player> sounds;
		std::set<std::uint32_t> sound_sources;
		std::string actor_draw_trace; // OPENRAYMAN_DRAW_TRACE: the parts submitted for this draw
		// Sectors play sounds when Rayman walks in (the music of Learn_10's hand-over): their boxes,
		// super objects and data, and the sector he was last in.
		openrayman::level_lights sound_sectors;
		std::vector<std::uint32_t> sound_sector_super_objects, sound_sector_data;
		std::optional<std::size_t> rayman_sector;
		std::vector<fs::path> music_files;
		std::optional<std::size_t> music_index;

		// The folder dialog answers from another thread, possibly after the app is gone (quit with the
		// dialog open), so its state is shared with the callback, which holds its own reference.
		struct folder_pick
		{
			std::mutex mutex;
			std::optional<fs::path> folder;
			bool picking = false;
		};
		std::shared_ptr<folder_pick> picker = std::make_shared<folder_pick>();

		Uint64 last_title_update = 0;

		// --screenshot <file|->: render one frame as BMP and quit. "-" streams RGBA to stdout.
		std::optional<fs::path> screenshot;
		int benchmark_frames = 1; // Frozen screenshot frames; finish naturally, without killing a process.
		std::optional<fs::path> snapshot;
		std::optional<bool> autosave_option; // --autosave on|off // P: the next drawn frame goes here (screenshots/ beside the program)

		// Level view, the default once a game folder is open.
		enum class view { level, textures };
		view mode = view::level;
		std::unique_ptr<level_renderer> level;
		std::unique_ptr<memory_image> dialog_memory;
		std::unique_ptr<dialog_renderer> dialog_overlay;
		// Ours: the level's loading picture between two levels (renderer/loading_screen.h). It fades
		// in over the old level (scripts paused), the new level loads and runs unseen under it, then
		// it fades out: 3 s in all. --loading-screens off cuts straight across, as before.
		std::unique_ptr<loading_screen> loading;
		bool loading_screens = true;
		enum class loading_phase { none, in, hold, out };
		loading_phase loading_at = loading_phase::none;
		float loading_time = 0; // seconds into the phase
		std::string loading_picture;
		game::level_fade level_fade; // short black fade when a level change skips the loading picture (#239)
		bool show_splash = false; // show UbiSoft.gf once on normal game start (#243)
		game::startup_splash splash;
		float sound_gain = 1; // the sound player's output while a loading screen fades
		bool sound_held = false; // the sound player is paused under the loading picture
		std::uint32_t screen_font_actor = 0;
		std::size_t level_index = 0;
		std::string start_level = "Learn_10"; // --level <name>
		level_renderer::statistics level_stats;
		std::string level_error;
		fly_camera camera;
		std::optional<fly_camera> start_camera; // --camera x,y,z,yaw,pitch (degrees)
		// Actors play their current animation, looping, from when the level loads.
		animation_bank bank;
		actor_set actors;
		double animation_time = 0;        // seconds; --time <seconds> starts there
		std::optional<double> start_time;
		std::optional<std::array<float, 4>> start_place; // --place x,y,z,yaw[@seconds]: reproducible scene captures
		long start_place_tick = 0; // the tick --place applies at (0: before the first)
		openrayman::game_trace trace; // OPENRAYMAN_TRACE=<file>: Rayman every tick, in r2live's format
		std::string trace_vars; // --trace-vars
		bool animating = true;            // F3 pauses
		// The game's scripts, run on a live copy of the level's memory at the game's 60 ticks per
		// second. G switches them off (actors then keep their saved states).
		std::unique_ptr<openrayman::game::live_memory> live;
		std::unique_ptr<openrayman::game::interpreter> vm;
		// The keyboard, fed to the game's input actions while playing (Tab switches between that
		// and flying the camera).
		std::unique_ptr<openrayman::game::input> input;
		bool playing = false;
		bool chose_view = false; // a level was loaded once: later loads keep playing/flying as it is
		// The gamepads SDL knows about, by the instance id its events carry, each with its handle
		// while it is open. main.cc maps SDL's standard buttons and sticks onto the game's pad
		// numbers (pad_map, docs/formats/input.md).
		struct pad_slot
		{
			SDL_JoystickID id = 0;
			SDL_Gamepad* handle = nullptr;
			std::size_t pad = 0; // the game's pad number: the first pad open is 0
			mutable bool start = false, start_as_escape = false;
			mutable int layout = 0; // 0 play, 1 a menu (A confirms, B goes back)
			mutable game::dialogue_button page_a; // A also turns dialogue pages (action 21)
			mutable std::uint32_t masked = 0; // SDL buttons held when the layout changed, ignored until let go
		};
		std::vector<pad_slot> pads;
		game::glyph_device active_device = game::glyph_device::keyboard;
		std::optional<game::glyph_device> forced_glyph_device; // OPENRAYMAN_GLYPHS
		std::uint32_t rumble_rayman = 0, rumble_world = 0;
		Uint64 rumble_until = 0;
		int rumble_priority = 0;
		long slide_pulse_tick = -1000; // the slide's last light pulse (rumble.h, slide_pulse_ticks)
		game::swing_track swing; // the purple Lum swing's rhythm (rumble.h, swing_pulse)
		unsigned tow_step = 0; // makes each renewal of the tow's drone a new strength (play_rumble)
		std::optional<game::rumble_swell> swell; // a cutscene sound's growing rumble (rumble.h)
		long swell_tick = 0; // when it began
		std::vector<long> clicks; // the ticks a cutscene sound's knocks come at (rumble.h)
		bool towing = false; // Ssssam pulled the rider last tick (rumble.h, on_tow)
		int hall_behaviour = -1; // the Hall of Doors player's behaviour last tick (rumble.h, hall_rumble)
		// --keys Up:60-200,A:100-110: keys held over script ticks, to replay input for screenshots.
		struct held_key { std::uint8_t key; long from, to; };
		std::vector<held_key> held_keys;
		std::shared_ptr<openrayman::game::save_session> saves = std::make_shared<openrayman::game::save_session>();
		unsigned save_slot = 0; // --save 1..999: restore the installed slot at level load
		std::optional<std::string_view> start_mode; // --start, if supplied
		bool new_game = false; // first-visit startup or a script-requested transition
		bool from_hub = false; // this level was asked for from the Hall of Doors: its portal takes Rayman before the first frame
		bool intro_start = false; // run the level's opening scene
		int bars_in_place = 0; // ticks left in which a new game's first cutscene bars start fully in (our choice)
		std::vector<std::int32_t> story_bits; // --story-bits 1095,1143: more of a save's story, set at load
		// The story-bit words a level change carries over (Fix stays loaded in the game), set when the
		// scripts ask for another level (procedures 86/87) and used by the next load.
		std::optional<std::vector<std::uint32_t>> carried_story;
		std::optional<std::array<std::uint8_t, 4>> carried_entry;
		openrayman::save_registry registry;
		std::optional<std::vector<std::byte>> carried_general;
		// The world controller (Fix actor 2) and its chapter counters: cages, vars 4 (total) and 5
		// (freed), and Lums, vars 44 (total) and 43 (still to find). In the exe they live in Fix's
		// memory, which stays loaded from level to level, so what the Hall's door or the last level
		// wrote is still there in the next levels and on the score screen (Raycap draws 44 - 43 of
		// 44; Fix's own values are 40 and -1, which showed as "41/40", #246). They are not in
		// General.sav, and ours reloads Fix with every level: carry them across.
		std::uint32_t world_controller = 0;
		static constexpr std::array<std::uint32_t, 4> carried_counter_variables{ 4, 5, 43, 44 };
		std::optional<std::array<std::int32_t, 4>> carried_cages;
		// What the Menu level started from (Fix's own state) and which story bits it only inherited
		// from the game it was reached from: New Game drops those (a fresh game after Abandon).
		std::optional<std::vector<std::byte>> menu_boot_general;
		std::vector<std::uint32_t> menu_inherited_story;
		std::map<std::size_t, std::vector<std::byte>> level_progress;
		std::vector<std::uint32_t> fix_actors; // the loaded level's placed Fix actors (super objects)
		long tick = 0;
		std::vector<std::uint32_t> thinkers;     // super objects of the actors with a brain
		// The game's camera actor (the placed Fix actor with a camera part). Until the game's camera
		// runs (milestone 3c) it stands where ours is, for the scripts that work around it.
		std::uint32_t camera_super_object = 0;
		// Visual improvements: a cutscene's stand-in kept off screen until the camera cuts to it
		// (stand_in_hold_tick). Per actors.actors entry: drawn last tick, where it stood last tick.
		struct stand_in_hold_state
		{
			std::vector<char> was_visible;
			std::vector<std::optional<glm::vec3>> last_place;
			std::vector<char> held;          // kept hidden this tick
			std::vector<long> held_until;    // kept hidden through this tick unless the camera cuts first
			std::uint32_t camera_custom = 0; // the camera actor's custom bits last tick
			long picture_until = -1;         // the picture stays as it is through this tick
			long kept_off_tick = -100;       // the last tick an actor was kept hidden
		} stand_in;
		std::ofstream camera_log; // --camera-log: one row per gameplay tick
		std::optional<glm::vec3> camera_log_previous;
		std::vector<std::uint32_t> actor_at;     // per actors.actors entry: its actor in live memory
		std::vector<std::uint32_t> super_object_at; // per entry: its super object
		// Per entry: where each of its family's states is in live memory. (The entries' own
		// locations point into the level files, which are gone once the level has loaded.)
		std::vector<std::vector<std::uint32_t>> state_addresses;
		std::vector<double> state_since;         // per entry: animation time its state began
		// Our smoothing after a switch (actor_set::entry::blend): per entry, the state, animation and
		// frame drawn last time, and the pose being faded out of, if any.
		struct loop_watch
		{
			std::optional<std::size_t> state;
			std::optional<std::uint16_t> animation;
			double frame = 0;
			bool blending = false;
			bool looped = false;
			std::uint16_t from_animation = 0;
			double from_frame = 0, start = 0;
			std::vector<openrayman::loop_channel_seam> loop_seams;
		};
		std::map<std::size_t, loop_watch> loop_watches;
		// Landing cues (rumble.h, landing_cue): each watched actor's height and its drop over the last tick.
		std::map<int, std::pair<float, float>> fall_watch;
		// Ticks since the level loaded, and whether its landing cue has fired: Bast_20's opening drop
		// is Rayman himself (node 114) falling at the start, so only that first landing thuds, not
		// every later jump onto a box or barrel (user, 2026-12-03).
		int landing_cue_ticks = 0; bool landing_cue_fired = false;
		// Our easing of Rayman's turn onto each wall face while climbing (Visual improvements, card 173).
		struct climb_ease_state { bool active = false; openrayman::affine shown, last; glm::vec3 offset{}; } climb_ease;
		// Smooth motion at high refresh rates (Visual improvements): previous and current 60 Hz world
		// placements for drawn actors (parallel to actors.actors) and the game camera. Only drawn
		// transforms blend; live memory, scripts, visibility and recordings keep the 60 Hz state.
		std::vector<game::placement_snapshot> actor_snapshots;
		std::vector<std::uint64_t> generated_generations; // per pool slot: snap when a freed slot is reused
		game::placement_snapshot camera_snapshot;
		std::uint64_t smooth_restart_count = 0; // last seen vm->restart_count (checkpoint return snaps all)
		bool smooth_motion_env_set = false;
		bool smooth_motion_env = true; // OPENRAYMAN_SMOOTH_MOTION=0 forces off, =1 forces on
		// Actors the scripts create (function 66, Rayman's shots): what each template looks like, read
		// at load since the renderer takes every mesh then, and per pool slot the entry that shows it.
		struct generated_look
		{
			std::uint32_t model = 0; // the template actor
			actor_set::entry entry;  // its family, states and shadow; meshes filled per object list
			std::vector<std::uint32_t> state_addresses; // copied while the level files still exist
			std::map<std::uint32_t, std::pair<std::vector<std::optional<std::size_t>>, std::vector<std::optional<vec3>>>> lists;
		};
		std::vector<generated_look> generated_looks;
		decltype(generated_look::lists) scene_object_lists;
		std::vector<std::uint32_t> selected_object_lists;
		std::vector<std::optional<std::size_t>> generated_entry; // per pool slot
		game::shot_lights shot_lights; // the lights of Rayman's shots (Visual improvements)
		struct mesh_glow // which light a mesh of `actors` gives, a shot's or a Lum's, by its sprite's picture
		{
			std::optional<game::shot_kind> shot;
			std::optional<std::array<float, 3>> lum;
			float half_size = 0;
		};
		std::vector<mesh_glow> mesh_glows;
		std::vector<std::pair<std::size_t, std::uint32_t>> scripted_scenery; // place in the level's geometry, super object
		bool scripts = true;
		double script_clock = 0;                 // seconds not yet run as ticks
		// The keys for testing: the fly camera (Tab) with its own keys, F12's fast forward, the texture
		// browser and music player. The downloads leave them out, so nobody flies off by accident (user,
		// 2026-12-25); --dev-tools on or OPENRAYMAN_DEV_TOOLS=1 brings them back. F10's recording works
		// either way, for bug reports; without the testing keys it has no pictures and stops by itself.
		bool dev_tools = OPENRAYMAN_DEV_TOOLS != 0;
		int fast_forward = 1;                    // F12 held: the game runs this many times faster (testing)
		game::cutscene_skip cutscene_skip;
		bool music_skipping = false; // the sound player was told a skip began
		long skip_started_tick = 0; std::uint64_t skip_started_ms = 0;
		game::skip_fade skip_fade; // the skip's fade to black and back
		std::string actor_note;           // the state last picked with F4/F5, shown in the title
		// F10 (Shift+F10 with small pictures): a debug recording of what happens, for the agent to
		// read afterwards. A folder next to the program: every drawn frame (camera, every actor's
		// state, animation, frame, flags, position), Rayman and the held keys every tick, sounds.
		struct debug_recording
		{
			fs::path folder;
			std::ofstream frames, sounds, floor;
			std::unique_ptr<openrayman::game_trace> rayman;
			bool pictures = false;
			long last_picture = -1;
			int level = 1;                         // of this recording; ticks start over in each
			Uint64 started = 0;                    // SDL ticks
			static constexpr Uint64 player_limit = 60'000; // ms; the text grows by several MB a second
			std::unique_ptr<picture_saver> saver; // made on the first picture, outlives the recording's files
			bool active() const { return frames.is_open(); }
		} recording;
		std::vector<std::pair<std::size_t, std::size_t>> start_states; // --actor-state <node>:<state>
		std::set<std::size_t> shown_actors; // the actors --actor-state names: drawn, in that state, whatever the scripts do
		std::vector<std::pair<std::size_t, std::size_t>> start_behaviours; // --behaviour <node>:<index>
		bool show_cutscene_bars = true; // renderer option, reserved for a future user setting
		bool show_collision = false; // C, --collision on
		float speed = 15.0f;                     // units per second
		bool looking = false;
		idle_cursor cursor; // hides the mouse pointer when the mouse rests
		Uint64 last_frame = 0;
		bool silent_run = false; // the --time catch-up at load: its sounds aren't played
	};

	std::optional<fs::path> load_saved_folder()
	{
		return game::read_game_folder(game_folder_file());
	}

	bool apply_display(app& a)
	{
#ifdef SDL_PLATFORM_ANDROID
		return true;
#else
		if(a.options.fullscreen == 0) return SDL_SetWindowFullscreen(a.window(), false);
		if(a.options.fullscreen == 1)
			return SDL_SetWindowFullscreenMode(a.window(), nullptr) && SDL_SetWindowFullscreen(a.window(), true);
		int count = 0;
		auto modes = SDL_GetFullscreenDisplayModes(SDL_GetDisplayForWindow(a.window()), &count);
		if(!modes || !count) { SDL_free(modes); return false; }
		const SDL_DisplayMode* chosen = nullptr;
		for(int i = 0; i < count; ++i)
			if(modes[i]->w == a.options.display_width && modes[i]->h == a.options.display_height &&
				int(std::lround(modes[i]->refresh_rate * 1000)) == a.options.refresh_millihz) { chosen = modes[i]; break; }
		// Missing/stale mode (monitor changed): choose the current display's preferred mode.
		if(!chosen) chosen = modes[0];
		a.options.display_width = chosen->w; a.options.display_height = chosen->h;
		a.options.refresh_millihz = int(std::lround(chosen->refresh_rate * 1000));
		bool ok = SDL_SetWindowFullscreenMode(a.window(), chosen) && SDL_SetWindowFullscreen(a.window(), true);
		if(!ok) SDL_Log("Exclusive %dx%d @ %.3f Hz failed: %s", chosen->w, chosen->h, chosen->refresh_rate, SDL_GetError());
		SDL_free(modes);
		return ok;
#endif
	}

	bool menu_open(const app& a)
	{
		return a.playing && a.vm && a.input && (a.menu_controller || a.vm->paused() || a.saves->confirmation || a.saves->question || a.saves->explaining);
	}

	// Our own pages (Options, the save prompts) read the keyboard and pad 0 alike: the arrows, or
	// the stick or d-pad past half way, move; Enter or A confirms (button 10 while a menu is open,
	// feed_pad); Esc or B (11) goes back.
	struct menu_input { bool up, down, left, right, confirm, back; };
	menu_input read_menu_input(const app& a)
	{
		const auto& in = *a.input;
		const auto x = in.pad_axis(0, 4), y = in.pad_axis(0, 5);
		return { in.key(0xC8) || y < -16384, in.key(0xD0) || y > 16384, in.key(0xCB) || x < -16384, in.key(0xCD) || x > 16384,
			in.key(0x1C) || in.pad_button(0, 10), in.key(1) || in.pad_button(0, 11) };
	}

	std::array<bool, 6> options_keys_now(const app& a)
	{
		const auto m = read_menu_input(a);
		return { m.up, m.down, m.left, m.right, m.confirm || a.input->key(0x39), m.back };
	}

	// Everything but whose turn it is: cutscene cues (rumble.h, cutscene_rumble) may play while a
	// scene's script has handed the main actor to someone else, so only this stops a pulse.
	bool rumble_ready(const app& a)
	{
		return a.vm &&
			a.playing && a.animating && a.scripts && !a.screenshot && !a.silent_run &&
			a.options.rumble && a.options.rumble_strength > 0 && !a.pads.empty() &&
			!a.vm->paused() && !menu_open(a) && !a.options_ui.active &&
			!a.cutscene_skip.running() && a.loading_at == app::loading_phase::none && !a.level_fade.active() && !a.splash.active() &&
			(SDL_GetWindowFlags(a.window()) & SDL_WINDOW_INPUT_FOCUS);
	}

	bool rumble_allowed(const app& a)
	{
		return rumble_ready(a) && a.rumble_rayman && a.vm->main_actor() == a.rumble_rayman;
	}

	// An actor's behaviour list (its model's first) and the behaviour its normal intelligence runs
	// (mind +4, intelligence +8); zeros for any missing link instead of reading address 0.
	struct behaviour_read { std::uint32_t list = 0, behaviour = 0; };
	behaviour_read normal_behaviour(game::live_memory& m, std::uint32_t so)
	{
		auto word = [&](std::uint32_t at) { return at && m.contains(at, 4) ? m.u32(at) : 0u; };
		auto field = [&](std::uint32_t base, std::uint32_t offset) { return base ? word(base + offset) : 0u; };
		const auto actor = field(so, 4), brain = field(actor, 0xC), mind = word(brain);
		const auto normal = field(mind, 4), model = word(mind);
		return { word(word(model)), field(normal, 8) };
	}

	// Right-mouse look ends: relative mouse mode off. Also when focus goes, Tab switches mode or a
	// menu opens while the button is held (its release goes to the menu then).
	void stop_looking(app& a)
	{
		if(!a.looking) return;
		a.looking = false;
		SDL_SetWindowRelativeMouseMode(a.window(), false);
	}

	void stop_rumble(app& a)
	{
		if(!a.rumble_until) return;
		for(const auto& pad : a.pads)
			if(pad.handle)
			{
				SDL_RumbleGamepad(pad.handle, 0, 0, 0);
				SDL_RumbleGamepadTriggers(pad.handle, 0, 0, 0);
			}
		a.rumble_until = 0;
	}

	void play_rumble(app& a, game::rumble_event event)
	{
		const Uint64 now = SDL_GetTicks();
		const int priority = game::rumble_priority(event.moment);
		if(now < a.rumble_until && priority < a.rumble_priority) return;
		auto effect = game::scaled_rumble(event.moment, a.options.rumble_strength, event.intensity);
		if(event.longest) effect.milliseconds = std::min(effect.milliseconds, event.longest);
		// SDL sends a pad only a changed strength (an unchanged one every 2 s), and some pads stop on
		// their own before that: the ride's drone fell silent after a while (user, 2026-12-24). One
		// step up or down, too little to feel, sends every renewal.
		if((event.moment == game::rumble_moment::tow || event.moment == game::rumble_moment::swell) && effect.low)
			effect.low ^= Uint16(a.tow_step ^= 1);
		if(!effect.low && !effect.high) return;
		bool started = false;
		// SDL3 drives XInput/DirectInput pads, PlayStation and Switch pads and the Steam Controller's
		// haptics through the same call. Pads with impulse triggers (Xbox One and later) also get a
		// trigger kick for hits and deaths (user, 2026-11-25: generic and dedicated rumble alike).
		const bool hard = event.moment == game::rumble_moment::hit || event.moment == game::rumble_moment::death ||
			event.moment == game::rumble_moment::impact || event.moment == game::rumble_moment::explosion;
		for(const auto& pad : a.pads)
		{
			if(!pad.handle) continue;
			const SDL_PropertiesID caps = SDL_GetGamepadProperties(pad.handle);
			if(SDL_GetBooleanProperty(caps, SDL_PROP_GAMEPAD_CAP_RUMBLE_BOOLEAN, false))
				started |= SDL_RumbleGamepad(pad.handle, effect.low, effect.high, effect.milliseconds);
			if(hard && SDL_GetBooleanProperty(caps, SDL_PROP_GAMEPAD_CAP_TRIGGER_RUMBLE_BOOLEAN, false))
				started |= SDL_RumbleGamepadTriggers(pad.handle, Uint16(effect.high / 2), Uint16(effect.high / 2), std::min<Uint32>(effect.milliseconds, 200));
		}
		if(started)
		{
			a.rumble_until = now + effect.milliseconds;
			a.rumble_priority = priority;
		}
		// F10 recordings list every pulse in sounds.txt, so a recording shows whether a moment fired
		// at all or only felt too weak.
		if(a.recording.active())
			a.recording.sounds << std::format("tick {} rumble {} low {} high {} ms {} started {}\n", a.tick,
				int(event.moment), effect.low, effect.high, effect.milliseconds, started ? 1 : 0);
	}

	bool cutscene_skip_blocked(const app& a)
	{
		return !a.options.cutscene_skip || !a.playing || !a.input || !a.animating || !a.scripts ||
			!a.vm || menu_open(a) || a.loading_at != app::loading_phase::none || a.level_fade.active() || a.splash.active();
	}

	// Where the menu butterfly (or the pause menu's Lum) perches on our Options pages: the selected row.
	std::pair<int, int> options_cursor(const app& a, const game::screen_text& text)
	{
		const auto row = std::size_t(a.options_ui.selected);
		return game::menu_perch(text, row + 1, false, a.options_ui.row_y(row, a.options)); // row n is slot n + 1
	}

	bool editing_save_name(const app& a)
	{
		return a.playing && a.vm && a.menu_controller && !a.saves->confirmation &&
			a.name_editor.active() && game::menu_name_screen(*a.vm, a.menu_controller);
	}

	void update_name_text_input(app& a, bool active)
	{
		if(active == a.name_input_active) return;
		a.name_input_active = active;
		if(!active) {
			SDL_StopTextInput(a.window());
			return;
		}
		int width = 0, height = 0;
		SDL_GetWindowSize(a.window(), &width, &height);
		const int area = std::min(width, height * 4 / 3);
		const auto metrics = game::screen_slot_metrics(game::menu_name_editor::name_size);
		const int field = area * metrics.advance * int(game::menu_name_limit) / 1000;
		const SDL_Rect rect{(width - field) / 2, height * a.name_editor.draft_y() / 1000,
			field, height * metrics.height / 1000};
		SDL_SetTextInputArea(a.window(), &rect, 0);
		if(SDL_HasScreenKeyboardSupport()) {
			SDL_SetHintWithPriority(SDL_HINT_ENABLE_SCREEN_KEYBOARD, "1", SDL_HINT_DEFAULT);
			const auto properties = SDL_CreateProperties();
			if(properties) {
				SDL_SetNumberProperty(properties, SDL_PROP_TEXTINPUT_TYPE_NUMBER, SDL_TEXTINPUT_TYPE_TEXT);
				SDL_SetNumberProperty(properties, SDL_PROP_TEXTINPUT_CAPITALIZATION_NUMBER, SDL_CAPITALIZE_NONE);
				SDL_SetBooleanProperty(properties, SDL_PROP_TEXTINPUT_AUTOCORRECT_BOOLEAN, false);
				SDL_SetBooleanProperty(properties, SDL_PROP_TEXTINPUT_MULTILINE_BOOLEAN, false);
				const bool started = SDL_StartTextInputWithProperties(a.window(), properties);
				SDL_DestroyProperties(properties);
				if(started) return;
			}
		}
		SDL_StartTextInput(a.window());
	}

	game::glyph_device pad_glyph_family(SDL_Gamepad* handle)
	{
		if(!handle) return game::glyph_device::xbox;
		switch(SDL_GetGamepadType(handle))
		{
		case SDL_GAMEPAD_TYPE_PS3:
		case SDL_GAMEPAD_TYPE_PS4:
		case SDL_GAMEPAD_TYPE_PS5:
			return game::glyph_device::playstation;
		case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
		case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
		case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
		case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR:
			return game::glyph_device::nintendo_switch;
		case SDL_GAMEPAD_TYPE_STEAM:
			return game::glyph_device::steam_deck;
		default:
			return game::glyph_device::xbox;
		}
	}

	bool button_prompts_enabled(const app& a)
	{
		return a.forced_glyph_device.has_value() || a.options.button_prompts;
	}

	game::glyph_device current_glyph_device(const app& a)
	{
		return a.forced_glyph_device ? *a.forced_glyph_device : a.active_device;
	}

	game::screen_text menu_text_now(const app& a)
	{
		if(a.saves->confirmation) return game::confirmation_slots(*a.saves, a.vm->language);
		if(editing_save_name(a)) return a.name_editor.slots(a.vm->language, button_prompts_enabled(a) ? current_glyph_device(a) : game::glyph_device::keyboard);
		return a.vm->screen_text();
	}

	std::vector<game::menu_target> menu_targets(app& a)
	{
		std::vector<game::menu_target> targets;
		if(!menu_open(a)) return targets;
		int w = 0, h = 0; SDL_GetWindowSize(a.window(), &w, &h);
		auto slots = menu_text_now(a);
		const bool naming = editing_save_name(a);
		const bool knowledge = a.pause_controller && game::pause_knowledge_open(*a.vm, a.pause_controller);
		if(a.saves->question || a.saves->explaining) {
			slots.clear();
			if(a.saves->question) { slots.set(2,390,580,game::ui_text(game::ui_key::yes,a.vm->language),255,14); slots.set(3,560,580,game::ui_text(game::ui_key::no,a.vm->language),255,14); }
			else slots.set(2,500,660,"/C:" + game::ui_text(game::ui_key::continue_hint,a.vm->language,button_prompts_enabled(a) ? current_glyph_device(a) : game::glyph_device::keyboard),255,10);
		}
		for(std::size_t i = 0; i < game::screen_text::slot_count; ++i) {
			const auto& slot = slots.at(i);
			if(!slot.used || !slot.alpha || slot.text.empty()) continue;
			bool values = false;
			if(a.saves->confirmation || a.saves->question) { if(i != 2 && i != 3 && !(i == 5 && a.saves->confirmation)) continue; }
			else if(a.saves->explaining) { if(i != 2) continue; }
			else if(naming) { if(i < game::menu_name_editor::first_key_slot) continue; }
			else if(a.options_ui.active) {
				auto entries = a.options_ui.entries(a.options);
				if(i < 1 || i > entries.size()) continue;
				auto id = entries[i-1].id;
				values = id != game::option_id::sound && id != game::option_id::display && id != game::option_id::graphics && id != game::option_id::game && id != game::option_id::back;
			}
			else if(knowledge) {
				// Knowledge of the World (behaviour 10): only slot 3's page arrows are clickable
				// (left half = previous page, right half = next page); text blocks are never selectable.
				if(i != 3) continue;
				values = true;
			}
			else if(a.menu_back.active && i == game::menu_back_entry::slot) {}
			else if(a.menu_continue.active && i == game::menu_continue_entry::slot) {}
			else if(!game::script_menu_entry(*a.vm, slot.owner, int(i), a.vm->paused())) continue;
			targets.push_back({game::screen_slot_rectangle(slot,w,h,current_glyph_device(a),a.vm->language,button_prompts_enabled(a)),int(i),slot.owner,values});
		}
		return targets;
	}

	// All mouse and touch paths share this hit test and selection route.
	void point_menu(app& a, float x, float y, bool activate)
	{
		auto targets = menu_targets(a);
		auto hit = game::hit_test_menu(targets,x,y);
		if(!hit) return;
		const auto& target = targets[hit->target];
		if(editing_save_name(a)) {
			a.name_editor.point(target.entry, activate);
			return;
		}
		bool changed = false;
		if(a.saves->confirmation) {
			if(a.saves->confirmation_submitted) return;
			bool choice = target.entry == 2, cancel = target.entry == 5;
			changed = choice != a.saves->confirmation_choice || cancel != a.saves->confirmation_cancel;
			a.saves->confirmation_choice = choice; a.saves->confirmation_cancel = cancel;
		}
		else if(a.saves->question) {
			bool choice = target.entry == 2; changed = choice != a.saves->choice; a.saves->choice = choice;
		}
		else if(a.saves->explaining) {}
		else if(a.options_ui.active) { changed = a.options_ui.selected != target.entry-1; a.options_ui.selected = target.entry-1; }
		else if(a.pause_controller && game::pause_knowledge_open(*a.vm, a.pause_controller)) {}
		else if(a.menu_back.active && target.entry == game::menu_back_entry::slot) changed = a.menu_back.select(*a.vm,a.menu_controller,true);
		else if(a.menu_continue.active && target.entry == game::menu_continue_entry::slot) changed = a.menu_continue.select(*a.vm,a.menu_controller,true);
		else {
			changed = a.menu_back.select(*a.vm,a.menu_controller,false);
			changed = a.menu_continue.select(*a.vm,a.menu_controller,false) || changed;
			changed = game::select_script_menu_entry(*a.vm,target.owner,target.entry,a.vm->paused()) || changed;
		}
		if(changed) a.vm->play_sound(game::menu_move_sound,0,119,-1);
		if(activate) a.input->pulse_key(target.value ? (hit->right ? 0xCD : 0xCB) : 0x1C);
	}

	void save_folder(const fs::path& folder)
	{
		game::write_game_folder(game_folder_file(), folder);
	}

	void show_error(app& a, const std::string& message)
	{
		SDL_Log("%s", message.c_str());
		SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "OpenRayman", message.c_str(), a.window());
	}

	// A profiler report as lines of text: the frame, each zone's average and worst frame in
	// milliseconds, then the counters per frame.
	std::vector<std::string> profile_lines(const app& a, const game::profiler::report& r)
	{
		using game::profiler::zone;
		using game::profiler::counter;
		auto at = [&](zone z) { return std::size_t(z); };
		std::vector<std::string> lines;
		lines.push_back(std::format("{:.0f} fps  {:.2f} ms  worst {:.2f}", r.frames / r.seconds, r.average_ms[at(zone::frame)], r.worst_ms[at(zone::frame)]));
		#ifdef NDEBUG
		constexpr const char* build_kind = "release";
#else
		constexpr const char* build_kind = "debug build (about 6x slower)";
#endif
		lines.push_back(std::format("vsync {}  cap {}  {}", vsync_name(a.vsync), a.fps_limit ? std::to_string(a.fps_limit) : "off", build_kind));
		lines.push_back("");
		lines.push_back("              avg   worst");
		for(std::size_t i = 1; i < std::size_t(zone::count); i++)
		{
			zone z = zone(i);
			// Parts of the scripts' ticks are indented under them.
			bool part = z >= zone::brains && z <= zone::upkeep;
			std::string label = (part ? (z == zone::actor_floor ? "    " : "  ") : "") + std::string(game::profiler::name(z));
			lines.push_back(std::format("{:<12}{:>6.2f}{:>8.2f}", label, r.average_ms[i], r.worst_ms[i]));
		}
		lines.push_back("");
		for(std::size_t i = 0; i < std::size_t(counter::count); i++)
			lines.push_back(std::format("{:<18}{:>8.1f}", game::profiler::name(counter(i)), r.per_frame[i]));
		return lines;
	}

	// The report as a texture, 8-pixel glyphs on a dark backing, drawn each frame until the next.
	void update_profile_texture(app& a, const std::vector<std::string>& lines)
	{
		std::size_t longest = 0;
		for(const std::string& line : lines)
			longest = std::max(longest, line.size());
		const int w = int(longest) * 8 + 8, h = int(lines.size()) * 10 + 6;
		const std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> surface(
			SDL_CreateSurface(w, h, SDL_PIXELFORMAT_ABGR8888), SDL_DestroySurface);
		if(!surface) return;
		const std::unique_ptr<SDL_Renderer, decltype(&SDL_DestroyRenderer)> renderer(
			SDL_CreateSoftwareRenderer(surface.get()), SDL_DestroyRenderer);
		if(auto* text = renderer.get())
		{
			SDL_SetRenderDrawColor(text, 0, 0, 0, 170);
			SDL_RenderClear(text);
			SDL_SetRenderDrawColor(text, 230, 230, 230, 255);
			for(std::size_t i = 0; i < lines.size(); i++)
				SDL_RenderDebugText(text, 4, 4 + float(i) * 10, lines[i].c_str());
			SDL_RenderPresent(text);
			const auto new_texture = a.device->create_texture({std::uint32_t(w), std::uint32_t(h),
				std::span(static_cast<const std::uint8_t*>(surface->pixels), std::size_t(w) * std::size_t(h) * 4)});
			if(a.profile_texture)
				a.device->destroy_texture(a.profile_texture);
			a.profile_texture = new_texture;
			a.profile_width = w;
			a.profile_height = h;
		}
	}

	void draw_profile(app& a, int w, int h)
	{
		if(!a.show_profile || !a.profile_texture || w <= 0 || h <= 0)
			return;
		// Whole pixels, twice the size on big windows; top left.
		const float scale = h >= 1000 ? 2.0f : 1.0f;
		const float right = -1 + 2 * a.profile_width * scale / w, bottom = 1 - 2 * a.profile_height * scale / h;
		a.device->bind_pipeline(a.profiler_pipeline);
		a.device->set_quad_rect({-1, bottom, right, 1});
		a.device->use_texture_unit_zero();
		a.device->bind_texture(a.profile_texture);
		a.device->draw(0, 4);
	}

	// Once a second: the overlay's text and the log's row.
	void take_profile(app& a)
	{
		auto report = game::profiler::take_report();
		if(!report)
			return;
		if(a.show_profile)
			update_profile_texture(a, profile_lines(a, *report));
		if(a.profile_log)
		{
			using game::profiler::zone;
			using game::profiler::counter;
			a.profile_log << std::format("{:.3f},{},{}", report->seconds, report->frames, vsync_name(a.vsync));
			for(std::size_t i = 0; i < std::size_t(zone::count); i++)
				a.profile_log << std::format(",{:.3f},{:.3f}", report->average_ms[i], report->worst_ms[i]);
			for(std::size_t i = 0; i < std::size_t(counter::count); i++)
				a.profile_log << std::format(",{:.1f}", report->per_frame[i]);
			a.profile_log << "\n";
			a.profile_log.flush();
		}
	}

	std::string format_time(double seconds)
	{
		int s = static_cast<int>(seconds);
		return std::format("{}:{:02}", s / 60, s % 60);
	}

	void update_title(app& a)
	{
		std::string title = std::format("OpenRayman {}", version);
		if(!a.game)
			title += " - press O to choose your Rayman 2 folder";
		else if(!a.dev_tools)
		{
			if(!a.level_error.empty())
				title += " (ERROR: " + a.level_error + ")";
			if(a.recording.active())
				title += " | RECORDING (F10 to stop)";
		}
		else if(a.mode == app::view::level)
		{
			const auto& levels = a.game->game_dsb().levels;
			title += std::format(" - [{}/{}] {}", a.level_index + 1, levels.size(), levels[a.level_index]);
			if(a.level_error.empty())
				title += std::format(" ({} triangles)", a.level_stats.triangles);
			else
				title += " (ERROR: " + a.level_error + ")";
			title += " | WASD move, hold right mouse to look, PgUp/PgDn level, T textures, P copy position, L lighting, F6/F7 luminosity, F4/F5 actor state, G scripts";
			if(!a.actor_note.empty())
				title += " | " + a.actor_note;
			if(a.recording.active())
				title += " | RECORDING (F10 to stop)";
		}
		else if(!a.textures.empty())
		{
			const texture_ref& ref = a.textures[a.texture_index];
			title += std::format(" - [{}/{}] {}", a.texture_index + 1, a.textures.size(), ref.entry->path);
			if(a.texture_error.empty())
				title += std::format(" ({}x{})", a.texture_width, a.texture_height);
			else
				title += " (ERROR: " + a.texture_error + ")";
		}
		if(a.music && a.music_index)
		{
			title += std::format(" | music [{}/{}] {} {}/{}{}", *a.music_index + 1, a.music_files.size(),
				a.music_files[*a.music_index].stem().string(), format_time(a.music->position()),
				format_time(a.music->length()), a.music->paused() ? " (paused)" : "");
		}
		SDL_SetWindowTitle(a.window(), title.c_str());
	}

	void show_texture(app& a, std::size_t index)
	{
		if(a.textures.empty())
			return;
		a.texture_index = index;
		if(a.texture)
		{
			a.device->destroy_texture(a.texture);
			a.texture = {};
		}

		const texture_ref& ref = a.textures[index];
		try
		{
			gf_texture gf = decode_gf(ref.archive->read(*ref.entry));
			a.texture = a.device->create_texture({gf.width, gf.height, gf.rgba});
			a.texture_width = gf.width;
			a.texture_height = gf.height;
			a.texture_error.clear();
		}
		catch(const render_device_error&) { throw; }
		catch(const std::exception& e)
		{
			a.texture_error = e.what();
		}
		update_title(a);
	}

	void play_music(app& a, std::size_t index)
	{
		if(!a.music || a.music_files.empty())
			return;
		a.music_index = index;
		try
		{
			a.music->play(a.music_files[index]);
		}
		catch(const std::exception& e)
		{
			SDL_Log("Could not play %s: %s", a.music_files[index].string().c_str(), e.what());
		}
		update_title(a);
	}

	// The game reads the keyboard through DirectInput, whose scan codes number the keys by where they
	// are on a US keyboard, as SDL's do. 0 for keys the game has no code for.
	std::uint8_t game_key(SDL_Scancode s)
	{
		static const std::uint8_t letters[26] = { 0x1E, 0x30, 0x2E, 0x20, 0x12, 0x21, 0x22, 0x23, 0x17, 0x24, 0x25, 0x26, 0x32,
			0x31, 0x18, 0x19, 0x10, 0x13, 0x1F, 0x14, 0x16, 0x2F, 0x11, 0x2D, 0x15, 0x2C }; // A..Z
		static const std::uint8_t keypad[10] = { 0x4F, 0x50, 0x51, 0x4B, 0x4C, 0x4D, 0x47, 0x48, 0x49, 0x52 }; // 1..9, 0
		if(s >= SDL_SCANCODE_A && s <= SDL_SCANCODE_Z)
			return letters[s - SDL_SCANCODE_A];
		if(s >= SDL_SCANCODE_1 && s <= SDL_SCANCODE_0)
			return std::uint8_t(0x02 + (s - SDL_SCANCODE_1));
		if(s >= SDL_SCANCODE_F1 && s <= SDL_SCANCODE_F10)
			return std::uint8_t(0x3B + (s - SDL_SCANCODE_F1));
		if(s >= SDL_SCANCODE_KP_1 && s <= SDL_SCANCODE_KP_0)
			return keypad[s - SDL_SCANCODE_KP_1];
		switch(s)
		{
		case SDL_SCANCODE_ESCAPE: return 0x01;
		case SDL_SCANCODE_MINUS: return 0x0C;
		case SDL_SCANCODE_EQUALS: return 0x0D;
		case SDL_SCANCODE_BACKSPACE: return 0x0E;
		case SDL_SCANCODE_TAB: return 0x0F;
		case SDL_SCANCODE_LEFTBRACKET: return 0x1A;
		case SDL_SCANCODE_RIGHTBRACKET: return 0x1B;
		case SDL_SCANCODE_RETURN: return 0x1C;
		case SDL_SCANCODE_LCTRL: return 0x1D;
		case SDL_SCANCODE_SEMICOLON: return 0x27;
		case SDL_SCANCODE_APOSTROPHE: return 0x28;
		case SDL_SCANCODE_GRAVE: return 0x29;
		case SDL_SCANCODE_LSHIFT: return 0x2A;
		case SDL_SCANCODE_BACKSLASH: return 0x2B;
		case SDL_SCANCODE_COMMA: return 0x33;
		case SDL_SCANCODE_PERIOD: return 0x34;
		case SDL_SCANCODE_SLASH: return 0x35;
		case SDL_SCANCODE_RSHIFT: return 0x36;
		case SDL_SCANCODE_KP_MULTIPLY: return 0x37;
		case SDL_SCANCODE_LALT: return 0x38;
		case SDL_SCANCODE_SPACE: return 0x39;
		case SDL_SCANCODE_CAPSLOCK: return 0x3A;
		case SDL_SCANCODE_NUMLOCKCLEAR: return 0x45;
		case SDL_SCANCODE_SCROLLLOCK: return 0x46;
		case SDL_SCANCODE_KP_MINUS: return 0x4A;
		case SDL_SCANCODE_KP_PLUS: return 0x4E;
		case SDL_SCANCODE_KP_PERIOD: return 0x53;
		case SDL_SCANCODE_F11: return 0x57;
		case SDL_SCANCODE_F12: return 0x58;
		case SDL_SCANCODE_KP_ENTER: return 0x9C;
		case SDL_SCANCODE_RCTRL: return 0x9D;
		case SDL_SCANCODE_KP_DIVIDE: return 0xB5;
		case SDL_SCANCODE_RALT: return 0xB8;
		case SDL_SCANCODE_HOME: return 0xC7;
		case SDL_SCANCODE_UP: return 0xC8;
		case SDL_SCANCODE_PAGEUP: return 0xC9;
		case SDL_SCANCODE_LEFT: return 0xCB;
		case SDL_SCANCODE_RIGHT: return 0xCD;
		case SDL_SCANCODE_END: return 0xCF;
		case SDL_SCANCODE_DOWN: return 0xD0;
		case SDL_SCANCODE_PAGEDOWN: return 0xD1;
		case SDL_SCANCODE_INSERT: return 0xD2;
		case SDL_SCANCODE_DELETE: return 0xD3;
		default: return 0;
		}
	}

	void run_ticks(app& a, double seconds);
	void sync_generated(app& a);
	bool smooth_motion_enabled(const app& a);
	float smooth_motion_alpha(const app& a);
	void reset_smooth_motion(app& a);
	void snapshot_tick_placements(app& a, bool force_snap);
	void stand_in_hold_tick(app& a);
	void snap_actor_snapshot(app& a, std::uint32_t super_object);

	// Opens a pad SDL just announced, gives it the first free game pad number, and closes it when
	// it goes away or when the viewer quits.
	void open_pad(app& a, SDL_JoystickID id)
	{
		if(std::ranges::any_of(a.pads, [&](const app::pad_slot& p) { return p.id == id; }))
			return;
		SDL_Gamepad* handle = SDL_OpenGamepad(id);
		if(!handle)
		{
			SDL_Log("Could not open gamepad %u: %s", unsigned(id), SDL_GetError());
			return;
		}
		std::size_t pad = 0;
		while(std::ranges::any_of(a.pads, [&](const app::pad_slot& p) { return p.pad == pad; }))
			pad++;
		if(pad >= openrayman::game::input::pad_count)
		{
			SDL_Log("More than %zu gamepads; %s is left alone", openrayman::game::input::pad_count, SDL_GetGamepadName(handle));
			SDL_CloseGamepad(handle);
			return;
		}
		a.pads.push_back({ id, handle, pad });
		SDL_Log("Gamepad %zu: %s", pad, SDL_GetGamepadName(handle));
	}

	void close_pad(app& a, SDL_JoystickID id)
	{
		auto found = std::ranges::find_if(a.pads, [&](const app::pad_slot& p) { return p.id == id; });
		if(found == a.pads.end())
			return;
		if(a.input)
			a.input->release_pad(found->pad);
		if(found->handle)
		{
			if(a.rumble_until) { SDL_RumbleGamepad(found->handle, 0, 0, 0); SDL_RumbleGamepadTriggers(found->handle, 0, 0, 0); }
			SDL_CloseGamepad(found->handle);
		}
		a.pads.erase(found);
	}

	void close_pads(app& a)
	{
		stop_rumble(a);
		for(const app::pad_slot& p : a.pads)
			if(p.handle)
				SDL_CloseGamepad(p.handle);
		a.pads.clear();
	}

	// How SDL's standard gamepad maps onto the game's pad 0, from what the game's input actions test
	// (`ortool input`, docs/formats/input.md): button 11 jumps (and goes back in menus), 10 shoots
	// (and confirms), 12/13 turn the camera (Q/W), 15 is the J action, 14 or axis 6 pushed below -50
	// is action 12 (as Ctrl and Z); axes 4/5 move, -100..100 for a full push.
	namespace pad_map
	{
		constexpr std::pair<SDL_GamepadButton, std::size_t> buttons[] = {
			{ SDL_GAMEPAD_BUTTON_SOUTH, 11 },          // A: jump
			{ SDL_GAMEPAD_BUTTON_WEST, 14 },           // X: recentre the camera (action 12), as with Ray2Fix
			{ SDL_GAMEPAD_BUTTON_EAST, 10 },           // B: shoot
			{ SDL_GAMEPAD_BUTTON_NORTH, 15 },          // Y: the J action
			{ SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, 12 },  // camera left (Q)
			{ SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, 13 }, // camera right (W); both: action 18 (Num0)
			{ SDL_GAMEPAD_BUTTON_LEFT_STICK, 14 },     // action 12
			// Ours (user, 2026-12-13): Right Stick click -> End (actions 19, 120: snap camera behind Rayman).
			// Reassigned from action 12 (which already has West, LT, RT and Left Stick click).
			{ SDL_GAMEPAD_BUTTON_RIGHT_STICK, openrayman::game::input::camera_reset_button },
			// Ours (user, 2026-12-07): Select / Back / View / Share / Create / Minus -> F1 (Murfy help, Knowledge of the World).
			{ SDL_GAMEPAD_BUTTON_BACK, openrayman::game::input::select_button },
		};
		// Ours, as modern games do (user, 2026-11-25): while a menu is open A confirms (button 10)
		// and B goes back (11); the game's data has it the other way round (B confirms, A backs).
		// Dialogue pages and cutscene skips are not done by swapping buttons: see feed_pad.
		constexpr std::pair<SDL_GamepadButton, std::size_t> menu_buttons[] = {
			{ SDL_GAMEPAD_BUTTON_SOUTH, 10 },
			{ SDL_GAMEPAD_BUTTON_EAST, 11 },
		};

		// About 15% of the stick's travel counts as centred, so a worn stick doesn't walk Rayman.
		constexpr std::int32_t dead_zone = 32768 * 15 / 100;

		// A stick's value with the dead zone around 0, rising from 0 at its edge to full.
		inline std::int32_t with_dead_zone(std::int32_t value)
		{
			std::int32_t magnitude = value < 0 ? -value : value;
			if(magnitude <= dead_zone)
				return 0;
			std::int32_t scaled = (magnitude - dead_zone) * 32767 / (32767 - dead_zone);
			return value < 0 ? -scaled : scaled;
		}
	}

	bool menu_open(const app& a);

	// Feeds one open pad's whole state into the game's pad, read from SDL after any of its events
	// and every tick (so a menu opening or closing switches the layout): the buttons above, A and B
	// swapped while a menu is open; the left stick as axes 4/5 (up is negative, as in DirectInput),
	// the d-pad overriding them (the menus read the stick's axes; buttons 15/14, which the data's
	// actions 101/102 name, reach no script); either trigger as axis 6 pushed negative; Start as
	// the Esc key (pause). A button held while the layout changes counts as let go until it is, so
	// the A that confirmed Resume doesn't also jump.
	void feed_pad(app& a, const app::pad_slot& p)
	{
		if(!a.input || !a.playing)
			return;
		const bool menu = menu_open(a);
		// A dialogue page on screen (typing or at its blue arrow) counts too, the Hall of Doors' and
		// other talks outside letterboxed scenes, but only while Rayman can't move.
		const bool held_page = !menu && a.vm && game::page_holds_player(*a.vm);
		const bool cutscene = held_page || (!menu && a.vm && a.cutscene_skip.available(*a.vm));
		const int layout = menu ? 1 : 0;
		std::uint32_t held = 0;
		for(int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT && b < 32; b++)
			if(SDL_GetGamepadButton(p.handle, SDL_GamepadButton(b))) held |= 1u << b;
		if(layout != p.layout) { p.layout = layout; p.masked = held; }
		p.masked &= held;
		auto pressed = [&](SDL_GamepadButton b) { return int(b) >= 0 && int(b) < 32 && (held & ~p.masked & (1u << int(b))) != 0; };
		std::array<bool, openrayman::game::input::pad_button_count> down{};
		for(const auto& [sdl, game] : pad_map::buttons)
			if(!(menu && (sdl == SDL_GAMEPAD_BUTTON_EAST || sdl == SDL_GAMEPAD_BUTTON_SOUTH)))
				down[game] = down[game] || pressed(sdl);
		if(menu)
			for(const auto& [sdl, game] : pad_map::menu_buttons)
				down[game] = down[game] || pressed(sdl);
		// Ours (user, 2026-12-07): Raycap, the score screen after a level, says "press Enter to
		// continue" and waits for button 10 (B in the data). A presses it too, as in modern games;
		// B still works.
		if(a.game && a.level_index < a.game->game_dsb().levels.size() &&
			std::ranges::equal(a.game->game_dsb().levels[a.level_index], std::string_view("Raycap"),
				[](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); }))
			down[10] = down[10] || pressed(SDL_GAMEPAD_BUTTON_SOUTH);
		const bool naming = editing_save_name(a);
		down[game::menu_name_editor::start_button] = naming && pressed(SDL_GAMEPAD_BUTTON_START);
		// Ours (user, 2026-11-28): A stays jump (button 11) everywhere outside the menus. While a
		// cutscene can be skipped, or a dialogue page shows with Rayman held, the action that turns
		// pages and skips (21: Space, Num1, button 10 = B in the data) also takes A, so A goes on as
		// in modern games and B still works as in the original. Swapping A to B here before broke
		// the Hall of Doors, where a page shows while Rayman may still jump into a door. Which presses
		// are for the page and which jump: dialogue_button.h.
		const auto a_does = p.page_a.update(cutscene, held_page && game::page_takes_jump(*a.vm), pressed(SDL_GAMEPAD_BUTTON_SOUTH));
		down[openrayman::game::input::page_button] = a_does.page;
		a.input->set_extra_button(21, p.pad, openrayman::game::input::page_button, true);
		if(!menu && !a_does.jump) down[11] = false;
		// Ours (user, 2026-12-07): Back / Select acts as F1 (actions 22 and 23, which only test
		// keyboard F1 in the data): hold next to a stone to call Murfy back, or press/hold for
		// the Knowledge of the World screen.
		if(p.pad == 0)
		{
			a.input->set_extra_button(22, p.pad, openrayman::game::input::select_button, true);
			a.input->set_extra_button(23, p.pad, openrayman::game::input::select_button, true);
			a.input->set_extra_button(19, p.pad, openrayman::game::input::camera_reset_button, true);
			a.input->set_extra_button(120, p.pad, openrayman::game::input::camera_reset_button, true);
		}
		auto axis = [&](SDL_GamepadAxis sdl) { return std::int32_t(SDL_GetGamepadAxis(p.handle, sdl)); };
		// Our choice, as in most games: the right stick pushed past half way left or right turns
		// the camera like Q / W, within what the level's camera allows. Pushed right it presses button
		// 12 (Q), left 13 (W): Q swings the camera so the view turns right (user, 2026-11-14).
		const std::int32_t turn = axis(SDL_GAMEPAD_AXIS_RIGHTX);
		down[12] = down[12] || turn > 16384;
		down[13] = down[13] || turn < -16384;
		std::int32_t x = pad_map::with_dead_zone(axis(SDL_GAMEPAD_AXIS_LEFTX));
		std::int32_t y = pad_map::with_dead_zone(axis(SDL_GAMEPAD_AXIS_LEFTY));
		if(pressed(SDL_GAMEPAD_BUTTON_DPAD_LEFT)) x = -32768;
		if(pressed(SDL_GAMEPAD_BUTTON_DPAD_RIGHT)) x = 32767;
		if(pressed(SDL_GAMEPAD_BUTTON_DPAD_UP)) y = -32768;
		if(pressed(SDL_GAMEPAD_BUTTON_DPAD_DOWN)) y = 32767;
		// Knowledge of the World (behaviour 10) reads keyboard-only arrow actions 2..5 (Up, Down,
		// Right, Left) with no reflex, so feed pad 0's d-pad / left stick into them while it is open.
		const bool knowledge = a.vm && a.pause_controller && game::pause_knowledge_open(*a.vm, a.pause_controller);
		// Ours (user, 2026-12-20): the bonus level's race (Bonux, node 8 macro 0) speeds Rayman up
		// for each alternate press of actions 25 and 26, which the data gives as keyboard Left/Right
		// or pad buttons 10/11 (B/A) only, so the d-pad and the left stick did nothing. Feed them in
		// there through the same spare slots, left to 25 and right to 26.
		const bool bonus_race = a.game && a.level_index < a.game->game_dsb().levels.size() &&
			std::ranges::equal(a.game->game_dsb().levels[a.level_index], std::string_view("Bonux"),
				[](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); });
		if(p.pad == 0)
		{
			down[openrayman::game::input::knowledge_up_button] = knowledge && y < -16384;
			down[openrayman::game::input::knowledge_down_button] = knowledge && y > 16384;
			down[openrayman::game::input::knowledge_right_button] = (knowledge || bonus_race) && x > 16384;
			down[openrayman::game::input::knowledge_left_button] = (knowledge || bonus_race) && x < -16384;
			a.input->set_extra_button(2, p.pad, openrayman::game::input::knowledge_up_button, knowledge);
			a.input->set_extra_button(3, p.pad, openrayman::game::input::knowledge_down_button, knowledge);
			a.input->set_extra_button(4, p.pad, openrayman::game::input::knowledge_right_button, knowledge);
			a.input->set_extra_button(5, p.pad, openrayman::game::input::knowledge_left_button, knowledge);
			a.input->set_extra_button(25, p.pad, openrayman::game::input::knowledge_left_button, bonus_race);
			a.input->set_extra_button(26, p.pad, openrayman::game::input::knowledge_right_button, bonus_race);
		}
		for(std::size_t b = 0; b < down.size(); b++)
			a.input->set_pad_button(p.pad, b, down[b]);
		a.input->set_pad_axis(p.pad, 4, x);
		a.input->set_pad_axis(p.pad, 5, y);
		// SDL's triggers read 0..32767; the game wants the combined trigger axis below -50%.
		std::int32_t trigger = std::max(axis(SDL_GAMEPAD_AXIS_LEFT_TRIGGER), axis(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER));
		a.input->set_pad_axis(p.pad, 6, -trigger);
		if(p.pad == 0 && SDL_GetGamepadButton(p.handle, SDL_GAMEPAD_BUTTON_START) != p.start)
		{
			p.start = !p.start;
			if(p.start) p.start_as_escape = !naming;
			if(p.start_as_escape) a.input->set_key(0x01, p.start);
		}
	}

	// Runs the game's scripts for `seconds`, in ticks of 1/60 s, then shows the states they picked.
	// An error outside one actor's scripts (input, placing the actors) is logged and the scripts
	// stop, rather than closing the viewer.
	void load_level(app& a, std::size_t index);

	// The loading screen's timing: fade in, the rest of the 3 s, fade out (user, 2026-11-16). The fade
	// out over the new level is twice as quick as the fade in (user and a Revolution decomp author,
	// 2026-11-21).
	constexpr float loading_fade = 0.5f, loading_fade_out = 0.2f, loading_hold = 2.0f;

	// The picture the level's own DSB names for its loading screen (its vignette section), one of
	// them at random as the spec says ("Random<VigLoadLearn,1,1,VigLoadMisc,1,6>"); the Hall of
	// Doors names the wide Rayman.gf. Empty when it names none or Vignette.cnt lacks it.
	std::string loading_picture_for(const app& a, const std::string& level)
	{
		if(!a.game || !a.loading) return {};
		try
		{
			auto folder = a.game->directory("levels");
			if(!folder) return {};
			// The scripts' level names don't match the disk's casing ("learn_10" vs Learn_10/Learn_10.dsb),
			// which only matters on Linux and Android.
			const auto found = find_case_insensitive(*folder, level + "/" + level + ".dsb");
			if(!found) return {};
			const fs::path file = *found;
			std::vector<std::string> candidates;
			for(const auto& vignette : parse_dsb(read_file(file)).vignettes)
				for(const auto& picture : vignette.pictures)
					if(a.loading->has_picture(picture))
						candidates.push_back(picture);
			// Ours: the level's own picture when it has one; the game also draws from the six
			// general VigLoadMisc ones, so the Woods of Light could show a pirate ship (user,
			// 2026-11-16). A level with two of its own (Water, Whale) still picks between them.
			auto general = [](const std::string& picture) { return picture.starts_with("VigLoadMisc"); };
			if(std::ranges::any_of(candidates, [&](const std::string& picture) { return !general(picture); }))
				std::erase_if(candidates, general);
			if(candidates.empty()) return {};
			return candidates[std::size_t(SDL_rand(Sint32(candidates.size())))];
		}
		catch(const std::exception& e)
		{
			SDL_Log("Loading picture for %s: %s", level.c_str(), e.what());
			return {};
		}
	}

	// Procedures 86/87 asked for another level (the menu's New Game asks for Jail_10): load it as
	// a new game would reach it, with the story words the scripts left in Fix.
	void change_requested_level(app& a)
	{
		if(!a.vm || a.vm->level_request.empty() || !a.game)
			return;
		std::string name = a.vm->level_request;
		a.vm->level_request.clear();
		const auto& levels = a.game->game_dsb().levels;
		const auto requested = openrayman::game::requested_level(levels, name);
		if(!requested)
		{
			SDL_Log("The scripts asked for level %s, which Game.dsb doesn't list", name.c_str());
			return;
		}
		const auto found = levels.begin() + std::ptrdiff_t(*requested);
		const std::uint32_t entrance = openrayman::game::remembered_entrance(a.vm->entrance, name);
		// New Game: the slot writer's flag, or simply the Menu sending the game to the pirate ship (the
		// only way the menu reaches it). The flag alone missed the second New Game after Abandon, which
		// kept Rayman's health from the last run (#161).
		const bool from_menu = std::ranges::equal(levels[a.level_index], std::string_view("Menu"), [](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); });
		const bool starting_new_game = a.saves->new_game || (from_menu && openrayman::game::only_new_game(*found));
		SDL_Log("Level change %s -> %s%s", levels[a.level_index].c_str(), found->c_str(), starting_new_game ? " (new game)" : "");
		// The Saving Lum belongs to the level it was shown in. Its fade stopped with the ticks under
		// the loading picture and finished in the next level (Jail_10's first frames, user 2026-11-24).
		a.saves->saving_ticks = 0;
		if(starting_new_game)
		{
			for(auto so : a.vm->actors()) a.vm->reset_variables(so, 0);
			a.level_progress.clear();
			a.saves->new_game = false;
		}
		a.saves->levels[a.game->game_dsb().levels[a.level_index]] = openrayman::game::capture_save_entries(*a.live, a.registry.level, a.registry.level_size);
		a.carried_story = a.vm->story_words(a.fix_actors);
		a.carried_entry = a.vm->menu_request;
		a.carried_general = openrayman::game::capture_save_entries(*a.live, a.registry.general, a.registry.general_size);
		a.carried_cages.reset();
		// Not into the Menu (Abandon), so they can't come back with a save it loads.
		const bool to_menu = std::ranges::equal(*found, std::string_view("Menu"), [](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); });
		if(a.world_controller && !starting_new_game && !to_menu)
		{
			a.carried_cages.emplace();
			for(std::size_t i = 0; i < a.carried_counter_variables.size(); i++)
				(*a.carried_cages)[i] = a.vm->get_variable(a.world_controller, a.carried_counter_variables[i]).as_int();
		}
		if(starting_new_game)
		{
			// A new game starts from Fix's own state even when the menu was reached from a game
			// (Abandon, Esc from the Hall): drop the story bits and the general block (health,
			// Lums, cages) the menu only inherited; keep what the menu's own scripts set.
			for(std::size_t i = 0; i < a.carried_story->size() && i < a.menu_inherited_story.size(); i++)
				(*a.carried_story)[i] &= ~a.menu_inherited_story[i];
			// The general block as the exe starts a new game (designer values reset, health 15/30),
			// the same one the New Game slot was written with.
			a.carried_general = openrayman::game::new_game_general(*a.vm, a.registry);
			// Health as Fix boots it (12/30: Rayman starts hurt in his cell), not the 15/30 menu
			// behaviour 16 writes into the New Game slot for a later Continue. A fresh launch had 12,
			// the reset gave 15 (user, 2026-11-21).
			if(a.menu_boot_general && a.menu_boot_general->size() == a.carried_general->size())
				for(const auto& e : a.registry.general)
					if(e.standard_offset && (*e.standard_offset == 0x21 || *e.standard_offset == 0x22))
						std::copy_n(a.menu_boot_general->begin() + e.offset, e.size, a.carried_general->begin() + e.offset);
		}
		a.level_progress[a.level_index] = openrayman::game::capture_save_entries(*a.live, a.registry.level, a.registry.level_size);
		if(a.saves->loaded)
		{
			// The menu loaded a slot (function 91): its levels replace this run's progress.
			a.saves->loaded = false;
			a.carried_cages.reset();
			a.level_progress.clear();
			for(const auto& [level, bytes] : a.saves->levels)
				if(auto at = std::ranges::find_if(levels, [&](const std::string& l) { return std::ranges::equal(l, level, [](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); }); }); at != levels.end())
					a.level_progress[std::size_t(at - levels.begin())] = bytes;
		}
		// A loaded slot seeds this session once. Subsequent loads keep the progress just made.
		a.save_slot = 0;
		a.new_game = true;
		a.from_hub = std::ranges::equal(levels[a.level_index], std::string_view("Mapmonde"), [](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); });
		load_level(a, std::size_t(found - levels.begin()));
		if(a.vm) a.vm->entrance = entrance;
	}

	void run_scripts(app& a, double seconds)
	{
		try
		{
			run_ticks(a, seconds);
		}
		catch(const std::exception& e)
		{
			SDL_Log("Scripts stopped at tick %ld: %s", a.tick, e.what());
			a.scripts = false;
			a.actor_note = "scripts stopped (see log)";
			update_title(a);
		}
	}

	// Whether the camera's sector hears an actor's (0x40A1F0, the actor sound type's per-listener
	// callback, called from 0x4520A0 once per microphone): yes for Rayman's own sounds (0x500578),
	// in the same sector, or when the camera sector's hearing list (sector data +0x48 first
	// element, +0x50 count; element: sector super object, flag, next) doesn't name the actor's
	// sector; no when it names it with flag 0. The distance curve never goes below 77 of 127, so
	// this is what keeps the chute fan (Jail_20 node 29) out of the starting cell (user,
	// 2026-11-08). The actor's sector is the one the wake pass follows; the camera's is the
	// smallest box that holds it (the renderer's), not yet the exe's own camera sector tracking.
	bool camera_hears(const app& a, std::uint32_t source)
	{
		if(!a.vm || !a.live || source == a.vm->main_actor())
			return true;
		const std::uint32_t from = a.vm->actor_sector(source);
		const auto camera = a.sound_sectors.sector_at({ a.camera.position.x, a.camera.position.y, a.camera.position.z });
		if(!from || !camera || *camera >= a.sound_sector_super_objects.size())
			return true;
		const std::uint32_t listener = a.sound_sector_super_objects[*camera];
		const std::uint32_t data = a.sound_sector_data[*camera];
		if(from == listener || !data || !a.live->contains(data + 0x48, 12))
			return true;
		std::uint32_t element = a.live->u32(data + 0x48);
		for(std::uint32_t n = a.live->u32(data + 0x50); n && element && a.live->contains(element, 12); n--, element = a.live->u32(element + 8))
			if(a.live->u32(element) == from)
				return a.live->u32(element + 4) != 0;
		return true;
	}

	// 0x459D30 / 0x459D80 supply the distance curve, camera_hears the sector gate. An actor may carry
	// its own pair of distances (actor +0x2C: saturation, fade, 16.16), which 0x415930 (the actor
	// sound type's +0x5C callback) hands on through 0x451F30 (info flag 0x10); the wave DLL's
	// _SND_fn_vParam3Dto2D (WAVMWBVR 0x1000B1E0) then uses them instead of Snd_Cpa.ini's 8 and 30.
	// Most carry a fade past 8 x saturation, so their sound does fall to nothing: the Jail_20 chute
	// fan (node 29: 8 and 80) is silent beyond 64 units, out of the starting cell, where the default
	// curve held it at 77/127 (user, 2026-11-08). Panning and the camera listener remain
	// approximations of the DLL's listener callbacks.
	struct placed_sound { float gain, pan, reach = 1; }; // reach: sound_player::place
	placed_sound sound_placement(const app& a, std::uint32_t source)
	{
		auto placed = a.live ? openrayman::game::global_placement(*a.live, source) : std::nullopt;
		if(!placed)
			return { 1.0f, 0.0f };
		glm::vec3 to = glm::vec3(placed->m[0][3], placed->m[1][3], placed->m[2][3]) - a.camera.position;
		// The sound's distance is the exe's quick estimate, not the straight line (0x45B2F0,
		// _SND_fn_rPseudoNormeVectorSnd: |x| and |y| combine as the larger plus half the smaller
		// (0x45B2C0), and that result with |z| the same way). It runs up to ~1.2x longer, so the
		// Jail_20 chute fan (64 units silent) is 67 away from the corridor, not 57 (card 114,
		// found by DeepSeek, confirmed in the decompilation).
		auto combine = [](float p, float q) { p = std::abs(p), q = std::abs(q); return p < q ? q + p / 2 : p + q / 2; };
		float distance = combine(combine(to.x, to.y), to.z);
		float straight = glm::length(to);
		float saturation = 8, fade = 30;
		if(std::uint32_t actor = a.vm ? a.vm->actor_of(source) : 0; actor && a.live->contains(actor + 0x2C, 4))
			if(std::uint32_t own = a.live->u32(actor + 0x2C); own && a.live->contains(own, 8))
			{
				saturation = float(std::int32_t(a.live->u32(own))) / 65536.0f;
				fade = float(std::int32_t(a.live->u32(own + 4))) / 65536.0f;
			}
		// Unheard from this sector: silent, but with its true reach, which a one-shot keeps.
		const float gain = camera_hears(a, source) ? game::sound_distance_volume(distance, saturation, fade) / 127.0f : 0.0f;
		float reach = 1;
		// Ours (docs/IMPROVEMENTS.md): the default curve never reaches silence (it holds 77/127 past
		// 30), so an actor without its own pair is heard across a whole level. One the exe stops
		// running when far (custom bits 0x4C0000; its Manhattan distance to Rayman at least standard
		// +0x33, see animation_player.cc) fades out from 3/4 of that distance and is silent past it.
		// The Learn_30 dancing Globox kids (nodes 7/8, 70) were heard from the far side of the lake,
		// where the real game only shows them up close (user, 2026-11-23).
		if(std::uint32_t actor = a.vm ? a.vm->actor_of(source) : 0; actor && a.live->contains(actor + 0x2C, 4) && !a.live->u32(actor + 0x2C))
			if(std::uint32_t standard = a.live->u32(actor + 4); standard && a.live->contains(standard + 0x24, 0x10)
				&& (a.live->u32(standard + 0x24) & 0x4C0000) && a.live->u8(standard + 0x33))
				if(auto main = openrayman::game::global_placement(*a.live, a.vm->main_actor()))
				{
					float manhattan = 0;
					for(int axis = 0; axis < 3; axis++)
						manhattan += std::abs(placed->m[axis][3] - main->m[axis][3]);
					const float far = a.live->u8(standard + 0x33);
					reach = std::clamp((far - manhattan) / (far * 0.25f), 0.0f, 1.0f);
				}
		glm::vec3 right = glm::cross(a.camera.forward(), glm::vec3(0, 0, 1));
		float pan = straight > 1e-3f && glm::length(right) > 1e-4f ? 0.8f * glm::dot(to / straight, glm::normalize(right)) : 0.0f;
		return { gain, pan, reach };
	}

	// The sector Rayman is in, as the scripts' wake pass follows him (0x4128D0: the sector he was in
	// and its neighbours, by priority), the same sector the exe keeps per actor. The lighting's
	// smallest box that holds him is only the fallback before that pass has run. With the smallest
	// box a jump into the Jail_20 chute came into it from the wrong sector, and the entry that starts
	// the chute music (from node 42 only) was skipped (user, 2026-11-08).
	std::optional<std::size_t> rayman_sector_now(const app& a)
	{
		if(a.vm)
			if(std::uint32_t followed = a.vm->actor_sector(a.vm->main_actor()))
			{
				auto i = std::ranges::find(a.sound_sector_super_objects, followed);
				if(i != a.sound_sector_super_objects.end())
					return std::size_t(i - a.sound_sector_super_objects.begin());
			}
		auto placed = a.live && a.vm ? openrayman::game::global_placement(*a.live, a.vm->main_actor()) : std::nullopt;
		if(!placed)
			return std::nullopt;
		return a.sound_sectors.sector_at({ placed->m[0][3], placed->m[1][3], placed->m[2][3] });
	}

	// When Rayman moves to another sector, that sector's sound list plays the entries for the sector
	// he came from or for any (0x412880: sector data +0x54 first element, +0x5C count; an element is
	// the sector come from or null, the event slot the .snd files filled, the next element). The
	// exe follows the actor at 0x4FF764 there, taken to be Rayman: in a recorded first visit
	// Learn_10's music changed when the hand-over moved him from the intro's sector into the woods'.
	void play_sector_sounds(app& a)
	{
		auto now = rayman_sector_now(a);
		if(!now || now == a.rayman_sector)
			return;
		std::optional<std::size_t> before = std::exchange(a.rayman_sector, now);
		std::uint32_t data = a.sound_sector_data[*now];
		if(!data || !a.sounds || !a.live->contains(data + 0x54, 12))
			return;
		std::uint32_t from = before ? a.sound_sector_super_objects[*before] : 0;
		std::uint32_t element = a.live->u32(data + 0x54);
		for(std::uint32_t n = a.live->u32(data + 0x5C); n && element && a.live->contains(element, 12); n--)
		{
			std::uint32_t wanted = a.live->u32(element);
			if(!wanted || wanted == from)
			{
				auto event = a.live->u32(element + 4);
				if(event) a.vm->current_channel_1_event = event;
				a.sounds->request(event, 0, 1.0f, 0.0f, -1);
			}
			element = a.live->u32(element + 8);
		}
	}

	void update_visibility(app& a, const glm::mat4& view_projection)
	{
		if(!a.vm || !a.live)
			return;
		const glm::mat4 rows = glm::transpose(view_projection);
		const glm::vec4 planes[] = {
			rows[3] + rows[0], rows[3] - rows[0], rows[3] + rows[1], rows[3] - rows[1], rows[3] + rows[2]
		};
		game::visibility_frustum frustum;
		for(std::size_t i = 0; i < frustum.size(); ++i)
			frustum[i] = { { planes[i].x, planes[i].y, planes[i].z }, planes[i].w };
		// Perspective clip W is forward camera depth.
		game::update_visibility(*a.vm, frustum, { { rows[3].x, rows[3].y, rows[3].z }, rows[3].w });
	}

	// The same from the game camera, even when a tick has no preceding draw. The game draws
	// a frame after every tick, also behind its loading and near-black covers. A wake marks the
	// actors of a fresh sector out of view, and without a frame those that think only in view
	// (custom bit 0x1000: Learn_10's portal, node 77) stayed asleep.
	void update_game_camera_visibility(app& a)
	{
		if(!a.live || !a.camera_super_object || !a.window())
			return;
		auto placed = openrayman::game::global_placement(*a.live, a.camera_super_object);
		if(!placed)
			return;
		const auto [w, h] = a.device->drawable_size();
		glm::vec3 eye(placed->m[0][3], placed->m[1][3], placed->m[2][3]);
		glm::vec3 back(-placed->m[0][1], -placed->m[1][1], -placed->m[2][1]);
		glm::vec3 top(placed->m[0][2], placed->m[1][2], placed->m[2][2]);
		if(w <= 0 || h <= 0 || glm::length(back) < 1e-4f || glm::length(top) < 1e-4f)
			return;
		glm::mat4 projection = glm::perspective(0.9f, float(w) / float(h), 0.1f, 2000.0f);
		a.vm->seen_from = { eye.x, eye.y, eye.z }; // Lums wake with the first look at their room
		const glm::vec3 forward = glm::normalize(back);
		update_visibility(a, projection * openrayman::view_from(eye, forward, glm::normalize(top)));
		if(a.playing && a.cutscene_skip.running())
		{
			a.camera.position = eye;
			a.camera.yaw = std::atan2(forward.y, forward.x);
			a.camera.pitch = std::asin(std::clamp(forward.z, -1.0f, 1.0f));
		}
	}

	// --place: Rayman at x, y, z turned by yaw degrees (at load, or at a later tick with @seconds,
	// e.g. after a level's opening scene has let go of him).
	void place_main_actor(app& a)
	{
		const auto& p = *a.start_place;
		float angle = p[3] * 0.01745329252f, c = std::cos(angle), s = std::sin(angle);
		game::write_transform(*a.live, a.vm->main_actor(), {p[0], p[1], p[2]}, {-s,c,0,-c,-s,0,0,0,1});
	}

	void run_ticks(app& a, double seconds)
	{
		if(!a.vm || !a.scripts)
			return;
		constexpr double tick = 1.0 / 60.0;
		a.script_clock += seconds;
		int ticks = 0;
		bool any_skipping = false;
		while(a.script_clock >= tick)
		{
			const bool skipping = a.cutscene_skip.running();
			any_skipping = any_skipping || skipping;
			a.script_clock -= tick;
			// A slow frame runs at most a few ticks and lets the rest go, so the game slows down
			// instead of falling further behind. A long --time at load may run up to 10 minutes.
			const int tick_limit = skipping ? game::cutscene_skip::ticks_per_batch
				: (a.screenshot || a.last_frame == 0 ? 36000 : 4 * a.fast_forward);
			if(++ticks > tick_limit)
			{
				a.script_clock = 0;
				break;
			}
			if(a.camera_super_object && !a.playing)
			{
				// Its -Y axis looks where ours does, Z as close to up as that allows.
				glm::vec3 y = -a.camera.forward();
				glm::vec3 x = glm::cross(y, glm::vec3(0, 0, 1));
				x = glm::length(x) > 1e-4f ? glm::normalize(x) : glm::vec3(1, 0, 0);
				glm::vec3 z = glm::cross(x, y);
				affine placed;
				for(int r = 0; r < 3; r++)
				{
					placed.m[r][0] = x[r];
					placed.m[r][1] = y[r];
					placed.m[r][2] = z[r];
					placed.m[r][3] = a.camera.position[r];
				}
				openrayman::game::set_global_placement(*a.live, a.camera_super_object, placed);
			}
			if(a.input)
			{
				if(!a.held_keys.empty())
				{
					std::array<bool, 256> down{};
					for(const app::held_key& h : a.held_keys)
						down[h.key] = down[h.key] || (a.tick >= h.from && a.tick < h.to);
					for(const app::held_key& h : a.held_keys)
						a.input->set_key(h.key, down[h.key]);
				}
				for(const app::pad_slot& p : a.pads)
					feed_pad(a, p);
				a.input->step();
				const bool was_choice = a.saves->confirmation ? a.saves->confirmation_choice : a.saves->choice;
				const bool was_cancel = a.saves->confirmation_cancel;
				const bool prompt = a.saves->confirmation || a.saves->question || a.saves->explaining;
				const auto menu = read_menu_input(a);
				const bool answered = prompt && ((menu.confirm && !a.saves->enter_down) || (menu.back && !a.saves->escape_down));
				openrayman::game::update_save_ui(*a.saves, openrayman::game::save_root(), menu.left || ((a.saves->confirmation || a.saves->question) && menu.up),
					menu.right || ((a.saves->confirmation || a.saves->question) && menu.down), menu.confirm, menu.back);
				if(prompt && (was_choice != (a.saves->confirmation ? a.saves->confirmation_choice : a.saves->choice) || was_cancel != a.saves->confirmation_cancel)) a.vm->play_sound(game::menu_move_sound, 0, 119, -1);
				if(answered && !a.saves->confirmation) a.vm->play_sound(game::menu_confirm_sound, 0, 119, -1);
			}
			a.tick++;
			// Ticks run with no frame drawn in between (a --time run, a cutscene skip's batches) refresh
			// the visibility a frame would, including actors woken by a sector change.
			if(a.silent_run || skipping) update_game_camera_visibility(a);
			if(skipping) a.animation_time += tick;
			const bool placed_main = a.start_place && a.start_place_tick > 0 && a.tick == a.start_place_tick;
			if(placed_main)
				place_main_actor(a);
			const bool check_rumble = rumble_allowed(a) && !a.vm->restart_requested;
			const auto before = check_rumble ? game::sample_rumble(*a.vm, a.rumble_rayman, a.rumble_world) : game::rumble_sample{};
			{
				game::profiler::scope timed_step(game::profiler::zone::step);
				// A script error names the node it stopped at (an actor that throws retries there every
				// tick, so each actor and node is logged once); F10 recordings get it in sounds.txt, which
				// is how a rare stall (Ski_60's death rule, card 242) can be pinned down.
				openrayman::game::step(*a.vm, a.thinkers, [&a](std::uint32_t self, const std::exception& e) {
					static std::set<std::pair<std::uint32_t, std::uint32_t>> logged;
					const std::uint32_t node = a.vm->last_node();
					if(!logged.insert({ self, node }).second) return;
					SDL_Log("Script error, actor 0x%08X at node 0x%08X: %s", self, node, e.what());
					if(a.recording.active())
						a.recording.sounds << std::format("tick {} script error actor 0x{:08X} node 0x{:08X}: {}\n", a.tick, self, node, e.what());
				});
			}
			// The tick may have opened the name screen: take it over now, before it is drawn
			// (otherwise the stock three-letter screen shows for a frame, user 2026-11-30).
			if(a.menu_controller)
				a.name_editor.sync(*a.vm, a.menu_controller, a.saves->confirmation &&
					(a.saves->confirmation_kind == 1 || a.saves->confirmation_kind == 2));
			// Our Yes/No question: the butterfly (or the pause Lum) perches on the selected answer.
			if(a.saves->confirmation && a.saves->confirmation_actor && !a.saves->confirmation_submitted)
			{
				const auto [x, y] = game::menu_perch(game::confirmation_slots(*a.saves, a.vm->language),
					a.saves->confirmation_cancel ? 5 : a.saves->confirmation_choice ? 2 : 3);
				const bool paused = a.vm->paused();
				a.vm->set_variable(a.saves->confirmation_actor, paused ? 46u : 53u, game::value::integer(x));
				a.vm->set_variable(a.saves->confirmation_actor, paused ? 47u : 54u, game::value::integer(y));
			}
			// Cutscene landings that rumble (rumble.h, landing_cue): followed every tick, skips included,
			// so a skipped fall doesn't fire afterwards.
			if(a.game && a.live && !a.landing_cue_fired && a.landing_cue_ticks++ < 600)
			{
				const auto& level = a.game->game_dsb().levels[a.level_index];
				for(int node : game::landing_cue_nodes(level))
				{
					// The node is the scene node, as frames.txt numbers actors (not the actor list's index,
					// which sounds.txt and the cutscene cues use).
					std::uint32_t so = 0;
					for(std::size_t i = 0; i < a.actors.actors.size() && i < a.super_object_at.size(); ++i)
						if(int(a.actors.actors[i].node) == node) { so = a.super_object_at[i]; break; }
					if(!so) continue;
					const auto placed = openrayman::game::global_placement(*a.live, so);
					if(!placed) continue;
					const float z = placed->m[2][3];
					auto watched = a.fall_watch.find(node);
					if(watched != a.fall_watch.end())
					{
						const float drop = watched->second.first - z;
						if(rumble_ready(a))
							if(auto event = game::landing_cue(level, node, watched->second.second, drop))
							{
								play_rumble(a, *event);
								a.landing_cue_fired = true;
							}
						watched->second = {z, drop};
					}
					else
						a.fall_watch[node] = {z, 0.0f};
				}
			}
			// The menus' Site entry goes; the version sits in the corner instead (user, 2026-11-30).
			if(a.menu_controller || a.pause_controller)
			{
				const bool menu = a.menu_controller ? game::drop_site_entry(*a.vm, a.menu_controller, false)
					: a.vm->paused() && game::drop_site_entry(*a.vm, a.pause_controller, true);
				game::show_menu_version(a.vm->screen_text(), menu);
				if(a.menu_controller && !a.options_ui.active)
					a.menu_continue.sync(*a.vm, a.menu_controller);
			}
			if(!rumble_ready(a))
				stop_rumble(a);
			else if(check_rumble)
			{
				const auto after = game::sample_rumble(*a.vm, a.rumble_rayman, a.rumble_world);
				const auto swing = game::swing_pulse(a.swing, before, after);
				if(auto event = game::detect_rumble(before, after, a.vm->main_actor_landing_speed))
					play_rumble(a, *event);
				else if(swing)
					play_rumble(a, *swing);
				else if(after.sliding && (a.tick - a.slide_pulse_tick >= game::slide_pulse_ticks || a.tick < a.slide_pulse_tick))
				{
					play_rumble(a, {game::rumble_moment::slide});
					a.slide_pulse_tick = a.tick;
				}
			}
			// The ride behind Ssssam (rumble.h, on_tow): the rider is the main actor then, not Rayman.
			{
				bool towing = false;
				if(a.game && rumble_ready(a) && !a.vm->restart_requested && a.vm->main_actor() != a.rumble_rayman)
				{
					const std::uint32_t rider = a.vm->main_actor();
					for(std::size_t i = 0; i < a.actors.actors.size() && i < a.super_object_at.size(); ++i)
						if(a.super_object_at[i] == rider)
						{
							const double sprayed = a.vm->particles().last_streaks(rider);
							towing = game::on_tow(a.game->game_dsb().levels[a.level_index], int(a.actors.actors[i].node),
								sprayed < 0 ? -1.0 : a.vm->clock() / 1000.0 - sprayed);
							break;
						}
				}
				// Renewed a little before it ends; after a stronger pulse, as soon as that is over.
				if(towing && SDL_GetTicks() + 200 >= a.rumble_until)
					play_rumble(a, {game::rumble_moment::tow});
				else if(a.towing && !towing && a.rumble_priority == game::rumble_priority(game::rumble_moment::tow))
					stop_rumble(a);
				a.towing = towing;
			}
			// A cutscene's growing rumble: the strength of the moment, renewed before the last pulse ends
			// and after any stronger one.
			if(a.swell)
			{
				const float strength = rumble_ready(a) ? game::swell_intensity(*a.swell, int(a.tick - a.swell_tick)) : 0.0f;
				if(strength <= 0)
				{
					if(a.rumble_priority == game::rumble_priority(game::rumble_moment::swell)) stop_rumble(a);
					a.swell.reset();
				}
				else if(SDL_GetTicks() + 200 >= a.rumble_until)
					play_rumble(a, {game::rumble_moment::swell, strength});
			}
			// A row of knocks: each its own short pulse, gone after a skip or a level change.
			if(!a.clicks.empty())
			{
				if(!rumble_ready(a) || a.clicks.front() > a.tick + 120) a.clicks.clear();
				else if(a.clicks.front() <= a.tick)
				{
					play_rumble(a, {game::rumble_moment::click});
					std::erase_if(a.clicks, [&](long at) { return at <= a.tick; });
				}
			}
			// The Hall of Doors' player (not Fix Rayman, so the samples above don't run there): its
			// jump into a door's swirl and its way out of one.
			// Its node is the scene tree's (ortool brain's numbering), not the actor list's.
			std::uint32_t hall_player = 0;
			if(a.game && rumble_ready(a))
				for(std::size_t i = 0; i < a.actors.actors.size() && i < a.super_object_at.size(); ++i)
					if(a.actors.actors[i].node == 28) { hall_player = a.super_object_at[i]; break; }
			if(hall_player)
			{
				const auto read = normal_behaviour(*a.live, hall_player);
				const int now = read.list && read.behaviour >= read.list ? int((read.behaviour - read.list) / 0xC) : -1;
				// The way out (behaviour 5) can already run on the first tick we see.
				if(now != a.hall_behaviour && (a.hall_behaviour >= 0 || now == 5))
					if(auto event = game::hall_rumble(a.game->game_dsb().levels[a.level_index], 28, now))
						play_rumble(a, *event);
				a.hall_behaviour = now;
			}
			// Our choice (docs/IMPROVEMENTS.md): a level that opens with a cutscene starts with its bars already
			// in. The bars' actor (the one calling procedure 314; Fix's world actor) grows its var60 by 0.4
			// a millisecond towards 195 (var58, small bars) or 325.417 (var57, large) and clears the request
			// when it gets there, so setting var60 to the target finishes the slide at once.
			if(a.bars_in_place > 0)
			{
				a.bars_in_place--;
				if(const std::uint32_t bars = a.vm->view_bounds_actor)
				{
					const bool small = a.vm->get_variable(bars, 58).as_int() != 0;
					const bool large = a.vm->get_variable(bars, 57).as_int() != 0;
					if((small || large) && !a.vm->get_variable(bars, 59).as_int())
					{
						const float target = small ? 195.0f : 325.417f;
						a.vm->set_variable(bars, 60, openrayman::game::value::real(target));
						auto& view = a.vm->world_view_bounds();
						view.top = int(target * 0.23076923f);
						view.bottom = 1000 - int(target);
						a.bars_in_place = 0;
					}
				}
			}
			if((a.trace.active() || a.recording.rayman) && a.vm)
			{
				std::string held;
				if(a.input)
					for(int k = 1; k < 256; k++)
						if(a.input->key(std::uint8_t(k)))
							held += (held.empty() ? "" : ",") + openrayman::key_name(std::uint16_t(k));
				if(a.trace.active())
					a.trace.tick(*a.live, a.vm->main_actor(), a.vm->clock(), held);
				if(a.recording.rayman)
					a.recording.rayman->tick(*a.live, a.vm->main_actor(), a.vm->clock(), held);
			}
			if(std::exchange(a.vm->stop_sounds_requested, false))
			{
				if(a.sounds) a.sounds->stop_effects();
				a.sound_sources.clear();
			}
			// A level change waits for the frame to finish (change_requested_level).
			if(a.vm->quit_requested || !a.vm->level_request.empty())
			{
				snapshot_tick_placements(a, true);
				a.script_clock = 0;
				break;
			}
			// Screenshots and the --time run at load stay silent.
			const auto factor_gain = [](int amount) { return float(std::clamp(amount, 0, 127)) / 127.0f; };
			const float music_volume = float(a.options.music) / 10.0f * factor_gain(int(a.vm->script_volume[1])) * factor_gain(a.vm->sound_channel_1_factor.value_or(127));
			const float effects_volume = float(a.options.effects) / 10.0f * factor_gain(int(a.vm->script_volume[0])) * factor_gain(a.vm->sound_channel_0_factor.value_or(127));
			if(a.sounds) a.sounds->set_volumes(music_volume, effects_volume, a.vm->sound_channel_0_factors);
			if(a.music) a.music->set_gain(music_volume * a.sound_gain);
			for(const auto& request : a.vm->take_sounds())
				if(a.sounds && !a.screenshot && !a.silent_run)
				{
					if(request.procedure == 426 || request.procedure == 427)
					{
						a.sounds->pause_group(request.procedure == 426);
						continue;
					}
					// Procedure 115 and animations sound from their actor; 117..119 have no emitter
					// (0x4691E0 passes -1; 0x4520A0 centres them).
					if(request.procedure == 115 || request.procedure == 0)
					{
						auto [gain, pan, reach] = sound_placement(a, request.source);
						// OPENRAYMAN_SOUND_LOG=<file>: each actor sound as it starts, its node, gain and pan.
						static std::ofstream sound_log = [] {
							const char* p = std::getenv("OPENRAYMAN_SOUND_LOG");
							return p && *p ? std::ofstream(p) : std::ofstream();
						}();
						if(sound_log.is_open() || a.recording.active())
						{
							auto node = std::ranges::find(a.super_object_at, request.source);
							auto placed = openrayman::game::global_placement(*a.live, request.source);
							float distance = placed ? glm::length(glm::vec3(placed->m[0][3], placed->m[1][3], placed->m[2][3]) - a.camera.position) : -1.0f;
							const std::string line = std::format("tick {} node {} event 0x{:08X} gain {:.3f} pan {:.2f} distance {:.1f} hears {}\n", a.tick,
								node == a.super_object_at.end() ? -1 : int(node - a.super_object_at.begin()), request.event, gain * reach, pan, distance,
								camera_hears(a, request.source) ? 1 : 0);
							if(sound_log.is_open())
								sound_log << line << std::flush;
							if(a.recording.active())
								a.recording.sounds << line;
						}
						// An animation's sound event (procedure 0) doesn't stack on its own still-playing voice.
						a.sounds->request(request.event, request.source, gain, pan, request.selector, request.procedure == 0, reach);
						a.sound_sources.insert(request.source);
						if(a.game && rumble_ready(a))
						{
							auto node = std::ranges::find(a.super_object_at, request.source);
							// The sound can start again before it ends; knocks too close to feel apart count once.
							for(const int after : game::cutscene_clicks(a.game->game_dsb().levels[a.level_index], request.event))
								if(std::ranges::none_of(a.clicks, [&](long at) { return std::abs(at - (a.tick + after)) < 4; }))
									a.clicks.push_back(a.tick + after);
							std::ranges::sort(a.clicks);
							if(a.swell && a.swell->stop == request.event)
							{
								// Its last pulse too, or it would hum on for up to 0.4 s after the sound.
								if(a.rumble_priority == game::rumble_priority(game::rumble_moment::swell)) stop_rumble(a);
								a.swell.reset();
							}
							if(node != a.super_object_at.end())
								if(auto grows = game::cutscene_swell(a.game->game_dsb().levels[a.level_index], int(node - a.super_object_at.begin()), request.event))
								{
									a.swell = game::within_sound(*grows, a.sounds->audible_seconds(request.event));
									a.swell_tick = a.tick;
								}
							if(node != a.super_object_at.end())
								if(auto event = game::cutscene_rumble(a.game->game_dsb().levels[a.level_index], int(node - a.super_object_at.begin()), request.event))
									play_rumble(a, game::within_sound(*event, a.sounds->audible_seconds(request.event)));
							// Sounds that rumble wherever they play (the mushroom bounce, explosions), fading with
							// the source's distance from Rayman.
							float from_rayman = -1.0f;
							const auto source = openrayman::game::global_placement(*a.live, request.source);
							const auto rayman = openrayman::game::global_placement(*a.live, a.vm->main_actor());
							if(source && rayman)
								from_rayman = glm::length(glm::vec3(source->m[0][3], source->m[1][3], source->m[2][3]) -
									glm::vec3(rayman->m[0][3], rayman->m[1][3], rayman->m[2][3]));
							if(auto event = game::sound_rumble(request.event, gain * reach, from_rayman))
								play_rumble(a, game::within_sound(*event, a.sounds->audible_seconds(request.event)));
						}
					}
					else
						a.sounds->request(request.event, 0, 1.0f, 0.0f, request.selector);
				}
			if(!a.screenshot && !a.silent_run)
				play_sector_sounds(a);
			if(a.camera_log && a.playing && a.camera_super_object)
			{
				auto camera = openrayman::game::global_placement(*a.live, a.camera_super_object);
				auto player = openrayman::game::global_placement(*a.live, a.vm->main_actor());
				if(camera && player)
				{
					glm::vec3 c(camera->m[0][3], camera->m[1][3], camera->m[2][3]);
					glm::vec3 p(player->m[0][3], player->m[1][3], player->m[2][3]);
					float speed = a.camera_log_previous ? glm::length(c - *a.camera_log_previous) * 60.0f : 0.0f;
					a.camera_log << std::format("{},{:.6f},{:.6f},{:.6f},{:.6f},{:.6f},{:.6f},{:.6f},{:.6f}\n",
						a.tick, p.x, p.y, p.z, c.x, c.y, c.z, glm::length(c - p), speed);
					a.camera_log_previous = c;
				}
			}
			else
				a.camera_log_previous.reset();
			if(!skipping && !a.silent_run)
			{
				snapshot_tick_placements(a, false);
				stand_in_hold_tick(a);
				if(placed_main && a.vm->main_actor())
					snap_actor_snapshot(a, a.vm->main_actor());
			}
			if(skipping)
			{
				a.cutscene_skip.update(*a.vm, cutscene_skip_blocked(a));
				if(!a.cutscene_skip.running())
				{
					a.script_clock = 0;
					break;
				}
			}
		}
		game::profiler::scope timed_upkeep(game::profiler::zone::upkeep);
		if(any_skipping || a.silent_run)
			snapshot_tick_placements(a, true);
		else if(ticks == 0)
			sync_generated(a);
		if(a.sounds)
			for(auto it = a.sound_sources.begin(); it != a.sound_sources.end();)
			{
				// An actor taken out of the world or hidden falls silent (the big-nosed flier buzzed on
				// after it flew off and put itself away). Hidden, not frozen: the ambient emitters
				// (Learn_10 nodes 31, 32) carry custom bit 14 and must keep playing.
				std::uint32_t source = *it;
				if(a.vm && (a.vm->removed(source) || (a.live->contains(source + 0x30, 4) && (a.live->u32(source + 0x30) & 0x2))))
				{
					a.sounds->stop_source(source);
					it = a.sound_sources.erase(it);
					continue;
				}
				// On leaving the active world, the exe stops every voice of the actor, including
				// one-shots already playing (0x40B410 -> 0x453040 -> 0x451DC0).
				if(a.vm && !a.vm->active(source))
				{
					a.sounds->stop_source(source, true);
					it = a.sound_sources.erase(it);
					continue;
				}
				auto [gain, pan, reach] = sound_placement(a, source);
				a.sounds->place(source, gain, pan, reach);
				// F10 recordings: every half second, each actor still sounding, as the sound log
				// numbers it, with its gain and distance now (loops started before the recording).
				// OPENRAYMAN_SOUNDING_LOG=<file> writes the same lines outside a recording.
				static std::ofstream sounding_log = [] {
					const char* p = std::getenv("OPENRAYMAN_SOUNDING_LOG");
					return p && *p ? std::ofstream(p) : std::ofstream();
				}();
				if((a.recording.active() || sounding_log.is_open()) && a.tick % 30 == 0)
				{
					auto node = std::ranges::find(a.super_object_at, source);
					auto placed = openrayman::game::global_placement(*a.live, source);
					float distance = placed ? glm::length(glm::vec3(placed->m[0][3], placed->m[1][3], placed->m[2][3]) - a.camera.position) : -1.0f;
					const std::string line = std::format("tick {} sounding node {} gain {:.3f} pan {:.2f} distance {:.1f} hears {} camera sector 0x{:X}\n", a.tick,
						node == a.super_object_at.end() ? -1 : int(node - a.super_object_at.begin()), gain * reach, pan, distance, camera_hears(a, source) ? 1 : 0,
						a.camera_super_object && a.vm ? a.vm->actor_sector(a.camera_super_object) : 0u);
					if(a.recording.active())
						a.recording.sounds << line;
					if(sounding_log.is_open())
						sounding_log << line << std::flush;
				}
				++it;
			}
		// Where each actor is now: scripts move and turn them.
		for(std::size_t i = 0; i < a.actors.actors.size() && i < a.super_object_at.size(); i++)
			if(auto placed = openrayman::game::global_placement(*a.live, a.super_object_at[i]))
				a.actors.actors[i].world = *placed;
		// Our smoothing (Visual improvements, card 173): on a round trunk the wall hold turns Rayman to
		// each new face in one go and shifts him by up to 0.2 (0x4394A0), as the game does. Only what
		// is drawn eases into it: the axes over about 0.06 s, and the shift as a fading offset. The
		// game state is untouched.
		if(a.vm && a.options.visual_improvements)
			for(std::size_t i = 0; i < a.actors.actors.size() && i < a.super_object_at.size(); i++)
			{
				if(a.super_object_at[i] != a.vm->main_actor()) continue;
				openrayman::affine& w = a.actors.actors[i].world;
				auto& e = a.climb_ease;
				const bool holding = a.vm->get_variable(a.super_object_at[i], 9).as_int() == 22;
				if(!holding || !e.active)
				{
					e = { holding, w, w, {} };
					break;
				}
				float turned = 0;
				for(int r = 0; r < 3; r++)
					for(int c = 0; c < 3; c++)
						turned = std::max(turned, std::abs(w.m[r][c] - e.last.m[r][c]));
				const glm::vec3 step(w.m[0][3] - e.last.m[0][3], w.m[1][3] - e.last.m[1][3], w.m[2][3] - e.last.m[2][3]);
				// A turn's shift is drawn as no move at all at first; it then fades in.
				if(turned > 0.01f && glm::length(step) < 0.5f)
				{
					e.offset -= step;
					if(i < a.actor_snapshots.size())
						a.actor_snapshots[i].snap(w);
				}
				e.last = w;
				const float keep = std::exp(-float(seconds) / 0.06f);
				e.offset *= keep;
				for(int c = 0; c < 3; c++)
				{
					glm::vec3 axis(e.shown.m[0][c], e.shown.m[1][c], e.shown.m[2][c]);
					const glm::vec3 target(w.m[0][c], w.m[1][c], w.m[2][c]);
					axis = target + (axis - target) * keep;
					if(float l = glm::length(axis), want = glm::length(target); l > 1e-6f)
						axis *= want / l;
					for(int r = 0; r < 3; r++) e.shown.m[r][c] = axis[r];
				}
				const float alpha = smooth_motion_alpha(a);
				const openrayman::affine base = (alpha < 1.0f && i < a.actor_snapshots.size() && a.actor_snapshots[i].valid)
					? a.actor_snapshots[i].blended(alpha) : w;
				for(int r = 0; r < 3; r++) e.shown.m[r][3] = base.m[r][3] + e.offset[r];
				break;
			}
		// The current state is the first word after the initial state in the actor's 3D data.
		for(std::size_t i = 0; i < a.actors.actors.size() && i < a.actor_at.size(); i++)
		{
			actor_set::entry& actor = a.actors.actors[i];
			std::uint32_t data = a.live->u32(a.actor_at[i]);
			if(!data || i >= a.state_addresses.size() || a.shown_actors.contains(actor.node))
				continue;
			std::uint32_t current = a.live->u32(data + 4);
			const auto& states = a.state_addresses[i];
			for(std::size_t k = 0; k < states.size() && k < actor.states.size(); k++)
			{
				if(states[k] == current)
				{
					// It loops if it names itself as what comes after; with nothing after it, it holds
					// its last frame (0x40E800 sets +0x8E and the animation stops updating).
					std::uint32_t after = a.live->u32(current + 0x20);
					actor.loops = after == current;
				}
				if(states[k] == current && actor.state != k)
				{
					actor.state = k;
					actor.animation = actor.states[k];
					a.state_since[i] = a.animation_time;
				}
			}
		}
	}

	// Poses every actor at the current animation time and hands the parts to the renderer.
	// Gives every live generated actor an entry to draw it with: one per pool slot, made the first
	// time the slot is used, showing its current object list.
	void sync_generated(app& a)
	{
		const auto& slots = a.vm->generated().slots();
		a.generated_entry.resize(slots.size());
		for(std::size_t k = 0; k < slots.size(); k++)
		{
			const auto& slot = slots[k];
			if(!slot.creator)
				continue;
			auto look = std::ranges::find(a.generated_looks, slot.model, &app::generated_look::model);
			if(look == a.generated_looks.end())
				continue;
			if(!a.generated_entry[k])
			{
				a.generated_entry[k] = a.actors.actors.size();
				a.actors.actors.push_back(look->entry);
				a.actor_at.push_back(0);
				a.super_object_at.push_back(0);
				a.state_addresses.emplace_back();
				a.state_since.push_back(a.animation_time);
			}
			std::size_t i = *a.generated_entry[k];
			actor_set::entry& entry = a.actors.actors[i];
			if(a.actor_at[i] != a.vm->actor_of(slot.super_object) || a.super_object_at[i] != slot.super_object)
			{
				entry = look->entry;
				a.actor_at[i] = a.vm->actor_of(slot.super_object);
				a.super_object_at[i] = slot.super_object;
				a.state_addresses[i] = look->state_addresses;
			}
			// What its parts look like: the object list procedure 94 picked (3D data +0x10), else its own.
			std::uint32_t data = a.live->u32(a.actor_at[i]);
			std::uint32_t list = data ? a.live->u32(data + 0x10) : 0;
			if(!look->lists.contains(list))
				list = data ? a.live->u32(data + 0x0C) : 0;
			if(auto found = look->lists.find(list); found != look->lists.end())
			{
				entry.meshes = found->second.first;
				entry.scales = found->second.second;
			}
		}
	}

	// Taken out of the world by its scripts (procedure 139), or hidden: super object flag 0x2 (+0x30),
	// which scripts set with procedure 312. Learn_10's tutorial controller (node 69) hides the
	// Rayman-shaped double (node 71) and the caged Lum (node 70) this way until the tutorial
	// starts, and node 45 the end cutscene's actors; we drew them all.
	bool hidden(const app& a, std::uint32_t super_object)
	{
		if(a.vm->removed(super_object))
			return true;
		if(a.live->contains(super_object + 0x30, 4) && (a.live->u32(super_object + 0x30) & 0x2))
			return true;
		// Screen objects a menu put aside (procedure 413, 0x45BA60) leave the screen pass until it
		// closes: the HUD's Rayman head and counters behind the pause menu.
		if(a.vm->screen_object_stacked(super_object)) return true;
		// The pause menu (procedure 504): the actor draw 0x44B1B0 shows only actors whose custom
		// bits carry 0x100000, the menu's own (its swirling background among them).
		if(a.vm->effects_paused)
		{
			std::uint32_t actor = a.vm->actor_of(super_object);
			std::uint32_t standard = actor ? a.live->u32(actor + 4) : 0;
			if(!standard || !(a.live->u32(standard + 0x24) & 0x100000))
				return true;
		}
		// World actor visibility (0x45C450) requires standard +0x29 bit 4, maintained by
		// the wake/sleep pass. Screen objects use the separate 0x45CC80/0x45CA30 pass.
		if(a.vm->screen_objects().contains(super_object)) return false;
		if(!a.vm->active(super_object)) return true;
		// Respect the actor-specific visibility result even inside the renderer's far plane.
		const auto actor = a.vm->actor_of(super_object);
		const auto standard = actor ? a.live->u32(actor + 4) : 0;
		// Visual improvements: actors with their own distance limit (Lums, the Globox kids) stay
		// drawn from afar; their scripts still pause past the limit as in the game (card 245).
		// But one the far gate froze mid-move (Ski_10's piranha mid-jump) is hidden as in the game.
		if(a.options.visual_improvements) return a.vm->frozen_in_motion(super_object);
		return standard && (a.live->u32(standard + 0x24) & 0x200800) == 0x200800;
	}

	// An environment switch set to "0".
	bool env_off(const char* name)
	{
		const char* value = std::getenv(name);
		return value && std::string_view(value) == "0";
	}

	bool smooth_motion_enabled(const app& a)
	{
		if(a.screenshot || !a.vm || !a.scripts)
			return false;
		return a.smooth_motion_env_set ? a.smooth_motion_env : a.options.visual_improvements;
	}

	float smooth_motion_alpha(const app& a)
	{
		if(!smooth_motion_enabled(a))
			return 1.0f;
		return float(std::clamp(a.script_clock * 60.0, 0.0, 1.0));
	}

	void reset_smooth_motion(app& a)
	{
		a.actor_snapshots.clear();
		a.generated_generations.clear();
		a.camera_snapshot.reset();
		a.smooth_restart_count = 0;
	}

	void snap_actor_snapshot(app& a, std::uint32_t super_object)
	{
		if(!a.live || !super_object)
			return;
		auto placed = openrayman::game::global_placement(*a.live, super_object);
		for(std::size_t i = 0; i < a.super_object_at.size() && i < a.actor_snapshots.size(); ++i)
			if(a.super_object_at[i] == super_object)
			{
				if(placed) a.actor_snapshots[i].snap(*placed);
				else a.actor_snapshots[i].reset();
			}
	}

	// Visual improvements: cutscene stand-ins appear only with the cut. A cutscene director (Jail_20's
	// chute end, nodes 3/8) puts its Rayman stand-in where Rayman is and shows it, and only a tick
	// later tells the camera actor to switch (custom bit); the camera cuts the tick after that. The
	// original shows the stand-in beside Rayman for a frame or two before the cut (user, 2026-12-06).
	// An actor that comes on screen somewhere other than where it last stood is kept off for that
	// tick; if the camera's custom bits change while one is kept off, the picture holds (Rayman
	// still in it, no stand-in) until the camera cuts, for at most a few ticks.
	void stand_in_hold_tick(app& a)
	{
		auto& s = a.stand_in;
		const std::size_t n = std::min(a.actors.actors.size(), a.super_object_at.size());
		s.was_visible.resize(n, 0);
		s.last_place.resize(n);
		s.held.assign(n, 0);
		s.held_until.resize(n, -1);
		const bool on = a.vm && a.live && a.scripts && a.playing && a.options.visual_improvements;
		std::uint32_t camera_custom = 0;
		if(on && a.camera_super_object)
			if(const std::uint32_t actor = a.vm->actor_of(a.camera_super_object))
				if(const std::uint32_t standard = a.live->u32(actor + 4))
					camera_custom = a.live->u32(standard + 0x24);
		const bool camera_changed = camera_custom != s.camera_custom;
		s.camera_custom = camera_custom;
		const bool cut = on && a.vm->camera_motion().cut_this_tick;
		const bool was_holding = s.picture_until >= a.tick;
		if(cut || !on)
		{
			s.picture_until = -1;
			std::ranges::fill(s.held_until, -1);
		}
		const bool holding_picture = s.picture_until >= a.tick;
		bool appeared = false;
		for(std::size_t i = 0; i < n; ++i)
		{
			const std::uint32_t so = a.super_object_at[i];
			const bool visible = on && so && !hidden(a, so);
			std::optional<glm::vec3> place;
			if(on && so)
				if(auto placed = openrayman::game::global_placement(*a.live, so))
					place = glm::vec3(placed->m[0][3], placed->m[1][3], placed->m[2][3]);
			// Generated actors (Rayman's shots, node 0) start wherever their maker is, far from where the
			// slot's last one ended: that's not a stand-in (Bast_22, user, 2026-12-07).
			const bool generated = std::ranges::find(a.generated_entry, std::optional<std::size_t>(i)) != a.generated_entry.end();
			if(visible && !generated && !s.was_visible[i] && !cut && so != a.vm->main_actor() &&
				place && s.last_place[i] && glm::distance(*place, *s.last_place[i]) > 2.0f)
			{
				// Kept off until the cut, or at most 6 ticks: the director may tell the camera a tick
				// or two later than usual, and one tick alone still let it show (card 225).
				s.held_until[i] = a.tick + 6;
				appeared = true;
				SDL_Log("Tick %ld: node %u came on screen away from where it stood; kept off this tick", a.tick, unsigned(a.actors.actors[i].node));
			}
			s.held[i] = s.held_until[i] >= a.tick;
			s.was_visible[i] = visible;
			s.last_place[i] = place;
		}
		if(appeared || std::ranges::any_of(s.held, [](char h) { return h != 0; }))
			s.kept_off_tick = a.tick;
		// Kept off this tick or the last and the camera is being switched now: hold until the cut,
		// or at most 6 ticks if none comes.
		if(on && !cut && !holding_picture && camera_changed && s.kept_off_tick >= a.tick - 1)
		{
			s.picture_until = a.tick + 6;
			SDL_Log("Tick %ld: the camera is switching; the picture holds until it cuts", a.tick);
		}
		if(cut && was_holding)
			SDL_Log("Tick %ld: the camera cut; the picture moves on", a.tick);
	}

	bool stand_in_held(const app& a, std::size_t i)
	{
		return i < a.stand_in.held.size() && a.stand_in.held[i];
	}

	bool picture_held(const app& a)
	{
		return a.stand_in.picture_until >= a.tick;
	}

	// The rumble a scene still had to come: it ends with its level, or when the level starts over.
	void forget_scene_rumble(app& a)
	{
		a.swell.reset();
		a.clicks.clear();
		a.towing = false;
	}

	void snapshot_tick_placements(app& a, bool force_snap)
	{
		if(!a.vm || !a.live)
			return;
		if(a.vm->restart_count != a.smooth_restart_count)
		{
			a.smooth_restart_count = a.vm->restart_count;
			force_snap = true;
			forget_scene_rumble(a);
		}
		const auto& slots = a.vm->generated().slots();
		a.generated_generations.resize(slots.size(), 0);
		std::vector<bool> generated_reborn(slots.size(), false);
		for(std::size_t k = 0; k < slots.size(); ++k)
		{
			if(slots[k].creator)
			{
				if(a.generated_generations[k] != slots[k].generation)
				{
					a.generated_generations[k] = slots[k].generation;
					generated_reborn[k] = true;
				}
			}
			else
			{
				a.generated_generations[k] = 0;
				if(k < a.generated_entry.size() && a.generated_entry[k] && *a.generated_entry[k] < a.actor_snapshots.size())
					a.actor_snapshots[*a.generated_entry[k]].reset();
			}
		}
		sync_generated(a);
		a.actor_snapshots.resize(a.actors.actors.size());
		for(std::size_t k = 0; k < slots.size() && k < a.generated_entry.size(); ++k)
			if(generated_reborn[k] && a.generated_entry[k] && *a.generated_entry[k] < a.actor_snapshots.size())
				a.actor_snapshots[*a.generated_entry[k]].reset();

		const bool camera_cut = force_snap || !a.playing || a.vm->camera_motion().cut_this_tick;
		if(a.camera_super_object)
		{
			if(auto placed = openrayman::game::global_placement(*a.live, a.camera_super_object))
				a.camera_snapshot.advance(*placed, camera_cut);
			else
				a.camera_snapshot.reset();
		}
		else
			a.camera_snapshot.reset();

		for(std::size_t i = 0; i < a.actors.actors.size() && i < a.super_object_at.size(); ++i)
		{
			const std::uint32_t so = a.super_object_at[i];
			if(!so || hidden(a, so))
			{
				a.actor_snapshots[i].reset();
				continue;
			}
			if(auto placed = openrayman::game::global_placement(*a.live, so))
			{
				const bool snap_actor = force_snap || (camera_cut && a.vm->screen_objects().contains(so));
				a.actor_snapshots[i].advance(*placed, snap_actor);
			}
			else
				a.actor_snapshots[i].reset();
		}
	}

	openrayman::affine drawn_actor_world(const app& a, std::size_t i, float alpha)
	{
		if(a.vm && a.options.visual_improvements && a.climb_ease.active &&
			i < a.super_object_at.size() && a.super_object_at[i] == a.vm->main_actor())
			return a.climb_ease.shown;
		if(alpha < 1.0f && i < a.actor_snapshots.size() && a.actor_snapshots[i].valid)
			return a.actor_snapshots[i].blended(alpha);
		return a.actors.actors[i].world;
	}

	// Visual improvements (card #220): Ly's cage in Bast_22 shows one still bolt (node 30, state 2).
	// Now and then, node 22's machine arc (animation 329, 23 frames at 30/s) flickers over it, shrunk
	// to the cage (0.3), turned and placed a little differently each time. Gone with the bolt once Ly is freed.
	void draw_cage_arc(const app& a, const openrayman::affine& bolt, const posed_part& shell, std::optional<std::size_t> sector,
		std::vector<posed_part>& parts, std::vector<bool>& screen_parts, std::vector<std::optional<std::uint8_t>>& colour_sets,
		std::vector<bool>& no_lights, std::vector<std::optional<std::size_t>>& sectors)
	{
		constexpr std::uint16_t arc_animation = 329;
		constexpr double frames = 23, rate = 30;
		const auto source = std::ranges::find(a.actors.actors, std::size_t(22), &actor_set::entry::node);
		if(source == a.actors.actors.end() || arc_animation >= a.bank.animations.size()) return;
		// Three arcs on their own timers: one from the base (big), two off the shell (small, pointing
		// outward), since the cage hurts Rayman and should look it (user, 2026-12-04).
		// Played fast, so each is a short zap like lightning rather than a crawl (user, 2026-12-04): the
		// shell arcs at 3.5 times (about 0.2 s), the base arc at twice (about 0.4 s).
		struct slot { double cycle_length; std::uint32_t seed; bool shell; double speed; };
		constexpr slot slots[] = { {2.8, 0x9E37u, false, 2.0}, {1.9, 0x51EDu, true, 3.5}, {2.3, 0xC0DEu, true, 3.5} };
		for(const auto& sl : slots)
		{
			const double t = a.animation_time;
			const auto cycle = std::uint32_t(std::max(0.0, t) / sl.cycle_length);
			std::uint32_t h = cycle * 2654435761u + sl.seed;
			h ^= h >> 16; h *= 0x7FEB352Du; h ^= h >> 15; h *= 0x846CA68Bu; h ^= h >> 16;
			const double into = t - (cycle * sl.cycle_length + (h % 1000) / 1000.0 * (sl.cycle_length - 0.9));
			if(into < 0 || into * rate * sl.speed >= frames) continue;
			const float angle = float((h >> 10) % 360) * 3.14159265f / 180.0f;
			openrayman::affine world;
			if(!sl.shell)
			{
				// Up from the base, under the bolt's axis.
				const float size = 0.13f, c = std::cos(angle) * size, s = std::sin(angle) * size;
				openrayman::affine local;
				local.m = { { { c, -s, 0, 0 }, { s, c, 0, 0 }, { 0, 0, size, -1.5f } } };
				world = bolt * local;
			}
			else
			{
				// From a corner of the bolt's own mesh as drawn (so on the cage), striking away from its
				// centre (user, 2026-12-04: smaller, from the cage, outward).
				if(shell.mesh >= a.actors.meshes.size()) continue;
				const auto& corners = a.actors.meshes[shell.mesh].vertices;
				if(corners.empty()) continue;
				const openrayman::vec3 at = shell.world.apply(corners[(h >> 4) % corners.size()]);
				const openrayman::vec3 centre = shell.world.apply({0, 0, 0});
				float zx = at[0] - centre[0], zy = at[1] - centre[1], zz = at[2] - centre[2];
				const float length = std::sqrt(zx * zx + zy * zy + zz * zz);
				if(length < 1e-3f) continue;
				zx /= length; zy /= length; zz /= length;
				// Any axis across the strike, turned by the random angle about it.
				float xx = -zy, xy = zx, xz = 0;
				if(std::abs(zz) > 0.9f) { xx = 1; xy = 0; xz = 0; }
				const float xl = std::sqrt(xx * xx + xy * xy + xz * xz);
				xx /= xl; xy /= xl; xz /= xl;
				float yx = zy * xz - zz * xy, yy = zz * xx - zx * xz, yz = zx * xy - zy * xx;
				const float ca = std::cos(angle), sa = std::sin(angle);
				const float ax = xx * ca + yx * sa, ay = xy * ca + yy * sa, az = xz * ca + yz * sa;
				yx = yx * ca - xx * sa; yy = yy * ca - xy * sa; yz = yz * ca - xz * sa;
				const float size = 0.045f;
				// The arc travels from its far end (17.4 up its axis) to its origin, where it bursts: turn it
				// round (180 degrees about its X) with the far end on the cage, so it strikes outward.
				const float reach = 17.4f * size;
				world.m = { { { ax * size, -yx * size, -zx * size, at[0] + zx * reach }, { ay * size, -yy * size, -zy * size, at[1] + zy * reach }, { az * size, -yz * size, -zz * size, at[2] + zz * reach } } };
			}
			actor_set::entry arc = *source;
			arc.animation = arc_animation;
			arc.blend = 0;
			arc.world = world;
			const std::size_t first = parts.size();
			try { pose_actor(arc, a.bank, into * rate * sl.speed, parts); }
			catch(const std::exception&) { parts.resize(first); }
		}
		screen_parts.resize(parts.size(), false);
		colour_sets.resize(parts.size(), std::nullopt);
		no_lights.resize(parts.size(), true);
		sectors.resize(parts.size(), sector);
	}

	// Visual improvements: the pirates' lanterns glow (user, 2026-12-04). The levels light the scenery
	// round them with small yellow and orange lights, but a lantern itself is just a lit mesh. The
	// renderer finds each one by its lampe01 faces (level_renderer::lanterns) and makes its holes glow;
	// here a soft halo of the yellow Lum's glow sprite sits on its centre, so the lantern hides the
	// middle and the glow spills out evenly round it, breathing and flickering, each lantern on its own
	// rhythm, while Rayman is within 40 units.
	void draw_lamp_glow(const app& a, std::vector<posed_part>& parts, std::vector<bool>& screen_parts,
		std::vector<std::optional<std::uint8_t>>& colour_sets, std::vector<bool>& no_lights, std::vector<std::optional<std::size_t>>& sectors)
	{
		const auto lanterns = a.level ? a.level->lanterns() : std::span<const glm::vec3>();
		if(lanterns.empty()) return;
		const auto rayman = a.vm ? openrayman::game::global_placement(*a.live, a.vm->main_actor()) : std::nullopt;
		if(!rayman) return;
		// The yellow Lum's additive glow (Fix): a mesh made of that one sprite.
		std::optional<std::size_t> glow;
		const openrayman::sprite* found = nullptr;
		for(std::size_t i = 0; i < a.actors.meshes.size() && !glow; i++)
			for(const auto& sprite : a.actors.meshes[i].sprites)
				if(sprite.material && sprite.material->texture && sprite.material->texture->name.ends_with("lums_corps_ad_mxy.tga") &&
					sprite.vertex < a.actors.meshes[i].vertices.size() && sprite.half_size[0] > 0)
				{
					glow = i;
					found = &sprite;
					break;
				}
		if(!glow) return;
		const auto& centre = a.actors.meshes[*glow].vertices[found->vertex];
		for(std::size_t n = 0; n < lanterns.size(); n++)
		{
			const glm::vec3 lamp = lanterns[n];
			const glm::vec3 to(rayman->m[0][3] - lamp.x, rayman->m[1][3] - lamp.y, rayman->m[2][3] - lamp.z);
			if(glm::dot(to, to) > 40.0f * 40.0f) continue;
			const double t = a.animation_time + double(n) * 1.37;
			// About 3 units across at rest (a lantern, 1.6 wide, hides its middle), breathing slowly with
			// a faint flicker on top.
			const float breath = 1.0f + 0.06f * float(std::sin(t * 1.7)) + 0.03f * float(std::sin(t * 9.3) * std::sin(t * 5.1));
			const float scale = 1.5f / found->half_size[0] * breath;
			posed_part halo;
			halo.mesh = *glow;
			halo.world.m = { { { scale, 0, 0, lamp.x - centre[0] * scale }, { 0, scale, 0, lamp.y - centre[1] * scale }, { 0, 0, scale, lamp.z - centre[2] * scale } } };
			halo.alpha = 0.75f;
			parts.push_back(halo);
		}
		screen_parts.resize(parts.size(), false);
		colour_sets.resize(parts.size(), std::nullopt);
		no_lights.resize(parts.size(), true);
		sectors.resize(parts.size(), std::nullopt);
	}

	// An actor's own light (card 244): actor +0x1C names a holder whose +0 switches it on and +0x2C
	// is the light; 0x45C450 pushes it on top of the sector's lights, unless the holder's +0x38
	// picks a saved colour set (then the sector lights go off and it isn't pushed). Read from the
	// running memory so a script that changes it (procedure 387) is followed.
	std::optional<openrayman::light> own_light_of(const game::live_memory& m, std::uint32_t actor)
	{
		if(!actor || !m.contains(actor + 0x1C, 4)) return std::nullopt;
		const std::uint32_t holder = m.u32(actor + 0x1C);
		if(!holder || !m.contains(holder, 0x3C) || !m.u8(holder) || m.u8(holder + 0x38)) return std::nullopt;
		const std::uint32_t at = m.u32(holder + 0x2C);
		if(!at || !m.contains(at, 0xA8) || !m.u8(at) || !m.u8(at + 0xA4)) return std::nullopt;
		const std::uint32_t type = m.u32(at + 8);
		if(type != 1 && type != 2 && type != 4 && type != 5) return std::nullopt;
		openrayman::light l;
		l.type = openrayman::light_type(type);
		l.far = m.f32(at + 0xC);
		l.near = m.f32(at + 0x10);
		openrayman::transform t;
		t.type = m.u32(at + 0x24);
		for(int k = 0; k < 3; k++) t.position[k] = m.f32(at + 0x28 + 4 * k);
		for(int k = 0; k < 9; k++) t.rotation[k] = m.f32(at + 0x34 + 4 * k);
		for(int k = 0; k < 9; k++) t.matrix[k] = m.f32(at + 0x58 + 4 * k);
		l.placement = openrayman::affine::from(t);
		for(int k = 0; k < 4; k++) l.color[k] = m.f32(at + 0x94 + 4 * k);
		l.targets = m.u8(at + 0xA5);
		l.painting = m.u8(at + 0xA6) != 0;
		l.channels = m.u8(at + 0xA7) <= 2 ? openrayman::light::affects(m.u8(at + 0xA7)) : openrayman::light::affects::both;
		return l;
	}

	void update_actors(app& a)
	{
		const float smooth_alpha = smooth_motion_alpha(a);
		a.actor_draw_trace.clear();
		const bool trace_draw = std::getenv("OPENRAYMAN_DRAW_TRACE") != nullptr || a.recording.active();
		auto trace_actor = [&](std::size_t i, const char* result, double frame, std::size_t count) {
			if(!trace_draw || !a.vm || i >= a.actor_at.size() || i >= a.super_object_at.size()) return;
			const auto so = a.super_object_at[i], actor = a.actor_at[i];
			const auto data = a.live->u32(actor), standard = a.live->u32(actor + 4);
			const auto& entry = a.actors.actors[i];
			a.actor_draw_trace += std::format("node={} result={} active={} hidden={} soflags={:08X} standard={:02X} custom={:08X} state={:08X} cached_state={} anim={} frame={:.3f} live_frame={} parts={} blend={:.2f}:{}@{:.1f} pos={:.2f},{:.2f},{:.2f}\n",
				entry.node, result, a.vm->active(so), hidden(a, so), a.live->u32(so + 0x30),
				standard ? a.live->u8(standard + 0x29) : 0, standard ? a.live->u32(standard + 0x24) : 0,
				data ? a.live->u32(data + 4) : 0, entry.state ? int(*entry.state) : -1, entry.animation ? int(*entry.animation) : -1,
				frame, data ? a.live->read<std::uint16_t>(data + game::data_3d::frame) : 0, count, entry.blend, entry.blend_animation, entry.blend_frame,
				entry.world.m[0][3], entry.world.m[1][3], entry.world.m[2][3]);
		};
		std::vector<posed_part> parts;
		std::vector<bool> screen_parts; // per part: drawn by the exe's screen pass (procedure 409)
		std::vector<std::optional<std::uint8_t>> part_colour_set;
		std::vector<bool> part_no_lights;
		std::vector<float> part_pull; // see eye_portals.h
		std::vector<std::optional<openrayman::light>> part_own_light;
		std::vector<std::optional<std::size_t>> part_sector;
		// Visual improvements: arcs on Ly's cage in Bast_22 (card #220), placed where its bolt is drawn.
		struct cage_bolt_drawn { openrayman::affine world; std::optional<std::size_t> sector; posed_part part; };
		std::optional<cage_bolt_drawn> cage_bolt;
		const bool cage_arcs = a.vm && a.scripts && a.game && a.options.visual_improvements &&
			std::ranges::equal(a.game->game_dsb().levels[a.level_index], std::string_view("Bast_22"), [](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); });
		// Visual improvements: torch flames the level places above their wooden holders (the original
		// draws them floating there; user, 2026-12-04). How far each hovers over its holder's top,
		// measured from the exported scenery: Bast_20's nodes 22 and 23 (its torches 21, 72 and 74
		// already sit on theirs).
		struct floating_flame { std::string_view level; std::size_t node; float gap; };
		constexpr floating_flame floating_flames[] = { {"Bast_20", 22, 0.6f}, {"Bast_20", 23, 0.51f} };
		std::vector<std::pair<glm::vec3, glm::vec3>> beams; // the tower lasers' beams this frame (line lights)
		// Visual improvements: Rayman's shots and the Lums light what is near them; which light, by the
		// picture they show.
		const bool light_shots = a.options.visual_improvements && a.vm && a.scripts && !env_off("OPENRAYMAN_SHOT_LIGHTS");
		const bool light_lums = a.options.visual_improvements && a.vm && a.scripts && !env_off("OPENRAYMAN_LUM_LIGHTS");
		std::vector<game::shot_lights::shot> shots;
		std::vector<game::lum_lights::lum> lums;
		for(std::size_t m = a.mesh_glows.size(); m < a.actors.meshes.size(); m++)
		{
			app::mesh_glow glow;
			for(const auto& sprite : a.actors.meshes[m].sprites)
				if(sprite.material && sprite.material->texture)
				{
					const std::string& name = sprite.material->texture->name;
					if(!glow.shot) glow.shot = game::shot_kind_of(name);
					if(!glow.lum && (glow.lum = game::lum_glow_of(name))) glow.half_size = sprite.half_size[0];
				}
			a.mesh_glows.push_back(glow);
		}
		auto add_light = [&](std::size_t i, const posed_part& part, std::size_t place) {
			const app::mesh_glow& glow = a.mesh_glows[part.mesh];
			if(!glow.shot && !glow.lum) return;
			const std::uint32_t so = a.super_object_at[i];
			const float scale = part.alpha * part.world.uniform_scale();
			if(glow.lum && light_lums && !a.vm->screen_objects().contains(so) && scale * glow.half_size > 0.3f)
				lums.push_back({ std::uint64_t(so) << 16 | place, *glow.lum, part.world.apply({0, 0, 0}), scale * glow.half_size });
			if(!glow.shot || !light_shots) return;
			const auto& slots = a.vm->generated().slots();
			const auto slot = std::ranges::find(slots, so, &game::generated_actors::slot::super_object);
			if(slot != slots.end() && slot->creator == a.vm->main_actor())
				shots.push_back({ so, slot->generation, *glow.shot, part.world.apply({0, 0, 0}), scale / 0.859f, // its size in flight
					a.vm->get_variable(so, 5).as_int() >= 3 });
		};
		auto flame_gap = [&](std::size_t node) {
			if(!a.game || !a.options.visual_improvements) return 0.0f;
			for(const auto& f : floating_flames)
				if(f.node == node && std::ranges::equal(a.game->game_dsb().levels[a.level_index], f.level, [](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); }))
					return f.gap;
			return 0.0f;
		};
		// Visual improvements: a piranha between jumps floats just under the water instead of where its
		// script parks it. Learn_31's (node 18) falls back through the surface and is moved down to
		// z 3.18, half in the riverbed and in plain view, for about 0.8 s, then rises slowly and jumps
		// (the original sinks it into the bed the same way; user, 2026-12-06). Drawn no lower than a
		// little under the surface, with a slow bob; its script position (bites, collision) is unchanged,
		// and the two meet again as the script lifts it for the next jump.
		struct floating_fish { std::string_view level; std::size_t node; };
		static constexpr floating_fish floating_fishes[] = { {"Learn_31", 18} };
		auto float_height = [&](const actor_set::entry& fish, float z) {
			if(!a.game || !a.vm || !a.scripts || !a.options.visual_improvements) return z;
			for(const auto& f : floating_fishes)
				if(f.node == fish.node && std::ranges::equal(a.game->game_dsb().levels[a.level_index], f.level, [](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); }))
				{
					constexpr float below = 1.0f, bob = 0.12f;
					const auto water = a.vm->world().water_at(fish.world.m[0][3], fish.world.m[1][3], z + 30.0f, z - 1.0f);
					if(!water || z >= water->height) return z;
					const float floating = water->height - below + bob * float(std::sin(a.animation_time * 3.14159265));
					return std::max(z, floating);
				}
			return z;
		};
		for(std::size_t i = 0; i < a.actors.actors.size(); i++)
		{
			actor_set::entry& actor = a.actors.actors[i];
			// Taken out of the world by its scripts.
			if(a.vm && a.scripts && i < a.super_object_at.size() && !a.shown_actors.contains(a.actors.actors[i].node) && (hidden(a, a.super_object_at[i]) || stand_in_held(a, i)))
			{
				trace_actor(i, stand_in_held(a, i) ? "held" : "hidden", 0, 0);
				a.loop_watches.erase(i); // what it showed before is stale once it shows again (card 97)
				continue;
			}
			if(a.vm && a.scripts && i < a.selected_object_lists.size() && i < a.actor_at.size())
			{
				// Procedure 94 (exe 0x468730, case 0x5E) selects the list at 3D data +0x10.
				// Jail_20 node 9 replaces the saved red laser meshes with blue ones at startup.
				std::uint32_t data = a.live->u32(a.actor_at[i]);
				std::uint32_t list = data ? a.live->u32(data + 0x10) : 0;
				if(list != a.selected_object_lists[i])
					if(auto found = a.scene_object_lists.find(list); found != a.scene_object_lists.end())
					{
						actor.meshes = found->second.first;
						actor.scales = found->second.second;
						a.selected_object_lists[i] = list;
					}
			}
			double frame = 0;
			actor.wrap_last_frame = false;
			actor.close_loop_seams = false;
			actor.loop_seams.clear();
			if(actor.animation && *actor.animation < a.bank.animations.size())
			{
				// The animation's speed is in frames per second (mostly 30, some 25 or 60). Each actor's
				// clock starts when its current state began.
				std::uint16_t speed = a.bank.animations[*actor.animation].speed;
				double since = i < a.state_since.size() ? a.state_since[i] : 0.0;
				frame = (a.animation_time - since) * (speed ? speed : 30);
				if(a.vm && a.scripts && i < a.actor_at.size() && !a.shown_actors.contains(actor.node))
				{
					// With the scripts on, the game's animation player decides: its time into the current
					// animation (3D data +0xC0, ms), plus how far we are towards the next tick, at the
					// rate it plays (3D data +0xE0, from the state, procedure 89).
					std::uint32_t data = a.live->u32(a.actor_at[i]);
					if(data)
					{
						const auto held = a.loop_watches.find(i);
						const std::optional<double> prev_frame = held != a.loop_watches.end() && held->second.state == actor.state
							? std::optional<double>(held->second.frame) : std::nullopt;
						const auto smoothed = openrayman::game::smooth_actor_frame(
							*a.live, data, a.bank, *actor.animation, actor.loops, a.script_clock, prev_frame);
						frame = smoothed.frame;
						actor.wrap_last_frame = smoothed.wrap_last_frame;
					}
					else
					{
						std::uint16_t frames = a.bank.animations[*actor.animation].frames;
						if(!actor.loops && frames)
							frame = std::min(frame, double(frames - 1));
					}
					// Our smoothing (docs/IMPROVEMENTS.md), over up to 4 frames after a switch, out of the
					// pose drawn just before it: when a loop really started over (same state, the frame
					// jumped back), or after a state change whose new pose starts close to the old one
					// (a small mismatch in the data: the Jail_20 cell wake-up, card 100). Bigger changes
					// are meant as cuts and snap, as in the game.
					constexpr float close_enough = 0.25f; // units, the largest part move to smooth over
					std::uint16_t frames = a.bank.animations[*actor.animation].frames;
					auto& watch = a.loop_watches[i];
					const double window = std::min(4.0, frames / 4.0);
					auto last_drawn = [&](std::uint16_t from) {
						return std::min(watch.frame, double(std::max<int>(a.bank.animations[from].frames - 1, 0)));
					};
					auto start_blend = [&](std::uint16_t from) {
						watch.blending = true;
						watch.from_animation = from;
						watch.from_frame = last_drawn(from);
						watch.start = frame;
					};
					if(watch.state != actor.state)
					{
						watch.blending = false;
						watch.looped = false;
						watch.loop_seams.clear();
						if(actor.loops && openrayman::game::continuous_loop_animation(a.bank, *actor.animation))
							watch.loop_seams = openrayman::animation_loop_seams(a.bank, *actor.animation);
						if(watch.state && watch.animation && *watch.animation < a.bank.animations.size() && window > 0 &&
							openrayman::pose_gap(a.bank, *watch.animation, last_drawn(*watch.animation), *actor.animation, frame) <= close_enough)
							start_blend(*watch.animation);
					}
					else if(actor.loops && frames > 1 && frame + frames / 2.0 < watch.frame)
					{
						watch.looped = true;
						// Only where the loop has a seam: its last pose jumps to the first by clearly more
						// than a step between frames (the cages' 2 degrees). A continuous loop such as the
						// helicopter's ear spin (animation 22) flows on; blending it from the last frame
						// stalled the ears for a moment at every turn (user, 2026-11-23).
						const std::uint16_t loop = *actor.animation;
						if(!openrayman::game::continuous_loop_animation(a.bank, loop))
							start_blend(loop);
					}
					const double into = frame - watch.start;
					if(watch.blending && window > 0 && into >= 0 && into < window)
					{
						float s = float(into / window);
						actor.blend = 1 - s * s * (3 - 2 * s);
						actor.blend_animation = watch.from_animation;
						actor.blend_frame = watch.from_frame;
					}
					else
					{
						watch.blending = false;
						actor.blend = 0;
					}
					if(!watch.loop_seams.empty())
					{
						actor.close_loop_seams = watch.looped && !watch.blending;
						actor.loop_seams = watch.loop_seams;
					}
					watch.state = actor.state;
					watch.animation = actor.animation;
					watch.frame = frame;
				}
			}
			std::size_t first_part = parts.size();
			const openrayman::affine tick_world = actor.world;
			actor.world = drawn_actor_world(a, i, smooth_alpha);
			actor.world.m[2][3] -= flame_gap(actor.node);
			actor.world.m[2][3] = float_height(actor, actor.world.m[2][3]);
			try
			{
				if(a.vm && a.scripts && i < a.super_object_at.size())
				{
					const auto so = a.super_object_at[i];
					std::optional<bool> transparent;
					float level = 1;
					if(so && a.live->contains(so + 0x2C, 0x10))
					{
						level = std::clamp(a.live->f32(so + 0x38) / 255.0f, 0.0f, 1.0f);
						transparent = !(a.live->u32(so + 0x2C) & 8);
					}
					const auto scales = a.options.visual_improvements && a.game
						? openrayman::game::improved_channel_scales(a.game->game_dsb().levels[a.level_index], actor, a.bank, frame, a.vm->scaled_channels(so))
						: a.vm->scaled_channels(so);
					// A figure waiting for its cue just outside the original's 4:3 picture isn't drawn yet.
					const openrayman::channel_draws* appearance = &a.vm->channel_appearance(so);
					openrayman::channel_draws without_waiting;
					if(a.game && actor.animation)
						if(const auto waiting = openrayman::game::channels_outside_picture(a.game->game_dsb().levels[a.level_index],
							actor.node, std::uint16_t(*actor.animation), std::uint32_t(std::max(frame, 0.0))); !waiting.empty())
						{
							without_waiting = *appearance;
							for(const auto channel : waiting) without_waiting.parts[channel].hidden = true;
							appearance = &without_waiting;
						}
					pose_actor(actor, a.bank, frame, parts, a.vm->placed_channels(so), scales,
						a.vm->moved_channels(so), a.vm->edited_channels(so), *appearance, transparent, level);
				}
				else
				{
					const auto scales = a.options.visual_improvements && a.game
						? openrayman::game::improved_channel_scales(a.game->game_dsb().levels[a.level_index], actor, a.bank, frame)
						: openrayman::channel_positions{};
					pose_actor(actor, a.bank, frame, parts, {}, scales);
				}
			}
			catch(const std::exception&)
			{
				// Bad animation data: leave this actor out rather than stop the level.
			}
			// Visual improvements: the Fix tower laser's beam (generated actor, animation 260: local x
			// 0..0.92 along its centre line) lights the floor and walls round it as a line light (user,
			// 2026-12-04); its flat glow on the floor (animation 259) stays, faded at its edges (shader).
			if(a.options.visual_improvements && actor.animation && *actor.animation == 260)
				for(std::size_t q = first_part; q < parts.size(); q++)
				{
					const auto from = parts[q].world.apply({0, 0, 0}), to = parts[q].world.apply({0.92f, 0, 0});
					beams.emplace_back(glm::vec3(from[0], from[1], from[2]), glm::vec3(to[0], to[1], to[2]));
				}
			if((light_shots || light_lums) && i < a.super_object_at.size())
			{
				const std::size_t first_lum = lums.size();
				for(std::size_t q = first_part; q < parts.size(); q++)
					add_light(i, parts[q], q - first_part);
				// A yellow Lum has a small blue glow in its middle: only the large halo counts.
				float largest = 0;
				for(std::size_t k = first_lum; k < lums.size(); k++) largest = std::max(largest, lums[k].size);
				lums.erase(std::remove_if(lums.begin() + std::ptrdiff_t(first_lum), lums.end(), [&](const auto& l) { return l.size < largest * 0.8f; }), lums.end());
			}
			// 0x41EE90's distance fade (card 245): the actor fades out towards its own far limit.
			if(a.vm && a.scripts && !a.options.visual_improvements && i < a.super_object_at.size())
				if(const auto found = a.vm->distance_alpha.find(a.super_object_at[i]); found != a.vm->distance_alpha.end())
					for(std::size_t q = first_part; q < parts.size(); q++) parts[q].alpha *= found->second;
			actor.world = tick_world;
			trace_actor(i, "submitted", frame, parts.size() - first_part);
			if(a.vm && a.scripts && i < a.super_object_at.size() && a.vm->screen_objects().contains(a.super_object_at[i]))
				screen_parts.insert(screen_parts.end(), parts.size() - std::min(parts.size(), first_part), true);
			screen_parts.resize(parts.size(), false);
			// 0x45CDD0 selects the first saved colour set by default for a single-LOD object.
			std::optional<std::uint8_t> selected;
			if(a.vm && a.scripts && i < a.actor_at.size() && a.actor_at[i] && a.live->contains(a.actor_at[i] + 0x1C, 4))
			{
				std::uint32_t state = a.live->u32(a.actor_at[i] + 0x1C);
				if(state && a.live->contains(state + 0x38, 2) && a.live->u8(state + 0x38) == 1)
					selected = a.live->u8(state + 0x39);
			}
			part_colour_set.resize(parts.size(), selected);
			const bool no_lights = a.vm && a.scripts && i < a.super_object_at.size() &&
				(a.live->u32(a.super_object_at[i] + 0x30) & 0x20000);
			part_no_lights.resize(parts.size(), no_lights);
			part_pull.resize(parts.size(), 0.0f);
			if(a.options.visual_improvements && a.game)
				for(std::size_t q = first_part; q < parts.size(); q++)
				{
					const auto object = std::ranges::find(actor.meshes, std::optional<std::size_t>(parts[q].mesh));
					part_pull[q] = openrayman::eye_portal_pull(a.game->game_dsb().levels[a.level_index], actor.node,
						std::size_t(object - actor.meshes.begin()), parts[q].world.uniform_scale());
				}
			part_own_light.resize(parts.size(), a.vm && a.scripts && i < a.actor_at.size() ? own_light_of(*a.live, a.actor_at[i]) : std::nullopt);
			std::optional<std::size_t> sector;
			if(a.vm && a.scripts && i < a.super_object_at.size())
			{
				const auto followed = a.vm->actor_sector(a.super_object_at[i]);
				const auto found = std::ranges::find(a.sound_sector_super_objects, followed);
				if(found != a.sound_sector_super_objects.end())
					sector = std::size_t(found - a.sound_sector_super_objects.begin());
			}
			part_sector.resize(parts.size(), sector);
			if(cage_arcs && actor.node == 30 && parts.size() > first_part)
				cage_bolt = cage_bolt_drawn{drawn_actor_world(a, i, smooth_alpha), sector, parts[first_part]};
		}
		a.level->set_beam_lights(std::move(beams));
		if(!light_shots) a.shot_lights.clear();
		a.level->set_shot_lights(light_shots ? a.shot_lights.update(shots, a.animation_time) : std::vector<game::shot_light>());
		a.level->set_lums(std::move(lums), a.animation_time);
		if(a.vm && a.scripts)
			draw_lamp_glow(a, parts, screen_parts, part_colour_set, part_no_lights, part_sector);
		if(cage_bolt)
			draw_cage_arc(a, cage_bolt->world, cage_bolt->part, cage_bolt->sector, parts, screen_parts, part_colour_set, part_no_lights, part_sector);
		std::vector<level_renderer::part> out;
		out.reserve(parts.size());
		for(std::size_t n = 0; n < parts.size(); n++)
		{
			const posed_part& part = parts[n];
			glm::mat4 model(1.0f);
			for(int r = 0; r < 3; r++)
			{
				for(int c = 0; c < 4; c++)
					model[c][r] = part.world.m[r][c];
			}
			out.push_back({ part.mesh, model, part_sector[n], part.morph_mesh, part.morph_amount, n < screen_parts.size() && screen_parts[n], part.alpha, part_colour_set[n], part_no_lights[n],
				n < part_own_light.size() ? part_own_light[n] : std::nullopt, n < part_pull.size() ? part_pull[n] : 0.0f });
		}
		a.level->set_parts(std::move(out));
		if(a.vm && a.live && a.scripts)
		{
			// Scripts hide and show scenery by its super object's flags (procedure 311).
			std::set<std::size_t> hidden_scenery;
			for(const auto& [piece, so] : a.scripted_scenery)
				if(a.live->contains(so + 0x30, 4) && (a.live->u32(so + 0x30) & 0x2))
					hidden_scenery.insert(piece);
			a.level->set_hidden_scenery(std::move(hidden_scenery));
		}
		a.level->set_world_hidden(a.vm && a.scripts && a.vm->effects_paused);
		a.level->set_time(a.animation_time);

		std::vector<level_renderer::shadow> shadows;
		for(std::size_t i = 0; i < a.actors.actors.size(); i++)
		{
			const actor_set::entry& actor = a.actors.actors[i];
			if(a.vm && a.scripts && i < a.super_object_at.size() && !a.shown_actors.contains(a.actors.actors[i].node) && (hidden(a, a.super_object_at[i]) || stand_in_held(a, i)))
				continue;
			// Actors with nothing to show (set up by scripts later) don't get a shadow yet either.
			bool visible = std::ranges::any_of(actor.meshes, [](const auto& mesh) { return mesh.has_value(); });
			// Every shadow is drawn, also those the game's scripts leave off (like the Globox kids'): a
			// deliberate improvement. The game's own switch is in actor.shadow->shown.
			if(!actor.shadow || !visible)
				continue;
			const openrayman::affine shadow_world = drawn_actor_world(a, i, smooth_alpha);
			glm::mat4 model(1.0f);
			for(int r = 0; r < 3; r++)
			{
				for(int c = 0; c < 4; c++)
					model[c][r] = shadow_world.m[r][c];
			}
			shadows.push_back({ model, glm::vec2(actor.shadow->width, actor.shadow->length) });
		}
		a.level->set_shadows(std::move(shadows));

		// The particles the scripts started, where they show now.
		std::vector<level_renderer::particle> particles;
		if(a.vm && a.scripts)
		{
			const openrayman::game::particles& all = a.vm->particles();
			double now = a.vm->clock() / 1000.0;
			for(const auto& p : all.all())
			{
				auto at = all.shown_at(p, now);
				// 0x460A10: flag 0x10000000 lies flat on the ground; 0x8000000 stands on its point.
				const bool flat = (p.flags & 0xF0000000) == 0x10000000;
				const float lift = !flat && (p.flags & 0x8000000) ? p.height : 0.0f;
				// Kind 163: a segment between its two points, drawn as a ribbon.
				const bool segment = openrayman::game::particles::is_segment(p);
				level_renderer::particle drawn{ glm::vec3(at[0], at[1], at[2] + lift), p.size,
					std::min(p.alpha, 255.0f) / 255.0f, p.material, p.flags ? p.height : -1.0f, flat,
					float(now - p.born) };
				if(segment)
				{
					drawn.end = glm::vec3(p.end[0], p.end[1], p.end[2] + lift);
					drawn.segment = true;
				}
				const std::uint32_t mode = p.flags & 0xF0000000;
				if(mode == 0x20000000)
				{
					// 0x4656E0 picks a perpendicular using these three scores, then
					// crosses it with the particle's direction to get the second axis.
					const glm::vec3 normal(p.motion[0], p.motion[1], p.motion[2]);
					const float xy = normal.x * normal.x + normal.y * normal.y;
					const float yz = normal.z * normal.z + 2 * normal.y;
					const float xz = normal.z * normal.z + 2 * normal.x;
					glm::vec3 x(-normal.y, normal.x, 0);
					float score = xy;
					if(yz > score)
					{
						x = { 0, -normal.z, normal.y };
						score = yz;
					}
					if(xz > score)
					{
						x = { -normal.z, 0, normal.x };
						score = xz;
					}
					if(score <= 0)
						continue;
					x /= std::sqrt(score);
					glm::vec3 y = glm::cross(normal, x);
					if((p.flags & 0x2000000) && x.z > y.z)
						std::swap(x, y);
					drawn.oriented = true;
					drawn.axis_x = x * p.size;
					drawn.axis_y = y * p.height;
				}
				else if(mode == 0x30000000)
				{
					// 0x460A10: a slide streak lies flat on the ground along its horizontal speed,
					// `size` wide across and `height` long. Ours: a wake arm (card 53, grow > 0) lies
					// along `end` instead, drifts with its speed, and shows only a thin slice of its
					// ring texture's rim, so it reads as one wave line, not a stretched ring.
					const auto& facing = p.grow > 0 ? p.end : p.motion;
					const float length = std::sqrt(facing[0] * facing[0] + facing[1] * facing[1]);
					if(length < 0.01f)
						continue;
					drawn.oriented = true;
					// Ours: across a slope they lie on it (p.ground; straight up is the game's level streak).
					const glm::vec3 ground(p.ground[0], p.ground[1], p.ground[2]);
					const glm::vec3 across = glm::normalize(glm::cross(ground, glm::vec3(facing[0], facing[1], 0) / length));
					drawn.axis_x = across * p.size;
					drawn.axis_y = glm::cross(across, ground) * -p.height;
					drawn.rim = p.grow > 0;
				}
				else if(mode == 0x40000000 || mode == 0x50000000)
				{
					// 0x460A10: a ribbon from `end` (+0x0C) to the position, 0.1 (0x4) or 0.3 (0x5)
					// half wide; 0x5 adds a second quad crossed with the first.
					const glm::vec3 from(p.end[0], p.end[1], p.end[2]), to(at[0], at[1], at[2]);
					const glm::vec3 d = to - from;
					const float flat2 = d.x * d.x + d.y * d.y;
					if(flat2 < 0.05f)
						continue;
					const glm::vec3 along = glm::normalize(d);
					const glm::vec3 across = glm::vec3(-d.y, d.x, 0) / std::sqrt(flat2);
					const float half = mode == 0x40000000 ? 0.1f : 0.3f;
					drawn.center = from + d * 0.5f;
					drawn.oriented = true;
					drawn.axis_x = across * half;
					drawn.axis_y = d * 0.5f;
					if(mode == 0x50000000)
					{
						level_renderer::particle second = drawn;
						second.axis_x = glm::normalize(glm::cross(across, along)) * half;
						particles.push_back(second);
					}
				}
				particles.push_back(drawn);
			}
		}
		a.level->set_particles(std::move(particles));
	}

	// Debug: puts the actor you're looking at (the one nearest the middle of the view, within 150
	// units) into the next or previous state of its family; with `whole_family`, every actor of
	// that family. Saved states are often placeholders the game's scripts replace, so this shows
	// the animations the game really plays.
	void step_actor_state(app& a, int delta, bool whole_family)
	{
		const glm::vec3 eye = a.camera.position, forward = a.camera.forward();
		actor_set::entry* best = nullptr;
		float best_angle = 0;
		for(actor_set::entry& actor : a.actors.actors)
		{
			if(actor.states.size() < 2)
				continue;
			glm::vec3 to(actor.world.m[0][3] - eye.x, actor.world.m[1][3] - eye.y, actor.world.m[2][3] - eye.z);
			float distance = glm::length(to);
			if(distance < 1e-3f || distance > 150)
				continue;
			float angle = std::acos(std::clamp(glm::dot(to / distance, forward), -1.0f, 1.0f));
			if(angle < glm::radians(30.0f) && (!best || angle < best_angle))
			{
				best = &actor;
				best_angle = angle;
			}
		}
		if(!best)
		{
			a.actor_note = "no actor with states in view";
			update_title(a);
			return;
		}
		const long count = static_cast<long>(best->states.size());
		const std::size_t state = static_cast<std::size_t>((static_cast<long>(best->state.value_or(0)) + delta % count + count) % count);
		const auto family = best->family;
		const std::size_t node = best->node;
		std::size_t changed = 0;
		for(actor_set::entry& actor : a.actors.actors)
		{
			if(&actor != best && !(whole_family && actor.family == family))
				continue;
			if(state >= actor.states.size())
				continue;
			actor.state = state;
			actor.animation = actor.states[state];
			changed++;
		}
		a.actor_note = std::format("node {} state {}/{}", node, state, count);
		if(best->animation)
			a.actor_note += std::format(" (animation {})", *best->animation);
		else
			a.actor_note += " (no animation)";
		if(whole_family)
			a.actor_note += std::format(", {} actors", changed);
		SDL_Log("%s", a.actor_note.c_str());
		update_title(a);
	}

	// Windows' HDR can go on or off while the page is open. The row stays once shown, so it doesn't
	// vanish under the cursor, and while HDR is chosen, so it can be turned off.
	void update_hdr_row(app& a)
	{
		a.options_ui.set_hdr_on_screen(a.device->hdr_output_available(), a.options);
#ifndef _WIN32
		a.options_ui.hdr_from_windows = false;
#endif
		if(a.options_ui.hdr_on_screen || (a.running_vulkan && a.options.hdr_output))
			a.options_ui.hdr_available = true;
	}

	// Our Options page in place of the game's, from the main menu and from the pause menu.
	void open_options_page(app& a, game::interpreter& vm)
	{
		a.options_previous_text = vm.screen_text();
		a.options_ui = {}; a.options_ui.active = true;
		a.options_ui.vulkan_available = OPENRAYMAN_VULKAN != 0;
		a.options_ui.running_renderer = a.running_vulkan ? 1 : 0;
		update_hdr_row(a);
#ifdef SDL_PLATFORM_ANDROID
		a.options_ui.desktop_display = false;
#else
		int count = 0;
		if(auto modes = SDL_GetFullscreenDisplayModes(SDL_GetDisplayForWindow(a.window()), &count)) {
			for(int i = 0; i < count; ++i) {
				game::options_page::display_mode mode{modes[i]->w, modes[i]->h, int(std::lround(modes[i]->refresh_rate * 1000))};
				if(std::ranges::find(a.options_ui.modes, mode) == a.options_ui.modes.end()) a.options_ui.modes.push_back(mode);
			}
			SDL_free(modes);
		}
#endif
		a.options.language = vm.language;
		a.options_previous_language = vm.language;
		vm.play_sound(game::menu_confirm_sound, 0, 119, -1);
	}

	// One fresh key press on the open page: move, change and apply a setting, save the config.
	void step_options_page(app& a, game::interpreter& vm, const std::array<bool, 6>& keys, const std::array<bool, 6>& before)
	{
		for(std::size_t key = 0; key < keys.size(); ++key)
			if(keys[key] && !before[key])
			{
				bool autosave = a.saves->autosave.value_or(false);
				const auto previous = a.options;
				if(a.options_ui.navigate(game::options_page::action(key), a.options, autosave, a.saves->slot != 0))
				{
					bool display_ok = true;
					if(previous.fullscreen != a.options.fullscreen || previous.display_width != a.options.display_width || previous.display_height != a.options.display_height || previous.refresh_millihz != a.options.refresh_millihz) {
						display_ok = apply_display(a);
						if(!display_ok) { a.options = previous; apply_display(a); }
					}
					bool saved = game::write_options(game::save_root(), a.options);
					if(a.saves->slot && a.saves->autosave.value_or(false) != autosave)
					{
						const bool saved_autosave = game::write_autosave(game::save_root(), a.saves->slot, autosave);
						if(saved_autosave) a.saves->autosave = autosave;
						saved = saved_autosave && saved;
					}
					a.options_ui.error = saved ? "" : game::ui_text(game::ui_key::save_error,vm.language);
					vm.language = std::uint8_t(a.options.language);
					if(previous.language != a.options.language && !game::write_language(game::save_root(), vm.language))
						a.options_ui.error = game::ui_text(game::ui_key::save_error,vm.language);
					if(!display_ok) a.options_ui.error = game::ui_text(game::ui_key::display_error,vm.language);
					a.vsync = vsync_mode(a.options.vsync); a.device->set_vsync(a.vsync);
					a.device->set_hdr_output(a.options.hdr_output);
					a.device->set_hdr_colours(float(a.options.hdr_colours) / 10.0f);
					a.fps_limit = a.options.fps; a.next_frame_ns = 0;
					a.loading_screens = a.options.loading_screens;
					if(previous.visual_improvements != a.options.visual_improvements)
					{
						vm.visual_improvements = a.options.visual_improvements;
						vm.run_far = a.options.visual_improvements && !env_off("OPENRAYMAN_FAR_ACTORS");
						vm.particles().richer_water = a.options.visual_improvements;
						a.level->set_visual_improvements(a.game->game_dsb().levels[a.level_index], a.options.visual_improvements);
						a.device->set_scene_hdr(a.options.visual_improvements);
					}
				}
				vm.play_sound(key < 4 ? game::menu_move_sound : game::menu_confirm_sound, 0, 119, -1);
				break;
			}
	}

	void load_level(app& a, std::size_t index)
	{
		const auto& levels = a.game->game_dsb().levels;
		if(levels.empty())
			return;
		a.level_index = index;
		hang_watch::set_level(levels[index]);
		a.level_error.clear();
		a.level_stats = {};
		a.actor_note.clear();
		stop_rumble(a);
		a.rumble_rayman = a.rumble_world = 0;
		a.hall_behaviour = -1;
		a.swing = {};
		forget_scene_rumble(a);
		a.cutscene_skip.reset();
		// What the last level showed per actor slot means nothing in this one: a looping
		// animation's index or a blend source from the old bank, a climb's world transform.
		a.loop_watches.clear();
		a.fall_watch.clear();
		a.landing_cue_ticks = 0; a.landing_cue_fired = false;
		a.climb_ease = {};
		reset_smooth_motion(a);
		try
		{
			a.dialog_overlay.reset();
			a.dialog_memory.reset();
			Uint64 start = SDL_GetTicks();
			if(openrayman::game::only_new_game(levels[index]))
				a.new_game = true; // the pirate ship has no revisit (first_visit.h)
			level_files files = load_level_files(*a.game, levels[index]);
			level_header header = read_level_header(files);
			scene tree(files.memory, header);
			std::vector<placed_geometry> geometry = static_geometry(files.memory, tree);
			a.scripted_scenery.clear();
			for(std::size_t g = 0; g < geometry.size(); g++)
				if(geometry[g].scripted)
					a.scripted_scenery.emplace_back(g, tree.node(geometry[g].node).at.address());
			// Actors (platforms, Lums, characters...): their meshes, placed every frame.
			a.bank = read_animation_bank(files);
			a.actors = read_actors(files.memory, tree, a.bank);
			// The game's lights: each piece of geometry takes those of its sector.
			level_lights lights = read_lights(files.memory, tree);
			std::vector<std::optional<std::size_t>> sectors;
			for(const placed_geometry& placed : geometry)
				sectors.push_back(lights.sector_of(tree, placed.node));
			a.sound_sectors = lights;
			// Every shadow in the game uses the same blob material, from Fix.
			const visual_material* shadow_material = nullptr;
			for(const actor_set::entry& actor : a.actors.actors)
			{
				if(actor.shadow && !shadow_material)
					shadow_material = &actor.shadow->material;
			}
			// The templates scripts copy while the game runs (the actor named right after function 66),
			// with every object list their scripts may switch to (procedure 94): their meshes have to be
			// in the set before the renderer takes it.
			level_brains brains = read_brains(files.memory, tree);
			a.generated_looks.clear();
			a.generated_entry.clear();
			a.shot_lights.clear();
			a.mesh_glows.clear();
			{
				std::vector<memory_location> models;
				auto find_models = [&](const script& sc) {
					for(std::size_t k = 0; k + 1 < sc.nodes.size(); k++)
					{
						const script_node& n = sc.nodes[k];
						if(n.type == std::uint8_t(node_type::function) && n.param == 66 && sc.nodes[k + 1].target
							&& std::ranges::find(models, *sc.nodes[k + 1].target) == models.end())
							models.push_back(*sc.nodes[k + 1].target);
					}
				};
				auto each_script = [](const ai_model& model, const auto& f) {
					for(const auto& list : { &model.behaviours, &model.reflexes })
						for(const behaviour& b : *list)
						{
							for(const script& sc : b.rules)
								f(sc);
							if(b.schedule)
								f(*b.schedule);
						}
					for(const macro& m : model.macros)
						f(m.body);
				};
				for(const auto& [key, model] : brains.models)
					each_script(model, find_models);
				// Placed actors can change object lists too, not only generated templates.
				a.scene_object_lists.clear();
				a.selected_object_lists.assign(a.actors.actors.size(), 0);
				auto cache_list = [&](const memory_location& list) {
					if(a.scene_object_lists.contains(list.address()))
						return;
					auto& [meshes, scales] = a.scene_object_lists[list.address()];
					add_meshes(a.actors, files.memory, read_object_list(files.memory, list), meshes, scales);
				};
				for(const auto& actor : a.actors.actors)
					if(auto data = files.memory.follow(*tree.node(actor.node).data))
						for(std::uint32_t off : { 0x0Cu, 0x10u })
							if(auto list = files.memory.follow(*data + off))
								cache_list(*list);
				for(const auto& [key, model] : brains.models)
					each_script(model, [&](const script& sc) {
						for(const script_node& n : sc.nodes)
							if(n.type == std::uint8_t(node_type::reference_31) && n.target)
								cache_list(*n.target);
					});
				for(const memory_location& at : models)
				{
					try
					{
						actor t = read_actor_at(files.memory, a.bank, at);
						app::generated_look look;
						look.model = at.address();
						look.entry.animation = t.animation;
						look.entry.family = t.family;
						look.entry.states = t.states;
						look.entry.state_at = t.state_at;
						// Spawning happens after load_level returns and destroys files. Never resolve
						// these locations at spawn time: their block pointers will be dangling.
						for(const memory_location& state : t.state_at)
							look.state_addresses.push_back(state.address());
						look.entry.state = t.state;
						look.entry.shadow = t.shadow;
						std::vector<memory_location> lists;
						if(auto data = files.memory.follow(at))
							for(std::uint32_t off : { 0x0Cu, 0x10u })
								if(auto list = files.memory.follow(*data + off))
									lists.push_back(*list);
						level_brains own = read_brain_at(files.memory, at);
						for(const auto& [k, model] : own.models)
							each_script(model, [&](const script& sc) {
								for(const script_node& n : sc.nodes)
									if(n.type == std::uint8_t(node_type::reference_31) && n.target)
										lists.push_back(*n.target);
							});
						// Its scripts' particle materials are loaded with the rest (the shot's bounce
						// sparkles), so its model joins the level's.
						brains.models.merge(own.models);
						for(const memory_location& list : lists)
						{
							if(look.lists.contains(list.address()))
								continue;
							auto& [meshes, scales] = look.lists[list.address()];
							add_meshes(a.actors, files.memory, read_object_list(files.memory, list), meshes, scales);
						}
						a.generated_looks.push_back(std::move(look));
					}
					catch(const std::exception& e)
					{
						SDL_Log("Template actor at 0x%08X left out: %s", at.address(), e.what());
					}
				}
			}
			a.level->set_loose_color_keys(a.options.visual_improvements && !(std::getenv("OPENRAYMAN_LOOSE_KEYS") && std::string_view(std::getenv("OPENRAYMAN_LOOSE_KEYS")) == "0"));
			a.level->set_layered_backdrops(levels[index], a.options.visual_improvements && !(std::getenv("OPENRAYMAN_MARSH_LAYERS") && std::string_view(std::getenv("OPENRAYMAN_MARSH_LAYERS")) == "0"));
			a.level->set_even_ship(a.options.visual_improvements && !env_off("OPENRAYMAN_EVEN_SHIP"));
			a.level_stats = a.level->load(geometry, a.actors.meshes, a.archives, std::move(lights), sectors, shadow_material);
			a.level->set_visual_improvements(levels[index], a.options.visual_improvements);

			// The materials scripts draw particles with (procedure 503's game materials).
			std::map<std::uint32_t, visual_material> effect_materials;
			for(const auto& [key, model] : brains.models)
			{
				auto take = [&](const script& sc) {
					for(const script_node& n : sc.nodes)
					{
						if(n.type != std::uint8_t(node_type::game_material) || !n.target)
							continue;
						if(auto visual = files.memory.follow(*n.target))
							effect_materials.try_emplace(n.target->address(), read_visual_material(files.memory, *visual));
					}
				};
				for(const auto& list : { &model.behaviours, &model.reflexes })
					for(const behaviour& b : *list)
					{
						for(const script& sc : b.rules)
							take(sc);
						if(b.schedule)
							take(*b.schedule);
					}
				for(const macro& m : model.macros)
					take(m.body);
			}
			a.level->load_effect_materials(effect_materials, a.archives);

			// What the level collides with, for the C overlay: one colour per surface kind (the
			// lowest flag bit; grey for plain surfaces). Green (0x0004) is grabbable, blue (0x4000) water.
			std::vector<openrayman::level_renderer::collision_face> faces;
			std::vector<openrayman::collision_triangle> collision = openrayman::static_collision(files.memory, tree, true);
			for(const openrayman::collision_triangle& t : collision)
			{
				if(t.object_flags & 1) continue;
				static const glm::vec3 palette[16] = { { 1.0f, 0.55f, 0.1f }, { 1.0f, 0.2f, 0.8f }, { 0.2f, 0.9f, 0.2f }, { 0.6f, 0.3f, 1.0f },
					{ 1.0f, 1.0f, 0.2f }, { 0.2f, 1.0f, 1.0f }, { 0.6f, 1.0f, 0.4f }, { 1.0f, 0.4f, 0.4f },
					{ 1.0f, 0.1f, 0.1f }, { 0.9f, 0.6f, 0.9f }, { 1.0f, 0.5f, 0.0f }, { 0.5f, 0.0f, 0.0f },
					{ 0.7f, 0.7f, 0.2f }, { 0.4f, 0.6f, 0.4f }, { 0.2f, 0.4f, 1.0f }, { 0.9f, 0.9f, 0.9f } };
				glm::vec3 colour(0.55f, 0.6f, 0.7f);
				if(t.flags)
					colour = palette[std::countr_zero(unsigned(t.flags))];
				openrayman::level_renderer::collision_face f;
				for(int i = 0; i < 3; i++)
					f.corners[i] = { t.corners[i][0], t.corners[i][1], t.corners[i][2] };
				f.normal = { t.normal[0], t.normal[1], t.normal[2] };
				f.colour = glm::vec4(colour, 0.45f);
				faces.push_back(f);
			}
			a.level->set_collision(std::move(faces));
			a.level->set_show_collision(a.show_collision);

			// The level selects its player in GPT; hubs can use an actor other than Fix Rayman.
			a.live = std::make_unique<openrayman::game::live_memory>(files.memory);
			std::uint32_t main_actor = header.main_actor ? header.main_actor->address() : 0;
			a.vm = std::make_unique<openrayman::game::interpreter>(*a.live, main_actor);
			a.vm->level_name = a.game->game_dsb().levels[index];
			a.vm->entrances = header.entrances;
			{
				std::vector<std::uint32_t> always_wake;
				always_wake.reserve(header.always_wake.size());
				for(const auto& so : header.always_wake) always_wake.push_back(so.address());
				a.vm->set_always_wake(std::move(always_wake));
			}
			// Fix's first actor is Rayman. The level-selected player can also be a menu actor.
			if(!header.fix_actors.empty() && main_actor && a.vm->actor_of(main_actor) == header.fix_actors.front().address())
				a.rumble_rayman = main_actor;
			if(header.fix_actors.size() > 2)
				a.rumble_world = a.vm->super_object_of(header.fix_actors[2].address());
			a.vm->visual_improvements = a.options.visual_improvements;
			// Far actors keep running (card 245); OPENRAYMAN_FAR_ACTORS=0 keeps the game's pause.
			a.vm->run_far = a.options.visual_improvements && !env_off("OPENRAYMAN_FAR_ACTORS");
			a.vm->particles().richer_water = a.options.visual_improvements;
			a.vm->set_oxygen_pickup_material(files.memory);
			openrayman::game::register_handlers(*a.vm);
			openrayman::game::install_exe_reads(*a.vm, a.game->data_dir().parent_path());
			if(a.carried_entry) a.vm->menu_request = *std::exchange(a.carried_entry, {});
			openrayman::game::register_dialog_handlers(*a.vm);
			auto saved_language = openrayman::game::read_language(openrayman::game::save_root());
			if(a.options.language >= 0) saved_language = unsigned(a.options.language);
			openrayman::game::set_dialog_resolver(*a.vm, files, saved_language.value_or(0));
			a.vm->on_language_selected = [&a](unsigned language) {
				a.options.language = int(language);
				if(!game::write_options(game::save_root(), a.options)) SDL_Log("Could not save engine settings");
				if(!openrayman::game::write_language(openrayman::game::save_root(), language))
					SDL_Log("Could not save the language selection");
			};
			// Procedure 369: a script asks for a string to be opened (the Menu level's Site entry).
			// The scripts still name the dead 1999 address; we open the project page instead, and
			// say so, because a browser opening by itself can look like something went wrong.
			a.vm->on_open_url = [](const std::string& url) {
				SDL_Log("Opening %s", url.c_str());
				if(!SDL_OpenURL(url.c_str()))
					SDL_Log("Could not open %s: %s", url.c_str(), SDL_GetError());
			};
			a.vm->save_folder = openrayman::game::save_root().string();
			a.vm->set_world(openrayman::game::world_collision(std::move(collision), *a.live));
			a.vm->set_animations(&a.bank);
			// The level's animation events, then the sound events the scripts and animations name
			// (Fix.snd and the level's .snd).
			openrayman::game::install_level_events(*a.live, a.bank);
			openrayman::game::apply_sound_slots(*a.live, *a.game, levels[index]);
			if(a.sounds)
				a.sounds->stop_all();
			if(header.startup_sound)
			{
				a.vm->saved_channel_1_event = *header.startup_sound;
				a.vm->current_channel_1_event = *header.startup_sound;
				a.vm->startup_channel_1_event = *header.startup_sound;
				if(a.sounds && !a.screenshot)
					a.sounds->request(*header.startup_sound, 0, 1.0f, 0.0f, -1);
			}
			a.sound_sources.clear();
			const bool learn_opening = !a.save_slot && a.new_game &&
				openrayman::game::learn_10_opening(levels[index]) &&
				(!a.carried_story || !openrayman::game::story_has(*a.carried_story, 1091));
			a.bars_in_place = 120; // any level that opens with a cutscene (Learn_10, Bast_20, ...)
			// The story so far (first_visit.h): a revisit includes the completed intro and Learn_10; a new
			// game has the pirate ship and the intro behind it.
			// Explicit story-bit overrides: 1095 gives
			// Rayman the silver (blue) shot, 1143 the golden one that charges.
			{
				std::vector<std::uint32_t> fix_actors;
				for(const fix_actor_placement& placed : header.placements)
					fix_actors.push_back(placed.super_object.address());
				// The menu starts from Fix's own state, as the game boots: no save is loaded yet.
				bool menu = std::ranges::equal(levels[index], std::string_view("Menu"),
					[](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); });
				// A level reached from another keeps the story the scripts left. Learn_10's
				// first visit runs its director, which sets bit 1091 at the hand-over.
				if(menu)
				{
					a.menu_inherited_story.clear();
					if(a.carried_story)
					{
						const auto boot = a.vm->story_words(fix_actors);
						a.menu_inherited_story = *a.carried_story;
						for(std::size_t i = 0; i < a.menu_inherited_story.size(); i++)
							a.menu_inherited_story[i] &= i < boot.size() ? ~boot[i] : ~0u;
					}
				}
				if(a.carried_story)
					a.vm->set_story_words(fix_actors, *a.carried_story);
				if(menu && saved_language) a.vm->set_story_bit(fix_actors, 1006);
				if(!menu && !a.save_slot && !a.carried_story)
					for(std::uint32_t bit : (learn_opening || (a.intro_start && !openrayman::game::only_new_game(levels[index]))) ? std::span<const std::uint32_t>(openrayman::game::intro_story_bits) : openrayman::game::start_story_bits(levels[index], a.new_game))
						a.vm->set_story_bit(fix_actors, bit);
				a.carried_story.reset();
				a.fix_actors = fix_actors;
				for(std::int32_t bit : a.story_bits)
					if(!a.save_slot) a.vm->set_story_bit(fix_actors, bit);
			}
			a.input.reset();
			a.tick = 0;
			a.trace.restart(levels[index]);
			if(a.recording.rayman)
			{
				a.recording.rayman->restart(levels[index]);
				a.recording.last_picture = -1;
				a.recording.level++;
				for(auto* file : { &a.recording.frames, &a.recording.sounds, &a.recording.floor })
					*file << "level " << levels[index] << '\n';
			}
			try
			{
				a.input = std::make_unique<openrayman::game::input>(*a.live, read_input_actions(files));
				a.vm->page_action = a.input->action(21);
				a.vm->enter_action = a.input->action(20);
				a.vm->jump_action = game::ridden_jump_action(a.game->game_dsb().levels[a.level_index], a.input->action(10));
				// Ours (user, 2026-12-13): E (DirectInput 0x12) acts as End (actions 19, 120: snap camera
				// behind Rayman) for keyboards without a dedicated End key (Num1 shoots even with Num Lock off).
				a.input->set_extra_key(19, 0x12, true);
				a.input->set_extra_key(120, 0x12, true);
			}
			catch(const std::exception& e)
			{
				SDL_Log("No input actions: %s", e.what());
			}
			a.thinkers.clear();
			for(std::size_t n = 0; n < tree.nodes().size(); n++)
			{
				if(tree.node(n).type == super_object_type::actor)
					a.thinkers.push_back(tree.node(n).at.address());
			}
			a.vm->set_actors(a.thinkers);
			a.registry = read_save_registry(files.memory, header, tree);
			if(a.save_slot)
			{
				// With its name and completion: a later save writes them back into the slot's label
				// (the session's default "RAY" renamed the user's TES, 2026-11-27).
				a.saves->slot = a.save_slot;
				std::tie(a.saves->name, a.saves->completion) = openrayman::game::save_slot_label(openrayman::game::save_root(), a.save_slot);
			}
			if(a.autosave_option)
			{
				// --autosave on|off: that slot's choice (the --save slot, or slot 1).
				const unsigned slot = a.save_slot ? a.save_slot : 1;
				if(!openrayman::game::write_autosave(openrayman::game::save_root(), slot, *a.autosave_option))
					SDL_Log("cannot store autosave preference");
				a.saves->settings_slot = 0;
				a.autosave_option.reset();
			}
			openrayman::game::install_save_handlers(*a.vm, files, header, tree, a.game->data_dir().parent_path(), a.saves);
			if(a.input) a.cutscene_skip.bind(*a.vm, *a.input, files);
			update_name_text_input(a, false);
			a.menu_controller = 0;
			a.pause_controller = 0;
			a.name_editor = {};
			a.options_ui = {};
			a.menu_back = {};
			a.menu_continue = {};
			a.menu_camera_anchor = 0;
			a.options_keys = {};
			a.options_releasing = false;
			// Case-blind like the other Menu checks; without input actions the menu can't be routed.
			if(a.input && tree.nodes().size() > 7 && std::ranges::equal(levels[index], std::string_view("Menu"), [](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); }))
			{
				const auto controller = tree.node(6).at.address();
				a.menu_camera_anchor = tree.node(7).at.address();
				a.menu_controller = controller;
				game::install_menu_back_routing(*a.vm, *a.input, controller);
				a.name_editor.bind(*a.vm, *a.input, controller);
				a.vm->before_think = [&a, controller](std::uint32_t self) {
					if(self == a.menu_camera_anchor) {
						auto& vm = *a.vm;
						vm.set_variable(self, 2, game::value::of(game::value_type::super_object, a.options_ui.active ? 0 : controller));
						if(a.options_ui.active) {
							const auto array = vm.get_variable(self, 0);
							vm.set_variable(self, 1, game::value::of(game::value_type::waypoint, vm.memory().u32(array.word() + 12)));
						}
						return false;
					}
					if(self != controller || !a.input) return false;
					auto& vm = *a.vm;
					const bool overwrite = a.saves->confirmation &&
						(a.saves->confirmation_kind == 1 || a.saves->confirmation_kind == 2);
					const bool naming = a.name_editor.update(vm, *a.input, controller, overwrite);
					update_name_text_input(a, a.playing && naming);
					if(naming) {
						// The butterfly lands beside the selected key, or left of the name being typed.
						const auto [bx, by] = a.name_editor.butterfly(vm.language);
						vm.set_variable(self, 53, game::value::integer(bx));
						vm.set_variable(self, 54, game::value::integer(by));
					}
					auto& m = vm.memory();
					const auto [list, behaviour] = normal_behaviour(m, self);
					if(!list || !behaviour) return false;
					// Node 6 behaviours 2 and 11 are the two main-menu variants. Catch
					// confirmation before either script modifies slots or opens behaviour 3.
					std::array<bool, 6> keys = options_keys_now(a);
					const auto before = a.options_keys;
					a.options_keys = keys;
					if(!a.options_ui.active && !a.saves->confirmation && a.menu_back.update(vm, *a.input, controller)) return true;
					if(naming) return false;
					if(a.options_releasing)
					{
						if(std::ranges::none_of(keys, [](bool key) { return key; })) a.options_releasing = false;
						return true;
					}
					if(!a.options_ui.active)
					{
						if(!a.saves->confirmation && a.menu_continue.update(vm, *a.input, controller)) return true;
						if((behaviour != list + 2 * 12 && behaviour != list + 11 * 12) || vm.get_variable(self, 17).as_int() != 3 || !keys[4] || before[4]) return false;
						open_options_page(a, vm);
					}
					else
					{
						step_options_page(a, vm, keys, before);
					}
					if(a.options_ui.active)
					{
						update_hdr_row(a);
						a.options_ui.draw(vm.screen_text(), a.options, a.saves->autosave.value_or(false), a.saves->slot);
						const auto [x, y] = options_cursor(a, vm.screen_text());
						vm.set_variable(self, 53, game::value::integer(x));
						vm.set_variable(self, 54, game::value::integer(y));
					}
					else
					{
						vm.screen_text() = a.options_previous_text;
						constexpr int labels[] = {0x166, 0x167, 0x16d, 0x168, 0, 0x16b}; // 4: dropped, see drop_site_entry
						for(std::size_t i = 0; i < 6; ++i)
							if(!labels[i]) continue;
							else if(auto label = game::resolve_dialog_value(vm, game::value::of(game::value_type::id, labels[i])))
							{
								vm.screen_text().set_text(i, *label); // keeps the slot's wobble and flags
								vm.screen_text().set_field(i, 7, i == 3 ? 3.0f : 1.0f);
								vm.screen_text().set_field(i, 1, i == 3 ? 1.0f : 0.0f);
							}
						vm.set_variable(self, 53, game::value::integer(500));
						vm.set_variable(self, 54, game::value::integer(int(vm.screen_text().at(3).y))); // Options' row
						a.options_releasing = true;
					}
					return true;
				};
			}
			else if(a.input)
			{
				// The pause menu (Fix's controller at 04/00 +0x13E64, normal behaviour 7, selection var16)
				// opens the game's own options pages on Options (var16 2) with confirm action 9. Ours
				// takes over there, as on the main menu (docs/formats/menu.md).
				const auto* fix_objects = files.memory.find({0x04, 0});
				const std::uint32_t pause_actor = fix_objects ? fix_objects->base + 0x13E64 : 0;
				std::uint32_t pause = 0;
				for(auto so : a.vm->actors())
					if(pause_actor && a.vm->actor_of(so) == pause_actor) { pause = so; break; }
				if(!pause) SDL_Log("Pause menu controller not found: the game's own Options stay in the pause menu");
				a.pause_controller = pause;
				if(pause)
				{
					game::install_pause_input_routing(*a.vm, *a.input, pause);
					a.vm->before_think = [&a, pause](std::uint32_t self) {
						if(self != pause || !a.input || !a.vm->paused()) return false;
						auto& vm = *a.vm;
						auto& m = vm.memory();
						const auto [list, behaviour] = normal_behaviour(m, self);
						if(!list || !behaviour) return false;
						std::array<bool, 6> keys = options_keys_now(a);
						const auto before = a.options_keys;
						a.options_keys = keys;
						if(a.options_releasing)
						{
							if(std::ranges::none_of(keys, [](bool key) { return key; })) a.options_releasing = false;
							return true;
						}
						if(!a.options_ui.active)
						{
							if(behaviour != list + 7 * 12 || vm.get_variable(self, 16).as_int() != 2 || !keys[4] || before[4]) return false;
							open_options_page(a, vm);
							// The Lum, cage and mask icons (screen images 15..21) would stay without their counters.
							a.options_hidden_images = vm.particles().take_screen_images(15, 21);
						}
						else
							step_options_page(a, vm, keys, before);
						if(a.options_ui.active)
						{
							update_hdr_row(a);
							a.options_ui.draw(vm.screen_text(), a.options, a.saves->autosave.value_or(false), a.saves->slot);
							// The pause menu's Lum follows the row too (its target is var46/47).
							const auto [x, y] = options_cursor(a, vm.screen_text());
							vm.set_variable(self, 46, game::value::integer(x));
							vm.set_variable(self, 47, game::value::integer(y));
						}
						else
						{
							const auto language = a.options_previous_language;
							vm.screen_text() = a.options_previous_text;
							vm.particles().put_back_screen_images(a.options_hidden_images);
							a.options_hidden_images.clear();
							// Resume, Load, Options, (ours), Abandon, Hall of Doors in the chosen language.
							constexpr int labels[] = {0x16F, 0x167, 0x168, 0, 0x170, 0x169};
							if(language != vm.language)
								for(std::size_t i = 0; i < 6; ++i)
									if(labels[i])
										if(auto label = game::resolve_dialog_value(vm, game::value::of(game::value_type::id, labels[i])))
											vm.screen_text().set_text(i, *label); // keeps highlight and wobble; skips unused slots
							vm.set_variable(self, 46, game::value::integer(500));
							vm.set_variable(self, 47, game::value::integer(int(vm.screen_text().at(2).y))); // Options' row
							a.options_releasing = true;
						}
						return true;
					};
				}
			}
			if(std::ranges::equal(levels[index], std::string_view("Menu"), [](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); }))
			{
				// Fix's own state, without the story bits the Menu only inherited from a game (they are
				// part of the general block and would come back on New Game).
				a.menu_boot_general = openrayman::game::capture_boot_general(*a.vm, a.fix_actors, a.menu_inherited_story, a.registry);
			}
			if(a.carried_general)
			{
				openrayman::game::apply_save_entries(*a.vm, tree, a.registry.general, *a.carried_general, a.registry.general_size);
				a.carried_general.reset();
				if(auto saved = a.level_progress.find(index); saved != a.level_progress.end())
					openrayman::game::apply_save_entries(*a.vm, tree, a.registry.level, saved->second, a.registry.level_size);
			}
			else if(a.save_slot)
			{
				SDL_Log("Save slot %u from %s", a.save_slot, openrayman::game::save_root().string().c_str());
				openrayman::game::load_save_slot(*a.vm, openrayman::game::save_root(), files, header, tree, a.save_slot);
			}
			else if(!a.new_game)
				openrayman::game::apply_revisit_state(*a.vm, tree, levels[index]);
			if(a.save_slot)
				for(std::int32_t bit : a.story_bits) a.vm->set_story_bit(a.fix_actors, bit);
			a.world_controller = header.fix_actors.size() >= 3 ? a.vm->super_object_of(header.fix_actors[2].address()) : 0;
			if(a.carried_cages && a.world_controller)
			{
				for(std::size_t i = 0; i < a.carried_counter_variables.size(); i++)
					a.vm->set_variable(a.world_controller, a.carried_counter_variables[i], openrayman::game::value::integer((*a.carried_cages)[i]));
			}
			a.carried_cages.reset();
			openrayman::game::initialize_level_cage_counter(*a.vm, header, levels[index]);
			openrayman::game::initialize_hall_door_counts(*a.vm, header, tree, levels[index]);
			if(header.main_actor)
			{
				// Rayman's health as the level starts: hit points, their maximum, the top and the saved byte
				// procedure 2 restores (standard game +0x21/+0x22/+0x23/+0x30). Diagnosing #161.
				const auto actor = a.live->u32(header.main_actor->address() + 4);
				const auto standard = actor && a.live->contains(actor + 4, 4) ? a.live->u32(actor + 4) : 0;
				if(standard && a.live->contains(standard, 0x31))
					SDL_Log("Health at %s: %u/%u (top %u, saved %u)%s", levels[index].c_str(), a.live->u8(standard + 0x21),
						a.live->u8(standard + 0x22), a.live->u8(standard + 0x23), a.live->u8(standard + 0x30), a.new_game ? " new game" : "");
			}
			a.camera_super_object = 0;
			for(const fix_actor_placement& placed : header.placements)
			{
				if(a.live->contains(placed.actor.address() + 0x10, 4) && a.live->u32(placed.actor.address() + 0x10))
					a.camera_super_object = placed.super_object.address();
			}
			a.actor_at.clear();
			a.super_object_at.clear();
			a.state_addresses.clear();
			for(const actor_set::entry& actor : a.actors.actors)
			{
				// Where it is: the loader's job for Fix's actors (their placement is in the level header).
				if(auto saved = openrayman::game::global_placement(*a.live, tree.node(actor.node).at.address()))
				{
					float d = 0;
					for(int r = 0; r < 3; r++)
						for(int c = 0; c < 4; c++)
							d = std::max(d, std::abs(saved->m[r][c] - actor.world.m[r][c]));
					if(d > 1e-3f)
						openrayman::game::set_global_placement(*a.live, tree.node(actor.node).at.address(), actor.world);
				}
				auto& states = a.state_addresses.emplace_back();
				for(const memory_location& at : actor.state_at)
					states.push_back(at.address());
				a.actor_at.push_back(tree.node(actor.node).data ? tree.node(actor.node).data->address() : 0);
				a.super_object_at.push_back(tree.node(actor.node).at.address());
			}
			openrayman::game::install_gameplay_fixes(*a.vm, tree, levels[index]);
			a.state_since.assign(a.actors.actors.size(), 0.0);
			a.sound_sector_super_objects.clear();
			a.sound_sector_data.clear();
			for(const sector& s : a.sound_sectors.sectors)
			{
				a.sound_sector_super_objects.push_back(tree.node(s.node).at.address());
				a.sound_sector_data.push_back(tree.node(s.node).data ? tree.node(s.node).data->address() : 0);
			}
			// Where Rayman stands before the hand-over: his saved place (the intro's), so moving him
			// to the hand-over plays what the game plays there.
			a.rayman_sector = rayman_sector_now(a);
			// Levels without an implemented intro use the hand-over shortcut (first_visit.h).
			if(a.new_game && !a.intro_start && !learn_opening && !a.save_slot && !header.placements.empty())
				openrayman::game::apply_first_visit_hand_over(*a.live, *a.vm, tree, levels[index], header.placements[0].super_object.address(), a.camera_super_object);
			a.script_clock = 0;
			a.animation_time = a.start_time.value_or(0.0);
			a.start_time.reset();
			a.shown_actors.clear(); // only for the level --actor-state was given for, not after a reload
			for(const auto& [node, state] : a.start_states)
			{
				for(actor_set::entry& actor : a.actors.actors)
				{
					if(actor.node == node && state < actor.states.size())
					{
						actor.state = state;
						actor.animation = actor.states[state];
						a.shown_actors.insert(node);
					}
				}
			}
			// --behaviour: start an actor's scripts in another normal behaviour, to check parts that wait
			// on what the engine can't do yet (the game's camera, Rayman).
			for(const auto& [node, which] : a.start_behaviours)
			{
				if(node >= tree.nodes().size())
					continue;
				openrayman::game::live_memory& m = *a.live;
				std::uint32_t actor = tree.node(node).data ? tree.node(node).data->address() : 0;
				std::uint32_t brain = actor && m.contains(actor + 0xC, 4) ? m.u32(actor + 0xC) : 0;
				std::uint32_t mind = brain && m.contains(brain, 4) ? m.u32(brain) : 0;
				std::uint32_t model = mind ? m.u32(mind) : 0;
				// The model's behaviour list: a pointer to the array, then its u8 count.
				std::uint32_t list = model ? m.u32(model) : 0;
				if(!list || which >= m.u8(list + 4))
					continue;
				a.vm->change_behaviour(m.u32(mind + 4), m.u32(list) + std::uint32_t(which) * 0xC, false);
			}
			a.start_behaviours.clear();
			a.start_states.clear();
			// Start where the game does. The first two Fix actors look like Rayman and the game camera
			// (placed above and behind him), so look from the camera at Rayman. Levels without them
			// start in the middle, looking along +X.
			auto position = [&](std::size_t i) {
				const auto& p = header.placements[i].matrix.position;
				return glm::vec3(p[0], p[1], p[2]);
			};
			a.camera = fly_camera{};
			a.camera.position = (a.level_stats.min + a.level_stats.max) * 0.5f;
			if(header.placements.size() >= 2 && position(0) != glm::vec3(0) && position(1) != position(0))
			{
				a.camera.position = position(1);
				glm::vec3 to = glm::normalize(position(0) - position(1));
				a.camera.yaw = std::atan2(to.y, to.x);
				a.camera.pitch = std::asin(to.z);
			}
			if(a.start_camera)
			{
				a.camera = *a.start_camera;
				a.start_camera.reset();
			}
			// Without --camera a game starts as the game does: the keyboard to Rayman and the view from
			// the game's camera, which starts where the level puts it (so its arrival move shows).
			// With --camera we fly from there; Tab switches either way.
			else if(a.input && a.camera_super_object && !a.chose_view)
			{
				a.playing = true;
				a.actor_note = (a.dev_tools ? "playing: keys go to the game, Tab to fly" : "");
			}
			a.chose_view = true;
			if(a.start_place && a.vm && a.start_place_tick == 0)
				place_main_actor(a);
			// --time: let the scripts run up to then, so screenshots show what they picked.
			a.silent_run = true;
			run_scripts(a, a.animation_time);
			a.silent_run = false;
			// The startup script requests a cut on its first tick; the camera lands on the second.
			// Both run before the first frame. A revisit takes longer: node 4 puts Rayman by the portal
			// on the first tick, at full size beside the new-game spot, and the portal (node 77) takes
			// him and shrinks him into itself (procedure 173) a few ticks later. The game hides this
			// behind loading and node 4's near-black cover; ours runs on until he is shrunk, up to a
			// second for a level without a portal. A save start (--save) arrives the same way. Each
			// tick sees what the game camera sees, as a drawn frame would (the portal thinks only in view).
			constexpr long settle_ticks = 4;
			if(a.playing && a.camera_super_object && a.vm)
				while(a.tick < 60 && a.scripts)
				{
					if(a.tick >= settle_ticks)
					{
						auto p = openrayman::game::global_placement(*a.live, a.vm->main_actor());
						// A new game has no portal, but a level asked for from the Hall arrives through one
						// (also loaded as a new game reaches it, change_requested_level).
						if((a.new_game && !a.from_hub) || !p || p->uniform_scale() < 0.5f)
							break;
					}
					update_game_camera_visibility(a);
					run_scripts(a, 1.0 / 60.0);
				}
			snapshot_tick_placements(a, true);
			update_actors(a);
			a.screen_font_actor = game::screen_slot_font_actor(files);
			a.dialog_memory = std::make_unique<memory_image>(std::move(files.memory));
			a.dialog_overlay = std::make_unique<dialog_renderer>(*a.dialog_memory, a.archives, *a.device);
			// Every controller glyph is loaded with the level, on this thread with the render
			// context current, so the first dialog of a game needs no PNG work (card: glyph stutter).
			a.dialog_overlay->preload_device_glyphs();
			SDL_Log("%s: %zu meshes, %zu triangles, %zu textures (%zu missing), %llu ms", levels[index].c_str(),
				a.level_stats.meshes, a.level_stats.triangles, a.level_stats.textures, a.level_stats.missing_textures,
				static_cast<unsigned long long>(SDL_GetTicks() - start));

		}
		catch(const std::exception& e)
		{
			a.level_error = e.what();
			// Nothing of the old (or half-loaded) level may keep running against the empty bank and
			// actor list: its scripts, input and the tables that index the actors. The interpreter
			// goes before the memory it works on.
			a.vm.reset();
			a.input.reset();
			a.live.reset();
			a.thinkers.clear();
			a.actor_at.clear();
			a.super_object_at.clear();
			a.state_addresses.clear();
			a.generated_looks.clear();
			a.generated_entry.clear();
			reset_smooth_motion(a);
			a.camera_super_object = 0;
			a.menu_controller = 0;
			a.bank = {};
			a.actors = {};
			a.level->load({}, {}, a.archives);
			SDL_Log("Could not load %s: %s", levels[index].c_str(), e.what());
		}
		update_title(a);
	}

	void step_level(app& a, long delta)
	{
		if(!a.game || a.game->game_dsb().levels.empty())
			return;
		long count = static_cast<long>(a.game->game_dsb().levels.size());
		load_level(a, static_cast<std::size_t>((static_cast<long>(a.level_index) + delta % count + count) % count));
	}

	bool open_game(app& a, const fs::path& folder)
	{
		try
		{
			auto game = game_data::locate(folder);
			if(!game)
			{
				show_error(a, "No Rayman 2 data found in:\n" + folder.string() +
					"\n\nChoose the folder Rayman 2 is installed in (the one containing Rayman2.exe and Data).");
				return false;
			}

			std::vector<std::unique_ptr<cnt_archive>> archives;
			std::vector<texture_ref> textures;
			for(const fs::path& path : game->texture_archives())
			{
				archives.push_back(std::make_unique<cnt_archive>(path));
				for(const cnt_entry& entry : archives.back()->entries())
					textures.push_back({ archives.back().get(), &entry });
			}

			a.sounds.reset();
			a.game = std::move(game);
			a.sounds = std::make_unique<sound_player>(*a.game);
			a.sound_gain = 1;
			a.sound_held = false;
			a.archives = std::move(archives);
			a.loading = std::make_unique<loading_screen>(a.archives, *a.device);
			a.loading_at = app::loading_phase::none;
			a.level_fade.reset();
			a.splash.reset();
			const bool start_splash = a.show_splash && a.loading->has_picture("UbiSoft");
			if(start_splash)
			{
				a.splash.begin();
				if(a.sounds)
				{
					a.sounds->set_master_gain(0);
					a.sound_gain = 0;
					a.sounds->set_paused(true);
					a.sound_held = true;
				}
			}
			a.textures = std::move(textures);
			a.music_files = a.game->music_files();
			a.music_index.reset();
			if(a.music)
				a.music->stop();
			if(!a.screenshot) save_folder(folder);
			show_texture(a, 0);

			if(!a.level)
				return true;

			const auto& levels = a.game->game_dsb().levels;
			auto start = std::ranges::find_if(levels, [&](const std::string& name) {
				return std::ranges::equal(name, a.start_level, [](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); });
			});
			const auto index = start == levels.end() ? 0 : static_cast<std::size_t>(start - levels.begin());
			a.new_game = (a.start_mode || !a.save_slot) && openrayman::game::start_as_new_game(levels[index], a.start_mode);
			a.from_hub = false;
			load_level(a, index);
			// A screenshot follows a level change the --time run asked for (the new level runs its
			// own --time from the start), so the menu's New Game can be checked in one shot.
			if(a.screenshot)
				change_requested_level(a);
			a.show_splash = false;
			if(start_splash)
				a.last_frame = 0;
			return true;
		}
		catch(const render_device_error&) { throw; }
		catch(const std::exception& e)
		{
			show_error(a, "Could not read the Rayman 2 data in " + folder.string() + ":\n" + e.what());
			return false;
		}
	}

	void SDLCALL folder_picked(void* userdata, const char* const* files, int)
	{
		// Our own reference to the shared state, made by pick_folder for this one call.
		std::unique_ptr<std::shared_ptr<app::folder_pick>> held(static_cast<std::shared_ptr<app::folder_pick>*>(userdata));
		auto& pick = **held;
		std::lock_guard lock(pick.mutex);
		pick.picking = false;
		if(files && files[0])
			pick.folder = fs::path(reinterpret_cast<const char8_t*>(files[0]));
	}

	void pick_folder(app& a)
	{
		{
			std::lock_guard lock(a.picker->mutex);
			if(a.picker->picking)
				return;
			a.picker->picking = true;
		}
		SDL_ShowOpenFolderDialog(&folder_picked, new std::shared_ptr<app::folder_pick>(a.picker), a.window(), nullptr, false);
	}

	// A seekable stream lets SDL write the BMP headers before sending it through a pipe.
	bool write_capture_stdout(SDL_Surface* surface)
	{
		auto* stream = SDL_IOFromDynamicMem();
		if(!stream) return false;
		bool saved = SDL_SaveBMP_IO(surface, stream, false);
		if(saved)
		{
			const auto size = SDL_GetIOSize(stream);
			const auto* bytes = SDL_GetPointerProperty(SDL_GetIOProperties(stream),
				SDL_PROP_IOSTREAM_DYNAMIC_MEMORY_POINTER, nullptr);
#ifdef _WIN32
			saved = _setmode(_fileno(stdout), _O_BINARY) != -1;
#endif
			saved = saved && size > 0 && bytes && std::fwrite(bytes, 1, std::size_t(size), stdout) == std::size_t(size)
				&& std::fflush(stdout) == 0;
			if(!saved) SDL_SetError("Could not write BMP to standard output");
		}
		SDL_CloseIO(stream);
		return saved;
	}

	void make_capture_opaque(SDL_Surface& surface)
	{
		// The window shows colour only, regardless of the alpha that each pass wrote.
		auto* bytes = static_cast<std::uint8_t*>(surface.pixels);
		for(int i = 3; i < surface.h * surface.pitch; i += 4)
			bytes[i] = 255;
	}

	// A quarter-size copy of a frame read back for Shift+F10 (on the picture worker); a frame the
	// GPU already shrank is only made opaque and written.
	void save_small_picture(SDL_Surface* full, const fs::path& path, bool shrink)
	{
		SDL_Surface* small = shrink ? SDL_CreateSurface(full->w / 4, full->h / 4, SDL_PIXELFORMAT_RGBA32) : full;
		if(!small)
			return;
		if(shrink)
			SDL_BlitSurfaceScaled(full, nullptr, small, nullptr, SDL_SCALEMODE_LINEAR);
		make_capture_opaque(*small);
		SDL_SaveBMP(small, path.string().c_str());
		if(shrink)
			SDL_DestroySurface(small);
	}

	void toggle_recording(app& a, bool pictures);

	bool draw(app& a)
	{
		// Diagnostic: OPENRAYMAN_RECORD=1 starts an F10 recording with the first frame drawn (2 also
		// saves pictures), so a recording can be made headless (--screenshot, --keys).
		if(static bool asked = false; !asked && a.game)
		{
			asked = true;
			if(const char* record = std::getenv("OPENRAYMAN_RECORD"); record && *record && *record != '0' && !a.recording.active())
				toggle_recording(a, *record == '2');
		}
		const char* draw_trace_path = std::getenv("OPENRAYMAN_DRAW_TRACE");
		if(draw_trace_path || a.recording.active())
		{
			static std::ofstream log = draw_trace_path ? std::ofstream(draw_trace_path) : std::ofstream();
			static unsigned long long frame = 0;
			std::string camera;
			if(a.live && a.camera_super_object)
				if(auto placed = openrayman::game::global_placement(*a.live, a.camera_super_object))
					camera = std::format(" camera={:.3f},{:.3f},{:.3f} back={:.4f},{:.4f},{:.4f}", placed->m[0][3], placed->m[1][3], placed->m[2][3],
						-placed->m[0][1], -placed->m[1][1], -placed->m[2][1]);
			const std::string block = std::format("DRAW {} level={} tick={} fraction={:.6f}{}\n", ++frame,
				a.game ? a.game->game_dsb().levels[a.level_index] : "", a.tick, a.script_clock * 60.0, camera)
				+ a.actor_draw_trace;
			if(log.is_open())
				log << block << std::flush;
			if(a.recording.active())
				a.recording.frames << block;
		}
		const bool level_view = a.game && a.mode == app::view::level;
		const auto size = a.device->begin_frame(level_view ? std::optional(a.options.antialiasing) : std::nullopt);
		const auto [w, h] = size;
		if(w <= 0 || h <= 0) return false;
		// What the level view shows: the fly camera normally, and while the scripts run the game's own
		// camera, which move_camera publishes as its super object's global transform (eye at +4, its
		// -Y axis forward, Z up). The fly camera takes that position and direction too, so Tab back
		// to flying starts from where the game camera was.
		glm::vec3 eye = a.camera.position, forward = a.camera.forward(), up(0, 0, 1);
		glm::vec3 tick_eye = eye, tick_forward = forward, tick_up = up;
		if(level_view && a.playing && a.live && a.camera_super_object)
			if(auto placed = openrayman::game::global_placement(*a.live, a.camera_super_object))
			{
				auto unpack = [](const openrayman::affine& m, glm::vec3& out_eye, glm::vec3& out_forward, glm::vec3& out_up) {
					out_eye = glm::vec3(m.m[0][3], m.m[1][3], m.m[2][3]);
					glm::vec3 back(-m.m[0][1], -m.m[1][1], -m.m[2][1]);
					glm::vec3 top(m.m[0][2], m.m[1][2], m.m[2][2]);
					if(glm::length(back) > 1e-4f)
						out_forward = glm::normalize(back);
					if(glm::length(top) > 1e-4f)
						out_up = glm::normalize(top);
				};
				unpack(*placed, tick_eye, tick_forward, tick_up);
				a.camera.position = tick_eye;
				a.camera.yaw = std::atan2(tick_forward.y, tick_forward.x);
				a.camera.pitch = std::asin(std::clamp(tick_forward.z, -1.0f, 1.0f));
				eye = tick_eye; forward = tick_forward; up = tick_up;
				const float alpha = smooth_motion_alpha(a);
				if(alpha < 1.0f && a.camera_snapshot.valid)
					unpack(a.camera_snapshot.blended(alpha), eye, forward, up);
			}
		// Flying (Tab) while the scripts run: the view is the fly camera's, but the game's view checks
		// (in view, distance limits) still go by the game camera, as the game has no other. From the
		// fly camera, flying near Ski_10's tunnel chickens woke them, far from Rayman (user, 2026-12-21).
		if(level_view && !a.playing && a.scripts && a.live && a.camera_super_object)
			if(auto placed = openrayman::game::global_placement(*a.live, a.camera_super_object))
			{
				const auto& m = *placed;
				tick_eye = glm::vec3(m.m[0][3], m.m[1][3], m.m[2][3]);
				const glm::vec3 back(-m.m[0][1], -m.m[1][1], -m.m[2][1]), top(m.m[0][2], m.m[1][2], m.m[2][2]);
				if(glm::length(back) > 1e-4f) tick_forward = glm::normalize(back);
				if(glm::length(top) > 1e-4f) tick_up = glm::normalize(top);
			}
		if(level_view)
		{
			// Like the game: the background colour of the fog where the camera is; a plain sky elsewhere.
			glm::vec3 sky(0.43f, 0.59f, 0.78f);
			if(auto background = a.level->background(eye))
				sky = *background;
			a.device->clear_frame(sky.r, sky.g, sky.b);
		}
		else
			a.device->clear_frame(0.08f, 0.08f, 0.1f);

		if(level_view && w > 0 && h > 0)
		{
			// The real game's renderer reported a 0.9 radian vertical angle in Learn_10 (r2live,
			// 2026-10-30). Keep the fly camera's own field of view for level exploration.
			float aspect = float(w) / float(h);
			glm::mat4 projection = a.playing && a.live && a.camera_super_object
				? glm::perspective(0.9f, aspect, 0.1f, 2000.0f) : a.camera.projection(aspect);
			glm::mat4 view = openrayman::view_from(eye, forward, up);
			{
				game::profiler::scope timed(game::profiler::zone::draw);
				if(game::profiler::enabled())
					game::profiler::add(game::profiler::zone::gpu, a.device->begin_gpu_timer());
				light override_light;
				const light* override_fog = nullptr;
				if(a.vm && a.vm->fog_override().enabled)
				{
					const auto& fog = a.vm->fog_override();
					override_light.color = fog.colour;
					override_light.near = std::min(fog.near, fog.far);
					override_light.far = std::max(fog.near, fog.far);
					override_light.fog_near_blend = std::clamp(fog.near_blend, 0.0f, 255.0f) / 255.0f;
					override_light.fog_far_blend = std::clamp(fog.far_blend, 0.0f, 255.0f) / 255.0f;
					override_fog = &override_light;
				}
				const auto bounds = a.vm && a.show_cutscene_bars ? a.vm->world_view_bounds() : openrayman::game::interpreter::view_bounds{};
				a.level->set_bars(float(std::clamp(bounds.top, 0, 1000)) / 1000.0f, float(std::clamp(bounds.bottom, 0, 1000)) / 1000.0f);
				a.level->draw(view, projection, eye, override_fog, override_fog ? std::max(a.vm->fog_override().infinite, override_light.far) : 0.0f);
			}
			a.device->resolve_scene();
			a.device->end_gpu_timer(); // after the resolve: F8's GPU time includes the MSAA resolve and HDR tone-map
			// Not while a cutscene skip runs: the drawn view is held, and the skip's ticks refresh
			// visibility from the game camera themselves (update_game_camera_visibility).
			if(a.scripts && !a.cutscene_skip.running())
			{
				// 0x45C450 refreshes visibility after the brains on every drawn frame,
				// including normal play; sector wake sets 0x800 until this pass. Play mode skipped
				// it from ee1a41b to here, so actors that think only in view (the Jail_20 chute Lums)
				// stayed asleep in their placeholder look.
				game::profiler::scope timed(game::profiler::zone::visibility);
				a.vm->seen_from = { tick_eye.x, tick_eye.y, tick_eye.z };
				update_visibility(a, projection * openrayman::view_from(tick_eye, tick_forward, tick_up));
			}
			// A failed save (slot write, autosave choice) is kept in the session; say it once in the
			// log, so a missing slot or question can be traced (user, 2026-11-21).
			{
				static std::string logged_save_error;
				if(a.saves->error != logged_save_error)
				{
					if(!a.saves->error.empty()) SDL_Log("Save error: %s", a.saves->error.c_str());
					logged_save_error = a.saves->error;
				}
			}
			if(a.vm && a.dialog_overlay)
			{
				auto dialogs = game::visible_dialogs(*a.vm);
				// Paused (procedure 306), the speech boxes (Murfy's tutorial subtitles) wait with the
				// world; only the pause menu's text shows (user, 2026-11-15, card 38).
				if(a.vm->paused() || a.saves->confirmation)
					dialogs.clear();
				const bool prompts_on = button_prompts_enabled(a);
				const auto glyph_dev = current_glyph_device(a);
				auto tr = [&](game::ui_key key) { return game::ui_text(key, a.vm->language, prompts_on ? glyph_dev : game::glyph_device::keyboard); };
				auto menu_slots = menu_text_now(a);
				if(a.saves->question) {
					menu_slots.clear();
					menu_slots.set(0,500,450,"/C:" + tr(game::ui_key::autosave_question),255,14);
					menu_slots.set(2,390,580,tr(game::ui_key::yes),255,14); menu_slots.set(3,560,580,tr(game::ui_key::no),255,14);
					menu_slots.set_field(a.saves->choice ? 2 : 3,7,3);
				}
				// Screen slots are the separate menu/HUD text path (0x465C10). Their
				// text IDs are resolved by the script handlers before reaching here.
				if(a.screen_font_actor)
					for(std::size_t slot_index = 0; const auto& slot : menu_slots.all())
						// 0x465C10: while paused (procedure 306) only slots 0..14 are drawn, the pause
						// menu's own; the in-game HUD's counters (the level's Lums and cages) wait.
						if(slot_index++ < 15 || !a.vm->paused())
						if(slot.used && slot.alpha && !slot.text.empty())
						{
							auto text = game::screen_slot_dialog(slot);
							text.template_actor = a.screen_font_actor;
							// 0x4660B0: the colour mode picks the tint (0/1 blue, 2 red, 3 yellow, as
							// the /O codes), the slot's alpha fades it (the menu greys entries out at 90),
							// and the pulse changes both vertical edges by sin(5 t) * 7 slot units.
							std::array<float, 4> tint{110 / 255.0f, 190 / 255.0f, 1, slot.alpha / 255.0f};
							if(slot.flags & game::screen_text::colour_set)
							{
								if(slot.colour == 2) tint = {250 / 255.0f, 70 / 255.0f, 70 / 255.0f, tint[3]};
								else if(slot.colour == 3) tint = {1, 1, 120 / 255.0f, tint[3]};
							}
							text.tint = tint;
							text.edge = a.vm->particles().draws_gauge(slot.owner) && !game::has_line_break(slot.text);
							const float pulse = std::sin(float(a.vm->clock()) / 1000.0f * 5.0f) * 7.0f;
							if(slot.flags & game::screen_text::flash_word) {
								text.flash_character = slot.word;
								text.flash_pulse = pulse;
							} else if(slot.wobble) text.pulse = pulse;
							dialogs.push_back(std::move(text));
						}
				auto add_overlay_text = [&](const std::string& message, float x, float y, float size, float alpha, bool edge) {
					game::dialog_text text;
					text.prepared = message; text.revealed = int(message.size()); text.template_actor = a.screen_font_actor;
					auto metrics = game::screen_slot_metrics(size);
					text.widths.fill(float(metrics.advance)); text.widths[0] = float(metrics.space);
					text.default_scale = 1; text.line_height = float(metrics.line_height);
					text.screen = true; text.x = x; text.y = y; text.z = size;
					text.tint = std::array<float, 4>{0.5f, 1.0f, 0.5f, alpha}; text.edge = edge;
					dialogs.push_back(std::move(text));
				};
				if(a.cutscene_skip.prompting(SDL_GetTicks()))
				{
					// "Hold to skip": brighter and its three dots filling in as the hold runs.
					const float held = a.cutscene_skip.hold_progress(SDL_GetTicks());
					add_overlay_text("/C:" + tr(game::ui_key::skip_prompt) + std::string(std::size_t(held * 3.0f + 0.001f), '.'), 500, 945, 8, 0.6f + 0.4f * held, false);
				}
				if(a.saves->question)
				{
					// Drawn from the same slots used for pointer hit testing.
				}
				else if(a.saves->explaining)
				{
					add_overlay_text("/C:" + tr(game::ui_key::lum_hint), 500, 400, 12, 1, false);
					add_overlay_text("/C:" + tr(game::ui_key::saving_hint), 500, 480, 12, 1, false);
					add_overlay_text("/C:" + tr(game::ui_key::power_hint), 500, 560, 10, 1, false);
					add_overlay_text("/C:" + tr(game::ui_key::continue_hint), 500, 660, 10, 1, false);
				}
				float saving = game::saving_alpha(*a.saves);
				// It floats with the Lum beside it (the same gentle bob).
				if(saving > 0)
				{
					const float seconds = float(SDL_GetTicks()) / 1000.0f, bob = 3.1f * std::sin(seconds * 3.0f);
					add_overlay_text(tr(game::ui_key::saving), 755, 920 + bob, 8, saving, true);
					// The dots hop one after another, as if a wave ran under them (each character is 18 units
					// wide at this size, screen_slot_metrics).
					for(int dot = 0; dot < 3; ++dot)
					{
						const float hop = std::max(0.0f, std::sin(seconds * 5.0f - float(dot) * 0.8f));
						add_overlay_text(".", 755 + 18.0f * float(tr(game::ui_key::saving).size() + dot), 920 + bob - 14.0f * hop * hop, 8, saving, true);
					}
				}
				const auto& boxes = a.vm->particles().screen_rectangles();
				for(auto& d : dialogs)
					game::prepare_dialog_prompts(d, boxes, glyph_dev, a.vm->language, prompts_on);
				const auto images = a.vm->particles().screen_draw_images(a.vm->paused());
				// OPENRAYMAN_OVERLAY_LOG: with a screenshot, what is on the screen and each piece's class
				// (edge HUD or the centred block), for tools/text_pictures.py.
				if(a.screenshot && std::getenv("OPENRAYMAN_OVERLAY_LOG"))
				{
					for(const auto& d : dialogs)
						SDL_Log("OVERLAY %s edge=%d at %.1f,%.1f,%.1f '%s'", d.tint ? "slot" : d.screen ? "text" : "world text", d.edge, d.x, d.y, d.z,
							(d.prepared.empty() ? d.text : d.prepared).c_str());
					for(const auto& b : boxes)
						SDL_Log("OVERLAY box %.1f,%.1f - %.1f,%.1f alpha %.0f", b.first[0], b.first[1], b.second[0], b.second[1], b.alpha);
					for(const auto& i : images)
						SDL_Log("OVERLAY picture %d edge=%d owner=%08X %.1f,%.1f - %.1f,%.1f alpha %.0f", i.slot, i.edge, i.owner, i.first[0], i.first[1], i.second[0], i.second[1], i.second[2]);
				}
				// Already drawn if something of the screen pass goes over them (level_renderer::set_bars).
				const bool show_bars = a.show_cutscene_bars && !(a.level && a.level->take_bars_drawn());
				if(!dialogs.empty() || !boxes.empty() || !images.empty() ||
					(show_bars && (a.vm->world_view_bounds().top > 0 || a.vm->world_view_bounds().bottom < 1000)))
					a.dialog_overlay->draw(dialogs, boxes, images, projection * view, projection, w, h, a.animation_time, a.vm->world_view_bounds(), show_bars, saving);
			}
		}
		else if(a.texture && w > 0 && h > 0)
		{
			// Fit inside the window with a margin. Scale up by whole steps so pixels stay crisp.
			float fit = std::min((w * 0.9f) / a.texture_width, (h * 0.9f) / a.texture_height);
			float scale = fit >= 1.0f ? std::floor(fit) : fit;
			float half_w = a.texture_width * scale / w;
			float half_h = a.texture_height * scale / h;

			a.device->bind_pipeline(a.browser_pipeline);
			a.device->set_quad_rect({-half_w, -half_h, half_w, half_h});
			a.device->use_texture_unit_zero();
			a.device->bind_texture(a.texture);
			a.device->draw(0, 4);
		}

		if(a.loading && a.skip_fade.at != game::skip_fade::phase::none)
			a.loading->draw_black(a.skip_fade.darkness(), w, h);
		if(a.loading)
		{
			// OPENRAYMAN_LOADING_PREVIEW=<picture> shows a loading screen fully (screenshots).
			static const char* preview = std::getenv("OPENRAYMAN_LOADING_PREVIEW");
			// OPENRAYMAN_SPLASH_PREVIEW=1 shows the startup Ubi Soft splash screen (screenshots).
			static const char* splash_preview = std::getenv("OPENRAYMAN_SPLASH_PREVIEW");
			if(preview)
			{
				static const char* time = std::getenv("OPENRAYMAN_LOADING_PREVIEW_TIME");
				static const char* fade = std::getenv("OPENRAYMAN_LOADING_PREVIEW_ALPHA");
				const float seconds = time ? std::strtof(time, nullptr) : float(SDL_GetTicks()) / 1000.0f;
				const float alpha = fade ? std::strtof(fade, nullptr) : 1.0f;
				a.loading->draw(preview, std::isfinite(alpha) ? alpha : 1.0f, 1,
					std::isfinite(seconds) ? std::clamp(seconds, 0.0f, 3600.0f) : 0.0f, w, h);
			}
			else if(splash_preview && std::string_view(splash_preview) != "0")
			{
				static const char* fade = std::getenv("OPENRAYMAN_SPLASH_PREVIEW_ALPHA");
				const float alpha = fade ? std::strtof(fade, nullptr) : 1.0f;
				a.loading->draw_splash("UbiSoft", std::isfinite(alpha) ? alpha : 1.0f, w, h);
			}
			else if(a.splash.active())
				a.loading->draw_splash("UbiSoft", a.splash.alpha(), w, h);
			else if(a.loading_at != app::loading_phase::none)
			{
				const float alpha = a.loading_at == app::loading_phase::in ? a.loading_time / loading_fade
					: a.loading_at == app::loading_phase::out ? 1 - a.loading_time / loading_fade_out : 1;
				// The Lums come in only after the level has loaded (the first moment of the hold), so the
				// load's pause shows on a still picture rather than freezing them mid-hop.
				const float lums = a.loading_at == app::loading_phase::in ? 0
					: a.loading_at == app::loading_phase::hold ? a.loading_time / 0.3f : 1;
				// Their clock starts with them, so the first hop starts as they appear.
				const float lum_seconds = a.loading_at == app::loading_phase::hold ? a.loading_time
					: a.loading_at == app::loading_phase::out ? loading_hold + a.loading_time : 0;
				a.loading->draw(a.loading_picture, alpha, lums, lum_seconds, w, h);
			}
		}

		const float level_alpha = a.level_fade.alpha();
		if(a.loading && level_alpha > 0) a.loading->draw_black(level_alpha, w, h);

		auto screenshot = a.screenshot;
		if(!screenshot && a.snapshot)
		{
			screenshot = a.snapshot;
			a.snapshot.reset();
		}
		// Optional sequence alongside a real interactive replay, once per simulation tick.
		if(const char* directory = std::getenv("OPENRAYMAN_DRAW_CAPTURES"))
			if(const char* range = std::getenv("OPENRAYMAN_CAPTURE_TICKS"))
			{
				long from = 0, to = 0;
				static long captured = -1;
				if(std::sscanf(range, "%ld-%ld", &from, &to) == 2 && a.tick >= from && a.tick <= to && a.tick != captured)
				{
					screenshot = fs::path(directory) / std::format("tick{}.bmp", a.tick);
					captured = a.tick;
				}
			}
		if(screenshot && a.benchmark_frames <= 1)
		{
			SDL_Surface* surface = a.device->read_rgba8(size);
			bool saved = false;
			if(surface && *screenshot == "-")
				saved = write_capture_stdout(surface);
			else if(surface)
			{
				make_capture_opaque(*surface);
				saved = SDL_SaveBMP(surface, screenshot->string().c_str());
			}
			if(!saved)
				SDL_Log("Could not save screenshot: %s", SDL_GetError());
			SDL_DestroySurface(surface);
		}

		if(a.recording.active() && a.recording.pictures && a.tick % 4 == 0 && a.tick != a.recording.last_picture && w >= 4 && h >= 4)
		{
			// A quarter-size picture every 4 ticks, named by tick, to line up with frames.txt.
			a.recording.last_picture = a.tick;
			// Vulkan shrinks it on the GPU; OpenGL returns the full frame, shrunk on the worker.
			if(SDL_Surface* full = a.device->read_rgba8(size, 4))
			{
				if(!a.recording.saver)
					a.recording.saver = std::make_unique<picture_saver>();
				a.recording.saver->add(full, a.recording.folder / (a.recording.level > 1 ? std::format("level{}_tick{}.bmp", a.recording.level, a.tick) : std::format("tick{}.bmp", a.tick)), full->w > w / 4);
			}
		}
		// Keep the load frame fully black even with debug overlays enabled.
		if(level_alpha < 1 && !a.splash.active() && a.recording.active())
		{
			// A small red square in the top right corner while recording (not in the pictures). Drawn
			// as a textured quad like the F8 overlay: under Vulkan, the clear_colour_rect it used
			// (vkCmdClearAttachments) lost the device after some seconds of play in Learn_31 (user,
			// 2026-11-25; reproduced with OPENRAYMAN_RECORD=1, not without the square).
			if(!a.recording_texture)
			{
				static constexpr std::uint8_t red[4] = { 230, 26, 26, 255 };
				a.recording_texture = a.device->create_texture({ 1, 1, std::span(red, 4) });
			}
			const float x0 = -1 + 2.0f * float(w - 28) / float(w), x1 = -1 + 2.0f * float(w - 12) / float(w);
			const float y1 = 1 - 2.0f * 12 / float(h), y0 = 1 - 2.0f * 28 / float(h);
			a.device->bind_pipeline(a.profiler_pipeline);
			a.device->set_quad_rect({ x0, y0, x1, y1 });
			a.device->use_texture_unit_zero();
			a.device->bind_texture(a.recording_texture);
			a.device->draw(0, 4);
		}
		if(level_alpha < 1 && !a.splash.active()) draw_profile(a, w, h);
		game::profiler::scope timed(game::profiler::zone::swap);
		a.device->present();
		a.level_fade.frame_presented();
		return true;
	}

	// F10: start or stop a debug recording (see app::debug_recording; docs/TESTING.md).
	void toggle_recording(app& a, bool pictures)
	{
		auto& r = a.recording;
		if(r.active())
		{
			r.frames.close();
			r.sounds.close();
			openrayman::game::set_floor_log(nullptr);
			r.floor.close();
			r.rayman.reset();
			SDL_Log("Recording saved to %s", r.folder.string().c_str());
			update_title(a);
			return;
		}
		const auto now = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
		r.folder = output_folder() / "recordings" / std::format("rec_{:%Y%m%d_%H%M%S}", now);
		std::error_code error;
		fs::create_directories(r.folder, error);
		r.frames.open(r.folder / "frames.txt");
		if(!r.frames.is_open())
		{
			SDL_Log("Could not start a recording in %s", r.folder.string().c_str());
			return;
		}
		r.sounds.open(r.folder / "sounds.txt");
		r.floor.open(r.folder / "floor.txt");
		openrayman::game::set_floor_log(r.floor.is_open() ? &r.floor : nullptr);
		const std::string level = a.game ? a.game->game_dsb().levels[a.level_index] : "";
		r.rayman = std::make_unique<openrayman::game_trace>(false);
		r.rayman->open((r.folder / "rayman.txt").string(), a.trace_vars);
		r.rayman->restart(level);
		r.pictures = pictures;
		r.last_picture = -1;
		r.level = 1;
		r.started = SDL_GetTicks();
		std::ofstream(r.folder / "info.txt") << std::format(
			"OpenRayman {}\nlevel {}\nstarted at tick {}\nplaying {}\nscripts {}\npictures {}\ncamera {:.3f},{:.3f},{:.3f}\n"
			"frames.txt: every drawn frame (DRAW line: tick, camera; then every actor)\n"
			"rayman.txt: Rayman and the held keys every tick (r2live format)\nsounds.txt: actor sounds as they start\n"
			"floor.txt: every tick Rayman was on the ground and the floor search let him go\n",
			version, level, a.tick, a.playing, a.scripts, pictures, a.camera.position.x, a.camera.position.y, a.camera.position.z);
		SDL_Log("Recording to %s (F10 to stop)", r.folder.string().c_str());
		update_title(a);
	}

	void step_texture(app& a, long delta)
	{
		if(a.textures.empty())
			return;
		long count = static_cast<long>(a.textures.size());
		long next = (static_cast<long>(a.texture_index) + delta % count + count) % count;
		show_texture(a, static_cast<std::size_t>(next));
	}

	void step_music(app& a, long delta)
	{
		if(a.music_files.empty())
			return;
		long count = static_cast<long>(a.music_files.size());
		long current = a.music_index ? static_cast<long>(*a.music_index) : (delta > 0 ? -1 : 0);
		play_music(a, static_cast<std::size_t>((current + delta % count + count) % count));
	}
	void prepare_2d(app& a)
	{
		a.device->prepare_shader(shader_id::browser);
		a.device->prepare_shader(shader_id::profiler);
		a.vao = a.device->create_vertex_layout();
		a.browser_pipeline = a.device->create_pipeline({shader_id::browser, a.vao, primitive::triangle_strip});
		a.profiler_pipeline = a.device->create_pipeline({shader_id::profiler, a.vao, primitive::triangle_strip,
			{.blend = pipeline_blend::alpha}});
	}

	void open_gl(app& a, int width, int height)
	{
		auto device = std::make_unique<gl_device>();
		if(!device->open("OpenRayman", width, height))
			throw std::runtime_error("Could not create an OpenGL 3.3 or OpenGL ES 3.0 window. Make sure your graphics drivers are up to date.\n\n"
				+ std::string(SDL_GetError()));
		a.device = std::move(device);
		prepare_2d(a);
		a.level = std::make_unique<level_renderer>(*a.device);
	}

#if OPENRAYMAN_VULKAN
	void restore_gl_display(app& a, const render_device_error& error)
	{
		SDL_Log("Vulkan failed; using OpenGL: %s", error.what());
		int width = 1280, height = 720;
		SDL_GetWindowSize(a.window(), &width, &height);
		// The window goes away: nothing may stay tied to it (relative mouse, text input).
		stop_looking(a);
		update_name_text_input(a, false);
		a.release_renderer();
		open_gl(a, width, height);
		a.running_vulkan = false;
		apply_display(a);
		a.device->set_vsync(a.vsync);
	}

	SDL_AppResult recover_renderer(void* state, const render_device_error& error)
	{
		auto& a = *static_cast<app*>(state);
		try
		{
			// Keep the level and the viewer's lighting settings (--lighting, --luminosity,
			// --edge-clamp or their keys) across the switch, not the start level and the defaults.
			const auto level_index = a.level_index;
			const bool had_level = a.level != nullptr;
			const bool lighting = had_level && a.level->lighting();
			const float luminosity = had_level ? a.level->luminosity() : 0.5f;
			const bool edge_clamp = had_level && a.level->edge_clamp();
			restore_gl_display(a, error);
			if(a.game)
			{
				const auto folder = a.game->data_dir();
				const auto texture = a.texture_index;
				if(!open_game(a, folder)) return SDL_APP_FAILURE;
				if(a.level_index != level_index && level_index < a.game->game_dsb().levels.size())
					load_level(a, level_index);
				show_texture(a, texture);
			}
			if(had_level && a.level)
			{
				a.level->set_lighting(lighting);
				a.level->set_luminosity(luminosity);
				a.level->set_edge_clamp(edge_clamp);
			}
			return SDL_APP_CONTINUE;
		}
		catch(const std::exception& fallback_error)
		{
			SDL_Log("OpenGL fallback failed: %s", fallback_error.what());
			return SDL_APP_FAILURE;
		}
	}
#endif

}

SDL_AppResult SDL_AppInit(void** appstate, int argc, char** argv)
{
	SDL_SetAppMetadata("OpenRayman", version, "game.openrayman");
	// Open the Steam Controller through SDL's HIDAPI driver, so it works without Steam running
	// (docs/TESTING.md has the note about Steam Input).
	SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "1");
	SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_STEAM, "1");
	// X11 reads this at video initialization. Keep the desktop launch path
	// independent of Steam and honor an explicit SDL hint value.
	if(SDL_GetHintBoolean("SteamDeck", false) || SDL_GetHintBoolean("SteamTenfoot", false))
		SDL_SetHintWithPriority(SDL_HINT_ENABLE_STEAM_SCREEN_KEYBOARD, "1", SDL_HINT_DEFAULT);
	hang_watch::start();
	if(!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD))
	{
		SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "OpenRayman", SDL_GetError(), nullptr);
		return SDL_APP_FAILURE;
	}

	auto a = std::make_unique<app>();
	int window_width = 1280, window_height = 720;
	for(int n = 1; n + 1 < argc; ++n)
		if(std::string_view(argv[n]) == "--window-size")
		{
			int w = 0, h = 0;
			if(std::sscanf(argv[n + 1], "%dx%d", &w, &h) == 2 && w > 0 && h > 0)
			{ window_width = w; window_height = h; }
		}

	a->music = std::make_unique<music_player>();
	a->options = game::read_options(game::save_root());
	if(const char* visual = std::getenv("OPENRAYMAN_VISUAL_IMPROVEMENTS"))
	{
		const std::string_view value(visual);
		if(value == "0" || value == "1")
			a->options.visual_improvements = value == "1";
	}
	if(const char* smooth = std::getenv("OPENRAYMAN_SMOOTH_MOTION"))
	{
		a->smooth_motion_env_set = true;
		a->smooth_motion_env = std::string_view(smooth) != "0";
	}
	if(const char* glyphs = std::getenv("OPENRAYMAN_GLYPHS"))
		a->forced_glyph_device = game::parse_glyph_device(glyphs);
	a->vsync = vsync_mode(a->options.vsync);
	a->fps_limit = a->options.fps;
	a->loading_screens = a->options.loading_screens;

	// The gamepads already plugged in are opened as if they had just been added, so the first one
	// gets game pad 0 (which is the one the game's actions test).
	{
		int count = 0;
		if(SDL_JoystickID* ids = SDL_GetGamepads(&count))
		{
			for(int i = 0; i < count; i++)
				open_pad(*a, ids[i]);
			SDL_free(ids);
		}
	}

	// Game folder: --game <folder>, else the last one used, else ask.
	std::optional<fs::path> folder;
	std::optional<long> start_texture;
	const char* renderer_env = std::getenv("OPENRAYMAN_RENDERER");
	// --renderer beats OPENRAYMAN_RENDERER, which beats the Options choice (openrayman.cfg).
	std::string_view renderer = renderer_env ? renderer_env : a->options.renderer == 1 ? "vulkan" : "gl";
	bool explicit_level = false;
	bool no_splash = false;
	if(const char* splash_env = std::getenv("OPENRAYMAN_SPLASH"))
		if(std::string_view(splash_env) == "0")
			no_splash = true;
	std::optional<bool> lighting, edge_clamp, dev_tools;
	if(const char* dev = std::getenv("OPENRAYMAN_DEV_TOOLS"); dev && *dev)
		dev_tools = std::string_view(dev) != "0";
	std::optional<float> luminosity;
	for(int n = 1; n < argc; ++n)
		if(std::string_view(argv[n]) == "--renderer" && n + 1 == argc)
		{
			SDL_Log("--renderer requires gl or vulkan");
			return SDL_APP_FAILURE;
		}
		else if(std::string_view(argv[n]) == "--save" && n + 1 == argc)
		{
			SDL_Log("--save requires a slot number from 1 to 999");
			return SDL_APP_FAILURE;
		}
		else if(std::string_view(argv[n]) == "--no-splash")
			no_splash = true;
	for(int n = 1; n + 1 < argc; n++)
	{
		std::string arg = argv[n];
		if(arg == "--renderer")
			renderer = argv[n + 1];
		else if(arg == "--game")
			folder = fs::path(reinterpret_cast<const char8_t*>(argv[n + 1]));
		else if(arg == "--camera-log")
		{
			a->camera_log.open(fs::path(reinterpret_cast<const char8_t*>(argv[n + 1])));
			if(!a->camera_log)
				SDL_Log("Could not open camera log: %s", argv[n + 1]);
			else
				a->camera_log << "tick,player_x,player_y,player_z,camera_x,camera_y,camera_z,distance,speed\n";
		}
		else if(arg == "--vsync") // on (default: adaptive where offered), strict or off; F9 cycles
		{
			std::string mode = argv[n + 1];
			a->vsync = mode == "off" ? vsync_mode::off : mode == "strict" ? vsync_mode::strict : vsync_mode::on;
		}
		else if(arg == "--fps-limit") // frames per second, 0 for none
			a->fps_limit = std::max(0, int(std::strtol(argv[n + 1], nullptr, 10)));
		else if(arg == "--screenshot")
			a->screenshot = fs::path(reinterpret_cast<const char8_t*>(argv[n + 1]));
		else if(arg == "--antialiasing")
		{
			const std::string_view samples(argv[n + 1]);
			if(samples == "0" || samples == "2" || samples == "4" || samples == "8")
				a->options.antialiasing = samples.front() - '0';
		}
		else if(arg == "--texture")
		{
			start_texture = std::strtol(argv[n + 1], nullptr, 10);
			a->mode = app::view::textures;
		}
		else if(arg == "--level")
		{
			a->start_level = argv[n + 1];
			explicit_level = true;
		}
		else if(arg == "--actor-state") // <node>:<state>, as F4/F5 show them; may be repeated
		{
			char* end = nullptr;
			unsigned long node = std::strtoul(argv[n + 1], &end, 10);
			if(end && *end == ':')
				a->start_states.push_back({ node, std::strtoul(end + 1, nullptr, 10) });
		}
		else if(arg == "--behaviour") // <node>:<index>, as ortool brain numbers them; may be repeated
		{
			char* end = nullptr;
			unsigned long node = std::strtoul(argv[n + 1], &end, 10);
			if(end && *end == ':')
				a->start_behaviours.push_back({ node, std::strtoul(end + 1, nullptr, 10) });
		}
		else if(arg == "--keys") // name:from-to ticks, comma separated, as ortool input names keys
		{
			std::string list = argv[n + 1];
			for(std::size_t at = 0; at < list.size();)
			{
				std::size_t end = std::min(list.find(',', at), list.size());
				std::string item = list.substr(at, end - at);
				std::size_t colon = item.find(':'), dash = item.find('-');
				int k = 1;
				while(colon != std::string::npos && k < 256 && openrayman::key_name(std::uint16_t(k)) != item.substr(0, colon))
					k++;
				if(colon != std::string::npos && dash != std::string::npos && k < 256)
					a->held_keys.push_back({ std::uint8_t(k), std::strtol(item.c_str() + colon + 1, nullptr, 10), std::strtol(item.c_str() + dash + 1, nullptr, 10) });
				at = end + 1;
			}
		}
		else if(arg == "--loading-screens") // on (default) or off: the picture between two levels
			a->loading_screens = std::string_view(argv[n + 1]) != "off";
		else if(arg == "--collision") // on or off (default): what the level collides with; C in the viewer
			a->show_collision = std::string_view(argv[n + 1]) == "on";
		else if(arg == "--save")
		{
			// Any slot our menu can make (1..999, 353e5e5), not just the game's three.
			std::string_view slot = argv[n + 1];
			unsigned number = 0;
			const bool digits = !slot.empty() && slot.size() <= 3 &&
				std::all_of(slot.begin(), slot.end(), [](char c) { return c >= '0' && c <= '9'; });
			if(digits)
				for(char c : slot) number = number * 10 + unsigned(c - '0');
			if(number < 1 || number > 999)
			{
				SDL_Log("--save requires a slot number from 1 to 999");
				return SDL_APP_FAILURE;
			}
			a->save_slot = number;
		}
		else if(arg == "--start")
		{
			a->start_mode = argv[n + 1];
			a->intro_start = a->start_mode == "intro";
		}
		else if(arg == "--entry") // procedure 343's level/reason bytes for a diagnostic arrival
		{
			unsigned level = 0, reason = 0;
			if(std::sscanf(argv[n + 1], "%u,%u", &level, &reason) != 2 || level > 255 || reason > 255)
			{
				SDL_Log("--entry must be two bytes: level,reason");
				return SDL_APP_FAILURE;
			}
			a->carried_entry = {std::uint8_t(level), std::uint8_t(reason), 0, 0};
		}
		else if(arg == "--story-bits") // comma-separated story bits to set at load, e.g. 1095,1143
		{
			std::string_view list = argv[n + 1];
			for(std::size_t at = 0; at < list.size();)
			{
				std::size_t end = std::min(list.find(',', at), list.size());
				a->story_bits.push_back(std::atoi(std::string(list.substr(at, end - at)).c_str()));
				at = end + 1;
			}
		}
		else if(arg == "--time") // seconds into the actors' animations, for screenshots
			a->start_time = std::strtod(argv[n + 1], nullptr);
		else if(arg == "--trace") // a file: Rayman every tick in r2live's format (docs/TESTING.md)
			a->trace.open(argv[n + 1], a->trace_vars);
		else if(arg == "--trace-vars") // script variables for --trace, e.g. 21,27,35 (before --trace)
			a->trace_vars = argv[n + 1];
		else if(arg == "--place")
		{
			std::array<float, 4> p{};
			float at = 0;
			int read = std::sscanf(argv[n + 1], "%f,%f,%f,%f@%f", &p[0], &p[1], &p[2], &p[3], &at);
			if(read >= 4)
			{
				a->start_place = p;
				a->start_place_tick = read == 5 ? long(at * 60.0f + 0.5f) : 0;
			}
		}
		else if(arg == "--autosave")
		{
			std::string option = argv[n + 1];
			if(option != "on" && option != "off") { SDL_Log("--autosave expects on or off"); return SDL_APP_FAILURE; }
			a->autosave_option = option == "on"; // for the --save slot (default 1), stored once it's known
		}
		else if(arg == "--lighting") // on (default) or off: the game's lights and fog, or a plain light; L in the viewer
			lighting = std::string(argv[n + 1]) != "off";
		else if(arg == "--luminosity") // the game's luminosity setting (0.5 neutral); F6/F7 in the viewer
			luminosity = std::strtof(argv[n + 1], nullptr);
		else if(arg == "--edge-clamp") // on (default) or off, to compare texture edges; F2 in the viewer
			edge_clamp = std::string(argv[n + 1]) != "off";
		else if(arg == "--dev-tools") // on or off: the testing keys (app::dev_tools)
			dev_tools = std::string(argv[n + 1]) != "off";
		else if(arg == "--camera")
		{
			// x,y,z,yaw,pitch with angles in degrees, for reproducible screenshots.
			float v[5] = {};
			int parsed = 0;
			for(char* p = argv[n + 1]; parsed < 5 && *p; parsed++)
			{
				char* end = nullptr;
				v[parsed] = std::strtof(p, &end);
				if(end == p)
					break;
				p = *end == ',' ? end + 1 : end;
			}
			if(parsed == 5)
			{
				fly_camera camera;
				camera.position = glm::vec3(v[0], v[1], v[2]);
				camera.yaw = glm::radians(v[3]);
				camera.pitch = glm::radians(v[4]);
				a->start_camera = camera;
			}
		}
	}
	// --camera starts flying, which only the testing keys can leave.
	a->dev_tools = dev_tools.value_or(a->dev_tools || a->start_camera.has_value());
	// A plain start boots like the game: the main menu. --level (or a --save, which restores into
	// Learn_10 unless a level is given) picks a level directly.
	if(!explicit_level && !a->save_slot)
		a->start_level = "Menu";
	// Show the Ubi Soft splash only on a normal game start, not for targeted tests or viewer modes (#243).
	const char* splash_preview_env = std::getenv("OPENRAYMAN_SPLASH_PREVIEW");
	const bool splash_preview = splash_preview_env && std::string_view(splash_preview_env) != "0";
	a->show_splash = !no_splash
		&& !explicit_level
		&& !a->screenshot
		&& !a->start_time
		&& !a->save_slot
		&& !a->start_mode
		&& a->mode == app::view::level
		&& !a->start_camera
		&& a->start_states.empty()
		&& a->start_behaviours.empty()
		&& a->held_keys.empty()
		&& !a->start_place
		&& std::getenv("OPENRAYMAN_LOADING_PREVIEW") == nullptr
		&& !splash_preview;
	if(renderer != "gl" && renderer != "vulkan")
	{
		SDL_Log("Unknown renderer '%s' (choose gl or vulkan)", std::string(renderer).c_str());
		return SDL_APP_FAILURE;
	}

#if OPENRAYMAN_VULKAN
	if(renderer == "vulkan")
	{
		try
		{
			auto device = std::make_unique<vulkan_device>();
			device->open("OpenRayman", window_width, window_height, a->vsync);
			a->device = std::move(device);
			a->running_vulkan = true;
			prepare_2d(*a);
			const bool preview = std::getenv("OPENRAYMAN_LOADING_PREVIEW") != nullptr || splash_preview;
			if(explicit_level || a->save_slot || !preview)
				a->level = std::make_unique<level_renderer>(*a->device);
			else
				a->mode = app::view::textures;
		}
		catch(const std::exception& e)
		{
			SDL_Log("Vulkan setup failed; using OpenGL: %s", e.what());
			a->running_vulkan = false;
			a->release_renderer();
		}
	}
#else
	if(renderer == "vulkan")
		SDL_Log("Vulkan support was disabled at build time; using OpenGL.");
#endif
	try
	{
		if(!a->device)
			open_gl(*a, window_width, window_height);
		use_pointer_cursor();
		if(a->level)
		{
			if(lighting) a->level->set_lighting(*lighting);
			if(luminosity) a->level->set_luminosity(*luminosity);
			if(edge_clamp) a->level->set_edge_clamp(*edge_clamp);
		}
	}
	catch(const std::exception& e)
	{
		SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "OpenRayman", e.what(),
			a->device ? a->window() : nullptr);
		return SDL_APP_FAILURE;
	}

	a->options.vsync = int(a->vsync);
	a->options.fps = a->fps_limit;
	a->options.loading_screens = a->loading_screens;
	if(!apply_display(*a)) {
		SDL_Log("Saved display mode unavailable; using a window");
		a->options.fullscreen = 0; SDL_SetWindowFullscreen(a->window(), false);
	}
	a->device->set_vsync(a->vsync);
	a->device->set_scene_hdr(a->options.visual_improvements);
	a->device->set_hdr_output(a->options.hdr_output);
	a->device->set_hdr_colours(float(a->options.hdr_colours) / 10.0f);
	if(const char* log = std::getenv("OPENRAYMAN_PROFILE"))
	{
		a->profile_log.open(fs::path(reinterpret_cast<const char8_t*>(log)));
		if(!a->profile_log)
			SDL_Log("Could not open the profile log: %s", log);
		else
		{
			using game::profiler::zone;
			using game::profiler::counter;
			a->profile_log << "seconds,frames,vsync";
			for(std::size_t i = 0; i < std::size_t(zone::count); i++)
			{
				std::string z(game::profiler::name(zone(i)));
				a->profile_log << "," << z << " ms," << z << " worst ms";
			}
			for(std::size_t i = 0; i < std::size_t(counter::count); i++)
				a->profile_log << "," << game::profiler::name(counter(i)) << " per frame";
			a->profile_log << "\n";
			game::profiler::set_enabled(true);
		}
	}
	if(const char* frames = std::getenv("OPENRAYMAN_BENCHMARK_FRAMES"))
		a->benchmark_frames = std::clamp(std::atoi(frames), 1, 100000);
	if(!folder)
		folder = load_saved_folder();

	app& state = *a;
	*appstate = a.release();
	const auto load_start_view = [&]() {
		if(!folder || !open_game(state, *folder))
		{
			if(state.screenshot)
				return false;
			pick_folder(state);
		}
		if(start_texture)
			step_texture(state, *start_texture);
		return true;
	};
#if OPENRAYMAN_VULKAN
	try
	{
		if(!load_start_view()) return SDL_APP_FAILURE;
	}
	catch(const render_device_error& error)
	{
		try
		{
			restore_gl_display(state, error);
			if(!load_start_view()) return SDL_APP_FAILURE;
		}
		catch(const std::exception& fallback_error)
		{
			SDL_Log("OpenGL fallback failed: %s", fallback_error.what());
			return SDL_APP_FAILURE;
		}
	}
#else
	if(!load_start_view()) return SDL_APP_FAILURE;
#endif
	update_title(state);
	return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppEvent(void* appstate, SDL_Event* event)
#if OPENRAYMAN_VULKAN
try
#endif
{
	app& a = *static_cast<app*>(appstate);
	if(event->type == SDL_EVENT_MOUSE_MOTION && event->motion.which != SDL_TOUCH_MOUSEID)
		a.cursor.moved(SDL_GetTicks(), event->motion.xrel, event->motion.yrel);
	else if((event->type == SDL_EVENT_MOUSE_BUTTON_DOWN && event->button.which != SDL_TOUCH_MOUSEID) || event->type == SDL_EVENT_MOUSE_WHEEL ||
		event->type == SDL_EVENT_WINDOW_FOCUS_GAINED)
		a.cursor.used(SDL_GetTicks());
	if(a.splash.active())
	{
		switch(event->type)
		{
			case SDL_EVENT_QUIT:
				return SDL_APP_SUCCESS;
			case SDL_EVENT_WINDOW_FOCUS_LOST:
				stop_looking(a);
				stop_rumble(a);
				break;
			case SDL_EVENT_GAMEPAD_ADDED:
				open_pad(a, event->gdevice.which);
				break;
			case SDL_EVENT_GAMEPAD_REMOVED:
				close_pad(a, event->gdevice.which);
				if(a.pads.empty()) a.active_device = game::glyph_device::keyboard;
				break;
			case SDL_EVENT_KEY_DOWN:
				if(!event->key.repeat)
				{
					a.active_device = game::glyph_device::keyboard;
					a.splash.skip();
				}
				break;
			case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
				for(const app::pad_slot& p : a.pads)
					if(p.id == event->gbutton.which)
						a.active_device = pad_glyph_family(p.handle);
				a.splash.skip();
				break;
			case SDL_EVENT_MOUSE_BUTTON_DOWN:
			case SDL_EVENT_FINGER_DOWN:
				a.splash.skip();
				break;
			default:
				break;
		}
		return SDL_APP_CONTINUE;
	}
	switch(event->type)
	{
		case SDL_EVENT_QUIT:
			return SDL_APP_SUCCESS;

		case SDL_EVENT_WINDOW_FOCUS_LOST:
			stop_looking(a);
			stop_rumble(a);
			a.menu_finger.reset();
			a.cutscene_skip.reset();
			if(a.input)
				a.input->release_all();
			break;

		case SDL_EVENT_GAMEPAD_ADDED:
			open_pad(a, event->gdevice.which);
			break;

		case SDL_EVENT_GAMEPAD_REMOVED:
			close_pad(a, event->gdevice.which);
			if(a.pads.empty()) a.active_device = game::glyph_device::keyboard;
			break;

		case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
			a.name_editor.prefer_grid(true);
			for(const app::pad_slot& p : a.pads)
				if(p.id == event->gbutton.which)
					a.active_device = pad_glyph_family(p.handle);
			[[fallthrough]];
		case SDL_EVENT_GAMEPAD_BUTTON_UP:
		case SDL_EVENT_GAMEPAD_AXIS_MOTION:
			if(event->type == SDL_EVENT_GAMEPAD_AXIS_MOTION && std::abs(int(event->gaxis.value)) > pad_map::dead_zone)
				for(const app::pad_slot& p : a.pads)
					if(p.id == event->gaxis.which)
						a.active_device = pad_glyph_family(p.handle);
			// Only while playing, like the keyboard (feed_pad checks).
			for(const app::pad_slot& p : a.pads)
				if(p.id == (event->type == SDL_EVENT_GAMEPAD_AXIS_MOTION ? event->gaxis.which : event->gbutton.which))
					feed_pad(a, p);
			break;

		case SDL_EVENT_TEXT_INPUT:
			if(a.name_input_active && editing_save_name(a))
				a.name_editor.type(event->text.text);
			break;

		case SDL_EVENT_KEY_UP:
			if(event->key.key == SDLK_AC_BACK && a.playing && a.input) { a.input->set_key(1,false); return SDL_APP_CONTINUE; }
			if(a.input && a.playing)
				if(std::uint8_t key = game_key(event->key.scancode))
					a.input->set_key(key, false);
			break;

		case SDL_EVENT_KEY_DOWN:
			if(!event->key.repeat)
			{
				a.name_editor.prefer_grid(false);
				a.active_device = game::glyph_device::keyboard;
			}
			if(event->key.scancode == SDL_SCANCODE_PAUSE && !event->key.repeat && !cutscene_skip_blocked(a) && a.cutscene_skip.available(*a.vm))
			{
				a.cutscene_skip.press(SDL_GetTicks());
				return SDL_APP_CONTINUE;
			}
			if(event->key.key == SDLK_AC_BACK && a.playing && a.input) { a.input->set_key(1,true); return SDL_APP_CONTINUE; }
			if(editing_save_name(a)) {
				if(event->key.key == SDLK_SPACE) return SDL_APP_CONTINUE;
				if(event->key.key == SDLK_BACKSPACE) {
					a.name_editor.erase();
					return SDL_APP_CONTINUE;
				}
			}
			if(event->key.key == SDLK_F8 && !event->key.repeat)
			{
				a.show_profile = !a.show_profile;
				game::profiler::set_enabled(a.show_profile || a.profile_log.is_open());
				if(a.show_profile)
					update_profile_texture(a, { "profiling..." });
				return SDL_APP_CONTINUE;
			}
			if(event->key.key == SDLK_F10 && !event->key.repeat && (a.dev_tools || a.mode == app::view::level))
			{
				toggle_recording(a, a.dev_tools && (event->key.mod & SDL_KMOD_SHIFT) != 0);
				return SDL_APP_CONTINUE;
			}
			if(event->key.key == SDLK_F9 && !event->key.repeat)
			{
				a.vsync = a.vsync == vsync_mode::on ? vsync_mode::strict : a.vsync == vsync_mode::strict ? vsync_mode::off : vsync_mode::on;
				a.options.vsync = int(a.vsync);
				if(!game::write_options(game::save_root(), a.options)) SDL_Log("Could not save engine settings");
				a.device->set_vsync(a.vsync);
				return SDL_APP_CONTINUE;
			}
			if(a.dev_tools && a.mode == app::view::level && event->key.key == SDLK_TAB && !event->key.repeat)
			{
				stop_looking(a);
				a.playing = !a.playing && a.input;
				a.camera_snapshot.reset();
				if(!a.playing) update_name_text_input(a, false);
				if(a.input)
					a.input->release_all();
				a.actor_note = a.playing ? "playing: keys go to the game, Tab to fly" : "flying";
				SDL_Log("%s", a.playing ? "Playing: the keyboard goes to the game (Tab to fly the camera)" : "Flying the camera");
				update_title(a);
				return SDL_APP_CONTINUE;
			}
			if(a.mode == app::view::level && a.playing && a.input)
			{
				// Everything but Tab goes to the game.
				if(std::uint8_t key = game_key(event->key.scancode))
					a.input->set_key(key, true);
				return SDL_APP_CONTINUE;
			}
			if(!a.dev_tools && event->key.key != SDLK_ESCAPE && event->key.key != SDLK_O && event->key.key != SDLK_F11)
				break;
			if(a.mode == app::view::level)
			{
				switch(event->key.key)
				{
					case SDLK_PAGEDOWN: step_level(a, 1); return SDL_APP_CONTINUE;
					case SDLK_PAGEUP: step_level(a, -1); return SDL_APP_CONTINUE;
					case SDLK_HOME: step_level(a, -static_cast<long>(a.level_index)); return SDL_APP_CONTINUE;
					case SDLK_R: load_level(a, a.level_index); return SDL_APP_CONTINUE; // back to the start position
					case SDLK_F2:
						// Debug: compare texture edges with and without clamping.
						if(a.level)
						{
							a.level->set_edge_clamp(!a.level->edge_clamp());
							SDL_Log("Texture edge clamp %s", a.level->edge_clamp() ? "on" : "off");
						}
						return SDL_APP_CONTINUE;
					case SDLK_L:
						if(a.level)
						{
							a.level->set_lighting(!a.level->lighting());
							SDL_Log("Game lighting %s", a.level->lighting() ? "on" : "off");
						}
						return SDL_APP_CONTINUE;
					case SDLK_F6:
					case SDLK_F7:
						if(a.level)
						{
							float step = event->key.key == SDLK_F7 ? 0.05f : -0.05f;
							a.level->set_luminosity(std::clamp(a.level->luminosity() + step, 0.0f, 2.0f));
							a.actor_note = std::format("luminosity {:.2f}", a.level->luminosity());
							SDL_Log("Luminosity %.2f", a.level->luminosity());
							update_title(a);
						}
						return SDL_APP_CONTINUE;
					case SDLK_F4:
					case SDLK_F5:
						step_actor_state(a, event->key.key == SDLK_F5 ? 1 : -1, (event->key.mod & SDL_KMOD_SHIFT) != 0);
						return SDL_APP_CONTINUE;
					case SDLK_B:
						// Ours, a test aid (user, 2026-11-25): put Rayman where the fly camera is, as the
						// scripts' own teleport does (procedure 200); Tab then plays from there.
						if(a.vm && a.live && a.vm->main_actor())
						{
							const openrayman::vec3 where{ a.camera.position.x, a.camera.position.y, a.camera.position.z };
							openrayman::game::teleport_actor(*a.vm, a.vm->main_actor(), where);
							if(auto placed = openrayman::game::global_placement(*a.live, a.vm->main_actor()))
							{
								for(int axis = 0; axis < 3; axis++)
									placed->m[axis][3] = where[axis];
								openrayman::game::set_global_placement(*a.live, a.vm->main_actor(), *placed);
								snap_actor_snapshot(a, a.vm->main_actor());
							}
							a.actor_note = std::format("Rayman moved to {:.1f}, {:.1f}, {:.1f}", where[0], where[1], where[2]);
							SDL_Log("%s", a.actor_note.c_str());
							update_title(a);
						}
						return SDL_APP_CONTINUE;
					case SDLK_C:
						a.show_collision = !a.show_collision;
						if(a.level)
							a.level->set_show_collision(a.show_collision);
						SDL_Log("Collision %s", a.show_collision ? "shown" : "hidden");
						return SDL_APP_CONTINUE;
					case SDLK_G:
						a.scripts = !a.scripts;
						a.actor_note = a.scripts ? "scripts on" : "scripts off";
						SDL_Log("Scripts %s", a.scripts ? "on" : "off");
						update_title(a);
						return SDL_APP_CONTINUE;
					case SDLK_F3:
						a.animating = !a.animating;
						SDL_Log("Animations %s at %.2f s", a.animating ? "playing" : "paused", a.animation_time);
						return SDL_APP_CONTINUE;
					case SDLK_P:
					{
						// Copy where we are, as --camera arguments, for bug reports and screenshots, and
						// save the next drawn frame as a picture in screenshots/ beside the program; the
						// clipboard gets both lines (the place, then the picture's path).
						if(!a.game || a.level_index >= a.game->game_dsb().levels.size())
							return SDL_APP_CONTINUE; // no game folder opened yet: no level to name
						const fly_camera& c = a.camera;
						std::string where = std::format("--level {} --camera {:.1f},{:.1f},{:.1f},{:.1f},{:.1f}", a.game->game_dsb().levels[a.level_index],
							c.position.x, c.position.y, c.position.z, glm::degrees(c.yaw), glm::degrees(c.pitch));
						const auto now = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
						const fs::path folder = output_folder() / "screenshots";
						std::error_code error;
						fs::create_directories(folder, error);
						std::string text = where;
						if(!error)
						{
							a.snapshot = folder / std::format("{}_{:%Y%m%d_%H%M%S}.bmp", a.game->game_dsb().levels[a.level_index], now);
							text += "\n" + a.snapshot->string();
						}
						SDL_SetClipboardText(text.c_str());
						// Also kept in screenshots/captures.txt, for machines where the clipboard is out
						// of reach (a handheld or Steam's gaming mode): one line each, newest last.
						if(!error)
						{
							std::ofstream list(folder / "captures.txt", std::ios::app);
							list << std::format("{:%Y-%m-%d %H:%M:%S}  {}", now, where);
							if(a.snapshot)
								list << "  " << a.snapshot->filename().string();
							list << "\n";
						}
						SDL_Log("Camera: %s (copied to the clipboard and screenshots/captures.txt)", text.c_str());
						return SDL_APP_CONTINUE;
					}
				}
			}
			switch(event->key.key)
			{
				case SDLK_ESCAPE: return SDL_APP_SUCCESS;
				case SDLK_T:
					if(a.level)
					{
						a.mode = a.mode == app::view::level ? app::view::textures : app::view::level;
						update_title(a);
					}
					break;
				case SDLK_RIGHT: step_texture(a, 1); break;
				case SDLK_LEFT: step_texture(a, -1); break;
				case SDLK_PAGEDOWN: case SDLK_DOWN: step_texture(a, 25); break;
				case SDLK_PAGEUP: case SDLK_UP: step_texture(a, -25); break;
				case SDLK_HOME: show_texture(a, 0); break;
				case SDLK_END: if(!a.textures.empty()) show_texture(a, a.textures.size() - 1); break;
				case SDLK_M: step_music(a, 1); break;
				case SDLK_N: step_music(a, -1); break;
				case SDLK_SPACE: if(a.mode == app::view::textures && a.music && a.music_index) { a.music->set_paused(!a.music->paused()); update_title(a); } break;
				case SDLK_O: pick_folder(a); break;
				case SDLK_F11:
					SDL_SetWindowFullscreen(a.window(), !(SDL_GetWindowFlags(a.window()) & SDL_WINDOW_FULLSCREEN));
					break;
			}
			break;

		case SDL_EVENT_MOUSE_BUTTON_DOWN:
		case SDL_EVENT_MOUSE_BUTTON_UP:
			if(menu_open(a)) {
				stop_looking(a);
				if(event->type == SDL_EVENT_MOUSE_BUTTON_DOWN && event->button.which != SDL_TOUCH_MOUSEID) {
					if(event->button.button == SDL_BUTTON_RIGHT && a.input) a.input->pulse_key(1);
					else if(event->button.button == SDL_BUTTON_LEFT) point_menu(a,event->button.x,event->button.y,true);
				}
				break;
			}
			if(a.dev_tools && a.mode == app::view::level && event->button.button == SDL_BUTTON_RIGHT)
			{
				a.looking = event->type == SDL_EVENT_MOUSE_BUTTON_DOWN;
				SDL_SetWindowRelativeMouseMode(a.window(), a.looking);
			}
			break;

		case SDL_EVENT_MOUSE_MOTION:
			if(menu_open(a)) {
				if(event->motion.which != SDL_TOUCH_MOUSEID) point_menu(a,event->motion.x,event->motion.y,false);
				break;
			}
			if(a.mode == app::view::level && a.looking)
				a.camera.look(event->motion.xrel, event->motion.yrel);
			break;

		case SDL_EVENT_MOUSE_WHEEL:
			if(menu_open(a)) {
				float y = event->wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -event->wheel.y : event->wheel.y;
				for(int i=0;i<std::min(10,int(std::ceil(std::abs(y))));++i) a.input->pulse_key(y>0 ? 0xC8 : 0xD0);
				break;
			}
			if(a.mode == app::view::level)
				a.speed = std::clamp(a.speed * (event->wheel.y > 0 ? 1.25f : 0.8f), 1.0f, 200.0f);
			else
				step_texture(a, event->wheel.y > 0 ? -1 : 1);
			break;

		case SDL_EVENT_FINGER_DOWN:
			if(menu_open(a) && !a.menu_finger) {
				a.menu_finger = event->tfinger.fingerID; a.finger_x = event->tfinger.x; a.finger_y = event->tfinger.y; a.finger_moved = false;
			}
			break;
		case SDL_EVENT_FINGER_MOTION:
			if(a.menu_finger == event->tfinger.fingerID) {
				int w=0,h=0; SDL_GetWindowSize(a.window(),&w,&h);
				if(std::hypot((event->tfinger.x-a.finger_x)*w,(event->tfinger.y-a.finger_y)*h)>12) a.finger_moved = true;
			}
			break;
		case SDL_EVENT_FINGER_CANCELED:
			if(a.menu_finger == event->tfinger.fingerID) a.menu_finger.reset();
			break;
		case SDL_EVENT_FINGER_UP:
			if(menu_open(a)) {
				if(a.menu_finger == event->tfinger.fingerID && !a.finger_moved) {
					int w=0,h=0; SDL_GetWindowSize(a.window(),&w,&h);
					point_menu(a,event->tfinger.x*w,event->tfinger.y*h,true);
				}
				a.menu_finger.reset(); break;
			}
			// Touch in the texture browser: right half for next, left half for previous texture.
			if(a.mode == app::view::textures)
				step_texture(a, event->tfinger.x > 0.5f ? 1 : -1);
			break;
	}
	return SDL_APP_CONTINUE;
}
#if OPENRAYMAN_VULKAN
catch(const render_device_error& error)
{
	return recover_renderer(appstate, error);
}
#endif

SDL_AppResult SDL_AppIterate(void* appstate)
#if OPENRAYMAN_VULKAN
try
#endif
{
	app& a = *static_cast<app*>(appstate);
	hang_watch::beats.fetch_add(1);
	hang_watch::tick.store(a.tick);
	if(!a.dev_tools && a.recording.active() && SDL_GetTicks() - a.recording.started > app::debug_recording::player_limit)
		toggle_recording(a, false); // forgotten: stop before it fills the disk
	hang_watch::recording.store(a.recording.active());

	// The splash and the black fade between levels count as loading screens too.
	const bool loading = a.loading_at != app::loading_phase::none || a.level_fade.active() || a.splash.active();
	const bool show_cursor = a.cursor.visible(SDL_GetTicks(), (SDL_GetWindowFlags(a.window()) & SDL_WINDOW_INPUT_FOCUS) != 0, menu_open(a), loading);
	if(show_cursor != SDL_CursorVisible()) show_cursor ? SDL_ShowCursor() : SDL_HideCursor();
	else if(!show_cursor && a.cursor.hide_again(SDL_GetTicks())) SDL_SetCursor(nullptr); // redraws it as it should be: hidden

	std::optional<fs::path> picked;
	{
		std::lock_guard lock(a.picker->mutex);
		picked.swap(a.picker->folder);
	}
	if(picked)
		open_game(a, *picked);

	// Frame times in nanoseconds: at 280 fps a frame is 3.6 ms, which whole milliseconds would
	// round to 3 or 4 and make the camera and animations step unevenly.
	const Uint64 now_ns = SDL_GetTicksNS();
	if(a.frame_started_ns)
		game::profiler::add(game::profiler::zone::frame, std::chrono::nanoseconds(now_ns - a.frame_started_ns));
	a.frame_started_ns = now_ns;
	game::profiler::end_frame();
	take_profile(a);
	Uint64 now = now_ns / 1000000;
	float dt = a.last_frame ? std::min(float(now_ns - a.last_frame) / 1e9f, 0.1f) : 0.0f;
	// OPENRAYMAN_FRAMES=1 logs the average frame time every two seconds (performance checks).
	static const bool log_frames = std::getenv("OPENRAYMAN_FRAMES") != nullptr;
	static Uint64 frames_since = now;
	static int frames = 0;
	if(log_frames && ++frames && now - frames_since >= 2000)
	{
		SDL_Log("frames: %.1f ms average, %.1f fps", double(now - frames_since) / frames, frames * 1000.0 / double(now - frames_since));
		frames_since = now;
		frames = 0;
	}
	a.last_frame = now_ns;
	if(a.mode == app::view::level)
	{
		// WASD to move, Space/E up, Ctrl/Q down, Shift for faster.
		const bool* keys = SDL_GetKeyboardState(nullptr);
		if(a.playing || !a.dev_tools)
		{
			static const bool none[SDL_SCANCODE_COUNT] = {};
			keys = none;
		}
		float forward = float(keys[SDL_SCANCODE_W]) - float(keys[SDL_SCANCODE_S]);
		float right = float(keys[SDL_SCANCODE_D]) - float(keys[SDL_SCANCODE_A]);
		float up = float(keys[SDL_SCANCODE_SPACE] || keys[SDL_SCANCODE_E]) - float(keys[SDL_SCANCODE_LCTRL] || keys[SDL_SCANCODE_Q]);
		float step = a.speed * dt * (keys[SDL_SCANCODE_LSHIFT] ? 4.0f : 1.0f);
		a.camera.move(forward * step, right * step, up * step);

		// The loading screen's clock (a level change starts it below, once the scripts asked).
		if(a.loading_at != app::loading_phase::none)
		{
			a.loading_time += dt;
			const float length = a.loading_at == app::loading_phase::hold ? loading_hold
				: a.loading_at == app::loading_phase::out ? loading_fade_out : loading_fade;
			if(a.loading_time >= length)
			{
				a.loading_time = 0;
				// The picture fades out quickly (0.2 s): the old 0.25 s fade felt slow, none at all
				// too abrupt (user, 2026-11-23 and 2026-11-24).
				constexpr bool loading_fades_out = true;
				a.loading_at = a.loading_at == app::loading_phase::in ? app::loading_phase::hold
					: a.loading_at == app::loading_phase::hold && loading_fades_out ? app::loading_phase::out : app::loading_phase::none;
			}
		}
		if(a.level_fade.active())
			a.level_fade.advance(dt);
		if(a.splash.active())
			a.splash.advance(dt);
		// While the picture fades in the old level stands still, and the new one waits under it
		// until it fades out (the portal pull is settled before its first frame, load_level), so
		// what starts on arrival, such as the save Lum's 4.5 s, starts when it can be seen
		// (user, 2026-11-16).
		// Holding F12 fast-forwards the whole game 8x (scripts, animations, cutscenes): a testing aid
		// for scenes that have to be replayed often (user, 2026-11-20).
		a.fast_forward = a.dev_tools && SDL_GetKeyboardState(nullptr)[SDL_SCANCODE_F12] && !menu_open(a) ? 8 : 1;
		if(a.vm)
		{
			// Holding Enter or the pad's Y skips (few keyboards still have Pause; user 2026-11-24/25;
			// Y rather than A, which turns a dialogue's page, user 2026-11-25). Enter still reaches
			// the game, so a tap does what it always did: the Jail_10 intro's own skip, a dialog's
			// next page.
			const bool* keys_down = SDL_GetKeyboardState(nullptr);
			bool held = keys_down[SDL_SCANCODE_RETURN] || keys_down[SDL_SCANCODE_KP_ENTER];
			for(const auto& p : a.pads)
				held = held || (p.handle && SDL_GetGamepadButton(p.handle, SDL_GAMEPAD_BUTTON_NORTH));
			const bool can_skip = !cutscene_skip_blocked(a) && a.cutscene_skip.available(*a.vm);
			a.cutscene_skip.hold(held && can_skip, SDL_GetTicks());
			a.cutscene_skip.update(*a.vm, cutscene_skip_blocked(a));
		}
		// The music learns when a skip starts and ends (sound_player::end_skip).
		const auto follow_skip_music = [&a] {
			if(!a.sounds || a.cutscene_skip.running() == a.music_skipping) return;
			a.music_skipping = a.cutscene_skip.running();
			if(a.music_skipping)
			{
				a.sounds->begin_skip();
				a.skip_started_tick = a.tick; a.skip_started_ms = SDL_GetTicks();
			}
			else
			{
				// The music played on in real time while the skip ran minutes of scripts: move it on
				// by the difference, so a scene's music ends with the scene as in the game (user,
				// 2026-11-25: the Jail_20 cell scene's music kept playing after a skip).
				const double skipped = double(a.tick - a.skip_started_tick) / 60.0 - double(SDL_GetTicks() - a.skip_started_ms) / 1000.0;
				if(skipped > 0) a.sounds->advance_music(skipped);
				a.sounds->end_skip();
			}
		};
		follow_skip_music();
		// Out here, not with the scripts: they may be standing still when a skip is stopped.
		if(!a.cutscene_skip.running())
			a.skip_fade.lighten(float(dt), a.loading_at != app::loading_phase::none || a.level_fade.active() || (a.vm && !a.vm->level_request.empty()));
		if(!rumble_ready(a)) stop_rumble(a);
		if(a.animating && !a.screenshot && (a.loading_at == app::loading_phase::none || a.loading_at == app::loading_phase::out) && !a.level_fade.scripts_paused() && !a.splash.active())
		{
			game::profiler::scope timed(game::profiler::zone::scripts);
			if(a.cutscene_skip.running() && a.skip_fade.darken(float(dt)))
			{
				// The scene plays on while the screen fades to black (and its sound with it, below).
				run_scripts(a, dt * a.fast_forward); // a running skip moves animation_time per tick itself
			}
			else if(a.cutscene_skip.running())
			{
				if(a.sounds) a.sounds->set_master_gain(0);
				if(a.music) a.music->set_gain(0);
				a.sound_gain = 0;
				run_scripts(a, game::cutscene_skip::ticks_per_batch / 60.0);
				if(a.scripts && a.cutscene_skip.running() && a.vm->level_request.empty() && !a.vm->quit_requested)
					return SDL_APP_CONTINUE;
				a.cutscene_skip.reset();
				snapshot_tick_placements(a, true);
				follow_skip_music();
				// Into a new level the black stays until its loading picture has come in.
				a.skip_fade.finish(a.vm && !a.vm->level_request.empty());
			}
			else
			{
				if(a.skip_fade.at == game::skip_fade::phase::black && a.loading_at != app::loading_phase::none && a.loading_at != app::loading_phase::in) a.skip_fade = {};
				a.animation_time += dt * a.fast_forward;
				run_scripts(a, dt * a.fast_forward);
			}
		}
		if(a.vm && a.vm->quit_requested) return SDL_APP_SUCCESS;
		// The scripts just asked for another level: fade its loading picture in first; the level
		// changes when the picture covers the screen.
		// Not when the menu loads a saved game: it skips the picture and uses a short black fade
		// (0.2 s out, 0.3 s in; card #239), as does any other level change without a loading picture.
		const bool loading_a_save = a.saves && a.saves->loaded;
		if(a.loading_at == app::loading_phase::none && !a.level_fade.active() && a.vm && !a.vm->level_request.empty() && !a.screenshot)
		{
			if(a.loading_screens && !loading_a_save)
			{
				a.loading_picture = loading_picture_for(a, std::string(openrayman::game::plain_level_name(a.vm->level_request)));
				SDL_Log("Loading screen for %s: %s", a.vm->level_request.c_str(), a.loading_picture.empty() ? "none" : a.loading_picture.c_str());
				if(!a.loading_picture.empty())
				{
					a.loading_at = app::loading_phase::in;
					a.loading_time = 0;
				}
			}
			if(a.loading_at == app::loading_phase::none)
			{
				const bool black = a.skip_fade.at == game::skip_fade::phase::black;
				a.level_fade.begin(black);
				if(black) a.skip_fade = {};
			}
		}
		if(!rumble_ready(a)) stop_rumble(a);
		if(a.level_fade.ready_to_load())
		{
			change_requested_level(a);
			a.level_fade.finish_load();
			// Don't let the synchronous load time eat the start of the 0.3 s fade-in.
			a.last_frame = SDL_GetTicksNS();
		}
		else if(a.loading_at != app::loading_phase::in && !a.level_fade.active())
			change_requested_level(a);
		// The sound follows the picture or black fade: the old level fades to silence as it comes in,
		// stays quiet under it, and the new level fades in with it going out (user, 2026-11-16, #239).
		if(a.sounds)
		{
			float gain = 1;
			if(a.loading_at == app::loading_phase::in) gain = 1 - std::min(1.0f, a.loading_time / loading_fade);
			else if(a.loading_at == app::loading_phase::hold) gain = 0;
			else if(a.loading_at == app::loading_phase::out) gain = std::min(1.0f, a.loading_time / loading_fade_out);
			if(a.level_fade.active()) gain = std::min(gain, a.level_fade.audio_gain());
			gain = std::min(gain, 1 - a.skip_fade.darkness());
			if(a.splash.active()) gain = 0;
			if(gain != a.sound_gain)
			{
				a.sounds->set_master_gain(gain);
				a.sound_gain = gain;
			}
			// Under the picture the sound stands still too, not just silent: the new level's music
			// and sounds start where the level does, as the picture fades out, instead of having
			// played on unheard for the hold (the intro lost its first seconds; user, 2026-11-18).
			const bool hold = a.loading_at == app::loading_phase::hold || a.splash.active();
			if(hold != a.sound_held)
			{
				a.sounds->set_paused(hold);
				a.sound_held = hold;
			}
		}
		if(!picture_held(a))
		{
			game::profiler::scope timed(game::profiler::zone::posing);
			update_actors(a);
		}
	}

	// Keep the music clock in the title ticking.
	if(a.music_index && now - a.last_title_update > 500)
	{
		a.last_title_update = now;
		update_title(a);
	}

	// A cutscene's stand-in waits for the camera's cut (stand_in_hold_tick): the last picture stays.
	if(picture_held(a) && !a.screenshot)
	{
		SDL_Delay(1);
		return SDL_APP_CONTINUE;
	}
	if(!draw(a))
	{
		SDL_Delay(16);
		return SDL_APP_CONTINUE;
	}
	// The frame-rate cap: wait out the rest of this frame's share. Falling more than a frame
	// behind starts the count again rather than hurrying to catch up.
	if(a.fps_limit > 0 && !a.screenshot)
	{
		const Uint64 period = 1000000000ull / Uint64(a.fps_limit), after = SDL_GetTicksNS();
		a.next_frame_ns = a.next_frame_ns && after < a.next_frame_ns + period ? a.next_frame_ns + period : after;
		if(after < a.next_frame_ns)
		{
			game::profiler::scope timed(game::profiler::zone::limiter);
			SDL_DelayPrecise(a.next_frame_ns - after);
		}
	}
	return a.screenshot && --a.benchmark_frames <= 0 ? SDL_APP_SUCCESS : SDL_APP_CONTINUE;
}
#if OPENRAYMAN_VULKAN
catch(const render_device_error& error)
{
	return recover_renderer(appstate, error);
}
#endif

void SDL_AppQuit(void* appstate, SDL_AppResult)
{
	hang_watch::finish();
	std::unique_ptr<app> a(static_cast<app*>(appstate));
	if(!a)
		return;
	if(a->recording.active())
		toggle_recording(*a, false);
	close_pads(*a);
	a->music.reset();
}
