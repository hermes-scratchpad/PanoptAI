/* =====================================================================
 * tools/test_art.c - Dumpt ALLE prozedural erzeugten Texturen als PPM.
 *
 * Erstellt einen Stub fuer CreateImageFromPixels() (SDL-frei) und
 * schreibt jede Textur nach <outdir>/<name>.ppm,_alpha ueber einem
 * Schachbrett composite (Transparenz sichtbar).
 * ===================================================================== */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "art.h"
#include "items.h"

static const char *g_current = "?";
static int g_out_fail = 0;

/* Stub: schreibt P6-PPM, composite ueber Schachbrett (Alpha sichtbar). */
int CreateImageFromPixels(int width, int height, const void *rgba) {
    static int nextid = 1;
    const unsigned char *p = (const unsigned char *)rgba;
    unsigned long long nz = 0;
    for (long i = 0; i < (long)width * height; i++) if (p[4*i+3]) nz++;
    fprintf(stderr, "[stub] %s %dx%d input-nonzero-alpha=%llu\n", g_current, width, height, nz);
    char path[600];
    snprintf(path, sizeof path, "%s/%s.ppm", getenv("ART_OUTDIR") ? getenv("ART_OUTDIR") : "art_dump", g_current);
    FILE *f = fopen(path, "wb");
    if (!f) { g_out_fail = 1; return 0; }
    fprintf(f, "P6\n%d %d\n255\n", width, height);
    unsigned char *row = (unsigned char *)malloc((size_t)width * 3);
    if (!row) { fclose(f); g_out_fail = 1; return 0; }
    for (int y = 0; y < height; y++) {
        int idx = y * width * 4;
        for (int x = 0; x < width; x++, idx += 4) {
            unsigned char r = p[idx], g = p[idx+1], b = p[idx+2], a = p[idx+3];
            /* Schachbrett-Hintergrund (8px) fuer Transparenz */
            unsigned bg = (((x / 8) + (y / 8)) & 1) ? 50 : 30;
            unsigned rr = (r * a + bg * (255 - a)) / 255;
            unsigned gg = (g * a + bg * (255 - a)) / 255;
            unsigned bb = (b * a + bg * (255 - a)) / 255;
            row[x*3+0] = (unsigned char)rr;
            row[x*3+1] = (unsigned char)gg;
            row[x*3+2] = (unsigned char)bb;
        }
        fwrite(row, 1, width * 3, f);
    }
    fclose(f);
    return nextid++;
}

static int g_fails = 0;

static void dump_tex(const char *name) {
    g_current = name;
    int id = ArtGet(name);
    if (id == 0) { printf("FEHLER: ArtGet(\"%s\") = 0\n", name); g_fails++; }
}

int main(int argc, char **argv) {
    const char *outdir = (argc > 1) ? argv[1] : "art_dump";
    mkdir(outdir, 0755);

    static const char *names[] = {
        "sword","staff","bow","arrow","arc_arrow","head","handL","handR",
        "wingL","wingR","monster","canvas","bg","bgHero","target",
        "autopilot_on","autopilot_off","bar","life","mana","tiled","fullscreen",
        "won","lost",
        "skill_Q","skill_W","skill_E","skill_R","skill_5","skill_BG",
        "skill_active","skill_spray","skill_circle","skill_shotgun","skill_None",
        "potion_1","potion_2","potion_3","potion_BG","potion_None",
        "potion_empty","potion_red","potion_green","potion_blue",
    };
    for (size_t i = 0; i < sizeof(names)/sizeof(names[0]); i++) dump_tex(names[i]);

    /* Font-Glyphen: Ziffern, /, Schachbrett-Fallback, Leer (transparent) */
    char gname[32];
    for (int ch = 48; ch <= 57; ch++) {
        snprintf(gname, sizeof gname, "font_%03d", ch);
        g_current = gname;
        if (ArtGlyph(ch) == 0) { printf("FEHLER: ArtGlyph(%d)\n", ch); g_fails++; }
    }
    snprintf(gname, sizeof gname, "font_%03d", 47);
    g_current = gname;
    if (ArtGlyph(47) == 0) { printf("FEHLER: ArtGlyph(47)\n"); g_fails++; }
    snprintf(gname, sizeof gname, "font_%03d", 255);
    g_current = gname;
    if (ArtGlyph(255) == 0) { printf("FEHLER: ArtGlyph(255)\n"); g_fails++; }
    snprintf(gname, sizeof gname, "font_%03d", 0);
    g_current = gname;
    if (ArtGlyph(0) == 0) { printf("FEHLER: ArtGlyph(0)\n"); g_fails++; }

    /* Item-Icons (IDs sind im Katalog lueckenhaft: 1,2,10-12,20-27) */
    int n = 0;
    for (int id = 1; id <= 63; id++) {
        const struct itemDef *it = ItemGet(id);
        if (!it || it->id == 0) continue;
        n++;
        snprintf(gname, sizeof gname, "item_%02d", id);
        g_current = gname;
        int ic = ArtItemIcon(id);
        printf("Item %2d: %-20s Typ %2d Klasse %2d -> Icon %s\n",
               id, it->name, it->type, it->classReq, ic ? "ok" : "FEHLER");
        if (ic == 0) g_fails++;
    }

    printf("\n%s: %d Texturen gedumpt, %d Fehler\n",
           g_fails ? "FEHLER" : "OK", (int)(sizeof(names)/sizeof(names[0])) + 13 + n, g_fails);
    return g_fails ? 1 : 0;
}
