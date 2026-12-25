// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#include "../src/idle_cursor.h"
#include <doctest/doctest.h>

TEST_CASE("the mouse pointer hides when the mouse rests and comes back with it")
{
	idle_cursor cursor;
	cursor.used(1000);
	CHECK(cursor.visible(1000, true, false));
	CHECK(cursor.visible(3499, true, false));
	CHECK_FALSE(cursor.visible(3500, true, false));
	CHECK(cursor.visible(3500, false, false)); // another window has the focus
	CHECK(cursor.visible(3500, true, true)); // menus take the mouse

	cursor.moved(4000, 0, 0); // an event without movement
	CHECK_FALSE(cursor.visible(4000, true, false));
	cursor.moved(4100, 1, 0);
	CHECK(cursor.visible(4100, true, false));

	// Not over a loading screen, whether the mouse just moved or a menu started it.
	CHECK_FALSE(cursor.visible(4100, true, false, true));
	CHECK_FALSE(cursor.visible(4100, true, true, true));
	CHECK(cursor.visible(4100, false, true, true)); // another window has the focus

	// Hidden, it is asked for again once a second, not every frame.
	CHECK(cursor.hide_again(7000));
	CHECK_FALSE(cursor.hide_again(7016));
	CHECK(cursor.hide_again(8000));
}
