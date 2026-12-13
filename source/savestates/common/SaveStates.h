#pragma once

// Save states of DSInGameMenu: definitions shared by the parasite, the installer, the resident part, its arm7 part
// (resident7) and the menu.
//
// Each game has its own state file in RTS_STATE_DIRECTORY, named like its rom file with RTS_STATE_EXTENSION, which the
// parasite prepares before the game starts. It has RTS_STATE_SLOTS slots of RTS_STATE_SECTORS sectors. Layout of a
// slot, in sectors:
//   - RTS_SECTION_HEADER: rts_state_header_t. It is cleared when a save starts and written when it ends, so that a
//     valid header marks a complete state;
//   - RTS_SECTION_REGS: rts_state_regs_t, the banked cpu registers and the readable hardware registers of the arm9;
//   - RTS_SECTION_PALETTE and RTS_SECTION_OAM: the palettes and the OAM of both engines;
//   - RTS_SECTION_ITCM and RTS_SECTION_DTCM: the tightly coupled memories;
//   - RTS_SECTION_VRAM: VRAM A to I, read through their LCDC mapping;
//   - RTS_SECTION_RAM: the 4 MB of main memory of DS mode;
//   - RTS_SECTION_ARM7_REGS and RTS_SECTION_ARM7_WRAM: the arm7 side, which the arm7 part writes and reads itself;
//   - RTS_SECTION_THUMBNAIL: a thumbnail of the main screen for the menu.

#include <nds/ndstypes.h>

/// @brief Folder and extension of the state files: "/_pico/states/<rom file name without .nds>.rts".
#define RTS_STATE_DIRECTORY             "/_pico/states"
#define RTS_STATE_EXTENSION             ".rts"
/// @brief Number of slots in the state file of a game.
#define RTS_STATE_SLOTS                 4
#define RTS_STATE_MAGIC                 0x53535452 // "RTSS"
#define RTS_STATE_VERSION               5
/// @brief Maximum number of sector runs of the state file.
#define RTS_STATE_MAX_FILE_RUNS         16
#define RTS_SECTOR_SIZE                 512

#define RTS_PALETTE_ADDRESS             0x05000000
#define RTS_PALETTE_SIZE                0x800
#define RTS_OAM_ADDRESS                 0x07000000
#define RTS_OAM_SIZE                    0x800
#define RTS_ITCM_SIZE                   0x8000
#define RTS_DTCM_SIZE                   0x4000
/// @brief VRAM A to I in LCDC mode: A-D 128 KB each, E 64 KB, F and G 16 KB, H 32 KB, I 16 KB, without gaps.
#define RTS_VRAM_ADDRESS                0x06800000
#define RTS_VRAM_SIZE                   0xA4000
#define RTS_VRAM_BANK_COUNT             9
#define RTS_RAM_ADDRESS                 0x02000000
#define RTS_RAM_SIZE                    0x400000
/// @brief The shared WRAM (when mapped to the arm7) and the arm7 WRAM.
#define RTS_ARM7_WRAM_ADDRESS           0x037F8000
#define RTS_ARM7_WRAM_SIZE              0x18000
/// @brief The thumbnail: 64x48 pixels in the format of a bitmap sprite (15-bit colors, bit 15 set), row by row.
#define RTS_THUMBNAIL_WIDTH             64
#define RTS_THUMBNAIL_HEIGHT            48
#define RTS_THUMBNAIL_SIZE              (RTS_THUMBNAIL_WIDTH * RTS_THUMBNAIL_HEIGHT * 2)

#define RTS_SECTION_HEADER              0
#define RTS_SECTION_REGS                1
#define RTS_SECTION_PALETTE             2
#define RTS_SECTION_OAM                 (RTS_SECTION_PALETTE + RTS_PALETTE_SIZE / RTS_SECTOR_SIZE)
#define RTS_SECTION_ITCM                (RTS_SECTION_OAM + RTS_OAM_SIZE / RTS_SECTOR_SIZE)
#define RTS_SECTION_DTCM                (RTS_SECTION_ITCM + RTS_ITCM_SIZE / RTS_SECTOR_SIZE)
#define RTS_SECTION_VRAM                (RTS_SECTION_DTCM + RTS_DTCM_SIZE / RTS_SECTOR_SIZE)
#define RTS_SECTION_RAM                 (RTS_SECTION_VRAM + RTS_VRAM_SIZE / RTS_SECTOR_SIZE)
#define RTS_SECTION_ARM7_REGS           (RTS_SECTION_RAM + RTS_RAM_SIZE / RTS_SECTOR_SIZE)
#define RTS_SECTION_ARM7_WRAM           (RTS_SECTION_ARM7_REGS + 1)
#define RTS_SECTION_THUMBNAIL           (RTS_SECTION_ARM7_WRAM + RTS_ARM7_WRAM_SIZE / RTS_SECTOR_SIZE)
#define RTS_STATE_SECTORS               (RTS_SECTION_THUMBNAIL + RTS_THUMBNAIL_SIZE / RTS_SECTOR_SIZE)

