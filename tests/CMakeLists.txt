add_executable(openrayman_tests
	rumble_tests.cc
	light_tests.cc
	save_tests.cc
	options_tests.cc
	menu_tests.cc
	main.cc
	binary_reader_tests.cc
	checksum_tests.cc
	format_tests.cc
	game_data_tests.cc
	bnm_tests.cc
	animation_tests.cc
	particle_tests.cc
	level_tests.cc
	camera_collision_tests.cc
	actor_sweep_tests.cc
	device_glyphs_tests.cc
	idle_cursor_tests.cc
	screen_text_tests.cc
	smooth_motion_tests.cc
)
target_link_libraries(openrayman_tests PRIVATE openrayman::lib openrayman::game doctest::doctest)
if(OPENRAYMAN_BUILD_ENGINE)
	target_sources(openrayman_tests PRIVATE submission_tests.cc view_tests.cc)
	target_include_directories(openrayman_tests PRIVATE ../src)
	target_link_libraries(openrayman_tests PRIVATE glad glm::glm)
	if(OPENRAYMAN_VULKAN)
		target_sources(openrayman_tests PRIVATE vulkan_surface_tests.cc tone_curve_tests.cc screen_colours_tests.cc)
		target_compile_definitions(openrayman_tests PRIVATE OPENRAYMAN_VULKAN=1)
		target_link_libraries(openrayman_tests PRIVATE Vulkan::Headers)
	endif()
endif()
if(TARGET launcher_model)
	target_sources(openrayman_tests PRIVATE launcher_tests.cc)
	target_link_libraries(openrayman_tests PRIVATE launcher_model)
endif()
openrayman_warnings(openrayman_tests)
target_compile_definitions(openrayman_tests PRIVATE OPENRAYMAN_TEST_VERSION="${PROJECT_VERSION}")

# Tests against a real installation run when OPENRAYMAN_GAME_DIR is set, and are skipped otherwise.
# One ctest entry per test file (doctest's source-file filter), so ctest -j runs them side by side.
get_target_property(openrayman_test_sources openrayman_tests SOURCES)
foreach(source IN LISTS openrayman_test_sources)
	get_filename_component(stem "${source}" NAME_WE)
	if(stem STREQUAL "main")
		continue()
	endif()
	get_filename_component(file "${source}" NAME)
	add_test(NAME openrayman_tests_${stem} COMMAND openrayman_tests "--source-file=*${file}")
endforeach()

# ortool's output, checked by checksum (see ortool_check.cmake). After a deliberate change, the failing
# check saves the new output under build/<preset>/tests/ortool_output and prints the new checksum.
function(ortool_check name expected)
	add_test(NAME ortool_${name}
		COMMAND ${CMAKE_COMMAND} -DORTOOL=$<TARGET_FILE:ortool> -DNAME=${name} "-DARGS=${ARGN}" -DEXPECTED=${expected}
			-DOUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/ortool_output -P ${CMAKE_CURRENT_SOURCE_DIR}/ortool_check.cmake)
	set_tests_properties(ortool_${name} PROPERTIES SKIP_REGULAR_EXPRESSION "SKIPPED:")
endfunction()

ortool_check(help
	3c6b4c2cabd72a5f1321d2369b2e6cef95e3c88817999038ae5c8f11edd969b4
	help)
ortool_check(level_learn_10
	489746cf2620b2de2776894f6ba725e6d3edce4258767693b1a9a0b64ec9539d
	level <game> Learn_10)
ortool_check(scene_learn_10
	3fe286e1d8312574c6873d4cfbb6cac2a79abcbd65485434cba37ce83effa1c9
	scene <game> Learn_10)
ortool_check(lights_learn_10
	876acac9d431a97e3382d98f35d222270eecec3a571a84a7aea3be22aacb21c4
	lights <game> Learn_10)
ortool_check(motion_learn_10
	a6320d837212e5b1495b5bd30e4ed9f0f4830ec949d27fd68a03a102e43f2475
	motion <game> Learn_10)
ortool_check(states_learn_10_cage
	23004b4c93ad4163b9b5be4ec49f6e0b5040dd564431d57eee8150ad473f20bc
	states <game> Learn_10 53)
ortool_check(brain_learn_10
	864b40b3a3f85e05898513aebc4b6bdc9f7df1b24038aab02c935e2e049dc6a1
	brain <game> Learn_10)
ortool_check(brain_learn_10_rayman
	badc103a48990cbb2b291844d0939a5804600a63a2e4037b3ebabcb053d3902e
	brain <game> Learn_10 84)
ortool_check(brain_all
	2bb89eb2af4a3ac3bb2fab563becd3401015ee4897f491b56db81f52a18ae82f
	brain <game> all)

add_test(NAME ortool_bast_20_timed_lums
	COMMAND ${CMAKE_COMMAND} -DORTOOL=$<TARGET_FILE:ortool> -P ${CMAKE_CURRENT_SOURCE_DIR}/ortool_timed_lums.cmake)
set_tests_properties(ortool_bast_20_timed_lums PROPERTIES SKIP_REGULAR_EXPRESSION "SKIPPED:")
add_test(NAME ortool_bast_22_ly_cutscene
	COMMAND ${CMAKE_COMMAND} -DORTOOL=$<TARGET_FILE:ortool> -P ${CMAKE_CURRENT_SOURCE_DIR}/ortool_ly_cutscene.cmake)
set_tests_properties(ortool_bast_22_ly_cutscene PROPERTIES SKIP_REGULAR_EXPRESSION "SKIPPED:")
add_test(NAME ortool_jail_20_fan_scale
	COMMAND ${CMAKE_COMMAND} -DORTOOL=$<TARGET_FILE:ortool> -P ${CMAKE_CURRENT_SOURCE_DIR}/ortool_fan_scale.cmake)
set_tests_properties(ortool_jail_20_fan_scale PROPERTIES SKIP_REGULAR_EXPRESSION "SKIPPED:")
add_test(NAME ortool_next_levels_handlers
	COMMAND ${CMAKE_COMMAND} -DORTOOL=$<TARGET_FILE:ortool> -P ${CMAKE_CURRENT_SOURCE_DIR}/ortool_next_levels_handlers.cmake)
set_tests_properties(ortool_next_levels_handlers PROPERTIES SKIP_REGULAR_EXPRESSION "SKIPPED:")

add_test(NAME ortool_camera_visibility
	COMMAND ${CMAKE_COMMAND} -DORTOOL=$<TARGET_FILE:ortool> -P ${CMAKE_CURRENT_SOURCE_DIR}/ortool_camera_visibility.cmake)
set_tests_properties(ortool_camera_visibility PROPERTIES SKIP_REGULAR_EXPRESSION "SKIPPED:")
