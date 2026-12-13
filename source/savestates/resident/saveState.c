// Save states of DSInGameMenu: the arm9 side, part of the resident part (see resident/resident.c).
//
// Two button combinations, or the Save States page of the menu, save the state of the game to a slot of its state
// file (see SaveStates.h) and load it back. Everything runs in the vblank interrupt of the game, from the hook of the
// resident part, with the SDK card lock taken and the cheats paused, so the game is paused meanwhile:
//   - save: once the 3D hardware is idle (isSafeToSave), the registers and banked cpu registers are read first, then
//     palettes and OAM, before the screens change; then the TCMs, VRAM (mapped to LCDC for the copy) and main memory
//     are written, then a thumbnail of the main screen, and the header last;
//   - load: after checking the header, everything is read back, except the cheat list with the resident part. The
//     banked registers are restored and rts_resume continues the interrupt in which the state was saved: the game goes
//     on from that moment, and the interrupt of the load is dropped.
// The arm7 side is paused as well, through the arm7 part (savestates/resident7), which writes and reads its own memory;
// the messages in the FIFOs between the processors are part of the state. If the arm7 part does not answer, only the
// arm9 side is saved or loaded. The lower screen shows what happens (RTS_SCREEN_*: "Saving...", then the result until
// the buttons are released), with the images that the parasite prepares in the style of the menu. If they cannot be
// shown (no screens file, or the DS card slot is busy), both screens show a color instead: blue while the state is
// written or read, then green on success, yellow if the arm7 side was not included, or red on failure.

#include <stddef.h>
#include <nds/ndstypes.h>
#include "cheatMenuHotkey.h"
#include "CheatMenuDefinitions.h"
#include "../common/stateFile.h"
#include "saveState.h"

#define REG_DISPCNT             (*(vu32*)0x04000000)
#define REG_DISPCNT_SUB         (*(vu32*)0x04001000)
#define REG_MASTER_BRIGHT       (*(vu16*)0x0400006C)
#define REG_MASTER_BRIGHT_SUB   (*(vu16*)0x0400106C)
#define PALETTE_BACKDROP        (*(vu16*)0x05000000)
#define PALETTE_BACKDROP_SUB    (*(vu16*)0x05000400)
#define DISPCNT_BACKDROP_ONLY   (1 << 16) // normal display mode without layers
#define REG_VCOUNT              (*(vu16*)0x04000006)
#define REG_DMA_CNT(n)          (*(vu32*)(0x040000B8 + (n) * 12))
#define REG_KEYINPUT            (*(vu16*)0x04000130)
#define REG_ROMCTRL             (*(vu32*)0x040001A4)
#define REG_EXMEMCNT            (*(vu16*)0x04000204)
#define REG_IE                  (*(vu32*)0x04000210)
#define REG_IF                  (*(vu32*)0x04000214)
#define REG_WRAMCNT             (*(vu8*)0x04000247)
#define REG_SCFG_ROM            (*(vu16*)0x04004000)
#define REG_POWCNT1             (*(vu16*)0x04000304)
#define REG_GXSTAT              (*(vu32*)0x04000600)
#define REG_DISPCAPCNT          (*(vu32*)0x04000064)

#define POWCNT1_LCD             (1 << 0)
#define POWCNT1_2D_MAIN         (1 << 1)
#define POWCNT1_MAIN_ON_TOP     (1 << 15)
#define DISPCNT_VRAM_DISPLAY    (2 << 16) // the main engine shows a VRAM bank mapped to LCDC, bank in bits 18-19
#define DISPCNT_VRAM_BANK(b)    ((b) << 18)

#define DISPCAPCNT_ENABLE       (1u << 31)
#define DISPCAPCNT_SIZE_256X192 (3 << 20)
#define DISPCAPCNT_BANK(b)      ((b) << 16)
#define VRAM_BANK_SIZE          0x20000 // banks A-D, the only ones a capture can write to
#define CAPTURE_FRAMES          4
// Where the thumbnail is made, in the borrowed bank after the captured screen (256x192 pixels).
#define THUMBNAIL_WORK_OFFSET   (256 * 192 * 2)

#define POWCNT1_GEOMETRY        (1 << 3)
#define GXSTAT_MATRIX_BUSY      (1 << 14)
#define GXSTAT_MATRIX_ERROR     (1 << 15) // write 1: acknowledge, so that the matrix stack is no longer busy
#define GXSTAT_FIFO_EMPTY       (1 << 26)
#define GXSTAT_GEOMETRY_BUSY    (1 << 27)
#define GXSTAT_FIFO_CLEAR       (1 << 29) // not in GBATEK; libnds (glInit) writes it to clear the command FIFO
#define GXSTAT_FIFO_IRQ_MASK    (3u << 30)
#define DMA_ENABLE              (1u << 31)
#define DMA_TIMING(cnt)         (((cnt) >> 27) & 7)
#define DMA_TIMING_GXFIFO       7

#define EXMEMCNT_CARD_ARM7      (1 << 11)
#define EXMEMCNT_ARM7_PRIORITY  (1 << 15) // main memory priority: 1 = arm7, as the SDK sets it
#define ROMCTRL_BUSY            (1u << 31)
#define IRQ_VBLANK              (1 << 0)
#define IRQ_TIMERS              (0xF << 3)
#define VRAMCNT_LCDC            0x80


/// @brief A save or load waits this many vblanks at most for the DS card slot and, for a save, for a safe moment of the
///        3D hardware (see isSafeToSave).
#define RTS_RETRY_FRAMES        60

/// @brief Combinations of the save states: the menu combination with Up (save) or Right (load) instead of Down, so that
///        the default combinations do not overlap.
#define RTS_SAVE_HOTKEY         (CHEAT_MENU_KEY_L | CHEAT_MENU_KEY_R | CHEAT_MENU_KEY_UP | CHEAT_MENU_KEY_SELECT)
#define RTS_LOAD_HOTKEY         (CHEAT_MENU_KEY_L | CHEAT_MENU_KEY_R | CHEAT_MENU_KEY_RIGHT | CHEAT_MENU_KEY_SELECT)

/// @brief Colors of the screens during a save or load when the screens of the parasite cannot be shown, and how long
///        the result stays at least, in frames.
#define RTS_COLOR_BUSY          0x7C00 // blue
#define RTS_COLOR_OK            0x03E0 // green
#define RTS_COLOR_ARM9_ONLY     0x03FF // yellow: without the arm7 side
#define RTS_COLOR_FAIL          0x001F // red
#define RTS_RESULT_FRAMES       30

/// @brief How long the arm9 waits for the arm7 part, in frames. The arm7 part pauses on its next vblank; it can only
///        take longer while the arm7 handles no vblank (interrupts disabled for a while). ARM7_PAUSE_FRAMES is
///        therefore only a safety limit, used in games where the arm7 part has run before (see pauseArm7).
///        ARM7_RESUME_FRAMES: to continue, which it does at once since it is waiting. ARM7_TRANSFER_FRAMES: to write
///        or read its 96 KB.
#define ARM7_PAUSE_FRAMES       60
#define ARM7_RESUME_FRAMES      8
#define ARM7_TRANSFER_FRAMES    120

#define REG_IPCFIFOCNT          (*(vu16*)0x04000184)
#define REG_IPCFIFOSEND         (*(vu32*)0x04000188)
#define REG_IPCFIFORECV         (*(vu32*)0x04100000)
#define IPCFIFOCNT_SEND_FULL    (1 << 1)
#define IPCFIFOCNT_SEND_CLEAR   (1 << 3)
#define IPCFIFOCNT_RECV_EMPTY   (1 << 8)

