# The game's logic: live memory and the script interpreter. GPLv3, no dependencies beyond libopenrayman,
# so the engine, ortool and the tests can all run the game's scripts.

add_library(openrayman_game STATIC
	src/animation_player.cc
	src/camera.cc
	src/cutscene_skip.cc
	src/device_glyphs.cc
	src/dialog.cc
	src/gameplay_fixes.cc
	src/handlers.cc
	src/input.cc
	src/interpreter.cc
	src/generated.cc
	src/live_memory.cc
	src/mechanics.cc
	src/menu.cc
	src/options.cc
	src/particles.cc
	src/pose_improvements.cc
	src/profiler.cc
	src/rumble.cc
	src/saves.cc
	src/screen_text.cc
	src/smooth_motion.cc
	src/ui_text.cc
	src/visibility.cc
)
add_library(openrayman::game ALIAS openrayman_game)
target_include_directories(openrayman_game PUBLIC include)
target_link_libraries(openrayman_game PUBLIC openrayman::lib)
openrayman_warnings(openrayman_game)
target_compile_definitions(openrayman_game PRIVATE OPENRAYMAN_VERSION="${PROJECT_VERSION}")
