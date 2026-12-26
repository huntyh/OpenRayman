#include <cwctype>
#include <charconv>
#include <openrayman/game/saves.h>
#include <openrayman/save_file.h>
#include <openrayman/binary_reader.h>
// ortool: inspects and exports Rayman 2 data, mainly for checking that the readers work.

#include <openrayman/actor.h>
#include <openrayman/animation.h>
#include <openrayman/apm_audio.h>
#include <openrayman/bnm_bank.h>
#include <openrayman/brain.h>
#include <openrayman/game/animation_player.h>
#include <openrayman/game/first_visit.h>
#include <openrayman/game/gameplay_fixes.h>
#include <openrayman/game/handlers.h>
#include <openrayman/game/dialog.h>
#include <openrayman/game/input.h>
#include <openrayman/game/interpreter.h>
#include <openrayman/game/live_memory.h>
#include <openrayman/game/menu.h>
#include <openrayman/game/sound_slots.h>
#include <openrayman/game/visibility.h>
#include <openrayman/cnt_archive.h>
#include <openrayman/dsb_script.h>
#include <openrayman/file.h>
#include <openrayman/game_data.h>
#include <openrayman/geometry.h>
#include <openrayman/gf_texture.h>
#include <openrayman/input.h>
#include <openrayman/memory_image.h>
#include <openrayman/level_header.h>
#include <openrayman/light.h>
#include <openrayman/pointer_stream.h>
#include <openrayman/scene.h>
#include <openrayman/texture_table.h>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cctype>
#include <cstring>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <format>
#include <random>
#include <optional>
#include <set>
#include <fstream>
#include <iostream>
#include <map>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace openrayman;

static void usage()
{
	std::cout <<
		"usage: ortool <command> [arguments]\n"
		"\n"
		"  mksave <level> <slot> [--story-bits a,b,...]  Create a mock save\n"
		"  save <slot>                       Decode a slot (OPENRAYMAN_GAME_DIR); optional: save <folder> <slot>\n"
		"  info <game folder>                  Summarize a Rayman 2 installation\n"
		"  dsb <file.dsb>                      Print the contents of a DSB script\n"
		"  cnt <file.cnt>                      List the files in a CNT archive\n"
		"  textures <game folder> <out folder> Export every texture as PNG\n"
		"  music <game folder> <out folder>    Export every APM music file as WAV\n"
		"  bank <game folder> <bank|all> [out folder]\n"
		"                                      List a BNM sound bank's events and resources; with an\n"
		"                                      output folder, export its embedded samples as WAV\n"
		"  sound <game folder> <id>            Resolve a sound id (bank << 16 | event) to what it plays\n"
		"  level <game folder> <level|all>     Load a level's memory and check its pointers\n"
		"  gpt <game folder> <level>           List the pointers in Fix.gpt and a level's GPT\n"
		"  obj <game folder> <level> <out>     Export a level's static geometry as OBJ with textures\n"
		"  scene <game folder> <level>         Print a level's super object tree\n"
		"  lights <game folder> <level> [x,y,z] Sectors (box, light kinds), every static light, each actor's sector;\n"
		"                                      with a point: the static vertices near it and their light\n"
		"  brain <game folder> <level|all> [node | block+offset]\n"
		"                                      Actors' AI models and script statistics; with a node\n"
		"                                      or an actor address, its scripts as text\n"
		"  run <game folder> <level> <ticks> [node] [keys]\n"
		"                                      Run the scripts for that many 60 Hz ticks: state and\n"
		"                                      behaviour changes, missing handlers; with a node, its trace;\n"
		"                                      keys held as Up:60-200,A:100-110 (ticks)\n"
		"                                      ORTOOL_VISIBILITY=1 uses the 4:3 game-camera frustum\n"
		"                                      ORTOOL_RESTART=<tick>[:<mode>][,...] forces a restart at those ticks (mode 2 = 0-HP full reset, 4 = checkpoint)\n"
		"  camrun <game folder> <level> <ticks> <keys>\n"
		"                                      The same run, with the camera actor's block, solve numbers,\n"
		"                                      aim point, Rayman's axes and the resulting view every tick\n"
		"  collide <game folder> <level|all>   Collision data: collide set slots, element types, surface flags\n"
		"  input <game folder> <level>         Input actions and the keys each one tests\n"
		"  peek <game folder> <level> <block> <hex offset> <words>\n"
		"                                      Print memory words, e.g. peek ... Learn_10 05/02 300 16\n"
		"  mesh <game folder> <level> <block> <hex offset>\n"
		"                                      What a physical object shows: elements, sprites, materials\n"
		"  motion <game folder> <level>       For each actor: its animation and how far its parts move\n"
		"  colours <game folder>              Count actors with saved vertex colours in all levels\n"
		"  states <game folder> <level> <node>\n"
		"                                      The states of an actor's family and their animations\n"
		"  anim <game folder> <level> <index> <frame>|events\n"
		"                                      Print the objects an animation shows at a frame\n"
		"  refs <game folder> <level> <block> <hex offset>\n"
		"                                      List the pointers that lead to a place in memory\n"
		"\n"
		"<game folder> is the install folder (e.g. \"C:\\GOG Games\\Rayman 2\") or its Data folder.\n";
}

static game_data require_game(const fs::path& folder)
{
	auto game = game_data::locate(folder);
	if(!game)
		throw std::runtime_error("no Game.dsb found in " + folder.string() + " or its Data folder");
	return std::move(*game);
}

static void write_wav(const fs::path& path, const std::vector<std::int16_t>& pcm, std::uint16_t channels, std::uint32_t rate)
{
	std::ofstream out(path, std::ios::binary);
	auto u32 = [&](std::uint32_t v) { out.write(reinterpret_cast<const char*>(&v), 4); };
	auto u16 = [&](std::uint16_t v) { out.write(reinterpret_cast<const char*>(&v), 2); };

	std::uint32_t data_size = static_cast<std::uint32_t>(pcm.size() * 2);
	out.write("RIFF", 4); u32(36 + data_size); out.write("WAVE", 4);
	out.write("fmt ", 4); u32(16); u16(1); u16(channels); u32(rate); u32(rate * channels * 2); u16(static_cast<std::uint16_t>(channels * 2)); u16(16);
	out.write("data", 4); u32(data_size);
	out.write(reinterpret_cast<const char*>(pcm.data()), data_size);
	if(!out)
		throw std::runtime_error("could not write " + path.string());
}

static int cmd_info(const fs::path& folder)
{
	game_data game = require_game(folder);
	const dsb_script& dsb = game.game_dsb();

	std::cout << "Data folder: " << game.data_dir().string() << "\n\n";

	std::cout << "Directories:\n";
	for(const auto& [role, path] : dsb.directories)
		std::cout << "  " << role << " = " << path << (game.directory(role) ? "" : "  (not on disk, unused by the PC version)") << "\n";

	std::cout << "\nTexture archives:\n";
	for(const fs::path& path : game.texture_archives())
		std::cout << "  " << path.filename().string() << ": " << cnt_archive(path).entries().size() << " textures\n";

	std::cout << "\nLevels (" << dsb.levels.size() << "), first is " << (dsb.levels.empty() ? "none" : dsb.levels.front()) << ":\n";
	auto levels_dir = game.directory("levels");
	int missing = 0;
	for(const std::string& level : dsb.levels)
	{
		bool found = levels_dir && find_case_insensitive(*levels_dir, level + "/" + level + ".sna");
		missing += !found;
		std::cout << "  " << level << (found ? "" : "  (missing!)") << "\n";
	}

	std::cout << "\nMusic files: " << game.music_files().size() << "\n";
	std::cout << (missing ? "\nSome levels are missing.\n" : "\nEverything listed in Game.dsb was found.\n");
	return missing ? EXIT_FAILURE : EXIT_SUCCESS;
}

static int cmd_dsb(const fs::path& file)
{
	dsb_script dsb = parse_dsb(read_file(file));
	std::cout << "Memory pools: " << dsb.memory.size() << "\n";
	for(const auto& [role, path] : dsb.directories)
		std::cout << "Directory " << role << " = " << path << "\n";
	for(const auto& archive : dsb.texture_archives)
		std::cout << "Texture archive " << archive << "\n";
	for(const auto& level : dsb.levels)
		std::cout << "Level " << level << "\n";
	for(const auto& v : dsb.vignettes)
	{
		std::cout << "Vignette";
		for(const auto& image : v.images)
			std::cout << " " << image;
		std::cout << "\n";
	}
	if(!dsb.sound_banks.empty())
	{
		std::cout << "Sound banks:";
		for(auto bank : dsb.sound_banks)
			std::cout << " " << bank;
		std::cout << "\n";
	}
	return EXIT_SUCCESS;
}

static int cmd_cnt(const fs::path& file)
{
	cnt_archive archive(file);
	for(const cnt_entry& entry : archive.entries())
		std::cout << entry.path << "  (" << entry.size << " bytes)\n";
	std::cout << archive.entries().size() << " files\n";
	return EXIT_SUCCESS;
}

static int cmd_textures(const fs::path& folder, const fs::path& out)
{
	game_data game = require_game(folder);
	int exported = 0, failed = 0;
	for(const fs::path& archive_path : game.texture_archives())
	{
		cnt_archive archive(archive_path);
		fs::path archive_out = out / archive_path.stem();
		for(const cnt_entry& entry : archive.entries())
		{
			try
			{
				gf_texture texture = decode_gf(archive.read(entry));
				fs::path target = archive_out / fs::path(entry.path).replace_extension(".png");
				fs::create_directories(target.parent_path());
				if(!stbi_write_png(target.string().c_str(), static_cast<int>(texture.width), static_cast<int>(texture.height),
						4, texture.rgba.data(), static_cast<int>(texture.width * 4)))
					throw std::runtime_error("could not write PNG");
				exported++;
			}
			catch(const std::exception& e)
			{
				std::cerr << "FAILED " << archive_path.filename().string() << ":" << entry.path << ": " << e.what() << "\n";
				failed++;
			}
		}
		std::cout << archive_path.filename().string() << " done\n";
	}
	std::cout << exported << " textures exported to " << out.string() << ", " << failed << " failed\n";
	return failed ? EXIT_FAILURE : EXIT_SUCCESS;
}

static int cmd_music(const fs::path& folder, const fs::path& out)
{
	game_data game = require_game(folder);
	fs::create_directories(out);
	int exported = 0, failed = 0;
	for(const fs::path& file : game.music_files())
	{
		try
		{
			apm_decoder decoder(read_file(file));
			write_wav(out / file.filename().replace_extension(".wav"), decoder.decode_all(), decoder.channels(), decoder.sample_rate());
			exported++;
		}
		catch(const std::exception& e)
		{
			std::cerr << "FAILED " << file.filename().string() << ": " << e.what() << "\n";
			failed++;
		}
	}
	std::cout << exported << " music files exported to " << out.string() << ", " << failed << " failed\n";
	return failed ? EXIT_FAILURE : EXIT_SUCCESS;
}

// Resolves a sound id the way the game does: bank << 16 | index, then the event's resource.
// Used by the `sound` command, which answers "what does this id play?".
static std::string describe_sound(const game_data& game, std::uint32_t id)
{
	bnm_id parts = bnm_id::of(id);
	auto path = game.sound_bank(parts.bank);
	if(!path)
		return std::format("bank {} is not present", parts.bank);

	bnm_bank bank = bnm_bank::load(*path);
	const bnm_event* event = bank.event(parts.index);
	if(!event)
		return std::format("bank {} has no event {}", parts.bank, parts.index);

	if(!event->plays())
		return std::format("bank {} event {}: type {} (not a play)", parts.bank, parts.index, event->type);

	bnm_id target = bnm_id::of(event->target);
	if(target.bank == parts.bank)
	{
		if(const bnm_resource* resource = bank.resource(target.index))
			return std::format("bank {} event {} -> resource {} type {} {}",
				parts.bank, parts.index, target.index, resource->type, resource->name);
	}

	auto target_path = game.sound_bank(target.bank);
	if(!target_path)
		return std::format("bank {} event {} -> bank {} resource {} (bank missing)", parts.bank, parts.index, target.bank, target.index);

	bnm_bank target_bank = bnm_bank::load(*target_path);
	const bnm_resource* resource = target_bank.resource(target.index);
	if(!resource)
		return std::format("bank {} event {} -> bank {} resource {} (out of range)", parts.bank, parts.index, target.bank, target.index);
	return std::format("bank {} event {} -> bank {} resource {} type {} {}",
		parts.bank, parts.index, target.bank, target.index, resource->type, resource->name);
}

// bank <game folder> <bank|all>               summarize one bank or every bank
// bank <game folder> <bank> <out folder>      export that bank's embedded samples as WAV
static int cmd_bank(const fs::path& folder, const std::string& which, const std::optional<fs::path>& out)
{
	game_data game = require_game(folder);
	auto banks = game.sound_banks();
	if(banks.empty())
		throw std::runtime_error("no BNM banks found in the sound directory");

	std::vector<std::uint32_t> ids;
	if(which == "all")
	{
		for(const auto& [id, path] : banks)
			ids.push_back(id);
	}
	else
	{
		std::uint32_t id = static_cast<std::uint32_t>(std::stoul(which));
		if(!banks.contains(id))
			throw std::runtime_error(std::format("bank {} is not present", id));
		ids.push_back(id);
	}

	std::ofstream sink;
	if(out)
	{
		fs::create_directories(*out);
		sink.open(*out / "format.txt");
	}

	int failed = 0, exported = 0;
	for(std::uint32_t id : ids)
	{
		try
		{
			bnm_bank bank = bnm_bank::load(banks.at(id));
			const bnm_header& header = bank.header();

			std::ostream& o = out ? sink : std::cout;
			o << std::format("bank {}  {} events, {} resources, {} bytes of samples\n", id,
				header.event_count, header.resource_count, bank.pcm().size());

			// The sound ids the scripts and animations can use: the events.
			for(std::uint32_t i = 0; i < bank.events().size(); i++)
			{
				const bnm_event& event = bank.events()[i];
				const char* kind = event.plays() ? "play" : event.type == bnm_event_type::stop ? "stop" : "other";
				std::string target;
				if(event.plays())
				{
					bnm_id t = bnm_id::of(event.target);
					target = t.bank == id ? std::format("resource {}", t.index)
						: std::format("bank {} resource {}", t.bank, t.index);
					if(t.bank == id)
					{
						if(const bnm_resource* r = bank.resource(t.index))
							target += std::format(" type {}", r->type);
					}
					if(event.pitch)
						target += std::format(", pitch +-{}", double(event.pitch) / 0x10000);
				}
				o << std::format("  event {:>3}  id 0x{:08X}  {:<5}  {}\n", i, bnm_id{ id, i }.value(), kind, target);
			}

			for(std::uint32_t i = 0; i < bank.resources().size(); i++)
			{
				const bnm_resource& r = bank.resources()[i];
				std::string kind;
				switch(r.type)
				{
					case bnm_resource_type::sample:
						kind = bnm_bank::is_external(r) ? std::format("sample, external {}", r.name)
							: std::format("sample, {} bytes at 0x{:X}  {} ch {} bit {} Hz  {}",
								r.size, r.offset, r.channels(), r.bits(), r.rate, r.name);
						break;
					case bnm_resource_type::theme:
						kind = std::format("theme, {} segments{}", r.theme_count,
							r.group4_count == 0xFFFFFFFF ? "" : std::format(", tail 0x{:08X}", bank.theme_tail(r)));
						break;
					default:
						kind = std::format("type {}, {} entries", r.type, bnm_bank::entry_count(r));
						break;
				}
				o << std::format("  resource {:>3}  vol {:>3}  {}\n", i, r.volume, kind);
			}

			if(!out)
				continue;

			// Export the embedded samples. The payload is headerless 16-bit PCM.
			for(std::uint32_t i = 0; i < bank.resources().size(); i++)
			{
				const bnm_resource& r = bank.resources()[i];
				if(r.type != bnm_resource_type::sample || bnm_bank::is_external(r))
					continue;
				auto payload = bank.sample(r);
				std::vector<std::int16_t> samples(payload.size() / 2);
				if(!samples.empty())
					std::memcpy(samples.data(), payload.data(), samples.size() * 2);
				// Prefix the resource index: a bank can hold several different samples under
				// names that differ only in case (Bnk_0 has both ELECTRAY.WAV and Electray.wav),
				// which would overwrite each other on a case-insensitive filesystem.
				std::string name = r.name.empty() ? "unnamed" : r.name;
				write_wav(*out / fs::path(std::format("{:03}_{}", i, name)).replace_extension(".wav"), samples, r.channels(), r.rate);
				exported++;
			}
		}
		catch(const std::exception& e)
		{
			std::cerr << "FAILED bank " << id << ": " << e.what() << "\n";
			failed++;
		}
	}

	if(out)
		std::cout << exported << " samples exported to " << out->string() << ", " << failed << " failed\n";
	return failed ? EXIT_FAILURE : EXIT_SUCCESS;
}

static int cmd_level(const fs::path& folder, const std::string& name)
{
	game_data game = require_game(folder);
	std::vector<std::string> levels = name == "all" ? game.game_dsb().levels : std::vector<std::string>{ name };

	int failed = 0;
	for(const std::string& level : levels)
	{
		try
		{
			level_files files = load_level_files(game, level);
			const memory_image& image = files.memory;
			memory_image::statistics stats = image.check();
			level_header header = read_level_header(files);
			scene tree(image, header);
			std::vector<placed_geometry> static_geo = static_geometry(image, tree);
			std::vector<texture_info> fix_textures = read_texture_table(files, false);
			std::vector<texture_info> level_textures = read_texture_table(files, true);

			if(levels.size() == 1)
			{
				for(const sna_block* block : image.blocks())
					std::cout << "  block " << block->id.to_string() << std::format("  0x{:08X}  {:>9} bytes\n", block->base, block->data.size());
				std::cout << std::format("  {} Fix actors, {} placed in this level\n", header.fix_actors.size(), header.placements.size());
				for(const fix_actor_placement& p : header.placements)
					std::cout << std::format("    actor at {} +0x{:X}: position {} {} {}\n", p.actor.block->id.to_string(), p.actor.offset,
						p.matrix.position[0], p.matrix.position[1], p.matrix.position[2]);
				std::cout << std::format("  {} always actors\n", header.always_actors.size());
				for(const memory_location& a : header.always_actors)
				{
					auto standard = image.follow(a + 4);
					std::cout << std::format("    always actor at {} +0x{:X}: id 0x{:X}\n", a.block->id.to_string(), a.offset,
						standard ? image.read_u32(*standard + 8) : 0);
				}
				for(const texture_info& t : level_textures)
					std::cout << std::format("  texture {:>4}  {} +0x{:06X}  {:>4}x{:<4}  {:08X} {:02X}  {}\n", t.slot, t.at.block->id.to_string(), t.at.offset, t.width, t.height, t.flags, t.tiling, t.name);
				for(const texture_info& t : fix_textures)
					std::cout << std::format("  fix texture {:>4}  {} +0x{:06X}  {:>4}x{:<4}  {:08X} {:02X}  {}\n", t.slot, t.at.block->id.to_string(), t.at.offset, t.width, t.height, t.flags, t.tiling, t.name);
			}
			std::cout << std::format("{:<10} {:>7} pointers: {} to data, {} to runtime memory, {} dangling\n",
				level, stats.pointers, stats.into_data, stats.into_runtime, stats.dangling);
			std::cout << std::format("{:<10} scene: {} super objects, {} actors in the dynamic world, {} in the sector tree; {} + {} textures\n",
				"", tree.nodes().size(), tree.node(tree.dynamic_world()).children.size(), tree.subtree_size(tree.father_sector()),
				fix_textures.size(), level_textures.size());
			animation_bank bank = read_animation_bank(files);
			std::vector<placed_geometry> actors = actor_geometry(image, tree, bank);
			std::size_t actor_triangles = 0;
			for(const placed_geometry& p : actors)
				for(const triangle_element& e : p.object.elements)
					actor_triangles += e.triangles.size();
			std::cout << std::format("{:<10} actors: {} animations ({} in Fix), {} meshes and {} triangles at frame 0\n",
				"", bank.animations.size(), bank.fix_animations, actors.size(), actor_triangles);
			std::size_t sprites = 0;
			for(const auto* list : { &actors, &static_geo })
			{
				for(const placed_geometry& p : *list)
				{
					for(const sprite& s : p.object.sprites)
					{
						sprites++;
						if(levels.size() == 1)
						{
							vec3 c = p.world.apply(p.object.vertices[s.vertex]);
							std::cout << std::format("  sprite at ({:.1f}, {:.1f}, {:.1f}) half size {:.2f} x {:.2f}  {}\n", c[0], c[1], c[2],
								s.half_size[0] * p.world.uniform_scale(), s.half_size[1] * p.world.uniform_scale(), s.material && s.material->texture ? s.material->texture->name : "untextured");
							if(s.material)
							{
								const visual_material& m = *s.material;
								std::cout << std::format("    material {:08X} ambient {:.2f} {:.2f} {:.2f} {:.2f} diffuse {:.2f} {:.2f} {:.2f} {:.2f} specular {:.2f} {:.2f} {:.2f} {:.2f}\n",
									m.flags, m.ambient[0], m.ambient[1], m.ambient[2], m.ambient[3], m.diffuse[0], m.diffuse[1], m.diffuse[2], m.diffuse[3],
									m.specular[0], m.specular[1], m.specular[2], m.specular[3]);
							}
						}
					}
				}
			}
			std::cout << std::format("{:<10} sprites: {}\n", "", sprites);
			failed += stats.dangling > 0;
		}
		catch(const std::exception& e)
		{
			std::cout << level << ": FAILED: " << e.what() << "\n";
			failed++;
		}
	}
	if(levels.size() > 1)
		std::cout << (levels.size() - failed) << " of " << levels.size() << " levels loaded cleanly\n";
	return failed ? EXIT_FAILURE : EXIT_SUCCESS;
}

