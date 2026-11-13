#pragma once

// Save states: the entry points that the resident part (resident/resident.c) calls, and what it provides to them.

#include <nds/ndstypes.h>

/// @brief Called on every vblank, after the combination of the menu was checked. Starts a save or load when its
///        combination is pressed, or when the menu asked for it. Returns true if a save or load is pending: the menu
///        does not open in that vblank.
bool saveStates_tick(u32 keys, u32 previousKeys) __attribute__((visibility("hidden")));

/// @brief Called when the menu opens, once the cheats are paused. Returns whether the arm7 side was paused, which
///        saveStates_afterMenu needs.
bool saveStates_beforeMenu(void) __attribute__((visibility("hidden")));

/// @brief Called when the menu has closed, before the card lock is released.
void saveStates_afterMenu(bool arm7Paused) __attribute__((visibility("hidden")));

// Provided by resident.c.
extern bool sDldiStarted __attribute__((visibility("hidden")));
bool tryLockCard(void) __attribute__((visibility("hidden")));
void unlockCard(void) __attribute__((visibility("hidden")));
