// Status screen of the parasite on the top screen.
//
// It shows the game, the progress of the parasite and whether the cheat menu is available, so that the screen does not
// stay blank while the arm7 part works. It is drawn into a bitmap in VRAM B, which the top screen shows in VRAM display
// mode; the real Pico Loader clears VRAM B when it starts. The bottom screen shows the logo, a text background in
// VRAM H, which the real Pico Loader also clears when it starts.
//
// DSInGameMenu: the screen is drawn like the in-game menu, in the style of Pico Launcher, with the colors of its theme
// (which the arm7 part puts in the mailbox) and the Noto Sans fonts (savestates/common/gfx.h). When something changes,
// the whole screen is drawn again in strips of STRIP_ROWS rows: each strip is composed in memory and then copied to
// VRAM B, so that updates do not flicker. The variables of the arm9 part are in VRAM, which does not support 8-bit
// writes, so text is put together on the stack.

#include <nds/ndstypes.h>
#include <string.h>
#include "core/mini-printf.h"
#include "../../include/picoLoader7.h"
#include "../../savestates/common/SaveStates.h"
#include "../../savestates/common/gfx.h"
#include "../../savestates/common/logo.h"
#include "ndsHeader.h"
#include "statusScreen.h"
#include "hotkeyEditor.h"

#define REG_DISPCNT             (*(vu32*)0x04000000)
#define REG_VCOUNT              (*(vu16*)0x04000006)
#define REG_KEYINPUT            (*(vu16*)0x04000130)
#define REG_MASTER_BRIGHT       (*(vu16*)0x0400006C)
#define REG_VRAMCNT_B           (*(vu8*)0x04000241)
#define REG_VRAMCNT_H           (*(vu8*)0x04000249)
#define REG_POWCNT              (*(vu16*)0x04000304)
#define REG_DISPCNT_SUB         (*(vu32*)0x04001000)
#define REG_BG0CNT_SUB          (*(vu16*)0x04001008)
#define REG_MASTER_BRIGHT_SUB   (*(vu16*)0x0400106C)
#define PALETTE_BG_SUB          ((vu16*)0x05000400)

#define VRAMCNT_B_LCDC          0x80
#define VRAMCNT_H_SUB_BG        0x81
#define DISPCNT_VRAM_B_DISPLAY  ((2 << 16) | (1 << 18)) // VRAM display mode, showing VRAM B
#define DISPCNT_NORMAL          (1 << 16) // normal display mode, no layers unless enabled
#define DISPCNT_BG0             (1 << 8)
#define POWCNT_LCD              (1 << 0)
#define POWCNT_2D_MAIN          (1 << 1)
#define POWCNT_2D_SUB           (1 << 9)
#define POWCNT_MAIN_ON_TOP      (1 << 15)

// VRAM B in LCDC mode, a 256x192 bitmap with 16-bit pixels.
#define FRAMEBUFFER             ((vu16*)0x06820000)

// The logo of the bottom screen: a text background with 4-bit tiles in VRAM H (32 KB, mapped to the backgrounds of
// the sub engine at 0x06200000). Tile 0 is empty, the logo uses the tiles after it, and the map is the last 2 KB.
#define SUB_BG_VRAM             ((vu32*)0x06200000)
#define LOGO_MAP_BASE           15
#define LOGO_MAP                ((vu32*)(0x06200000 + LOGO_MAP_BASE * 0x800))
#define LOGO_TILES_PER_ROW      (LOGO_TILES_SIZE / 8)
#define LOGO_TILE_LEFT          ((GFX_WIDTH - LOGO_TILES_SIZE) / 16)
#define LOGO_TILE_TOP           ((GFX_HEIGHT - LOGO_TILES_SIZE) / 16)

#define STRIP_ROWS              16
#define HEADER_HEIGHT           24
#define CARD_LEFT               6
#define CARD_WIDTH              (GFX_WIDTH - 2 * CARD_LEFT)
#define CARD_RIGHT              (CARD_LEFT + CARD_WIDTH)
#define TEXT_LEFT               16
#define GAME_TOP                28
#define STEPS_TOP               74
#define STEP_HEIGHT             15
#define MESSAGE_TOP             128
#define HOTKEY_TOP              159
#define HINT_TOP                178
#define KEY_HEIGHT              13