// Describes the first words of a structure: 'p' for a pointer, '.' for zero, 'x' for other data.
static std::string shape(const memory_image& memory, memory_location at, std::uint32_t size)
{
	std::string out;
	for(std::uint32_t o = 0; o < size && at.offset + o + 4 <= at.block->data.size(); o += 4)
	{
		memory_location word{ at.block, at.offset + o };
		out += memory.is_pointer(word) ? 'p' : memory.read_u32(word) == 0 ? '.' : 'x';
	}
	return out;
}

static void dump_gpt(const memory_image& memory, std::span<const std::byte> data, const relocation_table& table, std::size_t file)
{
	pointer_stream stream(data, table, memory, file);
	std::vector<std::size_t> offsets = stream.scan();
	for(std::size_t offset : offsets)
	{
		stream.seek(offset);
		memory_location target = *stream.pointer();
		std::cout << std::format("  0x{:06X} -> {} +0x{:06X}  {}\n", offset, target.block->id.to_string(), target.offset, shape(memory, target, 0x40));
	}
}

static int cmd_gpt(const fs::path& folder, const std::string& name)
{
	game_data game = require_game(folder);
	level_files files = load_level_files(game, name);
	std::cout << "Fix.gpt (" << files.fix_gpt.size() << " bytes)\n";
	dump_gpt(files.memory, files.fix_gpt, files.fix_gpt_table, 0);
	std::cout << files.name << ".gpt (" << files.level_gpt.size() << " bytes)\n";
	dump_gpt(files.memory, files.level_gpt, files.level_gpt_table, 1);
	return EXIT_SUCCESS;
}

static void dump_node(const memory_image& memory, const scene& tree, std::size_t index, int depth)
{
	const scene_node& node = tree.node(index);
	std::cout << std::format("{:{}}[{}] type 0x{:X} at {} +0x{:X} flags {:08X}", "", depth * 2, index, node.type, node.at.block->id.to_string(), node.at.offset, node.draw_flags);
	if(node.data)
		std::cout << std::format("  data {} +0x{:X} {}", node.data->block->id.to_string(), node.data->offset, shape(memory, *node.data, 0x40));
	if(node.matrix && node.matrix->offset + 0x58 <= node.matrix->block->data.size())
	{
		transform t = read_transform(memory, *node.matrix);
		std::cout << std::format("  matrix {} +0x{:X} at ({:.1f}, {:.1f}, {:.1f})", node.matrix->block->id.to_string(), node.matrix->offset,
			t.position[0], t.position[1], t.position[2]);
	}
	else if(node.matrix)
		std::cout << std::format("  matrix {} +0x{:X} (runtime)", node.matrix->block->id.to_string(), node.matrix->offset);
	std::cout << "\n";
	for(std::size_t child : node.children)
		dump_node(memory, tree, child, depth + 1);
}

static int cmd_scene(const fs::path& folder, const std::string& name)
{
	game_data game = require_game(folder);
	level_files files = load_level_files(game, name);
	level_header header = read_level_header(files);
	scene tree(files.memory, header);
	dump_node(files.memory, tree, tree.actual_world(), 0);
	return EXIT_SUCCESS;
}

// Exports a level's static geometry (the sector tree) as Wavefront OBJ with textures as PNG.
static int cmd_obj(const fs::path& folder, const std::string& name, const fs::path& out)
{
	game_data game = require_game(folder);
	level_files files = load_level_files(game, name);
	level_header header = read_level_header(files);
	scene tree(files.memory, header);

	std::vector<cnt_archive> archives;
	for(const fs::path& path : game.texture_archives())
		archives.emplace_back(path);

	fs::create_directories(out / "textures");
	std::ofstream obj(out / (files.name + ".obj"));
	std::ofstream mtl(out / (files.name + ".mtl"));
	obj << "# " << files.name << " static geometry, exported by ortool. Z up in the game, Y up here.\n";
	obj << "mtllib " << files.name << ".mtl\n";

	std::map<std::uint32_t, std::string> materials; // by visual material address
	std::size_t vertex_base = 1, uv_base = 1, objects = 0, triangles = 0, skipped = 0, moved = 0, missing_textures = 0;

	auto material_name = [&](const std::optional<visual_material>& m) -> std::string {
		if(!m)
			return "none";
		if(auto it = materials.find(m->at.address()); it != materials.end())
			return it->second;
		std::string id = std::format("m{}", materials.size());
		materials[m->at.address()] = id;
		mtl << "newmtl " << id << "\n" << std::format("Kd {} {} {}\n", m->diffuse[0], m->diffuse[1], m->diffuse[2]);
		if(m->texture)
		{
			std::string png = "textures/" + fs::path(m->texture->cnt_path()).filename().replace_extension(".png").string();
			const cnt_entry* entry = nullptr;
			const cnt_archive* source = nullptr;
			for(const cnt_archive& a : archives)
			{
				if((entry = a.find(m->texture->cnt_path())))
				{
					source = &a;
					break;
				}
			}
			if(entry)
			{
				gf_texture t = decode_gf(source->read(*entry));
				stbi_write_png((out / png).string().c_str(), int(t.width), int(t.height), 4, t.rgba.data(), int(t.width * 4));
				mtl << "map_Kd " << png << "\n";
				if(t.channels == 4)
					mtl << "map_d " << png << "\n";
			}
			else
				missing_textures++;
		}
		return id;
	};

	// Scenery, then actors at the first frame of their animation.
	std::vector<placed_geometry> geometry = static_geometry(files.memory, tree);
	std::size_t scenery = geometry.size();
	std::vector<placed_geometry> actors = actor_geometry(files.memory, tree, read_animation_bank(files));
	geometry.insert(geometry.end(), std::make_move_iterator(actors.begin()), std::make_move_iterator(actors.end()));
	for(std::size_t index = 0; index < geometry.size(); index++)
	{
		const placed_geometry& placed = geometry[index];
		const geometric_object& geo = placed.object;
		moved += placed.world != affine{};
		obj << std::format("o {}_{:X}\n", index < scenery ? "ipo" : "actor", tree.node(placed.node).at.address());
		for(const vec3& v : geo.vertices)
		{
			vec3 p = placed.world.apply(v);
			obj << std::format("v {} {} {}\n", p[0], p[2], -p[1]);
		}
		std::size_t uvs = 0;
		for(const triangle_element& e : geo.elements)
		{
			for(const vec2& uv : e.uvs)
				obj << std::format("vt {} {}\n", uv[0], uv[1]); // OBJ counts v up from the bottom too
			obj << "usemtl " << material_name(e.material) << "\n";
			for(std::size_t t = 0; t < e.triangles.size(); t++)
			{
				obj << "f";
				for(int k = 0; k < 3; k++)
					obj << std::format(" {}/{}", vertex_base + e.triangles[t][k], uv_base + uvs + e.uv_triangles[t][k]);
				obj << "\n";
			}
			uvs += e.uvs.size();
			triangles += e.triangles.size();
		}
		vertex_base += geo.vertices.size();
		uv_base += uvs;
		skipped += geo.skipped_types.size();
		objects++;
	}

	std::cout << std::format("{} objects, {} triangles, {} materials, {} not at the origin, {} elements of other types skipped, {} textures missing\n",
		objects, triangles, materials.size(), moved, skipped, missing_textures);
	std::cout << "Written to " << (out / (files.name + ".obj")).string() << "\n";
	return EXIT_SUCCESS;
}

// Lists the level's actors with the pointers of their 3D data, for exploring.
static int cmd_actors(const fs::path& folder, const std::string& name)
{
	game_data game = require_game(folder);
	level_files files = load_level_files(game, name);
	level_header header = read_level_header(files);
	scene tree(files.memory, header);
	const memory_image& memory = files.memory;
	auto where = [](const std::optional<memory_location>& at) {
		return at ? std::format("{} +0x{:X}", at->block->id.to_string(), at->offset) : std::string("null");
	};
	for(std::size_t child : tree.node(tree.dynamic_world()).children)
	{
		const scene_node& node = tree.node(child);
		if(!node.data)
			continue;
		auto p3d = memory.follow(*node.data);
		std::cout << std::format("actor {} +0x{:X}  3d {}", node.at.block->id.to_string(), node.at.offset, where(p3d));
		if(p3d)
		{
			for(std::uint32_t o = 0; o < 0x20 && p3d->offset + o + 4 <= p3d->block->data.size(); o += 4)
				std::cout << "  " << where(memory.follow(*p3d + o));
		}
		std::cout << "\n";
	}
	return EXIT_SUCCESS;
}

// Every input action: where it is, its starting counter, whether it's on, and its keys.
static int cmd_input(const fs::path& folder, const std::string& name)
{
	game_data game = require_game(folder);
	level_files files = load_level_files(game, name);
	const memory_image& memory = files.memory;
	input_actions actions = read_input_actions(files);
	std::cout << std::format("{} actions at {} +0x{:X}\n", actions.count, actions.first.block->id.to_string(), actions.first.offset);
	for(std::size_t i = 0; i < actions.count; i++)
	{
		memory_location at{ actions.first.block, actions.first.offset + std::uint32_t(i * input_action_size) };
		std::int32_t counter = std::int32_t(memory.read_u32({ at.block, at.offset + input_action::counter }));
		std::uint8_t enabled = std::uint8_t(at.block->data[at.offset + input_action::enabled]);
		std::cout << std::format("  {:>3} +0x{:04X} counter {:>3} {}  {}\n", i, at.offset, counter, enabled == 1 ? "on " : "off",
			describe_input_action(memory, actions, at));
	}
	return EXIT_SUCCESS;
}

// Survey of collision data: which collide set slots are used, element types, surface flags.
// floor <level> <x> <y>: every collision triangle over or under that point, with its height there,
// its normal, surface flags and owning sector, to see which surface the floor search can meet.
static int cmd_floor(const fs::path& folder, const std::string& name, float x, float y)
{
	game_data game = require_game(folder);
	level_files files = load_level_files(game, name);
	level_header header = read_level_header(files);
	scene tree(files.memory, header);
	auto triangles = static_collision(files.memory, tree);
	{
		// What the mechanics' floor search answers there, from 0.5 above to 0.6 below each
		// surface found, as Rayman following the floor would ask it.
		game::world_collision world(triangles);
		for(float top : { 10.0f, 0.0f, -0.2f, -0.3f })
			if(auto f = world.floor_at(x, y, top, top - 0.6f))
				std::cout << std::format("floor_at [{:.2f} .. {:.2f}]: z {:.3f}\n", top - 0.6f, top, f->height);
			else
				std::cout << std::format("floor_at [{:.2f} .. {:.2f}]: nothing\n", top - 0.6f, top);
	}
	for(const collision_triangle& t : triangles)
	{
		const auto& a = t.corners[0];
		const auto& b = t.corners[1];
		const auto& c = t.corners[2];
		// Barycentric test in the XY plane.
		const float d = (b[1] - c[1]) * (a[0] - c[0]) + (c[0] - b[0]) * (a[1] - c[1]);
		if(std::abs(d) < 1e-9f) continue;
		const float l1 = ((b[1] - c[1]) * (x - c[0]) + (c[0] - b[0]) * (y - c[1])) / d;
		const float l2 = ((c[1] - a[1]) * (x - c[0]) + (a[0] - c[0]) * (y - c[1])) / d;
		const float l3 = 1 - l1 - l2;
		if(l1 < -1e-4f || l2 < -1e-4f || l3 < -1e-4f) continue;
		const float z = l1 * a[2] + l2 * b[2] + l3 * c[2];
		std::cout << std::format("z {:9.3f}  normal {:6.3f} {:6.3f} {:6.3f}  flags {:#06x}  node {:4}  sector {:#010x}  material {:#010x}\n",
			z, t.normal[0], t.normal[1], t.normal[2], unsigned(t.flags), t.node, t.sector, t.material);
	}
	return 0;
}

static int cmd_collide(const fs::path& folder, const std::string& name)
{
	game_data game = require_game(folder);
	std::vector<std::string> levels = name == "all" ? game.game_dsb().levels : std::vector<std::string>{ name };
	std::map<std::string, int> slots, types, flags, same;
	for(const std::string& level : levels)
	{
		level_files files = load_level_files(game, level);
		const memory_image& memory = files.memory;
		level_header header = read_level_header(files);
		scene tree(memory, header);
		auto u16 = [&](const memory_location& at) {
			std::uint32_t word = memory.read_u32({ at.block, at.offset & ~3u });
			return std::uint16_t(at.offset & 2 ? word >> 16 : word);
		};
		auto survey = [&](const std::string& kind, const memory_location& physical) {
			auto set = memory.follow(physical + 4);
			if(!set)
			{
				slots[kind + " none"]++;
				return;
			}
			std::string pattern;
			for(std::uint32_t slot = 0; slot < 4; slot++)
				pattern += memory.follow(*set + slot * 4) ? "x" : ".";
			slots[kind + " " + pattern]++;
			auto visual = physical_object_geometry(memory, physical);
			for(std::uint32_t slot = 0; slot < 4; slot++)
			{
				auto geom = memory.follow(*set + slot * 4);
				if(!geom)
					continue;
				same[std::format("{} slot {} {}", kind, slot, visual && *visual == *geom ? "= visual" : "own mesh")]++;
				std::uint16_t count = u16(*geom + 0x2E);
				auto type_list = memory.follow(*geom + 0x10);
				auto element_list = memory.follow(*geom + 0x14);
				for(std::uint16_t e = 0; e < count && type_list && element_list; e++)
				{
					std::uint16_t type = u16(*type_list + e * 2);
					types[std::format("{} slot {} type {}", kind, slot, type)]++;
					auto element = memory.follow(*element_list + e * 4);
					if(type != 1 || !element)
						continue;
					auto material = memory.follow(*element);
					auto collide = material ? memory.follow(*material + 0xC) : std::nullopt;
					flags[collide ? std::format("{:04X}", u16(*collide + 2)) : "none"] += u16(*element + 4);
				}
			}
		};
		for(std::size_t i = 0; i < tree.nodes().size(); i++)
		{
			const scene_node& node = tree.node(i);
			if(node.type == super_object_type::ipo && node.data)
				if(auto physical = memory.follow(*node.data))
					survey("ipo", *physical);
		}
		// ORTOOL_NEAR=x,y,r lists the level's collision triangles within r of (x, y).
		if(const char* near = std::getenv("ORTOOL_NEAR"))
		{
			float nx = 0, ny = 0, nr = 0;
			if(std::sscanf(near, "%f,%f,%f", &nx, &ny, &nr) == 3)
				for(const collision_triangle& t : static_collision(memory, tree))
				{
					float cx = (t.corners[0][0] + t.corners[1][0] + t.corners[2][0]) / 3;
					float cy = (t.corners[0][1] + t.corners[1][1] + t.corners[2][1]) / 3;
					if(std::hypot(cx - nx, cy - ny) > nr)
						continue;
					std::cout << std::format("  tri node {} sector {:08X} material {:08X} flags {:04X} normal ({:.2f} {:.2f} {:.2f})", t.node, t.sector, t.material, t.flags, t.normal[0], t.normal[1], t.normal[2]);
					for(const auto& c : t.corners)
						std::cout << std::format(" ({:.1f} {:.1f} {:.1f})", c[0], c[1], c[2]);
					std::cout << "\n";
				}
		}
		animation_bank bank = read_animation_bank(files);
		for(std::size_t child : tree.node(tree.dynamic_world()).children)
		{
			try
			{
				actor a = read_actor(memory, tree, bank, child);
				for(const actor_object& object : a.objects)
					if(object.physical_object)
						survey("actor", *object.physical_object);
			}
			catch(const std::exception&)
			{
			}
		}
	}
	for(auto* table : { &slots, &same, &types, &flags })
	{
		for(const auto& [key, count] : *table)
			std::cout << std::format("  {:<28} {}\n", key, count);
		std::cout << "\n";
	}
	std::cout << "(flags: triangles per collide material flag word)\n";
	return EXIT_SUCCESS;
}

