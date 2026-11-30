#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace openrayman { struct level_files; }

namespace openrayman::game
{
	// The font actor loaded into 0x4A727C by 0x403730.
	std::uint32_t screen_slot_font_actor(const openrayman::level_files& files);
	std::optional<int> screen_slot_glyph_index(std::uint8_t byte, int offset = 0);
	struct screen_text_metrics { int advance, height, line_height, space; };
	// Slot dimensions and punctuation positioning from 0x465DD0 / 0x4660B0.
	screen_text_metrics screen_slot_metrics(float size);
	int screen_slot_punctuation_offset(unsigned char byte, int height);

	// The game's on-screen text: 50 slots filled by procedures 505..507 and drawn every frame by
	// the exe's text pass (0x465C10). The renderer draws these from the state scripts build.
	// Table 0x4E1080, slot size 0x1C, and the
	// flag bits below are the exe's own; see docs/formats/menu.md.
	class screen_text
	{
	public:
		static constexpr std::size_t slot_count = 50;

		struct slot
		{
			bool used = false;         // +0x00 was non-zero: a string was set
			std::string text;          // +0x00, the bytes the draw pass reads
			float x = 0;               // +0x04
			float y = 0;               // +0x08
			float size = 0;            // +0x0C
			std::uint8_t alpha = 0;    // +0x10
			std::uint8_t wobble = 0;   // +0x12: non-zero pulses glyph height
			std::uint8_t flags = 0;    // +0x13
			std::uint8_t word = 0;     // +0x14: one-based character index being flashed
			std::uint8_t colour = 0;   // +0x18: 0 default, 1..2 red, 3 yellow
			std::uint32_t owner = 0;   // ours: the actor (super object) whose script set the slot up
			bool save_row = false;
			float display_size() const;
		};

		// Flag bits at +0x13, as the setters read and write them.
		enum flags : std::uint8_t
		{
			alpha_in = 0x01,
			alpha_out = 0x02,
			flash_word = 0x04,
			shake = 0x08,
			colour_set = 0x10,
		};

		// procedure 505 (0x465A50): set a slot up. Returns false when the index is past the table.
		bool set(std::size_t index, float x, float y, std::string text, std::uint8_t alpha, float size = 0, std::uint32_t owner = 0);
		// procedure 506 (0x465AA0): the field setter, switching on `what` like the exe does.
		// `value` is passed as a float; the integer cases truncate it.
		bool set_field(std::size_t index, int what, float value);
		// Ours: replace only the text of a slot that holds one, keeping its place, wobble, flags and
		// colour (a relabel after a language change). False when the slot is past the table or unused.
		bool set_text(std::size_t index, std::string text);
		// procedure 507 (0x465BE0): write one character, the menu's typing effect. Ignored when the
		// slot has no string, exactly as the exe checks the text pointer first.
		bool put_char(std::size_t index, std::size_t at, char c);
		// Ours: move a slot that holds a string, keeping everything else (a menu entry re-spaced).
		bool move(std::size_t index, float x, float y);
		// Ours: empty a slot, as if nothing had been set there.
		void remove(std::size_t index);

		const slot& at(std::size_t index) const { return m_slots[index]; }
		const std::vector<slot>& all() const { return m_slots; }
		// How many slots currently hold a string.
		std::size_t used() const;

		// 0x465C10's alpha ramps, once per frame: flag 0x01 lifts the alpha by 200 a second up to
		// 255, flag 0x02 lowers it to 0, each clearing itself at the end. Slots with no text or
		// alpha 0 are skipped, as in the exe.
		void step(float seconds);

		// Drops everything, like 0x465A20 does when a level loads.
		void clear();

	private:
		std::vector<slot> m_slots = std::vector<slot>(slot_count);
	};
}
