/* =====================================================================
 * art.c - Prozedurale Texturen für PanoptAI (ALLE Grafiken hier).
 *
 * Pixel-Format intern: uint32 = (A<<24)|(B<<16)|(G<<8)|R
 * -> auf Little-Endian Speicherreihenfolge R,G,B,A = RGBA32, was
 *    CreateImageFromPixels() direkt erwartet (kein BSwap noetig).
 * ===================================================================== */
#include "art.h"
#include "items.h"
#include "sdl_wrapper.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdint.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define PX(r,g,b,a) (((uint32_t)(a)<<24)|((uint32_t)(b)<<16)|((uint32_t)(g)<<8)|(uint32_t)(r))
#define PXR(v) ((v)&0xFFu)
#define PXG(v) (((v)>>8)&0xFFu)
#define PXB(v) (((v)>>16)&0xFFu)
#define PXA(v) (((v)>>24)&0xFFu)

/* ---------- Canvas ---------- */

typedef struct { int w, h; uint32_t *px; } ArtCv;

static ArtCv cv_new(int w, int h) {
    ArtCv c; c.w = w; c.h = h;
    c.px = (uint32_t*)calloc((size_t)w * (size_t)h, sizeof(uint32_t));
    return c;
}
static void cv_free(ArtCv c) { free(c.px); }

static inline void cv_set(ArtCv c, int x, int y, uint32_t p) {
    if ((unsigned)x < (unsigned)c.w && (unsigned)y < (unsigned)c.h) c.px[y * c.w + x] = p;
}

/* Src-Over-Alpha-Blending (ganzzahlig). */
static void cv_blend(ArtCv c, int x, int y, uint32_t p) {
    if ((unsigned)x >= (unsigned)c.w || (unsigned)y >= (unsigned)c.h) return;
    uint32_t d = c.px[y * c.w + x];
    unsigned sr = PXR(p), sg = PXG(p), sb = PXB(p), sa = PXA(p);
    unsigned dr = PXR(d), dg = PXG(d), db = PXB(d), da = PXA(d);
    if (sa == 255) { c.px[y * c.w + x] = p; return; }
    if (sa == 0) return;
    unsigned ao = sa + (da * (255 - sa)) / 255;
    unsigned r = (sr * sa + dr * da * (255 - sa)) / 255;
    unsigned g = (sg * sa + dg * da * (255 - sa)) / 255;
    unsigned b = (sb * sa + db * da * (255 - sa)) / 255;
    if (ao == 0) { c.px[y * c.w + x] = 0; return; }
    /* bei ao>0 normalisieren (straight alpha) */
    r = (r * 255) / ao; g = (g * 255) / ao; b = (b * 255) / ao;
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
    c.px[y * c.w + x] = PX((int)r, (int)g, (int)b, (int)ao);
}

static uint32_t mix(uint32_t a, uint32_t b, double t) {
    /* KANAEL int: unsigned-Differenz (br-ar) wruecke sonst uber und
     * (int)(...) ueber INT_MAX => UB (weiss/schwarz-Hausern). */
    int ar=PXR(a),ag=PXG(a),ab=PXB(a),aa=PXA(a);
    int br=PXR(b),bg=PXG(b),bb=PXB(b),ba=PXA(b);
    return PX((int)(ar+(br-ar)*t),(int)(ag+(bg-ag)*t),(int)(ab+(bb-ab)*t),
              (int)(aa+(ba-aa)*t));
}
static uint32_t darken(uint32_t c, double f) { return mix(c, 0x00000000u, f); }
static uint32_t lighten(uint32_t c, double f) { return mix(c, 0xFF000000u, f); }

/* ---------- Form-Primitive ---------- */

static void fill_rect(ArtCv c, int x, int y, int w, int h, uint32_t p) {
    for (int j = y; j < y + h; j++)
        for (int i = x; i < x + w; i++) cv_set(c, i, j, p);
}

static void v_gradient(ArtCv c, int x, int y, int w, int h, uint32_t top, uint32_t bottom) {
    for (int j = 0; j < h; j++) {
        uint32_t p = (h <= 1) ? top : mix(top, bottom, (double)j / (double)(h - 1));
        for (int i = 0; i < w; i++) cv_set(c, x + i, y + j, p);
    }
}

static void ellipse_fill(ArtCv c, int cx, int cy, int rx, int ry, uint32_t p) {
    if (rx < 1) rx = 1;
    if (ry < 1) ry = 1;
    for (int j = -ry; j <= ry; j++) {
        double t = (double)j / (double)ry;
        int hw = (int)(rx * sqrt(1.0 - t * t) + 0.5);
        for (int i = -hw; i <= hw; i++) cv_set(c, cx + i, cy + j, p);
    }
}

static void circle_fill(ArtCv c, int cx, int cy, int r, uint32_t p) {
    ellipse_fill(c, cx, cy, r, r, p);
}

/* Weicher Glow: Alpha faellt quadratisch vom Zentrum ab. */
static void glow_disc(ArtCv c, int cx, int cy, int r, uint32_t p, int baseA) {
    if (r < 1) return;
    for (int j = -r; j <= r; j++) {
        for (int i = -r; i <= r; i++) {
            double d = sqrt((double)i * i + (double)j * j) / (double)r;
            if (d > 1.0) continue;
            double f = 1.0 - d; f *= f;
            int a = (int)(baseA * f + 0.5);
            if (a <= 0) continue;
            uint32_t q = PX(PXR(p), PXG(p), PXB(p), a);
            cv_blend(c, cx + i, cy + j, q);
        }
    }
}

/* Radialer Farbverlauf (für Kugeln/Orbs). */
static void radial_disc(ArtCv c, int cx, int cy, int r, uint32_t inner, uint32_t outer) {
    for (int j = -r; j <= r; j++) {
        for (int i = -r; i <= r; i++) {
            double d = sqrt((double)i * i + (double)j * j) / (double)r;
            if (d > 1.0) continue;
            cv_set(c, cx + i, cy + j, mix(inner, outer, d));
        }
    }
}

/* Dicke Linie: gestempelte Kreise entlang des Pfads (runde Enden). */
static void thick_line(ArtCv c, int x0, int y0, int x1, int y1, int thick, uint32_t p) {
    int r = thick / 2; if (r < 1) r = 1;
    int dx = x1 - x0, dy = y1 - y0;
    int steps = (int)(1.5 * sqrt((double)dx * dx + (double)dy * dy)) + 1;
    if (steps < 1) steps = 1;
    for (int s = 0; s <= steps; s++) {
        double t = (double)s / (double)steps;
        circle_fill(c, (int)(x0 + dx * t + 0.5), (int)(y0 + dy * t + 0.5), r, p);
    }
}