// Prints each visible actor's animation and the pose of its channels at frame 0.
static int cmd_pose(const fs::path& folder, const std::string& name)
{
	game_data game = require_game(folder);
	level_files files = load_level_files(game, name);
	level_header header = read_level_header(files);
	scene tree(files.memory, header);
	animation_bank bank = read_animation_bank(files);
	for(std::size_t node : tree.node(tree.dynamic_world()).children)
	{
		if(tree.node(node).type != super_object_type::actor)
			continue;
		actor a = read_actor(files.memory, tree, bank, node);
		if(!a.animation || a.objects.empty())
			continue;
		vec3 at = world_transform(files.memory, tree, node).apply({ 0, 0, 0 });
		std::cout << std::format("actor 0x{:X} at ({:.1f}, {:.1f}, {:.1f}): animation {}, {} objects\n",
			tree.node(node).at.address(), at[0], at[1], at[2], *a.animation, a.objects.size());
		for(const channel_pose& c : pose(bank, *a.animation, 0))
		{
			const auto& m = c.local.m;
			float det = m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0])
				+ m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
			// Rotation as axis and angle, scale as the column lengths.
			float sx = std::sqrt(m[0][0] * m[0][0] + m[1][0] * m[1][0] + m[2][0] * m[2][0]);
			float sy = std::sqrt(m[0][1] * m[0][1] + m[1][1] * m[1][1] + m[2][1] * m[2][1]);
			float sz = std::sqrt(m[0][2] * m[0][2] + m[1][2] * m[1][2] + m[2][2] * m[2][2]);
			// A channel scaled to nothing has no rotation to show: divide by 1 there, not 0 (NaN).
			const float dx = sx > 1e-9f ? sx : 1.0f, dy = sy > 1e-9f ? sy : 1.0f, dz = sz > 1e-9f ? sz : 1.0f;
			float trace = m[0][0] / dx + m[1][1] / dy + m[2][2] / dz;
			float angle = std::acos(std::clamp((trace - 1) / 2, -1.0f, 1.0f)) * 57.29578f;
			float ax = m[2][1] / dy - m[1][2] / dz, ay = m[0][2] / dz - m[2][0] / dx, az = m[1][0] / dx - m[0][1] / dy;
			float al = std::sqrt(ax * ax + ay * ay + az * az);
			if(al > 0)
				ax /= al, ay /= al, az /= al;
			std::cout << std::format("  channel {:>3} parent {:>3} object {:>3}  pos ({:.2f}, {:.2f}, {:.2f})  det {:.2f}  rot {:.0f} deg about ({:.2f}, {:.2f}, {:.2f})  scale ({:.2f}, {:.2f}, {:.2f})",
				c.id, c.parent ? std::to_string(*c.parent) : "-", c.object ? std::to_string(*c.object) : "-",
				m[0][3], m[1][3], m[2][3], det, angle, ax, ay, az, sx, sy, sz);
			if(c.object && *c.object < a.objects.size() && a.objects[*c.object].physical_object)
			{
				if(auto geo = physical_object_geometry(files.memory, *a.objects[*c.object].physical_object))
				{
					geometric_object g = read_geometric_object(files.memory, *geo);
					std::cout << std::format("  geometry {} +0x{:X}: {} vertices, {} elements", geo->block->id.to_string(), geo->offset, g.vertices.size(), g.elements.size());
					float lo = 1e9f, hi = -1e9f;
					for(const vec3& v : g.vertices)
						lo = std::min(lo, v[2]), hi = std::max(hi, v[2]);
					std::cout << std::format(" z {:.2f}..{:.2f}", lo, hi);
					for(const triangle_element& e : g.elements)
					{
						if(e.material)
							std::cout << std::format(" [{:08X} {}]", e.material->flags, e.material->texture ? e.material->texture->name : "untextured");
					}
					if(!g.skipped_types.empty())
					{
						std::cout << std::format(", {} skipped (type {})", g.skipped_types.size(), g.skipped_types.front());
						if(auto list = files.memory.follow(*geo + 0x14))
							if(auto element = files.memory.follow(*list))
								std::cout << std::format(" first element at {} +0x{:X}", element->block->id.to_string(), element->offset);
					}
				}
				if(a.objects[*c.object].scale)
				{
					const vec3& s = *a.objects[*c.object].scale;
					std::cout << std::format("  entry scale ({:.2f}, {:.2f}, {:.2f})", s[0], s[1], s[2]);
				}
			}
			std::cout << "\n";
		}
	}
	return EXIT_SUCCESS;
}

// A block written as "04/01" (module/block, hex). Anything shorter is an error, not a slice past
// the end.
static block_id parse_block(const std::string& block)
{
	if(block.size() < 5 || block[2] != '/')
		throw std::runtime_error("a block is written like 04/01, not " + block);
	return { std::uint8_t(std::stoul(block.substr(0, 2), nullptr, 16)), std::uint8_t(std::stoul(block.substr(3, 2), nullptr, 16)) };
}

static int cmd_peek(const fs::path& folder, const std::string& name, const std::string& block, const std::string& offset, const std::string& words)
{
	game_data game = require_game(folder);
	memory_image memory = load_level_memory(game, name);
	block_id id = parse_block(block);
	const sna_block* found = memory.find(id);
	if(!found)
		throw format_error("no block " + block);
	memory_location at{ found, std::uint32_t(std::stoul(offset, nullptr, 16)) };
	for(unsigned long i = 0; i < std::stoul(words) && at.offset + 4 <= found->data.size(); i++, at.offset += 4)
	{
		std::uint32_t value = memory.read_u32(at);
		float f;
		std::memcpy(&f, &value, 4);
		std::cout << std::format("  +0x{:06X}  {:08X}  {:<12g}", at.offset, value, f);
		if(auto target = memory.follow(at))
			std::cout << std::format("  -> {} +0x{:06X}", target->block->id.to_string(), target->offset);
		std::cout << "\n";
	}
	return EXIT_SUCCESS;
}

// Prints what a physical object shows: its mesh's elements and sprites, with each material's
// flags, colours and texture.
static int cmd_mesh(const fs::path& folder, const std::string& name, const std::string& block, const std::string& offset)
{
	game_data game = require_game(folder);
	memory_image memory = load_level_memory(game, name);
	block_id id = parse_block(block);
	const sna_block* found = memory.find(id);
	if(!found)
		throw format_error("no block " + block);
	memory_location at{ found, std::uint32_t(std::stoul(offset, nullptr, 16)) };
	auto geometry = physical_object_geometry(memory, at);
	if(!geometry)
		throw format_error("no geometric object behind that physical object");
	geometric_object mesh = read_geometric_object(memory, *geometry);
	auto describe = [](const std::optional<visual_material>& m) {
		if(!m)
			return std::string("no material");
		std::string out = std::format("material {} +0x{:X} flags 0x{:X} ambient {:.2f} {:.2f} {:.2f} {:.2f} diffuse {:.2f} {:.2f} {:.2f} {:.2f} specular {:.2f} {:.2f} {:.2f} {:.2f}",
			m->at.block->id.to_string(), m->at.offset, m->flags, m->ambient[0], m->ambient[1], m->ambient[2], m->ambient[3],
			m->diffuse[0], m->diffuse[1], m->diffuse[2], m->diffuse[3], m->specular[0], m->specular[1], m->specular[2], m->specular[3]);
		if(m->texture)
			out += std::format(", texture {} (flags 0x{:X})", m->texture->name, m->texture->flags);
		if(!m->frames.empty())
			out += std::format(", {} frames", m->frames.size());
		return out;
	};
	std::cout << std::format("geometric object {} +0x{:X}: {} vertices, look-at {}\n", geometry->block->id.to_string(), geometry->offset, mesh.vertices.size(), int(mesh.look));
	auto colour_sets = physical_object_colour_sets(memory, at);
	std::cout << std::format("  {} colour sets\n", colour_sets.size());
	for(std::size_t s = 0; s < colour_sets.size(); ++s)
		for(std::size_t l = 0; l < colour_sets[s].size(); ++l)
		{
			const auto& colours = colour_sets[s][l];
			std::cout << std::format("    set {} LOD {}: {} vertices", s + 1, l, colours.size());
			if(!colours.empty())
				std::cout << std::format("; first RGBA {} {} {} {}", colours[0][0], colours[0][1], colours[0][2], colours[0][3]);
			std::cout << "\n";
		}
	for(const triangle_element& e : mesh.elements)
	{
		std::cout << std::format("  triangles {}: {}\n", e.triangles.size(), describe(e.material));
		if(std::getenv("ORTOOL_MESH_DETAILS"))
		{
			auto texture = [](const texture_info& t) {
				std::cout << std::format("    texture {} +0x{:X}: {}x{}, flags 0x{:X}, tiling 0x{:02X}, {}\n",
					t.at.block->id.to_string(), t.at.offset, t.width, t.height, t.flags, t.tiling, t.name);
			};
			if(e.material)
			{
				if(e.material->texture) texture(*e.material->texture);
				for(const auto& f : e.material->frames)
				{
					std::cout << std::format("    frame duration {} seconds\n", f.duration);
					texture(f.texture);
				}
			}
			for(std::size_t t = 0; t < e.triangles.size(); ++t)
			{
				std::cout << "    triangle";
				for(int k = 0; k < 3; ++k)
				{
					const auto& p = mesh.vertices[e.triangles[t][k]];
					const auto& uv = e.uvs[e.uv_triangles[t][k]];
					std::cout << std::format(" ({},{},{}) uv({},{})", p[0], p[1], p[2], uv[0], uv[1]);
				}
				std::cout << "\n";
			}
		}
	}
	for(const sprite& sp : mesh.sprites)
		std::cout << std::format("  sprite at vertex {} half size {:.2f} x {:.2f}: {}\n", sp.vertex, sp.half_size[0], sp.half_size[1], describe(sp.material));
	for(std::uint16_t t : mesh.skipped_types)
		std::cout << std::format("  element type {} not read\n", t);
	return EXIT_SUCCESS;
}

// Prints which objects each channel of an animation shows at a frame (an index into the actor's
// object list; "-" means hidden).
static int cmd_anim(const fs::path& folder, const std::string& name, const std::string& index, const std::string& frame)
{
	game_data game = require_game(folder);
	level_files files = load_level_files(game, name);
	animation_bank bank = read_animation_bank(files);
	std::size_t a = std::stoul(index);
	if(a >= bank.animations.size())
		throw format_error(std::format("animation {} is beyond the bank's {}", a, bank.animations.size()));
	std::cout << std::format("animation {}: {} frames, {} channels\n", a, bank.animations[a].frames, bank.animations[a].channels);
	if(frame == "keys")
	{
		// Each channel's keyframes: frame, flags, rotation (as the angle of its quaternion).
		const animation& an = bank.animations[a];
		for(std::size_t c = 0; c < an.channels; c++)
		{
			const animation_channel& ch = bank.channels.at(std::size_t(an.start_channels) + c);
			std::cout << std::format("  channel {:>3}:", ch.id);
			for(std::size_t k = ch.keyframe;; k++)
			{
				const animation_keyframe& key = bank.keyframes.at(k);
				const auto& q = bank.quaternions.at(key.quaternion);
				const auto& sc = bank.vectors.at(key.scale_vector);
				std::cout << std::format(" f{}/{:X} {:.1f} s{:.2f}", key.frame, key.flags, 2 * std::acos(std::clamp(std::abs(q[3]), 0.0f, 1.0f)) * 57.29578f, (sc[0] + sc[1] + sc[2]) / 3);
				if(key.last() || k - ch.keyframe > 200)
					break;
			}
			std::cout << "\n";
		}
		return EXIT_SUCCESS;
	}
	if(frame == "events")
	{
		// Its events: frame, part, descriptor id (a sound for type 0), type and the gate bytes +6/+7.
		game::live_memory memory(files.memory);
		game::apply_sound_slots(memory, game, name);
		game::install_level_events(memory, bank);
		if(!bank.events_at) return EXIT_SUCCESS;
		const animation& an = bank.animations[a];
		for(std::uint32_t e = 0; e < an.events; e++)
		{
			const std::uint32_t at = bank.events_at->address() + (std::uint32_t(an.start_events) + e) * 12;
			const std::uint32_t descriptor = memory.u32(at);
			std::cout << std::format("  event {}: frame {} part {} ", e, memory.read<std::uint16_t>(at + 6), memory.read<std::uint16_t>(at + 8));
			if(descriptor)
				std::cout << std::format("id 0x{:08X} type {} gates {} {}", memory.u32(descriptor), memory.u8(descriptor + 4), memory.u8(descriptor + 6), memory.u8(descriptor + 7));
			std::cout << "\n";
		}
		return EXIT_SUCCESS;
	}
	if(frame == "opacity")
	{
		// Each channel's object choice per frame: object index and opacity (255 = the actor's).
		const animation& an = bank.animations[a];
		for(std::size_t c = 0; c < an.channels; c++)
		{
			const animation_channel& ch = bank.channels.at(std::size_t(an.start_channels) + c);
			std::cout << std::format("  channel {:>3}:", ch.id);
			for(std::size_t f = 0; f < an.frames; f++)
			{
				const animation_frame& fr = bank.frames.at(std::size_t(an.start_frames) + f);
				const animation_object& o = bank.objects.at(bank.ntto_choices.at(std::size_t(ch.ntto) + fr.ntto));
				std::cout << std::format(" {}:{}", o.invisible() ? std::string("-") : std::to_string(o.object), int(o.opacity));
			}
			std::cout << "\n";
		}
		return EXIT_SUCCESS;
	}
	if(frame == "morphs")
	{
		// The animation's morph records: channel id, frame, target object choice and amount (percent).
		const animation& an = bank.animations[a];
		std::cout << std::format("animation {}: {} morph records\n", a, an.morphs);
		for(std::size_t i = 0; i < an.morphs; i++)
		{
			const auto& r = bank.morphs.at(std::size_t(an.start_morphs) + i);
			std::cout << std::format("  channel {:>3} frame {:>3} target {:>3} amount {:>3}\n", r.channel, r.frame, r.target, r.amount);
		}
		return EXIT_SUCCESS;
	}
	if(frame == "links")
	{
		// Each frame's hierarchy links: child channel id <- parent channel id.
		const animation& an = bank.animations[a];
		for(std::size_t f = 0; f < an.frames; f++)
		{
			const animation_frame& fr = bank.frames.at(std::size_t(an.start_frames) + f);
			std::cout << std::format("  frame {:>3}:", f);
			for(std::size_t h = 0; h < fr.hierarchy_count; h++)
			{
				const auto& link = bank.hierarchies.at(std::size_t(fr.hierarchy_start) + h);
				std::cout << std::format(" {}<-{}", link[0], link[1]);
			}
			std::cout << "\n";
		}
		return EXIT_SUCCESS;
	}
	const std::vector<channel_pose> channels = pose(bank, a, std::stod(frame));
	if(std::getenv("ORTOOL_WORLD"))
	{
		// Each channel's position in the actor's space, its parents applied (to compare the end of
		// one animation with the start of the next, whose hierarchies can differ).
		for(const channel_pose& c : channels)
		{
			affine world = c.local;
			std::optional<std::size_t> up = c.parent;
			for(std::size_t n = 0; up && *up < channels.size() && n < channels.size(); n++)
			{
				world = channels[*up].local * world;
				up = channels[*up].parent;
			}
			std::cout << std::format("  channel {:>3} object {:>3}  at ({:.3f}, {:.3f}, {:.3f})  x axis ({:.2f}, {:.2f}, {:.2f})\n", c.id,
				c.object ? std::to_string(*c.object) : "-", world.m[0][3], world.m[1][3], world.m[2][3], world.m[0][0], world.m[1][0], world.m[2][0]);
		}
		return EXIT_SUCCESS;
	}
	if(std::getenv("ORTOOL_MATRIX"))
	{
		// Each channel's local transform as r2live --animation-parts logs the game's: position, then
		// the matrix by columns (the exe's order), to compare part by part (card 98).
		for(const channel_pose& c : channels)
		{
			const auto& m = c.local.m;
			std::cout << std::format("  channel {:>3} local {:.3f} {:.3f} {:.3f} matrix", c.id, m[0][3], m[1][3], m[2][3]);
			for(int col = 0; col < 3; col++)
				for(int row = 0; row < 3; row++)
					std::cout << std::format(" {:.3f}", m[row][col]);
			std::cout << "\n";
		}
		return EXIT_SUCCESS;
	}
	for(const channel_pose& c : channels)
	{
		const auto& m = c.local.m;
		// The turn about each axis, roughly (from the rotation's columns), to see swings.
		std::cout << std::format("  channel {:>3} parent {:>3} object {:>3}  turn x {:6.1f} y {:6.1f} z {:6.1f}  pos ({:.2f}, {:.2f}, {:.2f})  scale {:.2f}\n", c.id,
			c.parent ? std::to_string(*c.parent) : "-", c.object ? std::to_string(*c.object) : "-",
			std::atan2(m[2][1], m[2][2]) * 57.29578f, std::atan2(-m[2][0], std::sqrt(m[2][1] * m[2][1] + m[2][2] * m[2][2])) * 57.29578f,
			std::atan2(m[1][0], m[0][0]) * 57.29578f, m[0][3], m[1][3], m[2][3], c.local.uniform_scale());
	}
	return EXIT_SUCCESS;
}

// Lists every pointer in memory that leads to <block> <hex offset>, to find what uses a structure.
static int cmd_refs(const fs::path& folder, const std::string& name, const std::string& block, const std::string& offset)
{
	game_data game = require_game(folder);
	memory_image memory = load_level_memory(game, name);
	block_id id = parse_block(block);
	const sna_block* target = memory.find(id);
	if(!target)
		throw format_error("no block " + block);
	std::uint32_t wanted = std::uint32_t(std::stoul(offset, nullptr, 16));
	for(const sna_block* b : memory.blocks())
	{
		for(std::uint32_t o = 0; o + 4 <= b->data.size(); o += 4)
		{
			auto to = memory.follow({ b, o });
			if(to && to->block == target && to->offset == wanted)
				std::cout << std::format("  {} +0x{:06X}\n", b->id.to_string(), o);
		}
	}
	return EXIT_SUCCESS;
}

// Survey actors in each loaded level; generated templates are not included.
static int cmd_colours(const fs::path& folder)
{
	game_data game = require_game(folder);
	std::size_t total = 0, levels = 0;
	for(const std::string& name : game.game_dsb().levels)
	{
		auto files = load_level_files(game, name);
		auto header = read_level_header(files);
		scene tree(files.memory, header);
		auto bank = read_animation_bank(files);
		auto set = read_actors(files.memory, tree, bank);
		std::size_t actors = 0;
		for(const auto& actor : set.actors)
			if(std::ranges::any_of(actor.meshes, [&](const auto& mesh) {
				return mesh && !set.meshes[*mesh].colour_sets.empty();
			})) ++actors;
		if(actors)
		{
			++levels;
			total += actors;
			std::cout << std::format("{}: {} actors\n", name, actors);
		}
	}
	std::cout << std::format("{} actors in {} levels (scene actors only)\n", total, levels);
	return EXIT_SUCCESS;
}

// For each actor: its animation, and how far its parts travel over one loop (to find what moves).
static int cmd_motion(const fs::path& folder, const std::string& name)
{
	game_data game = require_game(folder);
	level_files files = load_level_files(game, name);
	level_header header = read_level_header(files);
	scene tree(files.memory, header);
	animation_bank bank = read_animation_bank(files);
	actor_set set = read_actors(files.memory, tree, bank);
	for(const actor_set::entry& actor : set.actors)
	{
		const auto& p = actor.world.m;
		if(!actor.animation)
		{
			std::vector<posed_part> parts;
			pose_actor(actor, bank, 0, parts);
			std::cout << std::format("node {:>4} at ({:7.1f}, {:7.1f}, {:6.1f}) no animation, {} objects, {} parts\n",
				actor.node, p[0][3], p[1][3], p[2][3], actor.meshes.size(), parts.size());
			continue;
		}
		const animation& a = bank.animations[*actor.animation];
		std::vector<posed_part> first;
		pose_actor(actor, bank, 0, first);
		float most = 0;
		for(std::uint32_t f = 1; f < a.frames; f++)
		{
			std::vector<posed_part> parts;
			pose_actor(actor, bank, f, parts);
			for(std::size_t i = 0; i < std::min(parts.size(), first.size()); i++)
			{
				for(int r = 0; r < 3; r++)
					most = std::max(most, std::abs(parts[i].world.m[r][3] - first[i].world.m[r][3]));
			}
		}
		std::cout << std::format("node {:>4} at ({:7.1f}, {:7.1f}, {:6.1f}) animation {:>3}: {:>3} frames at {:>2}/s, {:>2} parts, moves up to {:.3f}\n",
			actor.node, p[0][3], p[1][3], p[2][3], *actor.animation, a.frames, a.speed, first.size(), most);
	}
	return EXIT_SUCCESS;
}

// The states of an actor's family, in order, with the animation each one plays.
static int cmd_states(const fs::path& folder, const std::string& name, const std::string& node_text)
{
	game_data game = require_game(folder);
	level_files files = load_level_files(game, name);
	level_header header = read_level_header(files);
	scene tree(files.memory, header);
	animation_bank bank = read_animation_bank(files);
	const memory_image& memory = files.memory;
	const scene_node& n = tree.node(std::stoul(node_text));
	auto data = n.data ? memory.follow(*n.data) : std::nullopt;               // 3D data
	auto current = data ? memory.follow(*data + 4) : std::nullopt;
	auto family = data ? memory.follow(*data + 0x14) : std::nullopt;
	if(!family)
		throw format_error("this super object has no actor family");
	auto state = memory.follow(*family + 0x10);
	std::uint32_t count = 0;
	std::memcpy(&count, family->block->data.data() + family->offset + 0x18, 4);
	for(std::uint32_t i = 0; state && i < count; i++, state = memory.follow(*state))
	{
		std::cout << std::format("state {:>2} at {} +0x{:X}{}", i, state->block->id.to_string(), state->offset, current && *current == *state ? " (current)" : "");
		if(auto reference = memory.follow(*state + 4))
		{
			std::uint16_t index = 0;
			std::memcpy(&index, reference->block->data.data() + reference->offset + 0x18, 2);
			if(index < bank.animations.size())
				std::cout << std::format(": animation {}, {} frames, {} channels", index, bank.animations[index].frames, bank.animations[index].channels);
		}
		// When its animation ends, the actor moves on to this state (+0x20).
		if(auto after = memory.follow(*state + 0x20))
			std::cout << (*after == *state ? ", loops" : std::format(", then +0x{:X}", after->offset));
		std::cout << '\n';
	}
	return EXIT_SUCCESS;
}

