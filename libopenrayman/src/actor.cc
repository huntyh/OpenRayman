// This file is part of libopenrayman, licensed under the GNU Lesser General Public License v3.
// See LICENSE_libopenrayman in the repository root.

#include <openrayman/actor.h>
#include <openrayman/binary_reader.h>
#include <openrayman/error.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>

namespace openrayman
{
	namespace
	{
		// actor -> 3D data -> current state -> animation reference.
		constexpr std::uint32_t actor_3d_data = 0x00;
		constexpr std::uint32_t actor_standard_game = 0x04;
		constexpr std::uint32_t standard_game_shadow_byte = 0x29; // bit 0x04: draw the shadow
		constexpr std::uint32_t data_shadow_quality = 0xDC;      // u16, 0: no shadow
		constexpr std::uint32_t draw_flag_no_shadow = 0x20;      // in the super object's draw flags
		constexpr std::uint32_t data_current_state = 0x04;
		constexpr std::uint32_t data_object_list = 0x0C;
		constexpr std::uint32_t data_family = 0x14;
		constexpr std::uint32_t data_shadow_material = 0xCC; // a game material
		constexpr std::uint32_t data_shadow_size = 0xD4;     // 2 floats
		constexpr std::uint32_t family_first_state = 0x10;
		constexpr std::uint32_t family_state_count = 0x18; // u32
		constexpr std::uint32_t state_next = 0x00;
		constexpr std::uint32_t state_animation = 0x04;
		constexpr std::uint32_t object_list_entries = 0x04;
		constexpr std::uint32_t object_list_count = 0x0C; // u16
		constexpr std::uint32_t object_entry_size = 0x14; // scale, physical object, 3 unknown words

		std::string describe(const memory_location& at)
		{
			return std::format("{} +0x{:X}", at.block->id.to_string(), at.offset);
		}

		// Each channel's transform in the actor's own space: its parents applied, the actor's place not.
		std::vector<affine> actor_space(const std::vector<channel_pose>& channels)
		{
			std::vector<affine> space(channels.size());
			std::vector<std::uint8_t> visited(channels.size());
			auto resolve = [&](auto&& resolve, std::size_t c) -> affine {
				if(visited[c] == 2) return space[c];
				if(visited[c] == 1) return affine{}; // malformed hierarchy cycle
				visited[c] = 1;
				affine parent = channels[c].parent && *channels[c].parent < channels.size() ? resolve(resolve, *channels[c].parent) : affine{};
				space[c] = parent * channels[c].local;
				visited[c] = 2;
				return space[c];
			};
			for(std::size_t c = 0; c < channels.size(); c++)
				resolve(resolve, c);
			return space;
		}

		binary_reader reader_at(const memory_location& at, std::size_t size)
		{
			if(std::size_t(at.offset) + size > at.block->data.size())
				throw format_error("data at " + describe(at) + " runs past the loaded block");
			return binary_reader(std::span(at.block->data).subspan(at.offset, size));
		}
	}

	std::vector<actor_object> read_object_list(const memory_image& memory, const memory_location& list)
	{
		std::vector<actor_object> objects;
		std::uint16_t count = reader_at(list + object_list_count, 2).u16();
		if(!count)
			return objects;
		auto entries_at = memory.follow(list + object_list_entries);
		if(!entries_at)
			throw format_error("actor object list has entries but no entry array");
		memory_location entries = *entries_at;
		reader_at(entries, std::size_t(count) * object_entry_size); // bounds check
		for(std::uint16_t i = 0; i < count; i++)
		{
			memory_location entry = entries + i * object_entry_size;
			actor_object object;
			object.physical_object = memory.follow(entry + 4);
			if(auto scale = memory.follow(entry))
			{
				binary_reader r = reader_at(*scale, 12);
				float x = r.f32(), y = r.f32();
				object.scale = vec3{ x, y, r.f32() };
			}
			objects.push_back(object);
		}
		return objects;
	}

	actor read_actor(const memory_image& memory, const scene& tree, const animation_bank& bank, std::size_t node)
	{
		const scene_node& n = tree.node(node);
		actor result = n.data ? read_actor_at(memory, bank, *n.data, n.draw_flags) : actor{};
		result.node = node;
		return result;
	}

