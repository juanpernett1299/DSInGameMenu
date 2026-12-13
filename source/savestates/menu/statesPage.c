// Save states of DSInGameMenu: the Save States page of the in-game menu. This file is included at the end of
// menu/cheatMenu.c (see statesPage.h).
//
// The page lists the slots of the state file of the game. L and R switch between the Save States page and the cheats.
// Left and Right choose between saving and loading, and A does it for the selected slot after a second A to confirm
// (when it overwrites a slot or loads one). The menu cannot do it itself, since its image takes the place of the
// game's code: it closes and the resident part does it (rts_resident_t::menuRequest). The selected slot is also the one
// of the save and load combinations.
//
// Each slot shows the date of its save (from the clock, read by the arm7 part) and its number. Below the slots, a
// panel shows the selected slot: on the left its thumbnail, on the right the full date, how long ago it was saved and
// the number of the save, or why it cannot be loaded. The thumbnail is shown twice as large: a 64x64 bitmap sprite (of
// which the thumbnail fills the first 48 rows) after the tiles in VRAM bank I, with rotation/scaling parameters 0,
// which are in attribute 3 of the first four sprites.

#include "../common/stateFile.h"
#include "canvas.c"

#define REG_SCFG_ROM            (*(vu16*)0x04004000)
// The game code in the copy of the cartridge header that the SDK keeps in main memory in DS mode.
#define ROM_HEADER_GAME_CODE    (*(vu32*)0x023FFE0C)

#define OBJ_AFFINE              (1 << 8)  // attribute 0: rotation/scaling
#define OBJ_DOUBLE_SIZE         (1 << 9)  // attribute 0: twice the area, for the scaled sprite
#define OBJ_BITMAP              (3 << 10) // attribute 0: bitmap sprite
#define OBJ_SIZE_64             (3 << 14) // attribute 1 size of a 64x64 square sprite
#define OBJ_BITMAP_OPAQUE       (15 << 12) // attribute 2 alpha of a bitmap sprite

// The bitmap of the thumbnail follows the tiles of the menu, at a multiple of 128 bytes.
#define THUMBNAIL_VRAM_OFFSET   0x1000
#define THUMBNAIL_TILE          (THUMBNAIL_VRAM_OFFSET / 128)
#define THUMBNAIL_BITMAP_SIZE   (64 * 64 * 2)
#define THUMBNAIL_X             8
#define THUMBNAIL_Y             64
#define THUMBNAIL_SCALE         0x80 // 1/2 in 8.8 fixed point: the bitmap is shown twice as large
_Static_assert(TILE_VRAM_SIZE <= THUMBNAIL_VRAM_OFFSET, "The thumbnail must follow the tiles");
_Static_assert(THUMBNAIL_VRAM_OFFSET + THUMBNAIL_BITMAP_SIZE == STATES_PAGE_SAVED_VRAM_SIZE,
    "The menu must save the VRAM of the thumbnail");
_Static_assert(RTS_SECTOR_SIZE == SECTOR_SIZE, "The state file has the sectors of the menu file");

// The panel of the selected slot: text rows next to the thumbnail, and "No preview" in its place when there is none.
#define PANEL_FIRST_ROW         8
#define PANEL_LAST_ROW          13
#define PANEL_COLUMN            18
#define PANEL_WIDTH             (TEXT_COLUMNS - PANEL_COLUMN)
#define NO_PREVIEW_ROW          13
#define NO_PREVIEW_COLUMN       4

typedef struct
{
    bool used;      // holds a complete state of this game, which can be loaded
    bool old;       // holds a state of this game in another format, which cannot be loaded
    bool otherGame; // holds a state of another game
    bool thumbnail; // with a thumbnail
    u32 sequence;   // number of the save
    u32 date;       // date and time of the save (rts_state_header_t::saveDate), if time has RTS_TIME_VALID
    u32 time;
} slot_info_t;