/// @brief Results of a save.
enum
{
    RTS_RESULT_FAIL,
    RTS_RESULT_OK,
    RTS_RESULT_ARM9_ONLY
};

/// @brief The copy of the cartridge header that the SDK keeps at 0x027FFE00 in DS mode, inside the 4 MB of main memory.
#define ROM_HEADER_GAME_CODE    (*(vu32*)0x023FFE0C)


/// @brief Display registers that a save or load changes to show its colors.
typedef struct
{
    u32 dispcnt;
    u32 dispcntSub;
    u16 bright;
    u16 brightSub;
    u16 backdrop;
    u16 backdropSub;
} saved_display_t;

/// @brief How a hardware register of the state is restored.
enum
{
    IO_RESTORE,     // written back as it was saved
    IO_TIMER,       // timers: counter, then control; restarted last by restoreTimers (the reload value cannot be read)
    IO_DMA_CNT,     // written back with the enable bit cleared: the game starts its DMA again
    IO_IPCSYNC,     // only the output and the interrupt enable bits
    IO_IPCFIFOCNT,  // only the enable bits; the contents of the FIFOs are not part of the state
    IO_CAPCNT,      // without the enable bit, so that the load does not start a capture
    IO_DISPLAY      // written back last, when the screens show the game again
};

typedef struct
{
    u16 offset; // from 0x04000000
    u8 size;
    u8 mode;
} io_reg_t;

/// @brief The readable hardware registers of the state, in the order they are restored (except IO_DISPLAY, which
///        are restored last).
static const io_reg_t kIoRegs[] =
{
    // main engine
    { 0x0000, 4, IO_DISPLAY }, { 0x0004, 2, IO_RESTORE }, { 0x0008, 2, IO_RESTORE }, { 0x000A, 2, IO_RESTORE },
    { 0x000C, 2, IO_RESTORE }, { 0x000E, 2, IO_RESTORE }, { 0x0048, 2, IO_RESTORE }, { 0x004A, 2, IO_RESTORE },
    { 0x0050, 2, IO_RESTORE }, { 0x0060, 2, IO_RESTORE }, { 0x0064, 4, IO_CAPCNT }, { 0x006C, 2, IO_DISPLAY },
    // DMA 0-3 (source, destination, control) and the DMA fill values
    { 0x00B0, 4, IO_RESTORE }, { 0x00B4, 4, IO_RESTORE }, { 0x00B8, 4, IO_DMA_CNT },
    { 0x00BC, 4, IO_RESTORE }, { 0x00C0, 4, IO_RESTORE }, { 0x00C4, 4, IO_DMA_CNT },
    { 0x00C8, 4, IO_RESTORE }, { 0x00CC, 4, IO_RESTORE }, { 0x00D0, 4, IO_DMA_CNT },
    { 0x00D4, 4, IO_RESTORE }, { 0x00D8, 4, IO_RESTORE }, { 0x00DC, 4, IO_DMA_CNT },
    { 0x00E0, 4, IO_RESTORE }, { 0x00E4, 4, IO_RESTORE }, { 0x00E8, 4, IO_RESTORE }, { 0x00EC, 4, IO_RESTORE },
    // timers 0-3 (counter, control)
    { 0x0100, 2, IO_TIMER }, { 0x0102, 2, IO_TIMER }, { 0x0104, 2, IO_TIMER }, { 0x0106, 2, IO_TIMER },
    { 0x0108, 2, IO_TIMER }, { 0x010A, 2, IO_TIMER }, { 0x010C, 2, IO_TIMER }, { 0x010E, 2, IO_TIMER },
    // KEYCNT, IPCSYNC, IPCFIFOCNT, IME, IE
    { 0x0132, 2, IO_RESTORE }, { 0x0180, 2, IO_IPCSYNC }, { 0x0184, 2, IO_IPCFIFOCNT },
    { 0x0208, 4, IO_RESTORE }, { 0x0210, 4, IO_RESTORE },
    // divider and square root: writing the parameters makes the hardware compute the results again
    { 0x0280, 2, IO_RESTORE }, { 0x0290, 4, IO_RESTORE }, { 0x0294, 4, IO_RESTORE }, { 0x0298, 4, IO_RESTORE },
    { 0x029C, 4, IO_RESTORE }, { 0x02B0, 2, IO_RESTORE }, { 0x02B8, 4, IO_RESTORE }, { 0x02BC, 4, IO_RESTORE },
    // POWCNT1
    { 0x0304, 2, IO_RESTORE },
    // sub engine
    { 0x1000, 4, IO_DISPLAY }, { 0x1008, 2, IO_RESTORE }, { 0x100A, 2, IO_RESTORE }, { 0x100C, 2, IO_RESTORE },
    { 0x100E, 2, IO_RESTORE }, { 0x1048, 2, IO_RESTORE }, { 0x104A, 2, IO_RESTORE }, { 0x1050, 2, IO_RESTORE },
    { 0x106C, 2, IO_DISPLAY },
};

_Static_assert(sizeof(kIoRegs) / sizeof(kIoRegs[0]) == RTS_IO_REG_COUNT, "RTS_IO_REG_COUNT must match kIoRegs");

_Static_assert(offsetof(cheat_menu_resident_t, saveStates) == 128 && sizeof(cheat_menu_resident_t) == 608,
    "resident/entry.s must match cheat_menu_resident_t");
_Static_assert(sizeof(rts_resident_t) == 480, "resident/entry.s must match rts_resident_t");
// The parts that the arm9 and the arm7 write are in cache lines of their own.
_Static_assert(offsetof(rts_resident_t, arm7FifoCount) % 32 == 0 && offsetof(rts_resident_t, arm9FifoCount) % 32 == 0 &&
    offsetof(rts_resident_t, slotSector) % 32 == 0, "The blocks of rts_resident_t must be aligned to cache lines");
_Static_assert(sizeof(rts_state_header_t) <= RTS_SECTOR_SIZE, "The state header must fit in a sector");
_Static_assert(sizeof(rts_state_regs_t) <= RTS_SECTOR_SIZE, "The state registers must fit in a sector");
_Static_assert(sizeof(rts_cpu_t) == 21 * 4, "saveStateAsm.s must match rts_cpu_t");

// Defined in resident/entry.s and saveStateAsm.s. Hidden visibility makes the compiler use pc-relative instead of
// GOT-based access.
extern cheat_menu_resident_t resident_header __attribute__((visibility("hidden")));
extern u32 resident_hookIrqSp __attribute__((visibility("hidden")));
u32 rts_getDtcmRegion(void) __attribute__((visibility("hidden")));
u32 rts_getItcmRegion(void) __attribute__((visibility("hidden")));
void rts_saveBankedRegisters(rts_cpu_t* cpu) __attribute__((visibility("hidden")));
void rts_resume(const rts_cpu_t* cpu, u32 irqSp) __attribute__((visibility("hidden"), noreturn));
void rts_flushAllCaches(void) __attribute__((visibility("hidden")));
void rts_flushData(const void* start, u32 size) __attribute__((visibility("hidden")));

static u32 sSaveFrames;
static u32 sLoadFrames;
/// @brief EXMEMCNT as the game had it, before the card lock was taken.
static u16 sGameExmemcnt;
/// @brief First sector of the slot of the current save or load.
static u32 sSlotSector;

/// @brief One sector, for the header and for the partial sectors around the cheat list when main memory is loaded.
static union
{
    rts_state_header_t header;
    u32 words[RTS_SECTOR_SIZE / 4];
} sSector;

