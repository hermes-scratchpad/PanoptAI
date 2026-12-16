/* =====================================================================
 * test_stuck - reproduziert den Bug "Helden hängen auf Wegen" und
 * verifiziert den Fix (Bewegung entlang des Node-Graphen statt Geraden).
 *
 * Simuliert auf der ECHTEN Kollisions-Karte (generierte Chunks,
 * Chapter 0 = Maps 0..9 = alle 10 Basis-Topologien):
 *   A) Alte Bewegung (vor dem Fix): gerade auf (xTarget,yTarget) laufen
 *      + 3-Wege-Fallback (exakt wie game.c HeroDeamon) -> blockiert an
 *      unpassierbarem Gras (der Bug: Deadlock bei Monsterverfolgung).
 *   B) Neue Bewegung (nach dem Fix): BFS-Pfad über MG_MapNodePath,
 *      Node-zu-Node + gelatchte End-Anäherung (Spiegel von HeroGraphGoal).
 *
 * Szenarien pro Map: Start-Node -> Ziel-Node (diagonale Gerade) sowie
 * Start-Node -> 3 Monster-Spawn-Punkte (mit ±150 px Jitter wie maps.c).
 * PASS = neue Bewegung erreicht ALLE Szenarien (alt: reproduziert hängen).
 * ===================================================================== */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "maplayout.h"

#define P_PI 3.14159265358979323846
#define MAXF 20000
#define MAX_GRAPH_PATH 80
#define HERO_SPEED 10   /* wie TestGame: Helden 0-3 speed=10 */

static int g_originX, g_originY;

typedef struct { int reached; long frames; long maxStall; } SimResult;

static double dist(double x1, double y1, double x2, double y2)
{ double dx = x2 - x1, dy = y2 - y1; return sqrt(dx * dx + dy * dy); }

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

/* Helden-Box-Check wie game.c: getMapCollisionBoxCenter(map,x,y,32) —
 * 65x65-Fenster muss vollständig passierbar sein; Welt->map-lokal. */
static int boxBlocked(const uint8_t *col, int W, int H, double wx, double wy, int r)
{
    int x = (int)wx - g_originX, y = (int)wy - g_originY;
    for (int yy = y - r; yy <= y + r; yy++) {
        if (yy < 0 || yy >= H) return 1;
        const uint8_t *row = col + (size_t)yy * W;
        for (int xx = x - r; xx <= x + r; xx++) {
            if (xx < 0 || xx >= W) return 1;
            if (row[xx]) return 1;
        }
    }
    return 0;
}

/* Alte Bewegung (vor dem Fix): Gerade zum Ziel + 3-Wege-Fallback */
static SimResult simOld(const uint8_t *col, int W, int H,
                        double sx, double sy, double tx, double ty)
{
    SimResult r = { 0, MAXF, 0 };
    double x = sx, y = sy;
    double band = HERO_SPEED * 1.1;
    long lastMove = -1;
    for (long f = 0; f < MAXF; f++) {
        if (dist(x, y, tx, ty) < band) { r.reached = 1; r.frames = f; return r; }
        double angle = atan2(ty - y, tx - x) * (180.0 / P_PI) + 90.0;
        double d = dist(x, y, tx, ty);
        double sp = d < (double)HERO_SPEED ? d : (double)HERO_SPEED;
        double nx = x + sin(angle / (180.0 / P_PI)) * sp;
        double ny = y - cos(angle / (180.0 / P_PI)) * sp;
        int moved = 0;
        if (!boxBlocked(col, W, H, nx, ny, 32)) { x = nx; y = ny; moved = 1; }
        else if (!boxBlocked(col, W, H, x, ny, 32)) { y = ny; moved = 1; }
        else if (!boxBlocked(col, W, H, nx, y, 32)) { x = nx; moved = 1; }
        if (moved) lastMove = f;
        else if (lastMove >= 0) { long stall = f - lastMove; if (stall > r.maxStall) r.maxStall = stall; }
    }
    if (lastMove >= 0) { long stall = MAXF - lastMove; if (stall > r.maxStall) r.maxStall = stall; }
    return r;
}