static u32 sPage = RTS_MENU_PAGE_CHEATS; // until statesPage_open chooses the page
static slot_info_t sSlots[RTS_STATE_SLOTS];
static bool sStatesAvailable;
static u32 sNewestSlot;     // slot with the highest save number, or RTS_STATE_SLOTS if none
static bool sLoadAction;    // the action that A does: save (false) or load (true)
static bool sConfirming;    // A was pressed once, a second A does the action
static u32 sOtherCursor;    // position in the page that is not shown
static u32 sOtherTop;
static char sMessageBuffer[TEXT_COLUMNS + 1];
static u8 sSlotSector[SECTOR_SIZE] __attribute__((aligned(32)));
static u32 sNowDate;        // the date when the menu opened, read by the arm7 part, if sNowTime is valid
static u32 sNowTime;
static u32 sThumbnailSlot;  // slot whose thumbnail is in VRAM, or RTS_STATE_SLOTS if none
static bool sThumbnailShown;
static u16 sSavedAffine[4]; // attribute 3 of sprites 0-3 of the game
static bool sThumbnailLoaded[RTS_STATE_SLOTS]; // with the canvas: the thumbnails of the slots, in CANVAS_THUMBNAILS

// ---- Slots ----

static bool statesPage_isOpen(void)
{
    return sPage == RTS_MENU_PAGE_STATES;
}

// Reads a sector of the state file into sSlotSector. As in getBlockSector, the driver may copy with the cpu or with
// DMA.
static bool readStateSector(u32 sector)
{
    cheatmenu_cleanDataCache(sSlotSector, SECTOR_SIZE);
    bool read = rts_transferSectors(sResident->dldiDriver, &sResident->saveStates, sector, 1, sSlotSector, false);
    cheatmenu_cleanDataCache(sSlotSector, SECTOR_SIZE);
    cheatmenu_invalidateDataCache(sSlotSector, SECTOR_SIZE);
    return read;
}

// Reads the header of each slot, to show which slots hold a state of this game. Save states only work in DS mode, with
// a state file (see the resident part).
static void readSlots(void)
{
    sNewestSlot = RTS_STATE_SLOTS;
    sStatesAvailable = sResident->saveStates.stateRunCount != 0 && (REG_SCFG_ROM & 3) != 1;
    if (!sStatesAvailable)
        return;
    u32 newest = 0;
    for (u32 slot = 0; slot < RTS_STATE_SLOTS; slot++)
    {
        slot_info_t* info = &sSlots[slot];
        const rts_state_header_t* header = (const rts_state_header_t*)sSlotSector;
        bool valid = readStateSector(slot * RTS_STATE_SECTORS) && header->magic == RTS_STATE_MAGIC;
        bool sameGame = valid && header->gameCode == ROM_HEADER_GAME_CODE;
        info->used = sameGame && header->version == RTS_STATE_VERSION && header->sectors == RTS_STATE_SECTORS;
        info->old = sameGame && !info->used;
        info->otherGame = valid && !sameGame;
        info->time = info->used ? header->saveTime : 0;
        info->date = info->used ? header->saveDate : 0;
        info->thumbnail = info->used && (header->flags & RTS_STATE_FLAG_THUMBNAIL);
        info->sequence = info->used ? header->sequence : 0;
        if (info->used && info->sequence > newest)
        {
            newest = info->sequence;
            sNewestSlot = slot;
        }
    }
}

// Reads the thumbnail of a slot into the bitmap of the thumbnail sprite, if the slot has one.
static void loadThumbnail(u32 slot)
{
    sThumbnailSlot = slot;
    sThumbnailShown = false;
    if (!sStatesAvailable || slot >= RTS_STATE_SLOTS || !sSlots[slot].thumbnail)
        return;
    vu32* bitmap = (vu32*)((u32)VRAM_SUB_OBJ + THUMBNAIL_VRAM_OFFSET);
    for (u32 i = 0; i < RTS_THUMBNAIL_SIZE / SECTOR_SIZE; i++)
    {
        if (!readStateSector(slot * RTS_STATE_SECTORS + RTS_SECTION_THUMBNAIL + i))
            return;
        // The 64 pixel rows of the thumbnail are the rows of the 64x64 bitmap.
        copyWords(bitmap + i * (SECTOR_SIZE / 4), (const vu32*)sSlotSector, SECTOR_SIZE);
    }
    sThumbnailShown = true;
}