// The static objects whose textures' names contain some text: where they are and their textures.
static int cmd_textured(const fs::path& folder, const std::string& name, const std::string& text)
{
	game_data game = require_game(folder);
	level_files files = load_level_files(game, name);
	level_header header = read_level_header(files);
	scene tree(files.memory, header);
	for(const placed_geometry& placed : static_geometry(files.memory, tree))
	{
		std::string names;
		bool match = false;
		for(const triangle_element& e : placed.object.elements)
		{
			if(e.material && e.material->texture)
			{
				names += std::format(" {} flags {:08X} ambient {:.2f} diffuse {:.2f}", e.material->texture->name, e.material->flags, e.material->ambient[0], e.material->diffuse[0]);
				match = match || e.material->texture->name.find(text) != std::string::npos;
			}
		}
		if(!match)
			continue;
		vec3 lo{ 1e30f, 1e30f, 1e30f }, hi{ -1e30f, -1e30f, -1e30f };
		for(const vec3& v : placed.object.vertices)
		{
			vec3 p = placed.world.apply(v);
			for(int a = 0; a < 3; a++)
				lo[a] = std::min(lo[a], p[a]), hi[a] = std::max(hi[a], p[a]);
		}
		std::cout << std::format("node {} ({:.1f},{:.1f},{:.1f})..({:.1f},{:.1f},{:.1f}){}\n", placed.node, lo[0], lo[1], lo[2], hi[0], hi[1], hi[2], names);
	}
	return EXIT_SUCCESS;
}

// Every sector with its box and lights, and which sector each actor stands in.
static int cmd_lights(const fs::path& folder, const std::string& name, std::optional<vec3> probe)
{
	game_data game = require_game(folder);
	level_files files = load_level_files(game, name);
	level_header header = read_level_header(files);
	scene tree(files.memory, header);
	level_lights lights = read_lights(files.memory, tree);
	for(std::size_t s = 0; s < lights.sectors.size(); s++)
	{
		const sector& c = lights.sectors[s];
		std::cout << std::format("sector {:>2} node {:>3}{} ({:.0f},{:.0f},{:.0f})..({:.0f},{:.0f},{:.0f})", s, c.node, c.is_virtual ? " virtual" : "",
			c.min[0], c.min[1], c.min[2], c.max[0], c.max[1], c.max[2]);
		std::map<std::pair<int, int>, int> kinds;
		for(std::size_t i : c.lights)
			kinds[{ int(lights.lights[i].type), lights.lights[i].targets }]++;
		for(auto [k, n] : kinds)
			std::cout << std::format(" t{}/{}x{}", k.first, k.second, n);
		// Sounds played on entering the sector (0x412880): list at +0x54, count at +0x5C; an element
		// is the sector come from (null = any), the event slot (the .snd files fill it at load, so
		// this prints the saved word), the next element.
		if(const auto& data = tree.node(c.node).data)
		{
			auto element = files.memory.follow(*data + 0x54);
			for(std::uint32_t k = files.memory.read_u32(*data + 0x5C); k && element; k--)
			{
				auto from = files.memory.follow(*element);
				auto from_node = from ? tree.find(*from) : std::nullopt;
				std::cout << std::format(" sound slot 0x{:08X} from {}", files.memory.read_u32(*element + 4),
					from_node ? std::format("node {}", *from_node) : from ? std::string("?") : std::string("any"));
				element = files.memory.follow(*element + 8);
			}
		}
		std::cout << '\n';
	}
	for(std::size_t i = 0; i < lights.lights.size(); i++)
	{
		const light& l = lights.lights[i];
		vec3 p = l.position();
		std::cout << std::format("light {:>3} type {} targets {} on {} painting {} channels {} ({:.1f},{:.1f},{:.1f}) near {:.2f} far {:.2f} color {:.2f},{:.2f},{:.2f},{:.2f}\n", i, int(l.type), l.targets, l.on, l.painting, int(l.channels),
			p[0], p[1], p[2], l.near, l.far, l.color[0], l.color[1], l.color[2], l.color[3]);
	}
	for(std::size_t n = 0; n < tree.nodes().size(); n++)
	{
		if(tree.node(n).type != super_object_type::actor)
			continue;
		affine world = world_transform(files.memory, tree, n);
		vec3 p{ world.m[0][3], world.m[1][3], world.m[2][3] };
		auto s = lights.sector_at(p);
		std::cout << std::format("actor node {:>3} at ({:.1f},{:.1f},{:.1f}) sector {}\n", n, p[0], p[1], p[2], s ? std::to_string(*s) : "none");
	}
	// With a point: the static vertices within 3 units of it, their sector and the light on them.
	if(probe)
	{
		for(const placed_geometry& placed : static_geometry(files.memory, tree))
		{
			auto s = lights.sector_of(tree, placed.node);
			for(std::size_t v = 0; v < placed.object.vertices.size(); v++)
			{
				vec3 p = placed.world.apply(placed.object.vertices[v]);
				float d = std::sqrt((p[0] - (*probe)[0]) * (p[0] - (*probe)[0]) + (p[1] - (*probe)[1]) * (p[1] - (*probe)[1]) + (p[2] - (*probe)[2]) * (p[2] - (*probe)[2]));
				if(d > 3 || !s)
					continue;
				std::vector<const light*> list;
				for(std::size_t i : lights.sectors[*s].lights)
					list.push_back(&lights.lights[i]);
				// The normal turned with the object, as the renderer bakes it (level_renderer.cc).
				vec3 local = v < placed.object.normals.size() ? placed.object.normals[v] : vec3{ 0, 0, 1 };
				vec3 origin = placed.world.apply({ 0, 0, 0 }), tip = placed.world.apply(local);
				vec3 n{ tip[0] - origin[0], tip[1] - origin[1], tip[2] - origin[2] };
				const float n_length = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
				n = n_length > 1e-6f ? vec3{ n[0] / n_length, n[1] / n_length, n[2] / n_length } : vec3{};
				rgba sum = light_at(list, light_target::scenery, p, n);
				std::cout << std::format("vertex node {} ({:.2f},{:.2f},{:.2f}) d {:.2f} sector {} normal ({:.2f},{:.2f},{:.2f}) light {:.2f},{:.2f},{:.2f},{:.2f}\n",
					placed.node, p[0], p[1], p[2], d, *s, n[0], n[1], n[2], sum[0], sum[1], sum[2], sum[3]);
			}
		}
		return EXIT_SUCCESS;
	}
	// The static geometry's material colours, which the lights are combined with.
	std::map<std::string, std::size_t> colors;
	for(const placed_geometry& placed : static_geometry(files.memory, tree))
	{
		for(const triangle_element& e : placed.object.elements)
		{
			if(e.material)
			{
				const visual_material& m = *e.material;
				colors[std::format("ambient {:.2f},{:.2f},{:.2f},{:.2f} diffuse {:.2f},{:.2f},{:.2f},{:.2f}", m.ambient[0], m.ambient[1], m.ambient[2], m.ambient[3],
					m.diffuse[0], m.diffuse[1], m.diffuse[2], m.diffuse[3])] += e.triangles.size();
			}
		}
	}
	for(const auto& [text, triangles] : colors)
		std::cout << "material " << text << ": " << triangles << " triangles\n";
	return EXIT_SUCCESS;
}

static void print_script(const script& s, const char* label, const ai_model& model, const memory_image& memory, const scene& tree)
{
	std::cout << std::format("    {} at {} +0x{:X}\n", label, s.at.block->id.to_string(), s.at.offset);
	for(const std::string& line : describe_script(s, model, memory, tree))
		std::cout << "      " << line << "\n";
}

// An AI model's variables and scripts: what brain prints below its header, for a node or an address.
static void print_model_scripts(const ai_model& m, const level_files& files, const scene& tree)
{
	for(std::size_t i = 0; i < m.variables.size(); i++)
		std::cout << std::format("  variable {:>2}: offset {:>3}, type {}\n", i, m.variables[i].offset, m.variables[i].type);
	for(const auto& [list, label] : { std::pair{ &m.behaviours, "behaviour" }, std::pair{ &m.reflexes, "reflex" } })
		for(std::size_t i = 0; i < list->size(); i++)
		{
			const behaviour& bh = (*list)[i];
			std::cout << std::format("  {} {} at {} +0x{:X}\n", label, i, bh.at.block->id.to_string(), bh.at.offset);
			for(const script& s : bh.rules)
				print_script(s, "rule", m, files.memory, tree);
			if(bh.schedule)
				print_script(*bh.schedule, "schedule", m, files.memory, tree);
		}
	for(std::size_t i = 0; i < m.macros.size(); i++)
		print_script(m.macros[i].body, std::format("macro {}", i).c_str(), m, files.memory, tree);
}

// Resolves "<block>+<hex offset>" (as in peek) to an actor's address in the level's memory.
static memory_location parse_actor_address(const memory_image& memory, const std::string& text)
{
	std::size_t plus = text.find('+');
	if(plus == std::string::npos)
		throw format_error("an actor address is written block+offset, e.g. 04/01+1660");
	const std::string block = text.substr(0, plus);
	const std::string offset = text.substr(plus + 1);
	block_id id = parse_block(block);
	const sna_block* found = memory.find(id);
	if(!found)
		throw format_error("no block " + block);
	return { found, std::uint32_t(std::stoul(offset, nullptr, 16)) };
}

static int cmd_brain(const fs::path& folder, const std::string& name, std::optional<std::size_t> only, const std::optional<std::string>& address)
{
	game_data game = require_game(folder);
	std::vector<std::string> levels = name == "all" ? game.game_dsb().levels : std::vector<std::string>{ name };
	if(address && name == "all")
		throw format_error("an actor address needs one level, not all");
	std::map<int, std::size_t> types, pointing;
	std::map<std::pair<int, std::uint32_t>, std::size_t> params; // non-pointer params of table types
	std::size_t actors = 0, models = 0, behaviours = 0, reflexes = 0, scripts = 0, nodes = 0, variables = 0;
	// Coverage: every condition/function/procedure/meta-action the scripts name that has no handler.
	std::map<std::pair<int, std::uint32_t>, std::pair<std::size_t, std::set<std::string>>> unhandled;
	std::set<std::pair<int, std::uint32_t>> named;
	const bool show_coverage = std::getenv("ORTOOL_COVERAGE") != nullptr;
	const bool show_usage = std::getenv("ORTOOL_HANDLER_USAGE") != nullptr;
	std::map<std::pair<int, std::uint32_t>, std::map<std::string, std::size_t>> usage;
	std::map<std::string, std::size_t> world_moves, dynamic_moves;
	for(const std::string& level : levels)
	{
		level_files files = load_level_files(game, level);
		level_header header = read_level_header(files);
		scene tree(files.memory, header);
		level_brains brains = read_brains(files.memory, tree);
		// ORTOOL_COVERAGE=1: list the handlers the scripts name that have none (save handlers are
		// installed per session, so 90..95, 215..217, 258 and 431 show up here although they exist).
		std::optional<game::live_memory> coverage_memory;
		std::optional<game::interpreter> coverage;
		if(show_coverage)
		{
			coverage_memory.emplace(files.memory);
			coverage.emplace(*coverage_memory, header.main_actor ? header.main_actor->address() : 0);
			game::register_handlers(*coverage);
			game::register_dialog_handlers(*coverage);
		}
		actors += brains.actors.size();
		models += brains.models.size();
		for(const auto& [key, m] : brains.models)
		{
			behaviours += m.behaviours.size();
			reflexes += m.reflexes.size();
			variables += m.variables.size();
			auto count = [&](const script& s) {
				scripts++;
				for(auto it = s.nodes.begin(); it != s.nodes.end(); ++it)
				{
					const script_node& n = *it;
					nodes++;
					types[n.type]++;
					if(show_usage && (n.type == 1 || (n.type >= 3 && n.type <= 5)))
						++usage[{ n.type, n.param }][level];
					if(show_usage && n.type == std::uint8_t(node_type::procedure) && n.param == 219)
					{
						unsigned argument = 0;
						for(auto arg = it + 1; arg != s.nodes.end() && arg->indent > n.indent; ++arg)
							if(arg->indent == n.indent + 1 && ++argument == 3)
							{
								if(arg->type != std::uint8_t(node_type::integer))
									++dynamic_moves[level];
								else if(arg->param & 0xFF)
									++world_moves[level];
								break;
							}
					}
					if(coverage && (n.type == 1 || (n.type >= 3 && n.type <= 5)))
					{
						named.insert({ n.type, n.param });
						if(!coverage->handles(n.type, n.param))
						{
							auto& u = unhandled[{ n.type, n.param }];
							u.first++;
							u.second.insert(level);
						}
					}
					if(n.target)
						pointing[n.type]++;
					else if(n.type <= 5 || n.type == 9 || n.type == 17 || n.type == 18 || n.type == 27 || n.type == 30 || n.type == 37)
						params[{ n.type, n.param }]++;
				}
			};
			for(const auto* list : { &m.behaviours, &m.reflexes })
				for(const behaviour& b : *list)
				{
					for(const script& s : b.rules)
						count(s);
					if(b.schedule)
						count(*b.schedule);
				}
			// Macros too for coverage: a handler only a macro calls is still missing.
			if(show_usage || show_coverage)
				for(const macro& subroutine : m.macros)
					count(subroutine.body);
		}
		if(levels.size() != 1)
			continue;
		if(address)
		{
			// Not in the scene tree (a spawnable template): read the brain at the given actor address.
			memory_location at = parse_actor_address(files.memory, *address);
			level_brains one = read_brain_at(files.memory, at);
			if(one.actors.empty())
				throw format_error(std::format("the actor at {} +0x{:X} has no brain", at.block->id.to_string(), at.offset));
			const actor_brain& b = one.actors.front();
			const ai_model& m = one.model(b);
			std::cout << std::format("actor {} +0x{:X}: model {} +0x{:X}, {} behaviours (current {}), {} reflexes (current {}), {} variables\n",
				at.block->id.to_string(), at.offset, m.at.block->id.to_string(), m.at.offset, m.behaviours.size(), b.behaviour ? std::to_string(*b.behaviour) : "-",
				m.reflexes.size(), b.reflex ? std::to_string(*b.reflex) : "-", m.variables.size());
			print_model_scripts(m, files, tree);
			return EXIT_SUCCESS;
		}
		if(!only)
		{
			// What pointer nodes point at, by kind of known structure.
			std::map<std::pair<const sna_block*, std::uint32_t>, std::string> known;
			for(std::size_t i = 0; i < tree.nodes().size(); i++)
			{
				const scene_node& sn = tree.node(i);
				known[{ sn.at.block, sn.at.offset }] = "super object";
				if(sn.data)
					known[{ sn.data->block, sn.data->offset }] = sn.type == super_object_type::actor ? "actor" : std::format("data of type {}", sn.type);
			}
			for(const auto& [key, m] : brains.models)
			{
				known[{ m.at.block, m.at.offset }] = "ai model";
				for(const behaviour& b : m.behaviours)
					known[{ b.at.block, b.at.offset }] = "behaviour";
				for(const behaviour& b : m.reflexes)
					known[{ b.at.block, b.at.offset }] = "reflex";
			}
			std::map<int, std::map<std::string, std::size_t>> kinds;
			std::map<int, std::vector<memory_location>> samples;
			for(const auto& [key, m] : brains.models)
				for(const auto* list : { &m.behaviours, &m.reflexes })
					for(const behaviour& b : *list)
						for(const script* s : [&] { std::vector<const script*> v; for(auto& r : b.rules) v.push_back(&r); if(b.schedule) v.push_back(&*b.schedule); return v; }())
							for(const script_node& n : s->nodes)
								if(n.target)
								{
									auto it = known.find({ n.target->block, n.target->offset });
									kinds[n.type][it == known.end() ? "block " + n.target->block->id.to_string() : it->second]++;
									if(samples[n.type].size() < 3)
										samples[n.type].push_back(*n.target);
								}
			for(const auto& [type, k] : kinds)
			{
				std::cout << std::format("  type {:>2} points at:", type);
				for(const auto& [what, n] : k)
					std::cout << std::format(" {} x{};", what, n);
				for(const memory_location& at : samples[type])
					std::cout << std::format(" [{} +0x{:X}]", at.block->id.to_string(), at.offset);
				std::cout << "\n";
			}
		}
		for(const actor_brain& b : brains.actors)
		{
			if(only && b.node != *only)
				continue;
			const ai_model& m = brains.model(b);
			std::cout << std::format("node {:>4}: model {} +0x{:X}, {} behaviours (current {}), {} reflexes (current {}), {} variables\n",
				b.node, m.at.block->id.to_string(), m.at.offset, m.behaviours.size(), b.behaviour ? std::to_string(*b.behaviour) : "-",
				m.reflexes.size(), b.reflex ? std::to_string(*b.reflex) : "-", m.variables.size());
			if(!only)
				continue;
			print_model_scripts(m, files, tree);
		}
	}
	for(const auto& [handler, locations] : usage)
	{
		std::cout << std::format("handler {} {}", handler.first, handler.second);
		for(const auto& [level, count] : locations)
			std::cout << std::format(" {}={}", level, count);
		std::cout << "\n";
	}
	for(const auto& [label, locations] : { std::pair{"world", &world_moves}, std::pair{"dynamic", &dynamic_moves} })
		if(show_usage)
		{
			std::cout << "procedure 219 " << label;
			for(const auto& [level, count] : *locations)
				std::cout << std::format(" {}={}", level, count);
			std::cout << "\n";
		}
	std::cout << std::format("{} actors with a brain, {} models, {} behaviours, {} reflexes, {} scripts, {} nodes, {} variables\n",
		actors, models, behaviours, reflexes, scripts, nodes, variables);
	for(const auto& [type, n] : types)
		std::cout << std::format("  type {:>2}: {:>7} nodes, {:>7} pointing somewhere\n", type, n, pointing[type]);
	if(show_coverage && !only)
	{
		static const char* kinds[] = { "", "condition", "", "function", "procedure", "meta_action" };
		std::cout << std::format("{} distinct handlers named in scripts, {} without a handler:\n", named.size(), unhandled.size());
		for(const auto& [key, u] : unhandled)
		{
			std::cout << std::format("  {} {}: {} nodes in {} levels:", kinds[key.first], key.second, u.first, u.second.size());
			for(const std::string& l : u.second)
				std::cout << " " << l;
			std::cout << "\n";
		}
	}
	if(levels.size() != 1 || !only)
	{
		std::map<int, std::uint32_t> highest;
		for(const auto& [key, n] : params)
			highest[key.first] = std::max(highest[key.first], key.second);
		for(const auto& [type, h] : highest)
			std::cout << std::format("  type {} highest param {}\n", type, h);
		std::map<int, std::vector<std::pair<std::size_t, std::uint32_t>>> top;
		for(const auto& [key, n] : params)
			if(key.first >= 9)
				top[key.first].push_back({ n, key.second });
		for(auto& [type, v] : top)
		{
			std::sort(v.rbegin(), v.rend());
			std::cout << std::format("  type {} {} distinct:", type, v.size());
			for(std::size_t i = 0; i < std::min<std::size_t>(v.size(), 12); i++)
				std::cout << std::format(" {:X}x{}", v[i].second, v[i].first);
			std::cout << "\n";
		}
	}
	return EXIT_SUCCESS;
}

