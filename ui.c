/* =====================================================================
 * ui.c - UI-Toolkit: 5x8-Bitmap-Font + Panel/Frame/Button/Text-Widgets.
 *
 * Font: eigene 5x8-Glyphen (A-Z, 0-9, Ä Ö Ü ß, Satzzeichen), pro
 * Zeichen eine Textur via CreateImageFromPixels; Kleinbuchstaben und
 * Umlaute werden auf die Groß-Glyphen gefaltet. Farbe via DrawImageTint.
 * ===================================================================== */

#include "ui.h"
#include "sdl_wrapper.h"
#include <string.h>
#include <stdlib.h>

/* ---------------------------------------------------------------- Font
 * GlyphTable: 8 Zeilen à 5 Spalten ('#'=Pixel), Zeilen durch '|' getrennt.
 * Zeile 0 ist die Umlaut-Zone (leer; für Ä/Ö/Ü = zwei Punkte).
 * GlyphChars: die Codepoints in GENAU derselben Reihenfolge (UTF-8).
 */
static const char *GlyphTable[] = {
    ".....|.....|.....|.....|.....|.....|.....|.....", /* ' ' 0x20 */
    ".....|.###.|#...#|#...#|#####|#...#|#...#|#...#", /* A */
    ".....|####.|#...#|#...#|####.|#...#|#...#|####.", /* B */
    ".....|.###.|#...#|#....|#....|#....|#...#|.###.", /* C */
    ".....|####.|#...#|#...#|#...#|#...#|#...#|####.", /* D */
    ".....|#####|#....|#....|####.|#....|#....|#####", /* E */
    ".....|#####|#....|#....|####.|#....|#....|#....", /* F */
    ".....|.###.|#...#|#....|#.###|#...#|#...#|.###.", /* G */
    ".....|#...#|#...#|#...#|#####|#...#|#...#|#...#", /* H */
    ".....|#####|..#..|..#..|..#..|..#..|..#..|#####", /* I */
    ".....|..###|...#.|...#.|...#.|#..#.|#..#.|.##..", /* J */
    ".....|#...#|#..#.|#.#..|##...|#.#..|#..#.|#...#", /* K */
    ".....|#....|#....|#....|#....|#....|#....|#####", /* L */
    ".....|#...#|##.##|#.#.#|#.#.#|#...#|#...#|#...#", /* M */
    ".....|#...#|##..#|#.#.#|#..##|#...#|#...#|#...#", /* N */
    ".....|.###.|#...#|#...#|#...#|#...#|#...#|.###.", /* O */
    ".....|####.|#...#|#...#|####.|#....|#....|#....", /* P */
    ".....|.###.|#...#|#...#|#...#|#.#.#|#..#.|.##.#", /* Q */
    ".....|####.|#...#|#...#|####.|#.#..|#..#.|#...#", /* R */
    ".....|.###.|#...#|#....|.###.|....#|#...#|.###.", /* S */
    ".....|#####|..#..|..#..|..#..|..#..|..#..|..#..", /* T */
    ".....|#...#|#...#|#...#|#...#|#...#|#...#|.###.", /* U */
    ".....|#...#|#...#|#...#|#...#|#...#|.#.#.|..#..", /* V */
    ".....|#...#|#...#|#...#|#.#.#|#.#.#|##.##|#...#", /* W */
    ".....|#...#|#...#|.#.#.|..#..|.#.#.|#...#|#...#", /* X */
    ".....|#...#|#...#|.#.#.|..#..|..#..|..#..|..#..", /* Y */
    ".....|#####|....#|...#.|..#..|.#...|#....|#####", /* Z */
    ".....|.###.|#...#|#..##|#.#.#|##..#|#...#|.###.", /* 0 */
    ".....|..#..|.##..|..#..|..#..|..#..|..#..|.###.", /* 1 */
    ".....|.###.|#...#|....#|...#.|..#..|.#...|#####", /* 2 */
    ".....|#####|...#.|..#..|...#.|....#|#...#|.###.", /* 3 */
    ".....|...#.|..##.|.#.#.|#..#.|#####|...#.|...#.", /* 4 */
    ".....|#####|#....|####.|....#|....#|#...#|.###.", /* 5 */
    ".....|..##.|.#...|#....|####.|#...#|#...#|.###.", /* 6 */
    ".....|#####|....#|...#.|..#..|.#...|.#...|.#...", /* 7 */
    ".....|.###.|#...#|#...#|.###.|#...#|#...#|.###.", /* 8 */
    ".....|.###.|#...#|#...#|.####|....#|...#.|.##..", /* 9 */
    ".#.#.|.###.|#...#|#...#|#####|#...#|#...#|#...#", /* Ä = Punkte + A-Korpus */
    ".#.#.|.###.|#...#|#...#|#...#|#...#|#...#|.###.", /* Ö = Punkte + O-Korpus */
    ".#.#.|#...#|#...#|#...#|#...#|#...#|#...#|.###.", /* Ü = Punkte + U-Korpus */
    ".....|.##..|#..#.|#..#.|.##..|#..#.|#..#.|.##..", /* ß (Platzhalter-Korpus) */
    ".....|.....|.....|.....|.....|.....|..#..|.....", /* . */
    ".....|.....|.....|.....|.....|.....|..#..|.#...", /* , */
    ".....|.....|.....|..#..|.....|.....|..#..|.....", /* : */
    ".....|.....|.....|.....|.###.|.....|.....|.....", /* - */
    ".....|....#|...#.|..#..|.#...|.#...|#....|.....", /* / */
    ".....|..##.|.#...|#....|#....|.#...|..##.|.....", /* ( */
    ".....|.##..|...#.|....#|....#|...#.|.##..|.....", /* ) */
    ".....|..#..|..#..|..#..|..#..|..#..|.....|..#..", /* ! */
    ".....|..#..|..#..|.....|.....|.....|.....|.....", /* ' */
    ".....|.###.|#...#|....#|...#.|..#..|.....|..#..", /* ? */
};

