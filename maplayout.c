/* =====================================================================
 * maplayout.c - Layout-Registry + prozedurale Chunk-Generierung
 *
 * 5 Standard-Layouts (erweiterbar: neues Layout = eine gen*()-Funktion
 * + Eintrag in MG_Layouts_Init()). Alles wird deterministisch aus
 * Hashes uber (layoutSeed, Zellkoordinaten) erzeugt -> Chunks fugen
 * nahtlos zusammen, Generierung ist chunk-lokal und therefore
 * thread-sicher parallelisierbar.
 *
 * Massstab: 100 px = 1 m. Wege 500 px breit (5 m). Figuren ~64 px.
 * Struktur-Platzierung (Gebaeude, Gaerten, Zaeune, Mauern) rastet auf
 * dem 100x100-px-(1m)-Grid ein.
 * ===================================================================== */

#include "maplayout.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define ROAD_W 500          /* Wegbreite in px (5 m) */
#define GRID   100          /* 1-m-Raster */

/* ------------------------------------------------------------------ */
/* RNG / Noise                                                         */
/* ------------------------------------------------------------------ */

static uint64_t mix64(uint64_t z)
{
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

static uint64_t hash2(uint64_t seed, int x, int y, int salt)
{
    return mix64(seed
        ^ ((uint64_t)(uint32_t)x * 0x9E3779B97F4A7C15ULL)
        ^ ((uint64_t)(uint32_t)y * 0xC2B2AE3D27D4EB4FULL)
        ^ ((uint64_t)(uint32_t)salt * 0x165667B19E3779F9ULL));
}

static double hash01(uint64_t seed, int x, int y, int salt)
{
    return (double)(hash2(seed, x, y, salt) >> 11) * (1.0 / 9007199254740992.0);
}

/* Value-Noise auf ganzzahligem Gitter, weiche Interpolation */
static double vnoise(uint64_t seed, double x, double y, int salt)
{
    double xi = floor(x), yi = floor(y);
    double xf = x - xi, yf = y - yi;
    double u = xf * xf * (3.0 - 2.0 * xf);
    double v = yf * yf * (3.0 - 2.0 * yf);
    int ix = (int)xi, iy = (int)yi;
    double a = hash01(seed, ix, iy, salt);
    double b = hash01(seed, ix + 1, iy, salt);
    double c = hash01(seed, ix, iy + 1, salt);
    double d = hash01(seed, ix + 1, iy + 1, salt);
    return a + (b - a) * u + (c - a) * v + (a - b - c + d) * u * v;
}

static double fbm(uint64_t seed, double x, double y, int oct, int salt)
{
    double sum = 0.0, amp = 0.5, freq = 1.0, norm = 0.0;
    for (int i = 0; i < oct; i++) {
        sum += amp * vnoise(seed, x * freq, y * freq, salt + i * 101);
        norm += amp;
        amp *= 0.5;
        freq *= 2.0;
    }
    return sum / norm;
}

/* ------------------------------------------------------------------ */
/* Pixel-Helfer (Format 0xRRGGBBAA)                                     */
/* ------------------------------------------------------------------ */

static inline uint32_t PK(int r, int g, int b, int a)
{
    return ((uint32_t)(r & 255) << 24) | ((uint32_t)(g & 255) << 16)
         | ((uint32_t)(b & 255) << 8) | (uint32_t)(a & 255);
}

static inline uint32_t blendpx(uint32_t d, uint32_t s, int a)
{
    if (a >= 255) return s;
    if (a <= 0) return d;
    int dr = (d >> 24) & 255, dg = (d >> 16) & 255, db = (d >> 8) & 255;
    int sr = (s >> 24) & 255, sg = (s >> 16) & 255, sb = (s >> 8) & 255;
    int r = (dr * (255 - a) + sr * a + 127) / 255;
    int g = (dg * (255 - a) + sg * a + 127) / 255;
    int b = (db * (255 - a) + sb * a + 127) / 255;
    return PK(r, g, b, 255);
}

typedef struct {
    const MG_LayoutDef *L;
    int cx, cy, cs;
    int x0, y0;              /* lokale Koordinaten der Chunk-Ecke */
    uint32_t *px;
    uint8_t *col;
    uint32_t *ov;
} Ctx;

static inline void put(Ctx *c, int lx, int ly, uint32_t col)
{
    if ((unsigned)lx < (unsigned)c->cs && (unsigned)ly < (unsigned)c->cs)
        c->px[ly * c->cs + lx] = col;
}
static inline void putblend(Ctx *c, int lx, int ly, uint32_t s, int a)
{
    if ((unsigned)lx < (unsigned)c->cs && (unsigned)ly < (unsigned)c->cs) {
        int idx = ly * c->cs + lx;
        c->px[idx] = blendpx(c->px[idx], s, a);
    }
}
static inline void block(Ctx *c, int lx, int ly)
{
    if ((unsigned)lx < (unsigned)c->cs && (unsigned)ly < (unsigned)c->cs)
        c->col[ly * c->cs + lx] = 1;
}
static inline void setcol(Ctx *c, int lx, int ly, uint8_t v)
{
    if ((unsigned)lx < (unsigned)c->cs && (unsigned)ly < (unsigned)c->cs)
        c->col[ly * c->cs + lx] = v;
}
/* Welt(=map-lokal)->chunk-lokal */
#define LX(c, wx) ((wx) - (c)->x0)
#define LY(c, wy) ((wy) - (c)->y0)

/* ------------------------------------------------------------------ */
/* Basis: Gras                                                           */
/* ------------------------------------------------------------------ */

static void fillGrass(Ctx *c)
{
    uint64_t seed = c->L->seed;
    for (int ly = 0; ly < c->cs; ly++) {
        double wy = c->y0 + ly;
        for (int lx = 0; lx < c->cs; lx++) {
            double wx = c->x0 + lx;
            double n  = fbm(seed, wx * 0.0035, wy * 0.0035, 3, 11);
            double n2 = fbm(seed, wx * 0.02,  wy * 0.02,  2, 23);
            int g = 96 + (int)((n - 0.5) * 44.0);
            int r = 62 + (int)((n - 0.5) * 30.0) + (int)((n2 - 0.5) * 14.0);
            int b = 44 + (int)((n - 0.5) * 22.0);
            uint32_t col = PK(r, g, b, 255);
            double sp = hash01(seed, (int)(wx / GRID), (int)(wy / GRID), 77);
            if (sp < 0.030) col = blendpx(col, PK(46, 74, 38, 255), 160);   /* dunkle Büschel */
            else if (sp > 0.985) col = blendpx(col, PK(126, 148, 84, 255), 140);
            put(c, lx, ly, col);
        }
    }
}

/* ------------------------------------------------------------------ */
/* Wege: Kopfsteinpflaster                                               */
/* ------------------------------------------------------------------ */

static double distToSeg(double px, double py, const MG_RoadSeg *s)
{
    double dx = s->x2 - s->x1, dy = s->y2 - s->y1;
    double l2 = dx * dx + dy * dy;
    double t = 0.0;
    if (l2 > 0.0) {
        t = ((px - s->x1) * dx + (py - s->y1) * dy) / l2;
        if (t < 0.0) t = 0.0;
        if (t > 1.0) t = 1.0;
    }
    double cx = s->x1 + t * dx, cy = s->y1 + t * dy;
    return hypot(px - cx, py - cy);
}

/* Kopfsteinpflaster-Farbe für Weltkoordinate (wx,wy); Running-Bond-Verband */
static uint32_t cobbleColor(uint64_t seed, int wx, int wy, double mod)
{
    const int CW = 26, CH = 20;
    int row = wy / CH;
    int xo = (row & 1) ? CW / 2 : 0;
    int cx = (wx + xo) / CW;
    uint64_t h = hash2(seed, cx, row, 7);
    double j = (double)(h & 0xFF) / 255.0;            /* Ton pro Stein */
    int fx = (wx + xo) % CW, fy = wy % CH;
    int mortar = (fx < 2 || fy < 2);
    int r = 118 + (int)(j * 34.0), g = 112 + (int)(j * 28.0), b = 102 + (int)(j * 22.0);
    if (mortar) { r = 84; g = 80; b = 74; }
    r = (int)(r * mod); g = (int)(g * mod); b = (int)(b * mod);
    if (r > 255) r = 255; if (g > 255) g = 255; if (b > 255) b = 255;
    return PK(r, g, b, 255);
}

/* Rasterisiert ein Wegsegment (Breite ROAD_W) in den Chunk.
 * Weg-Pixel werden immer passierbar gemacht (col=0) -> Brücken über
 * Wasser funktionieren, weil Wege NACH wasserhaltigen Elementen
 * gestempelt werden. */
static void stampRoadSeg(Ctx *c, const MG_RoadSeg *s)
{
    uint64_t seed = c->L->seed;
    int half = ROAD_W / 2;
    int pad = half + 48;
    int x1 = (s->x1 < s->x2 ? s->x1 : s->x2) - pad;
    int x2 = (s->x1 > s->x2 ? s->x1 : s->x2) + pad;
    int y1 = (s->y1 < s->y2 ? s->y1 : s->y2) - pad;
    int y2 = (s->y1 > s->y2 ? s->y1 : s->y2) + pad;
    /* Clip auf Chunk */
    if (x1 < c->x0) x1 = c->x0;
    if (y1 < c->y0) y1 = c->y0;
    if (x2 > c->x0 + c->cs) x2 = c->x0 + c->cs;
    if (y2 > c->y0 + c->cs) y2 = c->y0 + c->cs;
    for (int wy = y1; wy < y2; wy++) {
        for (int wx = x1; wx < x2; wx++) {
            double d = distToSeg(wx + 0.5, wy + 0.5, s);
            int lx = LX(c, wx), ly = LY(c, wy);
            if (d <= half) {
                double mod = 0.92 + 0.16 * fbm(seed, wx * 0.01, wy * 0.01, 2, 31);
                uint32_t col = cobbleColor(seed, wx, wy, mod);
                /* Randstein: dunklerer Saum direkt an der Wegkante */
                if (d > half - 7) col = blendpx(col, PK(58, 54, 50, 255), 150);
                put(c, lx, ly, col);
                setcol(c, lx, ly, 0);
            } else if (d <= half + 40) {
                /* Erd-Schulter zum Weg hin, gebridgelt */
                double t = 1.0 - (d - half) / 40.0;
                double p = t * t * 0.85;
                if (hash01(seed, wx, wy, 91) < p) {
                    uint32_t dirt = PK(112, 94, 68, 255);
                    putblend(c, lx, ly, dirt, 200);
                }
            }
        }
    }
}

static void stampRoads(Ctx *c)
{
    for (int i = 0; i < c->L->nSegs; i++) stampRoadSeg(c, &c->L->segs[i]);
}

/* Kreisförmige Wegfläche (Platz) */
static void stampRoadDisc(Ctx *c, int ccx, int ccy, int r)
{
    uint64_t seed = c->L->seed;
    int x1 = c->x0, y1 = c->y0;
    int x2 = c->x0 + c->cs, y2 = c->y0 + c->cs;
    int ax1 = ccx - r - 8, ax2 = ccx + r + 8, ay1 = ccy - r - 8, ay2 = ccy + r + 8;
    if (ax1 < x1) ax1 = x1; if (ay1 < y1) ay1 = y1;
    if (ax2 > x2) ax2 = x2; if (ay2 > y2) ay2 = y2;
    for (int wy = ay1; wy < ay2; wy++) {
        for (int wx = ax1; wx < ax2; wx++) {
            double d = hypot(wx + 0.5 - ccx, wy + 0.5 - ccy);
            if (d <= r) {
                double mod = 0.92 + 0.16 * fbm(seed, wx * 0.01, wy * 0.01, 2, 31);
                put(c, LX(c, wx), LY(c, wy), cobbleColor(seed, wx, wy, mod));
                setcol(c, LX(c, wx), LY(c, wy), 0);
            }
        }
    }
}

/* ------------------------------------------------------------------ */
/* Wasser                                                                  */
/* ------------------------------------------------------------------ */

static void stampPond(Ctx *c, int ccx, int ccy, int r, uint64_t key)
{
    uint64_t seed = c->L->seed;
    int pad = r + 60;
    int x1 = ccx - pad, y1 = ccy - pad, x2 = ccx + pad, y2 = ccy + pad;
    if (x1 < c->x0) x1 = c->x0; if (y1 < c->y0) y1 = c->y0;
    if (x2 > c->x0 + c->cs) x2 = c->x0 + c->cs;
    if (y2 > c->y0 + c->cs) y2 = c->y0 + c->cs;
    for (int wy = y1; wy < y2; wy++) {
        for (int wx = x1; wx < x2; wx++) {
            double dx = wx + 0.5 - ccx, dy = wy + 0.5 - ccy;
            double d = hypot(dx, dy);
            double ang = atan2(dy, dx);
            double pr = r * (0.80 + 0.28 * vnoise(key, cos(ang) * 2.2 + 40.0, sin(ang) * 2.2 + 40.0, 5));
            int lx = LX(c, wx), ly = LY(c, wy);
            if (d < pr) {
                double depth = 1.0 - d / pr;
                int r_ = 34 - (int)(depth * 12), g_ = 88 - (int)(depth * 26), b_ = 128 - (int)(depth * 30);
                double rip = 0.5 + 0.5 * sin(d * 0.45 + fbm(seed, wx * 0.05, wy * 0.05, 2, 55) * 6.0);
                uint32_t col = PK(r_, g_, b_, 255);
                col = blendpx(col, PK(150, 190, 210, 255), (int)(rip * 26));
                put(c, lx, ly, col);
                setcol(c, lx, ly, 1);
            } else if (d < pr + 20) {
                double p = 1.0 - (d - pr) / 20.0;
                if (hash01(seed, wx, wy, 93) < p * 0.8)
                    putblend(c, lx, ly, PK(128, 112, 82, 255), 210);  /* Ufer */
            }
        }
    }
}

/* Fließender Fluss: Die Wassermitte ist analytisch (riverY-Funktion des
 * jeweiligen Layouts). Wege werden NACH dem Wasser gestempelt und setzen
 * col=0 -> Straßen über dem Fluss werden zu behbaren Brücken. */

static void stampRiverBand(Ctx *c, double (*centerFn)(uint64_t, double), int halfW)
{
    uint64_t seed = c->L->seed;
    int x1 = c->x0, x2 = c->x0 + c->cs;
    /* y-Bereich des Flusses grob bestimmen */
    double ymin = 1e30, ymax = -1e30;
    for (int wx = x1; wx <= x2; wx += 64) {
        double yc = centerFn(seed, wx);
        if (yc - halfW - 40 < ymin) ymin = yc - halfW - 40;
        if (yc + halfW + 40 > ymax) ymax = yc + halfW + 40;
    }
    int y1 = (int)ymin, y2 = (int)ymax;
    if (y1 < c->y0) y1 = c->y0;
    if (y2 > c->y0 + c->cs) y2 = c->y0 + c->cs;
    for (int wy = y1; wy < y2; wy++) {
        for (int wx = x1; wx < x2; wx++) {
            double yc = centerFn(seed, wx + 0.5);
            double pert = (fbm(seed, wx * 0.006, 7.7, 2, 61) - 0.5) * 90.0;
            double d = fabs(wy + 0.5 - (yc + pert));
            int lx = LX(c, wx), ly = LY(c, wy);
            if (d < halfW) {
                double depth = 1.0 - d / halfW;
                int r_ = 36 - (int)(depth * 12), g_ = 92 - (int)(depth * 28), b_ = 130 - (int)(depth * 34);
                double rip = 0.5 + 0.5 * sin(wx * 0.05 + fbm(seed, wx * 0.03, wy * 0.03, 2, 63) * 8.0);
                uint32_t col = PK(r_, g_, b_, 255);
                col = blendpx(col, PK(160, 200, 216, 255), (int)(rip * 30));
                put(c, lx, ly, col);
                setcol(c, lx, ly, 1);
            } else if (d < halfW + 22) {
                double p = 1.0 - (d - halfW) / 22.0;
                if (hash01(seed, wx, wy, 95) < p * 0.85)
                    putblend(c, lx, ly, PK(126, 110, 80, 255), 215);
            }
        }
    }
}

/* ------------------------------------------------------------------ */
/* Gebäude (Dach von oben)                                                */
/* ------------------------------------------------------------------ */

static const int ROOF_STYLES[][3] = {
    { 156, 74, 52 },   /* Terrakotta */
    { 92, 98, 114 },    /* Schiefer */
    { 152, 122, 72 },   /* strohähnlich */
    { 112, 82, 56 },    /* Holz */
};
#define N_ROOF_STYLES 4

static void stampBuilding(Ctx *c, int x, int y, int w, int h, uint64_t key)
{
    uint64_t seed = c->L->seed;
    int style = (int)(hash2(seed, (int)key & 4095, (int)(key >> 12), 3) % N_ROOF_STYLES);
    int br = ROOF_STYLES[style][0], bg = ROOF_STYLES[style][1], bb = ROOF_STYLES[style][2];
    int x2 = x + w, y2 = y + h;
    /* Clip */
    int cx1 = x < c->x0 ? c->x0 : x, cx2 = x2 > c->x0 + c->cs ? c->x0 + c->cs : x2;
    int cy1 = y < c->y0 ? c->y0 : y, cy2 = y2 > c->y0 + c->cs ? c->y0 + c->cs : y2;
    int horiz = w >= h;   /* First entlang der längeren Achse */
    for (int wy = cy1; wy < cy2; wy++) {
        for (int wx = cx1; wx < cx2; wx++) {
            int lx = LX(c, wx), ly = LY(c, wy);
            /* First-Mitte für Ton-Hälften */
            int mid = horiz ? y + h / 2 : x + w / 2;
            int across = horiz ? wy : wx;
            int shade = (across < mid) ? 14 : -10;          /* Sonne von oben */
            double grain = 0.94 + 0.12 * fbm(seed, wx * 0.05, wy * 0.05, 2, 71);
            int r = br + shade, g = bg + shade, b = bb + shade;
            /* Dachziegel-/Bretter-Linien entlang des Firstes */
            int along = horiz ? wx : wy;
            int stripe = ((along / 16) & 1);
            if (!stripe) { r -= 8; g -= 8; b -= 8; }
            /* Firstkamm */
            int dmid = abs(across - mid);
            if (dmid < 6) { r -= 30; g -= 30; b -= 30; }
            else if (dmid < 12) { r += 10; g += 10; b += 10; }
            /* Traufscharten */
            int de = 0;
            if (wx == x) de = wx - x; else if (wx == x2 - 1) de = x2 - 1 - wx;
            int de2 = 0;
            if (wy == y) de2 = wy - y; else if (wy == y2 - 1) de2 = y2 - 1 - wy;
            int edge = (de < 8 ? de : (de2 < 8 ? de2 : 99));
            if (edge < 8) { r -= (int)(26 * (1.0 - edge / 8.0)); g -= (int)(26 * (1.0 - edge / 8.0)); b -= (int)(26 * (1.0 - edge / 8.0)); }
            r = (int)(r * grain); g = (int)(g * grain); b = (int)(b * grain);
            if (r < 0) r = 0; if (g < 0) g = 0; if (b < 0) b = 0;
            put(c, lx, ly, PK(r, g, b, 255));
            setcol(c, lx, ly, 1);
        }
    }
    /* Schornstein */
    if (hash2(seed, (int)key & 1023, (int)(key >> 10), 13) % 100 < 35 && w > 240 && h > 240) {
        int sx = horiz ? x + w / 4 : x + w - 90;
        int sy = horiz ? y + 60 : y + h / 4;
        for (int yy = sy; yy < sy + 44; yy++)
            for (int xx = sx; xx < sx + 44; xx++) {
                put(c, LX(c, xx), LY(c, yy), PK(96, 88, 84, 255));
            }
        for (int yy = sy + 44; yy < sy + 56; yy++)   /* Schatten */
            for (int xx = sx; xx < sx + 44; xx++)
                putblend(c, LX(c, xx), LY(c, yy), PK(0, 0, 0, 255), 70);
    }
}

/* ------------------------------------------------------------------ */
/* Bäume                                                                    */
/* ------------------------------------------------------------------ */

static void stampTree(Ctx *c, int ccx, int ccy, int r, uint64_t key)
{
    uint64_t seed = c->L->seed;
    int autumn = (hash2(seed, (int)key & 2047, (int)(key >> 11), 17) % 100) < 10;
    int pad = r + 16;
    int x1 = ccx - pad, y1 = ccy - pad, x2 = ccx + pad, y2 = ccy + pad;
    if (x1 < c->x0) x1 = c->x0; if (y1 < c->y0) y1 = c->y0;
    if (x2 > c->x0 + c->cs) x2 = c->x0 + c->cs;
    if (y2 > c->y0 + c->cs) y2 = c->y0 + c->cs;
    for (int wy = y1; wy < y2; wy++) {
        for (int wx = x1; wx < x2; wx++) {
            double dx = wx + 0.5 - ccx, dy = wy + 0.5 - ccy;
            double d = hypot(dx, dy);
            double ang = atan2(dy, dx);
            double pr = r * (0.86 + 0.22 * vnoise(key, cos(ang) * 1.8 + 20.0, sin(ang) * 1.8 + 20.0, 21));
            int lx = LX(c, wx), ly = LY(c, wy);
            if (d <= pr) {
                uint32_t col;
                if (d > pr - 9) {
                    col = autumn ? PK(96, 66, 30, 255) : PK(38, 64, 32, 255);
                } else {
                    double n = fbm(seed, wx * 0.06, wy * 0.06, 2, 27);
                    int base = 0;
                    if (autumn) {
                        base = 120 + (int)(n * 60);
                        col = PK(base, base / 2 + 40, 34, 255);
                    } else {
                        int g = 78 + (int)(n * 44);
                        col = PK(44 + (int)(n * 18), g, 36, 255);
                    }
                    /* Licht von oben-links: heller Blob */
                    double hd = hypot(wx + 0.5 - (ccx - r * 0.33), wy + 0.5 - (ccy - r * 0.33));
                    if (hd < r * 0.5) col = blendpx(col, PK(190, 210, 130, 255), 60);
                }
                put(c, lx, ly, col);
            }
        }
    }
    /* Stamm als Kollisions-Box (16x16) */
    for (int yy = ccy - 8; yy < ccy + 8; yy++)
        for (int xx = ccx - 8; xx < ccx + 8; xx++)
            block(c, LX(c, xx), LY(c, yy));
}

/* ------------------------------------------------------------------ */
/* Zäune, Hecken, Mauern, Gärten                                           */
/* ------------------------------------------------------------------ */

static void stampFenceLine(Ctx *c, int x1, int y1, int x2, int y2)
{
    uint64_t seed = c->L->seed;
    int horiz = (y1 == y2);
    int lx1 = x1 < x2 ? x1 : x2, lx2 = x1 > x2 ? x1 : x2;
    int ly1 = y1 < y2 ? y1 : y2, ly2 = y1 > y2 ? y1 : y2;
    if (lx1 < c->x0) lx1 = c->x0; if (lx2 > c->x0 + c->cs) lx2 = c->x0 + c->cs;
    if (ly1 < c->y0) ly1 = c->y0; if (ly2 > c->y0 + c->cs) ly2 = c->y0 + c->cs;
    for (int wy = ly1; wy < ly2; wy++) {
        for (int wx = lx1; wx < lx2; wx++) {
            int lx = LX(c, wx), ly = LY(c, wy);
            int along = horiz ? wx : wy;
            int across = horiz ? wy : wx;
            int post = ((along / 90) & 1) == 0 && (along % 90) < 10;
            int rail = (across == y1 && !post);
            uint32_t col;
            if (post) col = PK(92, 66, 42, 255);
            else if (rail) col = PK(134, 104, 68, 255);
            else continue;
            put(c, lx, ly, col);
            if (post) setcol(c, lx, ly, 1);
            else if (hash01(seed, along, across, 33) < 0.5) setcol(c, lx, ly, 1);
        }
    }
}

static void stampHedgeBlock(Ctx *c, int x, int y, int w, int h)
{
    uint64_t seed = c->L->seed;
    int cx1 = x < c->x0 ? c->x0 : x, cx2 = x + w > c->x0 + c->cs ? c->x0 + c->cs : x + w;
    int cy1 = y < c->y0 ? c->y0 : y, cy2 = y + h > c->y0 + c->cs ? c->y0 + c->cs : y + h;
    for (int wy = cy1; wy < cy2; wy++) {
        for (int wx = cx1; wx < cx2; wx++) {
            double n = fbm(seed, wx * 0.08, wy * 0.08, 2, 41);
            int g = 66 + (int)(n * 50);
            put(c, LX(c, wx), LY(c, wy), PK(34 + (int)(n * 16), g, 30, 255));
            setcol(c, LX(c, wx), LY(c, wy), 1);
        }
    }
}

static void stampWallRect(Ctx *c, int x, int y, int w, int h, int t, int gateMask)
{
    uint64_t seed = c->L->seed;
    /* gateMask: 1=NORD 2=OST 4=SUED 5... Bits: 1=N,2=O,4=S,8=W */
    struct { int x1, y1, x2, y2; int gate; } bands[4] = {
        { x, y, x + w, y + t, 1 },                 /* Nord */
        { x + w - t, y, x + w, y + h, 2 },         /* Ost */
        { x, y + h - t, x + w, y + h, 4 },         /* Süd */
        { x, y, x + t, y + h, 8 },                  /* West */
    };
    for (int b = 0; b < 4; b++) {
        int gx1 = 0, gx2 = 0;   /* Tor-Lücke (wenn gateMask-Bit gesetzt) */
        if (bands[b].gate & gateMask) {
            int mid = (b < 2) ? (bands[b].x1 + bands[b].x2) / 2 : (bands[b].y1 + bands[b].y2) / 2;
            gx1 = mid - ROAD_W / 2; gx2 = mid + ROAD_W / 2;
        }
        for (int wy = bands[b].y1; wy < bands[b].y2; wy++) {
            for (int wx = bands[b].x1; wx < bands[b].x2; wx++) {
                if (gx2 > gx1) {
                    if (b == 0 || b == 2) { if (wx >= gx1 && wx < gx2) continue; }
                    else { if (wy >= gx1 && wy < gx2) continue; }
                }
                int lx = LX(c, wx), ly = LY(c, wy);
                /* Steinquader-Verband */
                int row = wy / 26;
                int xo = (row & 1) ? 30 : 0;
                int bx = (wx + xo) / 60;
                double j = (double)(hash2(seed, bx, row, 43) & 0xFF) / 255.0;
                int fx = (wx + xo) % 60, fy = wy % 26;
                int mortar = (fx < 3 || fy < 3);
                int v = mortar ? 92 : 128 + (int)(j * 40);
                put(c, lx, ly, PK(v, v - 4, v - 10, 255));
                setcol(c, lx, ly, 1);
            }
        }
    }
}

static void stampGarden(Ctx *c, int x, int y, int w, int h, uint64_t key)
{
    uint64_t seed = c->L->seed;
    int cx1 = x < c->x0 ? c->x0 : x, cx2 = x + w > c->x0 + c->cs ? c->x0 + c->cs : x + w;
    int cy1 = y < c->y0 ? c->y0 : y, cy2 = y + h > c->y0 + c->cs ? c->y0 + c->cs : y + h;
    for (int wy = cy1; wy < cy2; wy++) {
        for (int wx = cx1; wx < cx2; wx++) {
            int rowBand = ((wy - y) / 26) & 1;
            uint32_t col;
            if (rowBand) col = PK(96, 72, 48, 255);           /* Ackerfurche */
            else col = PK(110, 86, 56, 255);
            double f = hash01(seed, wx, wy, (int)(key & 255));
            if (f < 0.10) col = PK(84, 128, 52, 255);          /* Pflanzen */
            else if (f < 0.13) col = PK(196, 176, 84, 255);    /* Blüten */
            put(c, LX(c, wx), LY(c, wy), col);
        }
    }
}

/* ------------------------------------------------------------------ */
/* Deko: Karren, Fässer, Geröll, Heu, Kisten                              */
/* ------------------------------------------------------------------ */

static void stampCart(Ctx *c, int x, int y, int horiz, uint64_t key)
{
    (void)key;
    int w = horiz ? 130 : 70, h = horiz ? 70 : 130;
    for (int wy = y; wy < y + h; wy++)
        for (int wx = x; wx < x + w; wx++)
            put(c, LX(c, wx), LY(c, wy), PK(124, 92, 58, 255));
    /* Bretter */
    for (int i = 0; i < (horiz ? h : w); i += 14) {
        if (horiz) for (int wx = x; wx < x + w; wx++) put(c, LX(c, wx), LY(c, y + i), PK(96, 70, 44, 255));
        else for (int wy = y; wy < y + h; wy++) put(c, LX(c, x + i), LY(c, wy), PK(96, 70, 44, 255));
    }
    /*_raeder */
    int wr = 20;
    int wheels[2][2];
    if (horiz) { wheels[0][0] = x + 24; wheels[0][1] = y + h + 6; wheels[1][0] = x + w - 24; wheels[1][1] = y + h + 6; }
    else { wheels[0][0] = x + w + 6; wheels[0][1] = y + 24; wheels[1][0] = x + w + 6; wheels[1][1] = y + h - 24; }
    for (int k = 0; k < 2; k++) {
        for (int wy = wheels[k][1] - wr; wy <= wheels[k][1] + wr; wy++)
            for (int wx = wheels[k][0] - wr; wx <= wheels[k][0] + wr; wx++) {
                double d = hypot(wx - wheels[k][0], wy - wheels[k][1]);
                if (d <= wr) put(c, LX(c, wx), LY(c, wy), d > wr - 6 ? PK(58, 42, 28, 255) : PK(88, 64, 40, 255));
            }
    }
}

static void stampBarrel(Ctx *c, int x, int y, int r)
{
    for (int wy = y - r; wy <= y + r; wy++)
        for (int wx = x - r; wx <= x + r; wx++) {
            double d = hypot(wx - x, wy - y);
            if (d <= r) {
                int v = (d > r - 4) ? 74 : 108 + (int)(20 * sin(atan2(wy - y, wx - x) * 6.0));
                put(c, LX(c, wx), LY(c, wy), PK(v + 20, v - 10, v - 34, 255));
            }
        }
}

static void stampRubble(Ctx *c, int x, int y, int n, uint64_t key)
{
    uint64_t seed = c->L->seed;
    for (int i = 0; i < n; i++) {
        int ox = (int)((hash01(seed, (int)key + i * 7, i, 51) - 0.5) * 160);
        int oy = (int)((hash01(seed, i, (int)key + i * 5, 53) - 0.5) * 160);
        int r = 6 + (int)(hash01(seed, i, i, 57) * 14);
        int v = 110 + (int)(hash01(seed, i * 3, i, 59) * 50);
        for (int wy = y + oy - r; wy <= y + oy + r; wy++)
            for (int wx = x + ox - r; wx <= x + ox + r; wx++) {
                if (hypot(wx - (x + ox), wy - (y + oy)) <= r)
                    put(c, LX(c, wx), LY(c, wy), PK(v, v - 4, v - 8, 255));
            }
    }
}

static void stampHay(Ctx *c, int x, int y, int w, int h)
{
    for (int wy = y; wy < y + h; wy++)
        for (int wx = x; wx < x + w; wx++) {
            double n = ((wx * 7 + wy * 13) % 17) / 17.0;
            int v = 176 + (int)(n * 40);
            put(c, LX(c, wx), LY(c, wy), PK(v, v - 26, 66, 255));
        }
}

static void stampCrate(Ctx *c, int x, int y, int s)
{
    for (int wy = y; wy < y + s; wy++)
        for (int wx = x; wx < x + s; wx++) {
            int edge = (wx == x || wy == y || wx == x + s - 1 || wy == y + s - 1);
            int cross = (abs((wx - x) - (wy - y)) < 3 || abs((wx - x) - (s - 1 - (wy - y))) < 3);
            put(c, LX(c, wx), LY(c, wy), edge ? PK(92, 66, 40, 255) : (cross ? PK(112, 84, 52, 255) : PK(138, 106, 66, 255)));
        }
}

/* ------------------------------------------------------------------ */
/* Overlay: Torbogen (Helden laufen darunter durch)                        */
/* ------------------------------------------------------------------ */

static void stampArch(Ctx *c, int x, int y, int horiz, uint64_t key)
{
    if (!c->ov) return;
    (void)key;
    /* horiz=1: Strasse verläuft horizontal (O/W) -> Bogen spannt nord-sued */
    int span = ROAD_W + 120;       /* über die Straße hinaus */
    int thick = 46;                 /* Sichtbarkeit entlang der Fahrtrichtung */
    int x1, y1, x2, y2;
    if (horiz) { x1 = x - thick / 2; x2 = x + thick / 2; y1 = y - span / 2; y2 = y + span / 2; }
    else { x1 = x - span / 2; x2 = x + span / 2; y1 = y - thick / 2; y2 = y + thick / 2; }
    if (x1 < c->x0) x1 = c->x0;
    if (y1 < c->y0) y1 = c->y0;
    if (x2 > c->x0 + c->cs) x2 = c->x0 + c->cs;
    if (y2 > c->y0 + c->cs) y2 = c->y0 + c->cs;
    for (int wy = y1; wy < y2; wy++) {
        for (int wx = x1; wx < x2; wx++) {
            int lx = wx - c->x0, ly = wy - c->y0;
            int across = horiz ? wy : wx;   /* quer zur Straße */
            int along = horiz ? wx : wy;
            int mid = horiz ? y : x;
            int dmid = abs(across - mid);
            /* Steinbogen: heller Schlussel am Wegmittelpunkt, dunkler zu den Pfeilern */
            int v = 148 - (int)(dmid * 0.10);
            int mortar = ((along % 24) < 3) || ((wy % thick) < 3);
            if (mortar) v -= 34;
            c->ov[ly * c->cs + lx] = PK(v, v - 6, v - 14, 255);
        }
    }
    /* Pfeiler an beiden Enden */
    int pr = 40;
    int ends[2][2];
    if (horiz) { ends[0][0] = x; ends[0][1] = y - span / 2 + pr; ends[1][0] = x; ends[1][1] = y + span / 2 - pr; }
    else { ends[0][0] = x - span / 2 + pr; ends[0][1] = y; ends[1][0] = x + span / 2 - pr; ends[1][1] = y; }
    for (int k = 0; k < 2; k++) {
        for (int wy = ends[k][1] - pr; wy <= ends[k][1] + pr; wy++)
            for (int wx = ends[k][0] - pr; wx <= ends[k][0] + pr; wx++) {
                double d = hypot(wx - ends[k][0], wy - ends[k][1]);
                if (d <= pr) {
                    int lx = wx - c->x0, ly = wy - c->y0;
                    if ((unsigned)lx < (unsigned)c->cs && (unsigned)ly < (unsigned)c->cs) {
                        int v = d > pr - 8 ? 96 : 156;
                        c->ov[ly * c->cs + lx] = PK(v, v - 8, v - 16, 255);
                    }
                }
            }
    }
}

/* =====================================================================
 * Layout 1: GRID_VILLAGE - orthogonales Strassennetz, Höfe, Gärtner
 * ===================================================================== */

static void genGridVillage(const MG_LayoutDef *L, int cx, int cy, int cs,
                           uint32_t *px, uint8_t *col, uint32_t *ov)
{
    Ctx c = { L, cx, cy, cs, cx * cs, cy * cs, px, col, ov };
    memset(col, 0, (size_t)cs * cs);
    if (ov) memset(ov, 0, (size_t)cs * cs * 4);
    fillGrass(&c);

    /* Strassen werden über stampRoads() gestempelt (L->segs).
     * Blöcke zwischen den Wegen belegen. */
    const int spacing = 1600;
    int road0 = 500;   /* erste Wegmittellinie, 100-Grid */
    for (int bi = -1; bi <= (L->worldW / spacing); bi++) {
        for (int bj = -1; bj <= (L->worldH / spacing); bj++) {
            uint64_t key = hash2(L->seed, bi, bj, 101);
            int mode = (int)(key % 4);
            /* Block-Innenraum zwischen Wegkanten + 100 Reserve */
            int bx1 = road0 + bi * spacing + ROAD_W / 2 + 100;
            int by1 = road0 + bj * spacing + ROAD_W / 2 + 100;
            int bx2 = road0 + (bi + 1) * spacing - ROAD_W / 2 - 100;
            int by2 = road0 + (bj + 1) * spacing - ROAD_W / 2 - 100;
            if (bi < 0 || bj < 0) {
                /* Aussensehalb des Netzes: lichte Wald-/ Feldlandschaft */
                if (hash01(L->seed, bi * 31 + 7, bj * 17, 111) < 0.4) {
                    int tx = ((bx1 + bx2) / 2 / GRID) * GRID;
                    int ty = ((by1 + by2) / 2 / GRID) * GRID;
                    int n = 2 + (int)(hash01(L->seed, bi, bj, 113) * 4);
                    for (int t = 0; t < n; t++) {
                        int ox = (int)((hash01(L->seed, t, bi + bj, 127) - 0.5) * 900);
                        int oy = (int)((hash01(L->seed, bi, t, 131) - 0.5) * 900);
                        stampTree(&c, ((tx + ox) / GRID) * GRID, ((ty + oy) / GRID) * GRID,
                                  60 + (int)(hash01(L->seed, t, t, 137) * 70), hash2(L->seed, t, tx + ty, 139));
                    }
                }
                continue;
            }
            if (bx2 - bx1 < 200 || by2 - by1 < 200) continue;
            if (bx2 <= 0 || by2 <= 0 || bx1 >= L->worldW || by1 >= L->worldH) continue;
            switch (mode) {
            case 0: {  /* Dorf: 2-4 Gebäude */
                int n = 2 + (int)(hash01(L->seed, bi, bj, 149) * 3);
                for (int t = 0; t < n; t++) {
                    int w = (3 + (int)(hash01(L->seed, t * 3, bi, 151) * 4)) * GRID;
                    int h = (3 + (int)(hash01(L->seed, t * 5, bj, 157) * 4)) * GRID;
                    int px_ = bx1 + (int)(hash01(L->seed, t, t + bi, 163) * (double)(bx2 - bx1 - w));
                    int py_ = by1 + (int)(hash01(L->seed, bj + t, t, 167) * (double)(by2 - by1 - h));
                    px_ = (px_ / GRID) * GRID; py_ = (py_ / GRID) * GRID;
                    stampBuilding(&c, px_, py_, w, h, hash2(L->seed, t, px_ + py_, 173));
                }
                if (hash01(L->seed, bi * 7, bj * 13, 179) < 0.5)
                    stampCart(&c, ((bx1 + bx2) / 2 / GRID) * GRID, ((by1 + by2) / 2 / GRID) * GRID,
                              (int)(hash01(L->seed, bi, bj, 181) * 2), hash2(L->seed, bi, bj, 191));
                break;
            }
            case 1: {  /* Hof: Garten + Zaun + Scheune */
                int gw = 5 * GRID, gh = 4 * GRID;
                int gx = bx1 + (int)(hash01(L->seed, bi, bj, 193) * (double)((bx2 - bx1 - gw) / GRID)) * GRID;
                int gy = by1 + (int)(hash01(L->seed, bj, bi, 197) * (double)((by2 - by1 - gh) / GRID)) * GRID;
                stampGarden(&c, gx, gy, gw, gh, hash2(L->seed, gx, gy, 199));
                stampFenceLine(&c, gx, gy, gx + gw, gy);
                stampFenceLine(&c, gx, gy + gh, gx + gw, gy + gh);
                stampFenceLine(&c, gx, gy, gx, gy + gh);
                stampFenceLine(&c, gx + gw, gy, gx + gw, gy + gh);
                int bw = 4 * GRID, bh = 3 * GRID;
                stampBuilding(&c, bx1, by2 - bh - GRID, bw, bh, hash2(L->seed, gx, gy, 211));
                if (hash01(L->seed, bi, bj, 223) < 0.6)
                    stampHay(&c, gx + gw + GRID, gy, 3 * GRID, 2 * GRID);
                break;
            }
            case 2: {  /* Hain: Baumgruppe + ggf. Teich */
                int n = 4 + (int)(hash01(L->seed, bi, bj, 227) * 5);
                for (int t = 0; t < n; t++) {
                    int tx = bx1 + (int)(hash01(L->seed, t * 11, bi, 229) * (double)(bx2 - bx1));
                    int ty = by1 + (int)(hash01(L->seed, t * 13, bj, 233) * (double)(by2 - by1));
                    stampTree(&c, (tx / GRID) * GRID, (ty / GRID) * GRID,
                              55 + (int)(hash01(L->seed, t, tx, 239) * 75), hash2(L->seed, t, ty, 241));
                }
                if (hash01(L->seed, bi * 3, bj * 5, 251) < 0.35)
                    stampPond(&c, (bx1 + bx2) / 2, (by1 + by2) / 2,
                              140 + (int)(hash01(L->seed, bi, bj, 257) * 160), hash2(L->seed, bi, bj, 263));
                stampRubble(&c, (bx1 + bx2) / 2, by1, 5, hash2(L->seed, bi, bj, 269));
                break;
            }
            case 3: {  /* Feld: lange Beete + vereinzelte Bäume */
                int rows = 2 + (int)(hash01(L->seed, bi, bj, 271) * 2);
                for (int t = 0; t < rows; t++) {
                    int gy = by1 + t * 3 * GRID + GRID;
                    stampGarden(&c, bx1, gy, bx2 - bx1, 2 * GRID, hash2(L->seed, t, bi, 277));
                }
                stampFenceLine(&c, bx1, by1, bx2, by1);
                stampFenceLine(&c, bx1, by2, bx2, by2);
                if (hash01(L->seed, bi, bj, 281) < 0.5)
                    stampTree(&c, ((bx1 + bx2) / 2 / GRID) * GRID, ((by1 + by2) / 2 / GRID) * GRID, 90, hash2(L->seed, bi, bj, 283));
                break;
            }
            }
        }
    }

    /* Torbögen an einigen Kreuzungen (Overlay) */
    if (ov) {
        for (int i = 0; i <= L->worldW / spacing; i++) {
            for (int j = 0; j <= L->worldH / spacing; j++) {
                if ((i + j) % 3 == 1) {
                    int ax = road0 + i * spacing, ay = road0 + j * spacing;
                    /* Chunk-Überlappung prüfen */
                    if (ax + 200 >= c.x0 && ax - 200 < c.x0 + c.cs &&
                        ay + 200 >= c.y0 && ay - 200 < c.y0 + c.cs) {
                        /* Bogen quer zur horizontalen Straße -> vertikal spannen */
                        stampArch(&c, ax, ay, 0, hash2(L->seed, i, j, 293));
                    }
                }
            }
        }
    }
    stampRoads(&c);
}

/* =====================================================================
 * Registry (vorläufig; wird unten vollständig befüllt)
 * ===================================================================== */

static MG_LayoutDef g_layouts[5];
static int g_nLayouts = 0;

int MG_Layouts_Count(void) { return g_nLayouts; }

const MG_LayoutDef *MG_LayoutDefGet(int map)
{
    if (map < 0 || map >= g_nLayouts) return NULL;
    return &g_layouts[map];
}

/* ------------------------------------------------------------------ */
/* Deko-Hilfe: Marktstand (Plane von oben) + Brunnen                       */
/* ------------------------------------------------------------------ */

static void stampStall(Ctx *c, int x, int y, int w, int h, int colorIdx)
{
    static const int CANOPY[4][3] = {
        { 168, 52, 48 }, { 52, 92, 152 }, { 152, 128, 56 }, { 96, 128, 72 },
    };
    int cr = CANOPY[colorIdx & 3][0], cg = CANOPY[colorIdx & 3][1], cb = CANOPY[colorIdx & 3][2];
    for (int wy = y; wy < y + h; wy++)
        for (int wx = x; wx < x + w; wx++) {
            int stripe = ((wx - x) / 20) & 1;
            int v = stripe ? 24 : 0;
            put(c, LX(c, wx), LY(c, wy), PK(cr - v, cg - v, cb - v, 255));
        }
    /* Schatten nach unten-rechts */
    for (int wx = x + 8; wx < x + w + 8; wx++)
        putblend(c, LX(c, wx), LY(c, y + h), PK(0, 0, 0, 255), 60);
}

static void stampWell(Ctx *c, int x, int y)
{
    int r = 34;
    for (int wy = y - r - 4; wy <= y + r + 4; wy++)
        for (int wx = x - r - 4; wx <= x + r + 4; wx++) {
            double d = hypot(wx - x, wy - y);
            if (d <= r && d >= r - 12) put(c, LX(c, wx), LY(c, wy), PK(132, 128, 122, 255));
            else if (d < r - 12) put(c, LX(c, wx), LY(c, wy), PK(38, 58, 74, 255));
        }
    /* Holz-Dachbalken */
    for (int wx = x - r; wx <= x + r; wx++) { put(c, LX(c, wx), LY(c, y - 2), PK(110, 82, 52, 255)); put(c, LX(c, wx), LY(c, y + 2), PK(110, 82, 52, 255)); }
}

static void stampFlowers(Ctx *c, int x, int y, int w, int h, uint64_t key)
{
    uint64_t seed = c->L->seed;
    int n = 20 + (int)(hash01(seed, (int)key & 1023, (int)(key >> 10), 61) * 30);
    for (int i = 0; i < n; i++) {
        int fx = x + (int)(hash01(seed, i, (int)key, 67) * w);
        int fy = y + (int)(hash01(seed, (int)key, i, 71) * h);
        int kind = (int)(hash01(seed, i * 3, i, 73) * 4);
        uint32_t col = kind == 0 ? PK(196, 64, 64, 255) : kind == 1 ? PK(212, 188, 72, 255)
                     : kind == 2 ? PK(172, 96, 168, 255) : PK(220, 220, 210, 255);
        for (int yy = fy; yy < fy + 5; yy++)
            for (int xx = fx; xx < fx + 5; xx++)
                put(c, LX(c, xx), LY(c, yy), col);
    }
}

/* =====================================================================
 * Layout 2: RING_CITY - konzentrische Ringstraßen + Radialen + Platz
 * ===================================================================== */

static void genRingCity(const MG_LayoutDef *L, int cx, int cy, int cs,
                        uint32_t *px, uint8_t *col, uint32_t *ov)
{
    Ctx c = { L, cx, cy, cs, cx * cs, cy * cs, px, col, ov };
    memset(col, 0, (size_t)cs * cs);
    if (ov) memset(ov, 0, (size_t)cs * cs * 4);
    fillGrass(&c);

    stampRoadDisc(&c, 4100, 4100, 750);   /* Zentraler Platz */
    stampRoads(&c);                        /* Ringe + Radialen */

    const int R[3] = { 1000, 2200, 3400 };
    /* Bauliche Wedges zwischen den Ringen (8 Sektoren à 45°) */
    for (int band = 0; band < 3; band++) {
        int rIn  = (band == 0) ? R[0] + ROAD_W / 2 + 100 : R[band - 1] + ROAD_W / 2 + 100;
        int rOut = (band == 2) ? 4700 : R[band] - ROAD_W / 2 - 100;
        for (int s = 0; s < 8; s++) {
            uint64_t key = hash2(L->seed, band * 8 + s, band, 307);
            int mode = (int)(key % 4);
            double a0 = (s * 45.0 + 22.5) * M_PI / 180.0;
            double rad = (rIn + rOut) / 2.0;
            int bx = (int)(4100.0 + cos(a0) * rad);
            int by = (int)(4100.0 + sin(a0) * rad);
            bx = (bx / GRID) * GRID; by = (by / GRID) * GRID;
            /* Aussenthalb von Ring 2: lockere Landschaft */
            if (band == 2 && mode == 3) {
                int n = 2 + (int)(hash01(L->seed, s, band, 311) * 4);
                for (int t = 0; t < n; t++) {
                    int ox = (int)((hash01(L->seed, t, s, 313) - 0.5) * 700);
                    int oy = (int)((hash01(L->seed, s, t, 317) - 0.5) * 700);
                    stampTree(&c, ((bx + ox) / GRID) * GRID, ((by + oy) / GRID) * GRID,
                              55 + (int)(hash01(L->seed, t, t, 331) * 70), hash2(L->seed, t, s, 337));
                }
                continue;
            }
            switch (mode) {
            case 0: {  /* Gebäudezeile */
                int n = 1 + (int)(hash01(L->seed, s, band, 349) * 3);
                for (int t = 0; t < n; t++) {
                    int w = (2 + (int)(hash01(L->seed, t, s * 3, 353) * 4)) * GRID;
                    int h = (2 + (int)(hash01(L->seed, s, t * 5, 359) * 3)) * GRID;
                    int ox = (int)((hash01(L->seed, t, t, 367) - 0.5) * 500);
                    int oy = (int)((hash01(L->seed, s + t, t, 373) - 0.5) * 500);
                    stampBuilding(&c, ((bx + ox) / GRID) * GRID, ((by + oy) / GRID) * GRID, w, h,
                                  hash2(L->seed, t, bx, 379));
                }
                break;
            }
            case 1: {  /* Garten + Zaun */
                int gw = 4 * GRID, gh = 3 * GRID;
                stampGarden(&c, bx - gw / 2, by - gh / 2, gw, gh, hash2(L->seed, s, band, 383));
                stampFenceLine(&c, bx - gw / 2, by - gh / 2, bx + gw / 2, by - gh / 2);
                stampFenceLine(&c, bx - gw / 2, by + gh / 2, bx + gw / 2, by + gh / 2);
                stampFenceLine(&c, bx - gw / 2, by - gh / 2, bx - gw / 2, by + gh / 2);
                stampFenceLine(&c, bx + gw / 2, by - gh / 2, bx + gw / 2, by + gh / 2);
                break;
            }
            case 2: {  /* Baumgruppe */
                int n = 3 + (int)(hash01(L->seed, s * 7, band, 389) * 4);
                for (int t = 0; t < n; t++) {
                    int ox = (int)((hash01(L->seed, t, s, 397) - 0.5) * 600);
                    int oy = (int)((hash01(L->seed, s, t, 399) - 0.5) * 600);
                    stampTree(&c, ((bx + ox) / GRID) * GRID, ((by + oy) / GRID) * GRID,
                              50 + (int)(hash01(L->seed, t, t, 401) * 80), hash2(L->seed, t, s + band, 409));
                }
                break;
            }
            default: break;  /* leer */
            }
        }
    }

    /* Torbögen an den 4 Kardinal-Einfahrten in den inneren Ring */
    if (ov) {
        struct { int x, y, horiz; } gates[4] = {
            { 4100 + 1000, 4100, 1 }, { 4100 - 1000, 4100, 1 },
            { 4100, 4100 + 1000, 0 }, { 4100, 4100 - 1000, 0 },
        };
        for (int g = 0; g < 4; g++)
            if (gates[g].x + 200 >= c.x0 && gates[g].x - 200 < c.x0 + c.cs &&
                gates[g].y + 200 >= c.y0 && gates[g].y - 200 < c.y0 + c.cs)
                stampArch(&c, gates[g].x, gates[g].y, gates[g].horiz, hash2(L->seed, g, 0, 411));
    }
    stampRoads(&c);
}

/* =====================================================================
 * Layout 3: RIVER_CROSSING - mäandernde Hauptstraße, Fluss mit Brücken
 * ===================================================================== */

static double riverY3(uint64_t seed, double wx)
{
    (void)seed;
    return 8200.0 + 220.0 * sin(wx / 900.0) + 80.0 * sin(wx / 331.0 + 1.0);
}
static double mainRoadX3(uint64_t seed, double wy)
{
    (void)seed;
    return 4100.0 + 900.0 * sin(wy / 1300.0) + 300.0 * sin(wy / 473.0 + 1.7);
}
static double sideRoadX3(uint64_t seed, double wy, int which)
{
    (void)seed;
    return which == 0 ? 1500.0 + 150.0 * sin(wy / 800.0)
                      : 6700.0 + 150.0 * sin(wy / 800.0 + 2.0);
}

static void genRiverCrossing(const MG_LayoutDef *L, int cx, int cy, int cs,
                             uint32_t *px, uint8_t *col, uint32_t *ov)
{
    Ctx c = { L, cx, cy, cs, cx * cs, cy * cs, px, col, ov };
    memset(col, 0, (size_t)cs * cs);
    if (ov) memset(ov, 0, (size_t)cs * cs * 4);
    fillGrass(&c);

    stampRiverBand(&c, riverY3, 260);   /* Fluss (Kollision) */
    stampRoads(&c);                        /* Straßen => Brücken passierbar */

    /* Gebäude entlang der Hauptstraße */
    for (int wy = 600; wy < L->worldH - 600; wy += 800) {
        uint64_t key = hash2(L->seed, wy / 800, 0, 419);
        int mode = (int)(key % 100);
        int xm = (int)mainRoadX3(L->seed, wy);
        if (mode < 50) {
            int side = ((key >> 8) & 1) ? 1 : -1;
            int off = 500 + (int)((key >> 12) % 3) * 150;
            int w = (3 + (int)((key >> 16) % 3)) * GRID;
            int h = (2 + ((key >> 20) % 3)) * GRID;
            int bx = xm + side * off;
            bx = (bx / GRID) * GRID;
            int by = (wy / GRID) * GRID;
            stampBuilding(&c, bx - (side > 0 ? 0 : w), by, w, h, hash2(L->seed, wy, 0, 421));
        } else if (mode < 65) {
            int n = 2 + (int)((key >> 8) % 3);
            for (int t = 0; t < n; t++) {
                int ox = (int)((hash01(L->seed, t, wy, 431) - 0.5) * 500);
                int oy = (int)((hash01(L->seed, wy, t, 433) - 0.5) * 500);
                stampTree(&c, ((xm + ox) / GRID) * GRID, ((wy + oy) / GRID) * GRID,
                          55 + (int)(hash01(L->seed, t, t, 439) * 70), hash2(L->seed, t, wy, 443));
            }
        }
    }

    /* Teiche in den Quadranten */
    struct { int x, y, r; } ponds[4] = {
        { 2000, 2200, 260 }, { 6300, 3600, 220 },
        { 2400, 12600, 240 }, { 6100, 15200, 280 },
    };
    for (int p = 0; p < 4; p++)
        if (ponds[p].x + 400 >= c.x0 && ponds[p].x - 400 < c.x0 + c.cs &&
            ponds[p].y + 400 >= c.y0 && ponds[p].y - 400 < c.y0 + c.cs)
            stampPond(&c, ponds[p].x, ponds[p].y, ponds[p].r, hash2(L->seed, p, 0, 449));

    /* Bäume an den Flussufern */
    for (int wx = c.x0 - ((c.x0) % 400); wx < c.x0 + c.cs; wx += 400) {
        uint64_t key = hash2(L->seed, wx / 400, 9, 457);
        if ((key % 100) < 45) {
            double ry = riverY3(L->seed, wx);
            int side = (key >> 8) & 1 ? 1 : -1;
            int ty = (int)(ry + side * (380 + (key % 200)));
            stampTree(&c, (wx / GRID) * GRID, (ty / GRID) * GRID,
                      60 + (int)((key % 70)), hash2(L->seed, wx, 9, 461));
        }
    }

    /* Torbögen an den 3 Brückenzufahrten (nordseitig) */
    if (ov) {
        int xs[3];
        xs[0] = (int)sideRoadX3(L->seed, 8200, 0);
        xs[1] = (int)mainRoadX3(L->seed, 8200);
        xs[2] = (int)sideRoadX3(L->seed, 8200, 1);
        for (int g = 0; g < 3; g++) {
            int ax = (xs[g] / GRID) * GRID;
            int ay = (int)(riverY3(L->seed, xs[g]) - 260 - 150);
            if (ax + 200 >= c.x0 && ax - 200 < c.x0 + c.cs &&
                ay + 200 >= c.y0 && ay - 200 < c.y0 + c.cs)
                stampArch(&c, ax, ay, 0, hash2(L->seed, g, 1, 463));
        }
    }
    stampRoads(&c);
}

/* =====================================================================
 * Layout 4: MAZE_GARDENS - verwinkelte Wege, Hecken-Gärten, Teiche
 * ===================================================================== */

static void genMazeGardens(const MG_LayoutDef *L, int cx, int cy, int cs,
                           uint32_t *px, uint8_t *col, uint32_t *ov)
{
    Ctx c = { L, cx, cy, cs, cx * cs, cy * cs, px, col, ov };
    memset(col, 0, (size_t)cs * cs);
    if (ov) memset(ov, 0, (size_t)cs * cs * 4);
    fillGrass(&c);
    stampRoads(&c);

    /* Hecken-Zellen: 400px-Raster; Zellen weit weg von Wegen werden
     * zu Hecken-Gartenräumen (Struktur im Wirrwarr). */
    const int H = 400;
    int cellX1 = (c.x0 / H) * H;
    for (int hx = cellX1; hx < c.x0 + c.cs; hx += H) {
        for (int hy = (c.y0 / H) * H; hy < c.y0 + c.cs; hy += H) {
            int ccx = hx + H / 2, ccy = hy + H / 2;
            if (ccx < 500 || ccy < 500 || ccx > L->worldW - 500 || ccy > L->worldH - 500) continue;
            uint64_t key = hash2(L->seed, hx / H, hy / H, 467);
            /* Mindestabstand zum nächsten Weg */
            double dmin = 1e30;
            for (int s = 0; s < L->nSegs; s++) {
                double d = distToSeg(ccx, ccy, &L->segs[s]);
                if (d < dmin) dmin = d;
            }
            if (dmin > 480 && (key % 100) < 42) {
                /* Hecke entlang einer Zellkante (auf 100-Grid) */
                int horiz = (int)((key >> 8) & 1);
                int hs = 28;
                if (horiz) {
                    int fy = ((ccy) / GRID) * GRID;
                    stampHedgeBlock(&c, (hx / GRID) * GRID, fy - hs / 2, H, hs);
                } else {
                    int fx = ((ccx) / GRID) * GRID;
                    stampHedgeBlock(&c, fx - hs / 2, (hy / GRID) * GRID, hs, H);
                }
            } else if (dmin > 480 && (key % 100) < 60) {
                /* Blumenwiese in der Gartenzelle */
                stampFlowers(&c, hx + 40, hy + 40, H - 80, H - 80, key);
            }
        }
    }

    /* Teiche + vereinzelte Bäume */
    const int P = 1200;
    for (int pxx = (c.x0 / P) * P; pxx < c.x0 + c.cs; pxx += P) {
        for (int pyy = (c.y0 / P) * P; pyy < c.y0 + c.cs; pyy += P) {
            uint64_t key = hash2(L->seed, pxx / P, pyy / P, 479);
            int ccx = pxx + P / 2, ccy = pyy + P / 2;
            if (ccx < 600 || ccy < 600 || ccx > L->worldW - 600 || ccy > L->worldH - 600) continue;
            if ((key % 100) < 16)
                stampPond(&c, (ccx / GRID) * GRID, (ccy / GRID) * GRID,
                          120 + (int)((key % 140)), hash2(L->seed, pxx, pyy, 487));
            else if ((key % 100) < 30) {
                stampTree(&c, ((ccx + 200) / GRID) * GRID, ((ccy - 150) / GRID) * GRID,
                          60 + (int)((key % 60)), hash2(L->seed, pxx, pyy, 491));
            }
        }
    }

    /* Torbögen an den 4 Stadttore (Weg-Startpunkten) */
    if (ov) {
        struct { int x, y, horiz; } gates[4] = {
            { 4100, 300, 0 }, { 4100, 7900, 0 }, { 300, 4100, 1 }, { 7900, 4100, 1 },
        };
        for (int g = 0; g < 4; g++)
            if (gates[g].x + 250 >= c.x0 && gates[g].x - 250 < c.x0 + c.cs &&
                gates[g].y + 250 >= c.y0 && gates[g].y - 250 < c.y0 + c.cs)
                stampArch(&c, gates[g].x, gates[g].y, gates[g].horiz, hash2(L->seed, g, 2, 499));
    }
    stampRoads(&c);
}

/* =====================================================================
 * Layout 5: CROSSROADS_KEEP - ummauerte Anlage, 4 Zufahrten, Markt
 * ===================================================================== */

static void genCrossroadsKeep(const MG_LayoutDef *L, int cx, int cy, int cs,
                              uint32_t *px, uint8_t *col, uint32_t *ov)
{
    Ctx c = { L, cx, cy, cs, cx * cs, cy * cs, px, col, ov };
    memset(col, 0, (size_t)cs * cs);
    if (ov) memset(ov, 0, (size_t)cs * cs * 4);
    fillGrass(&c);

    /* Umschließende Mauer mit 4 Toren */
    stampWallRect(&c, 2500, 2500, 3200, 3200, 48, 15);
    stampRoads(&c);   /* 4 Zufahrten durch die Tore (cleart Kollision) */

    /* Keep (Hauptgebäude) + Kasernen im Innenhof */
    stampBuilding(&c, 3500, 3750, 1200, 700, hash2(L->seed, 1, 0, 503));
    stampBuilding(&c, 2900, 2900, 500, 350, hash2(L->seed, 2, 0, 509));
    stampBuilding(&c, 4800, 4950, 500, 350, hash2(L->seed, 3, 0, 511));
    stampWell(&c, 4100, 4100);

    /* Innenhöfe: Gärten in den Ecken */
    struct { int x, y; } gyards[4] = { { 2800, 2800 }, { 5000, 2800 }, { 2800, 5000 }, { 5000, 5000 } };
    for (int g = 0; g < 4; g++) {
        stampGarden(&c, gyards[g].x, gyards[g].y, 400, 300, hash2(L->seed, g, 5, 521));
        stampFenceLine(&c, gyards[g].x, gyards[g].y, gyards[g].x + 400, gyards[g].y);
        stampFenceLine(&c, gyards[g].x, gyards[g].y + 300, gyards[g].x + 400, gyards[g].y + 300);
    }

    /* Markt vor den Toren: Standläuse, Kisten, Karren, Fässer */
    struct { int x, y; } markets[4] = { { 4100, 2100 }, { 4100, 6100 }, { 2100, 4100 }, { 6100, 4100 } };
    for (int m = 0; m < 4; m++) {
        uint64_t key = hash2(L->seed, m, 7, 541);
        for (int t = 0; t < 3; t++) {
            int ox = (int)((hash01(L->seed, t, m, 547) - 0.5) * 900);
            int oy = (int)((hash01(L->seed, m, t, 557) - 0.5) * 900);
            int sx = ((markets[m].x + ox) / GRID) * GRID;
            int sy = ((markets[m].y + oy) / GRID) * GRID;
            if ((m == 0 || m == 1)) { /* östlich/westlich: Straße läuft horizontal */
                stampStall(&c, sx, sy, 140, 100, (int)(key % 4) + t);
            } else {
                stampStall(&c, sx, sy, 100, 140, (int)(key % 4) + t);
            }
            if (t == 0) stampCrate(&c, sx + 180, sy + 40, 60);
            if (t == 1) stampBarrel(&c, sx - 160, sy + 120, 16);
        }
        if (m == 0) stampCart(&c, markets[m].x - 400, markets[m].y + 300, 1, key);
        if (m == 2) stampCart(&c, markets[m].x + 300, markets[m].y - 400, 0, key);
    }

    /* Eck-Waldgruppen + Außen-Farms */
    struct { int x, y; } corners[4] = { { 900, 900 }, { 7300, 900 }, { 900, 7300 }, { 7300, 7300 } };
    for (int k = 0; k < 4; k++) {
        uint64_t key = hash2(L->seed, k, 11, 563);
        int n = 6 + (int)(key % 6);
        for (int t = 0; t < n; t++) {
            int ox = (int)((hash01(L->seed, t, k, 569) - 0.5) * 1100);
            int oy = (int)((hash01(L->seed, k, t, 571) - 0.5) * 1100);
            stampTree(&c, ((corners[k].x + ox) / GRID) * GRID, ((corners[k].y + oy) / GRID) * GRID,
                      55 + (int)(hash01(L->seed, t, t, 577) * 80), hash2(L->seed, t, k, 587));
        }
        /* Farm zwischen Eckwald und Mauer */
        int fx = corners[k].x < 4100 ? 1500 : 6300;
        int fy = corners[k].y < 4100 ? 1500 : 6300;
        if (k == 0 || k == 3) {
            stampGarden(&c, fx, fy, 500, 400, hash2(L->seed, k, 13, 589));
            stampFenceLine(&c, fx, fy, fx + 500, fy);
            stampFenceLine(&c, fx, fy + 400, fx + 500, fy + 400);
            stampFenceLine(&c, fx, fy, fx, fy + 400);
            stampFenceLine(&c, fx + 500, fy, fx + 500, fy + 400);
            stampHay(&c, fx + 600, fy + 100, 200, 150);
        }
    }

    /* Torbögen über die 4 Zufahrten (Overlay) */
    if (ov) {
        struct { int x, y, horiz; } gates[4] = {
            { 4100, 2500, 0 }, { 4100, 5700, 0 }, { 2500, 4100, 1 }, { 5700, 4100, 1 },
        };
        for (int g = 0; g < 4; g++)
            if (gates[g].x + 250 >= c.x0 && gates[g].x - 250 < c.x0 + c.cs &&
                gates[g].y + 250 >= c.y0 && gates[g].y - 250 < c.y0 + c.cs)
                stampArch(&c, gates[g].x, gates[g].y, gates[g].horiz, hash2(L->seed, g, 17, 593));
    }
    stampRoads(&c);
}

/* =====================================================================
 * Weg-Netz-Aufbau (deterministisch, bei MG_Init)
 * ===================================================================== */

static MG_RoadSeg *segsGrid(int *n)
{
    *n = 10;
    MG_RoadSeg *s = malloc(sizeof(MG_RoadSeg) * 10);
    for (int i = 0; i < 5; i++) { s[i] = (MG_RoadSeg){ 500 + 1600 * i, 0, 500 + 1600 * i, 8192 }; }
    for (int j = 0; j < 5; j++) { s[5 + j] = (MG_RoadSeg){ 0, 500 + 1600 * j, 8192, 500 + 1600 * j }; }
    return s;
}

static MG_RoadSeg *segsRing(int *n)
{
    *n = 3 * 48 + 8;
    MG_RoadSeg *s = malloc(sizeof(MG_RoadSeg) * (size_t)(*n));
    int idx = 0;
    const int R[3] = { 1000, 2200, 3400 };
    for (int k = 0; k < 3; k++) {
        for (int i = 0; i < 48; i++) {
            double a0 = i * 2.0 * M_PI / 48.0, a1 = (i + 1) * 2.0 * M_PI / 48.0;
            s[idx++] = (MG_RoadSeg){
                (int)(4100 + cos(a0) * R[k]), (int)(4100 + sin(a0) * R[k]),
                (int)(4100 + cos(a1) * R[k]), (int)(4100 + sin(a1) * R[k]) };
        }
    }
    for (int i = 0; i < 8; i++) {
        double a = i * M_PI / 4.0;
        s[idx++] = (MG_RoadSeg){
            (int)(4100 + cos(a) * 500), (int)(4100 + sin(a) * 500),
            (int)(4100 + cos(a) * 3950), (int)(4100 + sin(a) * 3950) };
    }
    return s;
}

static MG_RoadSeg *segsRiver(int *n)
{
    int cap = 512; *n = 0;
    MG_RoadSeg *s = malloc(sizeof(MG_RoadSeg) * cap);
    /* Hauptstraße (mäandernd, vertikal) */
    double prevX = mainRoadX3(0, 300);
    for (double wy = 300; wy <= 16100; wy += 100) {
        double x = mainRoadX3(0, wy);
        if (*n < cap) s[(*n)++] = (MG_RoadSeg){ (int)prevX, (int)(wy - 100), (int)x, (int)wy };
        prevX = x;
    }
    /* 2 side Roads (nord-süd, seitlich) */
    for (int which = 0; which < 2; which++) {
        prevX = sideRoadX3(0, 300, which);
        for (double wy = 300; wy <= 16100; wy += 200) {
            double x = sideRoadX3(0, wy, which);
            if (*n < cap) s[(*n)++] = (MG_RoadSeg){ (int)prevX, (int)(wy - 200), (int)x, (int)wy };
            prevX = x;
        }
    }
    /* 2 Querstraßen (ost-west, an den Ufern) */
    for (int which = 0; which < 2; which++) {
        double baseY = which == 0 ? 2500 : 14000;
        double prevY = baseY + 120 * sin(300 / 700.0 + which);
        for (double wx = 300; wx <= 7900; wx += 200) {
            double y = baseY + 120 * sin(wx / 700.0 + which);
            if (*n < cap) s[(*n)++] = (MG_RoadSeg){ (int)(wx - 200), (int)prevY, (int)wx, (int)y };
            prevY = y;
        }
    }
    return s;
}

/* Verzierter Weg-Wirrwarm für MAZE_GARDENS: orthogonaler Random-Walk
 * vom Stadttor zur Mapmitte, auf 100px-Raster snapped. */
static MG_RoadSeg *segsMazeWalk(uint64_t seed, int sx, int sy, int tx, int ty, int worldW, int worldH, int *n)
{
    (void)worldH;
    const int CELL = 512;
    int cells = worldW / CELL;
    uint8_t *vis = calloc((size_t)cells * cells, 1);
    int cap = 96;
    MG_RoadSeg *s = malloc(sizeof(MG_RoadSeg) * cap);
    int x = ((sx / GRID) * GRID), y = ((sy / GRID) * GRID);
    int cx = x / CELL, cy = y / CELL;
    vis[cy * cells + cx] = 1;
    int px_ = x, py_ = y;
    *n = 0;
    for (int step = 0; step < 60; step++) {
        int dx = tx - x, dy = ty - y;
        /* Zielachse primär, mit gelegentlichem seitlichem Jitter */
        int primV = (dy < 0) ? 0 : (dy > 0) ? 2 : -1;
        int primH = (dx < 0) ? 3 : (dx > 0) ? 1 : -1;
        uint64_t jr = hash2(seed, step, x + y, 601);
        int dirs[4]; int nd = 0;
        if (primV >= 0) dirs[nd++] = primV;
        if (primH >= 0) dirs[nd++] = primH;
        if ((jr >> 8) % 4 == 0 && nd < 4) { dirs[nd++] = (int)((jr >> 16) % 4); }
        int moved = 0;
        for (int di = 0; di < nd && !moved; di++) {
            int d = dirs[di];
            int nx = x + (d == 1 ? 1 : d == 3 ? -1 : 0);
            int ny = y + (d == 2 ? 1 : d == 0 ? -1 : 0);
            if (nx < 1 || ny < 1 || nx >= cells - 1 || ny >= cells - 1) continue;
            if (vis[ny * cells + nx]) continue;
            vis[ny * cells + nx] = 1;
            int oldx __attribute__((unused)) = x, oldy __attribute__((unused)) = y;
            x = nx * CELL; y = ny * CELL;
            /* auf 100-Grid snapen */
            int sxp = ((x + GRID / 2) / GRID) * GRID;
            int syp = ((y + GRID / 2) / GRID) * GRID;
            if (*n < cap) s[(*n)++] = (MG_RoadSeg){ px_, py_, sxp, syp };
            px_ = sxp; py_ = syp;
            moved = 1;
        }
        if (!moved) break;
        if (hypot(x - tx, y - ty) < 1200) break;
    }
    free(vis);
    return s;
}

static int *pairsFromSegs(const MG_RoadSeg *s, int n, int *outN, int every)
{
    int cap = n / every + 2;
    int *p = malloc(sizeof(int) * cap * 2);
    int k = 0;
    for (int i = 0; i < n; i += every) {
        p[k * 2] = s[i].x1; p[k * 2 + 1] = s[i].y1; k++;
    }
    *outN = k;
    return p;
}

int MG_Layouts_Init(void)
{
    g_nLayouts = 0;

    /* ---- Layout 0: Grid Village ---- */
    {
        int n; MG_RoadSeg *segs = segsGrid(&n);
        int *spawns = malloc(sizeof(int) * 8 * 2);
        int si = 0;
        int pts[8][2] = { {500,500},{2100,500},{3700,500},{500,2100},
                           {2100,2100},{3700,2100},{5300,3700},{6900,5300} };
        for (int i = 0; i < 8; i++) { spawns[si*2] = pts[i][0]; spawns[si*2+1] = pts[i][1]; si++; }
        int *route = malloc(sizeof(int) * 8 * 2);
        int rp[8][2] = { {500,500},{2100,500},{2100,2100},{3700,2100},
                          {3700,3700},{5300,3700},{5300,5300},{6900,5300} };
        for (int i = 0; i < 8; i++) { route[i*2] = rp[i][0]; route[i*2+1] = rp[i][1]; }
        g_layouts[0] = (MG_LayoutDef){
            .name = "Grid Village", .worldW = 8192, .worldH = 8192,
            .originX = 0, .originY = 0, .seed = 0x4756944C5F5ULL,
            .usesOverlay = 1, .segs = segs, .nSegs = n,
            .spawns = spawns, .nSpawns = 8, .route = route, .nRoute = 8,
            .generate = genGridVillage,
        };
        g_nLayouts++;
    }

    /* ---- Layout 1: Ring City ---- */
    {
        int n; MG_RoadSeg *segs = segsRing(&n);
        int *spawns = malloc(sizeof(int) * 8 * 2);
        for (int i = 0; i < 8; i++) {
            double a = i * M_PI / 4.0;
            spawns[i*2] = ((int)(4100 + cos(a) * 1000) / GRID) * GRID;
            spawns[i*2+1] = ((int)(4100 + sin(a) * 1000) / GRID) * GRID;
        }
        int *route = malloc(sizeof(int) * 6 * 2);
        int rp[6][2] = { {7500,4100},{4100,600},{600,4100},{4100,2100},{3100,4100},{4100,4100} };
        for (int i = 0; i < 6; i++) { route[i*2] = rp[i][0]; route[i*2+1] = rp[i][1]; }
        g_layouts[1] = (MG_LayoutDef){
            .name = "Ring City", .worldW = 8192, .worldH = 8192,
            .originX = 32768, .originY = 0, .seed = 0x52494E47ULL,
            .usesOverlay = 1, .segs = segs, .nSegs = n,
            .spawns = spawns, .nSpawns = 8, .route = route, .nRoute = 6,
            .generate = genRingCity,
        };
        g_nLayouts++;
    }

    /* ---- Layout 2: River Crossing ---- */
    {
        int n; MG_RoadSeg *segs = segsRiver(&n);
        int *spawns = malloc(sizeof(int) * 8 * 2);
        int ys[5] = { 1500, 4100, 8200, 12000, 15500 };
        for (int i = 0; i < 5; i++) {
            spawns[i*2] = ((int)mainRoadX3(0, ys[i]) / GRID) * GRID;
            spawns[i*2+1] = ys[i];
        }
        spawns[5*2] = ((int)sideRoadX3(0, 8200, 0) / GRID) * GRID; spawns[5*2+1] = 8200;
        spawns[6*2] = ((int)sideRoadX3(0, 8200, 1) / GRID) * GRID; spawns[6*2+1] = 8200;
        spawns[7*2] = 4100; spawns[7*2+1] = 2500;
        int *route = malloc(sizeof(int) * 8 * 2);
        int ryp[8] = { 15500, 12000, 8200, 8200, 4100, 4100, 1500, 300 };
        for (int i = 0; i < 8; i++) {
            route[i*2] = ((int)mainRoadX3(0, ryp[i]) / GRID) * GRID;
            route[i*2+1] = ryp[i];
        }
        g_layouts[2] = (MG_LayoutDef){
            .name = "River Crossing", .worldW = 8192, .worldH = 16384,
            .originX = 65536, .originY = 0, .seed = 0x52495652ULL,
            .usesOverlay = 1, .segs = segs, .nSegs = n,
            .spawns = spawns, .nSpawns = 8, .route = route, .nRoute = 8,
            .generate = genRiverCrossing,
        };
        g_nLayouts++;
    }

    /* ---- Layout 3: Maze Gardens ---- */
    {
        int cap = 512; int total = 0;
        MG_RoadSeg *all = malloc(sizeof(MG_RoadSeg) * cap);
        int gates[4][2] = { {4100, 300}, {4100, 7900}, {300, 4100}, {7900, 4100} };
        for (int g = 0; g < 4; g++) {
            int n = 0;
            MG_RoadSeg *w = segsMazeWalk(0x4D415A7EULL + g, gates[g][0], gates[g][1], 4100, 4100, 8192, 8192, &n);
            for (int i = 0; i < n && total < cap; i++) all[total++] = w[i];
            free(w);
        }
        int *spawns = malloc(sizeof(int) * 4 * 2);
        for (int g = 0; g < 4; g++) { spawns[g*2] = gates[g][0]; spawns[g*2+1] = gates[g][1]; }
        int rn;
        int *route = pairsFromSegs(all, total, &rn, 6);
        g_layouts[3] = (MG_LayoutDef){
            .name = "Maze Gardens", .worldW = 8192, .worldH = 8192,
            .originX = 98304, .originY = 0, .seed = 0x4D415A45ULL,
            .usesOverlay = 1, .segs = all, .nSegs = total,
            .spawns = spawns, .nSpawns = 4, .route = route, .nRoute = rn,
            .generate = genMazeGardens,
        };
        g_nLayouts++;
    }

    /* ---- Layout 4: Crossroads Keep ---- */
    {
        int n = 4;
        MG_RoadSeg *segs = malloc(sizeof(MG_RoadSeg) * 4);
        segs[0] = (MG_RoadSeg){ 4100, 150, 4100, 3300 };   /* Nord */
        segs[1] = (MG_RoadSeg){ 4100, 8042, 4100, 4900 };   /* Süd */
        segs[2] = (MG_RoadSeg){ 150, 4100, 3300, 4100 };    /* West */
        segs[3] = (MG_RoadSeg){ 8042, 4100, 4900, 4100 };   /* Ost */
        int *spawns = malloc(sizeof(int) * 6 * 2);
        int sp[6][2] = { {4100,2300},{4100,5900},{2300,4100},{5900,4100},{3700,4100},{4500,4100} };
        for (int i = 0; i < 6; i++) { spawns[i*2] = sp[i][0]; spawns[i*2+1] = sp[i][1]; }
        int *route = malloc(sizeof(int) * 5 * 2);
        int rp[5][2] = { {4100,7500},{4100,5900},{4100,4900},{4100,4100},{4100,3300} };
        for (int i = 0; i < 5; i++) { route[i*2] = rp[i][0]; route[i*2+1] = rp[i][1]; }
        g_layouts[4] = (MG_LayoutDef){
            .name = "Crossroads Keep", .worldW = 8192, .worldH = 8192,
            .originX = 131072, .originY = 0, .seed = 0x4B454550ULL,
            .usesOverlay = 1, .segs = segs, .nSegs = n,
            .spawns = spawns, .nSpawns = 6, .route = route, .nRoute = 5,
            .generate = genCrossroadsKeep,
        };
        g_nLayouts++;
    }

    return g_nLayouts;
}