// ---- Text ----

// Formats a decimal number of up to 10 digits without division, unlike formatNumber of the menu (5 digits). Returns its
// length.
static u32 formatLongNumber(char* dst, u32 value)
{
    static const u32 sPowers[] = { 1000000000, 100000000, 10000000, 1000000, 100000, 10000, 1000, 100, 10, 1 };
    u32 length = 0;
    for (u32 i = 0; i < 10; i++)
    {
        u32 digit = 0;
        while (value >= sPowers[i])
        {
            value -= sPowers[i];
            digit++;
        }
        if (digit != 0 || length != 0 || i == 9)
            dst[length++] = '0' + digit;
    }
    dst[length] = 0;
    return length;
}

// Writes a number of two digits.
static void putTwoDigits(char* dst, u32 value)
{
    u32 tens = 0;
    while (value >= 10)
    {
        value -= 10;
        tens++;
    }
    dst[0] = '0' + tens;
    dst[1] = '0' + value;
}

// Days from 1 January 2000 to the given date (RTS_TIME_VALID format). Every fourth year from 2000 is a leap year, which
// is right until 2099.
static u32 getDayNumber(u32 date)
{
    static const u16 sMonthStart[12] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334 };
    u32 year = date & 0xFF;
    u32 month = (date >> 8) & 0xFF;
    u32 day = (date >> 16) & 0xFF;
    if (month < 1 || month > 12)
        month = 1;
    u32 days = year * 365 + ((year + 3) >> 2) + sMonthStart[month - 1] + day - 1;
    if (month > 2 && (year & 3) == 0)
        days++;
    return days;
}

static u32 getSeconds(u32 date, u32 time)
{
    return getDayNumber(date) * 86400 + (time & 0xFF) * 3600 + ((time >> 8) & 0xFF) * 60 + ((time >> 16) & 0xFF);
}

// "13/11 14:32" for the list, which leaves room for the number of the save; the panel shows the date with the year,
// the day of the week and the seconds: "Fri 13/11/2026" and "14:32:05".
static u32 formatShortDate(char* dst, u32 date, u32 time)
{
    putTwoDigits(dst, (date >> 16) & 0xFF);
    dst[2] = '/';
    putTwoDigits(dst + 3, (date >> 8) & 0xFF);
    dst[5] = ' ';
    putTwoDigits(dst + 6, time & 0xFF);
    dst[8] = ':';
    putTwoDigits(dst + 9, (time >> 8) & 0xFF);
    dst[11] = 0;
    return 11;
}

static void formatLongDate(char* dst, u32 date)
{
    // 1 January 2000 was a Saturday.
    static const char sWeekdays[] = "SatSunMonTueWedThuFri";
    u32 days = getDayNumber(date);
    u32 weekday = days - divide(days, 7) * 7;
    memcpy(dst, &sWeekdays[weekday * 3], 3);
    dst[3] = ' ';
    putTwoDigits(dst + 4, (date >> 16) & 0xFF);
    dst[6] = '/';
    putTwoDigits(dst + 7, (date >> 8) & 0xFF);
    memcpy(dst + 9, "/20", 3);
    putTwoDigits(dst + 12, date & 0xFF);
    dst[14] = 0;
}

static void formatLongTime(char* dst, u32 time)
{
    putTwoDigits(dst, time & 0xFF);
    dst[2] = ':';
    putTwoDigits(dst + 3, (time >> 8) & 0xFF);
    dst[5] = ':';
    putTwoDigits(dst + 6, (time >> 16) & 0xFF);
    dst[8] = 0;
}