/* Codepoints in GENAU GlyphTable-Reihenfolge (UTF-8):
 * ' ', A-Z, 0-9, Ä Ö Ü ß, . , : - / ( ) ' ! ?  */
static const char GlyphChars[] =
    " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"
    "\xC3\x84\xC3\x96\xC3\x9C\xC3\x9F"
    ".,:.-/()'!?";

#define GLYPH_W 5
#define GLYPH_H 8
#define GLYPH_COUNT ((int)(sizeof(GlyphTable)/sizeof(GlyphTable[0])))

static int  GlyphMap[256];        /* codepoint -> GlyphTable-Index, -1 */
static int  GlyphTexByIndex[GLYPH_COUNT];
static double UI_scaleD = 1.0;
static int UIMouseX = -1, UIMouseY = -1;

static int ClickQueue[64];
static int ClickQueueN = 0;

static int DecodeUTF8(const unsigned char *s, int *len)
{
    if ((s[0] & 0x80) == 0) { *len = 1; return s[0]; }
    if ((s[0] & 0xE0) == 0xC0 && (s[1] & 0xC0) == 0x80) {
        *len = 2; return ((s[0] & 0x1F) << 6) | (s[1] & 0x3F);
    }
    *len = 1; return '?';
}

static int BuildGlyphTexture(int index)
{
    const char *shape = GlyphTable[index];
    unsigned char px[GLYPH_W * GLYPH_H * 4];
    for (int row = 0; row < GLYPH_H; row++) {
        const char *r = shape + row * 6; /* 5 zeichen + '|' */
        for (int col = 0; col < GLYPH_W; col++) {
            int on = (r[col] == '#');
            unsigned char *p = &px[(row * GLYPH_W + col) * 4];
            p[0] = on ? 255 : 0;
            p[1] = on ? 255 : 0;
            p[2] = on ? 255 : 0;
            p[3] = on ? 255 : 0;
        }
    }
    return CreateImageFromPixels(GLYPH_W, GLYPH_H, px);
}

