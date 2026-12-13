/* =====================================================================
 * test_font.c - deterministischer Font-Check: ui.c wird direkt
 * inkludiert, SDL-Funktionen gestubbt; die Glyphen-Bitmaps werden als
 * ASCII-Art dumped. So ist der Font prüfbar OHNE SDL-Fenster.
 * ===================================================================== */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

/* ---- SDL-Wrapper-Stubs (Signaturen wie sdl_wrapper.h) ---- */
static unsigned char *StubPx[64];
static int StubW[64], StubH[64];
int RGBA(int r, int g, int b, int alpha) { (void)alpha; return (r<<16)|(g<<8)|b; }
int CreateImageFromPixels(int w, int h, const void *rgba)
{
    int id = (int)(sizeof(StubPx)/sizeof(StubPx[0])) - 1;
    for (int i = 0; i < (int)(sizeof(StubPx)/sizeof(StubPx[0])); i++)
        if (!StubPx[i]) { id = i; break; }
    if (id < 0 || id >= (int)(sizeof(StubPx)/sizeof(StubPx[0]))) return 0;
    StubPx[id] = malloc((size_t)w * h * 4);
    memcpy(StubPx[id], rgba, (size_t)w * h * 4);
    StubW[id] = w; StubH[id] = h;
    return id + 1; /* IDs in ui.c: 0 = failure */
}
void FillRect(int x, int y, int w, int h, int c) { (void)x;(void)y;(void)w;(void)h;(void)c; }
void DrawImageTint(int imageID, int x, int y, int w, int h, int c) { (void)imageID;(void)x;(void)y;(void)w;(void)h;(void)c; }
int GetMousePressed(int button) { (void)button; return 0; }

/* ---- ui.c komplett inkludieren (Font-Tabellen + Logik) ---- */
#define UI_H_INCLUDED_STUB 1
#include "../ui.c"

static void DumpGlyph(int cp)
{
    int idx = GlyphMap[cp & 0xFF];
    printf("cp=%3d '%c' idx=%d\n", cp, cp, idx);
    if (idx < 0) return;
    int tex = GlyphTexByIndex[idx];
    if (tex <= 0 || !StubPx[tex - 1]) { printf("  (keine Textur)\n"); return; }
    for (int row = 0; row < GLYPH_H; row++) {
        printf("  ");
        for (int col = 0; col < GLYPH_W; col++) {
            const unsigned char *p = &StubPx[tex - 1][(row * GLYPH_W + col) * 4];
            printf("%c", p[3] ? '#' : '.');
        }
        printf("\n");
    }
}

int main(void)
{
    UI_Init();
    printf("=== Glyphen A D R I C ===\n");
    const char *s = "ADRIC";
    for (const char *p = s; *p; p++) DumpGlyph((unsigned char)*p);
    printf("=== Glyphen B U N H L E ===\n");
    s = "BUNHLE";
    for (const char *p = s; *p; p++) DumpGlyph((unsigned char)*p);
    printf("=== Text-Metriik: UI_TextWidth(2,\"ALDRIC\")=%d ===\n", UI_TextWidth(2, "ALDRIC"));
    printf("=== UTF-8: UI_TextWidth(2,\"Flügel\")=%d ===\n", UI_TextWidth(2, "Flügel"));
    return 0;
}