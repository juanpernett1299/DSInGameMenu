#pragma once

// Save states of DSInGameMenu: the part of the parasite (arm7/source/main.cpp), which runs before the game with the
// file system available. It adds the arm7 part of the save states to the resident part and prepares the state file of
// the game.

#include <string.h>
#include "fat/ff.h"
#include "CheatMenuDefinitions.h"
#include "ParasiteDefinitions.h"
#include "ndsHeader.h"
#include "resident7_bin.h"
#include "residentLite_bin.h"
#include "theme.h"
#include "screens.h"

#define NDS_HEADER_TWL_ARM7I_ROM_OFFSET     0x1D0 // nds_header_twl_t::arm7iRomOffset
#define NDS_HEADER_TWL_TITLE_ID_OFFSET      0x230 // nds_header_twl_t::titleId

/// @brief Whether the real Pico Loader will run the game in DSi mode, decided like it does (NdsLoader in Pico
///        Loader): the console runs in DSi mode and the game supports it. An SDK game whose DSi parts are missing (a
///        trimmed ROM: no title id, or its arm7i area only repeats the sector at 0x8000) runs in DS mode instead, as
///        does a game whose DSi parts cannot be read.
static inline bool saveStates_runsInDsiMode(const parasite_mailbox_t* box, const char* romPath, const u8* romHeader)
{
    auto header = (const nds_header_ntr_t*)romHeader;
    if (!box->consoleDsiMode || !header->SupportsDsiMode())
        return false;
    bool homebrew = (header->makerCode[0] == 0 && header->makerCode[1] == 0) ||
        (header->arm9AutoLoadDoneHookAddress == 0 && header->arm7AutoLoadDoneHookAddress == 0) ||
        header->arm7LoadAddress >= 0x03000000;
    if (homebrew)
        return true;
    FIL file;
    if (f_open(&file, romPath, FA_READ) != FR_OK)
        return false;
    // The fields of the DSi part of the header are beyond the 512 bytes that the parasite reads.
    alignas(4) static u8 sectors[2][512];
    u64 titleId = 0;
    u32 arm7iRomOffset = 0;
    UINT read = 0;
    bool valid =
        f_lseek(&file, NDS_HEADER_TWL_TITLE_ID_OFFSET) == FR_OK && f_read(&file, &titleId, 8, &read) == FR_OK &&
        read == 8 && titleId != 0 &&
        f_lseek(&file, NDS_HEADER_TWL_ARM7I_ROM_OFFSET) == FR_OK &&
        f_read(&file, &arm7iRomOffset, 4, &read) == FR_OK && read == 4 &&
        f_lseek(&file, 0x8000) == FR_OK && f_read(&file, sectors[0], 512, &read) == FR_OK && read == 512 &&
        f_lseek(&file, arm7iRomOffset) == FR_OK && f_read(&file, sectors[1], 512, &read) == FR_OK && read == 512 &&
        memcmp(sectors[0], sectors[1], 512) != 0;
    f_close(&file);
    return valid;
}

/// @brief Whether the game gets the save states. They only work in DS mode, and in DSi mode the cheat list with them
///        may not fit where Pico Loader places it: games that run in DSi mode (gameDsiMode) get the resident part
///        without them (residentLite), the arm7 part is left out and no state file is created. The menu then shows
///        that save states are not available.
static inline bool saveStates_isSupported(const parasite_mailbox_t* box)
{
    return !box->gameDsiMode;
}

/// @brief Puts the colors of the theme of Pico Launcher in the mailbox, for the status screen. Needs the file system.
static inline void saveStates_prepareTheme(parasite_mailbox_t* box)
{
    static_assert(sizeof(box->themeColors) == (RTS_MENU_COLOR_COUNT + 2) * sizeof(u16));
    theme_getMenuColors(box->themeColors);
    theme_getErrorColors(&box->themeColors[RTS_MENU_COLOR_COUNT], &box->themeColors[RTS_MENU_COLOR_COUNT + 1]);
    box->themeReady = true;
}

static inline u32 saveStates_align32(u32 value)
{
    return (value + 31) & ~31u;
}

/// @brief The room for the arm7 part of the save states in the cheat list, after the DLDI driver.
static inline u32 saveStates_getArm7PartSize()
{
    return saveStates_align32(((const rts_arm7_header_t*)resident7_bin)->totalSize);
}

/// @brief Copies the arm7 part of the save states to \p arm7Offset from the start of the resident part.
static inline void saveStates_addArm7Part(u8* resident, u32 arm7Offset)
{
    memcpy(resident + arm7Offset, resident7_bin, resident7_bin_size);
    ((cheat_menu_resident_t*)resident)->saveStates.arm7Offset = arm7Offset;
}

