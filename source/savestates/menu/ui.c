// The interface of the in-game menu on the canvas (canvas.c), part of the Save States page module (included by
// statesPage.c).
//
// It follows Pico Launcher: Material Design 3 with the colors of its theme (computed by the parasite), and the Noto
// Sans fonts of Pico Launcher (fonts.h). When something has changed, the whole screen is drawn again from the state of
// the menu, in strips of STRIP_ROWS rows: each strip is composed in memory and then copied to the canvas, top to
// bottom from the start of vblank, ahead of the display. The display therefore never shows a strip half drawn.
//
// Both pages share the tabs at the top. The Save States page shows the slots as cards in a 2x2 grid, with their
// thumbnails; A opens a dialog with the actions for the selected slot. The cheats page shows the list of the menu,
// whose navigation stays the one of Pico Cheat Menu.

#include "../common/gfx.h"

#define HEADER_HEIGHT           24
#define CONTENT_TOP             28
#define CONTENT_BOTTOM          162
#define FOOTER_TOP              165
#define CARD_WIDTH              120
#define CARD_HEIGHT             64
#define CARD_GAP                4
#define CARD_LEFT               6
#define ROW_HEIGHT              18
#define LIST_LEFT               4
#define LIST_WIDTH              244
#define UI_SCROLLBAR_X          250

#define DIALOG_LEFT             24
#define DIALOG_TOP              52
#define DIALOG_WIDTH            208
#define DIALOG_HEIGHT           88
#define DIALOG_MAX_BUTTONS      3

enum
{
    ACTION_LOAD,
    ACTION_SAVE,
    ACTION_CANCEL
};

#define STRIP_ROWS              16
#define NAME_LEFT               (LIST_LEFT + 24)
#define NAME_WIDTH              (LIST_WIDTH - 30)
// A selected name that does not fit scrolls by one pixel every MARQUEE_STEP_FRAMES frames, after MARQUEE_START_FRAMES
// frames at its start and MARQUEE_END_FRAMES frames at its end.
#define MARQUEE_START_FRAMES    60
#define MARQUEE_END_FRAMES      45
#define MARQUEE_STEP_FRAMES     2

static u16 sColors[RTS_MENU_COLOR_COUNT];
static bool sUiDirty;
static u32 sDrawnState;
static u16 sStrip[STRIP_ROWS * GFX_WIDTH] __attribute__((aligned(32)));
// The scrolling of the selected name of the cheats page.
static int sMarquee;
static u32 sMarqueeWait;
static u32 sMarqueeStep;
static u32 sMarqueeKey;
static int sSelectedRowY = -1;
static u32 sViewTop;

// The dialog of the Save States page.
static bool sDialogOpen;
static u32 sDialogFocus;
static u32 sDialogButtonCount;
static u8 sDialogButtons[DIALOG_MAX_BUTTONS];

// ---- Colors ----

/// @brief The colors of the theme from the parasite, or those of the default theme of Pico Launcher (light, primary
///        color 138, 217, 255), approximated.
static void loadColors(void)
{
    static const u16 sDefaults[RTS_MENU_COLOR_COUNT] =
    {
        0xFBDE, 0xEB5B, 0xEF19, 0x8D04, 0xC9A3, 0x8000, 0x8C63, 0xA507, 0xC1EF, 0xEB1C, 0x8467, 0xB18C
    };
    const u16* colors = sResident->saveStates.menuColors;
    bool valid = colors[0] & 0x8000;
    for (u32 i = 0; i < RTS_MENU_COLOR_COUNT; i++)
        sColors[i] = (valid ? colors[i] : sDefaults[i]) | 0x8000;
}

static inline u16 color(u32 index)
{
    return sColors[index];
}

// ---- Common parts ----

