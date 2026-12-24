#include <openrayman/game/saves.h>
#include <cstdio>
#include <format>
#include <charconv>
#include <openrayman/input.h>
#include <openrayman/game/dialog.h>
#include <openrayman/game/first_visit.h>
#include <openrayman/game/ui_text.h>
#include <cctype>
#include <random>
#include <openrayman/error.h>
#include <openrayman/file.h>

#include <algorithm>
#include <cstdlib>
#include <cwctype>
#include <ctime>
#include <chrono>
#include <fstream>
#include <atomic>
#include <mutex>
#include <tuple>
#include <utility>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif

namespace openrayman::game
{
	std::optional<unsigned> read_language(const std::filesystem::path& folder)
	{
		std::ifstream file(folder / "language.txt");
		unsigned language;
		if(!(file >> language) || language > 4) return std::nullopt;
		file >> std::ws;
		if(!file.eof()) return std::nullopt;
		return language;
	}

	bool write_language(const std::filesystem::path& folder, unsigned language)
	{
		if(language > 4) return false;
		std::error_code error;
		std::filesystem::create_directories(folder, error);
		if(error) return false;
		std::ofstream file(folder / "language.txt", std::ios::trunc);
		file << language << '\n';
		file.close();
		return bool(file);
	}

	std::filesystem::path save_root()
	{
		if(const char* p = std::getenv("OPENRAYMAN_SAVE_DIR"); p && *p) return p;
#ifdef _WIN32
		std::wstring executable(32768, L'\0');
		auto n = GetModuleFileNameW(nullptr, executable.data(), DWORD(executable.size()));
		if(!n || n == executable.size()) throw format_error("cannot locate executable");
		executable.resize(n);
		auto directory = std::filesystem::path(executable).parent_path();
#else
		// Read once: Linux lets a rebuild replace the running program, after which /proc/self/exe
		// names a deleted file ("... (deleted)") and canonical() throws, which stopped the scripts
		// at the first save (Jail_20's chute end on the BC-250, 2026-12-06).
		static const std::filesystem::path directory = [] {
			std::error_code error;
			std::string link = std::filesystem::read_symlink("/proc/self/exe", error).string();
			constexpr std::string_view deleted = " (deleted)";
			if(link.ends_with(deleted)) link.resize(link.size() - deleted.size());
			return std::filesystem::path(link).parent_path();
		}();
#endif
		if(std::filesystem::exists(directory / "portable.txt")) return directory / "SaveGame";
#ifdef _WIN32
		if(const char* p = std::getenv("APPDATA"); p && *p) return std::filesystem::path(p) / "OpenRayman" / "OpenRayman" / "SaveGame";
#else
		if(const char* p = std::getenv("XDG_DATA_HOME"); p && *p) return std::filesystem::path(p) / "OpenRayman" / "OpenRayman" / "SaveGame";
		if(const char* p = std::getenv("HOME"); p && *p) return std::filesystem::path(p) / ".local/share/OpenRayman/OpenRayman/SaveGame";
#endif
		throw format_error("cannot find per-user save directory");
	}

	std::vector<std::byte> capture_save_entries(const live_memory& memory, std::span<const save_entry> entries, std::size_t size)
	{
		std::vector<std::byte> result(size);
		for(const auto& e : entries)
		{
			if(e.offset > size || (e.bit ? e.offset == size : e.size > size - e.offset) || !memory.contains(e.address, e.bit ? 1 : e.size)) throw format_error("invalid save registry entry");
			if(e.bit) { if(memory.u8(e.address) & 1) result[e.offset] |= std::byte(1u << *e.bit); }
			else std::ranges::copy(memory.span(e.address, e.size), result.begin() + e.offset);
		}
		return result;
	}

	std::vector<std::byte> capture_boot_general(interpreter& vm, std::span<const std::uint32_t> fix_actors,
		std::span<const std::uint32_t> inherited, const save_registry& registry)
	{
		const auto live = vm.story_words(fix_actors);
		auto boot = live;
		for(std::size_t i = 0; i < boot.size() && i < inherited.size(); i++)
			boot[i] &= ~inherited[i];
		vm.set_story_words(fix_actors, boot);
		auto result = capture_save_entries(vm.memory(), registry.general, registry.general_size);
		vm.set_story_words(fix_actors, live);
		return result;
	}

	std::vector<std::byte> new_game_general(interpreter& vm, const save_registry& registry)
	{
		auto general = capture_save_entries(vm.memory(), registry.general, registry.general_size);
		auto& m = vm.memory();
		for(const auto& e : registry.general)
		{
			if(e.standard_offset)
			{
				// Menu behaviour 16 sets Rayman's health/max to 15/30 on continue.
				if(*e.standard_offset == 0x21) general[e.offset] = std::byte(15);
				if(*e.standard_offset == 0x22) general[e.offset] = std::byte(30);
				continue;
			}
			// The designer value of this entry, from the actor's initial variable block. If any
			// pointer on the way doesn't lead into game memory, keep the live value instead of
			// failing the whole New Game save (that lost the slot and the autosave question).
			try
			{
				auto mind = m.u32(m.u32(e.actor.address() + 0x0C));
				auto vars = m.u32(mind + 0x0C);
				auto initial = m.u32(vars + 4);
				if(!initial) initial = m.u32(m.u32(m.u32(mind) + 8));
				auto source = initial + e.address - m.u32(vars + 8);
				std::ranges::copy(m.span(source, e.size), general.begin() + e.offset);
			}
			catch(const std::exception&) {}
		}
		return general;
	}

	void apply_save_entries(interpreter& vm, const scene& tree, std::span<const save_entry> entries,
		std::span<const std::byte> bytes, std::size_t expected_size)
	{
		if(bytes.size() != expected_size) throw format_error("save does not match the loaded registry size");
		auto& memory = vm.memory();
		// Validate every destination before changing any state.
		for(const auto& e : entries)
			if(e.offset > bytes.size() || (e.bit ? e.offset == bytes.size() : e.size > bytes.size() - e.offset)
				|| !memory.contains(e.address, e.bit ? 1 : e.size))
				throw format_error("save registry entry is outside its file or memory");
		for(const auto& e : entries)
		{
			if(!e.bit)
			{
				std::ranges::copy(bytes.subspan(e.offset, e.size), memory.span(e.address, e.size).begin());
				continue;
			}
			bool absent = (std::to_integer<unsigned>(bytes[e.offset]) & (1u << *e.bit)) != 0;
			// 0x44A500 merges the stored bit; 0x4132A0 mode 3 then adjusts type-5 activity.
			auto flags = memory.u8(e.address);
			flags = std::uint8_t(absent ? (flags | 1u) & ~2u : (flags & ~1u) | 2u);
			memory.write<std::uint8_t>(e.address, flags);
			auto so = e.node ? tree.node(*e.node).at.address() : vm.super_object_of(e.actor.address());
			if(so)
			{
				if(absent) vm.remove(so);
				else vm.restore(so);
			}
		}
	}