/* Polygon-Scanline-Fuellung (Even-Odd). pts: Array von (x,y)-Paaren. */
static void poly_fill(ArtCv c, const int *pts, int n, uint32_t p) {
    if (n < 3) return;
    int miny = pts[1], maxy = pts[1];
    for (int i = 0; i < n; i++) {
        int y = pts[2 * i + 1];
        if (y < miny) miny = y;
        if (y > maxy) maxy = y;
    }
    int *xs = (int*)malloc(sizeof(int) * ((n + 2) / 2 + 2));
    for (int y = miny; y <= maxy; y++) {
        int m = 0;
        for (int i = 0; i < n; i++) {
            int ax = pts[2 * i], ay = pts[2 * i + 1];
            int bx = pts[(2 * i + 2) % (2 * n)], by = pts[(2 * i + 3) % (2 * n)];
            if ((ay <= y && by > y) || (by <= y && ay > y)) {
                double t = (double)(y - ay) / (double)(by - ay);
                xs[m++] = (int)(ax + (bx - ax) * t + 0.5);
            }
        }
        /* insertion sort (klein) */
        for (int i = 1; i < m; i++) { int v = xs[i], j = i - 1;
            while (j >= 0 && xs[j] > v) { xs[j + 1] = xs[j]; j--; } xs[j + 1] = v; }
        for (int i = 0; i + 1 < m; i += 2)
            for (int x = xs[i]; x < xs[i + 1]; x++) cv_set(c, x, y, p);
    }
    free(xs);
}

static void round_rect_fill(ArtCv c, int x, int y, int w, int h, int rad, uint32_t p) {
    if (rad > w / 2) rad = w / 2;
    if (rad > h / 2) rad = h / 2;
    for (int j = 0; j < h; j++) {
        int inset = 0;
        int jy = j < rad ? rad - j : (j >= h - rad ? j - (h - rad - 1) : -1);
        if (jy >= 0) { double t = 1.0 - (double)(jy * jy) / ((double)rad * rad + 0.001);
            inset = (int)(rad - rad * sqrt(t > 0 ? t : 0) + 0.5); }
        for (int i = inset; i < w - inset; i++) cv_set(c, x + i, y + j, p);
    }
}

static void round_rect_border(ArtCv c, int x, int y, int w, int h, int rad, int thick, uint32_t p) {
    /* Fuelle, dann Innenbereich loeschen (fuer Randleisten auf Transparenz). */
    round_rect_fill(c, x, y, w, h, rad, p);
    /* Innen loeschen: Alpha=0 schreiben (ersetzt, blendet nicht) */
    for (int j = y + thick; j < y + h - thick; j++)
        for (int i = x + thick; i < x + w - thick; i++)
            cv_set(c, i, j, 0);
}

/* Silhouetten-Umriss: alle transparenten Pixels mit opakem 4er-Nachbarn
 * erhalten die Umrissfarbe. 2x aufrufen => 2px Umriss. */
static void outline_pass(ArtCv c, uint32_t p) {
    int w = c.w, h = c.h;
    uint32_t *add = (uint32_t*)calloc((size_t)w * (size_t)h, sizeof(uint32_t));
    if (!add) return;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        uint32_t d = c.px[y * w + x];
        if (PXA(d) != 0) continue;
        int opaque = 0;
        if (x > 0     && PXA(c.px[y * w + x - 1]) != 0) opaque = 1;
        if (x < w - 1 && PXA(c.px[y * w + x + 1]) != 0) opaque = 1;
        if (y > 0     && PXA(c.px[(y - 1) * w + x]) != 0) opaque = 1;
        if (y < h - 1 && PXA(c.px[(y + 1) * w + x]) != 0) opaque = 1;
        if (opaque) add[y * w + x] = p;
    }
    for (int i = 0; i < w * h; i++) if (add[i]) c.px[i] = add[i];
    free(add);
}

/* ---------- 5x7-Bitmap-Font (Ziffern, Grossbuchstaben, / und !) ----------
 * Zeilen = 5-Bit-Werte, Bit4 = linkes Pixel. */
static const unsigned char F57[128][7] = {
    [33]={0x04,0x04,0x04,0x04,0x04,0x00,0x04},                    /* ! */
    [47]={0x01,0x02,0x02,0x04,0x08,0x08,0x10},                     /* / */
    [48]={0x0E,0x11,0x13,0x15,0x19,0x11,0x0E},                     /* 0 */
    [49]={0x04,0x0C,0x04,0x04,0x04,0x04,0x0E},                     /* 1 */
    [50]={0x0E,0x11,0x01,0x02,0x04,0x08,0x1F},                     /* 2 */
    [51]={0x1F,0x02,0x04,0x02,0x01,0x11,0x0E},                     /* 3 */
    [52]={0x02,0x06,0x0A,0x12,0x1F,0x02,0x02},                     /* 4 */
    [53]={0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E},                     /* 5 */
    [54]={0x06,0x08,0x10,0x1E,0x11,0x11,0x0E},                     /* 6 */
    [55]={0x1F,0x01,0x02,0x04,0x08,0x08,0x08},                     /* 7 */
    [56]={0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E},                     /* 8 */
    [57]={0x0E,0x11,0x11,0x0E,0x01,0x02,0x0C},                     /* 9 */
    [65]={0x0E,0x11,0x11,0x1F,0x11,0x11,0x11},                     /* A */
    [66]={0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E},                     /* B */
    [67]={0x0E,0x11,0x10,0x10,0x10,0x11,0x0E},                     /* C */
    [68]={0x1E,0x11,0x11,0x11,0x11,0x11,0x1E},                     /* D */
    [69]={0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F},                     /* E */
    [70]={0x1F,0x10,0x10,0x1E,0x10,0x10,0x10},                     /* F */
    [71]={0x0E,0x11,0x10,0x17,0x11,0x11,0x0E},                     /* G */
    [72]={0x11,0x11,0x11,0x1F,0x11,0x11,0x11},                     /* H */
    [73]={0x0E,0x04,0x04,0x04,0x04,0x04,0x0E},                     /* I */
    [74]={0x01,0x01,0x01,0x01,0x11,0x11,0x0E},                     /* J */
    [75]={0x11,0x12,0x14,0x18,0x14,0x12,0x11},                     /* K */
    [76]={0x10,0x10,0x10,0x10,0x10,0x10,0x1F},                     /* L */
    [77]={0x11,0x1B,0x15,0x15,0x11,0x11,0x11},                     /* M */
    [78]={0x11,0x19,0x15,0x15,0x13,0x13,0x11},                     /* N */
    [79]={0x0E,0x11,0x11,0x11,0x11,0x11,0x0E},                     /* O */
    [80]={0x1E,0x11,0x11,0x1E,0x10,0x10,0x10},                     /* P */
    [81]={0x0E,0x11,0x11,0x11,0x15,0x0E,0x01},                     /* Q */
    [82]={0x1E,0x11,0x11,0x1E,0x14,0x12,0x11},                     /* R */
    [83]={0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E},                     /* S */
    [84]={0x1F,0x04,0x04,0x04,0x04,0x04,0x04},                     /* T */
    [85]={0x11,0x11,0x11,0x11,0x11,0x11,0x0E},                     /* U */
    [86]={0x11,0x11,0x11,0x11,0x0A,0x0A,0x04},                     /* V */
    [87]={0x11,0x11,0x11,0x15,0x15,0x15,0x0A},                     /* W */
    [88]={0x11,0x11,0x0A,0x04,0x0A,0x11,0x11},                     /* X */
    [89]={0x11,0x11,0x0A,0x04,0x04,0x04,0x04},                     /* Y */
    [90]={0x1F,0x01,0x02,0x04,0x08,0x10,0x1F},                     /* Z */
};

