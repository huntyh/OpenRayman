#pragma once

#include <openrayman/game/interpreter.h>
#include <openrayman/game_data.h>
#include <openrayman/save_file.h>
#include <memory>

namespace openrayman::game
{
	// Persists across level interpreters; bytes are captured before leaving each level.
	// The game numbers its slots from 1 with no limit of its own (the Menu counts the Slot folders,
	// function 265, and pages them 4 or 5 at a time; New Game takes the next number). Ours stops at
	// a generous bound so a bad argument can't create thousands of folders. It was 3, which made
	// a New Game with three used slots fail to save (user, 2026-11-21).
	constexpr unsigned max_save_slots = 999;

	struct save_session
	{
		unsigned slot = 0;
		std::string name = "RAY", error;
		unsigned completion = 0;
		bool new_game = false;
		std::optional<bool> autosave;
		unsigned settings_slot = 0; // the slot whose autosave choice `autosave` holds
		bool first_save = false, question = false, choice = false;
		// After Yes: the saving Lum with a short explanation, until Enter.
		bool explaining = false;
		bool confirmation_save = false, confirmation_submitted = false;
		std::uint32_t confirmation_behaviour = 0;
		bool confirmation = false, confirmation_choice = false, escape_down = false;
		// Kind 8 (save before abandoning) has a third answer: the cursor on Cancel, and Cancel chosen.
		bool confirmation_cancel = false, confirmation_cancelled = false;
		// Ticks until the question closes after its answer went to the script (0: not counting). The
		// Menu's in-game menu stays in its behaviour on No, so the behaviour test never closed it.
		int confirmation_close_in = 0;
		// The Menu actor's behaviour and reflex while its own menu shows (no question open): Cancel on
		// the in-game menu's Abandon puts them back (the script's own No branch never leaves the question).
		std::uint32_t menu_behaviour = 0, menu_reflex = 0;
		std::string confirmation_name;
		std::optional<bool> confirmation_answer;
		std::uint32_t confirmation_actor = 0;
		int confirmation_kind = 0, confirmation_variable = 41;
		bool left_down = false, right_down = false, enter_down = false;
		std::uint32_t automatic_actor = 0, question_actor = 0;
		bool automatic_saved = false;
		unsigned saving_ticks = 0;
		std::map<std::string, std::vector<std::byte>> levels;
		// Function 91 loaded a slot: its level files replace this run's progress at the next level change.
		bool loaded = false;
		// Ours: the Menu actor whose "game loaded successfully" (0x184) is hidden and acknowledged for the player.
		std::uint32_t loaded_actor = 0, loaded_behaviour = 0;
	};
	// Autosave is chosen per save slot: autosave_SlotN.txt beside the slot folders (a save replaces
	// the slot folder itself, so the choice lives next to it).
	// A slot's name in menu encoding and completion (0..1000) from slot.txt; "RAY" and 0 without one.
	std::pair<std::string, unsigned> save_slot_label(const std::filesystem::path& folder, unsigned slot);
	// The level name recorded on the optional third line of slot.txt, or empty for older/new-game slots.
	std::string save_slot_level(const std::filesystem::path& folder, unsigned slot);
	// The Hall of Doors portal id (Mapmonde node 5 behaviour 1's var0, stored in global actor var67)
	// for a level reached from the Hall once it is unlocked (story bit 1133 set), or nullopt for
	// pre-Hall / menu / hub / non-door levels. Shared cutscenes (Batam_10, nego_10) pick the next
	// unvisited door from the story bits checked by Mapmonde node 5 behaviour 0.
	std::optional<std::int32_t> hall_portal_for_level(std::string_view level, std::span<const std::uint32_t> story_words);
	std::optional<bool> read_autosave(const std::filesystem::path& folder, unsigned slot);
	bool write_autosave(const std::filesystem::path& folder, unsigned slot, bool enabled);
	void forget_autosave(const std::filesystem::path& folder, unsigned slot);
	void update_save_ui(save_session& session, const std::filesystem::path& folder, bool left, bool right, bool enter, bool escape = false);
	screen_text confirmation_slots(const save_session& session, unsigned language = 0);
	float saving_alpha(const save_session& session);
	void install_save_handlers(interpreter& vm, const level_files& files, const level_header& header,
		const scene& tree, const std::filesystem::path& game_folder, std::shared_ptr<save_session> session);
	void write_save_slot(const std::filesystem::path& root, const std::filesystem::path& game_folder,
		unsigned slot, std::span<const std::byte> general,
		const std::map<std::string, std::vector<std::byte>>& levels, const std::string& name, unsigned completion,
		bool fresh = false, std::string_view saved_level = {});
	std::filesystem::path save_root();
	// The game's list of saves (0x410A80 sorting with 0x410C50): slots holding a General.sav, newest
	// written first. The scripts' slot numbers (functions 90..95, 215..217) are positions in it, from 1.
	std::vector<unsigned> save_order(const std::filesystem::path& root);
	// Marks the remembered save list stale (save_order rescans next time); writes and deletes do it.
	void forget_save_order();
	std::optional<unsigned> read_language(const std::filesystem::path& folder);
	bool write_language(const std::filesystem::path& folder, unsigned language);
	std::vector<std::byte> capture_save_entries(const live_memory& memory, std::span<const save_entry> entries, std::size_t size);
	// The general block as the Menu level boots it for New Game: the live block with the story bits in
	// `inherited` (what the Menu only carried over from a game) taken out. The story words are part of
	// the general block, so a plain capture would bring those bits back into the new game.
	std::vector<std::byte> capture_boot_general(interpreter& vm, std::span<const std::uint32_t> fix_actors,
		std::span<const std::uint32_t> inherited, const save_registry& registry);
	// The general block a new game starts with (0x4054D0 -> 0x47D9C0 -> 0x466950 resets designer
	// values at the next level change): the registered variables at their initial values, Rayman's
	// health 15 of 30 (menu behaviour 16). Written to a New Game slot and carried into Jail_10.
	std::vector<std::byte> new_game_general(interpreter& vm, const save_registry& registry);
	// Restore registered bytes before the first actor tick. A missing level file leaves that
	// level at its initial state; a missing general file or malformed save is an error.
	void apply_save_entries(interpreter& vm, const scene& tree, std::span<const save_entry> entries,
		std::span<const std::byte> bytes, std::size_t expected_size);
	void load_save_slot(interpreter& vm, const std::filesystem::path& saves, const level_files& files,
		const level_header& header, const scene& tree, unsigned slot);
}
