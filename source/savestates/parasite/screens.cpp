// The screens that a save or load shows instead of the game (RTS_SCREEN_*), drawn with the colors of the theme of
// Pico Launcher and kept in RTS_MENU_SCREENS_PATH.
//
// The resident part has no room for fonts, so the parasite draws the screens before the game starts and the resident
// part only copies one to the screen. They are drawn again only when the colors change (another theme) or the file
// is missing.

#include "common.h"
#include <stdlib.h>
#include <string.h>
#include "ParasiteDefinitions.h"
#include "../common/gfx.h"
#include "../common/logo.h"
#include "screens.h"
#include "theme.h"

#define ICON_X                  128
#define ICON_Y                  64
#define ICON_RADIUS             26

typedef struct
{
    u32 magic;
    u32 version;
    u32 count;
    u16 colors[RTS_MENU_COLOR_COUNT + 2]; // the menu colors and the two error colors
} rts_screens_header_t;

enum
{
    ICON_DOWN,
    ICON_UP,
    ICON_CHECK,
    ICON_WARNING,
    ICON_CROSS
};

typedef struct
{
    const char* title;
    const char* detail;
    u8 icon;
} screen_t;

static const screen_t sScreens[RTS_SCREEN_COUNT] =
{
    { "Saving...", "Do not turn off the console", ICON_DOWN },
    { "Loading...", "Do not turn off the console", ICON_UP },
    { "Saved", "The state is in its slot", ICON_CHECK },
    { "Saved without the sound", "The sound part of this game could not be saved", ICON_WARNING },
    { "Loaded", "Back to the saved moment", ICON_CHECK },
    { "Loaded without the sound", "The sound part is not in this state", ICON_WARNING },
    { "Not saved", "The game was busy. Try again", ICON_WARNING },
    { "Could not save", "Check the SD card", ICON_CROSS },
    { "Could not load", "The slot is empty or from another version", ICON_CROSS },
    { "Could not load", "Reading the SD card failed. Turn off the console", ICON_CROSS },
};

static void stamp(int x, int y, int size, u16 color)
{
    gfx_fillRect(x - size / 2, y - size / 2, size, size, color);
}

/// @brief A thick line, as squares along it.
static void line(int x0, int y0, int x1, int y1, int size, u16 color)
{
    int steps = abs(x1 - x0) > abs(y1 - y0) ? abs(x1 - x0) : abs(y1 - y0);
    for (int i = 0; i <= steps; i++)
        stamp(x0 + (x1 - x0) * i / steps, y0 + (y1 - y0) * i / steps, size, color);
}

/// @brief An arrow down (or up) to the middle of the icon.
static void arrow(bool down, u16 color)
{
    int direction = down ? 1 : -1;
    gfx_fillRect(ICON_X - 2, down ? ICON_Y - 13 : ICON_Y - 2, 5, 15, color);
    for (int row = 0; row < 9; row++)
    {
        int width = 19 - 2 * row;
        gfx_fillRect(ICON_X - width / 2, ICON_Y + direction * (2 + row), width, 1, color);
    }
    gfx_fillRoundRect(ICON_X - 11, down ? ICON_Y + 13 : ICON_Y - 15, 23, 3, 1, color);
}

static void drawIcon(u32 icon, const u16* colors, u16 error, u16 onError)
{
    u16 fill, mark;
    switch (icon)
    {
        case ICON_CHECK:
            fill = colors[RTS_MENU_COLOR_PRIMARY];
            mark = colors[RTS_MENU_COLOR_ON_PRIMARY];
            break;
        case ICON_WARNING:
            fill = colors[RTS_MENU_COLOR_ACCENT];
            mark = colors[RTS_MENU_COLOR_ON_ACCENT];
            break;
        case ICON_CROSS:
            fill = error;
            mark = onError;
            break;
        default:
            fill = colors[RTS_MENU_COLOR_SELECTED];
            mark = colors[RTS_MENU_COLOR_ON_SELECTED];
            break;
    }
    gfx_fillRoundRect(ICON_X - ICON_RADIUS, ICON_Y - ICON_RADIUS, 2 * ICON_RADIUS, 2 * ICON_RADIUS, ICON_RADIUS, fill);
    switch (icon)
    {
        case ICON_DOWN:
        case ICON_UP:
            arrow(icon == ICON_DOWN, mark);
            break;
        case ICON_CHECK:
            line(ICON_X - 11, ICON_Y, ICON_X - 4, ICON_Y + 7, 5, mark);
            line(ICON_X - 4, ICON_Y + 7, ICON_X + 11, ICON_Y - 8, 5, mark);
            break;
        case ICON_WARNING:
            gfx_fillRoundRect(ICON_X - 3, ICON_Y - 14, 6, 18, 3, mark);
            gfx_fillRoundRect(ICON_X - 3, ICON_Y + 8, 6, 6, 3, mark);
            break;
        default:
            line(ICON_X - 9, ICON_Y - 9, ICON_X + 9, ICON_Y + 9, 5, mark);
            line(ICON_X + 9, ICON_Y - 9, ICON_X - 9, ICON_Y + 9, 5, mark);
            break;
    }
}

