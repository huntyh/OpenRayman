// OpenRayman is free software under the GNU General Public License, version 3.
#include "update.h"
#include <chrono>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>
#else
#include <dlfcn.h>
#endif

namespace launcher
{
	fs::path gog_folder()
	{
#ifdef _WIN32
		wchar_t path[32768];
		DWORD size = sizeof(path);
		if(RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\GOG.com\\Games\\1207658940",
			L"path", RRF_RT_REG_SZ, nullptr, path, &size) == ERROR_SUCCESS) return path;
#endif
		return {};
	}
	constexpr std::size_t limit = 1024 * 1024;
#ifdef _WIN32
	struct internet_handle
	{
		HINTERNET handle;
		~internet_handle() { if(handle) WinHttpCloseHandle(handle); }
		operator HINTERNET() const { return handle; }
	};
	static std::string request()
	{
		internet_handle session{WinHttpOpen(L"OpenRayman-Launcher", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, nullptr, nullptr, 0)};
		if(!session) return {};
		if(!WinHttpSetTimeouts(session, 2500, 2500, 2500, 2500)) return {};
		internet_handle connection{WinHttpConnect(session, L"api.github.com", INTERNET_DEFAULT_HTTPS_PORT, 0)};
		if(!connection) return {};
		internet_handle query{WinHttpOpenRequest(connection, L"GET", L"/repos/huntyh/OpenRayman/releases/latest",
			nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)};
		if(!query) return {};
		DWORD redirect = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
		if(!WinHttpSetOption(query, WINHTTP_OPTION_REDIRECT_POLICY, &redirect, sizeof(redirect))) return {};
		auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
		if(!WinHttpSendRequest(query, WINHTTP_NO_ADDITIONAL_HEADERS, 0, nullptr, 0, 0, 0) || !WinHttpReceiveResponse(query,nullptr)) return {};
		DWORD status = 0, length = sizeof(status);
		if(!WinHttpQueryHeaders(query, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &length, nullptr) || status != 200) return {};
		std::string answer;
		char buffer[8192];
		DWORD read = 0;
		do {
			if(std::chrono::steady_clock::now() >= deadline ||
				!WinHttpReadData(query, buffer, sizeof(buffer), &read) || answer.size() + read > limit) return {};
			answer.append(buffer, read);
		} while(read);
		return answer;
	}
#else
	// libcurl's stable C ABI. The numeric options below are from curl's public API;
	// using them keeps even the development headers optional.
	static std::size_t append(char* bytes, std::size_t size, std::size_t count, void* context)
	{
		auto& answer = *static_cast<std::string*>(context);
		if(size && count > (limit - answer.size()) / size) return 0;
		try { answer.append(bytes, size*count); } catch(...) { return 0; }
		return size*count;
	}
	static std::string request()
	{
		void* lib = dlopen("libcurl.so.4", RTLD_NOW | RTLD_LOCAL);
		if(!lib) return {};
		auto init = reinterpret_cast<void*(*)()>(dlsym(lib,"curl_easy_init"));
		auto cleanup = reinterpret_cast<void(*)(void*)>(dlsym(lib,"curl_easy_cleanup"));
		auto set = reinterpret_cast<int(*)(void*,int,...)>(dlsym(lib,"curl_easy_setopt"));
		auto perform = reinterpret_cast<int(*)(void*)>(dlsym(lib,"curl_easy_perform"));
		auto info = reinterpret_cast<int(*)(void*,int,...)>(dlsym(lib,"curl_easy_getinfo"));
		std::string answer;
		if(init && cleanup && set && perform && info)
			if(auto* curl = init()) {
				long status = 0;
				if(set(curl,10002,"https://api.github.com/repos/huntyh/OpenRayman/releases/latest") ||
					set(curl,10018,"OpenRayman-Launcher") || set(curl,13,5L) || set(curl,78,3L) ||
					set(curl,99,1L) || set(curl,64,1L) || set(curl,81,2L) ||
					set(curl,20011,append) || set(curl,10001,&answer) || perform(curl) ||
					info(curl,0x200002,&status) || status != 200) answer.clear();
				cleanup(curl);
			}
		dlclose(lib);
		return answer;
	}
#endif
	std::optional<release> check_update()
	{
		try {
			auto latest = parse_release(request());
			if(latest && newer(latest->tag, OPENRAYMAN_VERSION)) return latest;
		} catch(...) {}
		return {};
	}
}