// "Just now", "5 min ago", "3 h ago" or "2 days ago", from the date when the menu opened. Returns false if it is not
// known (no date, or the clock is earlier than the save).
static bool formatAge(char* dst, u32 date, u32 time)
{
    if (!(time & RTS_TIME_VALID) || !(sNowTime & RTS_TIME_VALID))
        return false;
    u32 now = getSeconds(sNowDate, sNowTime);
    u32 then = getSeconds(date, time);
    if (now < then)
        return false;
    u32 age = now - then;
    if (age < 60)
    {
        memcpy(dst, "Just now", 9);
        return true;
    }
    const char* unit;
    u32 value;
    if (age < 3600)
    {
        value = divide(age, 60);
        unit = " min ago";
    }
    else if (age < 86400)
    {
        value = divide(age, 3600);
        unit = " h ago";
    }
    else
    {
        value = divide(age, 86400);
        unit = value == 1 ? " day ago" : " days ago";
    }
    u32 length = formatLongNumber(dst, value);
    memcpy(dst + length, unit, stringLength(unit) + 1);
    return true;
}

// The text of a slot in the list: the date of the save, if it has one, and its number ("13/11 14:32 Save 12"), with
// "last" for the newest one; "Old format", "Other game" or "Empty".
static void getSlotName(u32 slot, char* dst, u32 size)
{
    const slot_info_t* info = &sSlots[slot];
    const char* status = info->old ? "Old format" : info->otherGame ? "Other game" : info->used ? 0 : "Empty";
    if (status)
    {
        memcpy(dst, status, stringLength(status) + 1);
        return;
    }
    char text[TEXT_COLUMNS * 2];
    u32 length = 0;
    if (info->time & RTS_TIME_VALID)
    {
        length = formatShortDate(text, info->date, info->time);
        text[length++] = ' ';
    }
    memcpy(text + length, "Save ", 5);
    length += 5;
    length += formatLongNumber(text + length, info->sequence);
    if (slot == sNewestSlot)
    {
        memcpy(text + length, " last", 5);
        length += 5;
    }
    if (length >= size)
        length = size - 1;
    memcpy(dst, text, length);
    dst[length] = 0;
}

// Shows a message about a slot: the text, the slot number and the rest. With keep, it stays until it is replaced.
static void showSlotMessage(const char* before, u32 slot, const char* after, bool keep)
{
    u32 length = stringLength(before);
    memcpy(sMessageBuffer, before, length);
    sMessageBuffer[length++] = '1' + slot;
    u32 rest = stringLength(after);
    if (length + rest > TEXT_COLUMNS - 1)
        rest = TEXT_COLUMNS - 1 - length;
    memcpy(sMessageBuffer + length, after, rest);
    sMessageBuffer[length + rest] = 0;
    sMessage = sMessageBuffer;
    sMessageTimer = keep ? 0 : MESSAGE_FRAMES;
}

