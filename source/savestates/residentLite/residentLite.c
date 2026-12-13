// Resident part without the save states, for games that run in DSi mode, where the save states do not work.
//
// Pico Loader places the cheat list with the resident part in the arm7 memory of the game without checking whether it
// fits. In DSi mode the room there can be small: with the save states the list is about 10 KB larger and may overwrite
// the memory after it, and the game does not start. This blob is the resident part of the menu with the same header,
// but with save states that never start, so it is about as small as the one of Pico Cheat Menu.

#include "../../resident/resident.c"

bool saveStates_tick(u32 keys, u32 previousKeys)
{
    (void)keys;
    (void)previousKeys;
    return false;
}

bool saveStates_beforeMenu(void)
{
    return false;
}

void saveStates_afterMenu(bool arm7Paused)
{
    (void)arm7Paused;
}
