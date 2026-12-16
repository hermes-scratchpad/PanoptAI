/* probe_chapters.c - Verifiziert die Chapter-Skalierung (Monster) aus maps.c */
#include <stdio.h>
#include <stdlib.h>

/* Minimal-Stubs fuer die Spiel-Globals, die maps.c aus game.c erwartet */
#define MAX_WAYPOINTS 64
typedef struct { int waypoints; int waypoint; } ProbeHero;
static ProbeHero heroes[8];
static struct { int x, y; } heroWaypoints[8][MAX_WAYPOINTS];

/* SDL-Image-Stubs (mapgen.c) */
typedef struct { int w, h; } SDL_Image;
SDL_Image *CreateImageFromPixels(void *px, int w, int h, int fmt) { (void)px; (void)fmt; SDL_Image *i = malloc(sizeof(SDL_Image)); i->w = w; i->h = h; return i; }
void DestroyImage(void *i) { (void)i; }

#include "maps.c"

int main(void) {
    MG_Layouts_Init();
    printf("maps=%d chapters=%d\n", MG_MapCount(), MG_ChapterCount());
    int maps[] = {0, 9, 10, 49, 90, 99};
    for (unsigned i = 0; i < sizeof(maps)/sizeof(maps[0]); i++) {
        int m = maps[i];
        int ch = MG_MapChapter(m);
        const MG_ChapterDef *cd = MG_ChapterGet(ch);
        int minions, batk, bhp, matk, mhp;
        MapMonsterConf(m, &minions, &batk, &bhp, &matk, &mhp);
        printf("map %3d  chapter %d (%-14s darken=%.2f)  minions=%3d bossAtk=%4d bossHP=%6d  mAtk=%3d mHP=%5d\n",
               m, ch, cd->name, cd->darken, minions, batk, bhp, matk, mhp);
    }
    return 0;
}