/* Text in Box (x,y,tw,th) zeichnen; pro Zeichen-Box nearest-Mapping. */
static void art_text(ArtCv c, int x, int y, int tw, int th, const char *str, uint32_t color) {
    int len = (int)strlen(str);
    if (len <= 0 || tw <= 0 || th <= 0) return;
    int cw = tw / len; if (cw < 1) cw = 1;
    int gap = cw / 4; if (gap < 2) gap = 2;      /* Seitenabstand zwischen Buchstaben */
    int gw = cw - gap; if (gw < 1) gw = 1;
    for (int i = 0; i < len; i++) {
        unsigned char ch = (unsigned char)str[i];
        const unsigned char *rows = (ch < 128) ? F57[ch] : NULL;
        if (!rows) continue;
        int cx0 = x + i * cw + gap / 2;
        for (int j = 0; j < th; j++) {
            int sy = j * 7 / th; if (sy > 6) sy = 6;
            unsigned char row = rows[sy];
            for (int k = 0; k < gw; k++) {
                int sx = k * 5 / gw; if (sx > 4) sx = 4;   /* volle Glyphenbreite über gw — keine abgeschnittene Rechtsspalte */
                if (row & (1 << (4 - sx))) cv_set(c, cx0 + k, y + j, color);
            }
        }
    }
}

/* Upload-Helfer: Buffer -> Textur-ID (0 = Fehler). */
static int art_upload(ArtCv c) {
    int id = CreateImageFromPixels(c.w, c.h, c.px);
    cv_free(c);
    return id;
}

/* =====================================================================
 * Generatoren: Font, GUI, Hintergruende
 * ===================================================================== */

static ArtCv gen_checker(void) {
    ArtCv c = cv_new(128, 256);
    if (!c.px) return c;
    for (int y = 0; y < 256; y++) for (int x = 0; x < 128; x++)
        cv_set(c, x, y, (((x / 8) + (y / 8)) & 1) ? PX(46,46,58,255) : PX(26,26,34,255));
    return c;
}

/* 128x256 Font-Glyphe: Ziffern/'/'/Buchstaben aus F57, ch==0 transparent. */
static ArtCv gen_glyph(int ch) {
    ArtCv c = cv_new(128, 256);
    if (!c.px) return c;
    if (ch == 0) return c; /* vollstaendig transparent */
    const unsigned char *rows = (ch > 0 && ch < 128) ? F57[ch] : NULL;
    int has = 0;
    if (rows) for (int i = 0; i < 7; i++) if (rows[i]) { has = 1; break; }
    if (!has) return gen_checker();
    art_text(c, 16, 32, 96, 192, (const char[]){ (char)ch, 0 }, PX(245,245,245,255));
    return c;
}

static ArtCv gen_bar(void) {
    ArtCv c = cv_new(256, 256);
    if (!c.px) return c;
    for (int i = 0; i < 256 * 256; i++) c.px[i] = PX(255,255,255,255);
    return c;
}

static ArtCv gen_life(void) {
    ArtCv c = cv_new(256, 256);
    if (!c.px) return c;
    v_gradient(c, 0, 0, 256, 256, PX(255,130,130,255), PX(205,45,45,255));
    return c;
}

static ArtCv gen_mana(void) {
    ArtCv c = cv_new(256, 256);
    if (!c.px) return c;
    v_gradient(c, 0, 0, 256, 256, PX(130,130,255,255), PX(45,45,205,255));
    return c;
}

static ArtCv gen_canvas2(void) {
    ArtCv c = cv_new(2, 2);
    if (!c.px) return c;
    for (int i = 0; i < 4; i++) c.px[i] = PX(64,64,64,255);
    return c;
}

/* Raster-Ansicht-Hintergrund: dunkles Slate mit Vignette. */
static ArtCv gen_bg(void) {
    ArtCv c = cv_new(1920, 1080);
    if (!c.px) return c;
    v_gradient(c, 0, 0, 1920, 1080, PX(46,46,60,255), PX(24,24,32,255));
    for (int y = 0; y < 1080; y += 2) for (int x = 0; x < 1920; x += 2) {
        double nx = (x - 960.0) / 960.0, ny = (y - 540.0) / 540.0;
        double d = sqrt(nx * nx + ny * ny); if (d > 1.0) d = 1.0;
        int a = (int)(110 * d * d * d + 0.5);
        if (a > 0) {
            uint32_t q = PX(0,0,0,a);
            for (int j = y; j < y + 2 && j < 1080; j++)
                for (int i = x; i < x + 2 && i < 1920; i++) cv_blend(c, i, j, q);
        }
    }
    return c;
}

