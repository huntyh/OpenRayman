// This file is part of libopenrayman, licensed under the GNU Lesser General Public License v3.
// See LICENSE_libopenrayman in the repository root.

#pragma once

#include <openrayman/memory_image.h>

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace openrayman
{
	// Bits of texture_info::flags, matched against the suffixes artists put in texture names (over
	// all 975 textures the levels use). Other bits aren't identified yet.
	namespace texture_flag
	{
		// "_nz": pixels of the texture's key colour (texture_info::color_key) are transparent.
		constexpr std::uint32_t color_key = 0x2;
		constexpr std::uint32_t alpha = 0x8;     // "_aaa", "_anu": uses its alpha channel
		constexpr std::uint32_t additive = 0x20; // "_ad": added to what's behind, like light
		constexpr std::uint32_t no_depth_write = 0x40; // clears material depth writes (exe 0x424A00)
	}

	// Bits of texture_info::tiling, matched against name suffixes: "_txy" is 3, "_mxy" is 15.
	namespace texture_tiling
	{
		constexpr std::uint8_t repeat_u = 0x1;
		constexpr std::uint8_t repeat_v = 0x2;
		// Repeats mirrored: the file holds half (or a quarter) of the image. Which bit is which
		// axis follows Raymap; the artists' "_mx"/"_my" suffixes suggest the opposite naming.
		constexpr std::uint8_t mirror_u = 0x4;
		constexpr std::uint8_t mirror_v = 0x8;
	}

	// A texture as the engine describes it in memory. Materials point at these.
	struct texture_info
	{
		memory_location at;
		std::uint32_t slot = 0; // index in the PTX file
		// As stored, e.g. "textures_temple_terre\temple_terre_murfaille_txy.tga". The file itself
		// is in a CNT archive with a .gf extension, see cnt_path().
		std::string name;
		std::uint32_t flags = 0;
		std::uint8_t tiling = 0; // the byte before the name; see texture_tiling
		// +0x2C, 0x00BBGGRR: the colour made transparent when flags has texture_flag::color_key.
		// Mostly black; Jail_10's mountains use their sky grey (208, 217, 218), the forest's leaves
		// their background green (GliVd1vf.dll 0x10008019, exe 0x42C370).
		std::uint32_t color_key = 0;
		// The size the engine expects. For about 3% of textures the GF file in the archive is
		// half or double this in some direction; the GF file's own size is what to render with.
		std::uint16_t width = 0, height = 0;

		// The path of the texture inside Textures.cnt or Vignette.cnt.
		std::string cnt_path() const;
	};

	// Reads a PTX file: the textures Fix or a level loads. `level` picks the level's file
	// instead of Fix's. Throws format_error. See docs/formats/gpt.md.
	std::vector<texture_info> read_texture_table(const level_files& files, bool level);

	// Makes the key colour's pixels transparent (alpha 0) in RGBA data when the texture has
	// texture_flag::color_key: pixels of exactly the key colour (the exe keeps other colours off it).
	void apply_color_key(const texture_info& info, std::span<std::uint8_t> rgba);

	// Ours (OpenRayman's Visual improvements, docs/IMPROVEMENTS.md): the key as above, plus, for a
	// black-keyed texture with no exactly black pixel at all, its near-black pixels (every channel at
	// most near_black_key) as the key. True when that second step keyed anything.
	inline constexpr std::uint8_t near_black_key = 8;
	// With the picture's width (0: unknown), a picture that does have exact black also loses the
	// ragged near-black rim around its background (clean_key_rim in texture_table.cc).
	bool apply_loose_color_key(const texture_info& info, std::span<std::uint8_t> rgba, std::size_t width = 0);

	// Clears a faint film: when more than half of an alpha picture sits at one lowest alpha of at most
	// faint_film, that much is taken off everywhere (the rest stretched back to 255). Only
	// stars_txy_aaa has one, white at alpha 5 between its stars (docs/formats/geometry.md). True if it did.
	inline constexpr std::uint8_t faint_film = 8;
	bool clear_faint_film(std::span<std::uint8_t> rgba);

	// Reads the texture description at a location in memory.
	texture_info read_texture_info(const memory_image& memory, const memory_location& at);
}