	void load_save_slot(interpreter& vm, const std::filesystem::path& saves, const level_files& files,
		const level_header& header, const scene& tree, unsigned slot)
	{
		auto folder = save_slot_folder(saves, slot);
		auto general_path = find_case_insensitive(folder, "General.sav");
		if(!general_path) throw format_error("selected slot has no General.sav");
		auto registry = read_save_registry(files.memory, header, tree);
		save_file general(*general_path);
		auto level_path = find_case_insensitive(folder, files.name + "_0.sav");
		std::optional<save_file> level;
		if(level_path) level.emplace(*level_path);
		if(general.bytes.size() != registry.general_size || (level && level->bytes.size() != registry.level_size))
			throw format_error("selected save does not match the loaded level registry");
		if(level) apply_save_entries(vm, tree, registry.level, level->bytes, registry.level_size);
		apply_save_entries(vm, tree, registry.general, general.bytes, registry.general_size);
	}
}
namespace openrayman::game
{
	namespace
	{
		bool inside(const std::filesystem::path& target, const std::filesystem::path& base)
		{
			auto t = std::filesystem::weakly_canonical(target).generic_wstring();
			auto b = std::filesystem::weakly_canonical(base).generic_wstring();
#ifdef _WIN32
			std::ranges::transform(t, t.begin(), [](wchar_t c) { return std::towlower(c); });
			std::ranges::transform(b, b.begin(), [](wchar_t c) { return std::towlower(c); });
#endif
			return t == b || (t.size() > b.size() && t.compare(0, b.size(), b) == 0 && t[b.size()] == L'/');
		}

		std::string save_name(std::string text)
		{
			while(text.starts_with('/'))
			{
				auto end = text.find(':');
				if(end == std::string::npos) return {};
				text.erase(0, end + 1);
			}
			return std::string(trim_menu_name(text).substr(0, menu_name_limit));
		}

		bool valid_level_name(std::string_view level)
		{
			return !level.empty() && std::ranges::all_of(level, [](unsigned char c) { return std::isalnum(c) || c == '_'; });
		}

		bool same_level(std::string_view a, std::string_view b)
		{
			return std::ranges::equal(a, b, [](unsigned char x, unsigned char y) { return std::tolower(x) == std::tolower(y); });
		}

		// Mapmonde node 5 behaviour 1 (0d/01 +0xE8C): each of the 21 playable Hall doors maps its
		// scene node to the canonical var0 value written into global actor var67 on Esc.
		std::optional<std::int32_t> hall_portal_for_mapmonde_door(interpreter& vm, const scene& tree)
		{
			if(tree.nodes().size() <= 90) return std::nullopt;
			const auto selector = tree.node(90).at.address();
			if(!selector) return std::nullopt;
			std::uint32_t door_actor = 0;
			try
			{
				const auto current = vm.get_variable(selector, 5);
				if(current.type != value_type::actor) return std::nullopt;
				door_actor = current.word();
			}
			catch(const std::exception&) { return std::nullopt; }
			if(!door_actor) return std::nullopt;
			constexpr std::pair<std::size_t, std::int32_t> doors[] = {
				{7, 3}, {8, 10}, {9, 25}, {10, 135}, {11, 15}, {12, 20}, {13, 160},
				{14, 55}, {15, 130}, {16, 210}, {17, 45}, {18, 195}, {19, 80}, {20, 40},
				{21, 95}, {22, 115}, {23, 105}, {74, 118}, {24, 12}, {25, 140}, {26, 145},
			};
			for(const auto& [node, portal] : doors)
				if(node < tree.nodes().size() && tree.node(node).data && tree.node(node).data->address() == door_actor)
					return portal;
			return std::nullopt;
		}

		std::pair<std::string, unsigned> slot_info(const std::filesystem::path& root, unsigned slot)
		{
			std::ifstream in(root / ("Slot" + std::to_string(slot)) / "slot.txt");
			std::string name = "RAY";
			unsigned completion = 0;
			std::getline(in, name);
			if(!name.empty() && name.back() == '\r') name.pop_back(); // edited on Windows
			// Canonical UTF-8 for new metadata. Three-byte labels from older builds still
			// load verbatim, including a legacy menu-font byte if present.
			const auto decoded = filter_menu_name(name);
			if(!decoded.empty() && menu_name_utf8(decoded) == name) name = decoded;
			else if(name.empty() || name.size() > 3) name = "RAY";
			in >> completion;
			return {name, std::min(1000u, completion)};
		}

		// The slot at a list position (from 1), or 0 when the list is shorter.
		unsigned slot_at(const std::filesystem::path& root, int position)
		{
			const auto order = save_order(root);
			return position >= 1 && position <= int(order.size()) ? order[std::size_t(position - 1)] : 0;
		}

		// Ours (user, 2026-11-28): the Menu's Delete list shows every save, the newest first and
		// its name in yellow. The game's Delete list starts at list position 2 (the newest save,
		// normally the one being played, is never offered): its rows ask for positions 2.. and it
		// counts one save fewer. While the Menu controller is on that list (its var55 is 4), the
		// list functions read position p as save p - 1 and the save count (265) as one more, so
		// the same rows show saves 1.. and the oldest still fits.
		bool on_delete_list(const interpreter& vm, std::uint32_t self, bool menu)
		{
			if(!menu) return false;
			try { return vm.get_variable(self, 55).as_int() == 4; }
			catch(const std::exception&) { return false; }
		}

		// A slot's list position (from 1), or 0 when it holds no save.
		int position_of(const std::filesystem::path& root, unsigned slot)
		{
			const auto order = save_order(root);
			const auto it = std::find(order.begin(), order.end(), slot);
			return it == order.end() ? 0 : int(it - order.begin()) + 1;
		}

		// The lowest slot number without a save, for a save written past the end of the list.
		unsigned free_slot(const std::filesystem::path& root)
		{
			auto order = save_order(root);
			std::sort(order.begin(), order.end());
			unsigned slot = 1;
			for(unsigned used : order) { if(used == slot) ++slot; else if(used > slot) break; }
			return slot;
		}
	}

	namespace
	{
		// A slot folder's General.sav in whatever case it was copied with (saves copied from Windows
		// to Linux may say GENERAL.SAV); the exact name when there is none, so callers see it missing.
		std::filesystem::path general_of(const std::filesystem::path& folder)
		{
			return find_case_insensitive(folder, "General.sav").value_or(folder / "General.sav");
		}

		bool ends_with_lower(std::string name, std::string_view tail)
		{
			std::ranges::transform(name, name.begin(), [](unsigned char c) { return char(std::tolower(c)); });
			return name.ends_with(tail);
		}
	}

	namespace
	{
		// The menu asks for the save list every tick (Continue, the Delete count). Listing the folder
		// and reading every slot's date took ~0.85 ms a tick and stalled now and then on the disk
		// (card 12: the menu's frame times wobbled). So the list is kept until the save folder
		// changes: its own date moves when a slot folder is added, removed or renamed (our writes
		// publish by renaming), and our writes and deletes mark it stale as well.
		struct saved_order
		{
			std::filesystem::path root;
			std::filesystem::file_time_type stamp{};
			unsigned generation = 0;
			bool valid = false;
			std::vector<unsigned> order;
		};
		std::mutex order_lock;
		saved_order cached_order;
		std::atomic<unsigned> saves_generation{0};

