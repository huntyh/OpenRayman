// This file is part of libopenrayman, licensed under the GNU Lesser General Public License v3.
// See LICENSE_libopenrayman in the repository root.

#include <openrayman/level_header.h>
#include <openrayman/geometry.h>
#include <openrayman/error.h>
#include <openrayman/pointer_stream.h>

#include <algorithm>

namespace openrayman
{
	// The level's view of the memory map: pointers in a level GPT are written by the level.
	constexpr std::size_t level_view = 1;

	static transform read_transform(binary_reader& reader)
	{
		transform t;
		t.type = reader.u32();
		for(float& f : t.position)
			f = reader.f32();
		for(float& f : t.rotation)
			f = reader.f32();
		for(float& f : t.matrix)
			f = reader.f32();
		return t;
	}

	const fix_actor_placement* level_header::placement_of(const memory_location& super_object) const
	{
		auto it = std::ranges::find(placements, super_object, &fix_actor_placement::super_object);
		return it == placements.end() ? nullptr : &*it;
	}

	level_header read_level_header(const level_files& files)
	{
		const memory_image& memory = files.memory;
		pointer_stream stream(files.level_gpt, files.level_gpt_table, memory, level_view);
		level_header header;
		// 0x403730 reads these after the animation and font data, at the end of the GPT.
		if(files.level_gpt.size() < 8)
			throw format_error("level GPT is too short for its startup sound");
		binary_reader tail(files.level_gpt);
		tail.seek(tail.size() - 8);
		const bool has_startup_sound = (tail.u32() & 0xff) != 0;
		const std::uint32_t startup_sound = tail.u32();
		if(has_startup_sound)
			header.startup_sound = startup_sound;

		std::uint32_t actors = stream.u32();
		if(actors > 1000)
			throw format_error("implausible number of Fix actors in the level header");
		for(std::uint32_t i = 0; i < actors; i++)
		{
			memory_location actor = stream.required_pointer();
			header.fix_actors.push_back(actor);

			// An actor placed in this level is followed by its super object, recognisable by its
			// data pointer (+4) leading back to the actor. Otherwise the next actor follows.
			auto next = stream.peek_pointer();
			if(!next || memory.follow(*next + 4) != actor)
				continue;

			fix_actor_placement placement;
			placement.actor = actor;
			placement.super_object = stream.required_pointer();
			placement.matrix = read_transform(stream);
			placement.draw_flags = stream.u32();
			placement.transparency = stream.f32();
			placement.next = stream.pointer();
			placement.previous = stream.pointer();
			placement.parent = stream.pointer();
			header.placements.push_back(placement);
		}

		const auto world_header = stream.position();
		header.actual_world = stream.required_pointer();
		header.dynamic_world = stream.required_pointer();
		header.inactive_dynamic_world = stream.required_pointer();
		header.father_sector = stream.required_pointer();

		// Then (0x403730) the entrance list, 0x1C bytes, and the always list's first and last
		// element. Elements link back through +4; each holds its actor at +0x10.
		try
		{
			// An entrance: number << 16 | part, its transform, the next one.
			auto entrance = stream.pointer();
			for(int guard = 0; entrance && guard < 1000; guard++)
			{
				const std::uint32_t id = memory.read_u32(*entrance);
				if(auto matrix = memory.follow(*entrance + 4))
					header.entrances.push_back({ std::uint16_t(id >> 16), std::uint16_t(id), read_transform(memory, *matrix) });
				entrance = memory.follow(*entrance + 8);
			}
			stream.skip_to(stream.position() + 0x1C);
			stream.pointer();
			auto element = stream.pointer();
			for(int guard = 0; element && guard < 10000; guard++)
			{
				if(auto actor = memory.follow(*element + 0x10))
					header.always_actors.push_back(*actor);
				element = memory.follow(*element + 4);
			}
			std::reverse(header.always_actors.begin(), header.always_actors.end());
		}
		catch(const format_error&)
		{
			header.always_actors.clear();
		}
		// 0x403730 reads the 0xC30-byte global block (0x500380..0x500FB0) starting at
		// world_header + 0x6C. The always-wake super-object list head (0x50056C, 0x419BC0) sits at
		// +0x1EC inside that block (world_header + 0x258); each link holds a super object at +0 and
		// next at +4.
		try
		{
			stream.skip_to(world_header + 0x258);
			auto element = stream.pointer();
			for(int guard = 0; element && guard < 10000; guard++)
			{
				if(auto so = memory.follow(*element))
					header.always_wake.push_back(*so);
				element = memory.follow(*element + 4);
			}
		}
		catch(const format_error&)
		{
			header.always_wake.clear();
		}
		// 0x403730 reads the selected player after the world lists and the 0xC30-byte
		// global block. It need not be Fix's Rayman: hubs use their own player actor.
		stream.skip_to(world_header + 0xCA0);
		header.main_actor = stream.pointer();
		return header;
	}
}
