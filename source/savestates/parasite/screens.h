#pragma once

#include <nds/ndstypes.h>
#include "../common/SaveStates.h"

/// @brief Makes sure that RTS_MENU_SCREENS_PATH holds the screens of a save or load with the given colors of the menu
///        (RTS_MENU_COLOR_*), drawing them again if needed. Needs the file system. Returns false if the file could not
///        be prepared.
bool screens_prepare(const u16* colors);
