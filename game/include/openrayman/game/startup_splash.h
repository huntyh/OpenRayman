// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#pragma once

#include <algorithm>

namespace openrayman::game
{
	// Startup Ubi Soft splash screen (UbiSoft.gf from Vignette.cnt, card #243):
	// 0.25 s fade in from black, 1.75 s hold, 0.25 s fade out to black (~2.25 s total).
	// Any key, gamepad button or mouse click skips it immediately.
	struct startup_splash
	{
		enum class phase { none, fade_in, hold, fade_out };

		static constexpr float fade_in_seconds = 0.25f;
		static constexpr float hold_seconds = 1.75f;
		static constexpr float fade_out_seconds = 0.25f;
		static constexpr float total_seconds = fade_in_seconds + hold_seconds + fade_out_seconds;

		phase at = phase::none;
		float time = 0.0f;

		bool active() const { return at != phase::none; }

		void begin()
		{
			at = phase::fade_in;
			time = 0.0f;
		}

		void advance(float dt)
		{
			if(dt < 0.0f) dt = 0.0f;
			while(dt > 0.0f && at != phase::none)
			{
				const float length = at == phase::fade_in ? fade_in_seconds
					: at == phase::hold ? hold_seconds : fade_out_seconds;
				const float left = length - time;
				if(dt < left)
				{
					time += dt;
					break;
				}
				dt -= left;
				time = 0.0f;
				at = at == phase::fade_in ? phase::hold
					: at == phase::hold ? phase::fade_out : phase::none;
			}
		}

		void skip()
		{
			at = phase::none;
			time = 0.0f;
		}

		void reset()
		{
			at = phase::none;
			time = 0.0f;
		}

		// Opacity of the splash picture over solid black (0 = black, 1 = full picture).
		float alpha() const
		{
			if(at == phase::fade_in) return std::clamp(time / fade_in_seconds, 0.0f, 1.0f);
			if(at == phase::hold) return 1.0f;
			if(at == phase::fade_out) return std::clamp(1.0f - time / fade_out_seconds, 0.0f, 1.0f);
			return 0.0f;
		}
	};
}
