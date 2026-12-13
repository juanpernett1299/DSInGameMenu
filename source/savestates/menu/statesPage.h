#pragma once

// Save states of DSInGameMenu: the Save States page of the in-game menu. menu/cheatMenu.c includes this header after
// its state and calls these functions; it includes the implementation (statesPage.c) at its end, so that the page can
// use the drawing and navigation functions of the menu.

/// @brief VRAM of bank I that the menu saves while it is open and restores afterwards: its tiles and, at 0x1000, the
///        bitmap of the thumbnail.
#define STATES_PAGE_SAVED_VRAM_SIZE     0x3000

/// @brief The DISPCNT of the sub engine for the menu, from the one of the menu: with the bitmap sprite of the
///        thumbnail (1D bitmap sprite mapping, with a 128 byte boundary), or with the canvas (see canvas.c).
static u32 statesPage_getMenuDispcnt(u32 dispcnt);

/// @brief Called by drawFrame: draws the menu on the canvas, if there is one. Returns false without the canvas, when
///        the menu draws itself with its sprites.
static bool statesPage_drawFrame(void);

/// @brief Whether the Save States page is shown instead of the cheats.
static bool statesPage_isOpen(void);

/// @brief Called when the menu opens, after the menu set up its position in the cheats: reads the slots and shows the
///        page that was open last (the Save States page the first time).
static void statesPage_open(void);

/// @brief Called on every frame of the menu, before it is drawn: reads the thumbnail of the selected slot.
static void statesPage_update(void);

/// @brief Number of entries of the page: the slots.
static u32 statesPage_getEntryCount(void);

/// @brief Fills a row of the list with the slot \p entry.
static void statesPage_loadRow(row_t* row, u32 entry);

/// @brief The full name of the selected slot, which scrolls when it does not fit.
static void statesPage_getSelectedName(char* dst, u32 size);

/// @brief Composes the row of a slot after the cursor, with its name in the given length.
static void statesPage_composeRow(const row_t* row, const char* name, u32 nameLength, char* chars, u8* palettes);

/// @brief Composes the status row when there is no message: returns true if the status row is complete, false if the
///        menu adds its signature.
static bool statesPage_composeStatus(char* chars, u8* palettes);

/// @brief Draws the panel of the selected slot below the slots, with the sets of text sprites of drawFrame.
static void statesPage_drawPanel(bool* first, u32* set);

/// @brief Places the sprite of the thumbnail; called after the scrollbar was drawn, whose first sprite it uses.
static void statesPage_drawThumbnail(void);

/// @brief Handles the keys: L and R switch the page, and the keys of the Save States page. Returns true if it handled
///        them, with \p close set when the menu is to be closed.
static bool statesPage_handleKeys(u32 keys, u32 pressed, bool* close);

/// @brief Called when the menu closes: the position in the cheats if the Save States page is shown, and the slot and
///        page for the next time.
static void statesPage_finish(u32* rootCursor, u32* rootTop);

/// @brief Saves, sets up and restores what the page changes in the sub engine besides the menu: the rotation/scaling
///        parameters 0 (attribute 3 of the first four sprites) and the bitmap of the thumbnail.
static void statesPage_saveSubEngine(void);
static void statesPage_setupSubEngine(void);
static void statesPage_restoreSubEngine(void);