/// @brief rts_state_header_t::flags: the arm7 sections hold the state of the arm7, which was paused with the arm9.
///        Without it (the arm7 part did not answer), only the arm9 side is loaded.
#define RTS_STATE_FLAG_ARM7             (1 << 0)
/// @brief rts_state_header_t::flags: the slot has a thumbnail.
#define RTS_STATE_FLAG_THUMBNAIL        (1 << 1)

/// @brief Header of a slot of the state file.
typedef struct
{
    u32 magic;
    u32 version;
    /// @brief RTS_STATE_SECTORS, so that a state of another layout is not loaded.
    u32 sectors;
    /// @brief Number of the save: one more than the highest number in the slots of the game.
    u32 sequence;
    /// @brief Game code from the copy of the cartridge header in main memory.
    u32 gameCode;
    /// @brief Where the tightly coupled memories were read from. A state only loads if they are the same.
    u32 itcmAddress;
    u32 dtcmAddress;
    /// @brief Main memory that a load does not restore: the cheat list with the resident part, which does the load.
    u32 excludedStart;
    u32 excludedEnd;
    /// @brief RTS_STATE_FLAG_*.
    u32 flags;
    /// @brief Date and time of the save from the clock of the console, read by the arm7 part. Without
    ///        RTS_TIME_VALID, the save has no date.
    u32 saveDate;
    u32 saveTime;
} rts_state_header_t;

/// @brief Date and time as the arm7 part reads them from the clock, in binary: the date is year (0-99, from 2000) |
///        month (1-12) << 8 | day (1-31) << 16, the time is hour (0-23) | minute << 8 | second << 16 | RTS_TIME_VALID.
#define RTS_TIME_VALID                  (1u << 31)

/// @brief Banked registers of a cpu at the time of the save. The order is the one of rts_saveBankedRegisters and
///        rts_resume (savestates/resident/saveStateAsm.s), and of the same functions of the arm7 part.
typedef struct
{
    u32 irqSpsr;
    u32 sysSp, sysLr;
    u32 svcSp, svcLr, svcSpsr;
    u32 abtSp, abtLr, abtSpsr;
    u32 undSp, undLr, undSpsr;
    u32 fiqR8, fiqR9, fiqR10, fiqR11, fiqR12, fiqSp, fiqLr, fiqSpsr;
    /// @brief The stack pointer of irq mode in the hook, pointing at the registers that the hook pushed.
    u32 irqSp;
} rts_cpu_t;

/// @brief Size of each FIFO between the processors, in words.
#define RTS_FIFO_WORDS                  16

/// @brief Number of hardware registers in the table of savestates/resident/saveState.c.
#define RTS_IO_REG_COUNT                59

/// @brief The registers section of the arm9 side.
typedef struct
{
    rts_cpu_t cpu;
    /// @brief Values of the hardware registers, in the order of the table in saveState.c.
    u32 io[RTS_IO_REG_COUNT];
    u8 vramCnt[RTS_VRAM_BANK_COUNT];
    u8 wramCnt;
    /// @brief EXMEMCNT as the game had it, before the resident part took the DS card slot.
    u16 exmemCnt;
    /// @brief Bit n set: VRAM bank n (A = 0) was saved. Banks that the arm7 uses are not.
    u32 vramBanks;
    /// @brief Messages from the arm7 that were in the receive FIFO of the arm9 when both paused. The arm7 part sends them
    ///        again when the game continues, after a save or a load.
    u32 fifoToArm9Count;
    u32 fifoToArm9[RTS_FIFO_WORDS];
    /// @brief GXSTAT, for its geometry command FIFO interrupt mode (bits 30-31), the only part a load restores.
    u32 gxStat;
} rts_state_regs_t;

/// @brief The registers section of the arm7 side.
typedef struct
{
    /// @brief Banked registers of the arm7 in its vblank interrupt. irqSp points at the registers that rts7_entry
    ///        pushed.
    rts_cpu_t cpu;
    /// @brief SOUNDxCNT of the 16 channels. Only the control registers of sound can be read: the sample addresses,
    ///        timers and positions cannot, so a loaded state starts the channels again from their start.
    u32 soundCnt[16];
    u32 ie;
    u32 ime;
    u16 soundMasterCnt;
    u16 soundBias;
    u8 captureCnt[2];
    u16 powCnt2;
    u16 ipcSync;
    u16 ipcFifoCnt;
    /// @brief Messages from the arm9 that were in the receive FIFO of the arm7 when both paused. The arm9 sends them
    ///        again when the game continues, after a save or a load.
    u32 fifoToArm7Count;
    u32 fifoToArm7[RTS_FIFO_WORDS];
    /// @brief Timers 0-3 (counter and control), restarted by a load.
    u16 timerCounter[4];
    u16 timerControl[4];
} rts_arm7_regs_t;

