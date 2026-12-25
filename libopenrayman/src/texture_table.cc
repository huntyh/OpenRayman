// This file is part of libopenrayman, licensed under the GNU Lesser General Public License v3.
// See LICENSE_libopenrayman in the repository root.

#include <openrayman/texture_table.h>
#include <openrayman/error.h>
#include <openrayman/pointer_stream.h>

#include <algorithm>
#include <array>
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

	// Many black-keyed pictures have a background that is black but for a ragged rim or specks of 1..8
	// of 255 along the picture's edge, which the exact key leaves behind as a dark border (Learn_10's
	// mosquito, user 2026-12-25; about 70 textures have 20 such pixels or more). They go too, when they
	// hang together with the keyed background at the texture's border: the black inside a picture (the
	// pupils of Lum_oeil, the Teensies' eyes) isn't reached.
	// Then the picture's soft edge, one pixel blended with the black: dark (up to 48), next to the
	// background, with a far brighter pixel on the inside (the mosquito's eyelid drops from 220 to 8..30).
	// `edges`: beyond the texture's border counts as background, for one that doesn't tile.
	static bool clean_key_rim(std::span<std::uint8_t> rgba, std::size_t width, bool edges)
	{
		const std::size_t count = rgba.size() / 4, height = width ? count / width : 0;
		if(height == 0 || width * height != count)
			return false;
		const auto brightest = [&](std::size_t i) { return std::max({ rgba[i * 4], rgba[i * 4 + 1], rgba[i * 4 + 2] }); };
		std::vector<std::uint8_t> reached(count);
		std::vector<std::size_t> open, rim;
		const auto reach = [&](std::size_t i) {
			if(reached[i] || brightest(i) > near_black_key)
				return;
			reached[i] = 1;
			open.push_back(i);
			if(brightest(i) != 0)
				rim.push_back(i);
		};
		std::size_t black = 0;
		for(std::size_t i = 0; i < count; i++)
		{
			const std::size_t x = i % width, y = i / width;
			if(brightest(i) != 0)
				continue;
			black++;
			if(x == 0 || y == 0 || x == width - 1 || y == height - 1)
				reach(i);
		}
		while(!open.empty())
		{
			const std::size_t i = open.back(), x = i % width, y = i / width;
			open.pop_back();
			if(x > 0) reach(i - 1);
			if(x + 1 < width) reach(i + 1);
			if(y > 0) reach(i - width);
			if(y + 1 < height) reach(i + width);
		}
		// Hardly any black: no background was keyed (clark_dent01's gap between the teeth). Most of
		// what shows is this dark: it is the picture (lum_blink, the line of a closed eye).
		if(rim.empty() || black * 16 < count || rim.size() * 2 > count - black)
			return false;
		for(std::size_t i = 0; i < count; i++)
		{
			const int dark = brightest(i);
			if(reached[i] || dark == 0 || dark > 48)
				continue;
			const std::size_t x = i % width, y = i / width;
			bool beside = edges && (x == 0 || y == 0 || x == width - 1 || y == height - 1), bright = false;
			const auto look = [&](std::size_t n) {
				if(reached[n]) beside = true;
				else if(brightest(n) >= dark * 2 + 40) bright = true;
			};
			if(x > 0) look(i - 1);
			if(x + 1 < width) look(i + 1);
			if(y > 0) look(i - width);
			if(y + 1 < height) look(i + width);
			if(beside && bright)
				rim.push_back(i);
		}
		for(const std::size_t i : rim)
			rgba[i * 4 + 3] = 0;
		return true;
	}

	bool clear_faint_film(std::span<std::uint8_t> rgba)
	{
		std::array<std::size_t, 256> count{};
		for(std::size_t i = 3; i < rgba.size(); i += 4)
			count[rgba[i]]++;
		std::size_t film = 0;
		while(film < count.size() && !count[film])
			film++;
		if(film == 0 || film > faint_film || count[film] * 2 <= rgba.size() / 4)
			return false;
		for(std::size_t i = 3; i < rgba.size(); i += 4)
			rgba[i] = std::uint8_t(((rgba[i] - film) * 255 + (255 - film) / 2) / (255 - film));
		return true;
	}

	bool apply_loose_color_key(const texture_info& info, std::span<std::uint8_t> rgba, std::size_t width)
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
		// Oil is this dark up to its edge: cleaning the rim would eat holes into the drops.
		static constexpr std::string_view dark_pictures[] = { "machine_huile" };
		std::string lower = info.name;
		std::ranges::transform(lower, lower.begin(), [](unsigned char c) { return char(std::tolower(c)); });
		const auto in_name = [&](std::string_view part) { return lower.find(part) != std::string::npos; };
		const bool named = std::ranges::any_of(near_black_holes, in_name);
		if(!named)
			for(std::size_t i = 0; i + 3 < rgba.size(); i += 4)
				if(rgba[i] == 0 && rgba[i + 1] == 0 && rgba[i + 2] == 0)
					return !std::ranges::any_of(dark_pictures, in_name) && clean_key_rim(rgba, width, info.tiling == 0);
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
