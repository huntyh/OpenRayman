// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#pragma once

#include <openrayman/game/interpreter.h>
#include <openrayman/scene.h>

#include <string_view>

namespace openrayman::game
{
	// Installs always-on per-level gameplay bug fixes for original script defects
	// (docs/IMPROVEMENTS.md). Safe to call for every level; attaches hooks to `vm` only when the
	// level and target actors match by node, start position and AI model structure.
	void install_gameplay_fixes(interpreter& vm, const scene& tree, std::string_view level);
}