/* Vollbild-Ansicht-Hintergrund: warmer radialer Verlauf (Vignette). */
static ArtCv gen_bghero(void) {
    ArtCv c = cv_new(1920, 1080);
    if (!c.px) return c;
    uint32_t ctr = PX(54,40,28,255), edge = PX(14,10,8,255);
    for (int y = 0; y < 1080; y++) for (int x = 0; x < 1920; x++) {
        double nx = (x - 960.0) / 960.0, ny = (y - 540.0) / 540.0;
        double d = sqrt(nx * nx + ny * ny); if (d > 1.0) d = 1.0;
        cv_set(c, x, y, mix(ctr, edge, d * 1.35));
    }
    return c;
}

static ArtCv gen_target(void) {
    ArtCv c = cv_new(32, 32);
    if (!c.px) return c;
    for (int y = 0; y < 32; y++) for (int x = 0; x < 32; x++) {
        double dx = x + 0.5 - 16.0, dy = y + 0.5 - 16.0;
        double d = sqrt(dx * dx + dy * dy);
        if (fabs(d - 13.5) <= 1.6 || d <= 1.6) cv_set(c, x, y, PX(255,64,64,255));
    }
    return c;
}

static ArtCv gen_autopilot(int on) {
    ArtCv c = cv_new(256, 256);
    if (!c.px) return c;
    if (on) {
        glow_disc(c, 128, 128, 124, PX(237,144,50,255), 60);
        circle_fill(c, 128, 128, 100, PX(237,144,50,255));
        circle_fill(c, 128, 128, 58, PX(255,196,96,255));
    } else {
        circle_fill(c, 128, 128, 100, PX(60,40,16,255));
        circle_fill(c, 128, 128, 96, PX(93,60,23,255));
        circle_fill(c, 128, 128, 58, PX(70,45,18,255));
    }
    return c;
}

static ArtCv gen_tiled(void) {
    ArtCv c = cv_new(256, 256);
    if (!c.px) return c;
    int pos[4][2] = {{24,24},{128,24},{24,128},{128,128}};
    for (int i = 0; i < 4; i++)
        round_rect_fill(c, pos[i][0], pos[i][1], 104, 104, 18, PX(172,188,148,255));
    return c;
}

static ArtCv gen_fullscreen(void) {
    ArtCv c = cv_new(256, 256);
    if (!c.px) return c;
    uint32_t p = PX(252,188,170,255);
    /* 4 Eckwinkel */
    fill_rect(c, 20, 20, 64, 14, p);  fill_rect(c, 20, 20, 14, 64, p);
    fill_rect(c, 172, 20, 64, 14, p); fill_rect(c, 222, 20, 14, 64, p);
    fill_rect(c, 20, 222, 64, 14, p); fill_rect(c, 20, 172, 14, 64, p);
    fill_rect(c, 172, 222, 64, 14, p); fill_rect(c, 222, 172, 14, 64, p);
    return c;
}

static ArtCv gen_endband(const char *text, uint32_t band, uint32_t edge, uint32_t txt, int tx, int tw) {
    ArtCv c = cv_new(1920, 1080);
    if (!c.px) return c;
    fill_rect(c, 0, 432, 1920, 168, band);
    fill_rect(c, 0, 432, 1920, 5, edge);
    fill_rect(c, 0, 595, 1920, 5, edge);
    art_text(c, tx, 466, tw, 120, text, txt);
    return c;
}

/* ---------- Skills ---------- */

static ArtCv gen_skill_bg(void) {
    ArtCv c = cv_new(256, 256);
    if (!c.px) return c;
    round_rect_fill(c, 6, 6, 244, 244, 28, PX(112,112,144,255));
    round_rect_fill(c, 12, 12, 232, 232, 24, PX(34,34,46,255));
    return c;
}

static ArtCv gen_skill_letter(int ch) {
    ArtCv c = cv_new(256, 256);
    if (!c.px) return c;
    char s[2] = { (char)ch, 0 };
    art_text(c, 94, 86, 80, 96, s, PX(30,25,10,255));   /* Schlagschatten */
    art_text(c, 88, 80, 80, 96, s, PX(255,214,90,255));
    return c;
}

static ArtCv gen_skill_active(void) {
    ArtCv c = cv_new(256, 256);
    if (!c.px) return c;
    round_rect_border(c, 20, 20, 216, 216, 30, 8, PX(255,200,60,110));
    return c;
}

static ArtCv gen_dots(int pattern) {
    ArtCv c = cv_new(256, 256);
    if (!c.px) return c;
    uint32_t p = PX(232,232,238,255);
    if (pattern == 0) { /* spray: Fächer nach oben */
        int rows = 4;
        for (int r = 0; r < rows; r++) {
            int n = r + 1;
            int y = 216 - r * 44;
            for (int i = 0; i < n; i++) {
                int x = 128 + (i - (n - 1) / 2) * (24 + r * 20);
                circle_fill(c, x, y, 12, p);
            }
        }
    } else if (pattern == 1) { /* circle: Ring aus Punkten */
        for (int i = 0; i < 10; i++) {
            double a = i * 2.0 * M_PI / 10.0;
            circle_fill(c, (int)(128 + 84 * cos(a) + 0.5), (int)(128 + 84 * sin(a) + 0.5), 11, p);
        }
    } else { /* shotgun: breite Streuung */
        int ys[7] = {134,128,124,122,124,128,134};
        for (int i = 0; i < 7; i++) circle_fill(c, 40 + i * 29, ys[i], 11, p);
    }
    return c;
}

static ArtCv gen_transparent(int w, int h) {
    ArtCv c = cv_new(w, h);
    return c; /* calloc => alles transparent */
}

/* ---------- Tränke ---------- */

static ArtCv gen_potion_bg(void) {
    ArtCv c = cv_new(256, 256);
    if (!c.px) return c;
    round_rect_fill(c, 6, 6, 244, 244, 28, PX(92,92,112,255));
    round_rect_fill(c, 12, 12, 232, 232, 24, PX(22,22,28,255));
    return c;
}

/* Glas-Umriss einer Flasche (Innen transparent), 512x512. */
static ArtCv gen_potion_empty(void) {
    ArtCv c = cv_new(512, 512);
    if (!c.px) return c;
    uint32_t glass = PX(200,220,255,235);
    ellipse_fill(c, 256, 330, 150, 140, glass);          /* Koerper */
    ellipse_fill(c, 256, 330, 141, 131, 0u);             /* innen loeschen */
    fill_rect(c, 232, 118, 48, 96, glass);               /* Hals */
    fill_rect(c, 241, 118, 30, 96, 0u);
    fill_rect(c, 220, 104, 72, 16, glass);               /* Rand */
    thick_line(c, 196, 250, 196, 410, 6, PX(255,255,255,110)); /* Glanz */
    return c;
}