/// @brief The status screen waits this many frames at most for the colors of the theme before it is drawn with the
///        default colors. The arm7 part reads the theme as soon as the sd card works.
#define THEME_WAIT_FRAMES       60

// The colors of the menu (RTS_MENU_COLOR_*), then those for errors.
enum
{
    COLOR_ERROR = RTS_MENU_COLOR_COUNT,
    COLOR_ON_ERROR,
    COLOR_COUNT
};

/// @brief The colors of the default theme of Pico Launcher (light, primary color 138, 217, 255), approximated.
static const u16 sDefaultColors[COLOR_COUNT] =
{
    0xFBDE, 0xEB5B, 0xEF19, 0x8D04, 0xC9A3, 0x8000, 0x8C63, 0xA507, 0xC1EF, 0xEB1C, 0x8467, 0xB18C, 0xEF7F, 0x8428
};

static u32 sShown;
static u32 sColorsLoaded;
static u32 sThemeFrames;
static u32 sDirty;
static u32 sComposedStep;
static u32 sComposedError;
static u32 sComposedHotkey;
static u32 sComposedState;
static u32 sComposedCandidate;
static u32 sComposedResetSeconds;
static u32 sComposedExitReady;
static HotkeyEditor sEditor;
static u16 sColors[COLOR_COUNT];
static u16 sStrip[STRIP_ROWS * GFX_WIDTH] __attribute__((aligned(4)));

static inline u16 color(u32 index)
{
    return sColors[index];
}

static void loadColors(const parasite_mailbox_t* box)
{
    bool theme = box->themeReady;
    for (u32 i = 0; i < COLOR_COUNT; i++)
        sColors[i] = (theme ? box->themeColors[i] : sDefaultColors[i]) | 0x8000;
    // The bottom screen shows the logo in the primary color: palette entry i is the color of coverage i.
    for (u32 i = 0; i < 16; i++)
        PALETTE_BG_SUB[i] = gfx_blend(color(RTS_MENU_COLOR_BACKGROUND), color(RTS_MENU_COLOR_PRIMARY), i * 17);
    sColorsLoaded = true;
}

// ---- Parts ----

/// @brief A label in a rounded box, ending at \p right. Returns its left edge.
static int drawChip(int right, int y, const char* text, u16 fill, u16 value)
{
    int width = gfx_textWidth(FONT_SMALL, text) + 12;
    gfx_fillRoundRect(right - width, y, width, KEY_HEIGHT, 6, fill);
    gfx_drawText(FONT_SMALL, right - width + 6, y + 1, text, value, width);
    return right - width;
}

/// @brief A button of a combination. Returns its width.
static int drawKey(int x, int y, const char* key)
{
    int width = gfx_textWidth(FONT_SMALL, key) + 10;
    gfx_fillRoundRect(x, y, width, KEY_HEIGHT, 4, color(RTS_MENU_COLOR_SELECTED));
    gfx_drawText(FONT_SMALL, x + 5, y + 1, key, color(RTS_MENU_COLOR_ON_SELECTED), width);
    return width;
}

static void drawHeader(const char* title, bool logo, const char* chip, u16 chipFill, u16 chipText)
{
    int x = 10;
    if (logo)
    {
        gfx_drawMask(x, 3, LOGO_18_SIZE, LOGO_18_SIZE, kLogo18, color(RTS_MENU_COLOR_PRIMARY));
        x += LOGO_18_SIZE + 5;
    }
    gfx_drawText(FONT_TITLE, x, 4, title, color(RTS_MENU_COLOR_PRIMARY), 180 - x);
    if (chip)
        drawChip(GFX_WIDTH - 8, 6, chip, chipFill, chipText);
    gfx_fillRect(0, HEADER_HEIGHT, GFX_WIDTH, 1, color(RTS_MENU_COLOR_CARD));
}

