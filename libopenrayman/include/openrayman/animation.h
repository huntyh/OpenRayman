// This file is part of libopenrayman, licensed under the GNU Lesser General Public License v3.
// See LICENSE_libopenrayman in the repository root.

#pragma once

#include <openrayman/geometry.h>
#include <openrayman/memory_image.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <vector>

namespace openrayman
{
	// Converts a quaternion (x, y, z, w), not necessarily normalized, to a row-major 3x3 rotation
	// matrix for column vectors. A zero quaternion gives the identity.
	inline std::array<float, 9> quaternion_to_matrix(float x, float y, float z, float w)
	{
		const float length_squared = x * x + y * y + z * z + w * w;
		if(length_squared == 0.0f)
			return { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
		const float inverse = 1.0f / std::sqrt(length_squared);
		x *= inverse;
		y *= inverse;
		z *= inverse;
		w *= inverse;
		return {
			1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w),
			2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w),
			2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y),
		};
	}

	// One animation ("A3D"): counts, and where its data starts in the bank's shared arrays.
	struct animation
	{
		std::uint16_t speed = 0;
		std::uint16_t vectors = 0, quaternions = 0, hierarchies = 0, ntto = 0, ntto_per_channel = 0;
		std::uint16_t channels = 0, frames = 0, keyframes = 0, events = 0, morphs = 0;
		std::uint16_t start_vectors = 0, start_quaternions = 0, start_hierarchies = 0, start_ntto = 0;
		std::uint16_t start_frames = 0, start_channels = 0, start_events = 0, start_morphs = 0;
	};

	// Per animation frame: which channel hierarchy is active.
	struct animation_frame
	{
		std::uint16_t quaternion = 0, vector = 0;
		std::uint16_t hierarchy_count = 0, hierarchy_start = 0;
		std::uint16_t ntto = 0; // index into each channel's object choices
	};

	// A channel is one moving part.
	struct animation_channel
	{
		std::int16_t id = 0;
		std::uint16_t vector = 0;
		std::uint16_t ntto = 0;         // first of this channel's object choices (in ntto_choices)
		std::uint32_t frame_keys = 0;   // first of this channel's per-frame keyframe indices
		std::uint32_t keyframe = 0;
	};

	// Which object a channel shows ("NTTO"): an index into the actor's object list.
	struct animation_object
	{
		std::uint16_t flags = 0;
		std::uint16_t object = 0;
		// How opaque the part is shown (0..254; 255 = as the actor), when the actor's draw flags
		// carry 0x8 (Rayman2.exe 0x41A400, 0x40E0D0). Rayman's shot fades out this way.
		std::uint8_t opacity = 0xFF;
		bool invisible() const { return flags & 0x2; }
	};

	struct animation_keyframe
	{
		vec3 pivot_position{}; // position of the channel's pivot when this keyframe is reached
		float position_multiplier = 1;
		std::uint16_t frame = 0, flags = 0;
		std::uint16_t quaternion = 0, scale_vector = 0, position_vector = 0;
		// A second rotation that turns the axes the scale stretches along (not the part itself):
		// the identity unless flag 0x20 is clear and the scale is uneven. See part_matrix in animation.cc.
		std::uint16_t scale_axes = 0;
		// The preceding key enables easing; this key supplies e in t * (1 + e * (t - 1)), e = ease / 8192.
		std::int16_t ease = 0;
		bool last() const { return flags & 0x80; }
		// After the last keyframe, blend back to the first (else hold the last pose until the loop).
		bool loops_to_first() const { return flags & 0x200; }
	};

	// The animations of Fix and a level, in the engine's shared arrays: Fix's come first, the
	// level's are appended, and all indices are into the combined arrays. See
	// docs/formats/animation.md.
	struct animation_bank
	{
		struct morph_record
		{
			std::uint8_t target = 0, amount = 0;
			std::uint16_t channel = 0, frame = 0, unknown = 0;
		};
		std::vector<animation> animations;
		std::vector<vec3> vectors;
		std::vector<std::array<float, 4>> quaternions; // x, y, z, w
		std::vector<std::array<std::int16_t, 2>> hierarchies; // child channel id, parent channel id
		std::vector<animation_object> objects;
		std::vector<animation_frame> frames;
		std::vector<animation_channel> channels;
		std::vector<std::uint16_t> ntto_choices;
		std::vector<std::uint32_t> frame_keys;
		std::vector<animation_keyframe> keyframes;
		std::vector<morph_record> morphs;
		std::size_t fix_animations = 0;
		// The animations' events (12 bytes each: descriptor pointer, frame, part, ...) live in one
		// array in Fix's memory, Fix's first; the level's come from the level GPT and the engine copies
		// them in behind Fix's at load. `events_at` is where the array starts, `fix_events` how many
		// are Fix's, and `level_events` the level's records with their descriptor's address resolved.
		struct level_event
		{
			std::uint32_t descriptor = 0;     // address of the event descriptor, 0 for none
			std::array<std::byte, 8> rest{};  // the record's other 8 bytes, as stored
		};
		std::optional<memory_location> events_at;
		std::uint32_t fix_events = 0;
		std::vector<level_event> level_events;
	};

	// Reads Fix's bank (arrays in Fix's memory, located by Fix.gpt) and appends the level's
	// (inline in the level GPT). Throws format_error.
	animation_bank read_animation_bank(const level_files& files);

	// One channel of an animation at one frame.
	struct channel_pose
	{
		std::int16_t id = 0;
		std::optional<std::size_t> parent;   // index of the parent channel, if any
		std::optional<std::uint16_t> object; // index in the actor's object list; none if hidden
		std::optional<animation_bank::morph_record> morph;
		affine local;                        // relative to the parent channel, or to the actor
		std::uint8_t opacity = 0xFF;
	};

	// Evaluates an animation at a frame, which may lie between frames and wraps around the
	// animation's length. Positions, scales and rotations are blended between keyframes; which
	// objects show and how channels link come from the whole frame. After a channel's last
	// keyframe it blends back to its first if the keyframe says so, else holds. Blends are eased as
	// each keyframe asks (Rayman2.exe 0x41A610). Throws format_error on indices outside the bank.
	//
	// `seam` (frames, 0 = as the game) smooths an animation that loops onto itself: over its last
	// `seam` frames the pose glides into its first frame, hiding a mismatch between the two that the
	// game shows as a jump (the swinging cages). Our own improvement, not the game's.
	//
	// `wrap_last` (false = as the game): on strictly fractional frames in (frames - 1, frames),
	// linearly interpolates channels whose last keyframe has no 0x200 flag from their final pose
	// back into frame 0. At integer frames (including frames - 1) the pose is unchanged; for
	// smooth sub-frame playback of continuous loops, this prevents freezing on frame N - 1 for a
	// full animation frame before snapping to frame 0.
	std::vector<channel_pose> pose(const animation_bank& bank, std::size_t animation_index, double frame, double seam = 0, bool wrap_last = false);

	// One channel of a looping animation whose final frame jumps sharply back to frame 0 in
	// local space (for example a 2-keyframe scale_axes drift such as Rayman's Learn_31 vine-hang
	// head, channel 8 of animation 30).
	struct loop_channel_seam
	{
		std::int16_t id = 0;
		affine start_local; // local transform at frame 0
		affine end_local;   // local transform at frame N - 1
	};

	// Finds channels of `animation_index` whose local transform at frame N - 1 jumps to frame 0
	// by far more than their adjacent single-frame step (capped to small seams <= 15 deg / 0.25
	// units so intended cuts are left alone). Returns empty for animations with <= 2 frames.
	std::vector<loop_channel_seam> animation_loop_seams(const animation_bank& bank, std::size_t animation_index);
}