/// @brief Commands from the arm9 to the arm7 part (rts_resident_t::command). The arm9 sets one and waits for the
///        status (rts_resident_t::status) that it expects.
#define RTS_ARM7_CMD_NONE               0
#define RTS_ARM7_CMD_PAUSE              1 // stay in the vblank interrupt and wait (status PAUSED)
#define RTS_ARM7_CMD_WRITE              2 // write the arm7 sections; the arm9 gave the DS card slot (status DONE)
#define RTS_ARM7_CMD_READ               3 // read the arm7 sections into its memory (status DONE)
#define RTS_ARM7_CMD_RESUME             4 // continue the game where it paused (status IDLE)
#define RTS_ARM7_CMD_RESUME_LOADED      5 // continue the game from the loaded state (status IDLE)

#define RTS_ARM7_STATUS_IDLE            0
#define RTS_ARM7_STATUS_PAUSED          1
#define RTS_ARM7_STATUS_DONE            2
#define RTS_ARM7_STATUS_FAILED          3

/// @brief Requests of the menu (rts_resident_t::menuRequest), done by the resident part once the menu has closed.
#define RTS_MENU_REQUEST_NONE           0
#define RTS_MENU_REQUEST_SAVE           1
#define RTS_MENU_REQUEST_LOAD           2

/// @brief Pages of the menu (rts_resident_t::menuPage).
#define RTS_MENU_PAGE_STATES            0
#define RTS_MENU_PAGE_CHEATS            1

/// @brief The cheat list always starts with the marker cheat. Its last instruction is a C2 opcode (execute the code that
///        follows, here 8 bytes of ARM code), which the arm7 cheat engine of Pico Loader runs on every arm7 vblank.
///        The code is first "bx lr"; the installer replaces it with "ldr pc, [pc, #-4]" and the address of the arm7
///        part of the save states. The marker stays in the cheat list while the other cheats are paused, so the arm7
///        part also runs then.
#define RTS_MARKER_C2_OPCODE            0xC2000000
#define RTS_MARKER_C2_LENGTH            8
#define RTS_ARM_BX_LR                   0xE12FFF1E
#define RTS_ARM_NOP                     0xE1A00000
#define RTS_ARM_LDR_PC_NEXT_WORD        0xE51FF004
/// @brief Number of cheats while the cheats are paused (menu, save or load): only the marker.
#define RTS_PAUSED_CHEATS               1

/// @brief The file where the menu keeps the VRAM bank that it borrows to draw on (see savestates/menu/canvas.c).
#define RTS_MENU_DIRECTORY              "/_pico/ingamemenu"
#define RTS_MENU_SWAP_PATH              RTS_MENU_DIRECTORY "/vram.bin"
#define RTS_MENU_SWAP_SIZE              0x20000 // VRAM bank C

/// @brief The screens that a save or load shows, prepared by the parasite with the colors of the theme (see
///        savestates/parasite/screens.cpp): a header sector (rts_screens_header_t), then RTS_SCREEN_COUNT images of
///        256x192 pixels of 15-bit color with bit 15 set, row by row, of RTS_SCREEN_SECTORS sectors each.
#define RTS_MENU_SCREENS_PATH           RTS_MENU_DIRECTORY "/screens.bin"
#define RTS_SCREEN_SAVING               0
#define RTS_SCREEN_LOADING              1
#define RTS_SCREEN_SAVED                2
#define RTS_SCREEN_SAVED_PARTLY         3 // without the arm7 side
#define RTS_SCREEN_LOADED               4
#define RTS_SCREEN_LOADED_PARTLY        5
#define RTS_SCREEN_NOT_SAVED            6 // the 3D hardware was never idle
#define RTS_SCREEN_SAVE_FAILED          7
#define RTS_SCREEN_LOAD_FAILED          8 // nothing changed
#define RTS_SCREEN_LOAD_BROKEN          9 // reading failed after the memory of the game was overwritten
#define RTS_SCREEN_COUNT                10
#define RTS_SCREEN_SECTORS              (256 * 192 * 2 / 512)
#define RTS_SCREENS_SECTORS             (1 + RTS_SCREEN_COUNT * RTS_SCREEN_SECTORS)
#define RTS_SCREENS_MAGIC               0x4E524353 // "SCRN"
#define RTS_SCREENS_VERSION             1
#define RTS_MENU_MAX_FILE_RUNS          4