/* Fluessigkeit (Fuellmenge wird per Punch-Knose im Spiel gesetzt), 512x512. */
static ArtCv gen_potion_liquid(uint32_t col) {
    ArtCv c = cv_new(512, 512);
    if (!c.px) return c;
    ellipse_fill(c, 256, 330, 141, 131, col);
    fill_rect(c, 241, 126, 30, 90, col);
    return c;
}

/* =====================================================================
 * Generatoren:Sprites (Held/Monster/Waffen)
 * ===================================================================== */

/* Feder: tapernder Kreis-Stempel entlang leicht gekruemmtem Pfad. */
static void stamp_feather(ArtCv c, int rx0, int ry0, double angDeg, int length,
                          int r0, int r1, uint32_t col) {
    double a = angDeg * M_PI / 180.0;
    double dx = cos(a), dy = sin(a);
    double px = -dy, py = dx;
    int steps = length / 3; if (steps < 4) steps = 4;
    for (int s = 0; s <= steps; s++) {
        double t = (double)s / (double)steps;
        int x = (int)(rx0 + dx * length * t + px * 16.0 * sin(t * M_PI) + 0.5);
        int y = (int)(ry0 + dy * length * t + py * 16.0 * sin(t * M_PI) + 0.5);
        int r = (int)(r0 + (r1 - r0) * t + 0.5); if (r < 2) r = 2;
        circle_fill(c, x, y, r, col);
    }
}

/* Fluegelpaar: 6 Federn, fachen nach hinten aussen. side 0 = links, side 1 =
 * RECHTES Fluegel = echte horizontale Spiegelung des linken (nicht nur anders
 * rotiert — sonst ist die Federkruemmung falschrum). */
static ArtCv gen_wing(int side) {
    ArtCv c = cv_new(512, 512);
    if (!c.px) return c;
    double base = 135.0;   /* unten-links; rechts entsteht per Spiegelung */
    int lens[6] = {150, 190, 215, 215, 190, 150};
    uint32_t ca = PX(240,240,252,255), cb = PX(214,206,238,255);
    for (int i = 0; i < 6; i++) {
        double ang = base + (i - 2.5) * 12.0;
        stamp_feather(c, 256, 256, ang, lens[i], 20, 6, (i & 1) ? cb : ca);
    }
    circle_fill(c, 256, 256, 26, PX(228,224,246,255));
    if (side) {            /* horizontale Spiegelung -> echtes Fluegelpaar */
        for (int y = 0; y < c.h; y++)
            for (int x = 0; x < c.w / 2; x++) {
                uint32_t t = c.px[y * c.w + x];
                c.px[y * c.w + x] = c.px[y * c.w + (c.w - 1 - x)];
                c.px[y * c.w + (c.w - 1 - x)] = t;
            }
    }
    return c;
}

static ArtCv gen_hand(int left) {
    ArtCv c = cv_new(64, 64);
    if (!c.px) return c;
    uint32_t skin = PX(232,184,144,255);
    ellipse_fill(c, 32, 34, 20, 18, skin);
    thick_line(c, 18, 29, 46, 29, 3, PX(198,148,108,255));
    thick_line(c, 18, 39, 46, 39, 3, PX(198,148,108,255));
    if (left) fill_rect(c, 8, 24, 10, 22, PX(90,60,40,255));
    else      fill_rect(c, 46, 24, 10, 22, PX(90,60,40,255));
    return c;
}

/* Dreht Buffer 90 Grad gegen den Uhrzeigersinn: die +x-Achse (Blick-
 * richtung / "vorne") wird dadurch zur -y-Achse (oben), wie im Original. */
static void rot90ccw(ArtCv c) {
    if (!c.px || c.w != c.h) return;
    int n = c.w * c.h;
    uint32_t *t = (uint32_t *)malloc((size_t)n * 4);
    if (!t) return;
    memcpy(t, c.px, (size_t)n * 4);
    for (int y = 0; y < c.h; y++)
        for (int x = 0; x < c.w; x++)
            c.px[(c.w - 1 - x) * c.w + y] = t[y * c.w + x];
    free(t);
}

/* Top-Down-Kopf:Haarscheibe + Gesichtsansatz zur -y-Seite (Blickrichtung oben). */
static ArtCv gen_head(void) {
    ArtCv c = cv_new(256, 256);
    if (!c.px) return c;
    circle_fill(c, 128, 128, 112, PX(70,46,30,255));
    circle_fill(c, 128, 128, 108, PX(96,64,44,255));
    circle_fill(c, 152, 128, 62, PX(232,184,144,255));
    rot90ccw(c);
    return c;
}

static ArtCv gen_monster(void) {
    ArtCv c = cv_new(128, 128);
    if (!c.px) return c;
    uint32_t tun = PX(130,44,44,255), tunD = PX(104,36,36,255), skin = PX(232,184,144,255);
    ellipse_fill(c, 30, 74, 9, 13, tunD);   /* Arme */
    ellipse_fill(c, 98, 74, 9, 13, tunD);
    ellipse_fill(c, 64, 78, 30, 26, tun);  /* Koerper */
    fill_rect(c, 40, 74, 48, 7, PX(88,28,28,255)); /* Guertel */
    circle_fill(c, 64, 40, 18, skin);       /* Kopf */
    circle_fill(c, 64, 34, 16, PX(80,52,36,255)); /* Haarwirbel */
    circle_fill(c, 64, 42, 13, skin);
    circle_fill(c, 28, 90, 6, skin);        /* Haende */
    circle_fill(c, 100, 90, 6, skin);
    return c;
}

/* Projektil-Texturen, 512x512, zentriert. Normaler Pfeil zeigt nach oben (-y,
 * wie die Waffen); der magische "Pfeil" ist eine kleine blaue Magiekugel. */
