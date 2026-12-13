#pragma once

// Drawing in the style of Pico Launcher for DSInGameMenu: rounded shapes and anti-aliased text with the Noto Sans fonts
// of Pico Launcher (fonts.h), in 15-bit color with bit 15 set. Used by the in-game menu, the start screen of the
// parasite and the loading screens that the parasite prepares.
//
// Drawing goes to a target: rows sGfxTop to sGfxTop + sGfxRows of a screen GFX_WIDTH pixels wide, kept in sGfxPixels.
// The target can be the whole screen or a strip of it. Everything is clipped to the target; text also to the columns
// sGfxClipLeft to sGfxClipRight. Only shifts and multiplications are used: the menu has no division routines.

#include <nds/ndstypes.h>
#include "fonts.h"

#define GFX_WIDTH               256
#define GFX_HEIGHT              192

#define FONT_SMALL              0
#define FONT_BODY               1
#define FONT_TITLE              2

static u16* sGfxPixels;
static int sGfxTop;
static int sGfxRows;
static int sGfxClipLeft;
static int sGfxClipRight = GFX_WIDTH;

/// @brief Draws to rows \p top to \p top + \p rows of the screen, kept in \p pixels.
static inline void gfx_setTarget(u16* pixels, int top, int rows)
{
    sGfxPixels = pixels;
    sGfxTop = top;
    sGfxRows = rows;
}

/// @brief Mixes \p src over \p dst with \p weight from 0 (dst) to 256 (src). Shifts only: the menu has no division.
static inline u16 gfx_blend(u32 dst, u32 src, u32 weight)
{
    int r = dst & 31, g = (dst >> 5) & 31, b = (dst >> 10) & 31;
    r += (((int)(src & 31) - r) * (int)weight) >> 8;
    g += (((int)((src >> 5) & 31) - g) * (int)weight) >> 8;
    b += (((int)((src >> 10) & 31) - b) * (int)weight) >> 8;
    return 0x8000 | r | (g << 5) | (b << 10);
}

// ---- Shapes ----

/// @brief The pixels of row \p y in the target, or null if the row is not in it.
static inline u16* gfx_stripRow(int y)
{
    u32 row = y - sGfxTop;
    return row < (u32)sGfxRows ? &sGfxPixels[row * GFX_WIDTH] : 0;
}

static inline void gfx_fillRect(int x, int y, int w, int h, u16 value)
{
    if (x < 0) { w += x; x = 0; }
    if (x + w > GFX_WIDTH) w = GFX_WIDTH - x;
    int top = y > sGfxTop ? y : sGfxTop;
    int bottom = y + h < sGfxTop + sGfxRows ? y + h : sGfxTop + sGfxRows;
    for (int row = top; row < bottom; row++)
    {
        u16* line = gfx_stripRow(row) + x;
        for (int i = 0; i < w; i++)
            line[i] = value;
    }
}

/// @brief Coverage (0-4) of the pixel at (dx, dy) from the center of a corner of radius r, with 4 samples.
static inline u32 gfx_cornerCoverage(int dx, int dy, int r)
{
    u32 covered = 0;
    int limit = 4 * r * r;
    for (int sy = 0; sy < 2; sy++)
    {
        for (int sx = 0; sx < 2; sx++)
        {
            int px = 2 * dx + (sx ? 1 : -1) + 1;
            int py = 2 * dy + (sy ? 1 : -1) + 1;
            if (px * px + py * py <= limit)
                covered++;
        }
    }
    return covered;
}

static inline void gfx_fillRoundRect(int x, int y, int w, int h, int r, u16 value)
{
    if (2 * r > w)
        r = w / 2;
    if (2 * r > h)
        r = h / 2;
    gfx_fillRect(x, y + r, w, h - 2 * r, value);
    for (int row = 0; row < r; row++)
    {
        gfx_fillRect(x + r, y + row, w - 2 * r, 1, value);
        gfx_fillRect(x + r, y + h - 1 - row, w - 2 * r, 1, value);
        int dy = r - 1 - row;
        for (int col = 0; col < r; col++)
        {
            int dx = r - 1 - col;
            u32 coverage = gfx_cornerCoverage(dx, dy, r);
            if (coverage == 0)
                continue;
            int corners[4][2] = { { x + col, y + row }, { x + w - 1 - col, y + row },
                { x + col, y + h - 1 - row }, { x + w - 1 - col, y + h - 1 - row } };
            for (u32 i = 0; i < 4; i++)
            {
                int px = corners[i][0];
                u16* line = gfx_stripRow(corners[i][1]);
                if (!line || px < 0 || px >= GFX_WIDTH)
                    continue;
                line[px] = coverage == 4 ? value : gfx_blend(line[px], value, coverage * 64);
            }
        }
    }
}

/// @brief A rounded rectangle with a border of \p border pixels.
static inline void gfx_outlinedRoundRect(int x, int y, int w, int h, int r, int border, u16 borderColor, u16 fill)
{
    gfx_fillRoundRect(x, y, w, h, r, borderColor);
    gfx_fillRoundRect(x + border, y + border, w - 2 * border, h - 2 * border, r > border ? r - border : 0, fill);
}

