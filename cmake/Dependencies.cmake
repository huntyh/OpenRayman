# Third party dependencies, fetched at configure time and pinned to exact versions.
include(FetchContent)

if(OPENRAYMAN_BUILD_ENGINE)
	set(SDL_SHARED OFF CACHE BOOL "" FORCE)
	set(SDL_STATIC ON CACHE BOOL "" FORCE)
	set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
	set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
	FetchContent_Declare(SDL3
		URL https://github.com/libsdl-org/SDL/releases/download/release-3.4.20/SDL3-3.4.20.tar.gz
		DOWNLOAD_EXTRACT_TIMESTAMP ON)
	FetchContent_MakeAvailable(SDL3)

	FetchContent_Declare(glm
		URL https://github.com/g-truc/glm/archive/refs/tags/1.0.1.tar.gz
		DOWNLOAD_EXTRACT_TIMESTAMP ON)
	FetchContent_MakeAvailable(glm)
endif()

if(OPENRAYMAN_BUILD_TESTS)
	FetchContent_Declare(doctest
		URL https://github.com/doctest/doctest/archive/refs/tags/v2.4.12.tar.gz
		DOWNLOAD_EXTRACT_TIMESTAMP ON)
	FetchContent_MakeAvailable(doctest)
endif()

# Experimental Vulkan renderer (card 180): headers, and glslang to compile the shaders to
# SPIR-V at build time. The Vulkan library itself is loaded at run time through SDL.
if(OPENRAYMAN_BUILD_ENGINE AND OPENRAYMAN_VULKAN)
	FetchContent_Declare(VulkanHeaders
		URL https://github.com/KhronosGroup/Vulkan-Headers/archive/refs/tags/v1.3.296.tar.gz
		DOWNLOAD_EXTRACT_TIMESTAMP ON)
	FetchContent_MakeAvailable(VulkanHeaders)

	set(ENABLE_OPT OFF CACHE BOOL "" FORCE)
	set(ENABLE_HLSL OFF CACHE BOOL "" FORCE)
	set(ENABLE_CTEST OFF CACHE BOOL "" FORCE)
	set(GLSLANG_TESTS OFF CACHE BOOL "" FORCE)
	set(GLSLANG_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
	set(ENABLE_GLSLANG_BINARIES ON CACHE BOOL "" FORCE)
	FetchContent_Declare(glslang
		URL https://github.com/KhronosGroup/glslang/archive/refs/tags/15.1.0.tar.gz
		DOWNLOAD_EXTRACT_TIMESTAMP ON)
	FetchContent_MakeAvailable(glslang)
endif()