/// @brief A key as a small rounded label, like "L" or "R". Returns its width.
static int drawKey(int x, int y, const char* key, u16 value)
{
    int width = gfx_textWidth(FONT_SMALL, key) + 8;
    gfx_outlinedRoundRect(x, y, width, 12, 4, 1, value, color(RTS_MENU_COLOR_BACKGROUND));
    gfx_drawText(FONT_SMALL, x + 4, y, key, value, width);
    return width;
}

static void drawTab(int centerX, const char* label, bool selected)
{
    u32 font = selected ? FONT_TITLE : FONT_BODY;
    u16 value = color(selected ? RTS_MENU_COLOR_PRIMARY : RTS_MENU_COLOR_TEXT_VARIANT);
    int width = gfx_textWidth(font, label);
    gfx_drawText(font, centerX - width / 2, selected ? 2 : 4, label, value, GFX_WIDTH);
    if (selected)
        gfx_fillRoundRect(centerX - width / 2, HEADER_HEIGHT - 5, width, 3, 1, value);
}

static void drawHeader(void)
{
    bool states = statesPage_isOpen();
    drawTab(80, "Save States", states);
    drawTab(176, "Cheats", !states);
    u16 keyColor = color(RTS_MENU_COLOR_TEXT_VARIANT);
    drawKey(4, 6, "L", keyColor);
    drawKey(GFX_WIDTH - 4 - (gfx_textWidth(FONT_SMALL, "R") + 8), 6, "R", keyColor);
    gfx_fillRect(0, HEADER_HEIGHT, GFX_WIDTH, 1, color(RTS_MENU_COLOR_CARD));
}

/// @brief The footer: the message of the menu if there is one, otherwise \p left and the hints on the right.
static void drawFooter(const char* left, const char* leftDetail, const char* hints)
{
    gfx_fillRect(0, FOOTER_TOP - 2, GFX_WIDTH, 1, color(RTS_MENU_COLOR_CARD));
    if (sMessage)
    {
        gfx_drawTextCentered(FONT_BODY, GFX_WIDTH / 2, FOOTER_TOP + 5, sMessage, color(RTS_MENU_COLOR_PRIMARY),
            GFX_WIDTH - 8);
        return;
    }
    if (left)
        gfx_drawText(FONT_BODY, 8, FOOTER_TOP + 1, left, color(RTS_MENU_COLOR_TEXT), 180);
    if (leftDetail)
        gfx_drawText(FONT_SMALL, 8, FOOTER_TOP + 15, leftDetail, color(RTS_MENU_COLOR_TEXT_VARIANT), 180);
    if (hints)
        gfx_drawTextRight(FONT_SMALL, GFX_WIDTH - 8, FOOTER_TOP + 15, hints, color(RTS_MENU_COLOR_TEXT_VARIANT));
}

// ---- Save States page ----

static void slotCardPosition(u32 slot, int* x, int* y)
{
    *x = CARD_LEFT + (slot & 1) * (CARD_WIDTH + CARD_GAP);
    *y = CONTENT_TOP + (slot >> 1) * (CARD_HEIGHT + CARD_GAP);
}

static void drawThumbnail(u32 slot, int x, int y)
{
    const vu16* thumbnail = CANVAS_THUMBNAILS + slot * (RTS_THUMBNAIL_SIZE / 2);
    for (int row = 0; row < RTS_THUMBNAIL_HEIGHT; row++)
    {
        u16* line = gfx_stripRow(y + row);
        if (!line)
            continue;
        for (int col = 0; col < RTS_THUMBNAIL_WIDTH; col++)
            line[x + col] = thumbnail[row * RTS_THUMBNAIL_WIDTH + col] | 0x8000;
    }
}

