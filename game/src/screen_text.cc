#include <openrayman/game/screen_text.h>
#include <openrayman/pointer_stream.h>

#include <algorithm>
#include <cmath>

namespace openrayman::game
{
	std::optional<int> screen_slot_glyph_index(std::uint8_t byte, int offset)
	{
		// 0x465D40 / 0x4660B0: uppercase ASCII, then shift bytes strictly above A0.
		// The dialog-object path (0x409720) instead shifts A0 itself as well.
		if(byte < 0x20) return std::nullopt;
		// The shipped menu font has no cedilla entry. Draw C here; the slot
		// renderer adds its cedilla from the existing comma glyph at runtime.
		if(byte == 0xE7 || byte == 0xC7) byte = 'C';
		if(byte >= 'a' && byte <= 'z') byte -= 0x20;
		return int(byte) - (byte > 0xa0 ? 0x40 : 0x20) + offset;
	}

	std::uint32_t screen_slot_font_actor(const openrayman::level_files& files)
	{
		// 0x403730 reads this root after the level's animation arrays. The final
		// 16 bytes are font actor, material, mode and sound event. 0x424E90 follows
		// the font's initial object list. The root resolves into Fix, but is in level GPT.
		pointer_stream level(files.level_gpt, files.level_gpt_table, files.memory, 1);
		level.skip_to(files.level_gpt.size() - 16);
		auto actor = level.pointer();
		return actor ? actor->address() : 0;
	}

	screen_text_metrics screen_slot_metrics(float size)
	{
		float d = size - 15.0f;
		int advance = int(32.0f + 2.0f * d);
		return {advance, int(38.0f + 2.5f * d), int(46.0f + 4.0f * d), int(advance * 0.6f)};
	}

	int screen_slot_punctuation_offset(unsigned char byte, int height)
	{
		if(byte == '.') return height >> 2;
		if(byte == ',') return height >> 1;
		if(byte == 39) return -(height >> 2);
		return 0;
	}

	float screen_text::slot::display_size() const
	{
		// At size 13, even a 12-cell name, 100.0% and a timestamp with the year
		// fit the centred 1000-unit menu canvas, including on a widescreen view.
		return save_row ? std::min(size, 13.0f) : size;
	}

	// The exe's out-of-range behaviour is to do nothing at all, so every setter checks 0x32 first.
	static bool in_range(std::size_t index)
	{
		return index < screen_text::slot_count;
	}

	bool screen_text::set(std::size_t index, float x, float y, std::string text, std::uint8_t alpha, float size, std::uint32_t owner)
	{
		if(!in_range(index))
			return false;
		slot& s = m_slots[index];
		s.used = true;
		s.text = std::move(text);
		const auto completion = s.text.find("/o200:");
		const auto date = completion == std::string::npos ? std::string::npos : s.text.find(" /o400:", completion + 6);
		s.save_row = date != std::string::npos;
		// The pause script composes the same row without the percent sign.
		if(s.save_row && s.text[date - 1] != '%') s.text.insert(date, 1, '%');
		s.x = x;
		s.y = y;
		s.size = size;
		s.alpha = alpha;
		s.wobble = 0;
		s.flags = 0;
		s.word = 0;
		s.colour = 0;
		s.owner = owner;
		return true;
	}

	bool screen_text::set_text(std::size_t index, std::string text)
	{
		if(index >= m_slots.size() || !m_slots[index].used) return false;
		m_slots[index].text = std::move(text);
		return true;
	}

	bool screen_text::move(std::size_t index, float x, float y)
	{
		if(index >= m_slots.size() || !m_slots[index].used) return false;
		m_slots[index].x = x;
		m_slots[index].y = y;
		return true;
	}

	void screen_text::remove(std::size_t index)
	{
		if(index < m_slots.size()) m_slots[index] = slot{};
	}

	bool screen_text::set_field(std::size_t index, int what, float value)
	{
		if(!in_range(index))
			return false;
		slot& s = m_slots[index];
		switch(what)
		{
		case 0:
			// The exe stores this straight into the byte at +0x10.
			s.alpha = std::uint8_t(value);
			return true;
		case 1:
			// A boolean into the byte at +0x12, the wobble flag.
			s.wobble = value != 0 ? 1 : 0;
			return true;
		case 2:
			// Whole-byte mode writes, not bits: the exe assigns 1 and 2 straight to +0x13.
			s.flags = 1;
			if(s.alpha == 0)
				s.alpha = 1;
			return true;
		case 3:
			s.flags = 2;
			return true;
		case 4:
			s.size = value;
			return true;
		case 5:
			if(value == 0)
			{
				s.flags &= std::uint8_t(~flash_word);
			}
			else
			{
				s.word = std::uint8_t(value);
				s.flags |= flash_word;
			}
			return true;
		case 6:
			// The exe compares against 1.0 exactly, so any other value clears the bit.
			if(value == 1.0f)
				s.flags |= shake;
			else
				s.flags &= std::uint8_t(~shake);
			return true;
		case 7:
			s.colour = std::uint8_t(value);
			if(value == 0)
				s.flags &= std::uint8_t(~colour_set);
			else
				s.flags |= colour_set;
			return true;
		default:
			return false;
		}
	}

	bool screen_text::put_char(std::size_t index, std::size_t at, char c)
	{
		if(!in_range(index))
			return false;
		slot& s = m_slots[index];
		if(!s.used)
			return false;
		// The exe writes at a raw offset into the engine's buffer and grows nothing. Ours grows the
		// text, but only up to a sane length: a bad offset from a script must not wrap or allocate
		// gigabytes.
		constexpr std::size_t longest = 256;
		if(at >= longest)
			return false;
		if(at >= s.text.size())
			s.text.resize(at + 1, '\0');
		s.text[at] = c;
		return true;
	}

	std::size_t screen_text::used() const
	{
		std::size_t count = 0;
		for(const slot& s : m_slots)
			if(s.used)
				count++;
		return count;
	}

	void screen_text::step(float seconds)
	{
		for(slot& s : m_slots)
		{
			if(!s.used || s.alpha == 0)
				continue;
			// The exe truncates alpha - seconds * (-200 or 200) to an integer (0x49CBD0/0x49CBD4,
			// frame time 0x4B9B04), so at 60 Hz the fade in steps by 3 and the fade out by 4.
			if(s.flags & alpha_in)
			{
				int a = int(float(s.alpha) + seconds * 200.0f);
				if(a > 254)
				{
					a = 255;
					s.flags &= std::uint8_t(~alpha_in);
				}
				s.alpha = std::uint8_t(a);
			}
			else if(s.flags & alpha_out)
			{
				int a = int(float(s.alpha) - seconds * 200.0f);
				if(a < 1)
				{
					a = 0;
					s.flags &= std::uint8_t(~alpha_out);
				}
				s.alpha = std::uint8_t(a);
			}
		}
	}

	void screen_text::clear()
	{
		for(slot& s : m_slots)
			s = slot{};
	}
}
