// OpenRayman is free software under the GNU General Public License, version 3.
#pragma once

namespace openrayman::game
{
	// Ours: the gamepad's A turns dialogue pages as well as jumping. A press that a page took belongs
	// to it until the button is let go: the one that closes the last page must not also jump, which
	// in the Hall of Doors goes straight into the door (user, 2026-12-25).
	struct dialogue_button
	{
		bool turns = false; // A turns pages now
		bool spent = false; // the press held now went to a page

		struct result { bool page, jump; };

		// `scene`: a cutscene or a dialogue, where A may turn pages. `page_only`: a page shows and
		// Rayman can't move, so A is for the page alone.
		result update(bool scene, bool page_only, bool down)
		{
			if(!down) spent = false;
			// An A held when this begins counts only after it is let go, so the jump that started a
			// talk doesn't also turn its first page.
			if(!scene) turns = false;
			else if(!down) turns = true;
			if(page_only && turns && down) spent = true;
			return { turns && down, down && !spent };
		}
	};
}