static void drawSlotCard(u32 slot)
{
    const slot_info_t* info = &sSlots[slot];
    bool selected = slot == sCursor;
    int x, y;
    slotCardPosition(slot, &x, &y);
    u16 fill = color(selected ? RTS_MENU_COLOR_SELECTED : RTS_MENU_COLOR_CARD);
    u16 text = color(selected ? RTS_MENU_COLOR_ON_SELECTED : RTS_MENU_COLOR_TEXT);
    u16 detail = color(selected ? RTS_MENU_COLOR_ON_SELECTED : RTS_MENU_COLOR_TEXT_VARIANT);
    if (selected)
        gfx_outlinedRoundRect(x, y, CARD_WIDTH, CARD_HEIGHT, 10, 2, color(RTS_MENU_COLOR_PRIMARY), fill);
    else
        gfx_fillRoundRect(x, y, CARD_WIDTH, CARD_HEIGHT, 10, fill);

    // The thumbnail, or its place.
    int tx = x + 6, ty = y + 8;
    if (info->used && info->thumbnail && sThumbnailLoaded[slot])
    {
        drawThumbnail(slot, tx, ty);
    }
    else
    {
        gfx_fillRoundRect(tx, ty, RTS_THUMBNAIL_WIDTH, RTS_THUMBNAIL_HEIGHT, 6, color(RTS_MENU_COLOR_BACKGROUND));
        const char* label = info->used ? "No preview" : info->old || info->otherGame ? "Not loadable" : "Empty";
        gfx_drawTextCentered(FONT_SMALL, tx + RTS_THUMBNAIL_WIDTH / 2, ty + 18, label, detail, RTS_THUMBNAIL_WIDTH - 4);
    }

    // The slot number, then the date or what the slot holds.
    int cx = x + 76, column = CARD_WIDTH - 80;
    char number[2] = { (char)('1' + slot), 0 };
    gfx_drawText(FONT_TITLE, cx, y + 4, number, text, column);
    if (info->used && (info->time & RTS_TIME_VALID))
    {
        char day[6] = { 0 }, time[6] = { 0 };
        putTwoDigits(day, (info->date >> 16) & 0xFF);
        day[2] = '/';
        putTwoDigits(day + 3, (info->date >> 8) & 0xFF);
        putTwoDigits(time, info->time & 0xFF);
        time[2] = ':';
        putTwoDigits(time + 3, (info->time >> 8) & 0xFF);
        gfx_drawText(FONT_BODY, cx, y + 21, day, text, column);
        gfx_drawText(FONT_BODY, cx, y + 34, time, detail, column);
    }
    else if (info->used)
    {
        char save[16];
        memcpy(save, "#", 1);
        formatLongNumber(save + 1, info->sequence);
        gfx_drawText(FONT_BODY, cx, y + 21, save, text, column);
    }
    else if (info->old || info->otherGame)
    {
        gfx_drawText(FONT_SMALL, cx, y + 22, info->old ? "Old" : "Other", detail, column);
        gfx_drawText(FONT_SMALL, cx, y + 33, info->old ? "format" : "game", detail, column);
    }
    if (slot == sNewestSlot)
    {
        int chip = gfx_textWidth(FONT_SMALL, "Last") + 10;
        gfx_fillRoundRect(cx, y + CARD_HEIGHT - 16, chip, 12, 6, color(RTS_MENU_COLOR_ACCENT));
        gfx_drawText(FONT_SMALL, cx + 5, y + CARD_HEIGHT - 16, "Last", color(RTS_MENU_COLOR_ON_ACCENT), chip);
    }
}

