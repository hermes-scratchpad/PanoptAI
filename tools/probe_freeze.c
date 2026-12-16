/* =====================================================================
 * probe_freeze - Diagnose "Helden hängen": Topologie + Kollisions-Karte
 * einer Map um einen Punkt herum.
 *
 * Nutzung: probe_freeze <map> <heldWorldX> <heldWorldY> [zielWorldX zielWorldY]
 *
 * Zeigt: Layout-Info, nächsten Node(n), Node-Graph-Pfad Held->Ziel,
 * ASCII-Kollisions-Karte (X=unpassierbar, .=passierbar) um den Helden,
 * sowie BARRIEREN auf der Geraden Held->Ziel.
 * ===================================================================== */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "maplayout.h"

static int g_originX, g_originY;

/* Komplette Kollisions-Karte einer Map generieren (1 = unpassierbar) */
static uint8_t *genCollision(int map, int *outW, int *outH)
{
    const MG_LayoutDef *L = MG_LayoutDefGet(map);
    if (!L) return NULL;
    int W = L->worldW, H = L->worldH;
    uint8_t *col = calloc((size_t)W * (size_t)H, 1);
    if (!col) return NULL;
    int cs = 512;
    uint32_t *px = calloc((size_t)cs * cs, 4);
    uint8_t *cbuf = malloc((size_t)cs * cs);
    uint32_t *ov = L->usesOverlay ? calloc((size_t)cs * cs, 4) : NULL;
    if (!px || !cbuf || (L->usesOverlay && !ov)) {
        free(col); free(px); free(cbuf); free(ov);
        return NULL;
    }
    for (int cy = 0; cy * cs < H; cy++)
        for (int cx = 0; cx * cs < W; cx++) {
            memset(cbuf, 0, (size_t)cs * cs);
            L->generate(L, cx, cy, cs, px, cbuf, ov);
            for (int y = 0; y < cs; y++) {
                int wy = cy * cs + y;
                if (wy >= H) continue;
                for (int x = 0; x < cs; x++) {
                    int wx = cx * cs + x;
                    if (wx < W) col[(size_t)wy * W + wx] = cbuf[y * cs + x];
                }
            }
        }
    free(px); free(cbuf); free(ov);
    *outW = W; *outH = H;
    return col;
}

static int colAt(const uint8_t *col, int W, int H, int lx, int ly)
{
    if (lx < 0 || ly < 0 || lx >= W || ly >= H) return 1;
    return col[(size_t)ly * W + lx];
}

int main(int argc, char **argv)
{
    if (argc < 4) {
        fprintf(stderr, "Nutzung: %s <map> <heldWX> <heldWY> [zielWX zielWY]\n", argv[0]);
        return 1;
    }
    int map = atoi(argv[1]);
    int hwx = atoi(argv[2]), hwy = atoi(argv[3]);
    int twx = argc > 4 ? atoi(argv[4]) : hwx;
    int twy = argc > 5 ? atoi(argv[5]) : hwy;

    if (MG_Layouts_Init() <= 0) { fprintf(stderr, "MG_Layouts_Init fehlgeschlagen\n"); return 1; }
    const MG_LayoutDef *L = MG_LayoutDefGet(map);
    if (!L) { fprintf(stderr, "Map %d unbekannt\n", map); return 1; }
    g_originX = L->originX; g_originY = L->originY;

    int W, H;
    uint8_t *col = genCollision(map, &W, &H);
    if (!col) { fprintf(stderr, "Generierung fehlgeschlagen\n"); return 1; }

    int hlx = hwx - g_originX, hly = hwy - g_originY;
    int tlx = twx - g_originX, tly = twy - g_originY;

    printf("=== probe_freeze map %d \"%s\" ===\n", map, L->name);
    printf("Welt: %dx%d  Origin: (%d,%d)  Nodes: %d  Edges: %d  Spawns: %d\n",
           W, H, g_originX, g_originY, L->nNodes, L->nEdges, L->nSpawns);
    printf("Held Welt(%d,%d) -> lokal(%d,%d)  col=%d\n", hwx, hwy, hlx, hly, colAt(col, W, H, hlx, hly));
    printf("Ziel Welt(%d,%d) -> lokal(%d,%d)  col=%d\n", twx, twy, tlx, tly, colAt(col, W, H, tlx, tly));

    /* Nächste Nodes zum Helden und zum Ziel */
    int hn = MG_MapNearestNode(map, hwx, hwy);
    int tn = MG_MapNearestNode(map, twx, twy);
    int wx, wy;
    MG_MapNodeWorldPos(map, hn, &wx, &wy);
    printf("Held-nächster Node: %d bei Welt(%d,%d)  dist=%.0f\n", hn, wx, wy,
           hypot((double)(wx - hwx), (double)(wy - hwy)));
    MG_MapNodeWorldPos(map, tn, &wx, &wy);
    printf("Ziel-nächster Node: %d bei Welt(%d,%d)  dist=%.0f\n", tn, wx, wy,
           hypot((double)(wx - twx), (double)(wy - twy)));

    /* Node-Graph-Pfad Held-Node -> Ziel-Node */
    int path[128];
    int plen = MG_MapNodePath(map, hn, tn, path, 128);
    printf("Node-Graph-Pfad (%d): ", plen);
    for (int i = 0; i < plen; i++) printf("%d ", path[i]);
    printf("\n");

    /* ASCII-Karte um den Helden: 160x80 Zellen à 25x25 px (X=blockiert) */
    printf("\n--- Kollisions-Karte um Helden (je Zeichen 25x25 px, X=unpassierbar) ---\n");
    int halfW = 80 * 25, halfH = 40 * 25;
    for (int zy = -halfH; zy <= halfH; zy += 25) {
        printf("%5d ", hly + zy);
        for (int zx = -halfW; zx <= halfW; zx += 25) {
            int lx = hlx + zx, ly = hly + zy;
            int blocked = 0;
            for (int yy = 0; yy < 25 && !blocked; yy++)
                for (int xx = 0; xx < 25; xx++)
                    if (colAt(col, W, H, lx + xx, ly + yy)) { blocked = 1; break; }
            putchar(blocked ? 'X' : '.');
        }
        printf("\n");
    }
    printf("(Mitte = Held bei lokal(%d,%d); Zeilennummern = lokale Y-Koordinate)\n", hlx, hly);

    /* Barrieren auf der Geraden Held->Ziel (lokale Koordinate) */
    printf("\n--- Gerade Held->Ziel (lokal): Schritte alle 100 px ---\n");
    double dx = (double)(tlx - hlx), dy = (double)(tly - hly);
    double d = hypot(dx, dy);
    if (d < 1) { printf("identisch\n"); }
    else {
        int steps = (int)(d / 100.0);
        int blockedSteps = 0;
        int firstBlock = -1;
        for (int s = 0; s <= steps; s++) {
            int lx = (int)(hlx + dx * s / steps);
            int ly = (int)(hly + dy * s / steps);
            if (colAt(col, W, H, lx, ly)) {
                blockedSteps++;
                if (firstBlock < 0) firstBlock = s;
            }
        }
        printf("Schritte: %d  blockiert: %d (%.0f%%)  erste Barriere bei Schritt %d (Welt %d,%d)\n",
               steps + 1, blockedSteps, 100.0 * blockedSteps / (steps + 1), firstBlock,
               firstBlock >= 0 ? g_originX + (int)(hlx + dx * firstBlock / steps) : 0,
               firstBlock >= 0 ? g_originY + (int)(hly + dy * firstBlock / steps) : 0);
    }

    free(col);
    return 0;
}