// OpenRayman is free software under the GNU General Public License, version 3.
#pragma once
#include "model.h"
namespace launcher
{
	std::optional<release> check_update();
	fs::path gog_folder();
}