/// @brief Draws \p text in at most \p maxLines lines of \p maxWidth pixels, broken at spaces ('\n' counts as a space).
///        If the text does not fit, the last line ends with "...". Returns the number of lines.
static int drawWrapped(u32 font, int x, int y, int lineHeight, const char* text, u16 value, int maxWidth, int maxLines)
{
    char line[128];
    int lines = 0;
    while (*text != 0 && lines < maxLines)
    {
        // The longest start of the text that fits and ends before a space, or the whole word if it is the only one.
        u32 length = 0;
        u32 fit = 0;
        int width = 0;
        while (text[length] != 0)
        {
            char c = text[length] == '\n' ? ' ' : text[length];
            width += gfx_glyphAdvance(gfx_findGlyph(font, (u8)c));
            if (width > maxWidth)
                break;
            length++;
            if (text[length] == 0 || text[length] == ' ' || text[length] == '\n')
                fit = length;
        }
        if (fit == 0 || text[length] == 0)
            fit = length;
        // The last line takes the rest; gfx_drawText ends it with "..." if it does not fit.
        if (lines == maxLines - 1)
            fit = strlen(text);
        if (fit > sizeof(line) - 1)
            fit = sizeof(line) - 1;
        for (u32 i = 0; i < fit; i++)
            line[i] = text[i] == '\n' ? ' ' : text[i];
        line[fit] = 0;
        gfx_drawText(font, x, y + lines * lineHeight, line, value, maxWidth);
        lines++;
        text += fit;
        while (*text == ' ' || *text == '\n')
            text++;
    }
    return lines;
}

/// @brief Draws the buttons of a combination from \p x to \p right, on a second row if needed. Returns the number of
///        rows.
static int drawHotkey(int x, int y, int right, u32 hotkey)
{
    static const struct { u32 key; const char* name; } buttons[] =
    {
        { CHEAT_MENU_KEY_L, "L" }, { CHEAT_MENU_KEY_R, "R" },
        { CHEAT_MENU_KEY_UP, "Up" }, { CHEAT_MENU_KEY_DOWN, "Down" },
        { CHEAT_MENU_KEY_LEFT, "Left" }, { CHEAT_MENU_KEY_RIGHT, "Right" },
        { CHEAT_MENU_KEY_A, "A" }, { CHEAT_MENU_KEY_B, "B" },
        { CHEAT_MENU_KEY_START, "Start" }, { CHEAT_MENU_KEY_SELECT, "Select" }
    };
    if (!hotkey)
    {
        gfx_drawText(FONT_SMALL, x, y + 1, "...", color(RTS_MENU_COLOR_TEXT_VARIANT), right - x);
        return 1;
    }
    int plusWidth = gfx_textWidth(FONT_SMALL, "+") + 6;
    int column = x;
    int rows = 1;
    for (const auto& button : buttons)
    {
        if (!(hotkey & button.key))
            continue;
        int width = gfx_textWidth(FONT_SMALL, button.name) + 10;
        bool plus = column != x;
        if (column + (plus ? plusWidth : 0) + width > right)
        {
            column = x;
            y += KEY_HEIGHT + 2;
            rows++;
            plus = false;
        }
        if (plus)
        {
            gfx_drawText(FONT_SMALL, column + 3, y + 1, "+", color(RTS_MENU_COLOR_TEXT_VARIANT), plusWidth);
            column += plusWidth;
        }
        column += drawKey(column, y, button.name);
    }
    return rows;
}

// ---- Hotkey editor ----

