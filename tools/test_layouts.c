/* Testet alle Map-Layouts einzeln (ohne SDL): welche generiert sauber? */
#include "../maplayout.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

int main(int argc, char **argv)
{
    int only = (argc > 1) ? atoi(argv[1]) : -1;
    int n = MG_Layouts_Init();
    printf("Layouts: %d\n", n);
    fflush(stdout);
    for (int m = 0; m < n; m++) {
        const MG_LayoutDef *L = MG_LayoutDefGet(m);
        if (!L) { printf("map %d: NULL def\n", m); fflush(stdout); continue; }
        printf("map %d '%s' world=%dx%d origin=(%d,%d) spawns=%d route=%d\n",
               m, L->name, L->worldW, L->worldH, L->originX, L->originY,
               L->nSpawns, L->nRoute);
        fflush(stdout);
        if (only >= 0 && m != only) continue;
        int cs = 512;
        size_t np = (size_t)cs * cs;
        uint32_t *px = calloc(np, 4);
        uint8_t *col = malloc(np);
        uint32_t *ov = calloc(np, 4);
        printf("  generate cx=0 cy=0 ...\n"); fflush(stdout);
        L->generate(L, 0, 0, cs, px, col, ov);
        printf("  generate cx=0 cy=0 OK\n"); fflush(stdout);
        L->generate(L, 3, 5, cs, px, col, ov);
        printf("  generate cx=3 cy=5 OK\n"); fflush(stdout);
        free(px); free(col); free(ov);
    }
    return 0;
}