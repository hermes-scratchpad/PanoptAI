#ifndef MAPGEN_H
#define MAPGEN_H

/* =====================================================================
 * PanoptAI - prozedurales Chunk-basiertes Map-System
 *
 * Ersetzt das alte PNG-Kachel-System (maps.c MapTiles). Maps werden
 * on-the-fly in Chunks generiert; ein Pre-Gen-Thread legt Dummy-Chunks
 * an (transparent / unpassierbar), Worker-Threads fuellen sie mit Daten.
 *
 * Koordinaten:
 *   - Jede Map hat einen Weltkoordinaten-Ursprung (originX/originY),
 *     damit mehrere Maps in einem gemeinsamen Weltraum liegen koennen.
 *   - Chunk-(cx,cy) sind map-lokal: Welt-x = originX + cx*chunkSize + lx
 * ===================================================================== */

#include <stdint.h>

/* ---- Konfiguration (vom Spiel gesetzt, VOR MG_Init) ---- */
typedef struct {
    int chunkSize;    /* Kantenlänge eines Chunks in px; Potenz von 2 (128..2048) */
    int workers;      /* Anzahl Generator-Worker-Threads (0 wird zu 1) */
    int pregen;       /* 1 = separater Pre-Gen-Thread verwaltet Chunk-Zuweisung;
                       * 0 = Haupt-Thread allokiert synchron in MG_RequestView */
    int memoryMB;     /* Speicherkontingent fuer den Chunk-Cache in MB;
                       * 0 = automatisch (aus freiem Systemspeicher abgeleitet) */
    int timeoutMs;    /* Chunks nach dieser Zeit Untaetigkeit verwerfen; 0 = aus
                       * (dann greift nur LRU-Eviction bei Budget-Ueberschreitung) */
} MG_Config;

void MG_Init(const MG_Config *cfg);
void MG_Shutdown(void);

/* ---- Layout-Registry (5 Standard-Layouts, erweiterbar) ---- */
int         MG_MapCount(void);
const char *MG_MapName(int map);
int         MG_MapWidth(int map);      /* Map-Breite in px (Weltmassstab) */
int         MG_MapHeight(int map);     /* Map-Hoehe in px */
int         MG_MapOriginX(int map);    /* Weltkoordinaten-Ursprung */
int         MG_MapOriginY(int map);

/* Spawn- und Wegpunkt-Helfer fuer maps.c; liefert absolute Weltkoordinaten.
 * Spawn-Punkte liegen auf Wegen, Wegpunkte (Route) bilden eine typische
 * Patrol-Route durch die Map. */
int  MG_MapSpawnCount(int map);
void MG_MapSpawnPos(int map, int idx, int *x, int *y);
int  MG_MapRouteCount(int map);
void MG_MapRoutePos(int map, int idx, int *x, int *y);

/* ---- Kollision ---- */
/* Liefert 1 = unpassierbar, 0 = passierbar.
 * Ausserhalb aller Karten: 1. Chunks, die noch nicht fertig generiert sind,
 * gelten als unpassierbar (Dummy-Semantik). */
int MG_ChunkStateAt(int map, int worldX, int worldY); /* 0..3, -1 = keine Map */
int MG_Collision(int map, int worldX, int worldY);

/* Box-Abfrage (worldX/Y Mittelpunkt, r = Radius). Efficienter als
 * r*2 r*2 Einzelabfragen: eine Chunk-Aufloesung pro Zeile/Abschnitt. */
int MG_CollisionBox(int map, int x1, int y1, int x2, int y2);
int MG_CollisionBoxCenter(int map, int x, int y, int r);

/* ---- Frame-Integration (ausschliesslich Haupt-Thread) ---- */
/* Markiert alle Chunks, die fuer eine Kameraansicht gebraucht werden
 * (Sichtfenster 1920x1080 um (worldX,worldY) plus margin), als
 * angefordert und reicht sie an den Pre-Gen/Worker-Apparat weiter. */
void MG_RequestView(int map, int worldX, int worldY, int margin);

/* Sammelt die sichtbaren fertigen (READY) Chunks fuer den Renderer.
 * Fuellt out[] mit maxOut Eintraegen; Rueckgabe = Anzahl.
 * Die Pixel-Puffer bleiben gueltig bis MG_ReleaseViews() (Refcount).
 * texId/ovTexId sind SDL-Bild-IDs (0 = keine/kein Overlay). */
typedef struct {
    int map, cx, cy;
    int worldX, worldY;   /* Weltkoordinaten der linken oberen Ecke */
    int size;             /* Chunk-Kantenlänge in px (Weltmassstab) */
    int texId;
    int ovTexId;
} MG_ChunkView;

int  MG_CollectViews(int camMap, int camX, int camY, int margin,
                     MG_ChunkView *out, int maxOut);
void MG_ReleaseViews(const MG_ChunkView *views, int n);

/* Einmal pro Frame aufrufen: raeumt Textur-Handles auf, deren Chunk
 * zwischenzeitlich evicted wurde (SDL-Zugriff bleibt im Haupt-Thread). */
void MG_PumpTextures(void);

/* ---- Statistik (Debug / spaeteres Optionsmenue) ---- */
int       MG_CacheChunks(void);     /* aktuell allokierte Chunks */
long      MG_CacheBytes(void);      /* belegter Cache-Speicher in Bytes */
long      MG_BudgetBytes(void);     /* Speicherkontingent in Bytes */
long long MG_GeneratedCount(void);  /* seit Start generierte Chunk-Jobs */

#endif /* MAPGEN_H */