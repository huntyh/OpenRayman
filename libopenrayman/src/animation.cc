// This file is part of libopenrayman, licensed under the GNU Lesser General Public License v3.
// See LICENSE_libopenrayman in the repository root.

#include <openrayman/animation.h>
#include <openrayman/binary_reader.h>
#include <openrayman/error.h>
#include <openrayman/pointer_stream.h>

#include <algorithm>
#include <cmath>
#include <format>

namespace openrayman
{
	namespace
	{
		// Where the bank's 12 array descriptions start. The fields before them aren't decoded yet,
		// but have the same size in every file: checked for Fix.gpt and all 70 level GPTs, whose
		// counts must continue exactly from Fix's.
		constexpr std::size_t fix_bank_offset = 0xCC0;
		constexpr std::size_t level_bank_offset = 0xF6C;

		// The 12 arrays, in file order, with element sizes. Each one starts 4-byte aligned.
		enum array_index
		{
			a_animations, a_vectors, a_quaternions, a_hierarchies, a_objects, a_frames,
			a_channels, a_ntto_choices, a_frame_keys, a_keyframes, a_events, a_morphs,
			array_count
		};
		constexpr std::size_t element_size[array_count] = { 0x38, 12, 8, 4, 6, 10, 16, 2, 4, 36, 12, 8 };

		struct stack
		{
			std::uint32_t count = 0;    // elements in use, Fix's and the level's
			std::uint32_t reserved = 0; // capacity the engine reserves
			std::uint32_t in_fix = 0;   // how many of them are Fix's
		};

		stack read_stack(binary_reader& r)
		{
			stack s;
			r.u32(); // usually count - 1; meaning unknown
			s.count = r.u32();
			s.reserved = r.u32();
			s.in_fix = r.u32();
			if(s.count > s.reserved || s.in_fix > s.count)
				throw format_error("animation bank array description is inconsistent");
			return s;
		}

		// Reads `count` elements of array `which` and appends them to the bank.
		void read_elements(animation_bank& bank, int which, binary_reader& r, std::size_t count)
		{
			for(std::size_t i = 0; i < count; i++)
			{
				switch(which)
				{
					case a_animations:
					{
						animation a;
						a.speed = r.u16();
						a.vectors = r.u16();
						a.quaternions = r.u16();
						a.hierarchies = r.u16();
						a.ntto = r.u16();
						a.ntto_per_channel = r.u16();
						a.channels = r.u16();
						a.frames = r.u16();
						a.keyframes = r.u16();
						r.u16();
						a.events = r.u16();
						r.skip(2 * 7); // unknowns, a second speed, second start indices
						a.morphs = r.u16();
						a.start_vectors = r.u16();
						a.start_quaternions = r.u16();
						a.start_hierarchies = r.u16();
						a.start_ntto = r.u16();
						a.start_frames = r.u16();
						a.start_channels = r.u16();
						a.start_events = r.u16();
						a.start_morphs = r.u16();
						r.u16(); // padding
						bank.animations.push_back(a);
						break;
					}
					case a_vectors:
					{
						float x = r.f32(), y = r.f32();
						bank.vectors.push_back({ x, y, r.f32() });
						break;
					}
					case a_quaternions:
					{
						std::array<float, 4> q;
						for(float& f : q)
							f = r.i16() / 32767.0f;
						bank.quaternions.push_back(q);
						break;
					}
					case a_hierarchies:
					{
						std::int16_t child = r.i16();
						bank.hierarchies.push_back({ child, r.i16() });
						break;
					}
					case a_objects:
					{
						animation_object o;
						o.flags = r.u16();
						o.object = r.u16();
						o.opacity = r.u8();
						r.skip(1);
						bank.objects.push_back(o);
						break;
					}
					case a_frames:
					{
						animation_frame f;
						f.quaternion = r.u16();
						f.vector = r.u16();
						f.hierarchy_count = r.u16();
						f.hierarchy_start = r.u16();
						f.ntto = r.u16();
						bank.frames.push_back(f);
						break;
					}
					case a_channels:
					{
						animation_channel c;
						r.u16();
						c.id = r.i16();
						c.vector = r.u16();
						c.ntto = r.u16();
						c.frame_keys = r.u32();
						c.keyframe = r.u32();
						bank.channels.push_back(c);
						break;
					}
					case a_ntto_choices:
						bank.ntto_choices.push_back(r.u16());
						break;
					case a_frame_keys:
						bank.frame_keys.push_back(r.u32());
						break;
					case a_keyframes:
					{
						animation_keyframe k;
						for(float& v : k.pivot_position)
							v = r.f32();
						k.position_multiplier = r.f32();
						k.frame = r.u16();
						k.flags = r.u16();
						k.quaternion = r.u16();
						k.scale_axes = r.u16();
						k.scale_vector = r.u16();
						k.position_vector = r.u16();
						r.skip(6);
						k.ease = r.i16();
						bank.keyframes.push_back(k);
						break;
					}
					case a_morphs:
					{
						animation_bank::morph_record m;
						m.target = r.u8(); m.amount = r.u8();
						m.channel = r.u16(); m.frame = r.u16(); m.unknown = r.u16();
						bank.morphs.push_back(m);
						break;
					}
					default:
						r.skip(element_size[which]);
						break;
				}
			}
		}
	}

