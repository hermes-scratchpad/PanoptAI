#ifndef MAPLAYOUT_H
#define MAPLAYOUT_H

#include <stdint.h>
#include "mapgen.h"

/* Deko-Themen für funktionale Node-Graph-Layouts */
#define THEME_VILLAGE 0
#define THEME_CITY    1
#define THEME_FARM    2
#define THEME_GARDEN  3
#define THEME_RUIN    4

/* Intern: Weg-Mittellinie (nur in maplayout.c verwendet) */
typedef struct { int x1, y1, x2, y2; } MG_RoadSeg;

/*
 * Funktionales Map-Layout: Node-Graph über der Map.
 *
 * Die Map wird in Zellen (cols x rows) unterteilt; pro Zelle liegt ein
 * Node mit deterministischem Jiggle. Kanten verbinden benachbarte Zellen
 * (Random-DFS-Spannbaum => garantiert einen Pfad Start->Ziel + Abzweigungen,
 * plus Extra-Kanten für Schleifen). Der Chunk-Generator zeichnet entlang
 * jeder Kante einen Weg (500 px, Kopfsteinpflaster). Nur Weg-Pixel sind
 * passierbar, alles andere ist Collision.
 *
 * Spawns: [0] = Held-Start (Start-Node), [1] = Boss (Ziel-Node),
 *         [2..] = Monster-Spawn-Punkte random auf dem Wegnetz.
 * Route:  BFS-Kürzesterweg vom Start- zum Ziel-Node (Helden-Wegpunkte).
 *
 * Origins liegen auf einem globalen 1.000.000-Raster, damit sich keine
 * Maps überlappen.
 */
typedef struct MG_LayoutDef {
    const char *name;
    int worldW, worldH;
    int originX, originY;      /* Weltkoordinaten-Ursprung (1M-Raster) */
    uint64_t seed;
    int usesOverlay;

    int cols, rows;            /* Node-Gitter über der Map */
    double jitter;             /* Jiggle-Anteil der Zellkantenlänge (0..0.45) */
    double extraProb;          /* Wahrscheinlichkeit für Extra-Kanten (Schleifen) */
    int theme;                 /* Deko-Thema (THEME_*) */

    const int *nodeX, *nodeY;  /* cols*rows Nodes, map-lokal */
    const int *edgeA, *edgeB;  /* nEdges Kanten (Node-Indizes) */
    int nNodes, nEdges;
    int startNode, goalNode;   /* Held-Start bzw. Boss-Ziel (Node-Index) */

    const int *spawns;         /* [0]=Held, [1]=Boss, [2..]=Monster (map-lokal) */
    int nSpawns;
    const int *route;          /* BFS-Pfad start->goal (x,y-Paare, map-lokal) */
    int nRoute;

    void (*generate)(const struct MG_LayoutDef *L, int cx, int cy, int cs,
                     uint32_t *px, uint8_t *col, uint32_t *ov);
} MG_LayoutDef;

int  MG_Layouts_Init(void);
int  MG_Layouts_Count(void);
const MG_LayoutDef *MG_LayoutDefGet(int map);

#endif