static void drawHotkeyEditor()
{
    const char* countdownChip = nullptr;
    char countdown[32];
    if (sEditor.ResetSeconds())
    {
        mini_snprintf(countdown, sizeof(countdown), "Reset in %u...", sEditor.ResetSeconds());
        countdownChip = countdown;
    }
    drawHeader("Change menu hotkey", false, countdownChip, color(RTS_MENU_COLOR_ACCENT), color(RTS_MENU_COLOR_ON_ACCENT));

    gfx_fillRoundRect(CARD_LEFT, GAME_TOP, CARD_WIDTH, 46, 10, color(RTS_MENU_COLOR_CARD));
    gfx_drawText(FONT_SMALL, TEXT_LEFT, GAME_TOP + 3, "New combination", color(RTS_MENU_COLOR_TEXT_VARIANT), 200);
    drawHotkey(TEXT_LEFT, GAME_TOP + 16, CARD_RIGHT - 10, sEditor.candidate);

    const char* status = "Release all buttons";
    u16 statusColor = color(RTS_MENU_COLOR_TEXT);
    bool help = false;
    switch (sEditor.state)
    {
        case HotkeyEditor::CAPTURE:
        case HotkeyEditor::FAILED:
            help = true;
            status = nullptr;
            if (sEditor.state == HotkeyEditor::FAILED)
                status = "Can't save the hotkey to the SD card. The previous hotkey is still active";
            else if (sEditor.candidate && !cheatMenuHotkey_isValid(sEditor.candidate))
                status = "Invalid combination";
            statusColor = color(COLOR_ON_ERROR);
            break;
        case HotkeyEditor::SAVING:
            status = "Saving to the SD card...";
            break;
        case HotkeyEditor::SAVED:
            status = "Hotkey saved";
            statusColor = color(RTS_MENU_COLOR_PRIMARY);
            break;
        default:
            break;
    }
    if (status)
        drawWrapped(FONT_BODY, 10, 80, 14, status, statusColor, GFX_WIDTH - 20, 2);
    u16 hintColor = color(RTS_MENU_COLOR_TEXT_VARIANT);
    if (help)
    {
        gfx_drawText(FONT_SMALL, 10, 112, "Press a button to add or remove it:", hintColor, GFX_WIDTH - 20);
        gfx_drawText(FONT_SMALL, 10, 123, "A, B, L, R, Start, Select and the D-pad", hintColor, GFX_WIDTH - 20);
        if (cheatMenuHotkey_isValid(sEditor.candidate))
        {
            gfx_drawText(FONT_SMALL, 10, 137, "Hold Start for 1 s to save it", color(RTS_MENU_COLOR_PRIMARY),
                GFX_WIDTH - 20);
        }
    }
    else if (sEditor.state == HotkeyEditor::SAVED)
    {
        gfx_drawText(FONT_SMALL, 10, 137, "Press A to continue", color(RTS_MENU_COLOR_TEXT), GFX_WIDTH - 20);
    }
    if (sEditor.state != HotkeyEditor::SAVING && sEditor.state != HotkeyEditor::CLOSING)
    {
        gfx_fillRect(0, 152, GFX_WIDTH, 1, color(RTS_MENU_COLOR_CARD));
        gfx_drawText(FONT_SMALL, 10, 156, "Hold B for 2 s and release it to exit", hintColor, GFX_WIDTH - 20);
        gfx_drawText(FONT_SMALL, 10, 167, "Hold B for 5 s to reset to the default", hintColor, GFX_WIDTH - 20);
    }
    if (sEditor.ExitReady())
    {
        // After a save, leaving the editor keeps the saved combination.
        gfx_drawText(FONT_SMALL, 10, 179, sEditor.state == HotkeyEditor::SAVED ? "Release B to continue" :
            "Release B to exit without saving", color(RTS_MENU_COLOR_PRIMARY), GFX_WIDTH - 20);
    }
}

// ---- Status ----

/// @brief The file name of the game without its folder and extension, in Latin-1 for the fonts. Other characters
///        become '?'.
static void getGameName(const char* path, char* name, u32 size)
{
    const char* slash = strrchr(path, '/');
    auto source = (const u8*)(slash ? slash + 1 : path);
    u32 length = 0;
    while (*source != 0 && length < size - 1)
    {
        u32 c = *source++;
        if (c >= 0x80)
        {
            u32 codePoint = c >= 0xC0 && c < 0xE0 && (*source & 0xC0) == 0x80 ? ((c & 0x1F) << 6) | (*source & 0x3F) : 0;
            while ((*source & 0xC0) == 0x80)
                source++;
            c = codePoint >= 0xA0 && codePoint <= 0xFF ? codePoint : '?';
        }
        name[length++] = (char)c;
    }
    name[length] = 0;
    char* dot = strrchr(name, '.');
    if (dot && (dot[1] | 0x20) == 'n' && (dot[2] | 0x20) == 'd' && (dot[3] | 0x20) == 's' && dot[4] == 0)
        *dot = 0;
}