	animation_bank read_animation_bank(const level_files& files)
	{
		animation_bank bank;
		const memory_image& memory = files.memory;

		// Fix: the descriptions, then one pointer per array into Fix's memory.
		pointer_stream fix(files.fix_gpt, files.fix_gpt_table, memory, 0);
		fix.skip_to(fix_bank_offset);
		stack fix_stacks[array_count];
		for(stack& s : fix_stacks)
			s = read_stack(fix);
		for(int which = 0; which < array_count; which++)
		{
			auto at = fix.pointer();
			if(!at)
			{
				if(fix_stacks[which].count)
					throw format_error("Fix animation array without data");
				continue;
			}
			if(which == a_events)
			{
				bank.events_at = at;
				bank.fix_events = fix_stacks[which].count;
			}
			std::size_t bytes = fix_stacks[which].count * element_size[which];
			if(std::size_t(at->offset) + bytes > at->block->data.size())
				throw format_error("Fix animation array runs past its memory block");
			binary_reader r(std::span(at->block->data).subspan(at->offset, bytes));
			read_elements(bank, which, r, fix_stacks[which].count);
		}
		bank.fix_animations = bank.animations.size();

		// Level: its descriptions, then the elements it adds, inline.
		pointer_stream level(files.level_gpt, files.level_gpt_table, memory, 1);
		level.skip_to(level_bank_offset);
		stack level_stacks[array_count];
		for(int which = 0; which < array_count; which++)
		{
			level_stacks[which] = read_stack(level);
			if(level_stacks[which].in_fix != fix_stacks[which].count)
				throw format_error(std::format("level animation array {} doesn't continue from Fix's", which));
		}
		for(int which = 0; which < a_events; which++)
		{
			std::size_t count = level_stacks[which].count - level_stacks[which].in_fix;
			if(count && level.position() % 4)
				level.skip(4 - level.position() % 4);
			read_elements(bank, which, level, count);
		}
		// The level's events: a pointer to the descriptor (resolved through the GPT's table), then 8
		// bytes (frame, part), followed by the morph records.
		std::size_t events = level_stacks[a_events].count - level_stacks[a_events].in_fix;
		if(events && level.position() % 4)
			level.skip(4 - level.position() % 4);
		for(std::size_t i = 0; i < events; i++)
		{
			animation_bank::level_event e;
			if(auto descriptor = level.pointer())
				e.descriptor = descriptor->address();
			for(std::byte& b : e.rest)
				b = std::byte(level.u8());
			bank.level_events.push_back(e);
		}
		std::size_t morphs = level_stacks[a_morphs].count - level_stacks[a_morphs].in_fix;
		if(morphs && level.position() % 4)
			level.skip(4 - level.position() % 4);
		read_elements(bank, a_morphs, level, morphs);
		return bank;
	}