/// @brief Darkens what is drawn so far in the target towards \p value, for a dialog.
static inline void gfx_scrim(u16 value, u32 weight)
{
    for (int i = 0; i < sGfxRows * GFX_WIDTH; i++)
        sGfxPixels[i] = gfx_blend(sGfxPixels[i], value, weight);
}

// ---- Text ----

static inline const u8* gfx_fontMap(u32 font)
{
    return font == FONT_SMALL ? kFont_small_map : font == FONT_BODY ? kFont_body_map : kFont_title_map;
}

static inline const font_glyph_t* gfx_fontGlyphs(u32 font)
{
    return font == FONT_SMALL ? kFont_small_glyphs : font == FONT_BODY ? kFont_body_glyphs : kFont_title_glyphs;
}

static inline const u8* gfx_fontData(u32 font)
{
    return font == FONT_SMALL ? kFont_small_data : font == FONT_BODY ? kFont_body_data : kFont_title_data;
}

static inline int gfx_fontHeight(u32 font)
{
    return font == FONT_SMALL ? FONT_SMALL_ASCEND + FONT_SMALL_DESCEND + 1 :
        font == FONT_BODY ? FONT_BODY_ASCEND + FONT_BODY_DESCEND + 1 : FONT_TITLE_ASCEND + FONT_TITLE_DESCEND + 1;
}

static inline const font_glyph_t* gfx_findGlyph(u32 font, u8 c)
{
    const u8* map = gfx_fontMap(font);
    u32 index = c >= FONT_FIRST_CHAR ? map[c - FONT_FIRST_CHAR] : 0;
    if (index == 0)
        index = map['?' - FONT_FIRST_CHAR];
    return &gfx_fontGlyphs(font)[index - 1];
}

static inline int gfx_glyphAdvance(const font_glyph_t* glyph)
{
    return glyph->left + glyph->width + glyph->right;
}

static inline int gfx_textWidth(u32 font, const char* text)
{
    int width = 0;
    while (*text)
        width += gfx_glyphAdvance(gfx_findGlyph(font, (u8)*text++));
    return width;
}

/// @brief Draws a bitmap of 4-bit coverage in \p value: two pixels per byte, the left one in the low nibble, and
///        (width + 1) / 2 bytes per row. The glyphs of the fonts and the logo (logo.h) are stored like this.
static inline void gfx_drawMask(int x, int y, int width, int height, const u8* data, u16 value)
{
    int stride = (width + 1) >> 1;
    for (int row = 0; row < height; row++)
    {
        u16* line = gfx_stripRow(y + row);
        if (!line)
            continue;
        for (int col = 0; col < width; col++)
        {
            u32 coverage = data[row * stride + (col >> 1)];
            coverage = (col & 1) ? coverage >> 4 : coverage & 15;
            int px = x + col;
            if (coverage == 0 || px < sGfxClipLeft || px >= sGfxClipRight)
                continue;
            line[px] = coverage == 15 ? value : gfx_blend(line[px], value, coverage * 17);
        }
    }
}

static inline void gfx_drawGlyph(u32 font, const font_glyph_t* glyph, int x, int y, u16 value)
{
    gfx_drawMask(x, y + glyph->top, glyph->width, glyph->height, gfx_fontData(font) + glyph->dataOffset, value);
}

/// @brief Draws \p text with its line starting at \p y. If it is wider than \p maxWidth, it ends with "...".
static inline void gfx_drawText(u32 font, int x, int y, const char* text, u16 value, int maxWidth)
{
    bool cut = gfx_textWidth(font, text) > maxWidth;
    int room = cut ? maxWidth - 3 * gfx_glyphAdvance(gfx_findGlyph(font, '.')) : maxWidth;
    while (*text)
    {
        const font_glyph_t* glyph = gfx_findGlyph(font, (u8)*text++);
        int advance = gfx_glyphAdvance(glyph);
        if (advance > room)
            break;
        room -= advance;
        gfx_drawGlyph(font, glyph, x + glyph->left, y, value);
        x += advance;
    }
    if (cut)
    {
        for (u32 i = 0; i < 3; i++)
        {
            const font_glyph_t* dot = gfx_findGlyph(font, '.');
            gfx_drawGlyph(font, dot, x + dot->left, y, value);
            x += gfx_glyphAdvance(dot);
        }
    }
}

static inline void gfx_drawTextCentered(u32 font, int centerX, int y, const char* text, u16 value, int maxWidth)
{
    int width = gfx_textWidth(font, text);
    if (width > maxWidth)
        width = maxWidth;
    gfx_drawText(font, centerX - width / 2, y, text, value, maxWidth);
}

static inline void gfx_drawTextRight(u32 font, int right, int y, const char* text, u16 value)
{
    gfx_drawText(font, right - gfx_textWidth(font, text), y, text, value, GFX_WIDTH);
}