/// @brief The registers section of the state.
static union
{
    rts_state_regs_t regs;
    u32 words[RTS_SECTOR_SIZE / 4];
} sRegs;

static void waitVBlank(void)
{
    while (REG_VCOUNT == 192);
    while (REG_VCOUNT != 192);
}

// ---------------------------------------------------------------------------------------------------------------------
// Screens

static void saveDisplay(saved_display_t* display)
{
    display->dispcnt = REG_DISPCNT;
    display->dispcntSub = REG_DISPCNT_SUB;
    display->bright = REG_MASTER_BRIGHT;
    display->brightSub = REG_MASTER_BRIGHT_SUB;
    display->backdrop = PALETTE_BACKDROP;
    display->backdropSub = PALETTE_BACKDROP_SUB;
}

/// @brief Shows only the given color on both screens.
static void showColor(u16 color)
{
    REG_MASTER_BRIGHT = 0;
    REG_MASTER_BRIGHT_SUB = 0;
    PALETTE_BACKDROP = color;
    PALETTE_BACKDROP_SUB = color;
    REG_DISPCNT = DISPCNT_BACKDROP_ONLY;
    REG_DISPCNT_SUB = DISPCNT_BACKDROP_ONLY;
}

/// @brief Restores the display registers of the game. Call it during vblank.
static void restoreDisplay(const saved_display_t* display)
{
    PALETTE_BACKDROP = display->backdrop;
    PALETTE_BACKDROP_SUB = display->backdropSub;
    REG_MASTER_BRIGHT = display->bright;
    REG_MASTER_BRIGHT_SUB = display->brightSub;
    REG_DISPCNT = display->dispcnt;
    REG_DISPCNT_SUB = display->dispcntSub;
}

// The screens of a save or load (RTS_SCREEN_*), prepared by the parasite with the colors of the theme. A screen is read
// into a VRAM bank (A-D) borrowed from the game and mapped to LCDC, which the main engine shows in VRAM display mode on
// the lower screen; the upper screen shows the background color of the theme. The contents of the bank go to the swap
// file of the menu meanwhile, unless they are not needed (during a load). Without the screens, the screens show the
// colors given for each step instead.

static vu8* vramCntRegister(u32 bank);
static bool isArm7Bank(u32 bank, u8 vramCnt);
static bool startDldi(void);

static u32 sScreenBank = 4; // the borrowed bank, or 4
static u8 sScreenBankCnt;
static u16 sScreenPowcnt;
static bool sScreenSwapped;

static bool hasScreens(void)
{
    return resident_header.saveStates.screensRunCount != 0;
}

/// @brief Shows the background color of the theme on both screens, or \p color without the screens.
static void showBlank(u16 color)
{
    showColor(hasScreens() ? resident_header.saveStates.menuColors[RTS_MENU_COLOR_BACKGROUND] : color);
}

static void* bankAddress(u32 bank)
{
    return (void*)(RTS_VRAM_ADDRESS + bank * VRAM_BANK_SIZE);
}

static bool swapTransfer(u32 bank, bool write)
{
    const rts_resident_t* saveStates = &resident_header.saveStates;
    return rts_transferRuns(resident_header.dldiDriver, saveStates->swapRuns, saveStates->swapRunCount, 0,
        VRAM_BANK_SIZE / RTS_SECTOR_SIZE, bankAddress(bank), write);
}

/// @brief Borrows a bank for the screens: the first of \p banks (A-D) that is not mapped to the arm7. With \p keep,
///        its contents go to the swap file of the menu and come back in returnScreenBank; otherwise they are lost.
///        Returns false without the screens or a bank: showScreen then shows colors.
static bool borrowScreenBank(u32 banks, bool keep)
{
    sScreenBank = 4;
    if (!hasScreens() || !startDldi() || (keep && resident_header.saveStates.swapRunCount == 0))
        return false;
    u32 bank = 0;
    while (bank < 4 && (!(banks & (1u << bank)) || isArm7Bank(bank, *vramCntRegister(bank))))
        bank++;
    if (bank >= 4)
        return false;
    sScreenBankCnt = *vramCntRegister(bank);
    sScreenPowcnt = REG_POWCNT1;
    *vramCntRegister(bank) = VRAMCNT_LCDC;
    if (keep && !swapTransfer(bank, true))
    {
        *vramCntRegister(bank) = sScreenBankCnt;
        return false;
    }
    sScreenSwapped = keep;
    sScreenBank = bank;
    return true;
}

/// @brief Shows \p screen in the borrowed bank, or \p color without one or if the screen cannot be read.
static void showScreen(u32 screen, u16 color)
{
    u32 bank = sScreenBank;
    const rts_resident_t* saveStates = &resident_header.saveStates;
    showBlank(color);
    if (bank < 4 && rts_transferRuns(resident_header.dldiDriver, saveStates->screensRuns, saveStates->screensRunCount,
            1 + screen * RTS_SCREEN_SECTORS, RTS_SCREEN_SECTORS, bankAddress(bank), false))
    {
        // The main engine shows the bank on the lower screen.
        REG_POWCNT1 = (sScreenPowcnt | POWCNT1_LCD | POWCNT1_2D_MAIN) & ~POWCNT1_MAIN_ON_TOP;
        REG_DISPCNT = DISPCNT_VRAM_DISPLAY | DISPCNT_VRAM_BANK(bank);
    }
    else
    {
        showColor(color);
    }
}

/// @brief Gives the borrowed bank back to the game, with its contents if they were kept. The screens show only the
///        background color then.
static void returnScreenBank(void)
{
    u32 bank = sScreenBank;
    if (bank >= 4)
        return;
    showBlank(0);
    REG_POWCNT1 = sScreenPowcnt;
    if (sScreenSwapped)
        swapTransfer(bank, false);
    *vramCntRegister(bank) = sScreenBankCnt;
    sScreenBank = 4;
}

/// @brief Shows a result (RTS_SCREEN_*, or \p color without the screens) for RTS_RESULT_FRAMES frames and until the
///        buttons of \p hotkey are released, so that the game does not see them. The bank of the screen is borrowed
///        and given back.
static void showResult(u32 screen, u16 color, u32 hotkey)
{
    borrowScreenBank(0xF, true);
    showScreen(screen, color);
    for (u32 i = 0; i < RTS_RESULT_FRAMES; i++)
        waitVBlank();
    while (~REG_KEYINPUT & hotkey)
        waitVBlank();
    returnScreenBank();
}

/// @brief Shows a result without changing anything else, then the game again. With \p locked, the card lock is taken
///        and the result can be a screen; otherwise it is a color.
static void flashResult(u32 screen, u16 color, u32 hotkey, bool locked)
{
    saved_display_t display;
    saveDisplay(&display);
    if (locked)
    {
        showResult(screen, color, hotkey);
    }
    else
    {
        showColor(color);
        for (u32 i = 0; i < RTS_RESULT_FRAMES; i++)
            waitVBlank();
        while (~REG_KEYINPUT & hotkey)
            waitVBlank();
    }
    restoreDisplay(&display);
}

// ---------------------------------------------------------------------------------------------------------------------
// State file

/// @brief Reads or writes sectors of the slot of the current save or load (sSlotSector).
static bool stateTransfer(u32 sector, u32 count, void* buffer, bool write)
{
    return rts_transferSectors(resident_header.dldiDriver, &resident_header.saveStates, sSlotSector + sector, count,
        buffer, write);
}

