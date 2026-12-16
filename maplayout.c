/* =====================================================================
 * maplayout.c - funktionale Node-Graph-Map-Layouts
 *
 * Jede Map wird in Zellen (cols x rows) unterteilt; pro Zelle liegt ein
 * Node mit deterministischem Jiggle. Random-DFS-Spannbaum verbindet die
 * Nodes (garantiert Pfad Start->Ziel + Abzweigungen), Extra-Kanten
 * erzeugen Schleifen. Der Chunk-Generator zeichnet entlang jeder Kante
 * einen 500px-Weg; NUR Weg-Pixel sind passierbar (Collision-Default=1).
 * Held=Start-Node, Boss=Ziel-Node, Monster=random auf dem Wegnetz.
 *
 * Neues Layout = ein Eintrag in LAYOUT_SPECS (Grid-Dichte, Jiggle,
 * Extra-Kanten-Wahrscheinlichkeit, Deko-Thema). Alles deterministisch
 * aus Hashes ueber (seed, Zellkoordinaten) -> Chunks fugen nahtlos
 * zusammen, Generierung ist chunk-lokal und thread-sicher.
 *
 * Massstab: 100 px = 1 m. Wege 500 px breit (5 m). Figuren ~64 px.
 * Origins liegen auf einem globalen 1.000.000-Raster (keine Überlappung).
 * ===================================================================== */

#include "maplayout.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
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
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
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

