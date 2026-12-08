// This file is part of libopenrayman, licensed under the GNU Lesser General Public License v3.
// See LICENSE_libopenrayman in the repository root.

#pragma once

#include <openrayman/animation.h>
#include <openrayman/geometry.h>
#include <openrayman/scene.h>

#include <cstdint>
#include <map>
#include <optional>
#include <vector>

namespace openrayman
{
	// One entry of an actor's object list: the parts its animations can show.
	struct actor_object
	{
		std::optional<memory_location> physical_object;
		std::optional<vec3> scale;
	};

	// The dark blob an actor casts on the ground below it.
	struct actor_shadow
	{
		visual_material material; // Fix's shadow1_mxy_aaa in every case seen
		float width = 1, length = 1;  // the blob's size along the actor's X and Y
		// Whether the game draws it as saved; scripts may switch it on later (the Globox kids' is off).
		bool shown = false;
	};

	// An actor ("perso"): what it looks like and which animation its current state plays.
	// See docs/formats/animation.md.
	struct actor
	{
		std::size_t node = 0; // its super object, in the scene
		std::optional<std::uint16_t> animation; // in the animation bank, if its state has one
		std::vector<actor_object> objects;
		// Its family's states, in order, with the animation each plays, and which one it's in. The
		// saved state is often a placeholder that the game's scripts replace when the level starts.
		std::optional<memory_location> family;
		std::vector<std::optional<std::uint16_t>> states;
		std::vector<memory_location> state_at; // where each state is, to follow the scripts' choice
		std::optional<std::size_t> state;
		std::optional<actor_shadow> shadow;
	};

	// Reads the actor behind a super object of type actor. Throws format_error.
	actor read_actor(const memory_image& memory, const scene& tree, const animation_bank& bank, std::size_t node);

	// Reads an actor at its address, also one that isn't in the scene (a template the scripts copy
	// while the game runs). `draw_flags` are its super object's, if it has one. Throws format_error.
	actor read_actor_at(const memory_image& memory, const animation_bank& bank, const memory_location& at, std::uint32_t draw_flags = 0);

	// The entries of an object list (3D data +0xC): what each part looks like. Throws format_error.
	std::vector<actor_object> read_object_list(const memory_image& memory, const memory_location& list);

	// The world transform of a super object: its own and all its parents' transforms. Fix's actors
	// take theirs from the level header.
	affine world_transform(const memory_image& memory, const scene& tree, std::size_t node);

	// The actors of the dynamic world, ready to animate: each distinct mesh is read once, and an
	// actor's object list refers to them by index.
	struct actor_set
	{
		struct entry
		{
			std::size_t node = 0;
			affine world;
			std::optional<std::uint16_t> animation; // what it plays now
			bool loops = true;                      // whether that animation starts over at its end
			bool wrap_last_frame = false;           // smooth sub-frame wrap over (frames - 1, frames) into frame 0
			bool close_loop_seams = false;          // close per-channel local seams after a real loop wrap (#214)
			std::vector<loop_channel_seam> loop_seams; // locally seamed channels of the current continuous loop
			// Our own smoothing (docs/IMPROVEMENTS.md): just after a loop has really started over, or
			// after a state change whose first pose is close to the last one drawn, how much of that
			// earlier pose (an animation at a frame) still shows: 1 at the switch, fading to 0.
			float blend = 0;
			std::uint16_t blend_animation = 0;
			double blend_frame = 0;
			std::optional<memory_location> family;  // see actor
			std::vector<std::optional<std::uint16_t>> states;
			std::vector<memory_location> state_at;
			std::optional<std::size_t> state;
			std::vector<std::optional<std::size_t>> meshes; // per object list entry, if it has one
			std::vector<std::optional<vec3>> scales;        // per object list entry
			std::optional<actor_shadow> shadow;
		};
		std::vector<geometric_object> meshes;
		std::vector<memory_location> mesh_at; // per mesh: its geometric object
		std::vector<memory_location> mesh_physical_at; // distinct physical objects can share geometry but have different colours
		std::vector<entry> actors;
	};

	// Adds what an object list's entries show to the set's meshes (each physical object once), and
	// appends each entry's mesh and scale.
	void add_meshes(actor_set& set, const memory_image& memory, const std::vector<actor_object>& objects,
		std::vector<std::optional<std::size_t>>& meshes, std::vector<std::optional<vec3>>& scales);

	// Reads every actor in the dynamic world. Throws format_error.
	actor_set read_actors(const memory_image& memory, const scene& tree, const animation_bank& bank);

	// One part of a posed actor: which mesh, and where.
	struct posed_part
	{
		std::size_t node = 0; // the actor's super object
		std::size_t mesh = 0; // in actor_set::meshes
		affine world;
		std::optional<std::size_t> morph_mesh;
		std::uint8_t morph_amount = 0;
		float alpha = 1;
	};

	// Appends an actor's parts at a frame of its current animation (see pose()). Actors without an
	// animation show their first object, if they have one.
	// Script placements are world points keyed by channel id (not animation array index).
	using channel_positions = std::map<std::int16_t, vec3>;
	using channel_transforms = std::map<std::int16_t, affine>;
	struct channel_draw
	{
		std::optional<bool> hidden;
		std::optional<bool> transparent;
		std::optional<float> alpha;
	};
	struct channel_draws
	{
		bool hidden = false;
		std::map<std::int16_t, channel_draw> parts;
		bool hides(std::int16_t id) const
		{
			const auto found = parts.find(id);
			return found == parts.end() ? hidden : found->second.hidden.value_or(hidden);
		}
	};

	struct posed_channel
	{
		channel_pose sample;
		affine parent;
		affine world;
	};
	std::vector<posed_channel> pose_channels(const actor_set::entry& actor, const animation_bank& bank, double frame,
		const channel_positions& positions = {}, const channel_positions& scales = {}, const channel_positions& moves = {},
		const channel_transforms& transforms = {});

	// How far apart two poses are: the largest distance between the actor-space positions of the
	// channels both animations have (by channel id), parents applied. Infinite when they share none.
	float pose_gap(const animation_bank& bank, std::uint16_t a, double a_frame, std::uint16_t b, double b_frame);
	void pose_actor(const actor_set::entry& actor, const animation_bank& bank, double frame, std::vector<posed_part>& out,
		const channel_positions& positions = {}, const channel_positions& scales = {}, const channel_positions& moves = {},
		const channel_transforms& transforms = {}, const channel_draws& draws = {},
		std::optional<bool> actor_transparent = std::nullopt, float alpha_level = 1);

	// Geometry of every actor in the dynamic world, posed at the first frame of its current
	// animation.
	std::vector<placed_geometry> actor_geometry(const memory_image& memory, const scene& tree, const animation_bank& bank);
}