/// @brief Selects the slot of the save or load that starts: the one of the menu and the combinations.
static void selectSlot(void)
{
    u32 slot = resident_header.saveStates.slot;
    if (slot >= RTS_STATE_SLOTS)
        slot = resident_header.saveStates.slot = 0;
    sSlotSector = slot * RTS_STATE_SECTORS;
}

static bool startDldi(void)
{
    const dldi_header_t* driver = (const dldi_header_t*)resident_header.dldiDriver;
    if (!sDldiStarted)
        sDldiStarted = ((dldi_startup_func_t)driver->startupFuncAddress)();
    return sDldiStarted;
}

/// @brief Clears a sector buffer. Volatile, so that the compiler does not turn the loop into a call to memset, which
///        the resident part does not have.
static void clearWords(vu32* words, u32 count)
{
    for (u32 i = 0; i < count; i++)
        words[i] = 0;
}

static void copyBytes(vu8* destination, const u8* source, u32 size)
{
    for (u32 i = 0; i < size; i++)
        destination[i] = source[i];
}

static u32 getDtcmAddress(void)
{
    return rts_getDtcmRegion() & ~0xFFFu;
}

/// @brief The SDK maps the ITCM at address 0 with a virtual size of 32 MB and uses its mirror at 0x01FF8000.
static u32 getItcmAddress(void)
{
    u32 region = rts_getItcmRegion();
    u32 base = region & ~0xFFFu;
    u32 size = 512u << ((region >> 1) & 0x1F);
    return base == 0 && size >= 0x02000000 ? 0x01FF8000 : base;
}

static void fillHeader(rts_state_header_t* header)
{
    const cheat_menu_resident_t* resident = &resident_header;
    header->magic = RTS_STATE_MAGIC;
    header->version = RTS_STATE_VERSION;
    header->sectors = RTS_STATE_SECTORS;
    header->gameCode = ROM_HEADER_GAME_CODE;
    header->itcmAddress = getItcmAddress();
    header->dtcmAddress = getDtcmAddress();
    header->excludedStart = (u32)resident->list;
    header->excludedEnd = (u32)resident->list + resident->list->length;
}

/// @brief Whether the game runs in DSi mode, where main memory is 16 MB: the save states only work in DS mode. Like the
///        status screen: SCFG_ROM reads 1 in DSi mode, and 0 in DS mode, where the SCFG registers are off.
static bool isDsiMode(void)
{
    return (REG_SCFG_ROM & 3) == 1;
}

static vu8* vramCntRegister(u32 bank)
{
    // VRAMCNT_A-G are at 0x04000240-0x04000246, WRAMCNT is at 0x04000247, VRAMCNT_H and I follow it.
    return (vu8*)(0x04000240 + bank + (bank >= 7 ? 1 : 0));
}

/// @brief Whether VRAM bank C or D is mapped to the arm7, which may use it right now.
static bool isArm7Bank(u32 bank, u8 vramCnt)
{
    return (bank == 2 || bank == 3) && (vramCnt & 0x87) == 0x82;
}

// ---------------------------------------------------------------------------------------------------------------------
// Save

// The arm7 part of the save states (resident7), through the mailbox in the header of the resident part.

/// @brief Sets the command for the arm7 part. The cache line of the mailbox is removed from the data cache first: the
///        data cache only allocates on reads, so the write goes to memory and does not write back an old status of the
///        arm7, which shares the line.
static void arm7SetCommand(u32 command)
{
    rts_flushData((const void*)&resident_header.saveStates.command, 8);
    resident_header.saveStates.command = command;
    rts_flushData((const void*)&resident_header.saveStates.command, 8);
}

static u32 arm7GetStatus(void)
{
    rts_flushData((const void*)&resident_header.saveStates.command, 8);
    return resident_header.saveStates.status;
}

/// @brief Waits up to \p frames frames until the arm7 part reports \p status. Returns false on a timeout or if it
///        reports a failure.
static bool arm7WaitStatus(u32 status, u32 frames)
{
    u32 lastLine = REG_VCOUNT;
    while (true)
    {
        u32 current = arm7GetStatus();
        if (current == status)
            return true;
        if (current == RTS_ARM7_STATUS_FAILED)
            return false;
        u32 line = REG_VCOUNT;
        if (line < lastLine && frames-- == 0)
            return false;
        lastLine = line;
    }
}

/// @brief Pauses the arm7 side of the game: the arm7 part stays in its vblank interrupt. Returns false if it does not
///        answer: the arm7 then keeps running and only the arm9 side is saved or loaded.
///
///        arm7Ticks tells which case it is. If the arm7 part never ran since the game started, the game has no hook
///        for it (Pico Loader found no arm7 vblank handler for its cheat engine): no answer will come, so there is no
///        wait. Otherwise it answers on the next vblank that the arm7 handles, which can take longer than a frame;
///        the arm9 waits up to ARM7_PAUSE_FRAMES for it.
static bool pauseArm7(void)
{
    if (resident_header.saveStates.arm7Offset == 0)
        return false;
    rts_flushData((const void*)&resident_header.saveStates.command, 16);
    u32 ticks = resident_header.saveStates.arm7Ticks;
    if (ticks == 0)
        return false;
    // While paused, the arm7 part runs and waits in main memory, without a cache. With the arm7 priority on main
    // memory that the SDK sets, the arm9 then hardly gets any access to it. The arm9 gets the priority until the card
    // lock is released (unlockCard restores EXMEMCNT).
    REG_EXMEMCNT &= ~EXMEMCNT_ARM7_PRIORITY;
    arm7SetCommand(RTS_ARM7_CMD_PAUSE);
    if (arm7WaitStatus(RTS_ARM7_STATUS_PAUSED, ARM7_PAUSE_FRAMES))
        return true;
    // If it answers later, it returns at once.
    arm7SetCommand(RTS_ARM7_CMD_NONE);
    return false;
}

/// @brief Lets the arm7 side continue: where it paused (RTS_ARM7_CMD_RESUME) or from a loaded state
///        (RTS_ARM7_CMD_RESUME_LOADED).
static void resumeArm7(u32 command)
{
    arm7SetCommand(command);
    arm7WaitStatus(RTS_ARM7_STATUS_IDLE, ARM7_RESUME_FRAMES);
    arm7SetCommand(RTS_ARM7_CMD_NONE);
}

/// @brief Lets the paused arm7 part write or read its sections of the state. It gets the DS card slot meanwhile; the
///        DLDI driver and its data are shared, so the data cache is written back before and dropped after.
static bool arm7Transfer(u32 command)
{
    // The slot first, in its own cache line; rts_flushAllCaches writes it to memory.
    resident_header.saveStates.slotSector = sSlotSector;
    rts_flushAllCaches();
    while (REG_ROMCTRL & ROMCTRL_BUSY);
    REG_EXMEMCNT |= EXMEMCNT_CARD_ARM7;
    arm7SetCommand(command);
    bool ok = arm7WaitStatus(RTS_ARM7_STATUS_DONE, ARM7_TRANSFER_FRAMES);
    REG_EXMEMCNT &= ~EXMEMCNT_CARD_ARM7;
    arm7SetCommand(RTS_ARM7_CMD_PAUSE);
    rts_flushAllCaches();
    return ok;
}

// Messages between the processors that are in the FIFOs when both pause are part of the state. The arm9 takes those
// for itself out of its receive FIFO and the arm7 part those for the arm7; when the game continues, each processor
// sends the messages for the other one again, so that no message is lost, after a save or a load.

/// @brief Takes the messages from the arm7 out of the receive FIFO. \p words may be null to drop them.
static u32 takeReceivedMessages(u32* words)
{
    u32 count = 0;
    while (!(REG_IPCFIFOCNT & IPCFIFOCNT_RECV_EMPTY) && count < RTS_FIFO_WORDS)
    {
        u32 word = REG_IPCFIFORECV;
        if (words)
            words[count] = word;
        count++;
    }
    return count;
}

