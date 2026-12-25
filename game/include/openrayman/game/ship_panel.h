// OpenRayman is free software under the GNU General Public License, version 3.
#pragma once

#include <openrayman/geometry.h>

#include <string_view>

namespace openrayman::game
{
	// Ours, with Visual improvements: the pirates' ship is one object, and in Batam_10, Batam_20 and one
	// of Rhop_10's ships the panel with the big round eye (bat_amiral_cok03txy) has brighter material
	// colours than all the rest (ambient 0.1 and diffuse 0.7 against 0 and 0.5). Under coloured lights
	// it is paler, with a hard edge (user, 2026-12-25). Jail_10's has the right ones. It takes those of
	// the pipes beside it (bat_amiral_cok02). Returns the material to take the colours of, for any
	// element: its own unless it is that panel.
	inline const visual_material* evened_ship_material(const geometric_object& object, const triangle_element& element)
	{
		const auto shows = [](const triangle_element& e, std::string_view name) {
			return e.material && e.material->texture && std::string_view(e.material->texture->name).ends_with(name);
		};
		if(shows(element, "bat_amiral_cok03txy.tga"))
			for(const triangle_element& other : object.elements)
				if(shows(other, "bat_amiral_cok02.tga"))
					return &*other.material;
		return element.material ? &*element.material : nullptr;
	}
}
