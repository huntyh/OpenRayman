// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#include <renderer/screen_colours.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <SDL3/SDL_video.h>

namespace openrayman
{
	void* screen_of(SDL_Window* window)
	{
		const auto handle = static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(window),
			SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
		return handle ? MonitorFromWindow(handle, MONITOR_DEFAULTTONEAREST) : nullptr;
	}

	std::optional<screen_primaries> read_primaries(void* screen)
	{
		using Microsoft::WRL::ComPtr;
		ComPtr<IDXGIFactory1> factory;
		if(!screen || FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return std::nullopt;
		ComPtr<IDXGIAdapter1> adapter;
		for(UINT a = 0; SUCCEEDED(factory->EnumAdapters1(a, adapter.ReleaseAndGetAddressOf())); a++)
		{
			ComPtr<IDXGIOutput> output;
			for(UINT o = 0; SUCCEEDED(adapter->EnumOutputs(o, output.ReleaseAndGetAddressOf())); o++)
			{
				ComPtr<IDXGIOutput6> detailed;
				DXGI_OUTPUT_DESC1 d{};
				if(FAILED(output.As(&detailed)) || FAILED(detailed->GetDesc1(&d)) || d.Monitor != screen) continue;
				const screen_primaries found{{d.RedPrimary[0], d.RedPrimary[1]}, {d.GreenPrimary[0], d.GreenPrimary[1]},
					{d.BluePrimary[0], d.BluePrimary[1]}};
				return believable(found) ? std::optional(found) : std::nullopt;
			}
		}
		return std::nullopt;
	}
}
#else
namespace openrayman
{
	void* screen_of(SDL_Window*) { return nullptr; }
	std::optional<screen_primaries> read_primaries(void*) { return std::nullopt; }
}
#endif