static ArtCv gen_arrow(int magic) {
    ArtCv c = cv_new(512, 512);
    if (!c.px) return c;
    if (!magic) {
        thick_line(c, 110, 256, 368, 256, 8, PX(139,90,43,255));
        int head[6] = {366,240, 454,256, 366,272};
        poly_fill(c, head, 3, PX(206,206,216,255));
        int f1[6] = {108,256, 150,234, 154,250};
        int f2[6] = {108,256, 150,278, 154,262};
        poly_fill(c, f1, 3, PX(222,222,228,255));
        poly_fill(c, f2, 3, PX(222,222,228,255));
        rot90ccw(c);   /* Pfeilspitze zeigt nach oben (-y) = Flugrichtung */
    } else {
        /* Magiekugel: weicher blauer Schein + radiale Kugel mit hellem Kern.
         * Im Spiel 0.5x skaliert → Kugel-Durchmesser ~64px = Heldengroesse. */
        glow_disc(c, 256, 256, 150, PX(40,80,255,255), 60);
        radial_disc(c, 256, 256, 64, PX(225,240,255,255), PX(18,52,190,255));
        circle_fill(c, 240, 240, 18, PX(245,250,255,255)); /* Lichtreflex */
    }
    return c;
}

/* Schwert entlang +x: Griff am Texturzentrum, Klinge nach vorne. */
static ArtCv gen_sword(void) {
    ArtCv c = cv_new(512, 512);
    if (!c.px) return c;
    int blade[10] = {280,234, 450,249, 472,256, 450,263, 280,278};
    poly_fill(c, blade, 5, PX(206,206,216,255));
    thick_line(c, 292, 256, 446, 256, 4, PX(238,238,246,255));
    round_rect_fill(c, 256, 204, 34, 104, 10, PX(198,158,62,255));
    fill_rect(c, 196, 246, 62, 20, PX(84,52,32,255));
    for (int i = 0; i < 4; i++) fill_rect(c, 206 + i * 14, 246, 4, 20, PX(60,38,22,255));
    circle_fill(c, 186, 256, 15, PX(198,158,62,255));
    circle_fill(c, 182, 251, 5, PX(232,202,122,255));
    rot90ccw(c);   /* Klinge zeigt nach oben (-y) = Blickrichtung */
    return c;
}

static ArtCv gen_staff(void) {
    ArtCv c = cv_new(512, 512);
    if (!c.px) return c;
    glow_disc(c, 428, 256, 84, PX(0,255,255,255), 55);
    thick_line(c, 128, 256, 396, 256, 14, PX(110,72,42,255));
    radial_disc(c, 428, 256, 42, PX(190,255,255,255), PX(0,120,170,255));
    circle_fill(c, 402, 222, 4, PX(210,255,255,255));
    circle_fill(c, 452, 292, 4, PX(210,255,255,255));
    circle_fill(c, 436, 210, 3, PX(210,255,255,255));
    rot90ccw(c);   /* Schaft vertikal, Orchis oben */
    return c;
}

static ArtCv gen_bow(void) {
    ArtCv c = cv_new(512, 512);
    if (!c.px) return c;
    /* Bogen: Ringsegment um (168,256), Radius 168, Winkel -62..62 (+x hin) */
    for (int deg = -62; deg <= 62; deg++) {
        double a = deg * M_PI / 180.0;
        int x = (int)(168 + 168 * cos(a) + 0.5);
        int y = (int)(256 + 168 * sin(a) + 0.5);
        circle_fill(c, x, y, 9, PX(110,70,30,255));
        circle_fill(c, x, y, 6, PX(139,90,43,255));
    }
    /* Sehne zwischen den Spitzen */
    int ty = (int)(168 * sin(62.0 * M_PI / 180.0) + 0.5);
    thick_line(c, 247, 256 - ty, 247, 256 + ty, 4, PX(210,210,216,255));
    round_rect_fill(c, 322, 236, 28, 40, 8, PX(84,52,32,255));
    rot90ccw(c);   /* Bogen oeffnet nach oben (-y) */
    return c;
}

/* =====================================================================
 * Item-Icons (128x128, flach + dunkler Umriss)
 * ===================================================================== */

static uint32_t rgb_of(int colorRGB) {
    return PX((colorRGB >> 16) & 0xFF, (colorRGB >> 8) & 0xFF, colorRGB & 0xFF, 255);
}

static ArtCv gen_icon_sword(int col) {
    ArtCv c = cv_new(128, 128);
    if (!c.px) return c;
    uint32_t blade = rgb_of(col);
    int pts[10] = {64,10, 76,44, 76,92, 52,92, 52,44};
    poly_fill(c, pts, 5, blade);
    thick_line(c, 64, 22, 64, 86, 3, lighten(blade, 0.35));
    fill_rect(c, 30, 92, 68, 10, PX(198,158,62,255));
    fill_rect(c, 57, 102, 14, 16, PX(84,52,32,255));
    circle_fill(c, 64, 121, 6, PX(198,158,62,255));
    outline_pass(c, PX(28,28,38,255)); outline_pass(c, PX(28,28,38,255));
    return c;
}

static ArtCv gen_icon_staff(int col) {
    ArtCv c = cv_new(128, 128);
    if (!c.px) return c;
    glow_disc(c, 64, 30, 26, PX(0,255,255,255), 45);
    fill_rect(c, 58, 44, 12, 74, PX(110,72,42,255));
    circle_fill(c, 64, 30, 17, rgb_of(col));
    circle_fill(c, 58, 24, 5, PX(220,255,255,255));
    outline_pass(c, PX(28,28,38,255)); outline_pass(c, PX(28,28,38,255));
    return c;
}

static ArtCv gen_icon_bow(int col) {
    ArtCv c = cv_new(128, 128);
    if (!c.px) return c;
    uint32_t wood = rgb_of(col);
    for (int deg = -68; deg <= 68; deg += 2) {
        double a = deg * M_PI / 180.0;
        circle_fill(c, (int)(44 + 40 * cos(a) + 0.5), (int)(64 + 40 * sin(a) + 0.5), 6, wood);
    }
    int ty = (int)(40 * sin(68.0 * M_PI / 180.0) + 0.5);
    thick_line(c, 59, 64 - ty, 59, 64 + ty, 3, PX(210,210,216,255));
    fill_rect(c, 79, 54, 10, 20, PX(84,52,32,255));
    outline_pass(c, PX(28,28,38,255)); outline_pass(c, PX(28,28,38,255));
    return c;
}

static ArtCv gen_icon_flask(int col) {
    ArtCv c = cv_new(128, 128);
    if (!c.px) return c;
    uint32_t liq = rgb_of(col);
    circle_fill(c, 64, 82, 27, liq);
    fill_rect(c, 55, 40, 18, 26, liq);
    fill_rect(c, 50, 32, 28, 8, PX(200,220,255,255));
    fill_rect(c, 56, 22, 16, 10, PX(139,90,43,255));
    thick_line(c, 50, 70, 50, 96, 4, PX(255,255,255,110));
    outline_pass(c, PX(28,28,38,255)); outline_pass(c, PX(28,28,38,255));
    return c;
}

