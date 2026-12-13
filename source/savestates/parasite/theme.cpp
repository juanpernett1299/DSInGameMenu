// Colors of the in-game menu from the theme of Pico Launcher.
//
// Pico Launcher keeps the name of its theme in /_pico/settings.json, and each theme has a theme.json with its primary
// color and whether it is dark. Like Pico Launcher, the colors of the menu are derived from them with the Material
// Design 3 color utilities (material/, Apache License 2.0), so that the menu matches the launcher.

#include "common.h"
#include <string.h>
#include "material/palettes/core.h"
#include "material/scheme/scheme.h"
#include "theme.h"

#define SETTINGS_PATH       "/_pico/settings.json"
#define THEMES_DIRECTORY    "/_pico/themes/"
#define DEFAULT_THEME       "material"
#define JSON_MAX_SIZE       4096

using namespace material_color_utilities;

// The error colors (container and its text) of the default theme, approximated.
static u16 sErrorColor = 0xEF7F;
static u16 sOnErrorColor = 0x8428;
// The colors are computed once: the status screen needs them first, then the menu.
static bool sComputed;
static u16 sColors[RTS_MENU_COLOR_COUNT];
static u32 sJsonSize;
static char sJson[JSON_MAX_SIZE + 1];

static bool readJson(const char* path)
{
    sJsonSize = 0;
    FIL file;
    if (f_open(&file, path, FA_READ) != FR_OK)
        return false;
    UINT read = 0;
    bool ok = f_read(&file, sJson, JSON_MAX_SIZE, &read) == FR_OK;
    f_close(&file);
    sJsonSize = ok ? read : 0;
    sJson[sJsonSize] = 0;
    return ok;
}

/// @brief Returns the text after the colon of the given key in sJson, or null. The files of Pico Launcher are simple
///        enough that the first occurrence of the quoted key is the key.
static const char* findValue(const char* key, const char* start = sJson)
{
    char quoted[40];
    u32 length = strlen(key);
    if (length + 3 > sizeof(quoted))
        return nullptr;
    quoted[0] = '"';
    memcpy(quoted + 1, key, length);
    quoted[length + 1] = '"';
    quoted[length + 2] = 0;
    const char* found = strstr(start, quoted);
    if (!found)
        return nullptr;
    const char* colon = strchr(found + length + 2, ':');
    if (!colon)
        return nullptr;
    colon++;
    while (*colon == ' ' || *colon == '\t' || *colon == '\r' || *colon == '\n')
        colon++;
    return colon;
}

static bool readString(const char* key, char* value, u32 size)
{
    const char* text = findValue(key);
    if (!text || *text != '"')
        return false;
    text++;
    u32 length = 0;
    while (text[length] && text[length] != '"' && length + 1 < size)
    {
        value[length] = text[length];
        length++;
    }
    value[length] = 0;
    return text[length] == '"' && length != 0;
}

static int readNumber(const char* key, const char* start, int fallback)
{
    const char* text = findValue(key, start);
    if (!text || *text < '0' || *text > '9')
        return fallback;
    int value = 0;
    while (*text >= '0' && *text <= '9')
        value = value * 10 + (*text++ - '0');
    return value > 255 ? 255 : value;
}

static u16 toBgr555(Argb color)
{
    return 0x8000 | (RedFromInt(color) >> 3) | ((GreenFromInt(color) >> 3) << 5) | ((BlueFromInt(color) >> 3) << 10);
}

static void computeColors(u16* colors);

void theme_getMenuColors(u16* colors)
{
    if (!sComputed)
    {
        computeColors(sColors);
        sComputed = true;
    }
    memcpy(colors, sColors, sizeof(sColors));
}

static void computeColors(u16* colors)
{
    // The default theme of Pico Launcher.
    char name[64] = DEFAULT_THEME;
    int red = 138, green = 217, blue = 255;
    bool dark = false;
    if (readJson(SETTINGS_PATH))
        readString("theme", name, sizeof(name));
    bool safeName = strchr(name, '/') == nullptr && strchr(name, '\\') == nullptr && strcmp(name, "..") != 0;
    char path[sizeof(THEMES_DIRECTORY) + sizeof(name) + 16];
    if (safeName && strlen(name) + sizeof(THEMES_DIRECTORY) + 12 < sizeof(path))
    {
        strcpy(path, THEMES_DIRECTORY);
        strcat(path, name);
        strcat(path, "/theme.json");
        if (readJson(path))
        {
            const char* primary = findValue("primaryColor");
            if (primary)
            {
                red = readNumber("r", primary, red);
                green = readNumber("g", primary, green);
                blue = readNumber("b", primary, blue);
            }
            const char* darkValue = findValue("darkTheme");
            dark = darkValue && strncmp(darkValue, "true", 4) == 0;
        }
    }

    CorePalette palette = CorePalette::Of(ArgbFromRgb(red, green, blue));
    Scheme scheme = dark ? MaterialDarkColorSchemeFromPalette(palette) : MaterialLightColorSchemeFromPalette(palette);
    colors[RTS_MENU_COLOR_BACKGROUND] = toBgr555(palette.neutral().get(dark ? 12.0 : 98.0));
    colors[RTS_MENU_COLOR_CARD] = toBgr555(palette.neutral().get(dark ? 22.0 : 92.0));
    colors[RTS_MENU_COLOR_SELECTED] = toBgr555(scheme.secondary_container);
    colors[RTS_MENU_COLOR_ON_SELECTED] = toBgr555(scheme.on_secondary_container);
    colors[RTS_MENU_COLOR_PRIMARY] = toBgr555(scheme.primary);
    colors[RTS_MENU_COLOR_ON_PRIMARY] = toBgr555(scheme.on_primary);
    colors[RTS_MENU_COLOR_TEXT] = toBgr555(scheme.on_surface);
    colors[RTS_MENU_COLOR_TEXT_VARIANT] = toBgr555(scheme.on_surface_variant);
    colors[RTS_MENU_COLOR_OUTLINE] = toBgr555(scheme.outline);
    colors[RTS_MENU_COLOR_ACCENT] = toBgr555(scheme.tertiary_container);
    colors[RTS_MENU_COLOR_ON_ACCENT] = toBgr555(scheme.on_tertiary_container);
    colors[RTS_MENU_COLOR_SCRIM] = toBgr555(palette.neutral().get(dark ? 70.0 : 30.0));
    sErrorColor = toBgr555(scheme.error_container);
    sOnErrorColor = toBgr555(scheme.on_error_container);
}

void theme_getErrorColors(u16* error, u16* onError)
{
    *error = sErrorColor;
    *onError = sOnErrorColor;
}