static void drawDialog(void)
{
    gfx_scrim(color(RTS_MENU_COLOR_SCRIM), 128);
    gfx_fillRoundRect(DIALOG_LEFT, DIALOG_TOP, DIALOG_WIDTH, DIALOG_HEIGHT, 14, color(RTS_MENU_COLOR_BACKGROUND));
    const slot_info_t* info = &sSlots[sCursor];
    char title[8] = "Slot ";
    title[5] = '1' + sCursor;
    title[6] = 0;
    gfx_drawText(FONT_TITLE, DIALOG_LEFT + 16, DIALOG_TOP + 10, title, color(RTS_MENU_COLOR_TEXT), DIALOG_WIDTH - 32);
    char detail[TEXT_COLUMNS * 2];
    if (info->used && (info->time & RTS_TIME_VALID))
    {
        formatLongDate(detail, info->date);
        u32 length = stringLength(detail);
        detail[length++] = ' ';
        formatLongTime(detail + length, info->time);
    }
    else
    {
        const char* text = info->used ? "Saved state" : info->old ? "Old format: it cannot be loaded" :
            info->otherGame ? "Another game: it cannot be loaded" : "Empty slot";
        memcpy(detail, text, stringLength(text) + 1);
    }
    gfx_drawText(FONT_BODY, DIALOG_LEFT + 16, DIALOG_TOP + 30, detail, color(RTS_MENU_COLOR_TEXT_VARIANT),
        DIALOG_WIDTH - 32);
    if (info->used && (info->time & RTS_TIME_VALID))
    {
        char age[24];
        if (formatAge(age, info->date, info->time))
            gfx_drawText(FONT_SMALL, DIALOG_LEFT + 16, DIALOG_TOP + 45, age, color(RTS_MENU_COLOR_TEXT_VARIANT), 120);
    }

    // The buttons, right-aligned like Material dialogs; the focused one is filled.
    int right = DIALOG_LEFT + DIALOG_WIDTH - 12;
    int buttonY = DIALOG_TOP + DIALOG_HEIGHT - 28;
    for (int i = (int)sDialogButtonCount - 1; i >= 0; i--)
    {
        u32 action = sDialogButtons[i];
        const char* label = action == ACTION_LOAD ? "Load" : action == ACTION_SAVE ? "Save" : "Cancel";
        int width = gfx_textWidth(FONT_BODY, label) + 24;
        int left = right - width;
        bool focused = (u32)i == sDialogFocus;
        if (focused)
            gfx_fillRoundRect(left, buttonY, width, 20, 10, color(RTS_MENU_COLOR_PRIMARY));
        gfx_drawText(FONT_BODY, left + 12, buttonY + 3, label,
            color(focused ? RTS_MENU_COLOR_ON_PRIMARY : RTS_MENU_COLOR_PRIMARY), width);
        right = left - 6;
    }
}

static void drawStatesPage(void)
{
    if (!sStatesAvailable)
    {
        gfx_drawTextCentered(FONT_BODY, GFX_WIDTH / 2, 80, "Save states are not available", color(RTS_MENU_COLOR_TEXT),
            GFX_WIDTH - 16);
        gfx_drawTextCentered(FONT_SMALL, GFX_WIDTH / 2, 96, "They work in DS mode, with an SD card",
            color(RTS_MENU_COLOR_TEXT_VARIANT), GFX_WIDTH - 16);
        drawFooter(0, 0, "B Close");
        return;
    }
    for (u32 slot = 0; slot < RTS_STATE_SLOTS; slot++)
        drawSlotCard(slot);
    const slot_info_t* info = &sSlots[sCursor];
    char date[TEXT_COLUMNS * 2];
    char age[24];
    const char* left = 0;
    const char* leftDetail = 0;
    if (info->used && (info->time & RTS_TIME_VALID))
    {
        formatLongDate(date, info->date);
        u32 length = stringLength(date);
        date[length++] = ' ';
        formatLongTime(date + length, info->time);
        left = date;
        if (formatAge(age, info->date, info->time))
            leftDetail = age;
    }
    else
    {
        left = info->used ? "Saved state" : info->old || info->otherGame ? "Cannot be loaded" : "Empty slot";
    }
    drawFooter(left, leftDetail, "A Options   B Close");
    if (sDialogOpen)
        drawDialog();
}

// ---- Cheats page ----

