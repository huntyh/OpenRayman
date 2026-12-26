# The openrayman engine. GPLv3.

add_executable(openrayman WIN32
	main.cc
	game_trace.cc
	audio/music_player.cc
	audio/sound_player.cc
	renderer/gl.cc
	renderer/gl_device.cc
	renderer/gl_shaders.cc
	renderer/dialog_renderer.cc
	renderer/loading_screen.cc
	renderer/level_renderer.cc
)
target_include_directories(openrayman PRIVATE .)
target_compile_definitions(openrayman PRIVATE OPENRAYMAN_VERSION="${PROJECT_VERSION}")
target_link_libraries(openrayman PRIVATE openrayman::lib openrayman::game SDL3::SDL3 glad glm::glm)
openrayman_warnings(openrayman)

add_custom_command(TARGET openrayman POST_BUILD
	COMMAND ${CMAKE_COMMAND} -E copy_directory
		"${PROJECT_SOURCE_DIR}/data/glyphs"
		"$<TARGET_FILE_DIR:openrayman>/data/glyphs"
	COMMAND ${CMAKE_COMMAND} -E copy_directory
		"${PROJECT_SOURCE_DIR}/data/cursor"
		"$<TARGET_FILE_DIR:openrayman>/data/cursor"
	COMMENT "Copying device glyph and pointer assets")

if(WIN32)
	target_sources(openrayman PRIVATE "${PROJECT_SOURCE_DIR}/win32/app.rc")
endif()

target_compile_definitions(openrayman PRIVATE OPENRAYMAN_VULKAN=$<BOOL:${OPENRAYMAN_VULKAN}>
	OPENRAYMAN_DEV_TOOLS=$<BOOL:${OPENRAYMAN_DEV_TOOLS}>)
if(OPENRAYMAN_VULKAN)
	set(shader_dir "${CMAKE_CURRENT_SOURCE_DIR}/renderer/vulkan_shaders")
	set(shader_output "${CMAKE_CURRENT_BINARY_DIR}/vulkan_shaders")
	file(MAKE_DIRECTORY "${shader_output}")
	foreach(shader quad.vert browser.frag profiler.frag image.vert image.frag level.vert level.frag fullscreen.vert tone_map.frag hdr_output.frag)
		string(REPLACE "." "_" symbol "${shader}")
		set(header "${shader_output}/${symbol}.h")
		add_custom_command(OUTPUT "${header}"
			COMMAND glslang-standalone -V --target-env vulkan1.1 --vn "${symbol}"
				-o "${header}" "${shader_dir}/${shader}"
			DEPENDS glslang-standalone "${shader_dir}/${shader}"
				"${shader_dir}/coordinates.glsl" "${shader_dir}/parameters.glsl" "${shader_dir}/level_parameters.glsl" "${shader_dir}/tone_curve.inc" "${shader_dir}/hdr_curve.inc"
			VERBATIM)
		target_sources(openrayman PRIVATE "${header}")
	endforeach()
	target_sources(openrayman PRIVATE renderer/vulkan_device.cc renderer/gamescope.cc renderer/screen_colours.cc)
	target_include_directories(openrayman PRIVATE "${shader_output}")
	target_link_libraries(openrayman PRIVATE Vulkan::Headers)
	if(WIN32)
		target_link_libraries(openrayman PRIVATE dxgi)
	endif()
endif()
