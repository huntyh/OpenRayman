#pragma once

#include <algorithm>

namespace openrayman::game
{
	// Short black fade around a level change that skips the loading picture (Load, Continue,
	// --loading-screens off, or levels without a vignette; card #239). Reuses the cutscene
	// skip's timing: 0.2 s to black, level load while covered, 0.3 s from black.
	struct level_fade
	{
		enum class phase { none, fade_out, load, fade_in };

		static constexpr float fade_out_seconds = 0.2f; // screen fades to black
		static constexpr float fade_in_seconds = 0.3f;  // new level fades in from black

		phase at = phase::none;
		float time = 0.0f;

		bool active() const { return at != phase::none; }
		// Pause scripts while fading to black and during the load frame; resume as the new level fades in.
		bool scripts_paused() const { return at == phase::fade_out || at == phase::load; }
		bool ready_to_load() const { return at == phase::load; }

		// Start a fade for a level change. When `already_black` is true (e.g. a cutscene skip
		// just covered the screen), jump straight to `load` so the level loads while covered
		// and then fades in over `fade_in_seconds`.
		void begin(bool already_black = false)
		{
			at = already_black ? phase::load : phase::fade_out;
			time = 0.0f;
		}

		void advance(float dt)
		{
			if(dt < 0.0f) dt = 0.0f;
			if(at == phase::fade_out)
			{
				time += dt;
				if(time >= fade_out_seconds)
				{
					at = phase::load;
					time = 0.0f;
				}
			}
			else if(at == phase::fade_in)
			{
				time += dt;
				if(time >= fade_in_seconds)
				{
					at = phase::none;
					time = 0.0f;
				}
			}
		}

		// Call immediately after the new level has loaded while at `phase::load`.
		void finish_load()
		{
			if(at == phase::load)
			{
				at = phase::fade_in;
				time = 0.0f;
			}
		}

		void reset()
		{
			at = phase::none;
			time = 0.0f;
		}

		// Opacity of the black overlay (0 = clear, 1 = solid black).
		float alpha() const
		{
			if(at == phase::fade_out) return std::clamp(time / fade_out_seconds, 0.0f, 1.0f);
			if(at == phase::load) return 1.0f;
			if(at == phase::fade_in) return std::clamp(1.0f - time / fade_in_seconds, 0.0f, 1.0f);
			return 0.0f;
		}

		// Audio gain follows the overlay (1 -> 0 while fading out, 0 at load, 0 -> 1 while fading in).
		float audio_gain() const { return 1.0f - alpha(); }
	};
}
