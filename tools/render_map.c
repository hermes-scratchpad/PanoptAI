/* Rendert komplette Map-Layouts als PPM-Bilder (Farbe + Collision) mit
 * Markern, damit die Graph-Struktur ohne Spielstart überprüfbar ist.
 *
 * Usage: render_map [layout|-1=falle] [outdir] [downscale]
 * Ausgabe: <outdir>/map<M>_<name>_color.ppm, <outdir>/map<M>_<name>_coll.ppm
 */
#include "../maplayout.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

static void write_ppm(const char *path, int w, int h, const uint8_t *rgb)
{
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); exit(1); }
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    fwrite(rgb, 1, (size_t)w * h * 3, f);
    fclose(f);
    printf("  -> %s (%dx%d)\n", path, w, h);
}

static void draw_rect(uint8_t *rgb, int w, int h, int x, int y, int s,
                      int r, int g, int b)
{
    for (int dy = 0; dy < s; dy++) for (int dx = 0; dx < s; dx++) {
        int px = x + dx, py = y + dy;
        if (px < 0 || px >= w || py < 0 || py >= h) continue;
        uint8_t *p = rgb + ((size_t)py * w + px) * 3;
        p[0] = (uint8_t)r; p[1] = (uint8_t)g; p[2] = (uint8_t)b;
    }
}

static void draw_line(uint8_t *rgb, int w, int h, int x0, int y0, int x1, int y1,
                      int r, int g, int b)
{
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        draw_rect(rgb, w, h, x0, y0, 2, r, g, b);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

int main(int argc, char **argv)
{
    int only = (argc > 1) ? atoi(argv[1]) : -1;
    const char *outdir = (argc > 2) ? argv[2] : "shots/render";
    int D = (argc > 3) ? atoi(argv[3]) : 8;
    if (D < 1) D = 1;
    int n = MG_Layouts_Init();
    printf("Layouts: %d, downscale=%d\n", n, D);
    for (int m = 0; m < n; m++) {
        if (only >= 0 && m != only) continue;
        const MG_LayoutDef *L = MG_LayoutDefGet(m);
        printf("map %d '%s' world=%dx%d\n", m, L->name, L->worldW, L->worldH);
        int ow = L->worldW / D, oh = L->worldH / D;
        uint8_t *color = calloc((size_t)ow * oh * 3, 1);
        uint8_t *coll = calloc((size_t)ow * oh * 3, 1);
        int cs = 512;
        int chunksX = (L->worldW + cs - 1) / cs, chunksY = (L->worldH + cs - 1) / cs;
        size_t np = (size_t)cs * cs;
        uint32_t *px = malloc(np * 4);
        uint8_t *col = malloc(np);
        uint32_t *ov = malloc(np * 4);
        for (int cy = 0; cy < chunksY; cy++) {
            for (int cx = 0; cx < chunksX; cx++) {
                memset(px, 0, np * 4);
                memset(col, 1, np);
                memset(ov, 0, np * 4);
                L->generate(L, cx, cy, cs, px, col, ov);
                /* Downsampling: Output-Pixel (ox,oy) <- Welt (ox*D, oy*D) */
                int step = cs / D;
                for (int oy = 0; oy < step; oy++) {
                    int wy = cy * cs + oy * D;
                    if (wy >= L->worldH) continue;
                    for (int ox = 0; ox < step; ox++) {
                        int wx = cx * cs + ox * D;
                        if (wx >= L->worldW) continue;
                        size_t src = (size_t)(oy * D) * cs + ox * D;
                        uint32_t p = px[src];
                        uint8_t *dst = color + ((size_t)(wy / D) * ow + wx / D) * 3;
                        dst[0] = (uint8_t)((p >> 24) & 255);
                        dst[1] = (uint8_t)((p >> 16) & 255);
                        dst[2] = (uint8_t)((p >> 8) & 255);
                        uint8_t *cdst = coll + ((size_t)(wy / D) * ow + wx / D) * 3;
                        uint8_t v = (col[src] == 0) ? 255 : 0;   /* weiss=passierbar */
                        cdst[0] = cdst[1] = cdst[2] = v;
                    }
                }
            }
        }
        free(px); free(col); free(ov);
        /* Marker: Held (gruen), Boss (rot), Monster (gelb), Route (blau) */
        int heroX = L->spawns[0] / D, heroY = L->spawns[1] / D;
        draw_rect(color, ow, oh, heroX - 6, heroY - 6, 12, 0, 255, 0);
        if (L->nSpawns > 1) {
            int bossX = L->spawns[2] / D, bossY = L->spawns[3] / D;
            draw_rect(color, ow, oh, bossX - 6, bossY - 6, 12, 255, 0, 0);
        }
        for (int i = 2; i < L->nSpawns; i++) {
            int mx = L->spawns[i * 2] / D, my = L->spawns[i * 2 + 1] / D;
            draw_rect(color, ow, oh, mx - 3, my - 3, 6, 255, 255, 0);
        }
        for (int i = 0; i + 1 < L->nRoute; i++) {
            draw_line(color, ow, oh, L->route[i * 2] / D, L->route[i * 2 + 1] / D,
                     L->route[(i + 1) * 2] / D, L->route[(i + 1) * 2 + 1] / D,
                     40, 80, 255);
        }
        char path[512];
        snprintf(path, sizeof(path), "%s/map%d_%s_color.ppm", outdir, m, L->name);
        for (char *p = path; *p; p++) if (*p == ' ') *p = '_';
        write_ppm(path, ow, oh, color);
        snprintf(path, sizeof(path), "%s/map%d_%s_coll.ppm", outdir, m, L->name);
        for (char *p = path; *p; p++) if (*p == ' ') *p = '_';
        write_ppm(path, ow, oh, coll);
        free(color); free(coll);
    }
    return 0;
}