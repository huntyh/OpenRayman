// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#include <renderer/gamescope.h>

#include <string_view>

#ifdef __linux__
#include <SDL3/SDL_loadso.h>
#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_video.h>
#endif

namespace openrayman::gamescope
{
#ifdef __linux__
	namespace
	{
		// The few Xlib calls needed, loaded at run time as SDL does, so the game doesn't depend on X.
		struct xlib
		{
			using display = void;
			SDL_SharedObject* library = SDL_LoadObject("libX11.so.6");
			display* (*open)(const char*) = nullptr;
			int (*close)(display*) = nullptr;
			unsigned long (*root)(display*) = nullptr;
			unsigned long (*atom)(display*, const char*, int) = nullptr;
			int (*property)(display*, unsigned long, unsigned long, long, long, int, unsigned long,
				unsigned long*, int*, unsigned long*, unsigned long*, unsigned char**) = nullptr;
			int (*free)(void*) = nullptr;

			xlib()
			{
				if(!library) return;
				load(open, "XOpenDisplay");
				load(close, "XCloseDisplay");
				load(root, "XDefaultRootWindow");
				load(atom, "XInternAtom");
				load(property, "XGetWindowProperty");
				load(free, "XFree");
			}
			template<typename function>
			void load(function& out, const char* name) { out = reinterpret_cast<function>(SDL_LoadFunction(library, name)); }
			bool ready() const { return open && close && root && atom && property && free; }
		};
	}

	bool running()
	{
		const char* driver = SDL_GetCurrentVideoDriver();
		return driver && std::string_view(driver) == "x11" && SDL_getenv("GAMESCOPE_WAYLAND_DISPLAY");
	}

	std::optional<float> sdr_white_nits()
	{
		static const xlib x; // stays loaded: SDL uses the same library
		if(!x.ready()) return std::nullopt;
		// Steam and its settings live on the first server, games usually on the second. The
		// connection stays open; asking once a second is cheap.
		static xlib::display* const steam = x.open(":0");
		if(!steam) return std::nullopt;
		const unsigned long name = x.atom(steam, "GAMESCOPE_SDR_ON_HDR_CONTENT_BRIGHTNESS", 1);
		if(!name) return std::nullopt;
		unsigned long type = 0, count = 0, left = 0;
		int bits = 0;
		unsigned char* data = nullptr;
		std::optional<float> nits;
		constexpr unsigned long cardinal = 6; // XA_CARDINAL
		if(x.property(steam, x.root(steam), name, 0, 1, 0, cardinal, &type, &bits, &count, &left, &data) == 0 &&
			data && type == cardinal && bits == 32 && count == 1)
			nits = nits_from_property(*reinterpret_cast<const unsigned long*>(data)); // Xlib gives 32-bit items as longs
		if(data) x.free(data);
		return nits;
	}
#else
	bool running() { return false; }
	std::optional<float> sdr_white_nits() { return std::nullopt; }
#endif
}