static void drawScreen(const screen_t* screen, const u16* colors, u16 error, u16 onError)
{
    gfx_fillRect(0, 0, GFX_WIDTH, GFX_HEIGHT, colors[RTS_MENU_COLOR_BACKGROUND]);
    drawIcon(screen->icon, colors, error, onError);
    gfx_drawTextCentered(FONT_TITLE, GFX_WIDTH / 2, 104, screen->title, colors[RTS_MENU_COLOR_TEXT], GFX_WIDTH - 16);
    gfx_drawTextCentered(FONT_BODY, GFX_WIDTH / 2, 124, screen->detail, colors[RTS_MENU_COLOR_TEXT_VARIANT],
        GFX_WIDTH - 16);
    // The logo and the name, centered together.
    int nameWidth = gfx_textWidth(FONT_BODY, "DSInGameMenu");
    int left = (GFX_WIDTH - (LOGO_14_SIZE + 5 + nameWidth)) / 2;
    gfx_drawMask(left, 170, LOGO_14_SIZE, LOGO_14_SIZE, kLogo14, colors[RTS_MENU_COLOR_PRIMARY]);
    gfx_drawText(FONT_BODY, left + LOGO_14_SIZE + 5, 170, "DSInGameMenu", colors[RTS_MENU_COLOR_OUTLINE], GFX_WIDTH);
}

bool screens_prepare(const u16* colors)
{
    alignas(4) u8 sector[RTS_SECTOR_SIZE] = { };
    auto header = (rts_screens_header_t*)sector;
    header->magic = RTS_SCREENS_MAGIC;
    header->version = RTS_SCREENS_VERSION;
    header->count = RTS_SCREEN_COUNT;
    memcpy(header->colors, colors, RTS_MENU_COLOR_COUNT * sizeof(u16));
    theme_getErrorColors(&header->colors[RTS_MENU_COLOR_COUNT], &header->colors[RTS_MENU_COLOR_COUNT + 1]);

    FIL file;
    if (f_open(&file, RTS_MENU_SCREENS_PATH, FA_OPEN_ALWAYS | FA_READ | FA_WRITE) != FR_OK)
        return false;
    u32 size = RTS_SCREENS_SECTORS * RTS_SECTOR_SIZE;
    alignas(4) u8 existing[RTS_SECTOR_SIZE];
    UINT done = 0;
    bool current = f_size(&file) >= size && f_read(&file, existing, sizeof(existing), &done) == FR_OK &&
        done == sizeof(existing) && memcmp(existing, sector, sizeof(sector)) == 0;
    bool ok = true;
    if (!current)
    {
        // The images are drawn in the scratch memory of the parasite, which is free at this point.
        auto pixels = (u16*)PARASITE_SCRATCH_ADDRESS;
        gfx_setTarget(pixels, 0, GFX_HEIGHT);
        u32 imageSize = GFX_WIDTH * GFX_HEIGHT * sizeof(u16);
        ok = f_lseek(&file, 0) == FR_OK && f_write(&file, sector, sizeof(sector), &done) == FR_OK &&
            done == sizeof(sector);
        for (u32 i = 0; ok && i < RTS_SCREEN_COUNT; i++)
        {
            drawScreen(&sScreens[i], header->colors, header->colors[RTS_MENU_COLOR_COUNT],
                header->colors[RTS_MENU_COLOR_COUNT + 1]);
            ok = f_write(&file, pixels, imageSize, &done) == FR_OK && done == imageSize;
        }
        ok = ok && f_sync(&file) == FR_OK;
    }
    f_close(&file);
    return ok;
}