static const char* getErrorText(u32 error)
{
    switch (error)
    {
        case PARASITE_ERROR_NO_DLDI:            return "No DLDI driver from the launcher";
        case PARASITE_ERROR_SD_CARD:            return "Can't read the SD card";
        case PARASITE_ERROR_REAL_LOADER:        return "Pico Loader not found in /_pico/loader/";
        case PARASITE_ERROR_TRANSPARENT:        return "Turned off by /_pico/parasite-transparent";
        case PARASITE_ERROR_GAME_UNSUPPORTED:   return "Game not supported by the menu";
        case PARASITE_ERROR_NO_USRCHEAT:        return "/_pico/usrcheat.dat not found";
        case PARASITE_ERROR_GAME_NOT_FOUND:     return "Game not found in usrcheat.dat";
        case PARASITE_ERROR_OUT_OF_MEMORY:      return "Too many cheats for the menu";
        case PARASITE_ERROR_MENU_FILE:          return "Can't write /_pico/cheatmenu.bin";
        case PARASITE_ERROR_LOADER_UNSUPPORTED: return "This Pico Loader version is not supported by the menu";
        default:                                return "";
    }
}

/// @brief A step: its label, and its result as a chip, "..." while it is in progress (\p result is null and
///        \p reached), or nothing before it starts.
static void drawStep(u32 step, const char* label, bool reached, const char* result, u16 fill, u16 value)
{
    int y = STEPS_TOP + 4 + step * STEP_HEIGHT;
    gfx_drawText(FONT_BODY, TEXT_LEFT, y, label, color(reached ? RTS_MENU_COLOR_TEXT : RTS_MENU_COLOR_TEXT_VARIANT), 140);
    if (result)
        drawChip(CARD_RIGHT - 8, y + 1, result, fill, value);
    else if (reached)
        gfx_drawTextRight(FONT_BODY, CARD_RIGHT - 12, y, "...", color(RTS_MENU_COLOR_TEXT_VARIANT));
}