	actor read_actor_at(const memory_image& memory, const animation_bank& bank, const memory_location& at, std::uint32_t draw_flags)
	{
		actor result;
		auto data = memory.follow(at + actor_3d_data);
		if(!data)
			return result;

		if(auto list = memory.follow(*data + data_object_list))
			result.objects = read_object_list(memory, *list);

		// The animation a state plays, if it has one.
		auto animation_of = [&](const memory_location& state) -> std::optional<std::uint16_t> {
			auto reference = memory.follow(state + state_animation);
			if(!reference)
				return std::nullopt;
			// u16 frames, u8 speed, u8 channels, events, 3 floats, morph data, u16 animation index
			binary_reader r = reader_at(*reference, 0x1C);
			std::uint16_t frames = r.u16();
			r.u8();
			std::uint8_t channels = r.u8();
			r.skip(0x14);
			std::uint16_t index = r.u16();
			if(index >= bank.animations.size())
				throw format_error(std::format("actor at {} plays animation {}, beyond the bank's {}", describe(at), index, bank.animations.size()));
			// The reference repeats the animation's own counts: a good check that both are right.
			const animation& a = bank.animations[index];
			if(a.frames != frames || a.channels != channels)
				throw format_error(std::format("actor at {}: animation {} has {} frames and {} channels, its reference says {} and {}",
					describe(at), index, a.frames, a.channels, frames, channels));
			return index;
		};

		auto current = memory.follow(*data + data_current_state);
		if(current)
			result.animation = animation_of(*current);

		// Its shadow: a game material (whose first field is the visual material) and a size.
		if(auto game_material = memory.follow(*data + data_shadow_material))
		{
			if(auto visual = memory.follow(*game_material))
			{
				actor_shadow shadow;
				shadow.material = read_visual_material(memory, *visual);
				binary_reader size = reader_at(*data + data_shadow_size, 8);
				shadow.width = size.f32();
				shadow.length = size.f32();
				// Whether the game draws it now (0x44C570 in Rayman2.exe): scripts can switch it on.
				std::uint16_t quality = reader_at(*data + data_shadow_quality, 2).u16();
				bool switched_on = false;
				if(auto standard_game = memory.follow(at + actor_standard_game))
					switched_on = (reader_at(*standard_game + standard_game_shadow_byte, 1).u8() & 0x04) != 0;
				shadow.shown = quality != 0 && switched_on && !(draw_flags & draw_flag_no_shadow);
				result.shadow = shadow;
			}
		}

		// The family's states: a list linked through each state's first word.
		if(auto family = memory.follow(*data + data_family))
		{
			result.family = family;
			std::uint32_t count = reader_at(*family + family_state_count, 4).u32();
			auto state = memory.follow(*family + family_first_state);
			for(std::uint32_t i = 0; state && i < count; i++, state = memory.follow(*state + state_next))
			{
				if(current && *state == *current)
					result.state = result.states.size();
				result.states.push_back(animation_of(*state));
				result.state_at.push_back(*state);
			}
		}
		return result;
	}

	affine world_transform(const memory_image& memory, const scene& tree, std::size_t node)
	{
		affine world;
		for(std::optional<std::size_t> at = node; at; at = tree.node(*at).parent)
		{
			const scene_node& n = tree.node(*at);
			affine local;
			if(n.placement)
				local = affine::from(n.placement->matrix);
			else if(n.matrix && n.matrix->offset + 0x58 <= n.matrix->block->data.size())
				local = affine::from(read_transform(memory, *n.matrix));
			world = local * world;
		}
		return world;
	}

	actor_set read_actors(const memory_image& memory, const scene& tree, const animation_bank& bank)
	{
		actor_set result;
		for(std::size_t node : tree.node(tree.dynamic_world()).children)
		{
			if(tree.node(node).type != super_object_type::actor)
				continue;
			actor a = read_actor(memory, tree, bank, node);
			actor_set::entry e;
			e.node = node;
			e.world = world_transform(memory, tree, node);
			e.animation = a.animation;
			e.family = a.family;
			e.states = a.states;
			e.state_at = a.state_at;
			e.state = a.state;
			e.shadow = a.shadow;
			add_meshes(result, memory, a.objects, e.meshes, e.scales);
			result.actors.push_back(std::move(e));
		}
		return result;
	}

	void add_meshes(actor_set& set, const memory_image& memory, const std::vector<actor_object>& objects,
		std::vector<std::optional<std::size_t>>& meshes, std::vector<std::optional<vec3>>& scales)
	{
		for(const actor_object& object : objects)
		{
			std::optional<std::size_t> mesh;
			auto at = object.physical_object ? physical_object_geometry(memory, *object.physical_object) : std::nullopt;
			if(at)
			{
				auto found = std::ranges::find(set.mesh_physical_at, *object.physical_object);
				if(found == set.mesh_physical_at.end())
				{
					set.mesh_at.push_back(*at);
					set.mesh_physical_at.push_back(*object.physical_object);
					set.meshes.push_back(read_geometric_object(memory, *at));
					set.meshes.back().colour_sets = physical_object_colour_sets(memory, *object.physical_object);
					if(auto visual = memory.follow(*object.physical_object))
						set.meshes.back().lod_count = memory.read_u32(*visual + 4);
					set.meshes.back().bounding_centre = physical_object_bounding_centre(memory, *object.physical_object);
					found = set.mesh_physical_at.end() - 1;
				}
				mesh = std::size_t(found - set.mesh_physical_at.begin());
			}
			meshes.push_back(mesh);
			scales.push_back(object.scale);
		}
	}