static void drawCheckbox(int x, int y, bool checked, u16 background)
{
    if (!checked)
    {
        gfx_outlinedRoundRect(x, y, 11, 11, 3, 1, color(RTS_MENU_COLOR_TEXT_VARIANT), background);
        return;
    }
    gfx_fillRoundRect(x, y, 11, 11, 3, color(RTS_MENU_COLOR_PRIMARY));
    // A check mark.
    static const u8 sCheck[][2] = { { 2, 5 }, { 3, 6 }, { 4, 7 }, { 5, 6 }, { 6, 5 }, { 7, 4 }, { 8, 3 } };
    u16 mark = color(RTS_MENU_COLOR_ON_PRIMARY);
    for (u32 i = 0; i < sizeof(sCheck) / sizeof(sCheck[0]); i++)
    {
        gfx_fillRect(x + sCheck[i][0], y + sCheck[i][1], 1, 2, mark);
    }
}

static void drawFolderIcon(int x, int y, bool active)
{
    u16 value = color(RTS_MENU_COLOR_PRIMARY);
    gfx_fillRoundRect(x, y + 1, 5, 3, 1, value);
    gfx_fillRoundRect(x, y + 2, 12, 9, 2, value);
    if (active)
        gfx_fillRoundRect(x + 8, y + 6, 6, 6, 3, color(RTS_MENU_COLOR_ACCENT));
}

static void drawCheatRow(u32 entry, const row_t* row, int y)
{
    bool selected = entry == sCursor;
    u16 background = color(selected ? RTS_MENU_COLOR_SELECTED : RTS_MENU_COLOR_BACKGROUND);
    if (selected)
        gfx_fillRoundRect(LIST_LEFT, y, LIST_WIDTH, ROW_HEIGHT, 9, background);
    if (row->type == ENTRY_FOLDER)
        drawFolderIcon(LIST_LEFT + 6, y + 3, row->enabledInFolder);
    else
        drawCheckbox(LIST_LEFT + 6, y + 4, isEnabled(row->item), background);
    const char* name = selected ? sSelectedName : row->name;
    u16 text = color(selected ? RTS_MENU_COLOR_ON_SELECTED : RTS_MENU_COLOR_TEXT);
    if (selected)
        sSelectedRowY = y;
    if (selected && gfx_textWidth(FONT_BODY, name) > NAME_WIDTH)
    {
        // The whole name, scrolled, in the room of the name.
        sGfxClipLeft = NAME_LEFT;
        sGfxClipRight = NAME_LEFT + NAME_WIDTH;
        gfx_drawText(FONT_BODY, NAME_LEFT - sMarquee, y + 2, name, text, 1 << 14);
        sGfxClipLeft = 0;
        sGfxClipRight = GFX_WIDTH;
    }
    else
    {
        gfx_drawText(FONT_BODY, NAME_LEFT, y + 2, name, text, NAME_WIDTH);
    }
}

static void drawDescription(void)
{
    gfx_fillRoundRect(6, CONTENT_TOP, GFX_WIDTH - 12, CONTENT_BOTTOM - CONTENT_TOP, 10, color(RTS_MENU_COLOR_CARD));
    gfx_drawText(FONT_BODY, 14, CONTENT_TOP + 4, sSelectedName, color(RTS_MENU_COLOR_TEXT), GFX_WIDTH - 28);
    int y = CONTENT_TOP + 22;
    for (u32 i = 0; i < DESCRIPTION_ROWS && y + gfx_fontHeight(FONT_SMALL) <= CONTENT_BOTTOM - 2; i++)
    {
        gfx_drawText(FONT_SMALL, 14, y, sDescriptionRows[i], color(RTS_MENU_COLOR_TEXT_VARIANT), GFX_WIDTH - 28);
        y += gfx_fontHeight(FONT_SMALL);
    }
    drawFooter(0, 0, "B Back");
}