static void drawStatus(const parasite_mailbox_t* box)
{
    u32 step = box->step;
    u32 error = box->error;
    // An error before the cheat menu step stops the parasite. The reason why the cheat menu is off is only shown once
    // the arm9 part has decided, since it may still change.
    bool fatal = error != PARASITE_ERROR_NONE && step < PARASITE_STEP_CHEAT_MENU;
    bool showError = error != PARASITE_ERROR_NONE && step != PARASITE_STEP_CHEAT_MENU;
    // Decided like the real Pico Loader does (see saveStates_runsInDsiMode).
    bool dsiMode = box->gameDsiMode;
    bool done = step == PARASITE_STEP_DONE;
    drawHeader("DSInGameMenu", true, done ? (dsiMode ? "DSi mode" : "DS mode") : nullptr, color(RTS_MENU_COLOR_SELECTED),
        color(RTS_MENU_COLOR_ON_SELECTED));

    // The game.
    char name[256];
    getGameName(((const pload_header7_t*)box->launcherHeader)->loadParams.romPath, name, sizeof(name));
    gfx_fillRoundRect(CARD_LEFT, GAME_TOP, CARD_WIDTH, 42, 10, color(RTS_MENU_COLOR_CARD));
    gfx_drawText(FONT_SMALL, TEXT_LEFT, GAME_TOP + 2, "Game", color(RTS_MENU_COLOR_TEXT_VARIANT), 100);
    drawWrapped(FONT_BODY, TEXT_LEFT, GAME_TOP + 12, 13, name, color(RTS_MENU_COLOR_TEXT), CARD_WIDTH - 20, 2);

    // The steps.
    gfx_fillRoundRect(CARD_LEFT, STEPS_TOP, CARD_WIDTH, 50, 10, color(RTS_MENU_COLOR_CARD));
    static const char* const sLabels[] = { "SD card", "Pico Loader" };
    for (u32 i = PARASITE_STEP_SD_CARD; i < PARASITE_STEP_CHEAT_MENU; i++)
    {
        if (i < step)
            drawStep(i, sLabels[i], true, "OK", color(RTS_MENU_COLOR_PRIMARY), color(RTS_MENU_COLOR_ON_PRIMARY));
        else if (i == step && fatal)
            drawStep(i, sLabels[i], true, "Error", color(COLOR_ERROR), color(COLOR_ON_ERROR));
        else
            drawStep(i, sLabels[i], i == step, nullptr, 0, 0);
    }
    if (done)
    {
        char count[16];
        mini_snprintf(count, sizeof(count), box->cheatCount == 1 ? "%u cheat" : "%u cheats", box->cheatCount);
        if (error)
        {
            drawStep(PARASITE_STEP_CHEAT_MENU, "Cheat menu", true, "Off", color(RTS_MENU_COLOR_ACCENT),
                color(RTS_MENU_COLOR_ON_ACCENT));
        }
        else
        {
            drawStep(PARASITE_STEP_CHEAT_MENU, "Cheat menu", true, count, color(RTS_MENU_COLOR_PRIMARY),
                color(RTS_MENU_COLOR_ON_PRIMARY));
        }
    }
    else
    {
        drawStep(PARASITE_STEP_CHEAT_MENU, "Cheat menu", step == PARASITE_STEP_CHEAT_MENU, nullptr, 0, 0);
    }

    // The message: an error, or that the game starts.
    if (showError)
    {
        u16 fill = fatal ? color(COLOR_ERROR) : color(RTS_MENU_COLOR_ACCENT);
        u16 value = fatal ? color(COLOR_ON_ERROR) : color(RTS_MENU_COLOR_ON_ACCENT);
        gfx_fillRoundRect(CARD_LEFT, MESSAGE_TOP, CARD_WIDTH, 26, 8, fill);
        drawWrapped(FONT_SMALL, TEXT_LEFT - 4, MESSAGE_TOP + 2, 11, getErrorText(error), value, CARD_WIDTH - 16, 2);
    }
    else if (done)
    {
        gfx_drawTextCentered(FONT_BODY, GFX_WIDTH / 2, MESSAGE_TOP + 6, "Starting the game...",
            color(RTS_MENU_COLOR_PRIMARY), GFX_WIDTH - 16);
    }

    // The arm7 part loads the saved combination before the cheat menu step; until then box->hotkey is the default.
    if (step >= PARASITE_STEP_CHEAT_MENU && (!showError || box->installCheatMenu))
    {
        gfx_fillRect(0, HOTKEY_TOP - 5, GFX_WIDTH, 1, color(RTS_MENU_COLOR_CARD));
        u16 hintColor = color(RTS_MENU_COLOR_TEXT_VARIANT);
        gfx_drawText(FONT_SMALL, 10, HOTKEY_TOP + 1, "Menu", hintColor, 40);
        int rows = drawHotkey(40, HOTKEY_TOP, GFX_WIDTH - 8, box->hotkey);
        if (rows == 1)
            gfx_drawText(FONT_SMALL, 10, HINT_TOP, "Hold Down to change the hotkey", hintColor, GFX_WIDTH - 20);
    }
}

// ---- Drawing ----

static void drawScreen(const parasite_mailbox_t* box)
{
    for (int top = 0; top < GFX_HEIGHT; top += STRIP_ROWS)
    {
        gfx_setTarget(sStrip, top, STRIP_ROWS);
        gfx_fillRect(0, top, GFX_WIDTH, STRIP_ROWS, color(RTS_MENU_COLOR_BACKGROUND));
        if (sEditor.state != HotkeyEditor::IDLE && sEditor.state != HotkeyEditor::RETURNING)
            drawHotkeyEditor();
        else
            drawStatus(box);
        auto destination = (vu32*)(FRAMEBUFFER + top * GFX_WIDTH);
        auto source = (const u32*)sStrip;
        for (u32 i = 0; i < STRIP_ROWS * GFX_WIDTH / 2; i++)
            destination[i] = source[i];
    }
}

