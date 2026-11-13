#pragma once

// Save states of DSInGameMenu: the part of the installer (installer/installer.cpp).

#include "CheatMenuDefinitions.h"

/// @brief Makes the C2 code of the marker cheat call the arm7 part of the save states from now on. The arm7 cheat engine
///        may run that code at any time, so the address is in memory before the instruction that uses it.
/// @param resident The resident part, where the installer writes it.
/// @param list The cheat list, where the installer writes it.
/// @param residentGameAddress The address of the resident part as the game sees it.
/// @param flush Writes the data cache back to memory.
static inline void saveStates_install(cheat_menu_resident_t* resident, cheat_menu_list_header_t* list,
    u32 residentGameAddress, void (*flush)(void))
{
    const rts_resident_t* saveStates = &resident->saveStates;
    if (saveStates->arm7Offset == 0)
        return;
    rts_arm7_header_t* arm7 = (rts_arm7_header_t*)((u8*)resident + saveStates->arm7Offset);
    arm7->resident = (void*)residentGameAddress;
    list->marker[11] = residentGameAddress + saveStates->arm7Offset + arm7->entryOffset;
    flush();
    list->marker[10] = RTS_ARM_LDR_PC_NEXT_WORD;
}