		struct forget_order_on_exit
		{
			forget_order_on_exit() { forget_save_order(); }
			~forget_order_on_exit() { forget_save_order(); }
		};

		std::vector<unsigned> scan_save_order(const std::filesystem::path& root);
	}

	void forget_save_order() { ++saves_generation; }

	std::vector<unsigned> save_order(const std::filesystem::path& root)
	{
		std::error_code error;
		const auto stamp = std::filesystem::last_write_time(root, error);
		const unsigned generation = saves_generation.load();
		std::lock_guard lock(order_lock);
		if(!error && cached_order.valid && cached_order.root == root && cached_order.stamp == stamp && cached_order.generation == generation)
			return cached_order.order;
		auto order = scan_save_order(root);
		if(!error) cached_order = {root, stamp, generation, true, order};
		else cached_order.valid = false;
		return order;
	}

	namespace
	{
	std::vector<unsigned> scan_save_order(const std::filesystem::path& root)
	{
		namespace fs = std::filesystem;
		std::vector<std::pair<fs::file_time_type, unsigned>> saves;
		std::error_code error;
		for(const auto& entry : fs::directory_iterator(root, error))
		{
			const auto name = entry.path().filename().string();
			if(name.size() <= 4 || name.compare(0, 4, "Slot") != 0) continue;
			unsigned slot = 0;
			const auto [end, failure] = std::from_chars(name.data() + 4, name.data() + name.size(), slot);
			if(failure != std::errc{} || end != name.data() + name.size() || slot < 1 || slot > max_save_slots) continue;
			std::error_code time_error;
			const auto written = fs::last_write_time(general_of(entry.path()), time_error);
			if(!time_error) saves.emplace_back(written, slot);
		}
		std::stable_sort(saves.begin(), saves.end(), [](const auto& a, const auto& b) {
			return a.first != b.first ? a.first > b.first : a.second < b.second;
		});
		std::vector<unsigned> order;
		for(const auto& save : saves) order.push_back(save.second);
		return order;
	}
	}

	// Own implementation of the slot publication performed by 0x410870/0x4110E0.
	// Build a complete replacement beside the slot; a failed encode/write never touches it.
	void write_save_slot(const std::filesystem::path& root, const std::filesystem::path& game_folder,
		unsigned slot, std::span<const std::byte> general,
		const std::map<std::string, std::vector<std::byte>>& levels, const std::string& name, unsigned completion,
		bool fresh, std::string_view saved_level)
	{
		namespace fs = std::filesystem;
		auto protected_folder = game_folder;
		if(protected_folder.filename() == "Data" || protected_folder.filename() == "data") protected_folder = protected_folder.parent_path();
		if(slot < 1 || slot > max_save_slots) throw format_error(std::format("save slot must be 1 to {}", max_save_slots));
		const forget_order_on_exit forget_after;
		auto dest = root / ("Slot" + std::to_string(slot));
		if(inside(root, protected_folder) || inside(dest, protected_folder)) throw format_error("save destination must be outside the game folder");
		for(const auto& [level, bytes] : levels)
			if(!valid_level_name(level))
				throw format_error("invalid save level name");
		if(!saved_level.empty() && !valid_level_name(saved_level))
			throw format_error("invalid save level name");
		fs::create_directories(root);
		auto stage = root / (".Slot" + std::to_string(slot) + "-" + std::to_string(std::random_device{}()));
		auto backup = stage; backup += ".previous";
		if(!fs::create_directory(stage)) throw format_error("cannot stage save slot");
		bool moved = false;
		try
		{
			if(!fresh && fs::exists(dest))
				for(const auto& entry : fs::directory_iterator(dest))
					if(entry.is_regular_file() && ends_with_lower(entry.path().filename().string(), ".sav"))
					{
						if(inside(entry.path(), protected_folder)) throw format_error("save file points inside the game folder");
						fs::copy_file(entry.path(), stage / entry.path().filename());
					}
			for(const auto& [level, bytes] : levels) save_file::write(stage / (level + "_0.sav"), bytes);
			save_file::write(stage / "General.sav", general);
			std::ofstream info(stage / "slot.txt", std::ios::binary);
			const auto label = save_name(name);
			const auto utf8 = menu_name_utf8(label);
			info << (filter_menu_name(utf8) == label ? utf8 : label) << '\n' << std::min(1000u, completion) << '\n';
			if(!saved_level.empty()) info << saved_level << '\n';
			info.close();
			if(!info) throw format_error("cannot write slot metadata");
			if(fs::exists(dest)) { fs::rename(dest, backup); moved = true; }
			try { fs::rename(stage, dest); }
			catch(...) { if(moved) fs::rename(backup, dest); throw; }
		}
		catch(...)
		{
			std::error_code ignored;
			// stage is a newly created child of our save root, never a supplied path.
			fs::remove_all(stage, ignored);
			throw;
		}
		std::error_code ignored;
		if(moved) fs::remove_all(backup, ignored);
	}

	namespace
	{
		std::filesystem::path autosave_file(const std::filesystem::path& folder, unsigned slot)
		{
			return folder / ("autosave_Slot" + std::to_string(slot) + ".txt");
		}
	}

	std::pair<std::string, unsigned> save_slot_label(const std::filesystem::path& folder, unsigned slot)
	{
		return slot_info(folder, slot);
	}

	std::string save_slot_level(const std::filesystem::path& folder, unsigned slot)
	{
		std::ifstream in(folder / ("Slot" + std::to_string(slot)) / "slot.txt");
		std::string name, completion, level;
		if(!std::getline(in, name) || !std::getline(in, completion) || !std::getline(in, level)) return {};
		if(!level.empty() && level.back() == '\r') level.pop_back();
		return valid_level_name(level) ? level : std::string{};
	}

