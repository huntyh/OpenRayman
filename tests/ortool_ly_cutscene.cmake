cmake_minimum_required(VERSION 3.25)

# Card #213: freeing Ly in Bast_22 (its three cage locks, nodes 10, 12 and 13, removed as if shot)
# starts her cutscene. Its director (node 34) waits for the subtitle speaker (node 38) to show
# Ly's first line; that speaker must still be awake after Ly carries Rayman to her cage.
set(game "$ENV{OPENRAYMAN_GAME_DIR}")
if(game STREQUAL "")
	message("SKIPPED: OPENRAYMAN_GAME_DIR not set")
	return()
endif()

execute_process(COMMAND "${CMAKE_COMMAND}" -E env "ORTOOL_REMOVE=10,12,13@60" "ORTOOL_TEXT=1"
	"${ORTOOL}" run "${game}" Bast_22 1100 38
	OUTPUT_VARIABLE trace ERROR_VARIABLE errors RESULT_VARIABLE result)
if(NOT result EQUAL 0)
	message(FATAL_ERROR "Bast_22 Ly cutscene: ortool failed (${result}): ${errors}")
endif()
if(NOT trace MATCHES "id 20270 event 120 " OR NOT trace MATCHES "creator 0x[0-9A-F]+ id 180 event 5 ")
	message(FATAL_ERROR "Bast_22 Ly cutscene: the subtitle speaker (node 38) never showed Ly's first line")
endif()