/* Neue Bewegung (nach dem Fix): Spiegel von game.c HeroGraphGoal */
static SimResult simNew(int map, const uint8_t *col, int W, int H,
                        double sx, double sy, double tx, double ty)
{
    SimResult r = { 0, MAXF, 0 };
    double x = sx, y = sy;
    double band = HERO_SPEED * 1.1;
    long lastMove = -1;
    int pathToNode = -1, pathLen = 0, pathIdx = 0, pathFinal = 0;
    int pathNodes[MAX_GRAPH_PATH];
    for (long f = 0; f < MAXF; f++) {
        /* --- HeroGraphGoal-Spiegelung --- */
        int goalX = (int)tx, goalY = (int)ty;
        int targetNode = MG_MapNearestNode(map, (int)tx, (int)ty);
        if (targetNode >= 0) {
            if (targetNode != pathToNode || pathLen <= 0) {
                int fromNode = MG_MapNearestNode(map, (int)x, (int)y);
                if (fromNode < 0) fromNode = targetNode;
                pathToNode = targetNode;
                pathLen = MG_MapNodePath(map, fromNode, targetNode, pathNodes, MAX_GRAPH_PATH);
                pathIdx = 0;
                pathFinal = 0;
                if (pathLen <= 0) pathToNode = -1;
            }
            if (pathLen > 0) {
                double nband = band + 1.0;
                while (pathIdx < pathLen - 1) {
                    int wx, wy;
                    MG_MapNodeWorldPos(map, pathNodes[pathIdx], &wx, &wy);
                    if (dist(x, y, wx, wy) <= nband) pathIdx++;
                    else break;
                }
                if (!pathFinal && pathIdx >= pathLen - 1) {
                    int wx, wy;
                    MG_MapNodeWorldPos(map, pathNodes[pathLen - 1], &wx, &wy);
                    if (dist(x, y, wx, wy) <= nband) pathFinal = 1;
                }
                if (!pathFinal) {
                    int wx, wy;
                    MG_MapNodeWorldPos(map, pathNodes[pathIdx], &wx, &wy);
                    goalX = wx; goalY = wy;
                }
            }
        }
        /* --- Bewegung (wie game.c: LookAt + sin/cos + 3-Wege-Fallback) --- */
        if (dist(x, y, tx, ty) < band) { r.reached = 1; r.frames = f; return r; }
        double angle = atan2((double)goalY - y, (double)goalX - x) * (180.0 / P_PI) + 90.0;
        double d = dist(x, y, (double)goalX, (double)goalY);
        double sp = d < (double)HERO_SPEED ? d : (double)HERO_SPEED;
        double nx = x + sin(angle / (180.0 / P_PI)) * sp;
        double ny = y - cos(angle / (180.0 / P_PI)) * sp;
        int moved = 0;
        if (!boxBlocked(col, W, H, nx, ny, 32)) { x = nx; y = ny; moved = 1; }
        else if (!boxBlocked(col, W, H, x, ny, 32)) { y = ny; moved = 1; }
        else if (!boxBlocked(col, W, H, nx, y, 32)) { x = nx; moved = 1; }
        if (moved) lastMove = f;
        else if (lastMove >= 0) { long stall = f - lastMove; if (stall > r.maxStall) r.maxStall = stall; }
    }
    if (lastMove >= 0) { long stall = MAXF - lastMove; if (stall > r.maxStall) r.maxStall = stall; }
    return r;
}

int main(void)
{
    if (MG_Layouts_Init() <= 0) { fprintf(stderr, "MG_Layouts_Init fehlgeschlagen\n"); return 1; }
    int maps = MG_CHAPTERS;   /* Chapter 0: Maps 0..9 = alle 10 Basis-Topologien */
    int scenarios = 0, reachedOld = 0, reachedNew = 0, failNew = 0;

    printf("=== test_stuck: Helden-Bewegung auf echten Kollisions-Karten ===\n");
    for (int map = 0; map < maps; map++) {
        const MG_LayoutDef *L = MG_LayoutDefGet(map);
        if (!L) { printf("map %02d: FEHLT\n", map); failNew++; continue; }
        int W, H;
        uint8_t *col = genCollision(map, &W, &H);
        if (!col) { printf("map %02d: Generierung fehlgeschlagen\n", map); return 1; }
        g_originX = L->originX;
        g_originY = L->originY;

        double sx = L->spawns[0] + L->originX, sy = L->spawns[1] + L->originY;
        double gx = L->spawns[2] + L->originX, gy = L->spawns[3] + L->originY;

        /* Szenario 1: Start-Node -> Ziel-Node (diagonale Gerade) */
        {
            SimResult a = simOld(col, W, H, sx, sy, gx, gy);
            SimResult b = simNew(map, col, W, H, sx, sy, gx, gy);
            scenarios++;
            if (a.reached) reachedOld++;
            if (b.reached) reachedNew++; else failNew++;
            printf("map %02d %-14s | Start->Ziel  | ALT: %-9s (Stall %5ld) | NEU: %-9s (F %5ld)\n",
                   map, L->name, a.reached ? "angekommen" : "HAENGT", a.maxStall,
                   b.reached ? "angekommen" : "HAENGT", b.frames);
        }
        /* Szenarien 2-4: Start-Node -> Monster-Spawn-Punkte (±150 px Jitter wie maps.c) */
        for (int k = 0; k < 3 && 4 + 2 * k < 2 * L->nSpawns; k++) {
            int jx = (int)(((unsigned)(k * 7919u + 13u)) % 301u) - 150;
            int jy = (int)(((unsigned)(k * 104729u + 29u)) % 301u) - 150;
            double mx = L->spawns[4 + 2 * k] + L->originX + jx;
            double my = L->spawns[4 + 2 * k + 1] + L->originY + jy;
            SimResult a = simOld(col, W, H, sx, sy, mx, my);
            SimResult b = simNew(map, col, W, H, sx, sy, mx, my);
            scenarios++;
            if (a.reached) reachedOld++;
            if (b.reached) reachedNew++; else failNew++;
            printf("map %02d %-14s | Start->Mon%02d  | ALT: %-9s (Stall %5ld) | NEU: %-9s (F %5ld)\n",
                   map, L->name, k, a.reached ? "angekommen" : "HAENGT", a.maxStall,
                   b.reached ? "angekommen" : "HAENGT", b.frames);
        }
        free(col);
    }

    printf("------------------------------------------------------------------\n");
    printf("ALTE Bewegung (vor dem Fix): %d/%d Szenarien angekommen\n", reachedOld, scenarios);
    printf("NEUE Bewegung (nach dem Fix): %d/%d Szenarien angekommen\n", reachedNew, scenarios);
    if (failNew == 0) {
        printf("PASS: Neue Bewegung erreicht alle Ziele; alter Bug reproduziert: %d/%d Hänge/Timeouts\n",
               scenarios - reachedOld, scenarios);
        return 0;
    }
    printf("FAIL: %d Szenarien mit neuer Bewegung unerreichbar\n", failNew);
    return 1;
}
