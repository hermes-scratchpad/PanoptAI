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

/*
 * Chapter-System: 10 Chapters x 10 Maps (Map-ID = chapter*10 + base, 0..99).
 * Die 10 Basis-Topologien (Grid/Jiggle/Theme) werden pro Chapter nur
 * abgewandelt: dunkler (darken 1.0 -> 0.25) und mehr/staerkere Monster
 * (Minion-/ATK-/HP-Prozentwerte). chapterDarken wird beim Chunk-Generieren
 * als Farb-Grading auf die Pixel angewendet.
 */
#define MG_CHAPTERS 10
#define MG_MAPS_PER_CHAPTER 10
#define MG_TOTAL_MAPS (MG_CHAPTERS * MG_MAPS_PER_CHAPTER)

typedef struct {
    const char *name;
    double darken;        /* 1.0 = voll hell, kleiner = dunkler/kuhler */
    int minionPct;        /*Monster-Anzahl in % der Basis-Konfiguration */
    int atkPct;           /*Angriff in % */
    int hpPct;            /*Lebenspunkte in % */
} MG_ChapterDef;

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
    int chapter;               /* 0..9 (Map-ID = chapter*10 + Basis-Map) */
    double darken;             /* Farb-Grading: 1.0 = Basis, <1 dunkler */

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

/* Chapter-System: Map-ID = chapter*MG_MAPS_PER_CHAPTER + basisMap (0..99).
 * Die 10 Basis-Topologien werden pro Chapter nur abgewandelt:
 * dunkler (darken) und mehr/staerkere Monster (minionPct/atkPct/hpPct). */
int MG_ChapterCount(void);
const MG_ChapterDef *MG_ChapterGet(int chapter);
int MG_MapChapter(int map);   /* map / MG_MAPS_PER_CHAPTER (0..9) */
int MG_MapBaseMap(int map);   /* map % MG_MAPS_PER_CHAPTER (0..9) */
const char *MG_MapFullName(int map);

/* Node-Graph-Helfer fuer Figuren-Bewegung (FIX "Helden haengen auf Wegen":
 * Figuren folgen dem Strassennetz statt Geraden durch unpassierbares Gras). */
int  MG_MapNearestNode(int map, int worldX, int worldY);
void MG_MapNodeWorldPos(int map, int node, int *worldX, int *worldY);
int  MG_MapNodePath(int map, int from, int to, int *out, int maxOut);

#endif