// Runs the level's scripts for a number of frames, without drawing anything, and reports what
// changed and which handlers the scripts reached that don't exist yet.
static int cmd_run(const fs::path& folder, const std::string& name, int frames, std::optional<std::size_t> trace, const std::string& keys_held = {}, bool camera_trace = false)
{
	game_data game = require_game(folder);
	level_files files = load_level_files(game, name);
	level_header header = read_level_header(files);
	scene tree(files.memory, header);
	level_brains brains = read_brains(files.memory, tree);
	animation_bank bank = read_animation_bank(files);
	game::live_memory memory(files.memory);

	std::cout << std::format("{} pointers relocated, {} moved\n", memory.relocated(), memory.moved());
	std::uint32_t main_actor = header.main_actor ? header.main_actor->address() : 0;
	std::cout << std::format("main actor's super object 0x{:08X}:", main_actor);
	for(std::uint32_t i = 0; main_actor && i < 10; i++)
		std::cout << std::format(" {:08X}", memory.u32(main_actor + i * 4));
	std::cout << "\n";
	game::interpreter vm(memory, main_actor);
	// The level's startup music, as the engine sets it on load (restarts replay it).
	if(header.startup_sound)
		vm.saved_channel_1_event = vm.current_channel_1_event = vm.startup_channel_1_event = *header.startup_sound;
	{
		std::vector<std::uint32_t> always_wake;
		always_wake.reserve(header.always_wake.size());
		for(const auto& so : header.always_wake) always_wake.push_back(so.address());
		vm.set_always_wake(std::move(always_wake));
		vm.entrances = header.entrances;
		vm.level_name = name;
	}
	game::register_handlers(vm);
	game::install_exe_reads(vm, folder);
	game::register_dialog_handlers(vm);
	// Diagnostic equivalent of procedure 343 before arriving from another level.
	if(const char* entry = std::getenv("ORTOOL_ENTRY"))
	{
		unsigned level = 0, reason = 0;
		if(std::sscanf(entry, "%u,%u", &level, &reason) != 2 || level > 255 || reason > 255)
			throw std::runtime_error("ORTOOL_ENTRY must be two bytes: level,reason");
		vm.menu_request = {std::uint8_t(level), std::uint8_t(reason), 0, 0};
	}
	game::set_dialog_resolver(vm, files);
	// A copy of our save folder: the scripts autosave (entering the Hall of Doors, say), and a
	// headless run must never change the player's saves (it rewrote a slot, 2026-11-26). The copy
	// is removed when the run ends, however it ends.
	struct remove_on_exit
	{
		std::filesystem::path path;
		~remove_on_exit() { std::error_code ignored; if(!path.empty()) std::filesystem::remove_all(path, ignored); }
	};
	remove_on_exit saves_copy_guard;
	std::filesystem::path& saves_copy = saves_copy_guard.path;
	{
		const auto copy = std::filesystem::temp_directory_path() / std::format("ortool-saves-{}", std::random_device{}());
		saves_copy = copy;
		std::error_code error;
		std::filesystem::remove_all(copy, error);
		std::filesystem::create_directories(copy, error);
		if(std::filesystem::exists(game::save_root(), error))
			std::filesystem::copy(game::save_root(), copy, std::filesystem::copy_options::recursive, error);
		vm.save_folder = copy.string();
	}
	auto saves = std::make_shared<game::save_session>();
	game::install_save_handlers(vm, files, header, tree, folder, saves);
	vm.set_world(game::world_collision(static_collision(files.memory, tree, true), memory));
	// ORTOOL_RICHER_WATER=1: the water extras of Visual improvements (card 53).
	vm.particles().richer_water = std::getenv("ORTOOL_RICHER_WATER") != nullptr;
	vm.set_animations(&bank);
	// Use the viewer's initial start policy. "handover" is an ortool-only shortcut.
	std::vector<std::uint32_t> fix_actors;
	for(const auto& placed : header.placements)
		fix_actors.push_back(placed.super_object.address());
	const char* start = std::getenv("ORTOOL_START");
	const auto mode = start ? std::optional<std::string_view>(start) : std::nullopt;
	bool first_visit = game::start_as_new_game(name, mode) || mode == "handover";
	bool intro = mode == "intro" || (first_visit && game::learn_10_opening(name) && mode != "handover");
	// ORTOOL_SAVE=1..999: start from that slot of our save folder (the viewer's --save), instead of
	// the start's story bits and the interim revisit snapshot.
	const unsigned save_slot = std::getenv("ORTOOL_SAVE") ? unsigned(std::atoi(std::getenv("ORTOOL_SAVE"))) : 0;
	if(save_slot)
	{
		saves->slot = save_slot;
		std::tie(saves->name, saves->completion) = game::save_slot_label(vm.save_folder, save_slot);
		first_visit = intro = false;
	}
	else if(name != "Menu" && name != "menu")
	for(std::uint32_t bit : intro && !game::only_new_game(name) ? std::span<const std::uint32_t>(game::intro_story_bits) : game::start_story_bits(name, first_visit))
		vm.set_story_bit(fix_actors, bit);
	// ORTOOL_STORY_BITS=a,b: explicit story input, also useful with ORTOOL_START=new
	// to test the level's own removal rules without the interim revisit snapshot.
	if(const char* bits = std::getenv("ORTOOL_STORY_BITS"))
		for(const char* at = bits; at && *at; )
		{
			vm.set_story_bit(fix_actors, std::uint32_t(std::strtoul(at, nullptr, 10)));
			const char* comma = std::strchr(at, ',');
			at = comma ? comma + 1 : nullptr;
		}
	std::cout << std::format("level animation events: {}\n", game::install_level_events(memory, bank));
	std::cout << std::format("sound slots filled: {}\n", game::apply_sound_slots(memory, game, name));
	// Keys to hold, as name:from-to ticks, comma separated (e.g. Up:60-200,A:100-110).
	game::input keys(memory, read_input_actions(files));
	struct held { std::uint8_t key; int from, to; };
	std::vector<held> holds;
	for(std::size_t at = 0; at < keys_held.size();)
	{
		std::size_t end = std::min(keys_held.find(',', at), keys_held.size());
		std::string item = keys_held.substr(at, end - at);
		std::size_t colon = item.find(':'), dash = item.find('-');
		if(colon == std::string::npos || dash == std::string::npos)
			throw std::runtime_error("keys look like Up:60-200,A:100-110");
		held h{ 0, std::stoi(item.substr(colon + 1)), std::stoi(item.substr(dash + 1)) };
		std::string key = item.substr(0, colon);
		int k = 1;
		while(k < 256 && key_name(std::uint16_t(k)) != key)
			k++;
		if(k == 256)
			throw std::runtime_error("unknown key " + key);
		h.key = std::uint8_t(k);
		holds.push_back(h);
		at = end + 1;
	}
	// Do the global transforms the game keeps agree with the placements computed from the tree?
	// Those that don't (Fix's placed actors) are set from the tree, as the viewer does.
	{
		actor_set set = read_actors(files.memory, tree, bank);
		std::size_t checked = 0, missing_transform = 0, differ = 0;
		float worst = 0;
		for(const actor_set::entry& e : set.actors)
		{
			auto g = game::global_placement(memory, tree.node(e.node).at.address());
			if(!g)
			{
				missing_transform++;
				continue;
			}
			checked++;
			float d = 0;
			for(int r = 0; r < 3; r++)
				for(int c = 0; c < 4; c++)
					d = std::max(d, std::abs(g->m[r][c] - e.world.m[r][c]));
			// As the viewer does (the loader's job, 0x403730): Fix's actors take their placement
			// from the level header. Without it Rayman starts a first visit at the origin.
			if(d > 1e-3f)
			{
				differ++;
				game::set_global_placement(memory, tree.node(e.node).at.address(), e.world);
			}
			worst = std::max(worst, d);
		}
		std::cout << std::format("global transforms: {} checked, {} differ (worst {}), {} have none\n", checked, differ, worst, missing_transform);
	}

	auto snapshot = [&](const actor_brain& b) {
		std::uint32_t actor = tree.node(b.node).data->address();
		std::uint32_t mind = memory.u32(memory.u32(actor + 0x0C));
		std::uint32_t normal = memory.u32(mind + 4);
		std::uint32_t data = memory.u32(actor);
		return std::pair{ normal ? memory.u32(normal + 8) : 0u, data ? memory.u32(data + 4) : 0u };
	};
	std::vector<std::pair<std::uint32_t, std::uint32_t>> before;
	for(const actor_brain& b : brains.actors)
		before.push_back(snapshot(b));
	// ORTOOL_LIFT=1: nothing pauses out of view or far away (interpreter::lift_view_pause).
	// ORTOOL_SURVEY=1: at the end, every actor with a brain: its custom bits at the start, behaviour
	// and state changes over the run, and how far it got from where it started.
	vm.lift_view_pause = std::getenv("ORTOOL_LIFT") && std::string_view(std::getenv("ORTOOL_LIFT")) == "1";
	// ORTOOL_FAR=1: far actors keep running, as with Visual improvements (interpreter::run_far).
	vm.run_far = std::getenv("ORTOOL_FAR") && std::string_view(std::getenv("ORTOOL_FAR")) == "1";
	const bool survey = std::getenv("ORTOOL_SURVEY") != nullptr;
	struct surveyed { std::array<float, 3> start{}; float farthest = 0; int behaviour_changes = 0, state_changes = 0;
		std::pair<std::uint32_t, std::uint32_t> last{}; std::uint32_t bits = 0; std::uint8_t gate = 0; bool placed = false; };
	std::vector<surveyed> survey_of(brains.actors.size());
	auto survey_tick = [&] {
		for(std::size_t i = 0; i < brains.actors.size(); i++)
		{
			surveyed& s = survey_of[i];
			const std::uint32_t so = tree.node(brains.actors[i].node).at.address();
			const auto now = snapshot(brains.actors[i]);
			if(!s.placed)
			{
				s.last = now;
				const std::uint32_t actor = vm.actor_of(so), standard = actor ? memory.u32(actor + 4) : 0;
				if(standard && memory.contains(standard + 0x24, 8))
					s.bits = memory.u32(standard + 0x24), s.gate = memory.u8(standard + 0x29);
			}
			if(now.first != s.last.first) s.behaviour_changes++;
			if(now.second != s.last.second) s.state_changes++;
			s.last = now;
			if(auto p = game::global_placement(memory, so))
			{
				const std::array<float, 3> at{ p->m[0][3], p->m[1][3], p->m[2][3] };
				if(!s.placed) s.start = at;
				s.farthest = std::max(s.farthest, std::hypot(at[0] - s.start[0], at[1] - s.start[1], at[2] - s.start[2]));
			}
			s.placed = true;
		}
	};
	if(survey) survey_tick();
	std::vector<std::uint32_t> actors;
	std::map<std::uint32_t, std::size_t> node_of;
	for(std::size_t n = 0; n < tree.nodes().size(); n++)
		if(tree.node(n).type == super_object_type::actor)
		{
			actors.push_back(tree.node(n).at.address());
			node_of[actors.back()] = n;
		}
	vm.set_actors(actors);
	if(save_slot)
		game::load_save_slot(vm, std::filesystem::path(vm.save_folder), files, header, tree, save_slot);
	else if(!first_visit) game::apply_revisit_state(vm, tree, name);
	game::initialize_level_cage_counter(vm, header, name);
	game::initialize_hall_door_counts(vm, header, tree, name);
	game::install_gameplay_fixes(vm, tree, name);
	if(const auto* fix_objects = files.memory.find({0x04, 0}); fix_objects && name != "Menu" && name != "menu")
	{
		const std::uint32_t pause_actor = fix_objects->base + 0x13E64;
		for(auto so : vm.actors())
			if(vm.actor_of(so) == pause_actor) { game::install_pause_input_routing(vm, keys, so); break; }
	}
	// ORTOOL_IDS=1: each actor's id, flags and type (standard game +8, +0x29, +0x14).
	if(std::getenv("ORTOOL_IDS"))
		for(std::uint32_t so : actors)
			if(std::uint32_t actor = vm.actor_of(so); actor && memory.u32(actor + 4))
				std::cout << std::format("node {:>3}: id 0x{:X}, flags 0x{:02X}, type {}, {}, actor +0x10 0x{:X}, parent 0x{:X}\n", node_of[so], memory.u32(memory.u32(actor + 4) + 8),
					memory.u8(memory.u32(actor + 4) + 0x29), memory.u32(memory.u32(actor + 4) + 0x14), vm.removed(so) ? "removed" : "present",
					memory.u32(actor + 0x10), memory.u32(so + 0x1C));
	// Native probes (the copy protection hides here): with ORTOOL_PROBES=1 also the decoded code, as
	// hex (Ubisoft's code: keep such output in H:\r2export).
	for(const auto& check : vm.native_checks())
	{
		std::cout << std::format("native probe: node {} {}, mode {}, expected {}, types {} {} {} {} {} {}, code {} bytes, fingerprint 0x{:08X}\n",
			node_of[check.super_object], check.recognised ? "answered as passed" : "NOT recognised", check.mode, check.expected,
			check.types[0], check.types[1], check.types[2], check.types[3], check.types[4], check.types[5], check.code_size, check.fingerprint);
		if(std::getenv("ORTOOL_PROBES"))
		{
			std::string hex;
			for(std::uint8_t b : check.code)
				hex += std::format("{:02X}", b);
			std::cout << "  code " << hex << "\n";
		}
	}
	// After the placements above, which would undo it.
	if(first_visit && !intro && !header.placements.empty() && game::apply_first_visit_hand_over(memory, vm, tree, name, header.placements[0].super_object.address(), header.placements.size() > 1 ? header.placements[1].super_object.address() : 0))
		std::cout << "first visit: Rayman placed where the intro hands him over, its director ended\n";
	std::map<std::size_t, std::string> errors;
	// Both the camera trace and the optional visibility pass use the game's camera actor.
	const char* visibility = std::getenv("ORTOOL_VISIBILITY");
	const bool camera_visibility = visibility && std::strcmp(visibility, "1") == 0;
	std::uint32_t camera_super = 0, camera_object = 0;
	if(camera_trace || camera_visibility)
		for(std::uint32_t so : actors)
		{
			std::uint32_t actor = memory.u32(so + 4);
			std::uint32_t candidate = actor && memory.contains(actor + 0x10, 4) ? memory.u32(actor + 0x10) : 0;
			if(candidate && memory.contains(candidate, 0x80))
			{
				camera_super = so;
				camera_object = candidate;
				break;
			}
		}
	vm.camera_motion().trace_collisions = camera_trace;
	if(camera_trace)
		std::cout << std::format("camera trace: super object 0x{:X}, camera object 0x{:X}\n", camera_super, camera_object);
	// With a node: what its brain is, every change of its state, behaviour and reflex by tick, and
	// every scalar variable that changes (its own, and the main actor's while it is another actor).
	if(trace && *trace >= tree.nodes().size())
	{
		std::cerr << std::format("node {} doesn't exist (the level has {})\n", *trace, tree.nodes().size());
		return 1;
	}
	std::uint32_t traced_super = trace ? tree.node(*trace).at.address() : 0;
	const auto& traced_data = trace ? tree.node(*trace).data : std::optional<memory_location>{};
	std::uint32_t traced = traced_data ? traced_data->address() : 0; // its actor (none for a non-actor node)
	if(traced)
	{
		std::uint32_t brain = memory.contains(traced + 0xC, 4) ? memory.u32(traced + 0xC) : 0;
		std::uint32_t mind = brain && memory.contains(brain, 4) ? memory.u32(brain) : 0;
		// The standard block's moving byte (+0x28) and state bits (+0x29): moving actors think
		// first each frame (0x40AA10), the rest in the active world's order (0x40B4C0).
		std::uint32_t standard_block = memory.contains(traced + 4, 4) ? memory.u32(traced + 4) : 0;
		if(standard_block && memory.contains(standard_block + 0x28, 2))
			std::cout << std::format("traced node {}: moving {}, state bits 0x{:X}\n", *trace,
				memory.u8(standard_block + 0x28), memory.u8(standard_block + 0x29));
		std::cout << std::format("traced node {}: super object 0x{:X}, actor 0x{:X}, model 0x{:X}, normal 0x{:X}, reflex 0x{:X}, 3D data {}{}, brain runs {}, mechanics runs {}\n",
			*trace, traced_super, traced,
			mind && memory.contains(mind, 4) ? memory.u32(mind) : 0,
			mind && memory.contains(mind + 4, 8) ? memory.u32(mind + 4) : 0,
			mind && memory.contains(mind + 8, 4) ? memory.u32(mind + 8) : 0,
			memory.contains(traced, 4) ? std::format("0x{:X}", memory.u32(traced)) : std::string("none"),
			mind && memory.contains(mind + 0xC, 4) ? std::format(", variables 0x{:X}", memory.u32(mind + 0xC)) : std::string(),
			vm.brain_runs(traced_super), vm.mechanics_runs(traced_super));
	}
	auto state_of = [&](std::uint32_t actor) {
		std::uint32_t data = memory.u32(actor);
		std::uint32_t mind = memory.u32(memory.u32(actor + 0x0C));
		std::uint32_t normal = mind ? memory.u32(mind + 4) : 0;
		std::uint32_t reflex = mind ? memory.u32(mind + 8) : 0;
		return std::tuple{ data ? memory.u32(data + 4) : 0u, data ? memory.u32(data + 8) : 0u,
			normal ? memory.u32(normal + 8) : 0u, reflex ? memory.u32(reflex + 8) : 0u };
	};
	auto last = traced ? state_of(traced) : std::tuple{ 0u, 0u, 0u, 0u };
	// With a node: its variables that change, and the ones of the main actor (Rayman): the scripts'
	// mode and flag variables, which are small integers. Vectors, references, floats and the timers
	// (the clock and elapsed times, larger than a byte) are left out.
	auto variable_text = [&](std::uint32_t self, std::uint32_t index) -> std::string {
		try
		{
			game::value v = vm.get_variable(self, index);
			// ORTOOL_FLOATS=1: real variables too (bar heights, fades), to two decimals.
			static const bool floats = std::getenv("ORTOOL_FLOATS") != nullptr;
			if(floats && v.is_real())
				return std::format("{:.2f}", v.as_float());
			if(v.type != game::value_type::integer)
				return {};
			std::int32_t n = v.as_int();
			return n >= -255 && n <= 255 ? std::format("{}", n) : std::string();
		}
		catch(const std::exception&)
		{
			return "?";
		}
	};
	std::map<std::pair<std::uint32_t, std::uint32_t>, std::string> watched_last;
	auto watch = [&](std::uint32_t who, const char* label, std::uint32_t count) {
		if(!who)
			return;
		for(std::uint32_t index = 0; index < count; index++)
		{
			std::string text = variable_text(who, index);
			if(text.empty())
				continue; // not a number: vectors, arrays and references are not script modes
			auto key = std::pair{ who, index };
			auto it = watched_last.find(key);
			if(it != watched_last.end() && it->second != text)
				std::cout << std::format("             {} var{} {} -> {}\n", label, index, it->second, text);
			// ORTOOL_INITIAL=1: each variable's value the first time it is seen.
			static const bool initial = std::getenv("ORTOOL_INITIAL") != nullptr;
			if(initial && it == watched_last.end())
				std::cout << std::format("             {} var{} starts {}\n", label, index, text);
			watched_last[key] = text;
		}
	};
	std::map<std::uint32_t, std::uint8_t> event_last; // per actor: the collision event priority seen last
	// ORTOOL_PLACE=x,y,z,yaw@tick puts the main actor there at that tick, facing yaw degrees (0 = +X;
	// his -Y axis is his front), to test something far from his start, e.g. shooting at the hanging
	// cage: ORTOOL_PLACE=-27,291.5,-7.3,0@240.
	// Several placements separate with ';' (walk away and come back: ...@260;30,295,-7,0@500).
	std::map<int, std::array<float, 4>> places;
	// Camera-only target replay. Rows: tick position[3] axes[9] contact_word
	// ground_normal[3] speed[3]. Camera scripts, history and mechanics still run.
	struct camera_target_sample {
		float position[3]{}, axes[9]{};
		vec3 normal{}, speed{};
		std::uint32_t contact = 0;
	};
	std::map<int, camera_target_sample> camera_target_samples;
	if(const char* path = std::getenv("ORTOOL_CAMERA_TARGET_TRACE"))
	{
		std::ifstream source(path);
		if(!source) throw std::runtime_error("cannot open ORTOOL_CAMERA_TARGET_TRACE");
		int tick;
		while(source >> tick)
		{
			camera_target_sample sample;
			for(float& x : sample.position) source >> x;
			for(float& x : sample.axes) source >> x;
			source >> sample.contact;
			for(float& x : sample.normal) source >> x;
			for(float& x : sample.speed) source >> x;
			if(!source) throw std::runtime_error("invalid ORTOOL_CAMERA_TARGET_TRACE row");
			camera_target_samples[tick] = sample;
		}
	}
	// Reproduce an external script signal without replacing an actor's behaviour.
	// ORTOOL_CUSTOM_BITS=node:bit:value@tick;node/variable:bit:value@tick
	// Bits are numbered 1..32; /variable follows an actor reference held by that node.
	struct custom_bit_write { unsigned node, bit, value; int variable = -1; };
	std::multimap<int, custom_bit_write> custom_bits;
	if(const char* source = std::getenv("ORTOOL_CUSTOM_BITS"))
		for(const char* p = source; p && *p; p = std::strchr(p, ';') ? std::strchr(p, ';') + 1 : nullptr)
		{
			custom_bit_write write{};
			int tick = -1;
			if(std::sscanf(p, "%u/%d:%u:%u@%d", &write.node, &write.variable, &write.bit, &write.value, &tick) != 5)
			{
				write.variable = -1;
				if(std::sscanf(p, "%u:%u:%u@%d", &write.node, &write.bit, &write.value, &tick) != 4)
					throw std::runtime_error("ORTOOL_CUSTOM_BITS expects node[/variable]:bit:value@tick");
			}
			if(write.node >= tree.nodes().size() || write.bit < 1 || write.bit > 32 || write.value > 1 || tick < 0)
				throw std::runtime_error("invalid ORTOOL_CUSTOM_BITS entry");
			custom_bits.emplace(tick, write);
		}
	// ORTOOL_CAMERA=x,y,z@tick: seed an eye position from a recording without
	// changing camera modes, scripts, target history or transition destinations.
	std::map<int, std::array<float, 3>> camera_places;
	// An optional aim point gives a complete recorded look-at pose:
	// ORTOOL_CAMERA=x,y,z,aim_x,aim_y,aim_z@tick. Mechanics carry starts at rest.
	std::map<int, std::array<float, 3>> camera_aims;
	if(const char* place = std::getenv("ORTOOL_CAMERA"))
		for(const char* p = place; p && *p; p = std::strchr(p, ';') ? std::strchr(p, ';') + 1 : nullptr)
		{
			std::array<float, 3> v{};
			std::array<float, 3> aim{};
			int tick = -1;
			if(std::sscanf(p, "%f,%f,%f,%f,%f,%f@%d", &v[0], &v[1], &v[2], &aim[0], &aim[1], &aim[2], &tick) == 7)
			{
				camera_places[tick] = v;
				camera_aims[tick] = aim;
			}
			else if(std::sscanf(p, "%f,%f,%f@%d", &v[0], &v[1], &v[2], &tick) == 4)
				camera_places[tick] = v;
		}
	if(const char* place = std::getenv("ORTOOL_PLACE"))
		for(const char* p = place; p && *p; p = std::strchr(p, ';') ? std::strchr(p, ';') + 1 : nullptr)
		{
			std::array<float, 4> v{};
			int tick = -1;
			if(std::sscanf(p, "%f,%f,%f,%f@%d", &v[0], &v[1], &v[2], &v[3], &tick) == 5)
				places[tick] = v;
		}
	// ORTOOL_RESTART=<tick>[:<mode>][,...]: force a level restart at those ticks, through the same
	// path as procedure 79 (game::step -> interpreter::restart_level). Optional :2 forces the 0-HP
	// full level reset (0x4032A0 -> 0x406310(2)); :4 forces mode 4; omitted uses the HP check.
	std::map<int, std::optional<unsigned>> restarts;
	if(const char* restart = std::getenv("ORTOOL_RESTART"))
		for(const char* p = restart; p && *p; p = std::strchr(p, ',') ? std::strchr(p, ',') + 1 : nullptr)
		{
			char* end = nullptr;
			long tick = std::strtol(p, &end, 10);
			if(end == p || tick < 0)
				throw std::runtime_error("ORTOOL_RESTART expects <tick>[:<mode>][,...]");
			std::optional<unsigned> restart_kind;
			if(*end == ':')
			{
				char* mode_end = nullptr;
				long m = std::strtol(end + 1, &mode_end, 10);
				if(mode_end == end + 1 || (m != 2 && m != 4))
					throw std::runtime_error("ORTOOL_RESTART mode must be 2 or 4");
				restart_kind = unsigned(m);
				end = mode_end;
			}
			if(*end != '\0' && *end != ',')
				throw std::runtime_error("ORTOOL_RESTART expects <tick>[:<mode>][,...]");
			restarts[int(tick)] = restart_kind;
		}
	// ORTOOL_COST=1: which actors' scripts take the most time over the run.
	std::map<std::uint32_t, std::int64_t> costs;
	if(std::getenv("ORTOOL_COST")) vm.think_costs = &costs;
	// ORTOOL_WRITES=node:offset,offset,...: every script write to those variables of that node
	// (byte offsets into its variable buffer, as `ortool brain` lists them), with the tick, the
	// actor whose script wrote it and the last script node run.
	int tick_now = 0;
	if(const char* writes = std::getenv("ORTOOL_WRITES"))
	{
		int node = std::atoi(writes);
		std::uint32_t so = 0;
		for(const auto& [s, n] : node_of)
			if(int(n) == node) so = s;
		std::uint32_t actor = so ? vm.actor_of(so) : 0;
		std::uint32_t mind = actor ? memory.u32(memory.u32(actor + 0x0C)) : 0;
		std::uint32_t block = mind ? memory.u32(mind + 0x0C) : 0;
		std::uint32_t buffer = block ? memory.u32(block + 8) : 0;
		std::vector<std::uint32_t> offsets;
		for(const char* p = std::strchr(writes, ':'); p && *p; p = std::strchr(p, ','))
			offsets.push_back(std::uint32_t(std::atoi(++p)));
		if(buffer)
			vm.on_write = [&, buffer, offsets, node](std::uint32_t self, std::uint32_t address, const game::value& v) {
				if(address < buffer || std::ranges::find(offsets, address - buffer) == offsets.end())
					return;
				auto writer = node_of.find(self);
				std::cout << std::format("tick {:>4}: node {} offset {} := {} ({:.2f}) by {} at node 0x{:08X}\n", tick_now, node, address - buffer,
					std::int32_t(v.word()), v.as_float(), writer != node_of.end() ? std::format("node {}", writer->second) : std::format("0x{:X}", self), vm.last_node());
			};
	}
	const bool wake_trace = std::getenv("ORTOOL_WAKE") != nullptr;
	std::vector<std::uint32_t> updated_order;
	if(std::getenv("ORTOOL_ORDER")) vm.on_update = [&](std::uint32_t self) { updated_order.push_back(self); };
	std::uint32_t last_wake_sector = 0xFFFFFFFF, thought_ticks = 0;
	int last_wake_flags = -1;
	std::size_t counter_ticks = 0;
	for(int f = 0; f < frames; f++)
	{
		updated_order.clear();
		tick_now = f;
		// ORTOOL_XFORM=node,node ORTOOL_XFORM_EVERY=n: those actors' transforms (type, position, the
		// lengths of the rotation rows and of the combined rows = the scale) every n ticks (card 160).
		if(const char* xf = std::getenv("ORTOOL_XFORM"))
		{
			const char* e = std::getenv("ORTOOL_XFORM_EVERY");
			int every = e ? std::max(1, std::atoi(e)) : 600;
			if(f % every == 0)
				for(const char* q = xf; q && *q; q = std::strchr(q, ',') ? std::strchr(q, ',') + 1 : nullptr)
				{
					std::size_t nd = std::size_t(std::atoi(q));
					if(nd >= tree.nodes().size()) continue;
					std::uint32_t xt = memory.u32(tree.node(nd).at.address() + 0x24);
					if(!xt || !memory.contains(xt, 0x58)) continue;
					auto len = [&](std::uint32_t at) { float a = memory.f32(at), b = memory.f32(at + 4), c = memory.f32(at + 8); return std::sqrt(a*a + b*b + c*c); };
					if(std::getenv("ORTOOL_XFORM_FULL"))
						for(std::uint32_t row = 0; row < 6; row++)
							std::cout << std::format("  {} row {}: {:.4f} {:.4f} {:.4f}\n", row < 3 ? "rot" : "combined", row % 3,
								memory.f32(xt + 0x10 + row * 12), memory.f32(xt + 0x14 + row * 12), memory.f32(xt + 0x18 + row * 12));
					std::cout << std::format("xform tick {:>5} node {}: type {} pos {:.3f},{:.3f},{:.3f} rot rows {:.5f} {:.5f} {:.5f} combined rows {:.5f} {:.5f} {:.5f}\n", f, nd, memory.u32(xt),
						memory.f32(xt + 4), memory.f32(xt + 8), memory.f32(xt + 12), len(xt + 0x10), len(xt + 0x1C), len(xt + 0x28), len(xt + 0x34), len(xt + 0x40), len(xt + 0x4C));
				}
		}
		auto [bit_first, bit_last] = custom_bits.equal_range(f);
		for(auto it = bit_first; it != bit_last; ++it)
		{
			const auto& write = it->second;
			auto so = tree.node(write.node).at.address();
			auto actor = write.variable < 0 ? vm.actor_of(so) : vm.get_variable(so, unsigned(write.variable)).word();
			if(vm.actor_of(actor)) actor = vm.actor_of(actor);
			auto standard = actor && memory.contains(actor + 4, 4) ? memory.u32(actor + 4) : 0;
			if(!standard || !memory.contains(standard + 0x24, 4)) throw std::runtime_error("custom-bit target has no standard game block");
			auto mask = 1u << (write.bit - 1);
			auto bits = memory.u32(standard + 0x24);
			memory.write<std::uint32_t>(standard + 0x24, write.value ? bits | mask : bits & ~mask);
			std::cout << std::format("tick {}: node {} variable {} custom bit {} := {}\n", f, write.node, write.variable, write.bit, write.value);
		}
		if(auto placed = camera_places.find(f); placed != camera_places.end() && camera_super)
			if(auto pose = game::global_placement(memory, camera_super))
			{
				for(unsigned k = 0; k < 3; ++k) pose->m[k][3] = placed->second[k];
				if(auto aimed = camera_aims.find(f); aimed != camera_aims.end())
				{
					vec3 y{};
					float length = 0;
					for(unsigned k = 0; k < 3; ++k) { y[k] = placed->second[k] - aimed->second[k]; length += y[k] * y[k]; }
					length = std::sqrt(length);
					if(length > 0) for(float& v : y) v /= length;
					float horizontal = std::hypot(y[0], y[1]);
					vec3 x = horizontal > 0 ? vec3{ y[1] / horizontal, -y[0] / horizontal, 0 } : vec3{ 1, 0, 0 };
					vec3 z{ x[1] * y[2], -x[0] * y[2], x[0] * y[1] - x[1] * y[0] };
					for(unsigned k = 0; k < 3; ++k) { pose->m[k][0] = x[k]; pose->m[k][1] = y[k]; pose->m[k][2] = z[k]; }
					auto& motion = vm.camera_motion();
					motion.aim = motion.look_at = motion.off = aimed->second;
					motion.previous_move = motion.previous_aim = {};
					motion.carry_angle = 0;
				}
				game::set_global_placement(memory, camera_super, *pose);
			}
		if(auto placed = places.find(f); placed != places.end())
		{
			// A debug teleport has no mechanics movement sample. Seed the camera's
			// target history at the new location so it does not average the old level
			// position into the first seconds of the reproduction.
			vm.camera_motion().tracked_target = 0;
			const auto* place_at = &placed->second;
			const float at[3] = { (*place_at)[0], (*place_at)[1], (*place_at)[2] };
			const float fx = std::cos((*place_at)[3] * 0.01745329f), fy = std::sin((*place_at)[3] * 0.01745329f);
			const float axes[9] = { -fy, fx, 0, -fx, -fy, 0, 0, 0, 1 }; // X, Y (his back), Z
			game::write_transform(memory, main_actor, at, axes); // also makes a type 1/2 a rotation
			std::cout << std::format("tick {:>4}: main actor placed at {:.2f} {:.2f} {:.2f}\n", f, (*place_at)[0], (*place_at)[1], (*place_at)[2]);
		}
		// A key held in several spans is down in any of them.
		std::array<bool, 256> down{};
		for(const held& h : holds)
			down[h.key] = down[h.key] || (f >= h.from && f < h.to);
		for(const held& h : holds)
			keys.set_key(h.key, down[h.key]);
		keys.step();
		game::update_save_ui(*saves, game::save_root(), keys.key(0xCB), keys.key(0xCD), keys.key(0x1C));
		std::vector<std::uint32_t> replay_actors;
		if(auto sample = camera_target_samples.find(f); sample != camera_target_samples.end())
		{
			const auto& s = sample->second;
			auto previous = game::global_placement(memory, main_actor);
			game::write_transform(memory, main_actor, s.position, s.axes);
			auto actor = vm.actor_of(main_actor);
			auto base = memory.u32(memory.u32(actor + 8));
			bool changed = !previous;
			for(unsigned k = 0; previous && k < 3; ++k)
			{
				changed |= previous->m[k][3] != s.position[k];
				for(unsigned axis = 0; axis < 3; ++axis) changed |= previous->m[k][axis] != s.axes[axis*3+k];
			}
			memory.write<std::uint32_t>(base + 0x0C, (memory.u32(base + 0x0C) & ~0x01000000u) | (changed ? 0x01000000u : 0));
			auto report = memory.u32(base + 0x150);
			memory.write(report + 4, s.contact);
			for(unsigned k = 0; k < 3; ++k)
			{
				memory.write<float>(report + 0x34 + 4*k, s.normal[k]);
				memory.write<float>(report + 0x114 + 4*k, s.speed[k]);
				memory.write<float>(report + 0x14C + 4*k, s.position[k]);
			}
			for(auto so : actors) if(so != main_actor) replay_actors.push_back(so);
			// Keep the replayed target in the sector pass even though its brain and
			// mechanics are omitted below. Otherwise crossing into a tunnel never
			// wakes its camera controllers.
			vm.update_activation(actors);
		}
		if(auto r = restarts.find(f); r != restarts.end())
		{
			vm.return_player_placement.reset();
			vm.return_camera_placement.reset();
			vm.restart_mode = r->second;
			vm.restart_requested = true;
			vm.stop_sounds_requested = true;
			if(r->second) std::cout << std::format("tick {:>4}: forcing level restart (mode {})\n", f, *r->second);
			else std::cout << std::format("tick {:>4}: forcing level restart\n", f);
		}
		try
		{
			game::step(vm, replay_actors.empty() ? actors : replay_actors, [&](std::uint32_t self, const std::exception& e) {
				errors.try_emplace(node_of[self], std::format("frame {}, node 0x{:08X}: {}", f, vm.last_node(), e.what()));
			});
			if(survey) survey_tick();
		}
		catch(const std::exception& e)
		{
			throw format_error(std::format("tick {}, outside the actors' scripts (last node 0x{:08X}): {}", f, vm.last_node(), e.what()));
		}
		if(std::getenv("ORTOOL_ORDER"))
		{
			std::cout << std::format("order tick {}:", f);
			for(auto so : vm.run_order)
			{
				auto actor = vm.actor_of(so), standard = actor ? memory.u32(actor + 4) : 0;
				auto node = node_of.find(so);
				std::cout << (node == node_of.end() ? std::format(" 0x{:X}", so) : std::format(" {}", node->second));
				if(standard)
					std::cout << std::format("{}[{:+d}]", memory.u8(standard + 0x28) ? "*" : "",
						std::int32_t(memory.u32(standard + 0x18) - vm.frame_number()));
			}
			std::cout << " | updated";
			for(auto so : updated_order)
			{
				auto node = node_of.find(so);
				std::cout << (node == node_of.end() ? std::format(" 0x{:X}", so) : std::format(" {}", node->second));
			}
			std::cout << "\n";
		}
		if(wake_trace)
		{
			if(vm.run_order_sector != last_wake_sector)
			{
				last_wake_sector = vm.run_order_sector;
				std::cout << std::format("wake tick {}: sector 0x{:X}, order", f, last_wake_sector);
				for(auto so : vm.run_order)
					if(node_of.contains(so)) std::cout << " " << node_of[so];
				std::cout << "\n";
			}
			if(traced)
			{
				auto standard = memory.u32(traced + 4);
				auto flags = standard ? memory.u8(standard + 0x29) : 0;
				thought_ticks += standard && memory.u32(standard + 0x18) == vm.frame_number();
				if(last_wake_flags != flags || f == frames - 1)
				{
					last_wake_flags = flags;
					std::cout << std::format("wake tick {}: node {} flags 0x{:02X}, updated ticks {}, removed {}\n", f, *trace, flags, thought_ticks, vm.removed(traced_super));
				}
			}
			// The Lum/cage number slots (Fix HUD script), rather than health bars.
			bool counters = false;
			for(std::size_t slot : { 15u, 16u })
			{
				const auto& number = vm.screen_text().at(slot);
				counters |= number.used && number.alpha > 0;
			}
			counter_ticks += counters;
			if(f == frames - 1) std::cout << std::format("wake HUD: counters visible on {} of {} ticks\n", counter_ticks, frames);
		}
		if(camera_visibility && camera_super)
			game::update_camera_visibility(vm, camera_super, 4.f / 3.f);
		else
		{
			// Without a visibility pass, clear the fresh-wake bit so visibility-gated
			// actors can run. This remains the default for headless script diagnostics.
			auto in_view = [&](std::uint32_t so) {
				if(!vm.active(so)) return;
				auto standard = memory.u32(vm.actor_of(so) + 4);
				memory.write<std::uint32_t>(standard + 0x24, memory.u32(standard + 0x24) & ~0x800u);
			};
			for(auto so : actors) in_view(so);
			for(auto so : vm.generated().alive()) in_view(so);
		}
		// ORTOOL_ACTION=<hex offset in Fix block 06/00>: that input action's counter every tick
		// (+0x0C; 1 on the press tick), as `ortool input` lists them, e.g. CB4.
		if(const char* action = std::getenv("ORTOOL_ACTION"))
			if(const auto* block = files.memory.find(block_id{ 6, 0 }))
			{
				std::uint32_t at = block->base + std::uint32_t(std::strtoul(action, nullptr, 16));
				std::cout << std::format("tick {:>4}: input action +0x{} counter {}\n", f, action, memory.read<std::int32_t>(at + 0x0C));
			}
		// ORTOOL_COVERS=1: one-draw black rectangles, including their game-clock birth time.
		if(std::getenv("ORTOOL_COVERS"))
		{
			float alpha = 0;
			double born = 0;
			for(const auto& rectangle : vm.particles().screen_rectangles())
				if(rectangle.first[0] <= 0 && rectangle.first[1] <= 0 &&
					rectangle.second[0] >= 100 && rectangle.second[1] >= 100 && rectangle.alpha > alpha)
				{ alpha = rectangle.alpha; born = rectangle.born; }
			std::cout << std::format("tick {}: cover alpha {} born {} clock {} paused {}\n", f, alpha, born, vm.clock(), vm.paused());
		}
		// ORTOOL_VARS=node:i,j,...: those designer variables of the node after the first tick.
		// ORTOOL_VARS=node:a,b,... prints those variables at tick 1, and with ORTOOL_VARS_EVERY=n every n ticks.
		static const int vars_every = std::getenv("ORTOOL_VARS_EVERY") ? std::max(1, std::atoi(std::getenv("ORTOOL_VARS_EVERY"))) : 0;
		if(const char* vars = std::getenv("ORTOOL_VARS"); vars && (f == 1 || (vars_every && f % vars_every == 0)))
		{
			int node = std::atoi(vars);
			for(const char* p = std::strchr(vars, ':'); p && *p; p = std::strchr(p, ','))
			{
				int index = std::atoi(++p);
				std::uint32_t so = 0;
				for(const auto& [s, n] : node_of)
					if(int(n) == node) so = s;
				auto v = vm.get_variable(so, std::uint32_t(index));
				std::cout << std::format("tick {:>4}: node {} var{}: type {} word {} ({:.3f}; {:.3f} {:.3f} {:.3f})\n", f, node, index, int(v.type),
					std::int32_t(v.word()), v.as_float(), v.component(0), v.component(1), v.component(2));
			}
		}
		// ORTOOL_HP=node: that actor's hit points and maximum (standard game +0x21/+0x22, which many
		// scripts use as a message box: procedure 6 posts, function 46 reads) and whether its brain
		// runs, whenever they change.
		if(const char* hp_node = std::getenv("ORTOOL_HP"))
		{
			static std::string last;
			for(const auto& [s, n] : node_of)
				if(int(n) == std::atoi(hp_node))
				{
					std::uint32_t actor = vm.actor_of(s);
					std::uint32_t standard = actor ? memory.u32(actor + 4) : 0;
					std::uint32_t dynamics = actor ? memory.u32(actor + 8) : 0, base = dynamics ? memory.u32(dynamics) : 0;
					std::string now = standard ? std::format("hp {} max {} brain {} removed {} dynamics +8 0x{:X} +C 0x{:X} +1D8 {}", memory.u8(standard + 0x21), memory.u8(standard + 0x22),
						vm.brain_runs(s), vm.removed(s), base ? memory.u32(base + 8) : 0, base ? memory.u32(base + 0xC) : 0, base && (memory.u32(base + 0xC) & 6) && memory.contains(base + 0x1D8, 1) ? memory.u8(base + 0x1D8) : 0) : "no standard block";
					if(now != last) std::cout << std::format("tick {:>4}: node {} {}\n", f, n, now);
					last = now;
				}
		}
		// ORTOOL_REMOVE=node,node@tick: take those actors out at that tick, as procedure 139 does (to
		// stand in for the player destroying them, e.g. Bast_22's three cage locks 10,12,13).
		if(const char* removal = std::getenv("ORTOOL_REMOVE"))
			if(const char* at = std::strchr(removal, '@'); at && std::atoi(at + 1) == f)
				for(const char* p = removal; p < at; p = std::strchr(p, ',') ? std::strchr(p, ',') + 1 : at)
				{
					int node = std::atoi(p);
					for(const auto& [s, n] : node_of)
						if(int(n) == node) { vm.remove(s); std::cout << std::format("tick {:>4}: removed node {}\n", f, node); }
				}
		// The sounds the scripts and animations asked for this tick (ORTOOL_SOUNDS=1 lists them).
		for(const auto& sound : vm.take_sounds())
			if(std::getenv("ORTOOL_SOUNDS"))
				std::cout << std::format("tick {:>4}: sound 0x{:08X} from node {} (procedure {}, selector {}): {}\n", f, sound.event,
					node_of.contains(sound.source) ? std::to_string(node_of[sound.source]) : std::string("generated"), sound.procedure, sound.selector, describe_sound(game, sound.event));
		// Collision events another actor sent (procedures 232..234: a shot's hit), as they arrive.
		for(std::uint32_t so : actors)
		{
			std::uint32_t actor = vm.actor_of(so);
			std::uint32_t set = actor && memory.contains(actor + 0x14, 4) ? memory.u32(actor + 0x14) : 0;
			std::uint8_t priority = set && memory.contains(set, 0x68) ? memory.u8(set + 0x65) : 0;
			if(priority && priority != event_last[so])
				std::cout << std::format("tick {:>4}: node {} gets event priority {}, byte {}, number {:.2f}\n", f, node_of[so], priority, memory.u8(set + 0x64), memory.f32(set + 0x5C));
			event_last[so] = priority;
		}
		// A script that writes through a wrong address can break an actor's own links.
		for(std::uint32_t so : actors)
		{
			std::uint32_t actor = memory.u32(so + 4);
			std::uint32_t data = actor && memory.contains(actor, 4) ? memory.u32(actor) : 0;
			if(data && !memory.contains(data, 4))
				throw format_error(std::format("tick {}: node {}'s 3D data pointer is now 0x{:X} (last node 0x{:08X})", f, node_of[so], data, vm.last_node()));
			std::uint32_t brain = actor && memory.contains(actor + 0xC, 4) ? memory.u32(actor + 0xC) : 0;
			std::uint32_t mind = brain && memory.contains(brain, 4) ? memory.u32(brain) : 0;
			if(brain && (!memory.contains(brain, 4) || (mind && !memory.contains(mind, 0x10))))
				throw format_error(std::format("tick {}: node {}'s brain 0x{:X} -> mind 0x{:X} (last node 0x{:08X})", f, node_of[so], brain, mind, vm.last_node()));
			for(std::uint32_t k = 0; mind && k < 4; k++)
				if(std::uint32_t p = memory.u32(mind + k * 4); p && !memory.contains(p, 4))
					throw format_error(std::format("tick {}: node {}'s mind +0x{:X} is now 0x{:X} (last node 0x{:08X})", f, node_of[so], k * 4, p, vm.last_node()));
		}
		// ORTOOL_ACTOR_SURFACES=1: counts and bounds of the live actor triangles at the last tick.
		if(std::getenv("ORTOOL_ACTOR_SURFACES") && f == frames - 1)
		{
			struct bounds { std::size_t count = 0; vec3 low{}, high{}; };
			std::map<std::size_t, bounds> summary;
			for(const auto& tri : game::actor_collision_triangles(vm, main_actor))
			{
				auto& box = summary[tri.node];
				for(const auto& p : tri.corners)
					for(std::size_t k = 0; k < 3; k++)
					{
						if(!box.count && &p == &tri.corners[0]) box.low[k] = box.high[k] = p[k];
						else { box.low[k] = std::min(box.low[k], p[k]); box.high[k] = std::max(box.high[k], p[k]); }
					}
				box.count++;
			}
			if(traced)
			{
				std::uint32_t standard = memory.u32(traced + 4);
				std::cout << std::format("surface owner node {}: flags 0x{:X}, custom 0x{:X}, class {}, removed {}\n", *trace,
					memory.u32(traced_super + 0x30), standard ? memory.u32(standard + 0x24) : 0,
					standard ? memory.u8(standard + 0x28) : 0, vm.removed(traced_super));
			}
			for(const auto& [owner, box] : summary)
				std::cout << std::format("actor surfaces node {}: {} triangles, bounds {:.4f} {:.4f} {:.4f} to {:.4f} {:.4f} {:.4f}\n",
					node_of[std::uint32_t(owner)], box.count, box.low[0], box.low[1], box.low[2], box.high[0], box.high[1], box.high[2]);
		}
		// ORTOOL_CONTACTS=1: the traced actor's feet, contact word and supporting actor each tick.
		if(traced && std::getenv("ORTOOL_CONTACTS"))
		{
			std::uint32_t dynamics = memory.u32(traced + 8);
			std::uint32_t base = dynamics ? memory.u32(dynamics) : 0;
			std::uint32_t report = base ? memory.u32(base + 0x150) : 0;
			if(auto p = game::global_placement(memory, traced_super))
				std::cout << std::format("tick {:>4}: contacts at {:.4f} {:.4f} {:.4f}, word 0x{:X}, support 0x{:X}\n", f,
					p->m[0][3], p->m[1][3], p->m[2][3], report ? memory.u32(report + 4) : 0,
					base && memory.contains(base + 0x284, 4) ? memory.u32(base + 0x284) : 0);
			// Every slot with a contact: its normal (+0xC), point (+0x18) and surface flags (material +0xC -> +2).
			if(report && memory.u32(report + 4))
				for(std::uint32_t slot = 0; slot < 6; slot++)
				{
					const std::uint32_t at = report + 8 + slot * 0x28;
					if(!memory.contains(at, 0x28)) break;
					const std::uint32_t material = memory.u32(at + 0x20);
					if(!material || material == 0xCDCDCDCD) continue;
					const std::uint32_t collide = memory.contains(material + 0xC, 4) ? memory.u32(material + 0xC) : 0;
					const std::uint32_t flags = collide && collide != 0xFFFFFFFF && memory.contains(collide + 2, 2) ? memory.read<std::uint16_t>(collide + 2) : 0;
					std::cout << std::format("tick {:>4}:   slot {} normal {:.3f} {:.3f} {:.3f} point {:.2f} {:.2f} {:.2f} surface 0x{:X}\n", f, slot,
						memory.f32(at + 4), memory.f32(at + 8), memory.f32(at + 0xC), memory.f32(at + 0x10), memory.f32(at + 0x14), memory.f32(at + 0x18), flags);
				}
			}
			// ORTOOL_DYNAMICS=n: every n ticks, the traced actor's dynamics flags, end flags, proposed
			// speed (+0x30), speed (+0x3C), gravity (+0x10) and contact coefficient (+0x174).
			if(const char* every = std::getenv("ORTOOL_DYNAMICS"); traced && every && f % std::max(1, std::atoi(every)) == 0)
			{
				std::uint32_t dynamics = memory.u32(traced + 8);
				std::uint32_t base = dynamics ? memory.u32(dynamics) : 0;
				if(base && memory.contains(base, 0x178))
					std::cout << std::format("tick {:>4}: dynamics flags 0x{:X} end 0x{:X}, proposed {:.2f} {:.2f} {:.2f}, speed {:.2f} {:.2f} {:.2f}, gravity {:.2f}, coefficient {:.3f}\n",
						f, memory.u32(base + 8), memory.u32(base + 0xC), memory.f32(base + 0x30), memory.f32(base + 0x34), memory.f32(base + 0x38),
						memory.f32(base + 0x3C), memory.f32(base + 0x40), memory.f32(base + 0x44), memory.f32(base + 0x10), memory.f32(base + 0x174));
				if(auto p = game::global_placement(memory, traced_super))
					std::cout << std::format("tick {:>4}: facing -Y {:.3f} {:.3f} {:.3f}, stick (field 11) {:.3f} {:.3f} {:.3f} length {:.1f}\n", f,
						-p->m[0][1], -p->m[1][1], -p->m[2][1], vm.movement.vector[0], vm.movement.vector[1], vm.movement.vector[2], vm.movement.real_a);
		}
		if(traced)
		{
			auto now = state_of(traced);
			if(now != last)
				std::cout << std::format("tick {:>4}: playing 0x{:X}, asked 0x{:X}, behaviour 0x{:X}, reflex 0x{:X}{}\n", f, std::get<0>(now), std::get<1>(now), std::get<2>(now), std::get<3>(now),
					vm.removed(tree.node(*trace).at.address()) ? " (removed)" : "");
			last = now;
			watch(traced_super, "traced", 97);
			if(traced_super != main_actor)
				watch(main_actor, "main", 115);
			// ORTOOL_EVERY=n: the position every n ticks instead of every 30.
			static const int every = std::getenv("ORTOOL_EVERY") ? std::max(1, std::atoi(std::getenv("ORTOOL_EVERY"))) : 30;
			if(f % every == 0)
			{
				if(auto p = game::global_placement(memory, tree.node(*trace).at.address()))
				{
					std::uint32_t data = memory.u32(memory.u32(tree.node(*trace).at.address() + 4));
					std::cout << std::format("tick {:>4}: at {:.2f} {:.2f} {:.2f}", f, p->m[0][3], p->m[1][3], p->m[2][3]);
					if(std::getenv("ORTOOL_TRANSFORMS"))
						std::cout << std::format(", scale {:.9g}, axes [{:.6g} {:.6g} {:.6g}; {:.6g} {:.6g} {:.6g}; {:.6g} {:.6g} {:.6g}]",
							p->uniform_scale(), p->m[0][0], p->m[1][0], p->m[2][0], p->m[0][1], p->m[1][1], p->m[2][1], p->m[0][2], p->m[1][2], p->m[2][2]);
					if(every != 30 && data && memory.contains(data + game::data_3d::playback_rate, 1))
						std::cout << std::format(", animation clock {} ms at rate {}", memory.u32(data + 0xC0), memory.u8(data + game::data_3d::playback_rate));
					std::cout << "\n";
				}
				if(every == 30 && traced_super != main_actor)
					if(auto p = game::global_placement(memory, main_actor))
					{
						std::uint32_t actor = memory.u32(main_actor + 4);
						std::uint32_t mind = memory.u32(memory.u32(actor + 0x0C));
						std::cout << std::format("tick {:>4}: main actor at {:.2f} {:.2f} {:.2f}, state 0x{:X}, behaviour 0x{:X}, custom bits 0x{:X}, super object flags 0x{:X}, brain runs {}, mechanics runs {}\n",
							f, p->m[0][3], p->m[1][3], p->m[2][3], memory.u32(memory.u32(actor) + 4), memory.u32(memory.u32(mind + 4) + 8),
							memory.u32(memory.u32(actor + 4) + 0x24), memory.u32(main_actor + 0x30), vm.brain_runs(main_actor), vm.mechanics_runs(main_actor));
					}
			}
				// Actors the scripts created (shots): where each is, and its behaviour.
				for(std::uint32_t so : vm.generated().alive())
				{
					std::uint32_t brain = memory.u32(vm.actor_of(so) + 0x0C);
					std::uint32_t mind = brain ? memory.u32(brain) : 0;
					std::uint32_t normal = mind ? memory.u32(mind + 4) : 0;
					if(!normal) continue; // Screen-only generated actors have no behaviour/variables.
					std::uint32_t behaviour = normal ? memory.u32(normal + 8) : 0;
					std::string variables;
					try
					{
						variables = std::format("var1 {} var3 {} var16 {}", vm.get_variable(so, 1).as_int(), vm.get_variable(so, 3).as_int(), vm.get_variable(so, 16).as_float());
					}
					catch(const std::exception&) { variables = "no script variables"; }
					if(auto p = game::global_placement(memory, so))
						std::cout << std::format("tick {:>4}: generated 0x{:X} at {:.2f} {:.2f} {:.2f}, behaviour 0x{:X}, state 0x{:X}, {}\n", f, so, p->m[0][3], p->m[1][3], p->m[2][3], behaviour, memory.u32(memory.u32(vm.actor_of(so)) + 4), variables);
					for(const auto& [k, n] : vm.missing_by_actor[so])
						std::cout << std::format("   missing {} {} x{}\n", k.first, k.second, n);
				}
		}
		// ORTOOL_SHOTS=1: each generated actor's trajectory and chosen homing target every tick,
		// even without a traced node. This is read-only; it does not replace any script handler.
		if(std::getenv("ORTOOL_SHOTS"))
			for(const auto& slot : vm.generated().slots())
			{
				if(slot.creator != main_actor || vm.removed(slot.super_object))
					continue;
				std::uint32_t so = slot.super_object;
				auto p = game::global_placement(memory, so);
				if(!p)
					continue;
				game::value target = vm.get_variable(so, 22), speed = vm.get_variable(so, 13);
				std::uint32_t target_so = vm.super_object_of(target.word());
				std::uint32_t sector = vm.sector_at({ p->m[0][3], p->m[1][3], p->m[2][3] });
				std::cout << std::format("tick {:>4}: shot 0x{:X} at {:.4f} {:.4f} {:.4f}, velocity {:.4f} {:.4f} {:.4f}, target {}, sector 0x{:X}\n",
					f, so, p->m[0][3], p->m[1][3], p->m[2][3], speed.component(0), speed.component(1), speed.component(2),
					node_of.contains(target_so) ? std::to_string(node_of[target_so]) : std::string("none"), sector);
			}
		// ORTOOL_TARGETS=1: after the last tick, the actors a shot may home in on (function 113 with
		// the shot's mask 32: custom bit 0x20 in standard game +0x24, and +0x29 bit 0 clear).
		if(std::getenv("ORTOOL_TARGETS") && f == frames - 1)
			for(std::uint32_t so : actors)
			{
				std::uint32_t actor = vm.actor_of(so);
				std::uint32_t standard = actor && memory.contains(actor + 4, 4) ? memory.u32(actor + 4) : 0;
				if(!standard || !memory.contains(standard + 0x24, 8) || !(memory.u32(standard + 0x24) & 0x20))
					continue;
				auto p = game::global_placement(memory, so);
				std::cout << std::format("target node {:>3}: custom 0x{:08X}{}{} at {}\n", node_of[so], memory.u32(standard + 0x24),
					memory.u8(standard + 0x29) & 1 ? " (excluded by +0x29)" : "", vm.removed(so) ? " (removed)" : "",
					p ? std::format("{:.1f} {:.1f} {:.1f}", p->m[0][3], p->m[1][3], p->m[2][3]) : std::string("?"));
			}
		if(camera_trace && camera_object)
		{
			auto at3 = [&](std::uint32_t at) {
				if(!memory.contains(at, 12))
					return std::array<float, 3>{};
				return std::array<float, 3>{ memory.f32(at), memory.f32(at + 4), memory.f32(at + 8) };
			};
			auto vec = [](const std::array<float, 3>& v) {
				return std::format("{:.2f} {:.2f} {:.2f}", v[0], v[1], v[2]);
			};
			std::uint32_t current = memory.contains(camera_object + 4, 4) ? memory.u32(camera_object + 4) : 0;
			std::uint32_t override_ = memory.contains(camera_object + 0x0C, 4) ? memory.u32(camera_object + 0x0C) : 0;
			bool in_override = (memory.u8(camera_object + 0x74) & 1) != 0;
			std::uint32_t block = in_override ? override_ : current;
			bool have_block = block && memory.contains(block, 0x7C);
			std::uint32_t target = have_block ? memory.u32(block + 0x68) : 0;
			std::uint16_t flags70 = have_block ? memory.read<std::uint16_t>(block + 0x70) : 0;
			std::uint16_t flags72 = have_block ? memory.read<std::uint16_t>(block + 0x72) : 0;
			// Rayman and the camera, as the solve sees them: his +Y axis is the reference the camera
			// direction is measured from, and the camera's -Y is where it looks.
			std::uint32_t rayman = main_actor ? memory.u32(main_actor + 0x24) : 0;
			std::array<float, 3> rayman_at{}, rayman_y{};
			if(rayman && memory.contains(rayman, 0x58))
			{
				rayman_at = at3(rayman + 4);
				rayman_y = at3(rayman + 0x1C);
			}
			std::uint32_t transform = camera_super ? memory.u32(camera_super + 0x24) : 0;
			std::array<float, 3> eye{}, forward{};
			float yaw = 0, pitch = 0;
			if(transform && memory.contains(transform, 0x58))
			{
				eye = at3(transform + 4);
				std::array<float, 3> y = at3(transform + 0x1C);
				float l = std::sqrt(y[0] * y[0] + y[1] * y[1] + y[2] * y[2]);
				if(l > 1e-6f)
				{
					forward = { -y[0] / l, -y[1] / l, -y[2] / l };
					yaw = std::atan2(forward[1], forward[0]) * 57.29578f;
					pitch = std::asin(std::clamp(forward[2], -1.0f, 1.0f)) * 57.29578f;
				}
			}
			const game::camera_state& state = vm.camera_motion();
			const auto& t = state.trace;
			auto precise = [](const auto& v) { return std::format("{:.6f} {:.6f} {:.6f}", v[0], v[1], v[2]); };
			std::cout << std::format("mechanics tick {}: flags {} eye {} actual_move {} wanted_move {} look {} speed {:.6f} ramp {:.6f} arrive {:.6f} turn {:.6f} turn_ramp {:.6f} turn_arrive {:.6f} carry {:.6f}\n",
				f, state.flags, precise(eye), precise(state.previous_move), precise(state.move), precise(state.look_at),
				state.speed, state.speed_ramp, state.arrive, state.turn_speed, state.turn_ramp, state.turn_arrive, state.carry_angle);
			std::cout << std::format("solve tick {}: block18..34 {:.3f} {:.3f} {:.3f} {:.3f} {:.3f} {:.3f} {:.3f} {:.3f} f70 {:X} f72 {:X} mode {} swing {:02X} savedgap {:.4f} yaw {:.4f} gap {:.4f} report {:02X} globals {:X} waypoint {} focus {} view_blocked {} wanted_blocked {} wanted {}",
				f, t.block[0], t.block[1], t.block[2], t.block[3], t.block[4], t.block[5], t.block[6], t.block[7],
				unsigned(t.flags70), unsigned(t.flags72), t.mode, unsigned(t.swing & 255), t.swing_gap, t.yaw, t.gap, t.report, t.global_flags, t.waypoint, t.focus, t.view_blocked, t.wanted_blocked, vec(t.wanted));
			for(int i = 0; i < t.candidates; ++i)
				std::cout << std::format(" candidate{} {} reject {}", i, vec(t.candidate[i]), t.rejected[i]);
			std::cout << std::format(" radius {:.3f} search_mask {} search_count {} search_rank {} relocated {}\n",
				t.collision_radius, t.search_mask, t.search_candidates, t.search_rank, t.relocated);
			std::cout << std::format(
				"cam tick {:>4}: block {} tgt 0x{:X} f70 0x{:X} f72 0x{:X} A {} B {} cam28 {} cam40 {} cam4C {}"
				" | look {} off {} aim {} back {} move {}"
				" | ray {} rY {} | eye {} yaw {:.1f} pitch {:.1f}\n",
				f, in_override ? "ovr" : "cur", target, unsigned(flags70), unsigned(flags72),
				vec(at3(block + 0x00)), vec(at3(block + 0x0C)), vec(at3(camera_object + 0x28)), vec(at3(camera_object + 0x40)), vec(at3(camera_object + 0x4C)),
				vec(state.look_at), vec(state.off), vec(state.aim), vec(state.back), vec(state.move),
				vec(rayman_at), vec(rayman_y), vec(eye), yaw, pitch);
		}
	}
	for(std::size_t i = 0; i < brains.actors.size(); i++)
	{
		const actor_brain& b = brains.actors[i];
		const ai_model& m = brains.model(b);
		auto after = snapshot(b);
		auto behaviour_index = [&](std::uint32_t at) -> std::string {
			for(std::size_t k = 0; k < m.behaviours.size(); k++)
				if(m.behaviours[k].at.address() == at)
					return std::to_string(k);
			return std::format("0x{:X}", at);
		};
		actor a = read_actor(files.memory, tree, bank, b.node);
		auto state_text = [&](std::uint32_t at) -> std::string {
			for(std::size_t k = 0; k < a.state_at.size(); k++)
				if(a.state_at[k].address() == at)
					return a.states[k] ? std::format("{} (animation {})", k, *a.states[k]) : std::format("{} (no animation)", k);
			return std::format("0x{:X}", at);
		};
		if(after != before[i])
			std::cout << std::format("node {:>4}: behaviour {} -> {}, state {} -> {}{}\n", b.node,
				behaviour_index(before[i].first), behaviour_index(after.first), state_text(before[i].second), state_text(after.second),
				vm.removed(tree.node(b.node).at.address()) ? ", removed" : "");
	}
	if(survey)
		for(std::size_t i = 0; i < brains.actors.size(); i++)
		{
			const surveyed& s = survey_of[i];
			std::cout << std::format("survey node {} bits 0x{:08X} gate 0x{:02X} at {:.1f} {:.1f} {:.1f} moved {:.2f} behaviours {} states {}{}\n",
				brains.actors[i].node, s.bits, s.gate, s.start[0], s.start[1], s.start[2], s.farthest, s.behaviour_changes, s.state_changes,
				vm.removed(tree.node(brains.actors[i].node).at.address()) ? " removed" : "");
		}
	for(const auto& [node, e] : errors)
		std::cout << std::format("node {:>4} stopped: {}\n", node, e);
	std::cout << std::format("{} particles\n", vm.particles().all().size());
	// ORTOOL_TEXT=1: every screen text slot in use at the end.
	if(std::getenv("ORTOOL_TEXT"))
		for(std::size_t slot = 0; slot < game::screen_text::slot_count; slot++)
			if(vm.screen_text().at(slot).used)
				std::cout << std::format("  text slot {}: \"{}\"\n", slot, vm.screen_text().at(slot).text);
	// ORTOOL_PARTICLES=1: the live particles at the end, counted by flag word.
	if(std::getenv("ORTOOL_PARTICLES"))
	{
		std::map<std::uint32_t, int> by_flags;
		for(const auto& p : vm.particles().all()) by_flags[p.flags]++;
		for(const auto& [flags, count] : by_flags) std::cout << std::format("  flags {:#010x}: {}\n", flags, count);
	}
	if(vm.quit_requested)
		std::cout << "the scripts asked to quit\n";
	if(!vm.level_request.empty())
		std::cout << std::format("the scripts asked for level {}\n", vm.level_request);
	if(!costs.empty())
	{
		std::vector<std::pair<std::int64_t, std::uint32_t>> ranked;
		std::int64_t total = 0;
		for(const auto& [so, ns] : costs) { ranked.push_back({ ns, so }); total += ns; }
		std::ranges::sort(ranked, std::greater<>());
		std::cout << std::format("scripts: {:.2f} ms a tick on average; costliest actors:\n", total / 1e6 / std::max(frames, 1));
		for(std::size_t i = 0; i < ranked.size() && i < 12; i++)
			std::cout << std::format("  node {:>4}: {:.3f} ms a tick ({:.0f}%)\n", node_of.contains(ranked[i].second) ? int(node_of[ranked[i].second]) : -1,
				ranked[i].first / 1e6 / std::max(frames, 1), 100.0 * ranked[i].first / std::max<std::int64_t>(total, 1));
	}
	std::vector<std::pair<std::size_t, std::string>> missing;
	for(const auto& [what, n] : vm.missing)
		missing.push_back({ n, std::format("{} {}", what.first, what.second) });
	std::ranges::sort(missing, std::greater<>());
	if(trace)
	{
		std::vector<std::pair<std::size_t, std::string>> own;
		if(auto it = vm.missing_by_actor.find(tree.node(*trace).at.address()); it != vm.missing_by_actor.end())
			for(const auto& [what, n] : it->second)
				own.push_back({ n, std::format("{} {}", what.first, what.second) });
		std::ranges::sort(own, std::greater<>());
		std::cout << std::format("node {} reached {} missing handlers:", *trace, own.size());
		for(std::size_t i = 0; i < own.size(); i++)
			std::cout << std::format("{}{} x{}", i % 6 ? ", " : "\n  ", own[i].second, own[i].first);
		std::cout << "\n";
	}
	std::cout << std::format("{} handlers missing:", missing.size());
	for(std::size_t i = 0; i < missing.size(); i++)
		std::cout << std::format("{}{} x{}", i % 6 ? ", " : "\n  ", missing[i].second, missing[i].first);
	std::cout << "\n";
	for(const auto& [what, count] : vm.missing)
	{
		std::size_t actor_count = 0;
		for(const auto& [actor, handlers] : vm.missing_by_actor)
			if(handlers.contains(what)) ++actor_count;
		std::cout << std::format("missing actors: {} {} {}\n", what.first, what.second, actor_count);
	}
	return EXIT_SUCCESS;
}