static void drawCheatsPage(void)
{
    if (sDescriptionOpen)
    {
        drawDescription();
        return;
    }
    int listTop = CONTENT_TOP;
    if (sInFolder)
    {
        gfx_drawText(FONT_BODY, 8, CONTENT_TOP, "<", color(RTS_MENU_COLOR_PRIMARY), 10);
        gfx_drawText(FONT_BODY, 20, CONTENT_TOP, sFolderName, color(RTS_MENU_COLOR_PRIMARY), GFX_WIDTH - 28);
        listTop += 18;
    }
    u32 count = getEntryCount();
    u32 visible = divide(CONTENT_BOTTOM - listTop, ROW_HEIGHT);
    if (count == 0)
    {
        gfx_drawTextCentered(FONT_BODY, GFX_WIDTH / 2, 80,
            sData->blockSize == 0 ? "This game is not in usrcheat.dat" : "No cheats", color(RTS_MENU_COLOR_TEXT_VARIANT),
            GFX_WIDTH - 16);
    }
    else
    {
        // The rows around the cursor.
        if (sCursor < sViewTop)
            sViewTop = sCursor;
        else if (sCursor >= sViewTop + visible)
            sViewTop = sCursor - visible + 1;
        if (sViewTop + visible > count)
            sViewTop = count > visible ? count - visible : 0;
        for (u32 i = 0; i < visible && sViewTop + i < count; i++)
        {
            u32 entry = sViewTop + i;
            row_t row;
            int cached = (int)entry - sRowsFirst;
            if (sRowsValid && cached >= 0 && cached < LIST_ROW_CACHE_SIZE)
                row = sRows[cached];
            else
                loadRow(&row, entry);
            drawCheatRow(entry, &row, listTop + i * ROW_HEIGHT);
        }
        if (count > visible)
        {
            int track = CONTENT_BOTTOM - listTop;
            int thumb = (int)divide(track * visible, count);
            if (thumb < 8)
                thumb = 8;
            int position = listTop + (int)divide((track - thumb) * sViewTop, count - visible);
            gfx_fillRoundRect(UI_SCROLLBAR_X, listTop, 3, track, 1, color(RTS_MENU_COLOR_CARD));
            gfx_fillRoundRect(UI_SCROLLBAR_X, position, 3, thumb, 1, color(RTS_MENU_COLOR_PRIMARY));
        }
    }
    drawFooter(0, 0, sInFolder ? "A Toggle  Sel Info  B Back" : "A Toggle  Sel Info  Start All off");
}

// ---- Interface for statesPage.c ----

static void ui_open(void)
{
    loadColors();
    sUiDirty = true;
    sDialogOpen = false;
    sViewTop = 0;
}

/// @brief A number that changes when what the menu shows changes, besides what a key press changes.
static u32 getDrawnState(void)
{
    u32 state = (u32)sMessage;
    u32 values[] = { sPage, sCursor, sListTop, sInFolder, sFolderItem, sDescriptionOpen, sDialogOpen, sDialogFocus };
    for (u32 i = 0; i < sizeof(values) / sizeof(values[0]); i++)
        state = state * 31 + values[i];
    return state;
}

/// @brief Moves the selected name of the cheats page when it does not fit. Returns true if it moved.
static bool ui_updateMarquee(void)
{
    u32 key = (sPage << 24) ^ (sInFolder << 23) ^ (sFolderItem << 12) ^ sCursor;
    if (key != sMarqueeKey || statesPage_isOpen() || sDescriptionOpen)
    {
        sMarqueeKey = key;
        sMarquee = 0;
        sMarqueeWait = MARQUEE_START_FRAMES;
        sMarqueeStep = 0;
        return false;
    }
    int overflow = gfx_textWidth(FONT_BODY, sSelectedName) - NAME_WIDTH;
    if (overflow <= 0 || sSelectedRowY < 0)
        return false;
    if (sMarqueeWait != 0)
    {
        if (--sMarqueeWait != 0 || sMarquee < overflow)
            return false;
        // Back to the start.
        sMarquee = 0;
        sMarqueeWait = MARQUEE_START_FRAMES;
        return true;
    }
    if (++sMarqueeStep < MARQUEE_STEP_FRAMES)
        return false;
    sMarqueeStep = 0;
    sMarquee++;
    if (sMarquee >= overflow)
        sMarqueeWait = MARQUEE_END_FRAMES;
    return true;
}