/// @brief Stores the sector runs of the first \p sectors sectors of the open file in \p runs (room for \p maxRuns
///        runs, at most RTS_STATE_MAX_FILE_RUNS), from the cluster map of the file, and their number in \p runCount.
///        Returns false, with no runs, if the file is too fragmented or too short.
static inline bool saveStates_getFileRuns(FIL* file, u32 sectors, rts_sector_run_t* runs, u32 maxRuns, u32* runCount)
{
    *runCount = 0;
    DWORD clusterMap[1 + 2 * RTS_STATE_MAX_FILE_RUNS + 1];
    clusterMap[0] = 1 + 2 * maxRuns + 1;
    file->cltbl = clusterMap;
    FRESULT result = f_lseek(file, CREATE_LINKMAP);
    file->cltbl = nullptr;
    if (result != FR_OK)
        return false;
    const FATFS* fs = file->obj.fs;
    u32 count = 0;
    for (const DWORD* fragment = &clusterMap[1]; fragment[0] != 0 && sectors != 0; fragment += 2)
    {
        u32 runSectors = fragment[0] * fs->csize;
        if (runSectors > sectors)
            runSectors = sectors;
        runs[count].sector = fs->database + (fragment[1] - 2) * fs->csize;
        runs[count].count = runSectors;
        count++;
        sectors -= runSectors;
    }
    if (sectors != 0)
        return false;
    *runCount = count;
    return true;
}

/// @brief Opens a file and stores the sector runs of its first \p size bytes. With \p create, the file is created or
///        extended to that size; otherwise it must exist and be large enough. Returns false, with no runs, if not.
static inline bool saveStates_prepareRuns(const char* path, u32 size, bool create, rts_sector_run_t* runs, u32 maxRuns,
    u32* runCount)
{
    *runCount = 0;
    FIL file;
    if (f_open(&file, path, create ? FA_OPEN_ALWAYS | FA_READ | FA_WRITE : FA_READ) != FR_OK)
        return false;
    bool ok = f_size(&file) >= size ||
        (create && f_lseek(&file, size) == FR_OK && f_tell(&file) == size && f_sync(&file) == FR_OK);
    ok = ok && saveStates_getFileRuns(&file, size / RTS_SECTOR_SIZE, runs, maxRuns, runCount);
    f_close(&file);
    return ok;
}

/// @brief Prepares what the menu needs to draw its own interface (see savestates/menu/canvas.c): the colors of the
///        theme of Pico Launcher and the file where the menu keeps the VRAM bank it borrows (without it the menu has
///        the look of Pico Cheat Menu), and the screens of a save or load (without them, a save or load shows colors).
static inline void saveStates_prepareMenuFiles(cheat_menu_resident_t* resident)
{
    rts_resident_t* saveStates = &resident->saveStates;
    theme_getMenuColors(saveStates->menuColors);
    saveStates->swapRunCount = 0;
    saveStates->screensRunCount = 0;
    FRESULT made = f_mkdir(RTS_MENU_DIRECTORY);
    if (made == FR_OK || made == FR_EXIST)
    {
        saveStates_prepareRuns(RTS_MENU_SWAP_PATH, RTS_MENU_SWAP_SIZE, true, saveStates->swapRuns,
            RTS_MENU_MAX_FILE_RUNS, &saveStates->swapRunCount);
        // The screens of a save or load, with the colors of the theme.
        if (screens_prepare(saveStates->menuColors))
        {
            saveStates_prepareRuns(RTS_MENU_SCREENS_PATH, RTS_SCREENS_SECTORS * RTS_SECTOR_SIZE, false,
                saveStates->screensRuns, RTS_MENU_MAX_FILE_RUNS, &saveStates->screensRunCount);
        }
    }
}

/// @brief The path of the state file of the game, RTS_STATE_DIRECTORY "/<rom file name without extension>"
///        RTS_STATE_EXTENSION, from the path of the rom. Returns false if it does not fit.
static inline bool saveStates_getFilePath(const char* romPath, u32 romPathSize, char* path, u32 size)
{
    u32 length = strnlen(romPath, romPathSize);
    u32 nameStart = length;
    while (nameStart != 0 && romPath[nameStart - 1] != '/' && romPath[nameStart - 1] != ':')
        nameStart--;
    u32 nameEnd = length;
    while (nameEnd > nameStart && romPath[nameEnd - 1] != '.')
        nameEnd--;
    nameEnd = nameEnd > nameStart ? nameEnd - 1 : length; // without the extension, if there is one
    static const char directory[] = RTS_STATE_DIRECTORY "/";
    static const char extension[] = RTS_STATE_EXTENSION;
    u32 nameLength = nameEnd - nameStart;
    if (nameLength == 0 || sizeof(directory) - 1 + nameLength + sizeof(extension) > size)
        return false;
    memcpy(path, directory, sizeof(directory) - 1);
    memcpy(path + sizeof(directory) - 1, romPath + nameStart, nameLength);
    memcpy(path + sizeof(directory) - 1 + nameLength, extension, sizeof(extension));
    return true;
}

/// @brief Creates the state file of the game, or extends it to its size, and stores its sector runs in the resident
///        part, which saves and loads the states while the game runs. If the file cannot be prepared, the save states
///        are off (no runs) and the cheat menu works as usual.
static inline void saveStates_prepareFile(cheat_menu_resident_t* resident, const char* romPath, u32 romPathSize)
{
    resident->saveStates.stateRunCount = 0;
    char path[256 + 32];
    if (!saveStates_getFilePath(romPath, romPathSize, path, sizeof(path)))
        return;
    FRESULT made = f_mkdir(RTS_STATE_DIRECTORY);
    if (made != FR_OK && made != FR_EXIST)
        return;
    saveStates_prepareRuns(path, RTS_STATE_SLOTS * RTS_STATE_SECTORS * RTS_SECTOR_SIZE, true,
        resident->saveStates.stateRuns, RTS_STATE_MAX_FILE_RUNS, &resident->saveStates.stateRunCount);
}
