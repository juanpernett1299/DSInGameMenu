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

/// @brief Whether the game gets the save states. They only work in DS mode, and in DSi mode the cheat list with them
///        may not fit where Pico Loader places it: games that run in DSi mode get the resident part without them
///        (residentLite), the arm7 part is left out and no state file is created. The menu then shows that save
///        states are not available.
static inline bool saveStates_isSupported(const parasite_mailbox_t* box)
{
    return !(box->consoleDsiMode && (box->romUnitCode & NDS_HEADER_UNIT_CODE_SUPPORTS_DSI_MODE));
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

/// @brief Stores the sector runs of the first \p sectors sectors of the open file in the save state part of the
///        resident part, from the cluster map of the file. Returns false if the file is too fragmented or too short.
static inline bool saveStates_getFileRuns(FIL* file, u32 sectors, rts_resident_t* saveStates)
{
    DWORD clusterMap[1 + 2 * RTS_STATE_MAX_FILE_RUNS + 1];
    clusterMap[0] = sizeof(clusterMap) / sizeof(clusterMap[0]);
    file->cltbl = clusterMap;
    FRESULT result = f_lseek(file, CREATE_LINKMAP);
    file->cltbl = nullptr;
    if (result != FR_OK)
        return false;
    const FATFS* fs = file->obj.fs;
    u32 runCount = 0;
    for (const DWORD* fragment = &clusterMap[1]; fragment[0] != 0 && sectors != 0; fragment += 2)
    {
        u32 count = fragment[0] * fs->csize;
        if (count > sectors)
            count = sectors;
        rts_sector_run_t& run = saveStates->stateRuns[runCount++];
        run.sector = fs->database + (fragment[1] - 2) * fs->csize;
        run.count = count;
        sectors -= count;
    }
    if (sectors != 0)
        return false;
    saveStates->stateRunCount = runCount;
    return true;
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
    FIL file;
    if (f_open(&file, path, FA_OPEN_ALWAYS | FA_READ | FA_WRITE) != FR_OK)
        return;
    u32 sectors = RTS_STATE_SLOTS * RTS_STATE_SECTORS;
    u32 fileSize = sectors * RTS_SECTOR_SIZE;
    bool ok = (f_size(&file) >= fileSize || (f_lseek(&file, fileSize) == FR_OK && f_tell(&file) == fileSize)) &&
        f_sync(&file) == FR_OK && saveStates_getFileRuns(&file, sectors, &resident->saveStates);
    f_close(&file);
    if (!ok)
        resident->saveStates.stateRunCount = 0;
}