// A save slot number, 1 to game::max_save_slots (our save folder keeps more than the game's three).
static unsigned parse_save_slot(const std::string& text)
{
	unsigned slot = 0;
	const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), slot);
	if(error != std::errc{} || end != text.data() + text.size() || slot < 1 || slot > game::max_save_slots)
		throw std::runtime_error(std::format("save slot must be 1 to {}", game::max_save_slots));
	return slot;
}

static int cmd_mksave(const std::string& name, const std::string& slot_text, const std::string& extra)
{
	const unsigned slot_number = parse_save_slot(slot_text);
	const char* root = std::getenv("OPENRAYMAN_GAME_DIR");
	if(!root || !*root) throw std::runtime_error("set OPENRAYMAN_GAME_DIR");
	if(name.empty() || !std::ranges::all_of(name, [](unsigned char c) { return std::isalnum(c) || c == '_'; })) throw std::runtime_error("invalid level name");
	auto game = require_game(root);
	auto dest = fs::weakly_canonical(game::save_root() / ("Slot" + std::to_string(slot_number)));
	auto game_root = fs::weakly_canonical(game.data_dir());
	if(game_root.filename() == "Data" || game_root.filename() == "data") game_root = game_root.parent_path();
	auto inside_game = [&](const fs::path& path) {
		auto target = fs::weakly_canonical(path).wstring();
		auto base = game_root.wstring();
#ifdef _WIN32
		std::ranges::transform(target, target.begin(), [](wchar_t c) { return std::towlower(c); });
		std::ranges::transform(base, base.begin(), [](wchar_t c) { return std::towlower(c); });
#endif
		return target == base || (target.size() > base.size() && target.compare(0, base.size(), base) == 0 && (target[base.size()] == L'/' || target[base.size()] == L'\\'));
	};
	if(inside_game(dest) || inside_game(dest / "General.sav") || inside_game(dest / (name + "_0.sav"))) throw std::runtime_error("save destination must be outside the game folder");
	auto files = load_level_files(game, name);
	auto header = read_level_header(files);
	scene tree(files.memory, header);
	auto registry = read_save_registry(files.memory, header, tree);
	game::live_memory memory(files.memory);
	game::interpreter vm(memory, header.main_actor ? header.main_actor->address() : 0);
	std::vector<std::uint32_t> actors;
	for(const auto& a : header.placements) actors.push_back(a.super_object.address());
	for(auto bit : game::revisit_story_bits) vm.set_story_bit(actors, bit);
	for(std::size_t at = 0; at < extra.size();)
	{
		auto end = extra.find(',', at);
		auto item = extra.substr(at, end == std::string::npos ? end : end - at);
		std::size_t used = 0; auto bit = std::stoul(item, &used);
		if(used != item.size() || !vm.set_story_bit(actors, std::uint32_t(bit))) throw std::runtime_error("invalid story bit");
		if(end == std::string::npos) break;
		at = end + 1;
		if(at == extra.size()) throw std::runtime_error("invalid story bit");
	}
	game::apply_revisit_state(vm, tree, name);
	auto general = game::capture_save_entries(memory, registry.general, registry.general_size);
	auto level = game::capture_save_entries(memory, registry.level, registry.level_size);
	fs::create_directories(dest);
	save_file::write(dest / "General.sav", general);
	save_file::write(dest / (name + "_0.sav"), level);
	std::cout << "Wrote mock save to " << dest.string() << "\n";
	return EXIT_SUCCESS;
}

