// Save states of DSInGameMenu: the arm7 part.
//
// The arm7 memory cannot be read or written by the arm9, so the arm7 saves and loads its part of a state itself. This
// blob is in the cheat list after the DLDI driver of the resident part. The C2 code at the end of the marker cheat
// calls rts7_entry (entry.s) on every arm7 vblank, from the arm7 cheat engine of Pico Loader. rts7_tick returns at
// once, unless the arm9 asks for a pause through rts_resident_t::command. Then the arm7 stays in its vblank interrupt,
// with the sound muted, so that the game's arm7 code is paused with the arm9, and does what the arm9 asks:
//   - WRITE: with the DS card slot given by the arm9, writes its registers section (banked cpu registers of this
//     interrupt and the readable sound, timer and interrupt registers) and its WRAM to the slot, with the DLDI driver;
//   - READ: reads them back. Its WRAM, with the game's arm7 code and stacks, is then the one of the state;
//   - RESUME: returns from the interrupt, the game continues;
//   - RESUME_LOADED: restores the registers of the state and returns from the interrupt of the save (rts7_resume).
// When it pauses, it also reads the date and time from the clock, for the save or for the menu.

#include <nds/ndstypes.h>
#include "CheatMenuDefinitions.h"
#include "../common/stateFile.h"

#define REG_SOUNDXCNT(n)        (*(vu32*)(0x04000400 + (n) * 16))
#define REG_SOUNDCNT            (*(vu16*)0x04000500)
#define REG_SOUNDBIAS           (*(vu16*)0x04000504)
#define REG_SNDCAPCNT(n)        (*(vu8*)(0x04000508 + (n)))
#define REG_POWCNT2             (*(vu16*)0x04000304)
#define REG_IPCSYNC             (*(vu16*)0x04000180)
#define REG_IPCFIFOCNT          (*(vu16*)0x04000184)
#define REG_IME                 (*(vu32*)0x04000208)
#define REG_IE                  (*(vu32*)0x04000210)
#define REG_IF                  (*(vu32*)0x04000214)
#define REG_TMCNT_L(n)          (*(vu16*)(0x04000100 + (n) * 4))
#define REG_TMCNT_H(n)          (*(vu16*)(0x04000102 + (n) * 4))
#define IRQ_TIMERS              (0xF << 3)

// The clock of the console (RTC), a serial device behind REG_RTCCNT.
#define REG_RTCCNT              (*(vu8*)0x04000138)
#define RTC_SIO                 (1 << 0)
#define RTC_SCK                 (1 << 1)
#define RTC_CS                  (1 << 2)
#define RTC_SIO_OUT             (1 << 4)
#define RTC_SCK_OUT             (1 << 5)
#define RTC_CS_OUT              (1 << 6)
#define RTC_READ_DATE_TIME      0x65 // 7 bytes in BCD: year, month, day, day of the week, hour, minute, second

#define REG_IPCFIFOSEND         (*(vu32*)0x04000188)
#define REG_IPCFIFORECV         (*(vu32*)0x04100000)
#define IPCFIFOCNT_SEND_FULL    (1 << 1)
#define IPCFIFOCNT_SEND_CLEAR   (1 << 3)
#define IPCFIFOCNT_RECV_EMPTY   (1 << 8)
#define SOUNDCNT_VOLUME_MASK    0x7F

_Static_assert(sizeof(rts_arm7_header_t) == 12, "entry.s must match rts_arm7_header_t");
_Static_assert(sizeof(rts_arm7_regs_t) <= RTS_SECTOR_SIZE, "The arm7 registers must fit in a sector");

// Defined in entry.s. Hidden visibility makes the compiler use pc-relative instead of GOT-based access.
extern rts_arm7_header_t rts7_header __attribute__((visibility("hidden")));
extern u32 rts7_irqSp __attribute__((visibility("hidden")));
void rts7_saveBankedRegisters(rts_cpu_t* cpu) __attribute__((visibility("hidden")));
void rts7_resume(const rts_cpu_t* cpu, u32 irqSp) __attribute__((visibility("hidden"), noreturn));

void rts7_tick(void);