/// @brief Before the paused arm7 continues: gives it the messages it sends to the arm9 again, and sends the messages
///        for the arm7 that it published (rts_resident_t::arm7Fifo).
static void exchangeMessages(const u32* toArm9, u32 toArm9Count)
{
    cheat_menu_resident_t* resident = &resident_header;
    for (u32 i = 0; i < toArm9Count; i++)
        resident->saveStates.arm9Fifo[i] = toArm9[i];
    resident->saveStates.arm9FifoCount = toArm9Count;
    rts_flushData((const void*)&resident->saveStates.arm9FifoCount, sizeof(resident->saveStates.arm9Fifo) + 4);

    rts_flushData((const void*)&resident->saveStates.arm7FifoCount, sizeof(resident->saveStates.arm7Fifo) + 4);
    u32 count = resident->saveStates.arm7FifoCount <= RTS_FIFO_WORDS ? resident->saveStates.arm7FifoCount : 0;
    for (u32 i = 0; i < count; i++)
    {
        while (REG_IPCFIFOCNT & IPCFIFOCNT_SEND_FULL);
        REG_IPCFIFOSEND = resident->saveStates.arm7Fifo[i];
    }
}

static void readIoRegisters(rts_state_regs_t* regs)
{
    for (u32 i = 0; i < RTS_IO_REG_COUNT; i++)
    {
        u32 address = 0x04000000 + kIoRegs[i].offset;
        regs->io[i] = kIoRegs[i].size == 4 ? *(vu32*)address : *(vu16*)address;
    }
    regs->vramBanks = 0;
    for (u32 bank = 0; bank < RTS_VRAM_BANK_COUNT; bank++)
    {
        regs->vramCnt[bank] = *vramCntRegister(bank);
        if (!isArm7Bank(bank, regs->vramCnt[bank]))
            regs->vramBanks |= 1u << bank;
    }
    regs->wramCnt = REG_WRAMCNT;
    // The card lock is taken: EXMEMCNT as the game had it.
    regs->exmemCnt = sGameExmemcnt;
    regs->gxStat = REG_GXSTAT;
}

static bool isGeometryOn(void)
{
    return REG_POWCNT1 & POWCNT1_GEOMETRY;
}

/// @brief A save only starts when the 3D geometry engine is idle with its command FIFO empty, and no
///        DMA sends commands to that FIFO. Otherwise the state would hold a frame whose commands were half sent: the
///        commands in the FIFO cannot be read, and a load stops the DMA, so the game could wait forever for the end of
///        a transfer. A game that is late with its frame is mostly idle on the next vblanks.
static bool isSafeToSave(void)
{
    if (isGeometryOn() &&
        (REG_GXSTAT & (GXSTAT_FIFO_EMPTY | GXSTAT_GEOMETRY_BUSY | GXSTAT_MATRIX_BUSY)) != GXSTAT_FIFO_EMPTY)
    {
        return false;
    }
    for (u32 i = 0; i < 4; i++)
    {
        u32 cnt = REG_DMA_CNT(i);
        if ((cnt & DMA_ENABLE) && DMA_TIMING(cnt) == DMA_TIMING_GXFIFO)
            return false;
    }
    return true;
}

/// @brief Before a load: the commands that the current game left in the geometry command FIFO are dropped, so that
///        the loaded game does not continue with parameters of a command of the current one.
static void clearGeometryFifo(void)
{
    if (!isGeometryOn())
        return;
    REG_GXSTAT = GXSTAT_FIFO_CLEAR | GXSTAT_MATRIX_ERROR;
    for (u32 i = 0; i < 0x100000 && (REG_GXSTAT & GXSTAT_GEOMETRY_BUSY); i++);
}

/// @brief Writes VRAM: the banks of the state are mapped to LCDC during the copy. The screens show only a color then.
static bool writeVram(const rts_state_regs_t* regs)
{
    for (u32 bank = 0; bank < RTS_VRAM_BANK_COUNT; bank++)
    {
        if (regs->vramBanks & (1u << bank))
            *vramCntRegister(bank) = VRAMCNT_LCDC;
    }
    // Banks that are not mapped to LCDC (the arm7 banks) read as zero.
    bool ok = stateTransfer(RTS_SECTION_VRAM, RTS_VRAM_SIZE / RTS_SECTOR_SIZE, (void*)RTS_VRAM_ADDRESS, true);
    for (u32 bank = 0; bank < RTS_VRAM_BANK_COUNT; bank++)
    {
        if (regs->vramBanks & (1u << bank))
            *vramCntRegister(bank) = regs->vramCnt[bank];
    }
    return ok;
}

/// @brief Starts the save: clears the header, then stores what the save changes, the registers (the screens and the
///        cpu) and the palettes and OAM, before the screens show the progress color. Returns false if it failed.
static bool saveArm9Start(void)
{
    rts_state_regs_t* regs = &sRegs.regs;
    clearWords(sRegs.words, RTS_SECTOR_SIZE / 4);
    readIoRegisters(regs);
    rts_saveBankedRegisters(&regs->cpu);
    regs->cpu.irqSp = resident_hookIrqSp;
    rts_flushAllCaches();
    clearWords(sSector.words, RTS_SECTOR_SIZE / 4);
    if (!stateTransfer(RTS_SECTION_HEADER, 1, sSector.words, true) ||
        !stateTransfer(RTS_SECTION_PALETTE, RTS_PALETTE_SIZE / RTS_SECTOR_SIZE, (void*)RTS_PALETTE_ADDRESS, true) ||
        !stateTransfer(RTS_SECTION_OAM, RTS_OAM_SIZE / RTS_SECTOR_SIZE, (void*)RTS_OAM_ADDRESS, true))
    {
        return false;
    }
    showBlank(RTS_COLOR_BUSY);
    return true;
}

/// @brief Writes the memory of the arm9 side and the registers section. Returns false if it failed.
static bool saveArm9Memory(void)
{
    const cheat_menu_resident_t* resident = &resident_header;
    const rts_state_regs_t* regs = &sRegs.regs;

    // Like for the menu: after the next vblank the cheat engine no longer changes memory.
    vu32* numberOfCheats = &resident->list->numberOfCheats;
    u32 cheats = *numberOfCheats;
    *numberOfCheats = RTS_PAUSED_CHEATS;
    waitVBlank();
    waitVBlank();
    bool ok =
        stateTransfer(RTS_SECTION_ITCM, RTS_ITCM_SIZE / RTS_SECTOR_SIZE, (void*)getItcmAddress(), true) &&
        stateTransfer(RTS_SECTION_DTCM, RTS_DTCM_SIZE / RTS_SECTOR_SIZE, (void*)getDtcmAddress(), true) &&
        writeVram(regs);
    // The screen of the save is shown once VRAM is in the state; saveState gives the bank back.
    if (ok)
    {
        borrowScreenBank(0xF, true);
        showScreen(RTS_SCREEN_SAVING, RTS_COLOR_BUSY);
    }
    ok = ok &&
        stateTransfer(RTS_SECTION_RAM, RTS_RAM_SIZE / RTS_SECTOR_SIZE, (void*)RTS_RAM_ADDRESS, true) &&
        stateTransfer(RTS_SECTION_REGS, 1, sRegs.words, true);
    *numberOfCheats = cheats;
    return ok;
}