	std::vector<channel_pose> pose(const animation_bank& bank, std::size_t animation_index, double frame, double seam, bool wrap_last)
	{
		auto at = [](const auto& list, std::size_t index, const char* what) -> const auto& {
			if(index >= list.size())
				throw format_error(std::format("animation {} index {} is outside the bank ({})", what, index, list.size()));
			return list[index];
		};

		const animation& a = at(bank.animations, animation_index, "number");
		std::vector<channel_pose> result;
		if(a.frames == 0)
			return result;
		frame = std::fmod(frame, double(a.frames));
		if(!(frame >= 0)) // negative or NaN
			frame = frame < 0 ? frame + a.frames : 0;
		const std::uint32_t whole = std::min(std::uint32_t(frame), std::uint32_t(a.frames - 1));
		const animation_frame& f = at(bank.frames, std::size_t(a.start_frames) + whole, "frame");
		// Local keys belong to the parent space of their frame, not the next attachment.
		auto parent_at = [&](const animation_frame& frame, std::int16_t id) {
			std::optional<std::int16_t> parent;
			for(std::size_t h = 0; h < frame.hierarchy_count; h++)
			{
				const auto& link = at(bank.hierarchies, std::size_t(frame.hierarchy_start) + h, "hierarchy");
				if(link[0] == id)
					parent = link[1];
			}
			return parent;
		};

		for(std::size_t c = 0; c < a.channels; c++)
		{
			const animation_channel& channel = at(bank.channels, std::size_t(a.start_channels) + c, "channel");
			const auto parent = parent_at(f, channel.id);
			// Each frame names the keyframe at or before it. Unless that's the channel's last one,
			// the next keyframe in the array follows it in time, so blend towards it (true for every
			// keyframe of every level; after the last keyframe the channel holds still).
			const std::uint32_t key_index = at(bank.frame_keys, channel.frame_keys + whole, "frame key");
			const animation_keyframe& key = at(bank.keyframes, key_index, "keyframe");
			const animation_keyframe* next = key.last() ? nullptr : &at(bank.keyframes, std::size_t(key_index) + 1, "keyframe");
			float t = 0;
			if(next && next->frame > key.frame)
				t = std::clamp(float((frame - key.frame) / (next->frame - key.frame)), 0.0f, 1.0f);
			else if(!next && key.loops_to_first())
			{
				// After the last keyframe, blend back towards the first over the rest of the loop.
				const std::uint32_t first = at(bank.frame_keys, channel.frame_keys, "frame key");
				if(first != key_index)
				{
					next = &at(bank.keyframes, first, "keyframe");
					double span = double(a.frames) + next->frame - key.frame;
					t = span > 0 ? std::clamp(float((frame - key.frame) / span), 0.0f, 1.0f) : 0.0f;
				}
			}
			if(next && parent != parent_at(at(bank.frames, std::size_t(a.start_frames) + next->frame, "frame"), channel.id))
			{
				// Hold the outgoing key until its matching hierarchy switches too (Menu's hat).
				next = nullptr;
				t = 0;
			}
			if(next && key.ease)
			{
				float e = next->ease / 8192.0f;
				t = t * (1 + e * (t - 1));
			}
			if(t == 0)
				next = nullptr;

			vec3 position = at(bank.vectors, key.position_vector, "position");
			vec3 scale = at(bank.vectors, key.scale_vector, "scale");
			std::array<float, 4> q = at(bank.quaternions, key.quaternion, "rotation");
			std::array<float, 4> axes = at(bank.quaternions, key.scale_axes, "scale axes");
			float multiplier = key.position_multiplier;
			// Blend one quaternion towards another the short way (q and -q are the same rotation);
			// quaternion_to_matrix normalizes the result.
			auto blend = [](std::array<float, 4>& from, std::array<float, 4> to, float amount) {
				if(from[0] * to[0] + from[1] * to[1] + from[2] * to[2] + from[3] * to[3] < 0)
					for(float& v : to)
						v = -v;
				for(int k = 0; k < 4; k++)
					from[k] += (to[k] - from[k]) * amount;
			};
			if(next)
			{
				const vec3& position2 = at(bank.vectors, next->position_vector, "position");
				const vec3& scale2 = at(bank.vectors, next->scale_vector, "scale");
				for(int k = 0; k < 3; k++)
				{
					if(!(key.flags & 0x8))
						position[k] += (position2[k] - position[k]) * t;
					scale[k] += (scale2[k] - scale[k]) * t;
				}
				blend(q, at(bank.quaternions, next->quaternion, "rotation"), t);
				// Flag 2 holds the scale axes of the earlier key (0x419BD0).
				if(!(key.flags & 0x2))
					blend(axes, at(bank.quaternions, next->scale_axes, "scale axes"), t);
				if(!(key.flags & 0x8))
					multiplier += (next->position_multiplier - multiplier) * t;
			}
			// The part's rotation and scale, as 0x419BD0 builds it: the rotation, times the scale
			// stretched along its own axes (A^T S A, 0x418E50) unless flag 0x20 says the scale needs
			// no axes of its own; flags 0x44 together mean no scale at all. The game's quaternions
			// rotate the other way round from the textbook formula (its own matrix is the transpose),
			// so use the inverse. Checked by eye: with the textbook rotation, characters' heads and
			// crowns end up sideways or upside down.
			auto part_matrix_with = [&](const std::array<float, 4>& rotation_q, const std::array<float, 4>& axes_q, const vec3& s, std::uint16_t flags) {
				std::array<float, 9> rotation = quaternion_to_matrix(-rotation_q[0], -rotation_q[1], -rotation_q[2], rotation_q[3]);
				if((flags & 0x44) == 0x44)
					return rotation;
				float stretch[9]{};
				if(flags & 0x20)
				{
					for(int k = 0; k < 3; k++)
						stretch[k * 3 + k] = s[k];
				}
				else
				{
					const std::array<float, 9> a = quaternion_to_matrix(-axes_q[0], -axes_q[1], -axes_q[2], axes_q[3]);
					for(int r = 0; r < 3; r++)
						for(int c = 0; c < 3; c++)
							for(int k = 0; k < 3; k++)
								stretch[r * 3 + c] += a[k * 3 + r] * s[k] * a[k * 3 + c];
				}
				std::array<float, 9> m{};
				for(int r = 0; r < 3; r++)
					for(int c = 0; c < 3; c++)
						for(int k = 0; k < 3; k++)
							m[r * 3 + c] += rotation[r * 3 + k] * stretch[k * 3 + c];
				return m;
			};
			auto part_matrix = [&](const std::array<float, 4>& rotation_q, const std::array<float, 4>& axes_q, const vec3& s) {
				return part_matrix_with(rotation_q, axes_q, s, key.flags);
			};
			std::uint16_t matrix_flags = key.flags;
			// The stored positions follow the channel's pivot. Recover the part origin after
			// rotating and scaling that pivot (0x419BD0); flag 8 keeps the original position.
			if(next && !(key.flags & 0x8))
			{
				const vec3& pivot = at(bank.vectors, channel.vector, "channel pivot");
				const auto m = part_matrix(q, axes, scale);
				for(int r = 0; r < 3; r++)
				{
					position[r] = key.pivot_position[r] + (next->pivot_position[r] - key.pivot_position[r]) * t;
					for(int axis = 0; axis < 3; axis++)
						position[r] -= m[r * 3 + axis] * pivot[axis];
				}
				multiplier = 1;
			}
			// Smooth sub-frame wrap over the final frame interval (frames - 1, frames): the game
			// only evaluates integer frames 0..frames-1, so looping animations put their last
			// keyframe at frames - 1 without flag 0x200. Interpolate linearly into frame 0 here so
			// high-refresh playback flows across the loop instead of holding pose(N-1) and snapping.
			if(!next && wrap_last && a.frames > 1 && frame > double(a.frames - 1))
			{
				const std::uint32_t first = at(bank.frame_keys, channel.frame_keys, "frame key");
				if(first != key_index)
				{
					const animation_keyframe& start = at(bank.keyframes, first, "keyframe");
					if(parent == parent_at(at(bank.frames, std::size_t(a.start_frames) + start.frame, "frame"), channel.id))
					{
						const float wt = std::clamp(float(frame - double(a.frames - 1)), 0.0f, 1.0f);
						const vec3& pivot = at(bank.vectors, channel.vector, "channel pivot");
						const auto m0 = part_matrix_with(q, axes, scale, key.flags);
						const auto& q1 = at(bank.quaternions, start.quaternion, "rotation");
						const auto& ax1_raw = at(bank.quaternions, start.scale_axes, "scale axes");
						const auto& sc1_raw = at(bank.vectors, start.scale_vector, "scale");
						const auto m1 = part_matrix_with(q1, ax1_raw, sc1_raw, start.flags);
						const auto& pos1 = at(bank.vectors, start.position_vector, "position");
						vec3 piv0{}, piv1{};
						for(int r = 0; r < 3; r++)
						{
							piv0[r] = position[r] * multiplier;
							piv1[r] = pos1[r] * start.position_multiplier;
							for(int axis = 0; axis < 3; axis++)
							{
								piv0[r] += m0[r * 3 + axis] * pivot[axis];
								piv1[r] += m1[r * 3 + axis] * pivot[axis];
							}
						}
						const bool no_scale0 = (key.flags & 0x44) == 0x44;
						const bool no_scale1 = (start.flags & 0x44) == 0x44;
						const bool aligned0 = no_scale0 || (key.flags & 0x20) != 0;
						const bool aligned1 = no_scale1 || (start.flags & 0x20) != 0;
						if(no_scale0) scale = { 1, 1, 1 };
						const vec3 sc1 = no_scale1 ? vec3{ 1, 1, 1 } : sc1_raw;
						if(aligned0) axes = { 0, 0, 0, 1 };
						const std::array<float, 4> ax1 = aligned1 ? std::array<float, 4>{ 0, 0, 0, 1 } : ax1_raw;
						for(int k = 0; k < 3; k++)
							scale[k] += (sc1[k] - scale[k]) * wt;
						blend(q, q1, wt);
						blend(axes, ax1, wt);
						matrix_flags = (no_scale0 && no_scale1) ? 0x44 : ((aligned0 && aligned1) ? 0x20 : 0);
						const auto mt = part_matrix_with(q, axes, scale, matrix_flags);
						for(int r = 0; r < 3; r++)
						{
							position[r] = piv0[r] + (piv1[r] - piv0[r]) * wt;
							for(int axis = 0; axis < 3; axis++)
								position[r] -= mt[r * 3 + axis] * pivot[axis];
						}
						multiplier = 1;
					}
				}
			}
			// Gliding into the loop's first frame over the last `seam` frames (at most a quarter of it).
			const double window = std::min(seam, a.frames / 4.0);
			double into = window > 0 ? (frame - (double(a.frames) - window)) / window : 0;
			if(into > 0 && parent == parent_at(at(bank.frames, a.start_frames, "frame"), channel.id))
			{
				float s = float(std::min(into, 1.0));
				s = s * s * (3 - 2 * s);
				const animation_keyframe& start = at(bank.keyframes, at(bank.frame_keys, channel.frame_keys, "frame key"), "keyframe");
				const vec3& position2 = at(bank.vectors, start.position_vector, "position");
				const vec3& scale2 = at(bank.vectors, start.scale_vector, "scale");
				// Blend the final positions: blending position and multiplier apart and multiplying
				// afterwards overshoots midway, pulling parts apart once per loop.
				for(int k = 0; k < 3; k++)
				{
					const float from = position[k] * multiplier;
					position[k] = from + (position2[k] * start.position_multiplier - from) * s;
					scale[k] += (scale2[k] - scale[k]) * s;
				}
				blend(q, at(bank.quaternions, start.quaternion, "rotation"), s);
				blend(axes, at(bank.quaternions, start.scale_axes, "scale axes"), s);
				multiplier = 1;
			}
			const animation_object& object = at(bank.objects, at(bank.ntto_choices, std::size_t(channel.ntto) + f.ntto, "object choice"), "object");

			channel_pose p;
			p.id = channel.id;
			p.opacity = object.opacity;
			if(!object.invisible())
				p.object = object.object;
			for(std::size_t i = 0; i < a.morphs; i++)
			{
				const auto& m = at(bank.morphs, std::size_t(a.start_morphs) + i, "morph");
				if(m.channel == static_cast<std::uint16_t>(channel.id) && m.frame == whole)
				{
					p.morph = m;
					break;
				}
			}
			const std::array<float, 9> m = part_matrix_with(q, axes, scale, matrix_flags);
			for(int r = 0; r < 3; r++)
			{
				for(int k = 0; k < 3; k++)
					p.local.m[r][k] = m[r * 3 + k];
				p.local.m[r][3] = position[r] * multiplier;
			}
			result.push_back(p);
		}

		// The hierarchy can change per frame. It links channels by id.
		auto by_id = [&](std::int16_t id) -> std::optional<std::size_t> {
			for(std::size_t c = 0; c < result.size(); c++)
			{
				if(result[c].id == id)
					return c;
			}
			return std::nullopt;
		};
		for(std::size_t h = 0; h < f.hierarchy_count; h++)
		{
			const auto& link = at(bank.hierarchies, std::size_t(f.hierarchy_start) + h, "hierarchy");
			auto child = by_id(link[0]);
			auto parent = by_id(link[1]);
			if(child && parent && child != parent)
				result[*child].parent = parent;
		}
		return result;
	}