	std::vector<posed_channel> pose_channels(const actor_set::entry& actor, const animation_bank& bank, double frame,
		const channel_positions& positions, const channel_positions& scales, const channel_positions& moves,
		const channel_transforms& transforms)
	{
		if(!actor.animation) return {};
		std::vector<channel_pose> channels = pose(bank, *actor.animation, frame, 0, actor.wrap_last_frame);
		// Per-channel local loop-seam closure (card #214): on continuous loops whose body wraps
		// smoothly across (N - 1, N) while individual channels carry an authored end-to-start
		// local jump (e.g. Rayman's Learn_31 vine-hang head, ch 8, whose scale_axes drift 2.1 deg),
		// hold those channels at end_local across (N - 1, N) so they don't snap in one frame, and
		// after a real wrap close the residual linearly over [0, N - 1] so children (ears) ride
		// rigidly without twitching.
		if(!actor.loop_seams.empty() && *actor.animation < bank.animations.size())
		{
			const std::uint16_t frames = bank.animations[*actor.animation].frames;
			if(frames > 2)
			{
				double f = std::fmod(frame, double(frames));
				if(!(f >= 0))
					f = f < 0 ? f + frames : 0;
				const bool on_wrap = actor.wrap_last_frame && f > double(frames - 1);
				if(on_wrap || actor.close_loop_seams)
				{
					const float w = on_wrap ? 0.0f : 1.0f - std::clamp(float(f / double(frames - 1)), 0.0f, 1.0f);
					for(const loop_channel_seam& seam : actor.loop_seams)
					{
						auto found = std::ranges::find(channels, seam.id, &channel_pose::id);
						if(found == channels.end())
							continue;
						if(on_wrap)
							found->local = seam.end_local;
						else if(w > 0.0f)
							for(int r = 0; r < 3; ++r)
								for(int k = 0; k < 4; ++k)
									found->local.m[r][k] += (seam.end_local.m[r][k] - seam.start_local.m[r][k]) * w;
					}
				}
			}
		}
		std::vector<posed_channel> result(channels.size());
		std::vector<std::uint8_t> visited(channels.size());
		// Our smoothing, only AFTER a switch (a loop's restart or a state change, set by the engine):
		// fade out of the pose drawn before it, in the actor's own space so the two animations' part
		// hierarchies need not match. Never ahead of a switch (a seam that glided into frame 0 early
		// showed a pose that never came: Jail_20, card 97). Not with script-placed parts.
		if(actor.blend > 0 && positions.empty() && scales.empty() && moves.empty() &&
			transforms.empty() && actor.blend_animation < bank.animations.size())
		{
			const std::vector<channel_pose> before = pose(bank, actor.blend_animation, actor.blend_frame);
			const std::vector<affine> from = actor_space(before), to = actor_space(channels);
			const float w = std::min(actor.blend, 1.0f);
			for(std::size_t c = 0; c < channels.size(); c++)
			{
				affine blended = to[c];
				auto same = std::ranges::find(before, channels[c].id, &channel_pose::id);
				if(same != before.end())
				{
					const affine& old = from[std::size_t(same - before.begin())];
					for(int r = 0; r < 3; r++)
						for(int k = 0; k < 4; k++)
							blended.m[r][k] += (old.m[r][k] - blended.m[r][k]) * w;
				}
				result[c] = { channels[c], actor.world, actor.world * blended };
				visited[c] = 2;
			}
		}
		// Resolve parents first, including hidden channels. A placed parent carries its children
		// with it, while each child's own placement can replace its final world position.
		auto resolve = [&](auto&& resolve, std::size_t c) -> affine {
			if(visited[c] == 2) return result[c].world;
			if(visited[c] == 1) return actor.world; // malformed hierarchy cycle
			visited[c] = 1;
			affine parent = channels[c].parent ? resolve(resolve, *channels[c].parent) : actor.world;
			affine local = channels[c].local;
			if(auto t = transforms.find(channels[c].id); t != transforms.end())
				local = t->second;
			// A scale the scripts set on the part (procedure 231) replaces the animation's along the
			// part's own axes (0x445F90 rebuilds the axes from the rotation x the new scale), and its
			// children follow. Multiplying it in made the Bast_20 beams 0.53 to 0.66 too short.
			if(auto s = scales.find(channels[c].id); s != scales.end())
				for(int k = 0; k < 3; k++)
				{
					const float length = std::sqrt(local.m[0][k] * local.m[0][k] + local.m[1][k] * local.m[1][k] + local.m[2][k] * local.m[2][k]);
					if(length < 1e-6f) continue;
					for(int r = 0; r < 3; r++)
						local.m[r][k] *= s->second[std::size_t(k)] / length;
				}
			affine world = parent * local;
			// The local argument to procedure 219 uses the actor's axes (0x46B7E1).
			bool moved = false;
			if(auto mv = moves.find(channels[c].id); mv != moves.end())
			{
				for(int r = 0; r < 3; r++)
					for(int axis = 0; axis < 3; axis++)
						world.m[r][3] += actor.world.m[r][axis] * mv->second[axis];
				moved = true;
			}
			if(auto p = positions.find(channels[c].id); p != positions.end())
			{
				for(std::size_t axis = 0; axis < 3; ++axis) world.m[axis][3] = p->second[axis];
				moved = true;
			}
			if(moved)
				if(const auto inverse = parent.inverse())
					local = *inverse * world;
			result[c] = { channels[c], parent, world };
			result[c].sample.local = local;
			visited[c] = 2;
			return world;
		};
		for(std::size_t c = 0; c < channels.size(); c++)
			resolve(resolve, c);
		return result;
	}

