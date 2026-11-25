#pragma once

#include <openrayman/game/interpreter.h>

namespace openrayman::game
{
	// Gives the interpreter every condition, function, procedure and meta-action implemented so far.
	void register_handlers(interpreter& vm);
	// Procedure 200's teleport (0x46BF20 -> 0x432DA0): the position into the actor's transform and
	// dynamics matrices, and its speed forgotten. Ours also uses it for the fly camera's B key.
	void teleport_actor(interpreter& vm, std::uint32_t super_object, vec3 where);
}