static ArtCv gen_icon_bag(int col) {
    ArtCv c = cv_new(128, 128);
    if (!c.px) return c;
    uint32_t base = rgb_of(col);
    ellipse_fill(c, 64, 80, 31, 26, base);
    fill_rect(c, 52, 44, 24, 12, darken(base, 0.25));
    thick_line(c, 50, 50, 78, 50, 3, darken(base, 0.5));
    outline_pass(c, PX(28,28,38,255)); outline_pass(c, PX(28,28,38,255));
    return c;
}

static ArtCv gen_icon_wings(int col) {
    ArtCv c = cv_new(128, 128);
    if (!c.px) return c;
    uint32_t base = rgb_of(col);
    int lens[3] = {44, 54, 44};
    for (int i = 0; i < 3; i++) {
        stamp_feather(c, 54, 96, 185.0 + i * 20.0, lens[i], 9, 4, base);
        stamp_feather(c, 74, 96, 355.0 - i * 20.0, lens[i], 9, 4, base);
    }
    circle_fill(c, 64, 98, 8, lighten(base, 0.2));
    outline_pass(c, PX(28,28,38,255)); outline_pass(c, PX(28,28,38,255));
    return c;
}

static ArtCv gen_icon_helm(int col) {
    ArtCv c = cv_new(128, 128);
    if (!c.px) return c;
    uint32_t base = rgb_of(col);
    ellipse_fill(c, 64, 64, 32, 30, base);
    fill_rect(c, 28, 72, 72, 10, darken(base, 0.3));
    fill_rect(c, 0, 82, 128, 46, 0u);
    fill_rect(c, 46, 54, 36, 8, PX(24,24,30,255));
    outline_pass(c, PX(28,28,38,255)); outline_pass(c, PX(28,28,38,255));
    return c;
}

static ArtCv gen_icon_chest(int col) {
    ArtCv c = cv_new(128, 128);
    if (!c.px) return c;
    int pts[14] = {36,36, 92,36, 86,62, 78,102, 64,110, 50,102, 42,62};
    poly_fill(c, pts, 7, rgb_of(col));
    thick_line(c, 64, 40, 64, 104, 3, darken(rgb_of(col), 0.35));
    outline_pass(c, PX(28,28,38,255)); outline_pass(c, PX(28,28,38,255));
    return c;
}

static ArtCv gen_icon_gloves(int col) {
    ArtCv c = cv_new(128, 128);
    if (!c.px) return c;
    uint32_t base = rgb_of(col);
    round_rect_fill(c, 46, 44, 36, 50, 12, base);
    circle_fill(c, 42, 66, 11, base);
    fill_rect(c, 44, 94, 40, 12, darken(base, 0.3));
    outline_pass(c, PX(28,28,38,255)); outline_pass(c, PX(28,28,38,255));
    return c;
}

static ArtCv gen_icon_boots(int col) {
    ArtCv c = cv_new(128, 128);
    if (!c.px) return c;
    uint32_t base = rgb_of(col);
    /* linker Stiefel */
    fill_rect(c, 34, 44, 18, 34, base);
    ellipse_fill(c, 43, 84, 15, 10, base);
    fill_rect(c, 28, 92, 30, 6, PX(40,40,44,255));
    /* rechter Stiefel */
    fill_rect(c, 76, 44, 18, 34, base);
    ellipse_fill(c, 85, 84, 15, 10, base);
    fill_rect(c, 70, 92, 30, 6, PX(40,40,44,255));
    outline_pass(c, PX(28,28,38,255)); outline_pass(c, PX(28,28,38,255));
    return c;
}

static ArtCv gen_icon_amulet(int col) {
    ArtCv c = cv_new(128, 128);
    if (!c.px) return c;
    uint32_t gold = PX(198,158,62,255);
    for (int i = 0; i < 7; i++) {
        double a = (200.0 + i * (140.0 / 6.0)) * M_PI / 180.0;
        circle_fill(c, (int)(64 + 26 * cos(a) + 0.5), (int)(40 + 26 * sin(a) + 0.5), 5, gold);
    }
    int gem[8] = {64,66, 84,84, 64,102, 44,84};
    poly_fill(c, gem, 4, rgb_of(col));
    circle_fill(c, 64, 66, 4, gold);
    outline_pass(c, PX(28,28,38,255)); outline_pass(c, PX(28,28,38,255));
    return c;
}

static ArtCv gen_icon_ring(int col) {
    ArtCv c = cv_new(128, 128);
    if (!c.px) return c;
    circle_fill(c, 64, 74, 28, rgb_of(col));
    circle_fill(c, 64, 74, 19, 0u);
    circle_fill(c, 64, 40, 9, PX(80,220,230,255));
    circle_fill(c, 61, 37, 3, PX(230,250,255,255));
    outline_pass(c, PX(28,28,38,255)); outline_pass(c, PX(28,28,38,255));
    return c;
}

/* Kisten-Icon (Kisten-Beute): Kasten mit Deckel, Beschlägen + Tier-Farbe */
static ArtCv gen_icon_crate(int col) {
    ArtCv c = cv_new(128, 128);
    if (!c.px) return c;
    uint32_t base = rgb_of(col);
    uint32_t wood = PX(122,82,48,255);
    uint32_t woodDark = PX(84,54,30,255);
    /* Korpus */
    fill_rect(c, 24, 56, 80, 48, wood);
    fill_rect(c, 24, 56, 80, 6, woodDark);
    fill_rect(c, 24, 98, 80, 6, woodDark);
    /* Deckel (gewölbt) */
    ellipse_fill(c, 64, 52, 40, 18, darken(base, 0.15));
    fill_rect(c, 24, 50, 80, 8, base);
    /* senkrechte Bohlenfugen */
    for (int x = 40; x < 104; x += 16) fill_rect(c, x, 62, 2, 36, woodDark);
    /* Beschläge / Riegel in Tier-Farbe */
    fill_rect(c, 28, 62, 6, 36, base);
    fill_rect(c, 94, 62, 6, 36, base);
    fill_rect(c, 58, 58, 12, 14, base);          /* Schloss */
    circle_fill(c, 64, 64, 3, PX(255,235,150,255));
    outline_pass(c, PX(28,28,38,255)); outline_pass(c, PX(28,28,38,255));
    return c;
}

