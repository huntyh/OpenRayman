# OpenRayman is free software: GPL version 3. See LICENSE_openrayman.
cmake_minimum_required(VERSION 3.25)

set(game "$ENV{OPENRAYMAN_GAME_DIR}")
if(game STREQUAL "")
	message("SKIPPED: OPENRAYMAN_GAME_DIR not set")
	return()
endif()

# The fall script removes each hazard when condition 75 sees custom bit 12.
foreach(node 89 91 92)
	foreach(removed true false)
		set(visibility --unset=ORTOOL_VISIBILITY)
		if(removed)
			set(visibility ORTOOL_VISIBILITY=1)
		endif()
		execute_process(COMMAND "${CMAKE_COMMAND}" -E env "${visibility}" "ORTOOL_WAKE=1"
			"${ORTOOL}" run "${game}" Chase_10 300 "${node}"
			OUTPUT_VARIABLE trace ERROR_VARIABLE errors RESULT_VARIABLE result)
		if(NOT result EQUAL 0)
			message(FATAL_ERROR "Chase_10 node ${node}: ortool failed (${result}): ${errors}")
		endif()
		if(NOT trace MATCHES "wake tick 299: node ${node} flags 0x[0-9A-F]+, updated ticks [0-9]+, removed ${removed}")
			message(FATAL_ERROR "Chase_10 node ${node} with ${visibility}: expected removed=${removed}")
		endif()
	endforeach()
endforeach()
