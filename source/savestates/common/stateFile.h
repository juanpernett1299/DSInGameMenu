#pragma once

// Sector access to the files of the save states and of the menu while the game runs: there is no file system then, so
// the files are accessed through the sector runs that the parasite determined, with the DLDI driver of the resident
// part.

#include "SaveStates.h"
#include "dldiHeader.h"

/// @brief Reads or writes sectors of a file described by sector runs. Each run is transferred with a single driver
///        call, which the DSpico driver performs as one sequential transfer: much faster than sector by sector.
/// @return True on success, false if the driver failed or the sectors are not all inside the file.
static inline bool rts_transferRuns(const void* dldiDriver, const rts_sector_run_t* runs, u32 runCount, u32 sector,
    u32 count, void* buffer, bool write)
{
    const dldi_header_t* driver = (const dldi_header_t*)dldiDriver;
    u8* data = (u8*)buffer;
    for (u32 i = 0; i < runCount && count != 0; i++)
    {
        const rts_sector_run_t* run = &runs[i];
        if (sector >= run->count)
        {
            sector -= run->count;
            continue;
        }
        u32 runCount = run->count - sector < count ? run->count - sector : count;
        bool ok = write ?
            ((dldi_write_func_t)driver->writeSectorsFuncAddress)(run->sector + sector, runCount, data) :
            ((dldi_read_func_t)driver->readSectorsFuncAddress)(run->sector + sector, runCount, data);
        if (!ok)
            return false;
        data += runCount * RTS_SECTOR_SIZE;
        count -= runCount;
        sector = 0;
    }
    return count == 0;
}

/// @brief Reads or writes sectors of the state file. Each run is transferred with a single driver call, which the
///        DSpico driver performs as one sequential transfer: much faster than sector by sector.
/// @param dldiDriver The DLDI driver of the resident part (dldi_header_t).
/// @param saveStates The save state part of the header of the resident part, with the sector runs of the file.
/// @param sector The first sector to transfer, relative to the start of the file.
/// @param count The number of sectors to transfer.
/// @param buffer The data to write, or the destination of the data that is read.
/// @param write True to write the sectors, false to read them.
/// @return True on success, false if the driver failed or the sectors are not all inside the file.
static inline bool rts_transferSectors(const void* dldiDriver, const rts_resident_t* saveStates, u32 sector, u32 count,
    void* buffer, bool write)
{
    return rts_transferRuns(dldiDriver, saveStates->stateRuns, saveStates->stateRunCount, sector, count, buffer, write);
}
