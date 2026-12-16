/* test_colpath: fragmentiert den ECHTEN Spiel-Cache (mapgen.c) an einer
 * Weltposition und dumpt die Kollisions-Karte als ASCII.
 * Nutzung: test_colpath <map> <worldX> <worldY> */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include "mapgen.h"

/* SDL-Image-Stubs (mapgen.c braucht die fuer Texturen; hier nicht getestet) */
typedef struct { int w, h; } SDL_Image;
SDL_Image *CreateImageFromPixels(void *px, int w, int h, int fmt) { (void)px; (void)fmt; SDL_Image *i = malloc(sizeof(SDL_Image)); i->w = w; i->h = h; return i; }
void DestroyImage(void *i) { (void)i; }

int main(int argc, char **argv)
{
    if (argc < 4) { fprintf(stderr, "Nutzung: %s <map> <worldX> <worldY>\n", argv[0]); return 1; }
    int map = atoi(argv[1]), wx = atoi(argv[2]), wy = atoi(argv[3]);
    MG_Config cfg;
    cfg.chunkSize = 512; cfg.workers = 4; cfg.pregen = 1;
    cfg.memoryMB = 0; cfg.timeoutMs = 0;
    MG_Init(&cfg);
    MG_RequestView(map, wx, wy, 1024);
    usleep(2000000);   /* Generierung abwarten */
    printf("MG_CollisionBoxCenter(%d,%d,%d,32) = %d\n", map, wx, wy,
           MG_CollisionBoxCenter(map, wx, wy, 32));
    printf("MG_CollisionBoxCenter(%d,%d,%d,0)  = %d\n", map, wx, wy,
           MG_CollisionBoxCenter(map, wx, wy, 0));
    printf("Origin map %d: (%d,%d)  Groesse: %dx%d\n", map,
           MG_MapOriginX(map), MG_MapOriginY(map), MG_MapWidth(map), MG_MapHeight(map));
    printf("--- Cache-Kollision um (%d,%d): 65x65 Fenster, 1 Zeichen = 1 px ---\n", wx, wy);
    for (int y = wy - 32; y <= wy + 32; y++) {
        for (int x = wx - 32; x <= wx + 32; x++)
            putchar(MG_Collision(map, x, y) ? 'X' : '.');
        putchar('\n');
    }
    MG_Shutdown();
    return 0;
}