// Composes a row of the panel of the selected slot. Returns false if the row is empty.
static bool composePanelRow(u32 row, char* chars, u8* palettes)
{
    clearRow(chars, palettes);
    if (!sStatesAvailable || sCursor >= RTS_STATE_SLOTS)
        return false;
    const slot_info_t* info = &sSlots[sCursor];
    char text[TEXT_COLUMNS];
    u32 line = row - PANEL_FIRST_ROW;
    if (info->old || info->otherGame)
    {
        if (line == 0)
            putString(chars, palettes, PANEL_COLUMN, info->old ? "Old format" : "Other game", PANEL_WIDTH,
                PALETTE_YELLOW);
        else if (line == 1)
            putString(chars, palettes, PANEL_COLUMN, "Not loadable", PANEL_WIDTH, PALETTE_GRAY);
        else
            return false;
        return true;
    }
    if (!info->used)
        return false;
    bool dated = info->time & RTS_TIME_VALID;
    bool content = false;
    if (line == 0)
    {
        if (dated)
            formatLongDate(text, info->date);
        else
            memcpy(text, "No date", 8);
        putString(chars, palettes, PANEL_COLUMN, text, PANEL_WIDTH, dated ? PALETTE_WHITE : PALETTE_GRAY);
        content = true;
    }
    else if (line == 1 && dated)
    {
        formatLongTime(text, info->time);
        putString(chars, palettes, PANEL_COLUMN, text, PANEL_WIDTH, PALETTE_WHITE);
        content = true;
    }
    else if (line == 2 && formatAge(text, info->date, info->time))
    {
        putString(chars, palettes, PANEL_COLUMN, text, PANEL_WIDTH, PALETTE_CYAN);
        content = true;
    }
    else if (line == 4)
    {
        memcpy(text, "Save ", 5);
        formatLongNumber(text + 5, info->sequence);
        putString(chars, palettes, PANEL_COLUMN, text, PANEL_WIDTH, PALETTE_GRAY);
        content = true;
    }
    if (row == NO_PREVIEW_ROW && !info->thumbnail)
    {
        putString(chars, palettes, NO_PREVIEW_COLUMN, "No preview", 10, PALETTE_GRAY);
        content = true;
    }
    return content;
}

// Reads the thumbnails of all slots into the canvas, which has room for them after the visible bitmap.
static void loadCanvasThumbnails(void)
{
    for (u32 slot = 0; slot < RTS_STATE_SLOTS; slot++)
    {
        sThumbnailLoaded[slot] = false;
        if (!sStatesAvailable || !sSlots[slot].thumbnail)
            continue;
        vu32* thumbnail = (vu32*)(CANVAS_THUMBNAILS + slot * (RTS_THUMBNAIL_SIZE / 2));
        bool ok = true;
        for (u32 i = 0; ok && i < RTS_THUMBNAIL_SIZE / SECTOR_SIZE; i++)
        {
            ok = readStateSector(slot * RTS_STATE_SECTORS + RTS_SECTION_THUMBNAIL + i);
            if (ok)
                copyWords(thumbnail + i * (SECTOR_SIZE / 4), (const vu32*)sSlotSector, SECTOR_SIZE);
        }
        sThumbnailLoaded[slot] = ok;
    }
}

#include "ui.c"

// ---- Interface for the menu ----

static void statesPage_open(void)
{
    readSlots();
    sThumbnailSlot = RTS_STATE_SLOTS;
    if (sCanvas)
    {
        loadCanvasThumbnails();
        ui_open();
    }
    // The arm7 part read the clock when it paused for the menu. The arm9 never writes these cache lines.
    cheatmenu_invalidateDataCache((const void*)&sResident->saveStates.date, 8);
    sNowDate = sResident->saveStates.date;
    sNowTime = sResident->saveStates.time;
    u32 slot = sResident->saveStates.slot < RTS_STATE_SLOTS ? sResident->saveStates.slot : 0;
    sPage = sResident->saveStates.menuPage == RTS_MENU_PAGE_CHEATS ? RTS_MENU_PAGE_CHEATS : RTS_MENU_PAGE_STATES;
    if (!statesPage_isOpen())
    {
        sOtherCursor = slot;
        sOtherTop = 0;
        return;
    }
    sOtherCursor = sCursor;
    sOtherTop = sListTop;
    sCursor = slot;
    sListTop = 0;
    sMessage = 0;
    setCursor(sCursor);
    resetSelectionAnimation();
    if (!sStatesAvailable && !sCanvas)
        showMessage("Save states not available");
}

static void statesPage_update(void)
{
    if (!sCanvas && statesPage_isOpen() && sThumbnailSlot != sCursor)
        loadThumbnail(sCursor);
}

static u32 statesPage_getEntryCount(void)
{
    return sStatesAvailable ? RTS_STATE_SLOTS : 0;
}

static void statesPage_loadRow(row_t* row, u32 entry)
{
    row->item = entry;
    row->type = ENTRY_CHEAT;
    row->enabledInFolder = 0;
    getSlotName(entry, row->name, sizeof(row->name));
}