void UI_Init(void)
{
    for (int i = 0; i < 256; i++) GlyphMap[i] = -1;

    const unsigned char *gc = (const unsigned char *)GlyphChars;
    int pos = 0;
    for (int gi = 0; gi < GLYPH_COUNT && gc[pos]; gi++) {
        int len; int cp = DecodeUTF8(gc + pos, &len);
        pos += len;
        if (cp < 256 && GlyphMap[cp] < 0) GlyphMap[cp] = gi;
        GlyphTexByIndex[gi] = BuildGlyphTexture(gi);
    }
    /* Kleinbuchstaben + Umlaute auf die Groß-Glyphen falten */
    for (int c = 'a'; c <= 'z'; c++) GlyphMap[c] = GlyphMap[c - 32];
    GlyphMap[0xE4] = GlyphMap[0xC4]; /* ä -> Ä */
    GlyphMap[0xF6] = GlyphMap[0xD6]; /* ö -> Ö */
    GlyphMap[0xFC] = GlyphMap[0xDC]; /* ü -> Ü */
    /* ß (0xDF) zeigt auf seinen space-fallback-Glyphen-Eintrag; das ist ok */
}

static int SX(double v) { return (int)(v * UI_scaleD); }

void UI_SetScale(double s) { UI_scaleD = s; }
void UI_SetMouse(int x, int y) { UIMouseX = x; UIMouseY = y; }

void UI_Panel(int x, int y, int w, int h, int colorRGB)
{
    FillRect(SX(x), SX(y), SX(w), SX(h),
             RGBA((colorRGB >> 16) & 0xFF, (colorRGB >> 8) & 0xFF, colorRGB & 0xFF, 255));
}

void UI_Frame(int x, int y, int w, int h, int t, int colorRGB)
{
    int c = RGBA((colorRGB >> 16) & 0xFF, (colorRGB >> 8) & 0xFF, colorRGB & 0xFF, 255);
    FillRect(SX(x), SX(y), SX(w), SX(t), c);
    FillRect(SX(x), SX(y + h - t), SX(w), SX(t), c);
    FillRect(SX(x), SX(y), SX(t), SX(h), c);
    FillRect(SX(x + w - t), SX(y), SX(t), SX(h), c);
}

int UI_TextWidth(int size, const char *text)
{
    int n = 0;
    const unsigned char *p = (const unsigned char *)text;
    while (*p) { int len; DecodeUTF8(p, &len); p += len; n++; }
    return n > 0 ? n * 6 * size - size : 0;
}

void UI_Text(int x, int y, int size, int colorRGB, const char *text)
{
    int c = RGBA((colorRGB >> 16) & 0xFF, (colorRGB >> 8) & 0xFF, colorRGB & 0xFF, 255);
    const unsigned char *p = (const unsigned char *)text;
    int gx = 0;
    while (*p) {
        int len; int cp = DecodeUTF8(p, &len);
        p += len;
        int idx = (cp < 256) ? GlyphMap[cp] : -1;
        if (idx >= 0 && GlyphTexByIndex[idx]) {
            int tex = GlyphTexByIndex[idx];
            DrawImageTint(tex, SX(x + gx * 6 * size), SX(y),
                          GLYPH_W * size, GLYPH_H * size, c);
        }
        gx++;
    }
}

void UI_PushClick(int id)
{
    if (ClickQueueN < (int)(sizeof(ClickQueue) / sizeof(ClickQueue[0])))
        ClickQueue[ClickQueueN++] = id;
}

int UI_PopClick(void)
{
    if (ClickQueueN <= 0) return -1;
    return ClickQueue[--ClickQueueN]; /* LIFO: oberstes Widget zuerst */
}

void UI_ClearClicks(void) { ClickQueueN = 0; }

static int MouseIn(int x, int y, int w, int h)
{
    if (UIMouseX < 0) return 0;
    return (UIMouseX >= x && UIMouseX < x + w && UIMouseY >= y && UIMouseY < y + h);
}

/* Widget-Farben */
#define UI_BG        0x2B2B3B
#define UI_BG_HOT    0x4A4A6A
#define UI_BORDER    0x8A8AA8

int UI_Button(int x, int y, int w, int h, const char *label, int size, int id)
{
    int hover = MouseIn(x, y, w, h);
    int clicked = 0;
    UI_Panel(x, y, w, h, hover ? UI_BG_HOT : UI_BG);
    UI_Frame(x, y, w, h, 2, hover ? UI_ACCENT : UI_BORDER);
    int tw = UI_TextWidth(size, label);
    UI_Text(x + (w - tw) / 2, y + (h - 8 * size) / 2 + size, size,
            hover ? UI_ACCENT : UI_TEXT, label);
    if (hover && GetMousePressed(1)) { UI_PushClick(id); clicked = 1; }
    return clicked;
}