/// @brief Picks a VRAM bank (A-D) that a capture of the main screen may borrow: one that does not change the
///        captured image, since it is off, used by the sub engine (whose screen shows only a color during the save) or
///        mapped to LCDC without being displayed. Banks of the main engine, of 3D textures and of the arm7 are not used.
///        Returns 4 if there is none.
static u32 findCaptureBank(const rts_state_regs_t* regs, u32 dispcnt)
{
    u32 lcdcBank = 4;
    for (u32 bank = 0; bank < 4; bank++)
    {
        u8 cnt = regs->vramCnt[bank];
        if (!(regs->vramBanks & (1u << bank)))
            continue;
        if (!(cnt & 0x80))
            return bank;
        u32 mst = cnt & 7;
        if (bank >= 2 && mst == 4)
            return bank;
        // A bank in LCDC is displayed in VRAM display mode (DISPCNT bits 16-17 = 2, bank in bits 18-19).
        bool displayed = ((dispcnt >> 16) & 3) == 2 && ((dispcnt >> 18) & 3) == bank;
        if (mst == 0 && !displayed && lcdcBank == 4)
            lcdcBank = bank;
    }
    return lcdcBank;
}

/// @brief Captures the main screen as the game shows it and writes a thumbnail of it to the slot, at the end
///        of a save (VRAM is already in the state). The screen of the game is displayed again for the frame of the
///        capture. The capture borrows a bank (findCaptureBank), whose contents are read back from the state after.
///        Returns false if there is no thumbnail.
static bool saveThumbnail(const saved_display_t* display)
{
    const rts_state_regs_t* regs = &sRegs.regs;
    u32 bank = findCaptureBank(regs, display->dispcnt);
    if (bank >= 4)
        return false;
    vu8* bankCnt = vramCntRegister(bank);
    u32 savedCapCnt = REG_DISPCAPCNT;
    *bankCnt = VRAMCNT_LCDC;

    // The capture starts at the first line of the next frame and ends after the last one.
    waitVBlank();
    REG_DISPCNT = display->dispcnt;
    PALETTE_BACKDROP = display->backdrop;
    REG_DISPCAPCNT = DISPCAPCNT_ENABLE | DISPCAPCNT_SIZE_256X192 | DISPCAPCNT_BANK(bank);
    u32 frames = CAPTURE_FRAMES;
    u32 lastLine = REG_VCOUNT;
    while (REG_DISPCAPCNT & DISPCAPCNT_ENABLE)
    {
        u32 line = REG_VCOUNT;
        if (line < lastLine && frames-- == 0)
            break;
        lastLine = line;
    }
    bool captured = !(REG_DISPCAPCNT & DISPCAPCNT_ENABLE);
    REG_DISPCAPCNT = savedCapCnt & ~DISPCAPCNT_ENABLE;
    showBlank(RTS_COLOR_BUSY);

    bool ok = false;
    vu16* screen = (vu16*)(RTS_VRAM_ADDRESS + bank * VRAM_BANK_SIZE);
    if (captured)
    {
        // Each pixel of the thumbnail is the average of 4x4 pixels of the screen.
        vu16* thumbnail = screen + THUMBNAIL_WORK_OFFSET / 2;
        for (u32 y = 0; y < RTS_THUMBNAIL_HEIGHT; y++)
        {
            for (u32 x = 0; x < RTS_THUMBNAIL_WIDTH; x++)
            {
                u32 r = 0, g = 0, b = 0;
                for (u32 dy = 0; dy < 4; dy++)
                {
                    vu16* line = screen + (y * 4 + dy) * 256 + x * 4;
                    for (u32 dx = 0; dx < 4; dx++)
                    {
                        u32 color = line[dx];
                        r += color & 0x1F;
                        g += (color >> 5) & 0x1F;
                        b += (color >> 10) & 0x1F;
                    }
                }
                thumbnail[y * RTS_THUMBNAIL_WIDTH + x] = 0x8000 | (r >> 4) | ((g >> 4) << 5) | ((b >> 4) << 10);
            }
        }
        ok = stateTransfer(RTS_SECTION_THUMBNAIL, RTS_THUMBNAIL_SIZE / RTS_SECTOR_SIZE, (void*)thumbnail, true);
    }
    // The bank as the game has it, from the state.
    bool restored = stateTransfer(RTS_SECTION_VRAM + bank * (VRAM_BANK_SIZE / RTS_SECTOR_SIZE),
        VRAM_BANK_SIZE / RTS_SECTOR_SIZE, (void*)screen, false);
    *bankCnt = regs->vramCnt[bank];
    return ok && restored;
}

/// @brief The number of the next save, one more than the highest number in the slots of this game, so that
///        the menu can show which slot was saved last. Uses sSector.
static u32 getNextSequence(void)
{
    const cheat_menu_resident_t* resident = &resident_header;
    u32 highest = 0;
    for (u32 slot = 0; slot < RTS_STATE_SLOTS; slot++)
    {
        const rts_state_header_t* header = &sSector.header;
        if (rts_transferSectors(resident->dldiDriver, &resident->saveStates, slot * RTS_STATE_SECTORS, 1, sSector.words,
                false) &&
            header->magic == RTS_STATE_MAGIC && header->version == RTS_STATE_VERSION &&
            header->gameCode == ROM_HEADER_GAME_CODE && header->sequence > highest)
        {
            highest = header->sequence;
        }
    }
    return highest + 1;
}

/// @brief Saves the state, with the arm7 side paused if it answers. The card lock must be taken. If it fails, the old
///        state is invalid.
static u32 saveState(const saved_display_t* display)
{
    const cheat_menu_resident_t* resident = &resident_header;
    if (resident->saveStates.stateRunCount == 0 || isDsiMode() || !startDldi())
        return RTS_RESULT_FAIL;
    selectSlot();
    u32 sequence = getNextSequence();

    // The screens are blue from here on, also while the arm7 part pauses.
    if (!saveArm9Start())
        return RTS_RESULT_FAIL;
    bool arm7 = pauseArm7();
    rts_state_regs_t* regs = &sRegs.regs;
    regs->fifoToArm9Count = arm7 ? takeReceivedMessages(regs->fifoToArm9) : 0;
    // The arm7 part read the clock when it paused. Its cache line is never written by the arm9.
    u32 saveDate = 0;
    u32 saveTime = 0;
    if (arm7)
    {
        rts_flushData((const void*)&resident->saveStates.date, 8);
        saveDate = resident->saveStates.date;
        saveTime = resident->saveStates.time;
    }
    bool ok = saveArm9Memory();
    bool arm7Saved = ok && arm7 && arm7Transfer(RTS_ARM7_CMD_WRITE);
    // The thumbnail needs the screen of the game.
    returnScreenBank();
    bool thumbnail = ok && saveThumbnail(display);
    if (ok)
    {
        fillHeader(&sSector.header);
        sSector.header.sequence = sequence;
        sSector.header.flags = (arm7Saved ? RTS_STATE_FLAG_ARM7 : 0) | (thumbnail ? RTS_STATE_FLAG_THUMBNAIL : 0);
        sSector.header.saveDate = (saveTime & RTS_TIME_VALID) ? saveDate : 0;
        sSector.header.saveTime = (saveTime & RTS_TIME_VALID) ? saveTime : 0;
        ok = stateTransfer(RTS_SECTION_HEADER, 1, sSector.words, true);
    }
    if (arm7)
    {
        // The messages of both FIFOs go out again, as if the save had not taken them.
        exchangeMessages(regs->fifoToArm9, regs->fifoToArm9Count);
        resumeArm7(RTS_ARM7_CMD_RESUME);
    }
    return !ok ? RTS_RESULT_FAIL : arm7Saved ? RTS_RESULT_OK : RTS_RESULT_ARM9_ONLY;
}