/* Kreisförmige Wegfläche (Platz) */
static void stampRoadDisc(Ctx *c, int ccx, int ccy, int r)
{
    uint64_t seed = c->L->seed;
    int x1 = c->x0, y1 = c->y0;
    int x2 = c->x0 + c->cs, y2 = c->y0 + c->cs;
    int ax1 = ccx - r - 8, ax2 = ccx + r + 8, ay1 = ccy - r - 8, ay2 = ccy + r + 8;
    if (ax1 < x1) ax1 = x1;
    if (ay1 < y1) ay1 = y1;
    if (ax2 > x2) ax2 = x2;
    if (ay2 > y2) ay2 = y2;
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
    if (x1 < c->x0) x1 = c->x0;
    if (y1 < c->y0) y1 = c->y0;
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

static void stampRiverBand(Ctx *c, double (*centerFn)(uint64_t, double, void *), int halfW, void *ud)
{
    uint64_t seed = c->L->seed;
    int x1 = c->x0, x2 = c->x0 + c->cs;
    /* y-Bereich des Flusses grob bestimmen */
    double ymin = 1e30, ymax = -1e30;
    for (int wx = x1; wx <= x2; wx += 64) {
        double yc = centerFn(seed, wx, ud);
        if (yc - halfW - 40 < ymin) ymin = yc - halfW - 40;
        if (yc + halfW + 40 > ymax) ymax = yc + halfW + 40;
    }
    int y1 = (int)ymin, y2 = (int)ymax;
    if (y1 < c->y0) y1 = c->y0;
    if (y2 > c->y0 + c->cs) y2 = c->y0 + c->cs;
    for (int wy = y1; wy < y2; wy++) {
        for (int wx = x1; wx < x2; wx++) {
            double yc = centerFn(seed, wx + 0.5, ud);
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
            if (r < 0) r = 0;
            if (g < 0) g = 0;
            if (b < 0) b = 0;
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
    if (x1 < c->x0) x1 = c->x0;
    if (y1 < c->y0) y1 = c->y0;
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
    if (lx1 < c->x0) lx1 = c->x0;
    if (lx2 > c->x0 + c->cs) lx2 = c->x0 + c->cs;
    if (ly1 < c->y0) ly1 = c->y0;
    if (ly2 > c->y0 + c->cs) ly2 = c->y0 + c->cs;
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
 * Registry (vorläufig; wird unten vollständig befüllt)
 * ===================================================================== */

static MG_LayoutDef g_layouts[MG_TOTAL_MAPS];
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
 * Funktionale Node-Graph-Layouts
 *
 * Pro Map: Grid-Zellen -> ein Node pro Zelle (deterministischer Jiggle)
 * -> Kanten (Random-DFS-Spannbaum + Extra-Kanten) -> Wege entlang Kanten.
 * Nur Weg-Pixel passierbar (Collision-Default invertiert).
 * Held startet am Start-Node, Boss am Ziel-Node, Monster random auf Wegen.
 * ===================================================================== */

#define NODE_MARGIN 350   /* Nodes bleiben >= 350 px vom Map-Rand (Weg halb 250) */

/* --- Node-Positionen: Zellmitte + Jiggle, geklemmt ---------------------- */
static void buildNodePositions(uint64_t seed, int cols, int rows,
                               int worldW, int worldH, double jitter,
                               int **outNX, int **outNY)
{
    int n = cols * rows;
    int cw = worldW / cols, ch = worldH / rows;
    int *nx = malloc(sizeof(int) * n), *ny = malloc(sizeof(int) * n);
    for (int j = 0; j < rows; j++) for (int i = 0; i < cols; i++) {
        int idx = j * cols + i;
        double jx = (hash01(seed, i, j, 101) - 0.5) * 2.0 * jitter * cw;
        double jy = (hash01(seed, i, j, 103) - 0.5) * 2.0 * jitter * ch;
        int x = (int)(i * cw + cw / 2.0 + jx);
        int y = (int)(j * ch + ch / 2.0 + jy);
        if (x < NODE_MARGIN) x = NODE_MARGIN;
        if (x > worldW - NODE_MARGIN) x = worldW - NODE_MARGIN;
        if (y < NODE_MARGIN) y = NODE_MARGIN;
        if (y > worldH - NODE_MARGIN) y = worldH - NODE_MARGIN;
        nx[idx] = x; ny[idx] = y;
    }
    *outNX = nx; *outNY = ny;
}

/* --- Kanten: Random-DFS-Spannbaum + Extra-Kanten (beides deterministisch) */
static void buildEdges(uint64_t seed, int cols, int rows, double extraProb,
                       int **outA, int **outB, int *outN)
{
    int n = cols * rows;
    int cap = n * 3 + 8;
    int *ea = malloc(sizeof(int) * cap), *eb = malloc(sizeof(int) * cap);
    int ne = 0;
    uint8_t *vis = calloc(n, 1);
    uint8_t *hasEdge = calloc((size_t)n * n, 1);   /* Dedupe; n <= 64 -> 4 KB */
    int *stack = malloc(sizeof(int) * n);
    int sp = 0;
    static const int DX[4] = { 1, -1, 0, 0 };
    static const int DY[4] = { 0, 0, 1, -1 };

    /* Randomisierter DFS (iterativ) ab Zelle (0,0): Spannbaum.
       Nachbarschaftsreihenfolge pro Zelle hash-gemischt => deterministisch. */
    vis[0] = 1; stack[sp++] = 0;
    while (sp > 0) {
        int cur = stack[sp - 1];
        int ci = cur % cols, cj = cur / cols;
        int order[4] = { 0, 1, 2, 3 };
        for (int a = 3; a > 0; a--) {
            int b = (int)(hash2(seed, (uint64_t)cur * 4 + a, a, 211) % (uint64_t)(a + 1));
            int t = order[a]; order[a] = order[b]; order[b] = t;
        }
        int advanced = 0;
        for (int k = 0; k < 4 && !advanced; k++) {
            int d = order[k];
            int ni = ci + DX[d], nj = cj + DY[d];
            if (ni < 0 || ni >= cols || nj < 0 || nj >= rows) continue;
            int nxt = nj * cols + ni;
            if (vis[nxt]) continue;
            vis[nxt] = 1;
            hasEdge[(size_t)cur * n + nxt] = 1;
            hasEdge[(size_t)nxt * n + cur] = 1;
            ea[ne] = cur; eb[ne] = nxt; ne++;
            stack[sp++] = nxt;
            advanced = 1;
        }
        if (!advanced) sp--;
    }
    /* Extra-Kanten für Schleifen (nur zwischen benachbarten Zellen, ohne Duplikate) */
    for (int j = 0; j < rows; j++) for (int i = 0; i < cols; i++) {
        int cur = j * cols + i;
        if (i + 1 < cols && !hasEdge[(size_t)cur * n + cur + 1] &&
            hash01(seed, (uint64_t)cur * 2, j, 307) < extraProb) {
            hasEdge[(size_t)cur * n + cur + 1] = 1;
            hasEdge[(size_t)(cur + 1) * n + cur] = 1;
            ea[ne] = cur; eb[ne] = cur + 1; ne++;
        }
        if (j + 1 < rows && !hasEdge[(size_t)cur * n + cur + cols] &&
            hash01(seed, (uint64_t)cur * 2 + 1, j, 311) < extraProb) {
            hasEdge[(size_t)cur * n + cur + cols] = 1;
            hasEdge[(size_t)(cur + cols) * n + cur] = 1;
            ea[ne] = cur; eb[ne] = cur + cols; ne++;
        }
    }
    free(vis); free(hasEdge); free(stack);
    *outA = ea; *outB = eb; *outN = ne;
}

/* --- Monster-Spawn-Punkte: random auf Wegkanten -------------------------- */
static int *buildMinionSpawns(uint64_t seed, const int *nx, const int *ny,
                              const int *ea, const int *eb, int nEdges, int count)
{
    int *sp = malloc(sizeof(int) * count * 2);
    for (int k = 0; k < count; k++) {
        int e = (int)(hash2(seed, k, 777, 401) % (uint64_t)nEdges);
        int a = ea[e], b = eb[e];
        double t = 0.12 + 0.76 * hash01(seed, k, 999, 409);
        sp[k * 2]     = nx[a] + (int)((nx[b] - nx[a]) * t);
        sp[k * 2 + 1] = ny[a] + (int)((ny[b] - ny[a]) * t);
    }
    return sp;
}

/* --- BFS-Kürzesterweg Start->Ziel (Helden-Wegpunkte) -------------------- */
static int *buildRoute(const int *ea, const int *eb, int nEdges,
                       const int *nx, const int *ny, int nNodes,
                       int start, int goal, int *outN)
{
    uint8_t *adj = calloc((size_t)nNodes * nNodes, 1);
    for (int e = 0; e < nEdges; e++) {
        adj[(size_t)ea[e] * nNodes + eb[e]] = 1;
        adj[(size_t)eb[e] * nNodes + ea[e]] = 1;
    }
    int *prev = malloc(sizeof(int) * nNodes);
    uint8_t *seen = calloc(nNodes, 1);
    int *queue = malloc(sizeof(int) * nNodes);
    int *path = malloc(sizeof(int) * nNodes);
    int qh = 0, qt = 0, found = 0;
    prev[start] = -1; seen[start] = 1; queue[qt++] = start;
    while (qh < qt) {
        int cur = queue[qh++];
        if (cur == goal) { found = 1; break; }
        for (int v = 0; v < nNodes; v++) {
            if (adj[(size_t)cur * nNodes + v] && !seen[v]) {
                seen[v] = 1; prev[v] = cur; queue[qt++] = v;
            }
        }
    }
    int *route = NULL; int n = 0;
    if (found) {
        int cur = goal;
        while (cur != -1) { path[n++] = cur; cur = prev[cur]; }
        route = malloc(sizeof(int) * n * 2);
        for (int k = 0; k < n; k++) {          /* path ist goal..start, drehen */
            int node = path[n - 1 - k];
            route[k * 2] = nx[node]; route[k * 2 + 1] = ny[node];
        }
    }
    free(adj); free(prev); free(seen); free(queue); free(path);
    *outN = found ? n : 0;
    return route;
}

/* --- Fluss-Mittellinie (Theme FARM): Schlängelfluss durch die Map ------- */
static double riverCenterFn(uint64_t seed, double wx, void *ud)
{
    const MG_LayoutDef *L = (const MG_LayoutDef *)ud;
    double phase = (double)(seed % 1000) * 0.0063;
    return L->worldH * 0.5 + sin(wx * 0.0009 + phase) * (L->worldH * 0.09);
}

/* --- Wege entlang des Node-Graphen -------------------------------------- */
static void stampRoadEdges(Ctx *c)
{
    const MG_LayoutDef *L = c->L;
    for (int e = 0; e < L->nEdges; e++) {
        MG_RoadSeg s;
        s.x1 = L->nodeX[L->edgeA[e]]; s.y1 = L->nodeY[L->edgeA[e]];
        s.x2 = L->nodeX[L->edgeB[e]]; s.y2 = L->nodeY[L->edgeB[e]];
        stampRoadSeg(c, &s);
    }
}

/* --- Torbögen an Nodes (Overlay), orientiert entlang der dominanten Kante -- */
static void stampNodeArches(Ctx *c)
{
    const MG_LayoutDef *L = c->L;
    for (int k = 0; k < L->nNodes; k++) {
        if (hash2(L->seed, k, (uint64_t)k * 31 + 7, 509) % 3 != 0) continue;
        int x = L->nodeX[k], y = L->nodeY[k];
        if (x + 400 < c->x0 || x - 400 >= c->x0 + c->cs ||
            y + 400 < c->y0 || y - 400 >= c->y0 + c->cs) continue;
        int dx = 0, dy = 0;
        for (int e = 0; e < L->nEdges; e++) {
            int a = L->edgeA[e], b = L->edgeB[e];
            if (a == k || b == k) {
                dx += L->nodeX[b] - L->nodeX[a];
                dy += L->nodeY[b] - L->nodeY[a];
            }
        }
        int horiz = (abs(dx) >= abs(dy));   /* O/W-dominant -> Bogen spannt N/S */
        stampArch(c, x, y, horiz, hash2(L->seed, k, 9, 511));
    }
}

/* --- Deko pro Grid-Zelle, themenabhängig -------------------------------- */
static const int THEME_MODES[5][4] = {
    [THEME_VILLAGE] = { 0, 1, 2, 3 },   /* Dorf, Hof, Hain, Feld */
    [THEME_CITY]    = { 0, 4, 0, 5 },   /* Gebäude, Markt, Ruine/Mauer */
    [THEME_FARM]    = { 1, 3, 2, 1 },   /* Hof, Feld, Hain */
    [THEME_GARDEN]  = { 6, 1, 2, 6 },   /* Hecken Garten, Hof, Hain */
    [THEME_RUIN]    = { 5, 5, 0, 2 },   /* Ruinenmauern, Dorf, Hain */
};

static int pickCellMode(int theme, uint64_t seed, int cell)
{
    const int *modes = THEME_MODES[theme];
    return modes[hash2(seed, (uint64_t)cell, (uint64_t)cell * 7 + 3, 401) % 4];
}

/* Dekoriert eine Grid-Zelle (map-lokal, [x1,y1)..[x2,y2)).
   Wege werden SPÄTER gestempelt und schneiden durch die Deko. */
static void decorateCellMode(Ctx *c, int theme, int mode,
                            int x1, int y1, int x2, int y2, int i, int j)
{
    uint64_t seed = c->L->seed;
    int bx1 = x1 + 150, by1 = y1 + 150, bx2 = x2 - 150, by2 = y2 - 150;
    if (bx2 - bx1 < 300 || by2 - by1 < 300) return;
    double bw = bx2 - bx1, bh = by2 - by1;
    switch (mode) {
    case 0: {  /* Dorf-Cluster: Gebäude + Karren +Brunnen + Blumen */
        int n = 2 + (int)(hash01(seed, i, j, 149) * 3);
        for (int t = 0; t < n; t++) {
            int w = (3 + (int)(hash01(seed, t * 3, i, 151) * 4)) * GRID;
            int h = (3 + (int)(hash01(seed, t * 5, j, 157) * 4)) * GRID;
            if ((int)bw < w || (int)bh < h) continue;
            int px_ = bx1 + (int)(hash01(seed, t, t + i, 163) * bw);
            int py_ = by1 + (int)(hash01(seed, j + t, t, 167) * bh);
            px_ = (px_ / GRID) * GRID; py_ = (py_ / GRID) * GRID;
            stampBuilding(c, px_, py_, w, h, hash2(seed, t, px_ + py_, 173));
        }
        if (hash01(seed, i * 7, j * 13, 179) < 0.5)
            stampCart(c, ((bx1 + bx2) / 2 / GRID) * GRID, ((by1 + by2) / 2 / GRID) * GRID,
                      (int)(hash01(seed, i, j, 181) * 2), hash2(seed, i, j, 191));
        if (hash01(seed, i * 3, j * 5, 183) < 0.4)
            stampWell(c, ((bx1 + bx2) / 2 / GRID) * GRID, ((by1 + by2) / 2 / GRID) * GRID);
        if (hash01(seed, i * 11, j * 17, 187) < 0.5)
            stampFlowers(c, bx1, by1, (int)bw / 2, (int)bh / 2, hash2(seed, i, j, 189));
        break;
    }
    case 1: {  /* Hof: Garten + Zaun + Scheune + Heu */
        int gw = 5 * GRID, gh = 4 * GRID;
        if ((int)bw < gw + 4 * GRID || (int)bh < gh + 3 * GRID) break;
        int gx = bx1 + (int)(hash01(seed, i, j, 193) * (bw - gw));
        int gy = by1 + (int)(hash01(seed, j, i, 197) * (bh - gh));
        gx = (gx / GRID) * GRID; gy = (gy / GRID) * GRID;
        stampGarden(c, gx, gy, gw, gh, hash2(seed, gx, gy, 199));
        stampFenceLine(c, gx, gy, gx + gw, gy);
        stampFenceLine(c, gx, gy + gh, gx + gw, gy + gh);
        stampFenceLine(c, gx, gy, gx, gy + gh);
        stampFenceLine(c, gx + gw, gy, gx + gw, gy + gh);
        int bw2 = 4 * GRID, bh2 = 3 * GRID;
        stampBuilding(c, bx1, by2 - bh2 - GRID, bw2, bh2, hash2(seed, gx, gy, 211));
        if (hash01(seed, i, j, 223) < 0.6)
            stampHay(c, gx + gw + GRID, gy, 3 * GRID, 2 * GRID);
        break;
    }
    case 2: {  /* Hain: Baumgruppe + ggf. Teich + Geröll */
        int n = 4 + (int)(hash01(seed, i, j, 227) * 5);
        for (int t = 0; t < n; t++) {
            int tx = bx1 + (int)(hash01(seed, t * 11, i, 229) * bw);
            int ty = by1 + (int)(hash01(seed, t * 13, j, 233) * bh);
            stampTree(c, (tx / GRID) * GRID, (ty / GRID) * GRID,
                      55 + (int)(hash01(seed, t, tx, 239) * 75), hash2(seed, t, ty, 241));
        }
        if (hash01(seed, i * 3, j * 5, 251) < 0.35)
            stampPond(c, (bx1 + bx2) / 2, (by1 + by2) / 2,
                      140 + (int)(hash01(seed, i, j, 257) * 160), hash2(seed, i, j, 263));
        stampRubble(c, (bx1 + bx2) / 2, by1, 5, hash2(seed, i, j, 269));
        break;
    }
    case 3: {  /* Feld: lange Beete + Zaun + vereinzelte Bäume */
        int rows = 2 + (int)(hash01(seed, i, j, 271) * 2);
        for (int t = 0; t < rows; t++) {
            int gy = by1 + t * 3 * GRID + GRID;
            if (gy + 2 * GRID > by2) break;
            stampGarden(c, bx1, gy, (int)bw, 2 * GRID, hash2(seed, t, i, 277));
        }
        stampFenceLine(c, bx1, by1, bx2, by1);
        stampFenceLine(c, bx1, by2, bx2, by2);
        if (hash01(seed, i, j, 281) < 0.5)
            stampTree(c, ((bx1 + bx2) / 2 / GRID) * GRID, ((by1 + by2) / 2 / GRID) * GRID,
                      90, hash2(seed, i, j, 283));
        break;
    }
    case 4: {  /* Markt: Stände + Kisten + Fässer + Brunnen */
        int nStalls = 3 + (int)(hash01(seed, i, j, 293) * 3);
        for (int t = 0; t < nStalls; t++) {
            int w = (3 + (int)(hash01(seed, t, i, 297) * 3)) * GRID;
            int h = 2 * GRID;
            if ((int)bw < w) continue;
            int sx = bx1 + (int)(hash01(seed, t * 7, j, 301) * (bw - w));
            int sy = by1 + (int)(hash01(seed, t * 11, i, 303) * (bh - h));
            sx = (sx / GRID) * GRID; sy = (sy / GRID) * GRID;
            stampStall(c, sx, sy, w, h, (int)(hash2(seed, t, sx, 305) % 4));
        }
        for (int t = 0; t < 6; t++) {
            int cx2 = bx1 + (int)(hash01(seed, t * 13, i + j, 313) * bw);
            int cy2 = by1 + (int)(hash01(seed, t * 17, i - j, 317) * bh);
            if (t % 2) stampCrate(c, cx2, cy2, 20 + (int)(hash01(seed, t, t, 319) * 20));
            else stampBarrel(c, cx2, cy2, 18);
        }
        if (hash01(seed, i * 5, j * 7, 321) < 0.5)
            stampWell(c, ((bx1 + bx2) / 2 / GRID) * GRID, ((by1 + by2) / 2 / GRID) * GRID);
        break;
    }
    case 5: {  /* Ruine: Mauerwerk mit Tor + Geröll + Kisten */
        int w = (6 + (int)(hash01(seed, i, j, 331) * 6)) * GRID;
        int h = (5 + (int)(hash01(seed, j, i, 333) * 5)) * GRID;
        if ((int)bw >= w && (int)bh >= h) {
            int rx = bx1 + (int)(hash01(seed, i * 3, j, 337) * (bw - w));
            int ry = by1 + (int)(hash01(seed, j * 3, i, 339) * (bh - h));
            rx = (rx / GRID) * GRID; ry = (ry / GRID) * GRID;
            int gate = (int)(hash2(seed, i, j, 341) % 4);
            stampWallRect(c, rx, ry, w, h, 2, gate);
        }
        stampRubble(c, bx1 + (int)(bw * 0.25), by1 + (int)(bh * 0.25), 8, hash2(seed, i, j, 343));
        stampRubble(c, bx1 + (int)(bw * 0.75), by1 + (int)(bh * 0.75), 8, hash2(seed, j, i, 347));
        for (int t = 0; t < 4; t++) {
            int cx2 = bx1 + (int)(hash01(seed, t * 19, i, 349) * bw);
            int cy2 = by1 + (int)(hash01(seed, t * 23, j, 351) * bh);
            stampCrate(c, cx2, cy2, 20 + (int)(hash01(seed, t, t, 353) * 24));
        }
        break;
    }
    case 6: {  /* Hecken-Garten: Heckenblöcke + Blumen + Beete */
        int n = 2 + (int)(hash01(seed, i, j, 359) * 2);
        for (int t = 0; t < n; t++) {
            int w = (4 + (int)(hash01(seed, t, i, 361) * 5)) * GRID;
            int h = (3 + (int)(hash01(seed, t, j, 363) * 4)) * GRID;
            if ((int)bw < w || (int)bh < h) continue;
            int hx = bx1 + (int)(hash01(seed, t * 3, i + t, 367) * (bw - w));
            int hy = by1 + (int)(hash01(seed, t * 5, j + t, 369) * (bh - h));
            hx = (hx / GRID) * GRID; hy = (hy / GRID) * GRID;
            stampHedgeBlock(c, hx, hy, w, h);
        }
        if (hash01(seed, i * 7, j * 11, 371) < 0.7)
            stampFlowers(c, bx1, by1, (int)bw, (int)bh / 2, hash2(seed, i, j, 373));
        if (hash01(seed, i * 13, j * 17, 377) < 0.5) {
            int gw = 4 * GRID, gh = 3 * GRID;
            if ((int)bw >= gw && (int)bh >= gh) {
                int gx = bx1 + (int)(hash01(seed, i, j, 379) * (bw - gw));
                int gy = by1 + (int)(hash01(seed, j, i, 381) * (bh - gh));
                stampGarden(c, gx, gy, gw, gh, hash2(seed, gx, gy, 383));
            }
        }
        break;
    }
    }
    (void)theme;
}

/* --- Generischer Chunk-Generator (für alle funktionalen Layouts) ---------- */
static void genFunctional(const MG_LayoutDef *L, int cx, int cy, int cs,
                          uint32_t *px, uint8_t *col, uint32_t *ov)
{
    Ctx c = { L, cx, cy, cs, cx * cs, cy * cs, px, col, ov };
    memset(col, 1, (size_t)cs * cs);          /* Default: alles unpassierbar */
    if (ov) memset(ov, 0, (size_t)cs * cs * 4);
    fillGrass(&c);
    if (L->theme == THEME_FARM) stampRiverBand(&c, riverCenterFn, 280, (void *)L);

    /* Deko pro Grid-Zelle */
    int cols = L->cols, rows = L->rows;
    int cw = L->worldW / cols, chh = L->worldH / rows;
    for (int j = 0; j < rows; j++) for (int i = 0; i < cols; i++) {
        int x1 = i * cw, x2 = (i == cols - 1) ? L->worldW : (i + 1) * cw;
        int y1 = j * chh, y2 = (j == rows - 1) ? L->worldH : (j + 1) * chh;
        if (x2 <= c.x0 || x1 >= c.x0 + cs || y2 <= c.y0 || y1 >= c.y0 + cs) continue;
        int k = j * cols + i;
        decorateCellMode(&c, L->theme, pickCellMode(L->theme, L->seed, k),
                         x1, y1, x2, y2, i, j);
    }

    /* Wege entlang aller Graph-Kanten (setzen Collision auf 0) */
    stampRoadEdges(&c);

    /* Knoten-Plätze (Start/Ziel größer) */
    for (int k = 0; k < L->nNodes; k++) {
        int x = L->nodeX[k], y = L->nodeY[k];
        if (x + 500 < c.x0 || x - 500 >= c.x0 + cs ||
            y + 500 < c.y0 || y - 500 >= c.y0 + cs) continue;
        int r = 300 + (int)(hash2(L->seed, k, 31, 503) % 80);
        if (k == L->startNode || k == L->goalNode) r = 430;
        stampRoadDisc(&c, x, y, r);
    }

    /* Torbögen (Overlay) */
    if (ov) stampNodeArches(&c);

    /* Chapter-Darkening: RGB skalieren (Collision bleibt unberührt).
     * Deterministisch pro Chunk => nahtlos über Chunk-Grenzen. */
    double dk = L->darken;
    if (dk > 0.0 && dk < 1.0) {
        size_t n = (size_t)cs * cs;
        for (size_t i = 0; i < n; i++) {
            uint32_t p = px[i];
            int r = (int)(((p >> 24) & 255) * dk);
            int g = (int)(((p >> 16) & 255) * dk);
            int b = (int)(((p >> 8) & 255) * dk);
            px[i] = PK(r, g, b, (int)(p & 255));
        }
        if (ov) {
            for (size_t i = 0; i < n; i++) {
                uint32_t p = ov[i];
                int r = (int)(((p >> 24) & 255) * dk);
                int g = (int)(((p >> 16) & 255) * dk);
                int b = (int)(((p >> 8) & 255) * dk);
                ov[i] = PK(r, g, b, (int)(p & 255));
            }
        }
    }
}

/* --- Layout-Registry: 10 Basis-Topologien × 10 Chapter ------------------- */
typedef struct {
    const char *name;
    int worldW, worldH;
    int cols, rows;
    double jitter, extraProb;
    int theme;
    uint64_t seed;
} MG_LayoutSpec;

static const MG_LayoutSpec LAYOUT_SPECS[] = {
    { "Village Vale",    8192,  8192, 4, 4, 0.28, 0.12, THEME_VILLAGE, 0x56494E47455601ULL },
    { "City Blocks",     8192,  8192, 6, 6, 0.16, 0.30, THEME_CITY,    0x43495459424C02ULL },
    { "River Marches",   8192, 16384, 4, 8, 0.30, 0.10, THEME_FARM,    0x524956455203ULL },
    { "Hedge Labyrinth", 8192,  8192, 8, 8, 0.20, 0.45, THEME_GARDEN,  0x4845444704ULL },
    { "Keep Lands",      8192,  8192, 3, 3, 0.12, 0.05, THEME_RUIN,    0x4B45455005ULL },
    { "Moor Fens",       8192, 16384, 5, 7, 0.34, 0.16, THEME_FARM,    0x4D4F4F524606ULL },
    { "Old Orchard",     8192,  8192, 6, 4, 0.24, 0.22, THEME_GARDEN,  0x4F52434807ULL },
    { "Steppe Camp",     8192,  8192, 4, 6, 0.32, 0.12, THEME_VILLAGE, 0x5354504508ULL },
    { "Ash Hollow",      8192,  8192, 7, 7, 0.18, 0.40, THEME_RUIN,    0x41534809ULL },
    { "Canal Towns",    16384,  8192, 8, 4, 0.14, 0.26, THEME_CITY,    0x43414E4C0AULL },
};

/* 10 Chapters: immer düsterer (darken) und mehr/stärkere Monster (Pct-Werte).
 * Die 10 Basis-Topologien bleiben pro Chapter identisch (geteilte Arrays). */
static const MG_ChapterDef CHAPTERS[MG_CHAPTERS] = {
    { "Morgentau",       1.00, 100, 100, 100 },
    { "Heller Mittag",   0.88, 115, 108, 110 },
    { "Nachmittagsglut", 0.76, 130, 118, 122 },
    { "Abendrot",        0.64, 150, 130, 135 },
    { "Daemmerung",      0.54, 170, 145, 150 },
    { "Blaue Stunde",    0.46, 195, 160, 168 },
    { "Mondenaufgang",   0.40, 220, 178, 185 },
    { "Nachtschatten",   0.34, 250, 195, 205 },
    { "Mondfinsternis",  0.30, 280, 215, 225 },
    { "Schwarze Sonne",  0.26, 320, 240, 250 },
};

int MG_ChapterCount(void) { return MG_CHAPTERS; }

const MG_ChapterDef *MG_ChapterGet(int chapter)
{
    if (chapter < 0 || chapter >= MG_CHAPTERS) return NULL;
    return &CHAPTERS[chapter];
}

int MG_MapChapter(int map) { return map / MG_MAPS_PER_CHAPTER; }
int MG_MapBaseMap(int map) { return map % MG_MAPS_PER_CHAPTER; }

/* ---- Node-Graph-Helfer fuer Figuren-Bewegung ----
 * FIX "Helden haengen auf Wegen": Figuren folgen dem Strassennetz
 * (Node-zu-Node) statt Geraden durch unpassierbares Gras zu laufen.
 * Single-Threaded-Nutzung (Spiel-Mainloop / Tools); BFS-Puffer statisch. */

int MG_MapNearestNode(int map, int worldX, int worldY)
{
    if (map < 0 || map >= MG_TOTAL_MAPS) return -1;
    const MG_LayoutDef *L = MG_LayoutDefGet(map);
    if (!L || L->nNodes <= 0) return -1;
    int lx = worldX - L->originX;
    int ly = worldY - L->originY;
    int best = 0;
    long long bd = -1;
    for (int i = 0; i < L->nNodes; i++) {
        long long dx = (long long)L->nodeX[i] - lx;
        long long dy = (long long)L->nodeY[i] - ly;
        long long d = dx * dx + dy * dy;
        if (bd < 0 || d < bd) { bd = d; best = i; }
    }
    return best;
}

void MG_MapNodeWorldPos(int map, int node, int *worldX, int *worldY)
{
    if (worldX) *worldX = 0;
    if (worldY) *worldY = 0;
    if (map < 0 || map >= MG_TOTAL_MAPS) return;
    const MG_LayoutDef *L = MG_LayoutDefGet(map);
    if (!L || node < 0 || node >= L->nNodes) return;
    if (worldX) *worldX = L->originX + L->nodeX[node];
    if (worldY) *worldY = L->originY + L->nodeY[node];
}

static int g_npathSeen[128], g_npathPrev[128], g_npathQ[128];
static int g_npathGen = 0;

/* BFS ueber den Node-Graphen (edgeA/edgeB). Rueckgabe: Pfadlaenge,
 * out[0]=from .. out[len-1]=to; 0 = kein Pfad / Puffer zu klein. */
int MG_MapNodePath(int map, int from, int to, int *out, int maxOut)
{
    if (!out || maxOut <= 0) return 0;
    if (map < 0 || map >= MG_TOTAL_MAPS) return 0;
    const MG_LayoutDef *L = MG_LayoutDefGet(map);
    if (!L) return 0;
    int n = L->nNodes;
    if (n <= 0 || n > 128) return 0;
    if (from < 0 || from >= n || to < 0 || to >= n) return 0;
    if (from == to) { out[0] = from; return 1; }
    g_npathGen++;
    int qh = 0, qt = 0;
    g_npathSeen[from] = g_npathGen;
    g_npathPrev[from] = -1;
    g_npathQ[qt++] = from;
    int found = 0;
    while (qh < qt && !found) {
        int cur = g_npathQ[qh++];
        for (int e = 0; e < L->nEdges; e++) {
            int nb = -1;
            if (L->edgeA[e] == cur) nb = L->edgeB[e];
            else if (L->edgeB[e] == cur) nb = L->edgeA[e];
            else continue;
            if (nb >= 0 && nb < n && g_npathSeen[nb] != g_npathGen) {
                g_npathSeen[nb] = g_npathGen;
                g_npathPrev[nb] = cur;
                g_npathQ[qt++] = nb;
                if (nb == to) { found = 1; break; }
            }
        }
    }
    if (!found) return 0;
    int tmp[128];
    int len = 0;
    int cur = to;
    while (cur != -1 && len < 128) { tmp[len++] = cur; cur = g_npathPrev[cur]; }
    if (len > maxOut) return 0;   /* Aufrufer-Puffer zu klein */
    for (int i = 0; i < len; i++) out[i] = tmp[len - 1 - i];
    return len;
}

static char g_fullNameBuf[160];
const char *MG_MapFullName(int map)
{
    if (map < 0 || map >= MG_TOTAL_MAPS) return "";
    const MG_ChapterDef *cd = MG_ChapterGet(MG_MapChapter(map));
    const MG_LayoutDef *L = MG_LayoutDefGet(map);
    snprintf(g_fullNameBuf, sizeof(g_fullNameBuf), "%s - %s",
             cd ? cd->name : "?", L ? L->name : "?");
    return g_fullNameBuf;
}

/* Basis-Topologien (Node-Arrays etc.) werden einmal gebaut und von den
 * 10 Chapter-Varianten geteelt (Pointer-Copy, nie free -> Prozesslebensdauer). */
static MG_LayoutDef g_baseTopo[MG_MAPS_PER_CHAPTER];
static int g_nBaseTopo = 0;

int MG_Layouts_Init(void)
{
    g_nLayouts = 0;
    int nSpecs = (int)(sizeof(LAYOUT_SPECS) / sizeof(LAYOUT_SPECS[0]));
    if (nSpecs > MG_MAPS_PER_CHAPTER) nSpecs = MG_MAPS_PER_CHAPTER;
    /* 1) Basis-Topologien bauen */
    for (int b = 0; b < nSpecs; b++) {
        const MG_LayoutSpec *sp = &LAYOUT_SPECS[b];
        MG_LayoutDef *L = &g_baseTopo[g_nBaseTopo];
        int nNodes = sp->cols * sp->rows;
        int *nx, *ny, *ea, *eb; int ne;
        buildNodePositions(sp->seed, sp->cols, sp->rows,
                           sp->worldW, sp->worldH, sp->jitter, &nx, &ny);
        buildEdges(sp->seed, sp->cols, sp->rows, sp->extraProb, &ea, &eb, &ne);
        int start = 0, goal = nNodes - 1;
        int nMinionSpawns = 16;
        int *minionSp = buildMinionSpawns(sp->seed, nx, ny, ea, eb, ne, nMinionSpawns);
        int *spawns = malloc(sizeof(int) * (2 + nMinionSpawns) * 2);
        spawns[0] = nx[start]; spawns[1] = ny[start];
        spawns[2] = nx[goal];  spawns[3] = ny[goal];
        memcpy(spawns + 4, minionSp, sizeof(int) * nMinionSpawns * 2);
        free(minionSp);
        int nRoute = 0;
        int *route = buildRoute(ea, eb, ne, nx, ny, nNodes, start, goal, &nRoute);
        memset(L, 0, sizeof(*L));
        L->name = sp->name;
        L->worldW = sp->worldW; L->worldH = sp->worldH;
        L->seed = sp->seed; L->usesOverlay = 1;
        L->cols = sp->cols; L->rows = sp->rows;
        L->jitter = sp->jitter; L->extraProb = sp->extraProb; L->theme = sp->theme;
        L->nodeX = nx; L->nodeY = ny; L->edgeA = ea; L->edgeB = eb;
        L->nNodes = nNodes; L->nEdges = ne;
        L->startNode = start; L->goalNode = goal;
        L->spawns = spawns; L->nSpawns = 2 + nMinionSpawns;
        L->route = route; L->nRoute = nRoute;
        L->generate = genFunctional;
        L->darken = 1.0;
        g_nBaseTopo++;
    }
    /* 2) 100 Map-Instanzen: Map-ID = chapter*10 + basis.
     * Origin auf 1M-Raster: Basis -> X-Spalte, Chapter -> Y-Zeile
     * (keine Überlappung, max. Koordinate 9M+16384 << INT_MAX). */
    for (int c = 0; c < MG_CHAPTERS; c++) {
        const MG_ChapterDef *cd = &CHAPTERS[c];
        for (int b = 0; b < g_nBaseTopo; b++) {
            int map = c * MG_MAPS_PER_CHAPTER + b;
            MG_LayoutDef *L = &g_layouts[map];
            *L = g_baseTopo[b];          /* Topologie-Arrays teilen */
            L->originX = b * 1000000;
            L->originY = c * 1000000;
            L->chapter = c;
            L->darken = cd->darken;
            g_nLayouts = map + 1;
        }
    }
    return g_nLayouts;
}