/// @brief Colors of the menu (rts_resident_t::menuColors), from the theme of Pico Launcher: 15-bit, with bit 15 set
///        when the parasite could compute them.
#define RTS_MENU_COLOR_BACKGROUND       0
#define RTS_MENU_COLOR_CARD             1
#define RTS_MENU_COLOR_SELECTED         2
#define RTS_MENU_COLOR_ON_SELECTED      3
#define RTS_MENU_COLOR_PRIMARY          4
#define RTS_MENU_COLOR_ON_PRIMARY       5
#define RTS_MENU_COLOR_TEXT             6
#define RTS_MENU_COLOR_TEXT_VARIANT     7
#define RTS_MENU_COLOR_OUTLINE          8
#define RTS_MENU_COLOR_ACCENT           9
#define RTS_MENU_COLOR_ON_ACCENT        10
#define RTS_MENU_COLOR_SCRIM            11
#define RTS_MENU_COLOR_COUNT            12

/// @brief A run of consecutive sd card sectors, the same as cheat_menu_sector_run_t.
typedef struct
{
    u32 sector;
    u32 count;
} rts_sector_run_t;

/// @brief The part of the header of the resident part (cheat_menu_resident_t::saveStates) for the save states. The
///        arm9 and the arm7 part exchange commands and data through it. The arm9 accesses the words that the arm7
///        writes with the data cache cleaned and invalidated; the arm7 has no cache. The blocks that the processors
///        write are in cache lines of their own (the struct is aligned to cache lines).
typedef struct __attribute__((aligned(32)))
{
    /// @brief The sectors of the state file, or 0 runs if the file could not be prepared (set by the parasite).
    u32 stateRunCount;
    rts_sector_run_t stateRuns[RTS_STATE_MAX_FILE_RUNS];
    /// @brief RTS_ARM7_CMD_* (written by the arm9) and RTS_ARM7_STATUS_* (written by the arm7).
    volatile u32 command;
    volatile u32 status;
    /// @brief Offset of the arm7 part (rts_arm7_header_t) from the start of the resident part, or 0 (set by the
    ///        parasite).
    u32 arm7Offset;
    /// @brief Counts the arm7 vblanks in which the arm7 part ran, so that the arm9 can tell whether it runs at all.
    volatile u32 arm7Ticks;
    u32 padding0[3];
    /// @brief Messages to the arm7 that the arm9 sends when the game continues: after a WRITE, those that the arm7 part
    ///        took out of its receive FIFO; after a READ, those of the state (written by the arm7).
    volatile u32 arm7FifoCount;
    volatile u32 arm7Fifo[RTS_FIFO_WORDS];
    /// @brief The date and time when the arm7 part last paused (see rts_state_header_t::saveDate), or 0 if it could not
    ///        read the clock (written by the arm7).
    volatile u32 date;
    volatile u32 time;
    u32 padding1[5];
    /// @brief Messages to the arm9 that the arm7 part sends when it continues (written by the arm9).
    volatile u32 arm9FifoCount;
    volatile u32 arm9Fifo[RTS_FIFO_WORDS];
    u32 padding2[7];
    /// @brief First sector of the slot that the arm7 part writes or reads (written by the arm9 before the command).
    volatile u32 slotSector;
    /// @brief The selected slot (0-based), which the save and load combinations use. The menu changes it.
    u32 slot;
    /// @brief RTS_MENU_REQUEST_*, set by the menu when it closes.
    u32 menuRequest;
    /// @brief RTS_MENU_PAGE_*, the page of the menu that was open last.
    u32 menuPage;
    /// @brief Whether the arm7 side is paused while the menu is open (set by the resident part).
    u32 menuArm7Paused;
    u32 padding3[3];
    /// @brief The sectors of the screens of a save or load, or 0 runs if there are none (set by the parasite).
    u32 screensRunCount;
    rts_sector_run_t screensRuns[RTS_MENU_MAX_FILE_RUNS];
    /// @brief The sectors of the VRAM file of the menu, or 0 runs if there is none (set by the parasite).
    u32 swapRunCount;
    rts_sector_run_t swapRuns[RTS_MENU_MAX_FILE_RUNS];
    /// @brief The colors of the menu, RTS_MENU_COLOR_* (set by the parasite).
    u16 menuColors[RTS_MENU_COLOR_COUNT];
} rts_resident_t;

/// @brief Header at the start of the arm7 part of the save states (resident7), a position-independent blob in the
///        cheat list after the DLDI driver of the resident part.
typedef struct
{
    /// @brief Offset of rts7_entry (ARM) from the start of the blob (read-only).
    u32 entryOffset;
    /// @brief Size of the blob in memory, including its zero-initialized data (read-only).
    u32 totalSize;
    /// @brief The resident part, at the address the game uses (set by the installer).
    void* resident;
} rts_arm7_header_t;