/// @brief Saves the state and shows the result.
static void runSave(void)
{
    saved_display_t display;
    saveDisplay(&display);
    u32 result = saveState(&display);
    u16 color = RTS_COLOR_FAIL;
    u32 screen = RTS_SCREEN_SAVE_FAILED;
    if (result == RTS_RESULT_OK)
    {
        color = RTS_COLOR_OK;
        screen = RTS_SCREEN_SAVED;
    }
    else if (result == RTS_RESULT_ARM9_ONLY)
    {
        color = RTS_COLOR_ARM9_ONLY;
        screen = RTS_SCREEN_SAVED_PARTLY;
    }
    showResult(screen, color, RTS_SAVE_HOTKEY);
    restoreDisplay(&display);
}

// ---------------------------------------------------------------------------------------------------------------------
// Load

/// @brief Reads main memory from \p start to \p end (byte addresses) from the state. Partial sectors at the ends go
///        through sSector, so that memory outside of the range is not changed.
static bool readRamRange(u32 start, u32 end)
{
    while (start < end)
    {
        u32 offset = start - RTS_RAM_ADDRESS;
        u32 sector = RTS_SECTION_RAM + offset / RTS_SECTOR_SIZE;
        u32 inSector = offset % RTS_SECTOR_SIZE;
        if (inSector == 0 && end - start >= RTS_SECTOR_SIZE)
        {
            u32 count = (end - start) / RTS_SECTOR_SIZE;
            if (!stateTransfer(sector, count, (void*)start, false))
                return false;
            start += count * RTS_SECTOR_SIZE;
        }
        else
        {
            if (!stateTransfer(sector, 1, sSector.words, false))
                return false;
            u32 size = RTS_SECTOR_SIZE - inSector;
            if (size > end - start)
                size = end - start;
            copyBytes((vu8*)start, (const u8*)sSector.words + inSector, size);
            start += size;
        }
    }
    return true;
}

static bool readVram(const rts_state_regs_t* regs)
{
    u32 banks = 0;
    for (u32 bank = 0; bank < RTS_VRAM_BANK_COUNT; bank++)
    {
        if ((regs->vramBanks & (1u << bank)) && !isArm7Bank(bank, *vramCntRegister(bank)))
        {
            banks |= 1u << bank;
            *vramCntRegister(bank) = VRAMCNT_LCDC;
        }
    }
    // Writes to banks that are not mapped to LCDC have no effect.
    bool ok = stateTransfer(RTS_SECTION_VRAM, RTS_VRAM_SIZE / RTS_SECTOR_SIZE, (void*)RTS_VRAM_ADDRESS, false);
    for (u32 bank = 0; bank < RTS_VRAM_BANK_COUNT; bank++)
    {
        if (banks & (1u << bank))
            *vramCntRegister(bank) = regs->vramCnt[bank];
    }
    return ok;
}

static void writeIoRegisters(const rts_state_regs_t* regs, bool display)
{
    for (u32 i = 0; i < RTS_IO_REG_COUNT; i++)
    {
        u32 mode = kIoRegs[i].mode;
        if (mode == IO_TIMER || (mode == IO_DISPLAY) != display)
            continue;
        u32 value = regs->io[i];
        if (mode == IO_DMA_CNT || mode == IO_CAPCNT)
            value &= 0x7FFFFFFF;
        else if (mode == IO_IPCSYNC)
            value &= 0x4F00;
        else if (mode == IO_IPCFIFOCNT)
            value = (value & 0x8404) | IPCFIFOCNT_SEND_CLEAR; // messages from before the load are dropped
        u32 address = 0x04000000 + kIoRegs[i].offset;
        if (kIoRegs[i].size == 4)
            *(vu32*)address = value;
        else
            *(vu16*)address = value;
    }
}

/// @brief Restarts the timers as they were at the save, the last step of a load. The SDK uses timer 0 for its tick and
///        timer 1 for its alarms (OS_Sleep, periodic alarms): if the alarm timer of the state does not run, the alarms
///        of the state never fire and threads that wait for them hang. Interrupts of the timers of the current game are
///        dropped.
///
///        Each timer starts from its saved counter. The reload value of the hardware cannot be read, so it is set to 0
///        afterwards, for the overflows that follow: the value of the SDK tick; the SDK alarm handler sets its timer
///        again on every alarm. A game that uses a timer with another reload value gets a wrong period after the
///        first overflow.
static void restoreTimers(const rts_state_regs_t* regs)
{
    REG_IF = IRQ_TIMERS;
    for (u32 i = 0; i < RTS_IO_REG_COUNT; i++)
    {
        // The table has the counter, then the control register of each timer.
        if (kIoRegs[i].mode != IO_TIMER || (kIoRegs[i].offset & 2))
            continue;
        vu16* counter = (vu16*)(0x04000000 + kIoRegs[i].offset);
        vu16* control = counter + 1;
        *control = 0;
        *counter = regs->io[i];
        *control = regs->io[i + 1];
        *counter = 0;
    }
}

/// @brief Checks that the state file holds a complete state of this game, saved with the same memory layout.
static bool isStateLoadable(void)
{
    const cheat_menu_resident_t* resident = &resident_header;
    if (resident->saveStates.stateRunCount == 0 || isDsiMode() || !startDldi())
        return false;
    selectSlot();
    if (!stateTransfer(RTS_SECTION_HEADER, 1, sSector.words, false))
        return false;
    // Compared field by field: a struct copy could become a call to memcpy.
    rts_state_header_t current;
    fillHeader(&current);
    const rts_state_header_t* saved = &sSector.header;
    return saved->magic == current.magic && saved->version == current.version && saved->sectors == current.sectors &&
        saved->gameCode == current.gameCode && saved->itcmAddress == current.itcmAddress &&
        saved->dtcmAddress == current.dtcmAddress && saved->excludedStart == current.excludedStart &&
        saved->excludedEnd == current.excludedEnd &&
        stateTransfer(RTS_SECTION_REGS, 1, sRegs.words, false);
}

