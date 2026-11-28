#pragma once

#include <openrayman/game/interpreter.h>

#include <filesystem>

namespace openrayman::game
{
	// Gives the interpreter every condition, function, procedure and meta-action implemented so far.
	void register_handlers(interpreter& vm);
	// Function 283 (0x47B170 case 0x11B) reads a word of the exe's own read-only section `.extra`
	// (0x517000) for the scripts' anti-tamper checksums. This loads that section from the
	// installed Rayman2.exe in `game_folder` (read at run time, never stored) and answers from it;
	// without the file, or past its end, the answer stays 0.
	void install_exe_reads(interpreter& vm, const std::filesystem::path& game_folder);
	// Procedure 200's teleport (0x46BF20 -> 0x432DA0): the position into the actor's transform and
	// dynamics matrices, and its speed forgotten. Ours also uses it for the fly camera's B key.
	void teleport_actor(interpreter& vm, std::uint32_t super_object, vec3 where);
}
