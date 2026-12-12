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
}

/* --- Layout-Registry: 5 funktionale Parameter-Sätze ----------------------- */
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
};

int MG_Layouts_Init(void)
{
    g_nLayouts = 0;
    int nSpecs = (int)(sizeof(LAYOUT_SPECS) / sizeof(LAYOUT_SPECS[0]));
    for (int m = 0; m < nSpecs && g_nLayouts < 5; m++) {
        const MG_LayoutSpec *sp = &LAYOUT_SPECS[m];
        MG_LayoutDef *L = &g_layouts[g_nLayouts];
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
        *L = (MG_LayoutDef){
            .name = sp->name,
            .worldW = sp->worldW, .worldH = sp->worldH,
            .originX = (m % 4) * 1000000, .originY = (m / 4) * 1000000,
            .seed = sp->seed, .usesOverlay = 1,
            .cols = sp->cols, .rows = sp->rows,
            .jitter = sp->jitter, .extraProb = sp->extraProb, .theme = sp->theme,
            .nodeX = nx, .nodeY = ny, .edgeA = ea, .edgeB = eb,
            .nNodes = nNodes, .nEdges = ne,
            .startNode = start, .goalNode = goal,
            .spawns = spawns, .nSpawns = 2 + nMinionSpawns,
            .route = route, .nRoute = nRoute,
            .generate = genFunctional,
        };
        g_nLayouts++;
    }
    return g_nLayouts;
}