/// @brief Loads the state and continues the game from it; does not return. The card lock must be taken. If the state
///        cannot be loaded, nothing changes: it shows so and returns. If reading fails after the game's memory has
///        been overwritten, the game cannot continue: the screens say so (or stay red) until the console is turned
///        off.
static void runLoad(void)
{
    if (!isStateLoadable())
    {
        flashResult(RTS_SCREEN_LOAD_FAILED, RTS_COLOR_FAIL, RTS_LOAD_HOTKEY, true);
        return;
    }
    const cheat_menu_resident_t* resident = &resident_header;
    const rts_state_regs_t* regs = &sRegs.regs;
    // sSector, which holds the header now, is reused while main memory is loaded.
    bool stateHasArm7 = sSector.header.flags & RTS_STATE_FLAG_ARM7;
    showBlank(RTS_COLOR_BUSY);
    // The arm7 is paused while memory is loaded, so that it does not use main memory meanwhile. Without an answer it
    // keeps running, and only the arm9 side is loaded.
    bool arm7 = pauseArm7();
    bool loadArm7 = arm7 && stateHasArm7;
    // The messages of the moment of the load are not part of the state.
    if (arm7)
        takeReceivedMessages(NULL);

    vu32* numberOfCheats = &resident->list->numberOfCheats;
    u32 cheats = *numberOfCheats;
    *numberOfCheats = RTS_PAUSED_CHEATS;
    waitVBlank();
    waitVBlank();
    // The DMA of the game must not change memory while it is loaded.
    for (u32 i = 0; i < 4; i++)
        REG_DMA_CNT(i) = 0;
    clearGeometryFifo();
    rts_flushAllCaches();

    // From here on the game's memory is overwritten. The screen of the load is shown in a bank that the state
    // overwrites (readVram), so its contents are not kept.
    borrowScreenBank(regs->vramBanks, false);
    showScreen(RTS_SCREEN_LOADING, RTS_COLOR_BUSY);
    u32 excludedStart = (u32)resident->list;
    u32 excludedEnd = excludedStart + resident->list->length;
    bool ok =
        readRamRange(RTS_RAM_ADDRESS, excludedStart) &&
        readRamRange(excludedEnd, RTS_RAM_ADDRESS + RTS_RAM_SIZE) &&
        stateTransfer(RTS_SECTION_ITCM, RTS_ITCM_SIZE / RTS_SECTOR_SIZE, (void*)getItcmAddress(), false) &&
        stateTransfer(RTS_SECTION_DTCM, RTS_DTCM_SIZE / RTS_SECTOR_SIZE, (void*)getDtcmAddress(), false);
    returnScreenBank();
    ok = ok &&
        readVram(regs) &&
        stateTransfer(RTS_SECTION_PALETTE, RTS_PALETTE_SIZE / RTS_SECTOR_SIZE, (void*)RTS_PALETTE_ADDRESS, false);
    // The backdrop colors are now the ones of the state, which the screens would show: they stay blank until the
    // result, and get the colors of the state back after it.
    u16 backdrop = PALETTE_BACKDROP;
    u16 backdropSub = PALETTE_BACKDROP_SUB;
    showBlank(RTS_COLOR_BUSY);
    ok = ok && stateTransfer(RTS_SECTION_OAM, RTS_OAM_SIZE / RTS_SECTOR_SIZE, (void*)RTS_OAM_ADDRESS, false);
    // The arm7 reads its own memory back; if it fails after starting, that memory is lost as well.
    if (ok && loadArm7)
        ok = arm7Transfer(RTS_ARM7_CMD_READ);
    if (!ok)
    {
        borrowScreenBank(0xF, false);
        showScreen(RTS_SCREEN_LOAD_BROKEN, RTS_COLOR_FAIL);
        while (true);
    }
    writeIoRegisters(regs, false);
    REG_GXSTAT = regs->gxStat & GXSTAT_FIFO_IRQ_MASK;
    *numberOfCheats = cheats;

    if (loadArm7)
        showResult(RTS_SCREEN_LOADED, RTS_COLOR_OK, RTS_LOAD_HOTKEY);
    else
        showResult(RTS_SCREEN_LOADED_PARTLY, RTS_COLOR_ARM9_ONLY, RTS_LOAD_HOTKEY);
    PALETTE_BACKDROP = backdrop;
    PALETTE_BACKDROP_SUB = backdropSub;
    writeIoRegisters(regs, true);

    // Both sides continue from the state; the arm7 first, which waits in its vblank interrupt. That happens before the
    // card lock is released, since unlockCard gives the main memory priority back to the arm7.
    if (arm7)
    {
        // The messages that were in the FIFOs at the save go out again (the send FIFOs were cleared). Without the
        // arm7 side in the state there are none.
        if (loadArm7)
            exchangeMessages(regs->fifoToArm9, regs->fifoToArm9Count <= RTS_FIFO_WORDS ? regs->fifoToArm9Count : 0);
        else
            exchangeMessages(NULL, 0);
        resumeArm7(loadArm7 ? RTS_ARM7_CMD_RESUME_LOADED : RTS_ARM7_CMD_RESUME);
    }
    // The card lock word is part of the loaded memory, where it was taken by the save: release it as after the save.
    unlockCard();
    rts_flushAllCaches();
    restoreTimers(regs);
    rts_resume(&regs->cpu, regs->cpu.irqSp);
}

// ---------------------------------------------------------------------------------------------------------------------
// Entry points for resident.c

bool saveStates_tick(u32 keys, u32 previousKeys)
{
    if ((keys & RTS_SAVE_HOTKEY) == RTS_SAVE_HOTKEY && (previousKeys & RTS_SAVE_HOTKEY) != RTS_SAVE_HOTKEY)
        sSaveFrames = RTS_RETRY_FRAMES;
    if ((keys & RTS_LOAD_HOTKEY) == RTS_LOAD_HOTKEY && (previousKeys & RTS_LOAD_HOTKEY) != RTS_LOAD_HOTKEY)
        sLoadFrames = RTS_RETRY_FRAMES;
    if (sSaveFrames == 0 && sLoadFrames == 0)
        return false;

    // A save or load waits for the card lock like the menu.
    bool load = sLoadFrames != 0;
    u32 hotkey = load ? RTS_LOAD_HOTKEY : RTS_SAVE_HOTKEY;
    u32 frames = (load ? sLoadFrames : sSaveFrames) - 1;
    if (load)
        sLoadFrames = frames;
    else
        sSaveFrames = frames;
    bool safe = load || isSafeToSave();
    u16 exmemcnt = REG_EXMEMCNT;
    if (safe && tryLockCard())
    {
        sGameExmemcnt = exmemcnt;
        // A load that works does not return here: it continues the interrupt of the save. The counters are cleared
        // first, or the next vblank would load the state again.
        sSaveFrames = 0;
        sLoadFrames = 0;
        if (load)
            runLoad(); // returns only if the state could not be loaded
        else
            runSave();
        unlockCard();
    }
    else if (frames == 0)
    {
        // The game kept the DS card slot busy or the 3D hardware never reached a safe moment for a
        // whole second. Only in the second case the card lock may be free, for the screen.
        if (!safe && tryLockCard())
        {
            sGameExmemcnt = exmemcnt;
            flashResult(RTS_SCREEN_NOT_SAVED, RTS_COLOR_FAIL, hotkey, true);
            unlockCard();
        }
        else
        {
            flashResult(0, RTS_COLOR_FAIL, hotkey, false);
        }
    }
    return true;
}

bool saveStates_beforeMenu(void)
{
    resident_header.saveStates.menuRequest = RTS_MENU_REQUEST_NONE;
    // The arm7 side is paused while the menu is open, with its sound muted. Otherwise the channels that the paused arm9
    // side feeds (streamed music) repeat their buffers. The cheat engine has only the marker in this run (see
    // RTS_PAUSED_CHEATS), which matters since it goes on through the cheat list after the pause, and the menu may
    // rewrite the list. The menu borrows a VRAM bank of the arm7 only while the arm7 is paused.
    bool paused = pauseArm7();
    resident_header.saveStates.menuArm7Paused = paused;
    return paused;
}

void saveStates_afterMenu(bool arm7Paused)
{
    resident_header.saveStates.menuArm7Paused = false;
    if (arm7Paused)
    {
        // The messages between the processors stayed in their FIFOs: none are sent again.
        exchangeMessages(NULL, 0);
        resumeArm7(RTS_ARM7_CMD_RESUME);
    }
    // A save or load chosen in the menu (in the selected slot) starts from the next vblank, once the game's code is
    // back, like one from its combination.
    u32 request = resident_header.saveStates.menuRequest;
    resident_header.saveStates.menuRequest = RTS_MENU_REQUEST_NONE;
    if (request == RTS_MENU_REQUEST_SAVE)
        sSaveFrames = RTS_RETRY_FRAMES;
    else if (request == RTS_MENU_REQUEST_LOAD)
        sLoadFrames = RTS_RETRY_FRAMES;
}