static int cmd_save(const fs::path& folder, const std::string& slot_text)
{
	const unsigned slot_number = parse_save_slot(slot_text);
	auto game = require_game(folder);
	auto slot = save_slot_folder(game::save_root(), slot_number);
	auto files = load_level_files(game, "Learn_10");
	auto header = read_level_header(files);
	scene tree(files.memory, header);
	auto registry = read_save_registry(files.memory, header, tree);
	auto print = [](const fs::path& path, const std::vector<save_entry>& entries, std::size_t expected) {
		save_file save(path);
		if(save.bytes.size() != expected) throw std::runtime_error(std::format("save registry size mismatch: {}: decoded {}, registry {}", path.filename().string(), save.bytes.size(), expected));
		std::cout << path.filename().string() << ": " << save.bytes.size() << " decoded bytes, checksum " << unsigned(save.checksum) << "\n";
		std::vector<unsigned> story;
		for(const auto& e : entries)
		{
			binary_reader r(std::span<const std::byte>(save.bytes).subspan(e.offset, e.bit ? 1 : e.size));
			std::uint32_t value = e.bit || e.size == 1 ? r.u8() : e.size == 2 ? r.u16() : r.u32();
			if(e.variable == 42 && e.element && e.fix_actor)
			{
				for(unsigned b = 0; b < 32; ++b)
					if(value & (1u << b)) story.push_back(*e.element * 32 + b + 1);
				continue;
			}
			std::cout << "  offset " << e.offset;
			if(e.bit) std::cout << " bit " << *e.bit;
			else std::cout << " size " << e.size;
			if(e.fix_actor) std::cout << " Fix index " << *e.fix_actor;
			if(e.node) std::cout << " node " << *e.node;
			else std::cout << " always actor " << e.actor.block->id.to_string() << "+0x" << std::hex << e.actor.offset << std::dec;
			if(e.bit) std::cout << " out-of-world = " << ((value >> *e.bit) & 1u);
			else
			{
				if(e.standard_offset) std::cout << " standard+0x" << std::hex << *e.standard_offset << std::dec;
				else std::cout << " var" << e.variable;
				if(e.element) std::cout << "[" << *e.element << "]";
				std::cout << " type " << e.type << " = ";
				if(e.type == 7) { binary_reader f(std::span<const std::byte>(save.bytes).subspan(e.offset, e.size)); std::cout << f.f32(); }
				else if(e.type <= 1) std::cout << int(std::int8_t(value));
				else if(e.type == 3) std::cout << std::int16_t(value);
				else if(e.type == 5) std::cout << std::int32_t(value);
				else std::cout << value;
			}
			std::cout << "\n";
		}
		if(std::ranges::any_of(entries, [](const auto& e) { return e.variable == 42 && e.element && e.fix_actor; }))
		{
			std::ranges::sort(story);
			std::cout << "  Fix actor 6 var42 story bits (offset 11, 180 bytes, reversed words):";
			for(auto bit : story) std::cout << " " << bit;
			std::cout << "\n";
		}
	};

	auto general = find_case_insensitive(slot, "General.sav");
	if(!general) throw std::runtime_error("selected slot has no General.sav");
	print(*general, registry.general, registry.general_size);
	for(const auto& name : game.game_dsb().levels)
	{
		auto path = find_case_insensitive(slot, name + "_0.sav");
		if(!path) continue;
		auto level = load_level_files(game, name);
		auto h = read_level_header(level);
		scene t(level.memory, h);
		auto reg = read_save_registry(level.memory, h, t);
		print(*path, reg.level, reg.level_size);
	}
	return EXIT_SUCCESS;
}

