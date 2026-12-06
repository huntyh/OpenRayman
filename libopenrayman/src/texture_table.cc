// This file is part of libopenrayman, licensed under the GNU Lesser General Public License v3.
// See LICENSE_libopenrayman in the repository root.

#include <openrayman/texture_table.h>
#include <openrayman/error.h>
#include <openrayman/pointer_stream.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <format>

namespace openrayman
{
	namespace field
	{
		constexpr std::uint32_t flags = 0x14;
		constexpr std::uint32_t size = 0x1C; // u16 height, u16 width (0x18 holds a similar pair, often half)
		constexpr std::uint32_t color_key = 0x2C; // u32 0x00BBGGRR, used with texture_flag::color_key
		constexpr std::uint32_t name = 0x46;
		constexpr std::uint32_t name_length = 0x80;
	}

	// PTX files start with the number of texture slots the engine has, then the slots used.
	constexpr std::uint32_t slot_capacity = 1024;

	std::string texture_info::cnt_path() const
	{
		std::string path = name;
		std::ranges::replace(path, '\\', '/');
		if(auto dot = path.rfind('.'); dot != std::string::npos && path.find('/', dot) == std::string::npos)
			path.resize(dot);
		return path + ".gf";
	}

	texture_info read_texture_info(const memory_image& memory, const memory_location& at)
	{
		const auto& data = at.block->data;
		if(at.offset + field::name + field::name_length > data.size())
			throw format_error(std::format("texture at {} +0x{:X} lies outside loaded data", at.block->id.to_string(), at.offset));

		texture_info info;
		info.at = at;
		info.flags = memory.read_u32(at + field::flags);
		info.tiling = std::uint8_t(data[at.offset + field::name - 1]);
		std::uint32_t size = memory.read_u32(at + field::size);
		info.color_key = memory.read_u32(at + field::color_key);
		info.height = std::uint16_t(size);
		info.width = std::uint16_t(size >> 16);

		const char* name = reinterpret_cast<const char*>(data.data() + at.offset + field::name);
		info.name.assign(name, strnlen(name, field::name_length));
		// Names are Latin-1 ("fe_m\xE8che_nz.tga"), so only control characters mean garbage.
		if(info.name.empty() || !std::ranges::all_of(info.name, [](unsigned char c) { return c >= 0x20 && c != 0x7F; }))
			throw format_error(std::format("texture at {} +0x{:X} has no readable name", at.block->id.to_string(), at.offset));
		return info;
	}

	void apply_color_key(const texture_info& info, std::span<std::uint8_t> rgba)
	{
		if(!(info.flags & texture_flag::color_key))
			return;
		// The drivers key on the 16-bit value, but the exe nudges other colours that would round to
		// it (0x42C370), so only pixels of exactly the key colour turn transparent.
		const std::uint32_t key = info.color_key & 0xFFFFFF;
		for(std::size_t i = 0; i + 3 < rgba.size(); i += 4)
		{
			if((std::uint32_t(rgba[i]) | std::uint32_t(rgba[i + 1]) << 8 | std::uint32_t(rgba[i + 2]) << 16) == key)
				rgba[i + 3] = 0;
		}
	}

	bool apply_loose_color_key(const texture_info& info, std::span<std::uint8_t> rgba)
	{
		apply_color_key(info, rgba);
		// Only a black key, and only when not one pixel is exactly black: then the artist's
		// background was meant as the key but came out a shade off (Bast_20's pirate torso and
		// earrings: 5..6 of 255), which the exact key never matches.
		if(!(info.flags & texture_flag::color_key) || (info.color_key & 0xFFFFFF) != 0)
			return false;
		// A few textures do have exact black, but also leave near-black holes the key never reaches:
		// the chimney hat (Learn_30) has two near-black triangles between its brim and stem that show
		// as solid black blotches under the cap (user, 2026-12-06). Named here, as a general rule would
		// also key the black pupils of eyes (carapace_oeil1) and other deliberate dark parts.
		static constexpr std::string_view near_black_holes[] = { "machines_cheminee_nz" };
		const bool named = std::ranges::any_of(near_black_holes, [&](std::string_view part) {
			std::string lower = info.name;
			std::ranges::transform(lower, lower.begin(), [](unsigned char c) { return char(std::tolower(c)); });
			return lower.find(part) != std::string::npos;
		});
		if(!named)
			for(std::size_t i = 0; i + 3 < rgba.size(); i += 4)
				if(rgba[i] == 0 && rgba[i + 1] == 0 && rgba[i + 2] == 0)
					return false;
		bool keyed = false;
		for(std::size_t i = 0; i + 3 < rgba.size(); i += 4)
			if(std::max({rgba[i], rgba[i + 1], rgba[i + 2]}) <= near_black_key)
			{
				rgba[i + 3] = 0;
				keyed = true;
			}
		return keyed;
	}

	std::vector<texture_info> read_texture_table(const level_files& files, bool level)
	{
		pointer_stream stream(level ? files.level_ptx : files.fix_ptx, level ? files.level_ptx_table : files.fix_ptx_table,
			files.memory, level ? 1 : 0);

		if(stream.u32() != slot_capacity)
			throw format_error("PTX file doesn't start with the texture slot capacity");
		std::uint32_t count = stream.u32();
		if(count > slot_capacity)
			throw format_error("PTX file uses more texture slots than the engine has");

		// What follows the slots (one small value per slot) isn't understood yet.
		std::vector<texture_info> textures;
		for(std::uint32_t slot = 0; slot < count; slot++)
		{
			if(auto at = stream.pointer())
			{
				texture_info info = read_texture_info(files.memory, *at);
				info.slot = slot;
				textures.push_back(std::move(info));
			}
		}
		if(stream.pointers_left() != 0)
			throw format_error("PTX file has pointers after its texture slots");
		return textures;
	}
}