	// Level -> Hall of Doors portal id (Mapmonde node 5 behaviour 1's var0, stored in global actor
	// var67). Derived from Mapmonde nodes 5, 7..26, 74 and 90 plus every level's connector and
	// exit-portal scripts (docs/formats/saves.md).
	std::optional<std::int32_t> hall_portal_for_level(std::string_view level, std::span<const std::uint32_t> story_words)
	{
		if(!story_has(story_words, 1133)) return std::nullopt; // Hall of Doors not unlocked yet
		constexpr std::pair<std::string_view, std::int32_t> table[] = {
			{"Learn_10", 3},
			{"Learn_30", 10}, {"Learn_31", 10}, {"Bast_20", 10}, {"Bast_22", 10}, {"Learn_60", 10},
			{"Ski_10", 25}, {"Ski_60", 25},
			{"Vulca_10", 135}, {"Vulca_20", 135},
			{"Chase_10", 15}, {"Chase_22", 15},
			{"Ly_10", 20},
			{"Water_10", 160}, {"Water_20", 160}, {"poloc_10", 160},
			{"Rodeo_10", 55}, {"Rodeo_40", 55}, {"Rodeo_60", 55},
			{"Bast_09", 130}, {"Bast_10", 130}, {"Cask_10", 130}, {"Cask_30", 130},
			{"GLob_30", 210}, {"GLob_10", 210}, {"GLob_20", 210},
			{"Whale_00", 45}, {"Whale_05", 45}, {"Whale_10", 45},
			{"Plum_00", 195}, {"Plum_10", 195}, {"Plum_20", 195}, {"poloc_20", 195},
			{"Nave_10", 80}, {"Nave_15", 80}, {"Nave_20", 80},
			{"Seat_10", 40}, {"Seat_11", 40},
			{"Earth_10", 95}, {"Earth_20", 95}, {"Earth_30", 95},
			{"Ly_20", 115},
			{"Helic_10", 105}, {"Helic_20", 105}, {"Helic_30", 105}, {"poloc_30", 105},
			{"Morb_00", 118}, {"Morb_10", 118}, {"Morb_20", 118},
			{"Learn_40", 12}, {"Ball", 12}, {"ile_10", 12}, {"Mine_10", 12}, {"poloc_40", 12},
			{"Batam_20", 140}, {"Boat01", 140}, {"Boat02", 140}, {"Astro_00", 140}, {"Astro_10", 140},
			{"Rhop_10", 145},
		};
		for(const auto& [name, portal] : table)
			if(same_level(level, name)) return portal;
		// Shared cutscenes routed by Mapmonde node 5 behaviour 0 (0d/01 +0x7B0..+0x7D0).
		if(same_level(level, "Batam_10"))
		{
			if(!story_has(story_words, 1097)) return 15;  // The Bayou (door 11)
			if(!story_has(story_words, 1131)) return 80;  // The Precipice (door 19)
			return 118;                                    // Tomb of the Ancients (door 74)
		}
		if(same_level(level, "nego_10"))
		{
			if(!story_has(story_words, 1008)) return 160; // Sanctuary of Water and Ice (door 13)
			if(!story_has(story_words, 1010)) return 195; // Sanctuary of Stone and Fire (door 18)
			if(!story_has(story_words, 1011)) return 105; // Beneath Rock and Lava (door 23)
			return 12;                                     // The Iron Mountains (door 24)
		}
		return std::nullopt;
	}

	std::optional<bool> read_autosave(const std::filesystem::path& folder, unsigned slot)
	{
		std::ifstream in(autosave_file(folder, slot));
		unsigned choice;
		if(!(in >> choice) || choice > 1) return std::nullopt;
		in >> std::ws;
		if(!in.eof()) return std::nullopt;
		return choice != 0;
	}

	bool write_autosave(const std::filesystem::path& folder, unsigned slot, bool enabled)
	{
		std::error_code error;
		std::filesystem::create_directories(folder, error);
		if(error) return false;
		std::ofstream out(autosave_file(folder, slot), std::ios::trunc);
		out << (enabled ? 1 : 0) << '\n';
		out.close();
		return bool(out);
	}

	void forget_autosave(const std::filesystem::path& folder, unsigned slot)
	{
		std::error_code ignored;
		std::filesystem::remove(autosave_file(folder, slot), ignored);
	}

	void update_save_ui(save_session& session, const std::filesystem::path& folder, bool left, bool right, bool enter, bool escape)
	{
		if(session.saving_ticks) --session.saving_ticks;
		if(session.confirmation_close_in > 0 && --session.confirmation_close_in == 0)
		{
			session.confirmation = false;
			session.confirmation_answer.reset();
		}
		if(session.confirmation && !session.confirmation_submitted)
		{
			if(session.confirmation_kind == 8)
			{
				// Yes, No, Cancel (user, 2026-12-06): one question instead of "save?" then "abandon?".
				int at = session.confirmation_cancel ? 2 : session.confirmation_choice ? 0 : 1;
				if(left && !session.left_down) at = (at + 2) % 3;
				if(right && !session.right_down) at = (at + 1) % 3;
				session.confirmation_choice = at == 0;
				session.confirmation_cancel = at == 2;
				// Esc cancels; before, it answered "don't save" and the game was abandoned unsaved.
				if((escape && !session.escape_down) || (enter && !session.enter_down && session.confirmation_cancel))
				{
					session.confirmation_cancelled = true;
					session.confirmation_answer = false;
				}
				else if(enter && !session.enter_down) session.confirmation_answer = session.confirmation_choice;
			}
			else
			{
				if((left && !session.left_down) || (right && !session.right_down)) session.confirmation_choice = !session.confirmation_choice;
				if(escape && !session.escape_down) session.confirmation_answer = false;
				else if(enter && !session.enter_down) session.confirmation_answer = session.confirmation_choice;
			}
		}
		else if(session.explaining)
		{
			// After Yes: the Lum stays shown with its explanation; Enter lets it fade and go on.
			session.saving_ticks = std::max(session.saving_ticks, 31u);
			if((enter && !session.enter_down) || (escape && !session.escape_down))
			{
				session.explaining = false;
				session.saving_ticks = 30;
			}
		}
		else if(session.question)
		{
			if((left && !session.left_down) || (right && !session.right_down)) session.choice = !session.choice;
			if((enter && !session.enter_down) || (escape && !session.escape_down))
			{
				if(escape && !session.escape_down) session.choice = false;
				if(write_autosave(folder, session.slot, session.choice))
				{
					session.autosave = session.choice;
					session.question = false;
					if(session.choice)
					{
						session.explaining = true;
						session.saving_ticks = 31;
					}
				}
				else session.error = "cannot store autosave preference";
			}
		}
		session.escape_down = escape; session.left_down = left; session.right_down = right; session.enter_down = enter;
	}

	screen_text confirmation_slots(const save_session& session, unsigned language)
	{
		screen_text slots;
		const auto kind = session.confirmation_kind;
		auto tr = [language](ui_key key) { return ui_text(key, language); };
		if(kind == 1 || kind == 2) {
			slots.set(0, 500, 280, "/C:" + session.confirmation_name, 255, 22);
			slots.set(1, 500, 360, "/C:" + tr(ui_key::exists), 255, 13);
			slots.set(4, 500, 440, "/C:" + tr(ui_key::overwrite_question), 255, 12);
		} else {
			auto title = tr(kind == 3 ? ui_key::load_question : kind == 4 ? ui_key::delete_question : kind == 8 || kind == 9 ? ui_key::save_abandon_question : kind == 6 && session.confirmation_save ? ui_key::save_question : kind == 5 || kind == 7 ? ui_key::abandon_question : ui_key::quit_question);
			slots.set(0, 500, 360, "/C:" + title, 255, 13);
		}
		const bool three = kind == 8 || kind == 9;
		if(three) {
			// Three answers centred at even steps round the middle, whatever each word's length
			// (left-aligned, the long "Cancel" sat far out to the right: user, 2026-12-06).
			// (/C: would centre on the screen and ignore x, so each word is measured and moved.)
			const std::pair<int, ui_key> answers[] = { {2, ui_key::yes}, {3, ui_key::no}, {5, ui_key::cancel} };
			const float centres[] = { 250, 500, 750 }; // 250 apart: the widest set ("No" 120, "Cancel" 270 wide) keeps a gap
			for(int k = 0; k < 3; ++k) {
				const auto [slot, key] = answers[k];
				slots.set(slot, centres[k], 580, tr(key), 255, 14);
				const auto box = screen_slot_rectangle(slots.at(std::size_t(slot)), 1000, 750);
				if(box.width > 0) slots.set(slot, centres[k] - (box.x + box.width / 2 - centres[k]), 580, tr(key), 255, 14);
			}
		} else {
			slots.set(2, 390, 580, tr(ui_key::yes), 255, 14);
			slots.set(3, 560, 580, tr(ui_key::no), 255, 14);
		}
		for(int i : {2, 3, 5}) {
			if(i == 5 && !three) continue;
			const int at = three && session.confirmation_cancel ? 5 : session.confirmation_choice ? 2 : 3;
			slots.set_field(i, 7, i == at ? 3.0f : 1.0f);
			slots.set_field(i, 1, i == at ? 1.0f : 0.0f);
		}
		return slots;
	}