/// @brief The arm7 registers section: of this interrupt when saving, of the state after a READ.
static union
{
    rts_arm7_regs_t regs;
    u32 words[RTS_SECTOR_SIZE / 4];
} sRegs;

/// @brief SOUNDCNT of the game when the arm7 paused. While paused, the master volume is 0: nobody updates the channels,
///        so they would repeat the end of their buffers until the game continues.
static u16 sSoundMasterCnt;

static void muteSound(void)
{
    sSoundMasterCnt = REG_SOUNDCNT;
    REG_SOUNDCNT = sSoundMasterCnt & ~SOUNDCNT_VOLUME_MASK;
}

static void unmuteSound(void)
{
    REG_SOUNDCNT = sSoundMasterCnt;
}

static bool stateTransfer(const cheat_menu_resident_t* resident, u32 sector, u32 count, void* buffer, bool write)
{
    // In the slot that the arm9 set before the command.
    return rts_transferSectors(resident->dldiDriver, &resident->saveStates, resident->saveStates.slotSector + sector,
        count, buffer, write);
}

static void readRegisters(rts_arm7_regs_t* regs)
{
    for (u32 i = 0; i < 16; i++)
        regs->soundCnt[i] = REG_SOUNDXCNT(i);
    regs->ie = REG_IE;
    regs->ime = REG_IME;
    regs->soundMasterCnt = sSoundMasterCnt; // the one of the game, not the muted one
    regs->soundBias = REG_SOUNDBIAS;
    regs->captureCnt[0] = REG_SNDCAPCNT(0);
    regs->captureCnt[1] = REG_SNDCAPCNT(1);
    regs->powCnt2 = REG_POWCNT2;
    regs->ipcSync = REG_IPCSYNC;
    regs->ipcFifoCnt = REG_IPCFIFOCNT;
    for (u32 i = 0; i < 4; i++)
    {
        regs->timerCounter[i] = REG_TMCNT_L(i);
        regs->timerControl[i] = REG_TMCNT_H(i);
    }
}

/// @brief Restarts the timers of a loaded state, like restoreTimers in saveState.c: each one from its saved counter,
///        then with 0 as the reload value, which cannot be read (the SDK tick uses 0, and the SDK alarm handler sets its
///        timer again on every alarm). Interrupts of the timers of the game before the load are dropped.
static void restoreTimers(const rts_arm7_regs_t* regs)
{
    REG_IF = IRQ_TIMERS;
    for (u32 i = 0; i < 4; i++)
    {
        REG_TMCNT_H(i) = 0;
        REG_TMCNT_L(i) = regs->timerCounter[i];
        REG_TMCNT_H(i) = regs->timerControl[i];
        REG_TMCNT_L(i) = 0;
    }
}

/// @brief Restores the registers of a loaded state. The channels and the sound captures are stopped first, so that each
///        one that was running starts again from the start of its buffer. The sound captures run continuously (a game
///        may use them for effects, played back by other channels), so they start again together with the channels;
///        their buffers were set up by the game and stay as they are.
static void writeRegisters(const rts_arm7_regs_t* regs)
{
    for (u32 i = 0; i < 16; i++)
        REG_SOUNDXCNT(i) = 0;
    REG_SNDCAPCNT(0) = 0;
    REG_SNDCAPCNT(1) = 0;
    REG_SOUNDCNT = regs->soundMasterCnt;
    REG_SOUNDBIAS = regs->soundBias;
    for (u32 i = 0; i < 16; i++)
        REG_SOUNDXCNT(i) = regs->soundCnt[i];
    REG_SNDCAPCNT(0) = regs->captureCnt[0];
    REG_SNDCAPCNT(1) = regs->captureCnt[1];
    REG_POWCNT2 = regs->powCnt2;
    REG_IPCSYNC = regs->ipcSync & 0x4F00;
    // The messages that the arm7 sent before the load are not part of the state.
    REG_IPCFIFOCNT = (regs->ipcFifoCnt & 0x8404) | IPCFIFOCNT_SEND_CLEAR;
    REG_IE = regs->ie;
    REG_IME = regs->ime;
    restoreTimers(regs);
}

