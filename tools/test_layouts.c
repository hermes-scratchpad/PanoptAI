/* Testet alle funktionalen Map-Layouts (ohne SDL):
 * Graph-Struktur, Spawn-Semantik, Route, Chunk-Generierung. */
#include "../maplayout.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

static int checkGraph(int m, const MG_LayoutDef *L)
{
    (void)m;
    int fails = 0;
    int nNodes = L->cols * L->rows;
    /* 1) Spawn-Semantik: spawn[0]=Start-Node, spawn[1]=Ziel-Node */
    if (L->nSpawns < 2 + 1) { printf("  FAIL: zu wenige Spawns\n"); fails++; }
    if (L->spawns[0] != L->nodeX[L->startNode] || L->spawns[1] != L->nodeY[L->startNode]) {
        printf("  FAIL: spawn[0] != Start-Node\n"); fails++;
    }
    if (L->spawns[2] != L->nodeX[L->goalNode] || L->spawns[3] != L->nodeY[L->goalNode]) {
        printf("  FAIL: spawn[1] != Ziel-Node\n"); fails++;
    }
    /* 2) Alle Spawn-/Routen-Punkte innerhalb der Map */
    for (int i = 0; i < L->nSpawns; i++) {
        int x = L->spawns[i * 2], y = L->spawns[i * 2 + 1];
        if (x < 0 || x >= L->worldW || y < 0 || y >= L->worldH) {
            printf("  FAIL: spawn %d ausserhalb der Map (%d,%d)\n", i, x, y); fails++;
        }
    }
    /* 3) Route: Endpunkte == Start/Ziel-Node, innerhalb der Map */
    if (L->nRoute <= 0) { printf("  FAIL: keine Route\n"); fails++; }
    else {
        if (L->route[0] != L->nodeX[L->startNode] || L->route[1] != L->nodeY[L->startNode]) {
            printf("  FAIL: Routen-Start != Start-Node\n"); fails++;
        }
        int la = (L->nRoute - 1) * 2;
        if (L->route[la] != L->nodeX[L->goalNode] || L->route[la + 1] != L->nodeY[L->goalNode]) {
            printf("  FAIL: Routen-Ende != Ziel-Node\n"); fails++;
        }
    }
    /* 4) Alle Nodes erreichbar (Spannbaum-Garantie)? */
    uint8_t *seen = calloc(nNodes, 1);
    uint8_t *adj = calloc((size_t)nNodes * nNodes, 1);
    for (int e = 0; e < L->nEdges; e++) {
        adj[(size_t)L->edgeA[e] * nNodes + L->edgeB[e]] = 1;
        adj[(size_t)L->edgeB[e] * nNodes + L->edgeA[e]] = 1;
    }
    int *q = malloc(sizeof(int) * nNodes);
    int qh = 0, qt = 0, cnt = 0;
    seen[L->startNode] = 1; q[qt++] = L->startNode;
    while (qh < qt) {
        int cur = q[qh++]; cnt++;
        for (int v = 0; v < nNodes; v++)
            if (adj[(size_t)cur * nNodes + v] && !seen[v]) { seen[v] = 1; q[qt++] = v; }
    }
    if (cnt != nNodes) { printf("  FAIL: nur %d/%d Nodes erreichbar\n", cnt, nNodes); fails++; }
    free(seen); free(adj); free(q);
    /* 5) Nodes innerhalb der Map + >= Margin vom Rand */
    for (int k = 0; k < nNodes; k++) {
        int x = L->nodeX[k], y = L->nodeY[k];
        if (x < 300 || x > L->worldW - 300 || y < 300 || y > L->worldH - 300) {
            printf("  FAIL: Node %d zu nah am Rand (%d,%d)\n", k, x, y); fails++;
        }
    }
    /* 6) Chunks generieren: Start-/Ziel-Node-Chunks MUSS passierbar sein;
     *    Eck-Chunks koennen designbedingt vollstaendig unpassierbar sein. */
    int cs = 512;
    size_t np = (size_t)cs * cs;
    uint32_t *px = calloc(np, 4);
    uint8_t *col = malloc(np);
    uint32_t *ov = calloc(np, 4);
    int chunksX = (L->worldW + cs - 1) / cs, chunksY = (L->worldH + cs - 1) / cs;
    int startCX = L->nodeX[L->startNode] / cs, startCY = L->nodeY[L->startNode] / cs;
    int goalCX = L->nodeX[L->goalNode] / cs, goalCY = L->nodeY[L->goalNode] / cs;
    int tests[6][2] = {
        { startCX, startCY }, { goalCX, goalCY },   /* muessen passierbar sein */
        { 0, 0 }, {chunksX - 1, chunksY - 1}, {chunksX / 2, chunksY / 2}, {0, chunksY - 1},
    };
    for (int t = 0; t < 6; t++) {
        memset(px, 0, np * 4); memset(col, 0, np); memset(ov, 0, np * 4);
        L->generate(L, tests[t][0], tests[t][1], cs, px, col, ov);
        long pass = 0;
        for (size_t i = 0; i < np; i++) if (col[i] == 0) pass++;
        if (t < 2 && pass == 0) {
            printf("  FAIL: Start/Ziel-Chunk (%d,%d) komplett unpassierbar\n",
                   tests[t][0], tests[t][1]); fails++;
        }
        printf("  chunk (%d,%d): %ld/%zu px passierbar%s\n", tests[t][0], tests[t][1], pass, np,
               t < 2 ? "" : (pass == 0 ? "  ( Eck-Chunk, ok)" : ""));
    }
    free(px); free(col); free(ov);
    return fails;
}

int main(int argc, char **argv)
{
    int only = (argc > 1) ? atoi(argv[1]) : -1;
    int n = MG_Layouts_Init();
    printf("Layouts: %d\n", n);
    fflush(stdout);
    int totalFails = 0;
    for (int m = 0; m < n; m++) {
        const MG_LayoutDef *L = MG_LayoutDefGet(m);
        if (!L) { printf("map %d: NULL def\n", m); fflush(stdout); totalFails++; continue; }
        printf("map %d '%s' world=%dx%d origin=(%d,%d) grid=%dx%d jitter=%.2f extra=%.2f theme=%d\n",
               m, L->name, L->worldW, L->worldH, L->originX, L->originY,
               L->cols, L->rows, L->jitter, L->extraProb, L->theme);
        printf("  nodes=%d edges=%d start=%d goal=%d spawns=%d route=%d\n",
               L->nNodes, L->nEdges, L->startNode, L->goalNode, L->nSpawns, L->nRoute);
        fflush(stdout);
        if (only >= 0 && m != only) continue;
        totalFails += checkGraph(m, L);
        fflush(stdout);
    }
    printf("%s (%d Fehler)\n", totalFails ? "FEHLER" : "OK", totalFails);
    return totalFails ? 1 : 0;
}