static ArtCv gen_item_icon(int itemID) {
    const struct itemDef *it = ItemGet(itemID);
    if (!it || it->id == 0) return (ArtCv){0, 0, NULL};
    int col = it->colorRGB;
    switch (it->type) {
        case IT_WEAPON:
            if (it->classReq == CLASS_Knight) return gen_icon_sword(col);
            if (it->classReq == CLASS_Mage)   return gen_icon_staff(col);
            return gen_icon_bow(col);
        case IT_POTION: return gen_icon_flask(col);
        case IT_BAG:    return gen_icon_bag(col);
        case IT_WINGS:  return gen_icon_wings(col);
        case IT_HELM:   return gen_icon_helm(col);
        case IT_CHEST:  return gen_icon_chest(col);
        case IT_GLOVES: return gen_icon_gloves(col);
        case IT_BOOTS:  return gen_icon_boots(col);
        case IT_AMULET: return gen_icon_amulet(col);
        case IT_RING:   return gen_icon_ring(col);
        case IT_LOOT:    return gen_icon_crate(col);
    }
    return (ArtCv){0, 0, NULL};
}

/* =====================================================================
 * Dispatch + Cache
 * ===================================================================== */

#define ART_CACHE_MAX 96
static struct { const char *name; int id; } g_cache[ART_CACHE_MAX];
static int g_cacheN = 0;

static int cache_find(const char *name) {
    for (int i = 0; i < g_cacheN; i++)
        if (strcmp(g_cache[i].name, name) == 0) return g_cache[i].id;
    return 0;
}
static void cache_add(const char *name, int id) {
    if (g_cacheN < ART_CACHE_MAX) { g_cache[g_cacheN].name = name; g_cache[g_cacheN].id = id; g_cacheN++; }
}

int ArtGet(const char *name) {
    int cached = cache_find(name);
    if (cached) return cached;
    ArtCv c = (ArtCv){0, 0, NULL};
    if      (!strcmp(name, "sword"))         c = gen_sword();
    else if (!strcmp(name, "staff"))         c = gen_staff();
    else if (!strcmp(name, "bow"))           c = gen_bow();
    else if (!strcmp(name, "arrow"))         c = gen_arrow(0);
    else if (!strcmp(name, "arc_arrow"))     c = gen_arrow(1);
    else if (!strcmp(name, "head"))          c = gen_head();
    else if (!strcmp(name, "handL"))         c = gen_hand(1);
    else if (!strcmp(name, "handR"))         c = gen_hand(0);
    else if (!strcmp(name, "wingL"))         c = gen_wing(0);
    else if (!strcmp(name, "wingR"))         c = gen_wing(1);
    else if (!strcmp(name, "monster"))       c = gen_monster();
    else if (!strcmp(name, "canvas"))        c = gen_canvas2();
    else if (!strcmp(name, "bg"))            c = gen_bg();
    else if (!strcmp(name, "bgHero"))        c = gen_bghero();
    else if (!strcmp(name, "target"))        c = gen_target();
    else if (!strcmp(name, "autopilot_on"))  c = gen_autopilot(1);
    else if (!strcmp(name, "autopilot_off")) c = gen_autopilot(0);
    else if (!strcmp(name, "bar"))           c = gen_bar();
    else if (!strcmp(name, "life"))          c = gen_life();
    else if (!strcmp(name, "mana"))          c = gen_mana();
    else if (!strcmp(name, "tiled"))         c = gen_tiled();
    else if (!strcmp(name, "fullscreen"))    c = gen_fullscreen();
    else if (!strcmp(name, "won"))           c = gen_endband("SIEG!", PX(0,64,0,215), PX(90,220,90,255), PX(255,215,90,255), 560, 800);
    else if (!strcmp(name, "lost"))          c = gen_endband("NIEDERLAGE", PX(64,0,0,215), PX(220,90,90,255), PX(255,215,90,255), 310, 1300);
    else if (!strcmp(name, "skill_Q"))       c = gen_skill_letter('Q');
    else if (!strcmp(name, "skill_W"))       c = gen_skill_letter('W');
    else if (!strcmp(name, "skill_E"))       c = gen_skill_letter('E');
    else if (!strcmp(name, "skill_R"))       c = gen_skill_letter('R');
    else if (!strcmp(name, "skill_5"))       c = gen_skill_letter('5');
    else if (!strcmp(name, "skill_BG"))      c = gen_skill_bg();
    else if (!strcmp(name, "skill_active"))  c = gen_skill_active();
    else if (!strcmp(name, "skill_spray"))   c = gen_dots(0);
    else if (!strcmp(name, "skill_circle"))  c = gen_dots(1);
    else if (!strcmp(name, "skill_shotgun")) c = gen_dots(2);
    else if (!strcmp(name, "skill_None"))    c = gen_transparent(256, 256);
    else if (!strcmp(name, "potion_1"))      c = gen_transparent(256, 256);
    else if (!strcmp(name, "potion_2"))      c = gen_transparent(256, 256);
    else if (!strcmp(name, "potion_3"))      c = gen_transparent(256, 256);
    else if (!strcmp(name, "potion_BG"))     c = gen_potion_bg();
    else if (!strcmp(name, "potion_None"))   c = gen_transparent(256, 256);
    else if (!strcmp(name, "potion_empty"))  c = gen_potion_empty();
    else if (!strcmp(name, "potion_red"))    c = gen_potion_liquid(PX(210,40,40,255));
    else if (!strcmp(name, "potion_green"))  c = gen_potion_liquid(PX(60,200,80,255));
    else if (!strcmp(name, "potion_blue"))   c = gen_potion_liquid(PX(60,120,230,255));
    else return 0;
    if (!c.px) return 0;
    int id = art_upload(c);
    if (id == 0) return 0;
    cache_add(name, id);
    return id;
}

static int g_glyphTex[256];
int ArtGlyph(int ch) {
    if (ch < 0 || ch > 255) return 0;
    if (g_glyphTex[ch]) return g_glyphTex[ch];
    ArtCv c = gen_glyph(ch);
    if (!c.px) return 0;
    int id = art_upload(c);
    g_glyphTex[ch] = id;
    return id;
}

static int g_iconTex[64];
int ArtItemIcon(int itemID) {
    if (itemID < 1 || itemID > 63) return 0;
    if (g_iconTex[itemID]) return g_iconTex[itemID];
    ArtCv c = gen_item_icon(itemID);
    if (!c.px) return 0;
    int id = art_upload(c);
    g_iconTex[itemID] = id;
    return id;
}
