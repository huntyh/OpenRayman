# Jail_20's two fans (node 29 at the chute, node 30 in the cell) turn every tick with procedure 165.
# Their scale must stay what the level gives (0.38 and 0.30) within 0.1%: node 30 used to jump to 1
# when Rayman's arrival woke its region (the reset wrote the scale into the rotation copy), and
# node 29 used to compound a rounding error (card 88, card 160). Needs the game data.
cmake_minimum_required(VERSION 3.25)

set(game "$ENV{OPENRAYMAN_GAME_DIR}")
if(game STREQUAL "")
	message("SKIPPED: OPENRAYMAN_GAME_DIR not set")
	return()
endif()

# row_pattern matches one row length inside the 0.1% window.
function(check_fan node row_pattern placement)
	execute_process(COMMAND "${CMAKE_COMMAND}" -E env "ORTOOL_PLACE=${placement}" "ORTOOL_XFORM=${node}" "ORTOOL_XFORM_EVERY=900"
		"${ORTOOL}" run "${game}" Jail_20 7200
		OUTPUT_VARIABLE trace ERROR_VARIABLE errors RESULT_VARIABLE result)
	if(NOT result EQUAL 0)
		message(FATAL_ERROR "Jail_20 fan ${node}: ortool failed (${result}): ${errors}")
	endif()
	string(REGEX MATCHALL "xform tick +[0-9]+ node ${node}: [^\n]*" lines "${trace}")
	list(LENGTH lines count)
	if(count LESS 8)
		message(FATAL_ERROR "Jail_20 fan ${node}: only ${count} samples")
	endif()
	foreach(line IN LISTS lines)
		if(NOT line MATCHES "combined rows ${row_pattern} ${row_pattern} ${row_pattern}$")
			message(FATAL_ERROR "Jail_20 fan ${node}: scale left its window: ${line}")
		endif()
	endforeach()
endfunction()

# Rayman placed beside the cell fan wakes its region; the chute fan runs from the start.
check_fan(30 "0[.](299[7-9]|300[0-3])[0-9]*" "535,150,380,0@5")
check_fan(29 "0[.](379[6-9]|380[0-3])[0-9]*" "")