	float saving_alpha(const save_session& session)
	{
		return std::min(1.0f, session.saving_ticks / 30.0f);
	}

	void install_save_handlers(interpreter& vm, const level_files& files, const level_header& header,
		const scene& tree, const std::filesystem::path& game_folder, std::shared_ptr<save_session> session)
	{
		auto registry = read_save_registry(files.memory, header, tree);
		auto level = files.name;
		auto root = std::filesystem::path(vm.save_folder);
		const bool menu = same_level(level, "Menu");
		const bool mapmonde = same_level(level, "Mapmonde");
		const std::uint32_t global_controller = header.fix_actors.size() >= 3
			? vm.super_object_of(header.fix_actors[2].address()) : 0;
		auto shared_tree = std::make_shared<scene>(tree);
		// The autosave choice of the slot being played (reloaded when the slot changes).
		auto settings = [=] {
			if(session->slot && session->settings_slot != session->slot)
			{
				session->autosave = read_autosave(root, session->slot);
				session->settings_slot = session->slot;
			}
		};
		settings();
		session->automatic_actor = 0; session->loaded_actor = 0; session->loaded_behaviour = 0;
		session->confirmation = false; session->confirmation_answer.reset();
		auto pending_label = std::make_shared<std::optional<std::pair<std::string, unsigned>>>();
		auto current_behaviour = [&vm](std::uint32_t actor) {
			auto& m = vm.memory();
			auto mind = m.u32(m.u32(m.u32(actor + 4) + 0xC));
			return m.u32(m.u32(mind + 4) + 8);
		};
		// Shared by function 90 and the save-before-abandon prompt.
		auto save_game = [=, &vm](unsigned index, unsigned slot, std::uint32_t actor) {
				auto [name, completion] = std::exchange(*pending_label, std::nullopt)
					.value_or(std::pair{session->name, session->completion});
				try
				{
					// Card #238: store the Hall of Doors return portal in global var67 before
					// capturing General.sav, for both mid-level saves and Hall arrival/autosaves
					// (Mapmonde node 89 leaves var67 untouched; only Esc in node 5 writes it).
					if(index != 93 && global_controller)
					{
						const auto story = vm.story_words(std::span{&global_controller, 1});
						const auto portal = mapmonde
							? (story_has(story, 1133) ? hall_portal_for_mapmonde_door(vm, *shared_tree) : std::nullopt)
							: hall_portal_for_level(level, story);
						if(portal) vm.set_variable(global_controller, 67, value::integer(*portal));
					}
					auto general = index == 93 ? new_game_general(vm, registry)
						: capture_save_entries(vm.memory(), registry.general, registry.general_size);

					auto levels = index == 93 ? std::map<std::string, std::vector<std::byte>>{} : session->levels;
					levels[level] = capture_save_entries(vm.memory(), registry.level, registry.level_size);
					const std::string_view saved_level = (index == 93 || menu) ? std::string_view{} : std::string_view(level);
					write_save_slot(root, game_folder, slot, general, levels, name, completion, index == 93, saved_level);
					session->slot = slot;
					session->name = std::move(name);
					session->completion = completion;
					if(index == 93)
					{
						// A new game in this slot asks again on its first success screen.
						forget_autosave(root, slot);
						session->autosave = std::nullopt;
						session->settings_slot = slot;
					}
					else settings();
					session->levels = std::move(levels);
					session->new_game = index == 93;
					session->first_save = index == 93;
					if(session->automatic_actor == actor) session->saving_ticks = 270; // 4.5 s, the last half second fading (user, 2026-11-16)
					session->error.clear();
					std::fprintf(stderr, "Saved slot %u (function %u)\n", slot, index);
					return true;
				}
				catch(const std::exception& e)
				{
					session->error = e.what(); session->automatic_actor = 0;
					std::fprintf(stderr, "Save of slot %u (function %u) failed: %s\n", slot, index, e.what());
					return false;
				}
		};
		vm.skip_reflex = [=](std::uint32_t actor) {
			if(!session->confirmation || actor != session->confirmation_actor) return false;
			if(current_behaviour(actor) == session->confirmation_behaviour) return true;
			session->confirmation = false; session->confirmation_answer.reset();
			return false;
		};
		auto confirm_action = read_input_actions(files).first.address() + 9 * input_action_size;
		// The Hall actor's original Yes -> write -> success -> resume path still runs.
		// Only its confirmation conditions and text are replaced while autosave is enabled.
		vm.on_screen_text = [=, &vm](std::uint32_t actor, const value& text) {
			if(text.type != value_type::id) return false;
			settings();
			auto id = text.word();
			if(id == 0x5043 && ((level == "Menu" && actor == tree.node(6).at.address()) || vm.paused()))
			{
				if(!session->confirmation) {
					session->confirmation = true; session->confirmation_choice = false; session->confirmation_submitted = false;
					session->confirmation_behaviour = current_behaviour(actor);
					session->confirmation_answer.reset(); session->confirmation_actor = actor;
					session->confirmation_kind = vm.paused() ? (session->slot ? 8 : 7) : vm.get_variable(actor, 55).as_int();
					// Esc in the Hall of Doors (Mapmonde node 5) goes straight to the Menu, whose var55 5 asks
					// "Abandon the current game?". With a slot that becomes the same single question as the
					// pause menu's Abandon, autosave or not (user, 2026-12-06): Yes saves (the Hall's progress
					// and its return portal, actor 3 var67, came with the level change) and abandons, No
					// abandons, Cancel answers No, which takes the player back to the Hall.
					if(!vm.paused() && session->confirmation_kind == 5 && session->slot)
						session->confirmation_kind = 8;
					session->confirmation_cancel = false; session->confirmation_cancelled = false; session->confirmation_close_in = 0;
					// The Menu's var40 says a game is in progress (set as one starts) and makes Quit ask
					// "save before quitting?". After Abandon nothing is loaded any more: plain "Quit?",
					// and the script then quits without saving (user, 2026-12-06).
					if(!vm.paused() && !session->slot && vm.get_variable(actor, 40).as_int() != 0)
						vm.set_variable(actor, 40, value::integer(0));
					session->confirmation_save = !vm.paused() && vm.get_variable(actor, 40).as_int() != 0;
					session->confirmation_variable = vm.paused() ? 77 : 41;
					vm.set_variable(actor, unsigned(session->confirmation_variable), value::integer(0));
					vm.set_variable(actor, vm.paused() ? 46u : 53u, value::integer(150));
					vm.set_variable(actor, vm.paused() ? 47u : 54u, value::integer(650));
				}
				return true;
			}
			bool hall_question = id == 0x18F || id == 0x190;
			// The Menu's "save before quitting?" (0x5043, var55 6) is always asked, autosave or not:
			// answering it for the player saved the Hall portal selected at Esc as the return point
			// (actor 3 var67), so a load started at that portal instead of the last level's (user 2026-11-15).
			if(session->autosave.value_or(false) && session->slot && hall_question)
			{
				if(session->automatic_actor != actor) session->automatic_saved = false;
				session->automatic_actor = actor;
				if(hall_question) vm.set_variable(actor, 7, value::integer(1));
				return true;
			}
			// Ours: "The game has been loaded successfully / press Enter" (0x184, Menu behaviour 15) is
			// skipped; its Enter is pressed for the player on the next check (user, 2026-11-25).
			if(id == 0x184 && level == "Menu")
			{
				session->loaded_actor = actor;
				session->loaded_behaviour = current_behaviour(actor);
				return true;
			}
			if(id == 0x183)
			{
				if(session->automatic_actor == actor) { session->automatic_saved = true; return true; }
				if((session->question || session->explaining) && session->question_actor == actor) return true; // still replaced by our screens
				if(session->first_save)
				{
					session->first_save = false;
					if(!session->autosave)
					{
						// Ours: the autosave question takes the place of the original "saved
						// successfully, press Enter" text; one Enter answers it and goes on.
						session->question = true; session->question_actor = actor; session->choice = false;
						return true;
					}
				}
			}
			return false;
		};
		// The Menu's cursor (var53/54), which our questions steer to their answers, back on the selected
		// entry as the script places it itself (var53/54 := var15/var16[var17]).
		auto restore_menu_cursor = [&vm](std::uint32_t actor) {
			auto& m = vm.memory();
			const int selected = vm.get_variable(actor, 17).as_int();
			auto element = [&](unsigned variable) -> std::optional<std::int32_t> {
				const auto array = vm.get_variable(actor, variable);
				if(array.type != value_type::buffer || !m.contains(array.word(), 8) || selected < 0 || selected >= m.u8(array.word() + 4))
					return std::nullopt;
				return std::int32_t(m.u32(array.word() + 8 + unsigned(selected) * 4));
			};
			if(auto x = element(15), y = element(16); x && y)
			{
				vm.set_variable(actor, 53, value::integer(*x));
				vm.set_variable(actor, 54, value::integer(*y));
			}
		};
		vm.on_input_condition = [=, &vm](std::uint32_t actor, unsigned condition, std::uint32_t action) -> std::optional<bool> {
			if(level == "Menu" && !vm.paused() && !session->confirmation && actor == tree.node(6).at.address() && vm.get_variable(actor, 55).as_int() == 0)
			{
				auto& m = vm.memory();
				const auto mind = m.u32(m.u32(m.u32(actor + 4) + 0xC));
				session->menu_behaviour = current_behaviour(actor);
				session->menu_reflex = mind && m.u32(mind + 8) ? m.u32(m.u32(mind + 8) + 8) : 0;
			}
			if(level == "Menu" && actor == tree.node(6).at.address() && condition == 45 && action == confirm_action && menu_name_screen(vm,actor)) {
				const int row = vm.get_variable(actor,17).as_int();
				if(row >= 0 && row < int(screen_text::slot_count)) {
					const auto& text = vm.screen_text().at(std::size_t(row)).text;
					if(save_name(text).empty()) return false;
				}
			}
			if(session->confirmation && actor == session->confirmation_actor) {
				if(session->confirmation_kind == 8 && session->confirmation_answer.has_value()) {
					if(session->confirmation_cancelled && !vm.paused() && vm.get_variable(actor, 55).as_int() == 5
						&& session->menu_behaviour && session->menu_reflex) {
						// Cancel on the in-game menu's Abandon (Esc in the Hall): the script's No branch for
						// this question redraws the list but never leaves the question's behaviour and reflex,
						// so its arrows went on toggling (and reprinting) the hidden question (user,
						// 2026-12-06). Put the menu back as it was before Abandon instead.
						auto& m = vm.memory();
						const auto mind = m.u32(m.u32(m.u32(actor + 4) + 0xC));
						if(const auto normal = m.u32(mind + 4)) vm.change_behaviour(normal, session->menu_behaviour, false);
						if(const auto reflex = m.u32(mind + 8)) vm.change_behaviour(reflex, session->menu_reflex, false);
						vm.set_variable(actor, 55, value::integer(0));
						vm.set_variable(actor, 41, value::integer(0));
						vm.screen_text().remove(9); // the question's own text
						restore_menu_cursor(actor);
						session->confirmation_cancelled = false;
						session->confirmation = false;
						session->confirmation_answer.reset();
						return false;
					}
					if(session->confirmation_cancelled) {
						// Cancel: answer the pause menu's own question with No (stay in the game).
						session->confirmation_cancelled = false;
						session->confirmation_kind = 9;
						session->confirmation_answer = false;
						return false;
					}
					const bool save = *session->confirmation_answer;
					session->confirmation_answer.reset();
					// Menu's save-before-quit script updates the slot's completion first.
					std::vector<std::uint32_t> fix_actors;
					for(const auto& placed : header.placements) fix_actors.push_back(placed.super_object.address());
					const auto words = vm.story_words(fix_actors);
					const auto old_completion = session->completion;
					if(save && !words.empty()) {
						unsigned count = 0;
						for(unsigned bit = 1; bit <= 1400; ++bit)
							if((bit <= 800 || bit == 1014 || bit >= 1201) && (bit - 1) / 32 < words.size())
								count += (words[(bit - 1) / 32] >> ((bit - 1) % 32)) & 1u;
						session->completion = std::min(count, 1000u);
					}
					// Yes (saved) or No: abandon at once, no second "abandon the game?" (kind 9 answers the
					// script's question with Yes on the next check).
					if(!save || save_game(90, session->slot, actor)) {
						session->confirmation_kind = 9;
						session->confirmation_answer = true;
					} else session->completion = old_completion;
					return false;
				}
				if(!session->confirmation_submitted && condition == 45 && action == confirm_action && session->confirmation_answer.has_value()) {
					if((session->confirmation_kind == 5 || session->confirmation_kind == 7 || session->confirmation_kind == 9) && *session->confirmation_answer) {
						session->slot = 0; session->settings_slot = 0; session->autosave.reset();
						session->levels.clear();
					}
					vm.set_variable(actor, unsigned(session->confirmation_variable), value::integer(*session->confirmation_answer));
					session->confirmation_submitted = true;
					// Close it two ticks on even if the script stays in its behaviour (Cancel in the Hall's
					// in-game menu left it open, eating every key: user, 2026-12-06). Not at once, so the
					// Enter that answered isn't read again as a fresh press.
					if(session->confirmation_kind == 9 && !*session->confirmation_answer) session->confirmation_close_in = 2; // a No that stays put; after Yes it stays up until the script moves on (no flash of the old list)
					if(session->confirmation_kind == 9 && !*session->confirmation_answer && !vm.paused())
						restore_menu_cursor(actor);
					return true;
				}
				return false;
			}
			if((session->question || session->explaining) && actor == session->question_actor) return false;
			if(session->loaded_actor == actor && condition == 45 && action == confirm_action
				&& current_behaviour(actor) != session->loaded_behaviour) // once behaviour 15 waits
			{
				session->loaded_actor = 0;
				return true;
			}
			if(session->automatic_actor == actor && condition == 45 && action == confirm_action)
			{
				if(session->automatic_saved) session->automatic_actor = 0;
				return true;
			}
			return std::nullopt;
		};
		// 90/93: original script save operations.
		for(unsigned index : {90u, 93u})
			vm.on_function(index, [=](call& c, value& out) {
				value arg; c.args = c.vm.eval(c.self, c.args, arg);
				// A list position: one in the list rewrites that save, one past it (New Game passes
				// count + 1) makes a new save, in the lowest free slot (0x410A00 pushes it at the head).
				const int position = arg.as_int();
				unsigned slot = position ? slot_at(root, position) : 0;
				// Position 0: the active save. A session without one (--level) gets a new slot, never
				// somebody's slot 1.
				if(!position) slot = session->slot ? session->slot : free_slot(root);
				else if(!slot) slot = free_slot(root);
				out = value::integer(save_game(index, slot, c.self) ? 1 : 0);
				return c.args;
			});
		// 91: 0x47D830 case 0x5B. Load a slot: 0x410F20 copies it to the working slot, 0x410410
		// reads its General.sav into memory, and the level files apply at the next level change.
		// A slot of 0 does nothing and fails.
		auto load_position = [=, &vm, tree = shared_tree](int position) -> bool {
			// A list position (0x410F20 maps it through 0x4081D0).
			const unsigned slot = slot_at(root, position);
			if(slot < 1 || slot > max_save_slots) return false;
			try
			{
				auto folder = save_slot_folder(root, slot);
				auto general_path = find_case_insensitive(folder, "General.sav");
				if(!general_path) return false;
				save_file general(*general_path);
				if(general.bytes.size() != registry.general_size) return false;
				std::map<std::string, std::vector<std::byte>> levels;
				for(const auto& file : std::filesystem::directory_iterator(folder))
				{
					auto name = file.path().filename().string();
					if(name.size() <= 6 || !ends_with_lower(name, "_0.sav")) continue;
					save_file level_save(file.path());
					levels[name.substr(0, name.size() - 6)] = level_save.bytes; // each level checks its own size
				}
				apply_save_entries(vm, *tree, registry.general, general.bytes, registry.general_size);
				// Card #238: if slot.txt names a Hall-reachable level (e.g. a mid-level save made
				// before save-time var67 tracking), select its Hall of Doors portal in global var67
				// before Menu beh 15 / Pause beh 13 calls procedure_343(var67, 99); procedure_87("mapmonde").
				if(global_controller)
				{
					const auto saved_level = save_slot_level(root, slot);
					if(!saved_level.empty())
					{
						const auto story = vm.story_words(std::span{&global_controller, 1});
						if(auto portal = hall_portal_for_level(saved_level, story))
							vm.set_variable(global_controller, 67, value::integer(*portal));
					}
				}
				session->slot = slot;
				settings();
				session->levels = std::move(levels);
				session->loaded = true;
				session->new_game = false;
				std::tie(session->name, session->completion) = slot_info(root, slot);
				session->error.clear();
				return true;
			}
			catch(const std::exception& e) { session->error = e.what(); return false; }
		};
		vm.load_save_position = load_position;
		vm.on_function(91, [=](call& c, value& out) {
			value arg;
			c.args = c.vm.eval(c.self, c.args, arg);
			out = value::integer(load_position(arg.as_int()) ? 1 : 0);
			return c.args;
		});
		// 92 (0x47D830 case 0x5C -> 0x410FF0/0x4083D0): delete a slot.
		vm.on_function(92, [=](call& c, value& out) {
			value arg; c.args = c.vm.eval(c.self, c.args, arg);
			// The Menu computes the slot as (row + 1) + page * 5, which can arrive as a real: read the
			// value, not the raw word (a real 1.0 read as bits named slot 1065353216, "does not exist",
			// user 2026-11-25). 0 still means the first slot.
			// A list position (0x410FF0 maps it through 0x4081D0; the Delete lists start at position 2,
			// so the newest save is never offered). 0 means the first.
			int asked = arg.as_int();
			if(asked >= 2 && on_delete_list(c.vm, c.self, menu)) asked--; // ours: every save is on the list
			const unsigned slot = asked < 0 ? 0 : slot_at(root, asked ? asked : 1); // a negative argument names nothing
			out = value::integer(0);
			if(slot < 1 || slot > max_save_slots) return c.args;
			try
			{
				namespace fs = std::filesystem;
				auto protected_folder = game_folder;
				if(protected_folder.filename() == "Data" || protected_folder.filename() == "data") protected_folder = protected_folder.parent_path();
				if(inside(root, protected_folder)) throw format_error("save destination must be outside the game folder");
				auto path = [&](unsigned n) { return root / ("Slot" + std::to_string(n)); };
				auto check = [&](const fs::path& p) {
					if(!inside(p, root) || inside(p, protected_folder)) throw format_error("save path leaves the save root");
				};
				auto dest = path(slot);
				check(dest);
				const forget_order_on_exit forget_after;
				if(!fs::exists(general_of(dest)))
					throw format_error(std::format("save slot {} does not exist (delete argument type {}, word 0x{:08X}, row var17 {}, page var31 {})",
						slot, unsigned(arg.type), arg.word(), c.vm.get_variable(c.self, 17).as_int(), c.vm.get_variable(c.self, 31).as_float()));
				unsigned last = slot;
				for(unsigned i = slot + 1; i <= max_save_slots; ++i)
				{
					auto candidate = path(i); check(candidate);
					if(fs::exists(general_of(candidate))) last = i;
				}
				auto source = path(last);
				auto old_setting = autosave_file(root, slot), new_setting = autosave_file(root, last);
				check(old_setting); check(new_setting);
				auto stage = root / (".Slot-delete-" + std::to_string(std::random_device{}()));
				if(!fs::create_directory(stage)) throw format_error("cannot stage slot deletion");
				std::vector<std::pair<fs::path, fs::path>> moves;
				auto move = [&](const fs::path& from, const fs::path& to) {
					fs::rename(from, to); moves.emplace_back(from, to);
				};
				try
				{
					move(dest, stage / "slot");
					if(fs::exists(old_setting)) move(old_setting, stage / "autosave");
					if(last != slot)
					{
						move(source, dest);
						if(fs::exists(new_setting)) move(new_setting, old_setting);
					}
				}
				catch(...)
				{
					for(auto it = moves.rbegin(); it != moves.rend(); ++it)
					{
						std::error_code rollback_error;
						fs::rename(it->second, it->first, rollback_error);
					}
					std::error_code ignored; fs::remove(stage, ignored);
					throw;
				}
				std::error_code ignored; fs::remove_all(stage, ignored);
				if(session->slot == slot) { session->slot = 0; session->autosave.reset(); session->settings_slot = 0; }
				else if(session->slot == last && last != slot) { session->slot = slot; if(session->settings_slot == last) session->settings_slot = slot; }
				out = value::integer(1);
				std::fprintf(stderr, "Deleted slot %u\n", slot);
			}
			catch(const std::exception& e)
			{
				session->error = e.what();
				std::fprintf(stderr, "Delete of slot %u failed: %s\n", slot, e.what());
			}
			return c.args;
		});
		// 258 (0x47ABF0 -> 0x404E20): the save at a list position (walked along 0x4A706C) is
		// occupied when its name isn't blank. Read as a value, as 92 does: the Menu's positions can
		// arrive as reals here.
		vm.on_function(258, [=](call& c, value& out) {
			value arg; c.args = c.vm.eval(c.self, c.args, arg);
			const int position = arg.as_int();
			const unsigned slot = position >= 1 ? slot_at(root, position) : 0;
			bool occupied = false;
			if(slot >= 1 && slot <= max_save_slots)
			{
				std::error_code error;
				if(std::filesystem::exists(general_of(root / ("Slot" + std::to_string(slot))), error))
				{
					std::string name = "RAY";
					std::ifstream metadata(root / ("Slot" + std::to_string(slot)) / "slot.txt");
					if(metadata) std::getline(metadata, name);
					occupied = !name.empty() && name.front() != ' ';
				}
			}
			out = value::integer(occupied ? 1 : 0); return c.args;
		});
		// 94 (case 0x5E): the active save's list position (0x500244), 0 without one.
		vm.on_function(94, [=](call& c, value& out) {
			out = value::integer(session->slot ? position_of(root, session->slot) : 0);
			return c.args;
		});
		// 95: 0x47D730 skips leading formatting and returns a colliding slot
		// (excluding the third argument), or zero. Ours compares the whole label.
		vm.on_function(95, [=](call& c, value& out) {
			value text, unused, excluded;
			c.args = c.vm.eval(c.self, c.args, text);
			c.args = c.vm.eval(c.self, c.args, unused);
			c.args = c.vm.eval(c.self, c.args, excluded);
			session->confirmation_name = save_name(resolve_dialog_value(c.vm, text).value_or("RAY"));
			const auto name_key = [](std::string_view name) {
				auto normalized = filter_menu_name(menu_name_utf8(name));
				return normalized.size() == name.size() ? normalized : std::string(name);
			};
			const auto candidate = name_key(session->confirmation_name);
			out = value::integer(0);
			// Positions in, position out: the excluded one and the colliding one.
			const auto order = save_order(root);
			for(std::size_t i = 0; i < order.size(); ++i)
				if(int(i) + 1 != excluded.as_int() && name_key(slot_info(root, order[i]).first) == candidate)
					out = value::integer(int(i) + 1);
			return c.args;
		});
		// 431: 0x4702A0. Slot label and completion count (0..1000).
		vm.on_procedure(431, [=](call& c) {
			value slot, text, completion;
			c.args = c.vm.eval(c.self, c.args, slot);
			c.args = c.vm.eval(c.self, c.args, text);
			c.args = c.vm.eval(c.self, c.args, completion);
			*pending_label = std::pair{save_name(resolve_dialog_value(c.vm, text).value_or("RAY")),
				unsigned(std::clamp(completion.as_int(), 0, 1000))};
			return c.args;
		});
		// 265 (0x47AD30): how many saves there are; on the Delete list one more (ours, see
		// on_delete_list), so its rows reach the oldest save.
		vm.on_function(265, [=](call& c, value& out) {
			value unused; c.args = c.vm.eval(c.self, c.args, unused);
			// The same saves the Load/Delete rows read (save_order), not every Slot* folder.
			std::int32_t n = c.vm.save_folder.empty() ? 0 : std::int32_t(save_order(c.vm.save_folder).size());
			if(n > 0 && on_delete_list(c.vm, c.self, menu)) n++;
			out = value::integer(n);
			return c.args;
		});
		// 215..217: 0x478E10. Text returned via a fixed-size per-query buffer.
		// One buffer each, so a script that uses two of them in one expression gets both texts.
		for(unsigned index : {215u, 216u, 217u})
			vm.on_function(index, [=, buffer = vm.memory().allocate(32)](call& c, value& out) {
				value arg; c.args = c.vm.eval(c.self, c.args, arg);
				// A list position; 0 is the active save. Past the end of the list the text stays empty
				// (it used to fall back to "RAY", a phantom save on the Delete list's extra page).
				int position = arg.as_int();
				const bool deleting = position >= 2 && on_delete_list(c.vm, c.self, menu);
				if(deleting) position--; // ours: every save is on the list
				unsigned slot = position ? slot_at(root, position) : (session->slot ? session->slot : 1);
				std::string text;
				if(slot && slot <= max_save_slots)
				{
					auto [name, completion] = slot_info(root, slot);
					if(index == 216) text = deleting && position == 1 ? "/o400:" + name : name; // the newest, in yellow
					else if(index == 217)
					{
						// 0x478E10 case 0xD9: a space, then the completion with one decimal.
						text = std::format(" {:02}.{}", completion / 10, completion % 10);
					}
					else
					{
						// 0x410DB0: local modification date of General.sav, at most 11 bytes.
						std::error_code error;
						auto time = std::filesystem::last_write_time(general_of(root / ("Slot" + std::to_string(slot))), error);
						if(!error)
						{
							auto system_time = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
								time - std::filesystem::file_time_type::clock::now() + std::chrono::system_clock::now());
							auto seconds = std::chrono::system_clock::to_time_t(system_time);
							std::tm local{};
#ifdef _WIN32
							localtime_s(&local, &seconds);
#else
							localtime_r(&seconds, &local);
#endif
							// The exe's "%02i;%02i %i=%02i": the menu font draws ';' as a slash and '=' as a
							// colon (a real '/' starts a text code and ate "/11 23:", leaving "2149").
							// Ours: a save from another year also shows the year, "03/05/25 18:12"
							// (docs/IMPROVEMENTS.md; user, 2026-11-21).
							const auto now_seconds = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
							std::tm today{};
#ifdef _WIN32
							localtime_s(&today, &now_seconds);
#else
							localtime_r(&now_seconds, &today);
#endif
							if(local.tm_year == today.tm_year)
								text = std::format("{:02};{:02} {}={:02}", local.tm_mday, local.tm_mon + 1, local.tm_hour, local.tm_min);
							else
								text = std::format("{:02};{:02};{:02} {}={:02}", local.tm_mday, local.tm_mon + 1, local.tm_year % 100, local.tm_hour, local.tm_min);
						}
					}
				}
				auto target = c.vm.memory().span(buffer, 32);
				std::ranges::fill(target, std::byte{});
				if(text.size() > 31) text.resize(31); // keep the terminating zero
				std::copy(text.begin(), text.end(), reinterpret_cast<char*>(target.data()));
				out = value::of(value_type::text, buffer);
				return c.args;
			});
	}
}
