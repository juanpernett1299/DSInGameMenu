#pragma once

#include <nds/ndstypes.h>
#include "../common/SaveStates.h"

/// @brief Computes the colors of the menu (RTS_MENU_COLOR_*, 15-bit with bit 15 set) from the active theme of Pico
///        Launcher, or from its default theme. Needs the file system.
void theme_getMenuColors(u16* colors);

/// @brief The colors for errors (container and its text) of the theme of the last theme_getMenuColors.
void theme_getErrorColors(u16* error, u16* onError);
