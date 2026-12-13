// The canvas of the in-game menu, part of the Save States page module (included by statesPage.c).
//
// The interface of the menu (ui.c) is drawn into a direct-color bitmap on BG3 of the sub engine, in VRAM bank C:
// 256x192 pixels of 15-bit color, with bit 15 set for the pixels that are shown. The bank is 128 KB; the 32 KB after
// the visible bitmap hold the thumbnails of the slots (CANVAS_THUMBNAILS).
//
// Bank C belongs to the game, so it is saved to RTS_MENU_SWAP_PATH when the menu opens and read back when it closes. A
// bank of the arm7 is only borrowed while the arm7 is paused. If the main engine uses the bank, the top screen would
// show wrong graphics meanwhile, so it is dark then; otherwise it is dimmed. Everything that is changed is restored,
// except the rotation/scaling parameters of BG3 of the sub engine, which cannot be read: they stay at the identity,
// which games set for a bitmap that is not rotated or scaled. Without the canvas, the menu keeps the look of Pico
// Cheat Menu.

#define REG_VRAMCNT_C           (*(vu8*)0x04000242)
#define REG_VRAMCNT_H           (*(vu8*)0x04000248)
#define REG_BG3CNT_SUB          (*(vu16*)0x0400100E)
#define REG_BG3PA_SUB           (*(vu16*)0x04001030)
#define REG_BG3PB_SUB           (*(vu16*)0x04001032)
#define REG_BG3PC_SUB           (*(vu16*)0x04001034)
#define REG_BG3PD_SUB           (*(vu16*)0x04001036)
#define REG_BG3X_SUB            (*(vu32*)0x04001038)
#define REG_BG3Y_SUB            (*(vu32*)0x0400103C)
#define REG_MASTER_BRIGHT_MAIN  (*(vu16*)0x0400006C)

#define VRAM_LCDC_C             ((vu16*)0x06840000)
#define CANVAS                  ((vu16*)0x06200000) // bank C mapped to the sub engine BG
#define CANVAS_WIDTH            256
#define CANVAS_HEIGHT           192
#define CANVAS_THUMBNAILS       (CANVAS + CANVAS_WIDTH * CANVAS_HEIGHT) // RTS_STATE_SLOTS thumbnails of 64x48
#define VRAMCNT_C_SUB_BG        (VRAMCNT_ENABLE | 4)
#define VRAMCNT_H_SUB_BG        (VRAMCNT_ENABLE | 1)
_Static_assert(RTS_STATE_SLOTS * RTS_THUMBNAIL_SIZE <= RTS_MENU_SWAP_SIZE - CANVAS_WIDTH * CANVAS_HEIGHT * 2,
    "The thumbnails must fit after the visible bitmap");

// 256x256 direct-color bitmap at the start of the sub engine BG VRAM (priority 3).
#define BG3CNT_BITMAP           ((1 << 14) | (1 << 7) | (1 << 2) | 3)
#define DISPCNT_MODE_3          3 // BG0-2 text, BG3 extended (bitmap)
#define DISPCNT_BG3             (1 << 11)
#define DISPCNT_OBJ             (1 << 12)
#define BRIGHT_DARKER           (2 << 14)
#define TOP_DIMMED              (BRIGHT_DARKER | 10)
#define TOP_DARK                (BRIGHT_DARKER | 16)
#define SWAP_SECTORS            (RTS_MENU_SWAP_SIZE / SECTOR_SIZE)
#define RESTORE_VRAM_ATTEMPTS   8

static bool sCanvas;
static u8 sSavedVramCntC;
static u8 sSavedVramCntH;
static u16 sSavedBg3Cnt;
static u16 sSavedMainBright;

static bool transferSwap(bool write)
{
    const rts_resident_t* saveStates = &sResident->saveStates;
    return rts_transferRuns(sResident->dldiDriver, saveStates->swapRuns, saveStates->swapRunCount, 0, SWAP_SECTORS,
        (void*)VRAM_LCDC_C, write);
}

/// @brief Called while the menu sets up the sub engine, with its display off: borrows bank C for the canvas.
static void canvas_begin(void)
{
    sCanvas = false;
    const rts_resident_t* saveStates = &sResident->saveStates;
    if (saveStates->swapRunCount == 0)
        return;
    u8 vramCntC = REG_VRAMCNT_C;
    bool enabled = vramCntC & VRAMCNT_ENABLE;
    u32 use = vramCntC & 7;
    if (enabled && use == 2 && !saveStates->menuArm7Paused)
        return;
    sSavedVramCntC = vramCntC;
    sSavedVramCntH = REG_VRAMCNT_H;
    sSavedBg3Cnt = REG_BG3CNT_SUB;
    sSavedMainBright = REG_MASTER_BRIGHT_MAIN;

    // The bank of the game goes to the sd card.
    REG_VRAMCNT_C = VRAMCNT_LCDC;
    if (!transferSwap(true))
    {
        REG_VRAMCNT_C = vramCntC;
        return;
    }
    // Bank H mapped to the sub engine BG would overlap with bank C.
    if ((sSavedVramCntH & 0x87) == VRAMCNT_H_SUB_BG)
        REG_VRAMCNT_H = VRAMCNT_LCDC;
    REG_VRAMCNT_C = VRAMCNT_C_SUB_BG;
    REG_BG3CNT_SUB = BG3CNT_BITMAP;
    REG_BG3PA_SUB = 0x100;
    REG_BG3PB_SUB = 0;
    REG_BG3PC_SUB = 0;
    REG_BG3PD_SUB = 0x100;
    REG_BG3X_SUB = 0;
    REG_BG3Y_SUB = 0;
    // The main engine shows wrong graphics while it lacks its BG (1) or texture (3) bank.
    bool mainBank = enabled && (use == 1 || use == 3);
    REG_MASTER_BRIGHT_MAIN = mainBank ? TOP_DARK : TOP_DIMMED;
    sCanvas = true;
}

/// @brief Called while the menu restores the sub engine, with its display off: gives bank C back to the game.
static void canvas_end(void)
{
    if (!sCanvas)
        return;
    REG_VRAMCNT_C = VRAMCNT_LCDC;
    for (u32 i = 0; i < RESTORE_VRAM_ATTEMPTS && !transferSwap(false); i++);
    REG_VRAMCNT_C = sSavedVramCntC;
    REG_VRAMCNT_H = sSavedVramCntH;
    REG_BG3CNT_SUB = sSavedBg3Cnt;
    REG_MASTER_BRIGHT_MAIN = sSavedMainBright;
    sCanvas = false;
}

/// @brief The DISPCNT of the sub engine for the menu: with the canvas, BG3 instead of the sprites of the menu.
static u32 canvas_getDispcnt(u32 dispcnt)
{
    return sCanvas ? (dispcnt & ~DISPCNT_OBJ) | DISPCNT_MODE_3 | DISPCNT_BG3 : dispcnt;
}