static void statesPage_getSelectedName(char* dst, u32 size)
{
    if (getEntryCount() != 0)
        getSlotName(sCursor, dst, size);
}

static void statesPage_composeRow(const row_t* row, const char* name, u32 nameLength, char* chars, u8* palettes)
{
    char number[2] = { (char)('1' + row->item), 0 };
    putString(chars, palettes, 2, number, 1, PALETTE_CYAN);
    bool used = sSlots[row->item].used;
    putString(chars, palettes, NAME_COLUMN, name, nameLength,
        !used ? PALETTE_GRAY : row->item == sNewestSlot ? PALETTE_GREEN : PALETTE_WHITE);
}

static bool statesPage_composeStatus(char* chars, u8* palettes)
{
    if (!statesPage_isOpen())
    {
        // The cheats show how to get to the Save States page, next to the signature.
        if (!sInFolder)
            putString(chars, palettes, 1, "L/R States", 10, PALETTE_GRAY);
        return false;
    }
    // The action of A, and how to get to the cheats.
    if (sStatesAvailable)
    {
        putString(chars, palettes, 1, "Save", 4, sLoadAction ? PALETTE_GRAY : PALETTE_GREEN);
        putString(chars, palettes, 6, "Load", 4, sLoadAction ? PALETTE_GREEN : PALETTE_GRAY);
    }
    putString(chars, palettes, TEXT_COLUMNS - 10, "L/R Cheats", 10, PALETTE_GRAY);
    return true;
}

static void statesPage_drawPanel(bool* first, u32* set)
{
    if (!statesPage_isOpen())
        return;
    for (u32 row = PANEL_FIRST_ROW; row <= PANEL_LAST_ROW; row++)
    {
        char chars[TEXT_COLUMNS];
        u8 palettes[TEXT_COLUMNS];
        if (!composePanelRow(row, chars, palettes))
            continue;
        if (!*first)
            waitForLine(row * 8 - 8);
        *first = false;
        writeRow(chars, palettes, row * 8, 0, TEXT_SPRITES + *set * TEXT_COLUMNS);
        *set ^= 1;
    }
}

static void statesPage_drawThumbnail(void)
{
    if (!statesPage_isOpen() || !sThumbnailShown || sThumbnailSlot != sCursor)
        return;
    // The first sprite of the scrollbar track, which this page does not need.
    vu16* thumbnail = &OAM_SUB[TRACK_SPRITES * 4];
    thumbnail[1] = THUMBNAIL_X | OBJ_SIZE_64; // rotation/scaling parameters 0
    thumbnail[2] = THUMBNAIL_TILE | OBJ_BITMAP_OPAQUE;
    thumbnail[0] = THUMBNAIL_Y | OBJ_AFFINE | OBJ_DOUBLE_SIZE | OBJ_BITMAP;
}

// Shows the other page, at the position where it was left.
static void switchPage(void)
{
    u32 cursor = sOtherCursor;
    u32 top = sOtherTop;
    sOtherCursor = sCursor;
    sOtherTop = sListTop;
    sPage = statesPage_isOpen() ? RTS_MENU_PAGE_CHEATS : RTS_MENU_PAGE_STATES;
    sCursor = cursor;
    sListTop = top;
    sConfirming = false;
    sMessage = 0;
    sRowsValid = false;
    sSelectedNameCursor = 0;
    setCursor(sCursor);
    resetSelectionAnimation();
    if (statesPage_isOpen() && !sStatesAvailable)
        showMessage("Save states not available");
    else if (!statesPage_isOpen() && sData->blockSize == 0 && !sInFolder)
        showMessage("Game not found in usrcheat.dat");
}

