// OpenRayman is free software under the GNU General Public License, version 3.
#pragma once

#include <algorithm>

namespace openrayman::game
{
	// Ours: a cutscene skip fades to black, fast-forwards behind the black, then fades back in, so
	// its second or so of scripts doesn't look like a frozen frame (user, 2026-12-03).
	struct skip_fade
	{
		enum class phase { none, fade_out, black, fade_in };

		static constexpr float fade_out_seconds = 0.2f;
		static constexpr float fade_in_seconds = 0.3f;

		phase at = phase::none;
		float time = 0.0f;

		// How black the screen is, 0..1.
		float darkness() const
		{
			switch(at)
			{
				case phase::fade_out: return std::clamp(time / fade_out_seconds, 0.0f, 1.0f);
				case phase::black: return 1.0f;
				case phase::fade_in: return std::clamp(1 - time / fade_in_seconds, 0.0f, 1.0f);
				default: return 0.0f;
			}
		}

		// Every frame of a running skip. True while the screen still fades and the scene plays on;
		// false once a fully black frame was shown and the fast-forward may run.
		bool darken(float dt)
		{
			if(at == phase::black) return false;
			if(at != phase::fade_out)
			{
				// From wherever the last skip's fade-in has got to: from the start if there is none.
				time = darkness() * fade_out_seconds;
				at = phase::fade_out;
			}
			if(time >= fade_out_seconds)
			{
				at = phase::black;
				return false;
			}
			time += dt;
			return true;
		}

		// The fast-forward is over. Into a new level the black stays until its picture has come in.
		void finish(bool stay_black)
		{
			at = stay_black ? phase::black : phase::fade_in;
			time = 0.0f;
		}

		// Every frame without a running skip; one stopped while darkening fades back from there. One
		// stopped while black (another window, a key, the pause menu) comes back too, unless another
		// level is on its way.
		void lighten(float dt, bool level_coming)
		{
			if(at == phase::black && !level_coming) finish(false);
			if(at == phase::fade_out)
			{
				time = fade_in_seconds * (1 - darkness());
				at = phase::fade_in;
			}
			if(at == phase::fade_in && (time += dt) >= fade_in_seconds) *this = {};
		}
	};
}