/// @brief Takes the messages from the arm9 out of the receive FIFO, into the registers section of the save.
static void takeReceivedMessages(rts_arm7_regs_t* regs)
{
    regs->fifoToArm7Count = 0;
    while (!(REG_IPCFIFOCNT & IPCFIFOCNT_RECV_EMPTY) && regs->fifoToArm7Count < RTS_FIFO_WORDS)
        regs->fifoToArm7[regs->fifoToArm7Count++] = REG_IPCFIFORECV;
}

/// @brief Tells the arm9 which messages it sends to the arm7 when the game continues.
static void publishMessagesToArm7(cheat_menu_resident_t* resident, const rts_arm7_regs_t* regs)
{
    u32 count = regs->fifoToArm7Count <= RTS_FIFO_WORDS ? regs->fifoToArm7Count : 0;
    for (u32 i = 0; i < count; i++)
        resident->saveStates.arm7Fifo[i] = regs->fifoToArm7[i];
    resident->saveStates.arm7FifoCount = count;
}

/// @brief Sends the messages that the arm9 had received to the arm9 again (rts_resident_t::arm9Fifo).
static void sendMessagesToArm9(const cheat_menu_resident_t* resident)
{
    u32 count = resident->saveStates.arm9FifoCount <= RTS_FIFO_WORDS ? resident->saveStates.arm9FifoCount : 0;
    for (u32 i = 0; i < count; i++)
    {
        while (REG_IPCFIFOCNT & IPCFIFOCNT_SEND_FULL);
        REG_IPCFIFOSEND = resident->saveStates.arm9Fifo[i];
    }
}

// ---- Clock ----

static void rtcDelay(void)
{
    for (vu32 i = 0; i < 16; i++);
}

/// @brief One clock pulse with chip select high, writing \p bit if \p write. Returns the data bit after the pulse.
static u32 rtcClock(u32 bit, bool write)
{
    u32 data = write ? RTC_SIO_OUT | (bit & 1) : 0;
    REG_RTCCNT = RTC_CS_OUT | RTC_CS | RTC_SCK_OUT | data;
    rtcDelay();
    REG_RTCCNT = RTC_CS_OUT | RTC_CS | RTC_SCK_OUT | RTC_SCK | data;
    rtcDelay();
    return REG_RTCCNT & RTC_SIO;
}

static u32 fromBcd(u32 value)
{
    return (value & 0xF) + (value >> 4) * 10;
}

/// @brief Reads the date and time from the clock into rts_resident_t::date and time. The game may be in the middle of
///        an access to the clock while it is paused: then chip select is high, and the clock is not read (no date).
///        Otherwise the register is left as the game had it.
static void readClock(cheat_menu_resident_t* resident)
{
    resident->saveStates.time = 0;
    u8 saved = REG_RTCCNT;
    if (saved & RTC_CS)
        return;
    REG_RTCCNT = RTC_CS_OUT | RTC_SCK_OUT | RTC_SCK;
    rtcDelay();
    REG_RTCCNT = RTC_CS_OUT | RTC_CS | RTC_SCK_OUT | RTC_SCK;
    rtcDelay();
    // The command is sent with the highest bit first, the data comes with the lowest bit first.
    for (int bit = 7; bit >= 0; bit--)
        rtcClock(RTC_READ_DATE_TIME >> bit, true);
    u8 data[7];
    for (u32 i = 0; i < 7; i++)
    {
        u32 value = 0;
        for (u32 bit = 0; bit < 8; bit++)
            value |= rtcClock(0, false) << bit;
        data[i] = value;
    }
    REG_RTCCNT = RTC_CS_OUT | RTC_SCK_OUT | RTC_SCK;
    rtcDelay();
    REG_RTCCNT = saved;

    u32 year = fromBcd(data[0]);
    u32 month = fromBcd(data[1] & 0x1F);
    u32 day = fromBcd(data[2] & 0x3F);
    // Bit 6 of the hour is set in the afternoon, also in 24-hour mode.
    u32 hour = fromBcd(data[4] & 0x3F);
    if ((data[4] & 0x40) && hour < 12)
        hour += 12;
    u32 minute = fromBcd(data[5] & 0x7F);
    u32 second = fromBcd(data[6] & 0x7F);
    if (year > 99 || month < 1 || month > 12 || day < 1 || day > 31 || hour > 23 || minute > 59 || second > 59)
        return;
    resident->saveStates.date = year | (month << 8) | (day << 16);
    resident->saveStates.time = hour | (minute << 8) | (second << 16) | RTS_TIME_VALID;
}