// Handles the keys of the Save States page. Returns false when the menu is to be closed, also to save or load.
static bool handleStatesKeys(u32 keys, u32 pressed)
{
    // Any key but A cancels a confirmation.
    if (sConfirming && (pressed & ~KEY_A))
    {
        sConfirming = false;
        sMessage = 0;
        return true;
    }
    if (pressed & KEY_B)
        return false;
    u32 directions = getRepeatedDirections(keys, pressed);
    if (directions & (KEY_LEFT | KEY_RIGHT))
        sLoadAction = !sLoadAction;
    else if (directions & KEY_UP)
        moveCursor(-1);
    else if (directions & KEY_DOWN)
        moveCursor(1);
    if (!(pressed & KEY_A) || !sStatesAvailable)
        return true;

    u32 slot = sCursor;
    const slot_info_t* info = &sSlots[slot];
    if (sLoadAction && !info->used)
    {
        showSlotMessage("Slot ", slot, info->old || info->otherGame ? " cannot be loaded" : " is empty", false);
        return true;
    }
    // Loading, or saving over a state, needs a second A.
    if ((sLoadAction || info->used || info->old || info->otherGame) && !sConfirming)
    {
        sConfirming = true;
        showSlotMessage(sLoadAction ? "A again: load slot " : "A again: overwrite slot ", slot, "", true);
        return true;
    }
    sConfirming = false;
    sMessage = 0;
    sResident->saveStates.slot = slot;
    sResident->saveStates.menuRequest = sLoadAction ? RTS_MENU_REQUEST_LOAD : RTS_MENU_REQUEST_SAVE;
    return false;
}

static bool statesPage_handleKeys(u32 keys, u32 pressed, bool* close)
{
    *close = false;
    // With the canvas, the menu is drawn again when a key is pressed (moving in the list is noticed by ui_draw).
    if (pressed)
        sUiDirty = true;
    if (sCanvas && statesPage_isOpen() && sDialogOpen)
    {
        *close = !ui_handleStatesKeys(pressed);
        return true;
    }
    if (pressed & (KEY_L | KEY_R))
    {
        switchPage();
        return true;
    }
    if (!statesPage_isOpen())
        return false;
    *close = sCanvas ? !ui_handleStatesKeys(pressed) : !handleStatesKeys(keys, pressed);
    return true;
}

static void statesPage_finish(u32* rootCursor, u32* rootTop)
{
    bool open = statesPage_isOpen();
    if (open && !sInFolder)
    {
        *rootCursor = sOtherCursor;
        *rootTop = sOtherTop;
    }
    // The selected slot is the one of the save and load combinations from now on.
    if (sStatesAvailable)
        sResident->saveStates.slot = open ? sCursor : sOtherCursor;
    sResident->saveStates.menuPage = sPage;
}

static void statesPage_saveSubEngine(void)
{
    for (u32 i = 0; i < 4; i++)
        sSavedAffine[i] = OAM_SUB[i * 4 + 3];
}

static u32 statesPage_getMenuDispcnt(u32 dispcnt)
{
    return canvas_getDispcnt(dispcnt | (1 << 6));
}

static bool statesPage_drawFrame(void)
{
    return ui_draw();
}

static void statesPage_setupSubEngine(void)
{
    canvas_begin();
    // The bitmap of the thumbnail starts transparent; its last 16 rows stay so.
    for (u32 i = 0; i < THUMBNAIL_BITMAP_SIZE / 4; i++)
        VRAM_SUB_OBJ[THUMBNAIL_VRAM_OFFSET / 4 + i] = 0;
    // Rotation/scaling parameters 0 (pa, pb, pc, pd).
    OAM_SUB[0 * 4 + 3] = THUMBNAIL_SCALE;
    OAM_SUB[1 * 4 + 3] = 0;
    OAM_SUB[2 * 4 + 3] = 0;
    OAM_SUB[3 * 4 + 3] = THUMBNAIL_SCALE;
}

static void statesPage_restoreSubEngine(void)
{
    canvas_end();
    for (u32 i = 0; i < 4; i++)
        OAM_SUB[i * 4 + 3] = sSavedAffine[i];
}
