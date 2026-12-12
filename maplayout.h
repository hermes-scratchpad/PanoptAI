#ifndef MAPLAYOUT_H
#define MAPLAYOUT_H

/* Interne Schnittstelle zwischen mapgen.c (Chunk-Cache/Threads) und
 * maplayout.c (Layout-Registry + prozedurale Generierung).
 * Nicht vom Spiel selbst verwendet. */

#include <stdint.h>
#include "mapgen.h"

typedef struct {
    int x1, y1, x2, y2;   /* Weg-Mittellinie, Map-lokale Koordinaten */
} MG_RoadSeg;

typedef struct MG_LayoutDef {
    const char *name;
    int worldW, worldH;          /* Map-Groesse in px */
    int originX, originY;        /* Weltkoordinaten-Ursprung */
    uint64_t seed;
    int usesOverlay;             /* 1 -> Torbögen auf Overlay-Layer */

    const MG_RoadSeg *segs;     /* Wegnetz (Mittellinien), wegz = 500px */
    int nSegs;

    const int *spawns;           /* Spawn-Punkte (x,y Paare), auf Wegen */
    int nSpawns;
    const int *route;            /* Wegpunkt-Route (x,y Paare) */
    int nRoute;

    /* Generiert einen Chunk in map-lokalen Chunk-Koordinaten (cx,cy).
     * px:   cs*cs uint32 0xRRGGBBAA (Alpha=255)
     * col:  cs*cs uint8   1=unpassierbar
     * ov:   cs*cs uint32 0xRRGGBBAA (Alpha=0 = transparent), nur wenn
     *       usesOverlay != 0, sonst NULL */
    void (*generate)(const struct MG_LayoutDef *L, int cx, int cy, int cs,
                     uint32_t *px, uint8_t *col, uint32_t *ov);
} MG_LayoutDef;

/* Baut das Registry (5 Standard-Layouts). Aufgerufen von MG_Init. */
int  MG_Layouts_Init(void);
int  MG_Layouts_Count(void);
const MG_LayoutDef *MG_LayoutDefGet(int map);

#endif /* MAPLAYOUT_H */