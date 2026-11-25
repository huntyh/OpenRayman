# OpenRayman is free software: GPL version 3. See LICENSE_openrayman.
cmake_minimum_required(VERSION 3.25)

set(game "$ENV{OPENRAYMAN_GAME_DIR}")
if(game STREQUAL "")
	message("SKIPPED: OPENRAYMAN_GAME_DIR not set")
	return()
endif()

foreach(level Bast_22 Learn_60 Ski_10 Ski_60)
	if(level STREQUAL "Bast_22")
		set(node 56)
	elseif(level STREQUAL "Learn_60")
		set(node 61)
	elseif(level STREQUAL "Ski_10")
		set(node 80)
	else()
		set(node 50)
	endif()
	execute_process(COMMAND "${CMAKE_COMMAND}" -E env "ORTOOL_START=new"
		"${ORTOOL}" run "${game}" "${level}" 600 ${node} "Up:0-500,A:100-150,Space:300-350"
		OUTPUT_VARIABLE trace ERROR_VARIABLE errors RESULT_VARIABLE result)
	if(NOT result EQUAL 0)
		message(FATAL_ERROR "${level}: ortool failed (${result}): ${errors}")
	endif()
	if(NOT trace MATCHES "0 handlers missing:")
		message(FATAL_ERROR "${level}: missing handlers in first-visit run:\n${trace}")
	endif()
endforeach()

# Levels whose first visit runs with no player keys; Ly_10 is the first of them where Fix's always
# actor id 7 (the story picture before a dialog) calls procedure 410 (0x4710C0 case 0x19A).
foreach(level Ly_10 Ly_20 Raycap Seat_11)
	execute_process(COMMAND "${CMAKE_COMMAND}" -E env "ORTOOL_START=new"
		"${ORTOOL}" run "${game}" "${level}" 600
		OUTPUT_VARIABLE trace ERROR_VARIABLE errors RESULT_VARIABLE result)
	if(NOT result EQUAL 0)
		message(FATAL_ERROR "${level}: ortool failed (${result}): ${errors}")
	endif()
	if(NOT trace MATCHES "0 handlers missing:")
		message(FATAL_ERROR "${level}: missing handlers in first-visit run:\n${trace}")
	endif()
endforeach()