static void drawScene(void)
{
    gfx_fillRect(0, sGfxTop, GFX_WIDTH, sGfxRows, color(RTS_MENU_COLOR_BACKGROUND));
    drawHeader();
    if (statesPage_isOpen())
        drawStatesPage();
    else
        drawCheatsPage();
}

/// @brief Draws the strips from \p top to \p bottom (rows).
static void drawStrips(int top, int bottom)
{
    for (int stripTop = top & ~(STRIP_ROWS - 1); stripTop < bottom; stripTop += STRIP_ROWS)
    {
        gfx_setTarget(sStrip, stripTop, STRIP_ROWS);
        drawScene();
        copyWords((vu32*)(CANVAS + stripTop * GFX_WIDTH), (const vu32*)sStrip, sizeof(sStrip));
    }
}

/// @brief Called once per frame in vblank: draws the menu if something has changed, or only the selected row while its
///        name scrolls. Returns false without the canvas.
static bool ui_draw(void)
{
    if (!sCanvas)
        return false;
    u32 state = getDrawnState();
    bool moved = ui_updateMarquee();
    if (sUiDirty || state != sDrawnState)
    {
        sUiDirty = false;
        sDrawnState = state;
        sSelectedRowY = -1;
        drawStrips(0, GFX_HEIGHT);
    }
    else if (moved)
    {
        drawStrips(sSelectedRowY, sSelectedRowY + ROW_HEIGHT);
    }
    // One pass of the main loop per frame, as when the menu draws itself: the key repeat counts frames.
    while (REG_VCOUNT >= 192);
    return true;
}

static void ui_openDialog(void)
{
    const slot_info_t* info = &sSlots[sCursor];
    sDialogButtonCount = 0;
    if (info->used)
        sDialogButtons[sDialogButtonCount++] = ACTION_LOAD;
    sDialogButtons[sDialogButtonCount++] = ACTION_SAVE;
    sDialogButtons[sDialogButtonCount++] = ACTION_CANCEL;
    sDialogFocus = 0;
    sDialogOpen = true;
}

/// @brief The keys of the Save States page with the canvas. Returns false when the menu is to be closed, also to save
///        or load.
static bool ui_handleStatesKeys(u32 pressed)
{
    if (sDialogOpen)
    {
        if (pressed & KEY_B)
        {
            sDialogOpen = false;
        }
        else if (pressed & KEY_LEFT)
        {
            if (sDialogFocus > 0)
                sDialogFocus--;
        }
        else if (pressed & KEY_RIGHT)
        {
            if (sDialogFocus + 1 < sDialogButtonCount)
                sDialogFocus++;
        }
        else if (pressed & KEY_A)
        {
            u32 action = sDialogButtons[sDialogFocus];
            sDialogOpen = false;
            if (action != ACTION_CANCEL)
            {
                sResident->saveStates.slot = sCursor;
                sResident->saveStates.menuRequest =
                    action == ACTION_LOAD ? RTS_MENU_REQUEST_LOAD : RTS_MENU_REQUEST_SAVE;
                return false;
            }
        }
        return true;
    }
    if (pressed & KEY_B)
        return false;
    if (!sStatesAvailable)
        return true;
    // The cards are a 2x2 grid.
    if (pressed & (KEY_LEFT | KEY_RIGHT))
        sCursor ^= 1;
    else if (pressed & (KEY_UP | KEY_DOWN))
        sCursor ^= 2;
    else if (pressed & KEY_A)
        ui_openDialog();
    return true;
}