int main(int argc, char** argv)
{
	std::vector<std::string> args(argv + 1, argv + argc);
	if(args.empty() || args[0] == "help" || args[0] == "--help" || args[0] == "-h")
	{
		usage();
		return args.empty() ? EXIT_FAILURE : EXIT_SUCCESS;
	}

	try
	{
		const std::string& cmd = args[0];
		if(cmd == "mksave" && (args.size() == 3 || (args.size() == 5 && args[3] == "--story-bits"))) return cmd_mksave(args[1], args[2], args.size() == 5 ? args[4] : "");
		if(cmd == "save" && args.size() == 3) return cmd_save(args[1], args[2]);
		if(cmd == "save" && args.size() == 2)
		{
			fs::path folder;
#ifdef _MSC_VER
			char* value = nullptr;
			std::size_t length = 0;
			if(_dupenv_s(&value, &length, "OPENRAYMAN_GAME_DIR") == 0 && value) folder = value;
			std::free(value);
#else
			if(const char* value = std::getenv("OPENRAYMAN_GAME_DIR")) folder = value;
#endif
			if(folder.empty()) throw std::runtime_error("set OPENRAYMAN_GAME_DIR or use save <folder> <slot>");
			return cmd_save(folder, args[1]);
		}
		if(cmd == "info" && args.size() == 2)
			return cmd_info(args[1]);
		if(cmd == "dsb" && args.size() == 2)
			return cmd_dsb(args[1]);
		if(cmd == "cnt" && args.size() == 2)
			return cmd_cnt(args[1]);
		if(cmd == "textures" && args.size() == 3)
			return cmd_textures(args[1], args[2]);
		if(cmd == "music" && args.size() == 3)
			return cmd_music(args[1], args[2]);
		if(cmd == "bank" && args.size() == 3)
			return cmd_bank(args[1], args[2], std::nullopt);
		if(cmd == "bank" && args.size() == 4)
			return cmd_bank(args[1], args[2], args[3]);
		if(cmd == "sound" && args.size() == 3)
		{
			std::cout << describe_sound(require_game(args[1]), static_cast<std::uint32_t>(std::stoul(args[2], nullptr, 0))) << "\n";
			return EXIT_SUCCESS;
		}
		if(cmd == "level" && args.size() == 3)
			return cmd_level(args[1], args[2]);
		if(cmd == "gpt" && args.size() == 3)
			return cmd_gpt(args[1], args[2]);
		if(cmd == "obj" && args.size() == 4)
			return cmd_obj(args[1], args[2], args[3]);
		if(cmd == "pose" && args.size() == 3)
			return cmd_pose(args[1], args[2]);
		if(cmd == "actors" && args.size() == 3)
			return cmd_actors(args[1], args[2]);
		if(cmd == "scene" && args.size() == 3)
			return cmd_scene(args[1], args[2]);
		if(cmd == "motion" && args.size() == 3)
			return cmd_motion(args[1], args[2]);
		if(cmd == "colours" && args.size() == 2)
			return cmd_colours(args[1]);
		if(cmd == "states" && args.size() == 4)
			return cmd_states(args[1], args[2], args[3]);
		if(cmd == "anim" && args.size() == 5)
			return cmd_anim(args[1], args[2], args[3], args[4]);
		if(cmd == "refs" && args.size() == 5)
			return cmd_refs(args[1], args[2], args[3], args[4]);
		if(cmd == "lights" && args.size() == 3)
			return cmd_lights(args[1], args[2], std::nullopt);
		if(cmd == "lights" && args.size() == 4 && !args[3].empty() && std::isalpha((unsigned char)args[3][0]))
			return cmd_textured(args[1], args[2], args[3]);
		if(cmd == "lights" && args.size() == 4)
		{
			vec3 p{};
			std::sscanf(args[3].c_str(), "%f,%f,%f", &p[0], &p[1], &p[2]);
			return cmd_lights(args[1], args[2], p);
		}
		if(cmd == "brain" && args.size() == 3)
			return cmd_brain(args[1], args[2], std::nullopt, std::nullopt);
		if(cmd == "brain" && args.size() == 4)
		{
			if(args[3].find('/') != std::string::npos)
				return cmd_brain(args[1], args[2], std::nullopt, args[3]);
			return cmd_brain(args[1], args[2], std::stoul(args[3]), std::nullopt);
		}
		if(cmd == "run" && args.size() == 4)
			return cmd_run(args[1], args[2], std::stoi(args[3]), std::nullopt);
		if(cmd == "run" && args.size() == 5)
			return cmd_run(args[1], args[2], std::stoi(args[3]), std::stoul(args[4]));
		if(cmd == "run" && args.size() == 6)
			return cmd_run(args[1], args[2], std::stoi(args[3]), std::stoul(args[4]), args[5]);
		// The same run with a camera trace every tick: "camrun <folder> <level> <ticks> <keys>".
		if(cmd == "camrun" && args.size() == 5)
			return cmd_run(args[1], args[2], std::stoi(args[3]), std::nullopt, args[4], true);
		if(cmd == "collide" && args.size() == 3)
			return cmd_collide(args[1], args[2]);
		if(cmd == "floor" && args.size() == 5)
			return cmd_floor(args[1], args[2], std::stof(args[3]), std::stof(args[4]));
		if(cmd == "input" && args.size() == 3)
			return cmd_input(args[1], args[2]);
		if(cmd == "mesh" && args.size() == 5)
			return cmd_mesh(args[1], args[2], args[3], args[4]);
		if(cmd == "peek" && args.size() == 6)
			return cmd_peek(args[1], args[2], args[3], args[4], args[5]);
	}
	catch(const std::exception& e)
	{
		std::cerr << "error: " << e.what() << "\n";
		return EXIT_FAILURE;
	}

	usage();
	return EXIT_FAILURE;
}
