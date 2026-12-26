#pragma once

#include <openrayman/actor.h>
#include <openrayman/level_header.h>
#include <openrayman/light.h>
#include <openrayman/game/camera.h>
#include <openrayman/game/generated.h>
#include <openrayman/game/live_memory.h>
#include <openrayman/game/mechanics.h>
#include <openrayman/game/particles.h>
#include <openrayman/game/screen_text.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace openrayman::game
{
	// What kind of value a node leaves behind, as the exe tags them (see docs/formats/scripts.md).
	namespace value_type
	{
		constexpr std::uint32_t integer = 0x06;
		constexpr std::uint32_t real = 0x08;
		constexpr std::uint32_t text = 0x09;
		constexpr std::uint32_t waypoint = 0x0A;
		constexpr std::uint32_t actor = 0x0B;         // an actor ("perso") address
		constexpr std::uint32_t buffer = 0x0C;        // an address inside a variable buffer
		constexpr std::uint32_t nothing = 0x14;       // statements; the first byte carries flags
		constexpr std::uint32_t vector = 0x15;
		constexpr std::uint32_t state = 0x18;
		constexpr std::uint32_t input = 0x19;
		constexpr std::uint32_t mask = 0x1A;
		constexpr std::uint32_t super_object = 0x1E;
		constexpr std::uint32_t family = 0x20;
		constexpr std::uint32_t behaviour = 0x22;
		constexpr std::uint32_t id = 0x24;
		constexpr std::uint32_t model = 0x28;
	}

	// The result of evaluating a node: up to three words, and their type.
	struct value
	{
		std::array<std::uint32_t, 3> words{};
		std::uint32_t type = value_type::nothing;

		static value integer(std::int32_t v) { return { { std::uint32_t(v), 0, 0 }, value_type::integer }; }
		static value real(float v);
		static value vector(float x, float y, float z);
		static value of(std::uint32_t type, std::uint32_t word) { return { { word, 0, 0 }, type }; }

		bool is_real() const { return type == value_type::real; }
		float as_float() const;   // integers convert
		std::int32_t as_int() const; // floats truncate, like the exe's float-to-int helper
		float component(int i) const;
		std::uint32_t word() const { return words[0]; }
	};

	// Flags a statement leaves in the first byte of its value, read by the statement loop.
	namespace flow
	{
		constexpr std::uint8_t stop = 0x01;     // stop the scripts for this frame (a meta-action holds on)
		constexpr std::uint8_t wait = 0x02;     // leave the block; the schedule resumes here
		constexpr std::uint8_t done = 0x04;     // a meta-action finished
		constexpr std::uint8_t restart = 0x08;  // the behaviour changed: run the new one's rules
		constexpr std::uint8_t end = 0x10;      // the script reached its end
		constexpr std::uint8_t no_signal = 0x20;
	}

	class interpreter;

	// What a condition, function or procedure handler gets: the interpreter, the super object of the
	// actor whose script runs, and the node after its own (its arguments start there).
	struct call
	{
		interpreter& vm;
		std::uint32_t self; // super object
		std::uint32_t args;
		std::uint32_t index; // which entry of its table, for handlers shared by several entries
	};

	// Handlers return the node after their arguments.
	using condition_handler = std::function<std::uint32_t(call&, bool& result)>;
	using function_handler = std::function<std::uint32_t(call&, value& result)>;
	using procedure_handler = std::function<std::uint32_t(call&)>;
	// Meta-actions start once (reading their arguments into the 0x60 bytes of scratch memory at
	// `scratch`), then are checked every frame until done. The check returns flow flags: 0 when
	// finished, flow::wait to hold the schedule here.
	struct meta_handler
	{
		std::function<std::uint32_t(call&, std::uint32_t scratch)> start;
		std::function<std::uint8_t(interpreter&, std::uint32_t self, std::uint32_t scratch)> check;
	};

	// Runs the actors' scripts the way Rayman2.exe does: a tree-walking interpreter over the script
	// nodes in live memory, the behaviour runner (reflex, then rules and schedule), macros and
	// meta-actions that span several frames. Addresses in the comments are the exe's.
	class interpreter
	{
	public:
		// `main_actor` is the super object of Rayman (the game's main character).
		interpreter(live_memory& memory, std::uint32_t main_actor);

		// One frame of an actor's brain (0x4120D0): its reflex first, then, unless the reflex took
		// over, its normal behaviour.
		void think(std::uint32_t super_object);
		// Host-owned menu: true suspends this actor's reflex and normal scripts for this tick.
		std::function<bool(std::uint32_t)> before_think;
		// A host-owned modal can suspend the reflex while its normal script consumes an answer.
		std::function<bool(std::uint32_t)> skip_reflex;
		// Per-level gameplay fixes (gameplay_fixes.h): called after brain_runs() passes and right
		// before the actor's normal behaviour runs, so a fix can issue a normal behaviour change.
		std::function<void(std::uint32_t)> on_think;
		// Ours: called when a script moved Rayman to another entrance of the running level
		// (enter_same_level), while that script is still running.
		std::function<void()> on_same_level_entrance;
		// Also for those: called after an actor's animation has moved on in step(). Actors whose brain
		// has stopped (custom bit 17) still get it.
		std::function<void(std::uint32_t)> on_animated;
		// When set, step() adds each actor's thinking time (nanoseconds) here, to find costly scripts.
		std::map<std::uint32_t, std::int64_t>* think_costs = nullptr;
		// Optional diagnostic for the order in which step updates actors.
		std::function<void(std::uint32_t)> on_update;
		// When set, called for every script write to a designer variable: the actor thinking, the
		// variable's address and the value (a debugging aid, `ORTOOL_WRITES`).
		std::function<void(std::uint32_t self, std::uint32_t address, const value& v)> on_write;
		// Procedure 369 (0x470210): a script asks the desktop shell to open a string — in practice
		// the Menu level's "Site Rayman2" entry, whose argument is a URL. Only the engine can open
		// one (SDL_OpenURL), so game/ hands the resolved string out; unset, nothing happens.
		std::function<void(const std::string& url)> on_open_url;
		// The order step() runs the level's actors in, rebuilt when the main actor changes sector
		// (see step(): 0x40B290 / 0x40B620's relink), and the sector it was built for.
		std::vector<std::uint32_t> run_order;
		std::uint32_t run_order_sector = 0xFFFFFFFF;
		// Set when another actor's script moved the main actor (procedure 200): his sector change
		// then becomes a new wake region one pass later (see the wake pass in interpreter.cc).
		bool main_actor_carried = false;
		bool main_region_deferred = false;
		std::size_t run_order_source = 0;
		// Sector wake pass (0x40B7B0), before the actor passes.
		void update_activation(std::span<const std::uint32_t> actors);
		// Ours, with Visual improvements: where the picture is seen from. The game draws a room as soon
		// as the camera can see it, but only wakes its actors once Rayman's own room is linked to it,
		// so the Lums of the next cave popped into a room already in view (Water_10; user, 2026-12-25).
		// Ordinary Lums (is_plain_lum) wake with the first look at their room and stay as long as it is
		// in view. Only they do: other actors take waking as their cue to act.
		std::optional<vec3> seen_from;
		bool is_plain_lum(std::uint32_t self) const;
		bool follows_sector_after_update(std::uint32_t self) const;
		void update_moved_actor_sector(std::uint32_t self);
		bool active(std::uint32_t super_object, bool player = false) const;
		// The sector super object an actor is in, as the wake pass follows it (0x4128D0: neighbours
		// and priorities, not the smallest box); 0 before the first pass or outside every sector.
		std::uint32_t actor_sector(std::uint32_t super_object) const
		{
			auto found = m_actor_sectors.find(super_object);
			return found == m_actor_sectors.end() ? 0 : found->second;
		}

		// The engine's per-actor gate (0x412230) on the actor's custom bits (standard game +0x24)
		// and flags (+0x29): whether its brain runs this frame, and whether its mechanics does.
		// Scripts switch these off, e.g. the portal stops Rayman's brain (bit 0x10000) while it
		// spins him.
		bool brain_runs(std::uint32_t super_object) const;
		bool mechanics_runs(std::uint32_t super_object) const;

		// When false (the default), every active actor thinks every frame. The game lets scripts slow an
		// actor's brain to every Nth frame to save time on 1999 computers.
		bool honour_brain_period = false;

		// Our change (docs/IMPROVEMENTS.md, card 149): an actor the "far" gate holds (+0x29 bit 0x80
		// with custom bit 0x80000) still takes its first brain step once it is awake, so a script
		// that only picks its look there (the Bast_20 tunnel Lums: behaviour 0 sets state 2) shows
		// that look from afar instead of the saved placeholder. Later steps keep the gate.
		bool first_look = true;

		// Ours: a page that a level's own script draws, outside the dialogue system (Ly_10's finish),
		// waits by asking for action 21 (Space, B) or else 20 (Enter), both just pressed, in one rule.
		// Seven scripts do, one per level: Bast_10, Bast_20, GLob_20, Ly_10, Ly_20, Rodeo_10, Rodeo_40.
		// The pad's A turns those too (user, 2026-12-25). Set both addresses for it to work.
		std::uint32_t page_action = 0, enter_action = 0;
		// The jump action (10). Something Rayman rides (the walking shell) reads it itself, to jump and to
		// let him off; Murfy talks all through the ride, and his pages must not take those presses
		// (user, 2026-12-25). The ride is the main actor meanwhile, so compare with the level's own.
		std::uint32_t jump_action = 0;
		bool jump_read_elsewhere() const { return m_jump_asked && frame_number() - *m_jump_asked <= 1; }
		void asked_just_pressed(std::uint32_t self, std::uint32_t action)
		{
			if(action && action == jump_action && self != m_rayman) m_jump_asked = frame_number();
			if(action && action == page_action) { m_page_asker = self; m_page_asked = frame_number(); }
			else if(action && action == enter_action && m_page_asker == self && m_page_asked == frame_number())
				m_page_waited = frame_number();
		}
		// Ours: an A press on a page isn't a jump (dialogue_button.h). Off in the bonus race, whose
		// script reads the jump button itself to turn its instructions (install_gameplay_fixes).
		bool pages_take_jump = true;
		// A script waited for its page to be turned this tick or the last one.
		bool page_waits() const { return m_page_waited && frame_number() - *m_page_waited <= 1; }
		// Survey only (ortool, ORTOOL_LIFT=1): nothing is paused for being out of view (custom 0x800
		// with 0x1000, which an actor's own distance limit also sets) or by the far gate (0x80000 /
		// 0x400000 with +0x29 bit 0x80), to find the actors whose waking up does something.
		bool lift_view_pause = false;

		// Ours (Visual improvements, card 245; user, 2026-12-21): far actors keep running. The game
		// pauses an actor past its own distance limit (custom 0x200000 sets the out-of-view bit 0x800,
		// which with 0x1000 stops it) or past the far gate to the main actor (+0x29 bit 0x80), a 1999
		// speed trick; frozen far away they looked wrong (piranhas hanging mid-jump, kids stiff, Lums
		// popping in). Now only the off-screen pause stays as in the game. The out-of-view bit itself
		// is unchanged for the scripts; `far_only` holds the actors whose bit is set by distance alone.
		// A survey of all levels (ortool ORTOOL_LIFT/ORTOOL_SURVEY, H:\r2export\survey) found only
		// Ski_10's piranha and zombie chickens using the wake-up as a trigger, and a search of all scripts
		// for actors that switch the far gate themselves (2026-12-23) four more such piranhas in Ski_10,
		// Ski_60 and Earth_10: keep_far_pause, filled by install_gameplay_fixes, keeps the game's pause.
		bool run_far = false;
		std::set<std::uint32_t> far_only, keep_far_pause;
		bool far_pause_lifted(std::uint32_t so) const { return run_far && !keep_far_pause.contains(so); }
		// The far gate is only lifted (and the first look only taken) for actors with something to see:
		// an invisible one's is the level's logic, not a speed trick. Ly_10's pool has a trap (node 37)
		// that kills Rayman below its height, wherever he is, but only thinks within 40 units; lifted,
		// it killed him on the way on, 92 units off (user, 2026-12-25). The view limit above stays
		// lifted for them: many are emitters of sparkles.
		bool shows_something(std::uint32_t so) const; // its state has an animation
		bool far_only_lifted(std::uint32_t so) const { return far_only.contains(so) && far_pause_lifted(so); }
		std::set<std::uint32_t> first_look_done;

		// Actors paused while they were moving (they had moved within the last half second), by their
		// own distance limit (custom 0x200000, update_visibility) or by the far gate to the main
		// actor (+0x29 bit 0x80, the actor update pass). Visual improvements keeps such actors drawn
		// and animating (card 245), but one paused mid-move (Ski_10's piranha half out of the water,
		// mid-jump) is hidden instead (user, 2026-12-20). The renderer reads frozen_in_motion().
		struct far_motion
		{
			std::array<float, 3> at{};
			std::uint32_t moved = 0; // frame number of the last move seen
			bool seen = false;
		};
		std::map<std::uint32_t, far_motion> limit_motions, gate_motions;
		std::set<std::uint32_t> frozen_by_limit, frozen_by_gate;
		bool frozen_in_motion(std::uint32_t so) const { return frozen_by_limit.contains(so) || frozen_by_gate.contains(so); }
		// Follows one actor's position while it runs; on the frame it gets paused, marks it frozen
		// when it had moved in the last 30 frames.
		void follow_motion(std::map<std::uint32_t, far_motion>& motions, std::set<std::uint32_t>& frozen,
			std::uint32_t so, const std::array<float, 3>& at, bool paused, bool was_paused)
		{
			auto& seen = motions[so];
			if(!paused)
			{
				if(!seen.seen || std::abs(at[0] - seen.at[0]) + std::abs(at[1] - seen.at[1]) + std::abs(at[2] - seen.at[2]) > 0.001f)
					seen.moved = frame_number();
				seen.at = at;
				seen.seen = true;
				frozen.erase(so);
			}
			else if(!was_paused && seen.seen && frame_number() - seen.moved < 30)
				frozen.insert(so);
		}

		void on_condition(std::uint32_t index, condition_handler h) { m_conditions[index] = std::move(h); }
		void on_function(std::uint32_t index, function_handler h) { m_functions[index] = std::move(h); }
		void on_procedure(std::uint32_t index, procedure_handler h) { m_procedures[index] = std::move(h); }
		void on_meta_action(std::uint32_t index, meta_handler h) { m_metas[index] = std::move(h); }
		// Whether a handler is registered for a condition (1), function (3), procedure (4) or
		// meta-action (5): ortool's coverage report over every script.
		bool handles(std::uint8_t type, std::uint32_t index) const
		{
			switch(type)
			{
			case 1: return m_conditions.contains(index);
			case 3: return m_functions.contains(index);
			case 4: return m_procedures.contains(index);
			case 5: return m_metas.contains(index);
			default: return true;
			}
		}

		// For handlers.
		live_memory& memory() { return m_memory; }
		std::uint32_t main_actor() const { return m_main_actor; }
		void request_main_actor(std::uint32_t so) { pending_main_actor = so; }
		void apply_pending_main_actor() { if(pending_main_actor) { m_main_actor = pending_main_actor; pending_main_actor = 0; } }
		// The game's clock in milliseconds (0x5003EC), which timers in scripts compare against.
		std::uint32_t clock() const { return m_clock; }
		// Native frame counter 0x5003E4, used by condition 56.
		std::uint32_t frame_number() const { return std::uint32_t(m_ticks); }
		// Procedure 218 (0x46AB20): animation overwrites part placements on the next tick.
		void place_channel(std::uint32_t actor, std::int16_t channel, const vec3& position)
		{
			auto& placed = m_channel_placements[actor];
			if(placed.tick != m_ticks) placed.positions.clear();
			placed.tick = m_ticks;
			placed.positions[channel] = position;
		}
		// Procedure 231 (0x46AB20 case 0xE7): a part's scale. It stays until set again: the channels
		// it is used on are the scripts' (procedure 97), and their one-frame animation never writes
		// them over (the Bast_20 laser beams grow from 0.01 to 6.5, then stay, behaviours 1 and 3).
		void scale_channel(std::uint32_t actor, std::int16_t channel, const vec3& scale)
		{
			m_channel_scales[actor].positions[channel] = scale;
			m_surface_cache.actors.erase(actor);
			m_surface_cache.clock.reset();
		}
		// Procedure 219 without a part table: moves in the actor's frame, added up and kept.
		void move_channel(std::uint32_t actor, std::int16_t channel, const vec3& by)
		{
			auto& moved = m_channel_moves[actor].positions[channel];
			for(std::size_t i = 0; i < 3; ++i) moved[i] += by[i];
			m_surface_cache.actors.erase(actor);
			m_surface_cache.clock.reset();
		}
		const channel_positions& moved_channels(std::uint32_t actor) const
		{
			static const channel_positions empty;
			auto p = m_channel_moves.find(actor);
			return p != m_channel_moves.end() ? p->second.positions : empty;
		}
		const channel_positions& scaled_channels(std::uint32_t actor) const
		{
			static const channel_positions empty;
			auto p = m_channel_scales.find(actor);
			return p != m_channel_scales.end() ? p->second.positions : empty;
		}
		const channel_positions& placed_channels(std::uint32_t actor) const
		{
			static const channel_positions empty;
			auto p = m_channel_placements.find(actor);
			return p != m_channel_placements.end() && p->second.tick == m_ticks ? p->second.positions : empty;
		}
		std::vector<posed_channel> posed_channels(std::uint32_t actor) const;
		std::optional<posed_channel> posed_part(std::uint32_t actor, std::int16_t id) const;
		bool channel_locked(std::uint32_t actor, std::int16_t id) const;
		void lock_channel(std::uint32_t actor, std::int16_t id, bool lock, const affine& local);
		void unlock_channel(std::uint32_t actor, std::int16_t id);
		void unlock_channels(std::uint32_t actor);
		void edit_channel(std::uint32_t actor, std::int16_t id, const affine& local);
		const channel_transforms& edited_channels(std::uint32_t actor) const;
		const channel_draws& channel_appearance(std::uint32_t actor) const;
		channel_draw& edit_channel_appearance(std::uint32_t actor, std::int16_t id) { return m_channel_draws[actor].parts[id]; }
		void set_channels_hidden(std::uint32_t actor, bool hidden);
		// Call once per tick (1/60 s), before the actors think.
		float main_actor_landing_speed = 0.0f; // downward speed at new solid ground contact, this tick
		void next_tick()
		{
			main_actor_landing_speed = 0.0f;
			expire_channel_edits();
			m_oxygen_refill_source = 0;
			std::uint32_t before = m_clock;
			m_ticks++;
			m_clock = std::uint32_t(m_ticks * 1000 / 60 - m_clock_skipped);
			m_frame_ms = m_clock - before;
		}
		// Procedure 306 (0x467970, case 0x132): the pause. While it is on, the actor passes
		// (0x40AA10, 0x40A7C0, 0x40AB90) run only actors whose custom bits carry 0x100000 (the
		// menu's), and 0x409E90/0x409F00 take the paused time out of the game clock on resume.
		bool paused() const { return m_paused; }
		void set_paused(bool on)
		{
			if(on && !m_paused)
				m_paused_clock = m_clock;
			else if(!on && m_paused)
			{
				m_clock_skipped += m_clock - m_paused_clock;
				m_clock = m_paused_clock;
			}
			m_paused = on;
		}
		// Procedure 504 (0x4730A0): byte 0x4B9BC8, which stops the particles (0x4607E0) and some
		// screen effects while the pause menu shows.
		bool effects_paused = false;
		// 0x41EE90's distance fade (custom bit 0x200000): 1 near, falling to 0 between the actor's
		// fade start (standard +0x2A) and far limit (+0x2B). Missing = 1. Written by the visibility pass.
		std::map<std::uint32_t, float> distance_alpha;
		// Procedure 413 (0x4710C0, case 0x19D, 0x45BA60): a menu opening over the screen objects
		// puts the current ones aside and brings them back when it closes.
		void stack_screen_objects(bool push);
		bool screen_object_stacked(std::uint32_t self) const;
		std::uint32_t frame_ms() const { return m_frame_ms; }
		// The particles the scripts started (procedure 503).
		game::particles& particles() { return m_particles; }
		const game::particles& particles() const { return m_particles; }
		// Sounds asked for since the last take_sounds(): by the scripts (procedures 115, 117, 118, 119
		// with a sound event node, 0x4691E0) and by animations (events of type 0, 0x41AFB0). The event
		// is (bank << 16) | index, as the .snd files wrote it into the slot; `procedure` says which of
		// the four asked (each hands the engine a different sound channel; 0 for animations).
		// `selector` picks among variants by what the source stands on (-1: none, the group's
		// default): footsteps on grass, wood, stone... (0x40A180, see ground_sound_type).
		struct sound_request
		{
			std::uint32_t event = 0;
			std::uint32_t source = 0; // super object
			std::uint32_t procedure = 0;
			std::int32_t selector = -1;
		};
		void play_sound(std::uint32_t event, std::uint32_t source, std::uint32_t procedure, std::int32_t selector)
		{
			if(procedure == 117 && event) current_channel_1_event = event;
			m_sounds.push_back({ event, source, procedure, selector });
		}
		// 0x451790 / 0x40A5A0: current descriptor and the checkpoint replay slot.
		// startup_channel_1_event: the level's GPT startup music (0x5013CC), for the full-death restart.
		std::uint32_t current_channel_1_event = 0, saved_channel_1_event = 0, startup_channel_1_event = 0;
		void replay_saved_channel_1() { if(saved_channel_1_event) play_sound(saved_channel_1_event, 0, 117, -1); }
		// The sound type (game material +0x08) of what an actor touches, for footsteps (0x40A180):
		// from its contact report, slot 5 (+0xF0) with dynamics flag 0x10 and report flag 0x10, else
		// the wall (+0x78) with 0x40 and 0x04, else the ground (+0x50) with report flag 0x01; 0
		// without any.
		std::int32_t ground_sound_type(std::uint32_t super_object) const;
		std::vector<sound_request> take_sounds() { return std::exchange(m_sounds, {}); }
		bool visual_improvements = false;
		void set_oxygen_pickup_material(const memory_image& image);
		void note_oxygen_refill(std::uint32_t source) { m_oxygen_refill_source = source; }
		// Sound channel factors and group volume (422..424, 256/257); the host mixer
		// multiplies these with the user's music/effects preference, including existing voices.
		std::map<std::uint32_t, std::int32_t> sound_channel_0_factors;
		std::optional<std::int32_t> sound_channel_0_factor;
		std::optional<std::int32_t> sound_channel_1_factor;
		bool stop_sounds_requested = false; // 0x406490: stop the playback group on return
		// The on-screen text the scripts fill (procedures 505..507), still to be drawn.
		game::screen_text& screen_text() { return m_screen_text; }
		const game::screen_text& screen_text() const { return m_screen_text; }
		// World view boundaries in thousandths, as set by procedure 314 (0x46BD40).
		struct fog_state
		{
			bool enabled = false;
			std::array<float, 4> colour{};
			float near = 0, far = 0, infinite = 0, near_blend = 0, far_blend = 0;
		};
		fog_state& fog_override() { return m_fog_override; }
		const fog_state& fog_override() const { return m_fog_override; }
		std::optional<fog_state>& saved_fog_override() { return m_saved_fog_override; }

		struct view_bounds { int top = 0, left = 0, bottom = 1000, right = 1000; };
		view_bounds& world_view_bounds() { return m_world_view_bounds; }
		// The actor whose script last set view 1's bounds (procedure 314): the cutscene bars' actor.
		std::uint32_t view_bounds_actor = 0;
		const view_bounds& world_view_bounds() const { return m_world_view_bounds; }
		// Stored until the renderer applies view bounds and viewport state.
		struct view_settings { int width = 100, height = 100, x = 0, y = 0; };
		std::array<view_settings, 2> views{}; // 1: world; 0: other display
		std::uint32_t cast_ignore_mask = 0x40; // 0x4A40E8
		// What actors stand on and bump into.
		void set_world(world_collision world) { m_world = std::move(world); }
		const world_collision& world() const { return m_world; }
		std::map<std::uint32_t, moving_support>& supports() { return m_supports; }
		std::map<std::uint32_t, moving_support>& attachments() { return m_attachments; }
		actor_surface_cache& surface_cache() { return m_surface_cache; }
		// The level's animations, for the motion their frames carry (kept by the caller).
		void set_animations(const animation_bank* bank) { m_animations = bank; }
		const animation_bank* animations() const { return m_animations; }
		// Sets a designer variable of an actor from outside the scripts (state carried over from
		// an earlier level, tests).
		void set_variable(std::uint32_t self, std::uint32_t index, const value& v) { write_variable(variable(self, index), v); }
		value get_variable(std::uint32_t self, std::uint32_t index) const { return read_variable(variable(self, index)); }

		// Turn on story bit `n` (from 1) of the game's bit array: variable 42 of the global actor,
		// the first of `candidates` that has it as a bit array (Learn_10: node 6). A save game keeps
		// these; bit 1133 means Learn_10 was finished (set at its exit gate), which our revisit start
		// uses (first_visit.h, docs/formats/scripts.md). False when no candidate has the array.
		bool set_story_bit(std::span<const std::uint32_t> candidates, std::int32_t n);
		// The whole story-bit array (var42's words) of the first candidate that has one, and putting
		// it back: Fix stays loaded from level to level in the game, so its words carry over.
		std::vector<std::uint32_t> story_words(std::span<const std::uint32_t> candidates) const;
		void set_story_words(std::span<const std::uint32_t> candidates, std::span<const std::uint32_t> words);
		std::uint32_t eval(std::uint32_t self, std::uint32_t node, value& out); // 0x480B90
		// Skips a node and its arguments.
		std::uint32_t skip(std::uint32_t node) const;
		// Writes a value to what the node names (a variable, a field, an actor's variable), as an
		// assignment would. Returns the node after it.
		std::uint32_t assign(std::uint32_t self, std::uint32_t node, const value& v);
		void remove_script_actor(std::uint32_t self, std::uint32_t actor);
		// Ours (docs/IMPROVEMENTS.md): an actor that has just taken itself out of the world isn't switched
		// on again by another's leftover message. Rodeo_10's opening tells Rayman's stand-in to go and
		// then sends it one more cue, before which the scene's director (0x405FA0) wakes it: a second
		// Rayman stood there after the talk (user, 2026-12-25). Two ticks: a later scene may use it again.
		bool just_left(std::uint32_t super_object) const
		{
			const auto i = m_left_at.find(super_object);
			return i != m_left_at.end() && frame_number() - i->second <= 2;
		}
		std::uint32_t remove_actor_variable(std::uint32_t self, std::uint32_t node);
		// The actor a procedure acts on: normally `self`, or the one an "actor: ..." operator named.
		std::uint32_t target(std::uint32_t self, bool allow_override);
		// Procedures report a change of flow (e.g. flow::restart after changing behaviour).
		void signal(std::uint8_t flags) { m_procedure_flags = flags; }
		// Procedure 88: the flags the next statement's result is merged with (0x4E9399, 0x4E9398).
		void set_pending_signal(std::uint8_t flags) { m_signal = flags; m_pending = true; }
		// The level's actors (super objects), for queries over the world such as procedure 22.
		void set_actors(std::vector<std::uint32_t> actors);
		const std::vector<std::uint32_t>& actors() const { return m_actors; }
		// The level's always-wake super-object list from GPT (0x50056C, 0x419BC0 -> 0x40B620).
		void set_always_wake(std::vector<std::uint32_t> super_objects) { m_always_wake = std::move(super_objects); }
		// Spatial query used by script handlers. The activation pass separately retains ordered
		// sector membership and follows live positions with sector neighbours and priorities.
		std::uint32_t sector_at(const std::array<float, 3>& position) const;
		std::vector<std::uint32_t> collision_sectors(std::uint32_t self, bool camera_ray = false) const;
		// Procedures 76/77's counted loops (the exe keeps one stack for all scripts, 0x4E9420..).
		struct loop_frame { std::int32_t count; std::uint32_t body; std::uint32_t start; };
		std::vector<loop_frame> loops;
		// Procedures 343..345's bytes (0x500FA4): 343 sets the first two, 344 reads them back (and
		// clears them when the fourth, set by the engine, says so), 345 sets the third. The menu
		// reads the pair at startup to know where it was asked to go; at boot all are 0.
		std::array<std::uint8_t, 4> menu_request{};
		// Executable display-mode enumeration and asynchronous mode request.
		std::array<std::int8_t, 3> display_available{};
		std::array<std::int32_t, 3> display_mode_ids{};
		std::int32_t display_current_mode = -1, display_pending_mode = -1;
		std::vector<std::array<int, 2>> display_modes;
		std::uint32_t display_label_buffer = 0;
		bool display_save_requested = false;

		// Wave globals (procedures 56..58); rendering does not yet consume these.
		std::array<std::uint32_t, 3> line_wave_scale{}, line_wave_offset{};
		std::array<std::int32_t, 3> wave_speed{};
		std::array<float, 3> wave_amplitude{};
		std::uint8_t wave_mode = 0, wave_flags = 0;
		std::array<std::uint32_t, 3> wave_phase{}, wave_extra{};
		std::uint32_t wave_extra_word = 0;
		struct wave_snapshot {
			std::array<std::int32_t, 3> speed{};
			std::array<float, 3> amplitude{};
			std::array<std::uint32_t, 3> phase{}, extra{};
			std::uint32_t extra_word = 0;
			std::uint8_t mode = 0, flags = 0;
		} saved_wave;
		// Script-controlled executable globals; audio and rendering consumers are not yet connected.
		std::array<std::uint32_t, 2> script_volume{127, 127};
		std::uint8_t scripted_camera = 0, random_level_choice = 0;
		float display_offset = 0.0f, stationary_speed = 0.7f;

		// Procedures 86/87 (0x4054D0): the level the scripts asked to go to, for the engine to load
		// after the tick; `level_request_flag` is true for 86 (what the exe does with it isn't read).
		bool quit_requested = false; // procedure 101: host closes after the current tick
		bool restart_requested = false; // procedure 79/92, 0x406490/0x4064D0: game mode 8
		// Optional forced restart mode (2 = full 0-HP reset 0x4032A0/0x406470, 4 = checkpoint
		// return 0x406600); unset chooses from main actor's HP byte (+0x21 == 0 ? 2 : 4), 0x403150.
		std::optional<unsigned> restart_mode;
		std::uint64_t restart_count = 0; // incremented by restart_level() (checkpoint/0-HP return)
		// 0x4064D0: optional temporary player/camera placements for the next return.
		std::optional<affine> return_player_placement, return_camera_placement;
		void request_checkpoint_return(std::uint32_t player_marker, std::uint32_t camera_marker);
		// Consume the return request between frames (0x403150: mode 2 at 0 HP, else mode 4).
		void restart_level(std::optional<unsigned> forced_mode = std::nullopt);
		std::string level_request;
		// The running level's name and entrances, and the entrance the game remembers (0x50063C), set
		// by the host. A request for another entrance of the same level moves the main actor there at
		// once instead (0x4054D0); true when the request was for this level.
		std::string level_name;
		std::vector<level_entrance> entrances;
		std::uint32_t entrance = 0;
		bool enter_same_level(std::string_view request);
		bool level_request_flag = false;
		// Function 252: the language index (the low byte of 0x500FA8, from ubi.ini at start-up).
		std::uint8_t language = 0;
		std::function<void(unsigned)> on_language_selected;
		// Function 265: the save folder, whose `Slot*` folders are the save slots (Data/SaveGame).
		std::string save_folder;
		// Host UI hooks for optional autosave; unset preserves the original script flow.
		std::function<bool(std::uint32_t, const value&)> on_screen_text;
		std::function<std::optional<bool>(std::uint32_t, unsigned, std::uint32_t)> on_input_condition;
		// Loads a save by list position (1 = newest), sharing function 91's implementation (for Continue).
		std::function<bool(int)> load_save_position;
		// Actors with a native startup probe (custom bit 25, the copy protection's hiding place) and
		// whether it has the probe layout we answer (as passed): any other is left as a failed check.
		struct native_check
		{
			std::uint32_t super_object = 0;
			bool recognised = false;
			std::array<std::uint32_t, 6> types{}; // the first six variables' types (5 int, 21 native code)
			std::int32_t mode = -1, expected = -1; // var0 (the probe mode) and var2 (the answer it wants)
			std::uint32_t code_size = 0;            // var1's array size
			std::uint32_t fingerprint = 0;          // FNV-1a of the first 47 decoded bytes
			std::vector<std::uint8_t> code;         // var1 decoded (Ubisoft code: never into the repo)
		};
		const std::vector<native_check>& native_checks() const { return m_native_checks; }
		// Actors taken out of the world (procedure 139): they stop thinking and aren't drawn.
		void remove(std::uint32_t super_object, bool mark_removed = true);
		bool removed(std::uint32_t super_object) const { return m_removed.contains(super_object); }
		// Actors the scripts created (function 66): a generated actor reuses a freed slot's super
		// object, which then is back in the world.
		generated_actors& generated() { return m_generated; }
		void initialize_generated_sector(std::uint32_t self, std::uint32_t creator);
		const generated_actors& generated() const { return m_generated; }
		void restore(std::uint32_t super_object) { m_removed.erase(super_object); }
		// Puts a placed actor back as the level started it (0x405E50 with mode 2 or 4): its first
		// placement, both intelligences in their initial behaviours, the designer variables whose
		// reset level is at least `reset_level` (0x466950), and its initial state and object list.
		void reset_actor(std::uint32_t super_object, unsigned reset_level = 4);
		void reset_variables(std::uint32_t super_object, unsigned reset_level);
		// The actor ("perso") of a super object, and back.
		std::uint32_t actor_of(std::uint32_t super_object) const;
		std::uint32_t super_object_of(std::uint32_t actor) const;
		// Switches an intelligence to a behaviour (0x469600). `other` when the switch comes from the
		// other intelligence (a reflex changing the normal behaviour), which doesn't restart this one.
		void change_behaviour(std::uint32_t intelligence, std::uint32_t behaviour, bool other);
		// True while the normal intelligence (not the reflex) runs.
		bool running_normal(std::uint32_t self) const;

		// The node evaluated last, to locate errors.
		std::uint32_t last_node() const { return m_last_node; }

		// The exe's movement input globals (0x4B9B68..0x4B9B98). Procedure 346 fills the first part
		// from the direction actions, and scripts read and write it as fields 11..17.
		struct movement_input
		{
			std::array<float, 3> vector{};          // 0x4B9B68, field 11
			std::int16_t short_a = 0, short_b = 0;  // 0x4B9B74, 0x4B9B76: fields 12, 13
			float real_a = 0, real_b = 0, real_c = 0; // 0x4B9B78..0x4B9B80: fields 14..16
			std::int32_t integer = 0;               // 0x4B9B84, field 17
			std::array<std::int8_t, 2> analog_center{};
			std::array<std::int8_t, 4> analog_window{ -50, 50, -50, 50 };
			std::array<std::uint32_t, 2> analog_actions{}; // 0x4B9B54/58: the stick, read by procedure 346
			std::array<std::uint32_t, 5> actions{}; // 0x4B9B88..: up, down, left, right, walk (procedure 435)
			bool snap = false;                      // 0x4B9B9C: skip the next smoothing (procedure 348)
			float axis_h = 0, axis_v = 0;           // 0x4B9BA0, 0x4B9BA4: last smoothed key axes
		};
		movement_input movement;

		// The camera scripts' global tuning: the exe's settings block 0x4FF62C..0x4FF6DF (`values`,
		// by offset from its start) and the copy procedures 492 and 493 save and restore
		// (0x4FF6E0..), then the gauge pair functions 102..107 work on (0x4E9308, 0x4E930C). The
		// settings start as the exe sets them up (the constructor); the gauges start at zero.
		struct camera_globals
		{
			std::array<std::uint8_t, 0xB4> values{};
			std::array<std::uint8_t, 0xB4> saved{};
			float gauge = 0;
			float gauge_max = 0;
		};
		camera_globals& camera() { return m_camera; }

		// The game camera: what its scripts' last solve asked for, and what the mechanics that moves
		// its super object carries from tick to tick (procedure 444, 0x4359D0; see camera.h).
		camera_state& camera_motion() { return m_camera_motion; }
		// Procedure 409's persistent screen objects, in thousandths of the viewport.
		std::map<std::uint32_t, screen_object>& screen_objects() { return m_screen.objects; }
		// Procedures 409/410 (0x45B9B0 + 0x412810): detach into the screen pass (so +0x30 |= 0x21)
		// and unlink from sector membership so live sector following leaves it alone.
		screen_object* enter_screen_pass(std::uint32_t super_object);
		// Procedure 411 (0x45B9F0 + 0x4710C0 case 0x19B) and removal (0x40C0C0): clear 0x21 when
		// detached, erase from screen_objects(), and optionally relink to the main actor's sector.
		void leave_screen_pass(std::uint32_t super_object, bool reattach_sector = true);

		// Handlers that don't exist yet, by kind and index, and how often scripts reached them.
		// The key is the kind's name (a string literal) and the index.
		std::map<std::pair<const char*, std::uint32_t>, std::size_t> missing;
		// The same, by the super object whose scripts reached them.
		std::map<std::uint32_t, std::map<std::pair<const char*, std::uint32_t>, std::size_t>> missing_by_actor;

	private:
		void initialize_native_check(std::uint32_t self);
		std::vector<native_check> m_native_checks;
		std::uint32_t m_running = 0; // the super object whose scripts run now
		struct node_view
		{
			std::uint32_t param;
			std::uint16_t cache;
			std::uint8_t indent, type;
		};
		node_view node(std::uint32_t address) const;

		std::uint32_t block(std::uint32_t self, std::uint32_t node, value& out);           // 0x480BD0
		std::uint8_t settle(const value& out, std::uint32_t next, std::uint8_t indent);       // 0x480D10
		bool run(std::uint32_t self, std::uint32_t intelligence);                              // 0x480D80
		std::uint8_t run_rules(std::uint32_t self, std::uint32_t intelligence);                // 0x480E00
		std::uint8_t run_schedule(std::uint32_t self, std::uint32_t intelligence);             // 0x480ED0
		void reset_schedule(std::uint32_t intelligence);                                       // 0x480F70

		std::uint32_t keyword(std::uint32_t self, std::uint32_t node, value& out);
		std::uint32_t operation(std::uint32_t self, std::uint32_t node, value& out);
		std::uint32_t assignment(std::uint32_t self, std::uint32_t node, std::uint32_t op, value& out);
		std::uint32_t subroutine(std::uint32_t self, std::uint32_t node, value& out);       // 0x480220
		std::uint32_t meta_action(std::uint32_t self, std::uint32_t node, value& out);      // 0x480A50

		// Designer variables: where variable `index` of an actor lives, and its type.
		struct variable_slot
		{
			std::uint32_t address = 0;
			std::uint32_t type = 0;
		};
		variable_slot variable(std::uint32_t self, std::uint32_t index) const;               // 0x4815F0
		value read_variable(const variable_slot& slot) const;
		void write_variable(const variable_slot& slot, const value& v);

		// Something an assignment can write to.
		struct place
		{
			enum class kind { variable, field, component, element } what = kind::variable;
			kind base = kind::variable; // components: what the component belongs to
			variable_slot slot;
			std::uint32_t actor = 0; // fields: whose
			std::uint32_t field = 0;
			std::uint32_t field_node = 0; // fields: the node that reads it
			int component = 0;      // vectors: 0..2
			std::uint32_t element = 0; // arrays
		};
		std::uint32_t resolve_place(std::uint32_t self, std::uint32_t node, place& p);
		value read_place(std::uint32_t self, const place& p);
		variable_slot element_slot(const place& p) const; // {} when the array or index is bad
		static void make_component(place& p, int component);
		void write_place(std::uint32_t self, const place& p, const value& v);

		// Multi-frame actions in progress, kept per intelligence (+0x10): 0x68-byte entries.
		std::uint8_t find_action(std::uint32_t intelligence, std::uint8_t script) const;                      // 0x4826A0
		std::uint8_t find_action(std::uint32_t intelligence, std::uint8_t script, std::uint32_t key) const;   // 0x4826E0
		std::uint8_t free_action(std::uint32_t intelligence) const;                                            // 0x482730
		void push_action(std::uint32_t intelligence, std::uint8_t script, std::uint32_t node);                // 0x482760
		void pop_action(std::uint32_t intelligence);                                                           // 0x482820
		void drop_actions_after(std::uint32_t intelligence, std::uint8_t script);                             // 0x482870
		void drop_schedule_actions(std::uint32_t intelligence);                                                // 0x4828E0
		void clear_actions(std::uint32_t intelligence);                                                        // 0x482940
		std::uint32_t resume_action(std::uint32_t intelligence, std::uint8_t entry);                          // 0x482990
		void write_action(std::uint32_t intelligence, std::uint8_t entry, std::uint8_t script, std::uint32_t node, bool used); // 0x4827B0

		void note_missing(const char* kind, std::uint32_t index);

		live_memory& m_memory;
		std::uint32_t m_main_actor = 0, m_rayman = 0, pending_main_actor = 0; // m_rayman: the one the level began with
		std::map<std::uint32_t, condition_handler> m_conditions;
		std::map<std::uint32_t, function_handler> m_functions;
		std::map<std::uint32_t, procedure_handler> m_procedures;
		std::map<std::uint32_t, meta_handler> m_metas;

		// The exe's globals for the running script.
		std::uint8_t m_frame = 0;            // 0x4A7070: the actor's frame counter, for every-N-frames ifs
		std::uint8_t m_signal = flow::no_signal; // 0x4E9399
		bool m_pending = false;              // 0x4E9398
		bool m_acted = false;                // 0x4E939B: a meta-action ran
		std::uint8_t m_procedure_flags = 0;  // 0x4B9C24
		bool m_schedule = false;             // 0x4B9C18: running the schedule (not rules)
		std::uint8_t m_script = 0;           // 0x4E939A: 0 = schedule, n = rule n
		std::uint32_t m_intelligence = 0;    // 0x4E939C
		std::uint8_t m_macro_depth = 0;      // 0x4B9C1C
		std::uint32_t m_macro_node = 0;      // 0x4B9C20
		std::uint32_t m_acting = 0;          // 0x4B9C28: "actor: ..." override
		std::uint32_t m_last_node = 0;
		std::uint32_t m_clock = 0;
		std::vector<std::uint32_t> m_actors;
		std::vector<std::uint32_t> m_always_wake;
		std::vector<std::uint32_t> m_sectors;
		level_lights m_activation_sectors;
		std::map<std::uint32_t, std::vector<std::uint32_t>> m_sector_members;
		std::map<std::uint32_t, std::uint32_t> m_actor_sectors;
		void remember_sector(std::uint32_t self, std::uint32_t owner);
		bool follow_actor_sector(std::uint32_t self, const vec3& point, bool use_world_fallback);
		void sleep_outside_wake_region(std::uint32_t self);
		std::vector<std::uint32_t> m_wake_sectors;
		void wake_seen_lums();
		std::optional<std::size_t> m_seen_sector;                 // the camera's, followed like the renderer's
		std::set<std::uint32_t> m_seen_lums;                      // awake in view, last time
		std::set<std::uint32_t> m_removed;
		std::map<std::uint32_t, affine> m_start_placements; // where each actor first thought
		generated_actors m_generated;
		std::vector<sound_request> m_sounds;
		std::uint32_t m_oxygen_pickup_material = 0, m_oxygen_refill_source = 0;
		std::uint64_t m_ticks = 0;
		std::uint32_t m_page_asker = 0, m_page_asked = 0; // asked_just_pressed
		std::optional<std::uint32_t> m_page_waited, m_jump_asked;
		std::map<std::uint32_t, std::uint32_t> m_left_at; // just_left: the frame an actor removed itself
		std::uint64_t m_clock_skipped = 0;
		std::uint32_t m_paused_clock = 0;
		bool m_paused = false;
		struct channel_placement { std::uint64_t tick = 0; channel_positions positions; };
		std::map<std::uint32_t, channel_placement> m_channel_placements, m_channel_scales, m_channel_moves;
		void clear_channel_overrides(std::uint32_t actor);
		void expire_channel_edits();
		std::map<std::uint32_t, channel_transforms> m_channel_transforms;
		std::map<std::uint32_t, channel_draws> m_channel_draws;
		std::set<std::pair<std::uint32_t, std::int16_t>> m_locked_channels, m_channel_edits;
		std::uint32_t m_frame_ms = 16;
		game::particles m_particles;
		game::screen_text m_screen_text;
		fog_state m_fog_override;
		std::optional<fog_state> m_saved_fog_override;
		view_bounds m_world_view_bounds;
		world_collision m_world;
		std::map<std::uint32_t, moving_support> m_supports;
		std::map<std::uint32_t, moving_support> m_attachments;
		actor_surface_cache m_surface_cache;
		const animation_bank* m_animations = nullptr;
		camera_globals m_camera;
		camera_state m_camera_motion;
		struct screen_layer
		{
			std::map<std::uint32_t, screen_object> objects;
			std::vector<std::uint32_t> order;
		};
		screen_layer m_screen;
		std::vector<screen_layer> m_screen_stack;
	};
}