	std::vector<loop_channel_seam> animation_loop_seams(const animation_bank& bank, std::size_t animation_index)
	{
		if(animation_index >= bank.animations.size())
			return {};
		const std::uint16_t frames = bank.animations[animation_index].frames;
		if(frames <= 2)
			return {};

		auto max_axis_deg = [](const affine& a, const affine& b) {
			double best = 0.0;
			for(int col = 0; col < 3; ++col)
			{
				double ax = a.m[0][col], ay = a.m[1][col], az = a.m[2][col];
				double bx = b.m[0][col], by = b.m[1][col], bz = b.m[2][col];
				const double la = std::sqrt(ax * ax + ay * ay + az * az);
				const double lb = std::sqrt(bx * bx + by * by + bz * bz);
				if(la < 1e-6 || lb < 1e-6)
					continue;
				ax /= la; ay /= la; az /= la;
				bx /= lb; by /= lb; bz /= lb;
				const double cx = ay * bz - az * by;
				const double cy = az * bx - ax * bz;
				const double cz = ax * by - ay * bx;
				const double angle = std::atan2(std::sqrt(cx * cx + cy * cy + cz * cz), ax * bx + ay * by + az * bz) * 57.295779513;
				best = std::max(best, angle);
			}
			return best;
		};
		auto pos_dist = [](const affine& a, const affine& b) {
			const double dx = double(a.m[0][3]) - double(b.m[0][3]);
			const double dy = double(a.m[1][3]) - double(b.m[1][3]);
			const double dz = double(a.m[2][3]) - double(b.m[2][3]);
			return std::sqrt(dx * dx + dy * dy + dz * dz);
		};

		const auto p0 = pose(bank, animation_index, 0.0);
		const auto p1 = pose(bank, animation_index, 1.0);
		const auto pm2 = pose(bank, animation_index, double(frames - 2));
		const auto pm1 = pose(bank, animation_index, double(frames - 1));
		std::vector<loop_channel_seam> seams;
		for(std::size_t c = 0; c < p0.size() && c < p1.size() && c < pm2.size() && c < pm1.size(); ++c)
		{
			if(p0[c].parent != pm1[c].parent)
				continue;
			const double rot_seam = max_axis_deg(pm1[c].local, p0[c].local);
			const double rot_step = std::max(max_axis_deg(pm2[c].local, pm1[c].local), max_axis_deg(p0[c].local, p1[c].local));
			const double pos_seam = pos_dist(pm1[c].local, p0[c].local);
			const double pos_step = std::max(pos_dist(pm2[c].local, pm1[c].local), pos_dist(p0[c].local, p1[c].local));
			const bool rot_jump = rot_seam > 3.0 * rot_step + 0.5 && rot_seam <= 15.0;
			const bool pos_jump = pos_seam > 3.0 * pos_step + 0.005 && pos_seam <= 0.25;
			if(rot_jump || pos_jump)
				seams.push_back({ p0[c].id, p0[c].local, pm1[c].local });
		}
		return seams;
	}
}