static void waitWhileCommand(const cheat_menu_resident_t* resident, u32 command)
{
    while (resident->saveStates.command == command);
}

/// @brief Called by rts7_entry on every arm7 vblank.
void rts7_tick(void)
{
    cheat_menu_resident_t* resident = (cheat_menu_resident_t*)rts7_header.resident;
    if (!resident)
        return;
    resident->saveStates.arm7Ticks++;
    if (resident->saveStates.command != RTS_ARM7_CMD_PAUSE)
        return;

    // The context of this interrupt is the one that a save stores.
    rts7_saveBankedRegisters(&sRegs.regs.cpu);
    sRegs.regs.cpu.irqSp = rts7_irqSp;
    muteSound();
    // The date of a save, or the current date for the menu.
    readClock(resident);
    bool loaded = false;
    resident->saveStates.arm7FifoCount = 0;
    resident->saveStates.status = RTS_ARM7_STATUS_PAUSED;
    while (true)
    {
        u32 command = resident->saveStates.command;
        if (command == RTS_ARM7_CMD_WRITE)
        {
            readRegisters(&sRegs.regs);
            // The save is decided now: the messages that the arm9 sent are part of the state, and the arm9 sends them
            // again when the game continues.
            takeReceivedMessages(&sRegs.regs);
            publishMessagesToArm7(resident, &sRegs.regs);
            bool ok = stateTransfer(resident, RTS_SECTION_ARM7_WRAM, RTS_ARM7_WRAM_SIZE / RTS_SECTOR_SIZE,
                    (void*)RTS_ARM7_WRAM_ADDRESS, true) &&
                stateTransfer(resident, RTS_SECTION_ARM7_REGS, 1, sRegs.words, true);
            resident->saveStates.status = ok ? RTS_ARM7_STATUS_DONE : RTS_ARM7_STATUS_FAILED;
            waitWhileCommand(resident, command);
        }
        else if (command == RTS_ARM7_CMD_READ)
        {
            // This code and its stack are in main memory, which the arm9 restores except for the cheat list.
            loaded = stateTransfer(resident, RTS_SECTION_ARM7_REGS, 1, sRegs.words, false) &&
                stateTransfer(resident, RTS_SECTION_ARM7_WRAM, RTS_ARM7_WRAM_SIZE / RTS_SECTOR_SIZE,
                    (void*)RTS_ARM7_WRAM_ADDRESS, false);
            if (loaded)
                publishMessagesToArm7(resident, &sRegs.regs);
            resident->saveStates.status = loaded ? RTS_ARM7_STATUS_DONE : RTS_ARM7_STATUS_FAILED;
            waitWhileCommand(resident, command);
        }
        else if (command == RTS_ARM7_CMD_RESUME_LOADED && loaded)
        {
            // writeRegisters clears the send FIFO: then the messages of the state go out.
            writeRegisters(&sRegs.regs);
            sendMessagesToArm9(resident);
            resident->saveStates.status = RTS_ARM7_STATUS_IDLE;
            rts7_resume(&sRegs.regs.cpu, sRegs.regs.cpu.irqSp);
        }
        else if (command == RTS_ARM7_CMD_RESUME || command == RTS_ARM7_CMD_RESUME_LOADED)
        {
            sendMessagesToArm9(resident);
            unmuteSound();
            resident->saveStates.status = RTS_ARM7_STATUS_IDLE;
            return;
        }
        else if (command == RTS_ARM7_CMD_NONE)
        {
            unmuteSound();
            resident->saveStates.status = RTS_ARM7_STATUS_IDLE;
            return;
        }
    }
}