	void pose_actor(const actor_set::entry& actor, const animation_bank& bank, double frame, std::vector<posed_part>& out,
		const channel_positions& positions, const channel_positions& scales, const channel_positions& moves,
		const channel_transforms& transforms, const channel_draws& draws, std::optional<bool> actor_transparent, float alpha_level)
	{
		const float alpha = actor_transparent.value_or(false) ? alpha_level : 1;
		auto add = [&](std::size_t object, affine world, float opacity) {
			if(object >= actor.meshes.size() || !actor.meshes[object] || opacity <= 0)
				return;
			if(const auto& scale = actor.scales[object])
				for(int r = 0; r < 3; r++)
					for(int c = 0; c < 3; c++)
						world.m[r][c] *= (*scale)[c];
			out.push_back({ actor.node, *actor.meshes[object], world });
			out.back().alpha = opacity;
		};
		if(!actor.animation)
		{
			add(0, actor.world, alpha);
			return;
		}
		for(const auto& [part, parent, world] : pose_channels(actor, bank, frame, positions, scales, moves, transforms))
		{
			if(!part.object || draws.hides(part.id))
				continue;
			const bool authored_alpha = actor_transparent == false && part.opacity != 0xFF;
			bool transparent = actor_transparent.value_or(false) || authored_alpha;
			// The actor's alpha only when the actor itself is see-through: an opaque actor's +0x38 can be 0,
			// and a part made transparent by procedure 14 alone (no 16) would vanish; it keeps its own.
			float level = actor_transparent.value_or(false) ? alpha_level : part.opacity / 255.0f;
			if(auto draw = draws.parts.find(part.id); draw != draws.parts.end())
			{
				transparent = draw->second.transparent.value_or(transparent);
				level = draw->second.alpha.value_or(level);
			}
			std::size_t object = *part.object;
			if(part.morph && part.morph->amount >= 100)
				object = part.morph->target;
			const auto before = out.size();
			add(object, world, transparent ? level : 1);
			if(part.morph && part.morph->amount < 100 && out.size() != before &&
				part.morph->target < actor.meshes.size() && actor.meshes[part.morph->target])
			{
				out.back().morph_mesh = *actor.meshes[part.morph->target];
				out.back().morph_amount = part.morph->amount;
			}
		}
	}

	float pose_gap(const animation_bank& bank, std::uint16_t a, double a_frame, std::uint16_t b, double b_frame)
	{
		const std::vector<channel_pose> first = pose(bank, a, a_frame), second = pose(bank, b, b_frame);
		const std::vector<affine> one = actor_space(first), two = actor_space(second);
		float gap = 0;
		bool shared = false;
		for(std::size_t c = 0; c < second.size(); c++)
		{
			auto same = std::ranges::find(first, second[c].id, &channel_pose::id);
			if(same == first.end())
				continue;
			const affine& p = one[std::size_t(same - first.begin())];
			float d = 0;
			for(int axis = 0; axis < 3; axis++)
				d += (p.m[axis][3] - two[c].m[axis][3]) * (p.m[axis][3] - two[c].m[axis][3]);
			gap = std::max(gap, std::sqrt(d));
			shared = true;
		}
		return shared ? gap : std::numeric_limits<float>::infinity();
	}

	std::vector<placed_geometry> actor_geometry(const memory_image& memory, const scene& tree, const animation_bank& bank)
	{
		actor_set set = read_actors(memory, tree, bank);
		std::vector<posed_part> parts;
		for(const actor_set::entry& actor : set.actors)
			pose_actor(actor, bank, 0, parts);
		std::vector<placed_geometry> result;
		for(const posed_part& part : parts)
			result.push_back({ part.node, part.world, set.meshes[part.mesh] });
		return result;
	}
}