/// @brief Puts the logo on background 0 of the sub engine (the bottom screen), centered.
static void showLogo()
{
    REG_VRAMCNT_H = VRAMCNT_H_SUB_BG;
    // Tile 0 (8 words) is empty; the tiles of the logo follow.
    for (u32 i = 0; i < 8; i++)
        SUB_BG_VRAM[i] = 0;
    for (u32 i = 0; i < sizeof(kLogoTiles) / 4; i++)
        SUB_BG_VRAM[8 + i] = kLogoTiles[i];
    // 32x32 map entries, two per word.
    for (u32 row = 0; row < 32; row++)
    {
        for (u32 column = 0; column < 32; column += 2)
        {
            u32 entries[2];
            for (u32 j = 0; j < 2; j++)
            {
                u32 x = column + j - LOGO_TILE_LEFT;
                u32 y = row - LOGO_TILE_TOP;
                entries[j] = x < LOGO_TILES_PER_ROW && y < LOGO_TILES_PER_ROW ? 1 + y * LOGO_TILES_PER_ROW + x : 0;
            }
            LOGO_MAP[(row * 32 + column) / 2] = entries[0] | (entries[1] << 16);
        }
    }
    REG_BG0CNT_SUB = LOGO_MAP_BASE << 8;
}

void statusScreen_show()
{
    if (sShown)
        return;
    sShown = true;
    REG_VRAMCNT_B = VRAMCNT_B_LCDC;
    for (u32 i = 0; i < GFX_WIDTH * GFX_HEIGHT / 2; i++)
        ((vu32*)FRAMEBUFFER)[i] = 0;
    // The next update composes the screen, once the colors of the theme are there.
    sComposedStep = ~0u;
    REG_MASTER_BRIGHT = 0;
    REG_DISPCNT = DISPCNT_VRAM_B_DISPLAY;
    // The bottom screen shows the logo, black on black until the colors are there.
    for (u32 i = 0; i < 16; i++)
        PALETTE_BG_SUB[i] = 0;
    showLogo();
    REG_MASTER_BRIGHT_SUB = 0;
    REG_DISPCNT_SUB = DISPCNT_NORMAL | DISPCNT_BG0;
    REG_POWCNT = POWCNT_LCD | POWCNT_2D_MAIN | POWCNT_2D_SUB | POWCNT_MAIN_ON_TOP;
}

bool statusScreen_hotkeyActive()
{
    return sEditor.state != HotkeyEditor::IDLE;
}

void statusScreen_update(parasite_mailbox_t* box)
{
    while (REG_VCOUNT == 192);
    while (REG_VCOUNT != 192);
    if (!sShown)
        return;
    u32 step = box->step;
    u32 error = box->error;
    sEditor.Update(~REG_KEYINPUT & CHEAT_MENU_KEY_MASK, box);
    u32 hotkey = box->hotkey;
    u32 resetSeconds = sEditor.ResetSeconds();
    u32 exitReady = sEditor.ExitReady();
    if (step != sComposedStep || error != sComposedError || hotkey != sComposedHotkey ||
        (u32)sEditor.state != sComposedState || sEditor.candidate != sComposedCandidate ||
        resetSeconds != sComposedResetSeconds || exitReady != sComposedExitReady)
    {
        sComposedExitReady = exitReady;
        sComposedStep = step;
        sComposedError = error;
        sComposedHotkey = hotkey;
        sComposedState = sEditor.state;
        sComposedCandidate = sEditor.candidate;
        sComposedResetSeconds = resetSeconds;
        sDirty = true;
    }
    if (!sColorsLoaded)
    {
        if (!box->themeReady && error == PARASITE_ERROR_NONE && ++sThemeFrames < THEME_WAIT_FRAMES)
            return;
        loadColors(box);
    }
    if (sDirty)
    {
        sDirty = false;
        drawScreen(box);
    }
}
