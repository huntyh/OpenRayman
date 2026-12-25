# The download packages: `cpack` in a build folder makes a zip (Windows) or tar.gz (Linux) with the
# programs, our own data and the licences. Never any game files. Use the *-package presets.
if(NOT OPENRAYMAN_BUILD_ENGINE OR NOT OPENRAYMAN_BUILD_TOOLS OR ANDROID)
	return()
endif()

# A component of our own, so nothing the dependencies install gets in.
set(package_component openrayman)
install(TARGETS openrayman openrayman-launcher ortool
	RUNTIME DESTINATION . COMPONENT ${package_component})
install(DIRECTORY data/glyphs data/cursor DESTINATION data COMPONENT ${package_component})
install(FILES docs/PLAYING.md DESTINATION . RENAME README.md COMPONENT ${package_component})
install(FILES LICENSE_openrayman LICENSE_libopenrayman THIRD_PARTY_LICENSES.md
	DESTINATION . COMPONENT ${package_component})
# THIRD_PARTY_LICENSES.md links to it at this place.
install(FILES lib/glad/LICENSE-Apache-2.0.txt DESTINATION lib/glad COMPONENT ${package_component})

set(CPACK_PACKAGE_NAME OpenRayman)
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
if(WIN32)
	set(CPACK_GENERATOR ZIP)
	set(CPACK_PACKAGE_FILE_NAME "OpenRayman-${PROJECT_VERSION}-windows-x64")
else()
	set(CPACK_GENERATOR TGZ)
	set(CPACK_PACKAGE_FILE_NAME "OpenRayman-${PROJECT_VERSION}-linux-${CMAKE_SYSTEM_PROCESSOR}")
endif()
set(CPACK_INSTALL_CMAKE_PROJECTS "${CMAKE_BINARY_DIR};${PROJECT_NAME};${package_component};/")
set(CPACK_STRIP_FILES ON)
include(CPack)
