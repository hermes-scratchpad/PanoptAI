#include "game.h"
#include "sdl_wrapper.h"
#include "mapgen.h"
#include "maplayout.h"
#include "headless.h"
#include "items.h"
#include "ui.h"
#include "art.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <math.h>

#define MAX_HEROES 16
#define MAX_WAYPOINTS 128
#define MAX_PROJECTILES 1024
#define MAX_GRAPH_PATH 80   /* max. Nodes pro Map (hoechstes Grid 8x8=64) + Puffer */
#define DEBUG 1
#define BIGFLOAT 9999999999999999.9
#define CONFIG_FILE "game.conf"

#define MOUSEBUTTON_Left 1
#define MOUSEBUTTON_Right 2
#define MOUSEBUTTON_Middle 3
#define MOUSEBUTTON_Any 0

struct waypoint {
    int x;
    int y;
};

struct waypoint heroWaypoints[MAX_HEROES][MAX_WAYPOINTS];

void InitWaypointsHero(int hero) {
    for (int i=0; i<MAX_WAYPOINTS; i++) {
        heroWaypoints[hero][i].x = 0;
        heroWaypoints[hero][i].y = 0;
    }
}

void InitWaypoints() {
    for (int i=0; i<MAX_HEROES; i++) {
        InitWaypointsHero(i);
    }
}

int renderWidth;
int renderHeight;
double scale;
int engineStep;

double ToPointDistance(double x1,double y1, double x2, double y2);

/* --- Collision-Debug (PANOPTAI_DEBUGCOLLISION=<datei>): logged JEDE
 * blockierte AI-Bewegung (Held + Monster). CSV:
 * frame,art,id,map,x,y,zielX,zielY,versuchX,versuchY,
 * colDiag,colY,colX,stateVersuch,stateAktuell,distNode,
 * boxEcke00,boxEcke10,boxEcke01,boxEcke11 (Chunk-States der 4 Box-Ecken) --- */
static void CollDbg(const char *art, int id, int map,
                    double x, double y, double tx, double ty,
                    double nx, double ny, int cD, int cY, int cX,
                    int stVersuch, int stAktuell)
{
    FILE *f = Headless_CollisionLog();
    if (!f) return;
    int nd = -1;
    int n = MG_MapNearestNode(map, (int)(nx + 0.5), (int)(ny + 0.5));
    if (n >= 0) {
        int wx = 0, wy = 0;
        MG_MapNodeWorldPos(map, n, &wx, &wy);
        nd = (int)(ToPointDistance(nx, ny, (double)wx, (double)wy) + 0.5);
    }
    /* Chunk-States der 4 Ecken der 65x65-Box um die Versuchs-Position:
     * deckt ab, ob ein NICHT-READY-Nachbarchunk den Freeze verursacht. */
    int e00 = MG_ChunkStateAt(map, (int)(nx - 32), (int)(ny - 32));
    int e10 = MG_ChunkStateAt(map, (int)(nx + 32), (int)(ny - 32));
    int e01 = MG_ChunkStateAt(map, (int)(nx - 32), (int)(ny + 32));
    int e11 = MG_ChunkStateAt(map, (int)(nx + 32), (int)(ny + 32));
    fprintf(f, "%d,%s,%d,%d,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d\n",
            engineStep, art, id, map, x, y, tx, ty, nx, ny,
            cD, cY, cX, stVersuch, stAktuell, nd, e00, e10, e01, e11);
}

struct projectileClass {
    int valid;
    int map;
    int type;
    int state;
    int damage;                  /* Schaden des Schützen/Helden beim Spawn */
    double x;
    double y;
    double angle;
    double speed;
};

struct projectileClass projectiles[MAX_PROJECTILES];

#define CLASS_Knight 0
#define CLASS_Mage 1
#define CLASS_Archer 2

struct heroClass {
    int isHero;
    int class;
    int map;
    double x;                    /* DOUBLE: int-Positionen truncierten
                                     subpixel-Bewegung (sin(angle)*speed<1)
                                     JEDEN Frame auf 0 -> Held friert ein
                                     ("unsichtbare Hindernisse"). */
    //double xf;
    int xTarget;
    double y;
    //double yf;
    int yTarget;
    int angle;
    int mana;
    int manaMax;
    int health;
    int healthMax;
    int speed;
    int autopilot;
    int autopilotEnabled;
    int waypoint;
    int waypoints;
    int walking;
    double walkCycle;
    int attacking;
    double attackCycle;
    int skill;
    int skilling; // lol (more "use skill" ... but "walking" and "attacking" and yeah ... you get the point ...)
    double skillCycle;
    int skillSlots[4];
    char name[32];               /* Helden-Name (Helden-Ansicht) */
    int equip[EQUIP_SLOTS];      /* 14 Ausrüstungs-Slots (items.h); 11-13 = Flaschen */
    int potionState[3];
    int chests[CHEST_TIERS];      /* gesammelte, ungeöffnete Kisten pro Typ */
    int GameCleared;
    int GameLost;
    int GameCooldown;
    int autoNextMap;                 /* Option (Helden-Ansicht): Sieg -> nächste Map */
    int stuckFrames;                 /* FIX "Helden hängen": Frames ohne Positions-
                                      * änderung (wandernd) -> Rescue ab 90. */
    /* Graph-Pfad-Cache (FIX "Helden hängen auf Wegen"): Der Held folgt
     * dem Node-Graphen (Strassennetz) statt Geraden durch Gras. */
    int pathToNode;                  /* Ziel-Node des gecachten Pfads (-1: keiner) */
    int pathLen;
    int pathIdx;
    int pathFinal;                   /* 1 = End-Knoten erreicht -> exaktes Ziel */
    int pathNodes[MAX_GRAPH_PATH];
};

struct heroClass heroes[MAX_HEROES];

#define PROJECTILE_Arcane 0
#define PROJECTILE_Arrow 1

void ClearProjectiles(int projectil) {
    projectiles[projectil].valid = 0;
    projectiles[projectil].map = 0;
    projectiles[projectil].type = 0;
    projectiles[projectil].state = 0;
    projectiles[projectil].damage = 0;
    projectiles[projectil].x = 0;
    projectiles[projectil].y = 0;
    projectiles[projectil].angle = 0;
    projectiles[projectil].speed = 0;
}

void ClearHero(int hero) {
    heroes[hero].isHero = 0;
    heroes[hero].class = 0;
    heroes[hero].map = 0;
    heroes[hero].x = 0;
    heroes[hero].y = 0;
    heroes[hero].angle = 0;
    heroes[hero].mana = 1;
    heroes[hero].manaMax = 1;
    heroes[hero].health = 1;
    heroes[hero].healthMax = 1;
    heroes[hero].speed = 1;
    heroes[hero].autopilot = 0;
    heroes[hero].autopilotEnabled = 0;
    heroes[hero].waypoint = 0;
    heroes[hero].waypoints = 0;
    heroes[hero].walking = 0;
    heroes[hero].walkCycle = 0;
    heroes[hero].attacking = 0;
    heroes[hero].attackCycle = 0;
    heroes[hero].skill = 0;
    heroes[hero].skilling = 0;
    heroes[hero].skillCycle = 0;
    heroes[hero].skillSlots[0] = 0;
    heroes[hero].skillSlots[1] = 0;
    heroes[hero].skillSlots[2] = 0;
    heroes[hero].skillSlots[3] = 0;
    for (int e = 0; e < EQUIP_SLOTS; e++) heroes[hero].equip[e] = 0;
    for (int t = 0; t < CHEST_TIERS; t++) heroes[hero].chests[t] = 0;
    heroes[hero].name[0] = 0;
    heroes[hero].potionState[0] = 0;
    heroes[hero].potionState[1] = 0;
    heroes[hero].potionState[2] = 0;
    heroes[hero].GameCleared = 0;
    heroes[hero].GameLost = 0;
    heroes[hero].GameCooldown = 300;
    heroes[hero].autoNextMap = 0;
    heroes[hero].pathToNode = -1;
    heroes[hero].pathLen = 0;
    heroes[hero].pathIdx = 0;
    heroes[hero].pathFinal = 0;
    InitWaypointsHero(hero);
}

#include "maps.c"

int MapRenderDistance;

/* Mapgen-Optionen (Defaults; werden aus game.conf gelesen) */
int chunkSizeConf = 512;        /* Chunk-Kantenlänge in px (Potenz von 2) */
int genWorkersConf = 4;         /* Anzahl Generator-Worker-Threads */
int preGenConf = 1;             /* 1 = separater Pre-Gen-Thread */
int chunkMemoryMBConf = 0;      /* Chunk-Cache-Kontingent in MB; 0 = automatisch */
int chunkTimeoutMsConf = 0;     /* Chunk-Timeout in ms; 0 = aus */
int monsterIdleRange = 4000;    /* Monster außer dieser Distanz zum Helden: idle */
int chestCapConf = 10;          /* Max. ungeöffnete Kisten pro Held (0 = unbegrenzt) */

void DrawImageScaled(int ImageID, double x, double y, double w, double h) {
    DrawImage(ImageID,x*scale,y*scale,w*scale,h*scale);
}
void DrawImageRotatedScaled(int ImageID, double x, double y, double a, double s) {
    DrawImageRotated(ImageID,x*scale,y*scale,a,s*scale);
}
void DrawBox_(int x, int y, int w, int h, int c) {
    for (int y_=y;y_<(y+h);y_++) {
        for (int x_=x;x_<(x+w);x_++) Plot(x_,y_,c);
    }
}
void DrawBoxScaled(double x, double y, double w, double h, int c) {
    DrawBox_(x*scale,y*scale,w*scale,h*scale,c);
}
    

/* ---- Prozedurale Map-Darstellung (Chunk-Cache via mapgen) ----
 * Alte PNG-Kachel-Pipeline (InitMapCollision/LoadMapTile/DrawMap/
 * DrawOverlay mit bigmap*.png) ist ersetzt durch den Chunk-Cache. */
static MG_ChunkView s_mgViews[2048];
static int s_mgViewCount = 0;
static int s_mgCamX = 0, s_mgCamY = 0;

void DrawMapView(int map, int camX, int camY) {
    s_mgCamX = camX; s_mgCamY = camY;
    /* Margin-Reichweite voranfordern (Pre-Gen), exaktes Sichtfenster zeichnen */
    MG_RequestView(map, camX, camY, MapRenderDistance);
    s_mgViewCount = MG_CollectViews(map, camX, camY, 0, s_mgViews, 2048);
#ifdef MAPGEN_DEBUG
    if (engineStep % 60 == 0)
        fprintf(stderr, "[dbg] step=%d map=%d cam=(%d,%d) views=%d cache=%d gen=%lld cacheMB=%ld budgetMB=%ld\n",
                engineStep, map, (int)camX, (int)camY, s_mgViewCount,
                MG_CacheChunks(), MG_GeneratedCount(),
                MG_CacheBytes() / 1048576, MG_BudgetBytes() / 1048576);
#endif
    for (int i = 0; i < s_mgViewCount; i++) {
        int sx = s_mgViews[i].worldX - camX + 960;
        int sy = s_mgViews[i].worldY - camY + 540;
        DrawImageScaled(s_mgViews[i].texId, sx, sy, s_mgViews[i].size, s_mgViews[i].size);
    }
}

void DrawOverlayView(void) {
    for (int i = 0; i < s_mgViewCount; i++) {
        if (s_mgViews[i].ovTexId != 0) {
            int sx = s_mgViews[i].worldX - s_mgCamX + 960;
            int sy = s_mgViews[i].worldY - s_mgCamY + 540;
            DrawImageScaled(s_mgViews[i].ovTexId, sx, sy, s_mgViews[i].size, s_mgViews[i].size);
        }
    }
}

int HeroCanvas[MAX_HEROES];
int viewMode;                    /* 0=Vollbild 1=Raster 2=Helden */
int SelectedHero = 0;            /* Helden-Ansicht: markierter Held */
static int s_uiConsumed = 0;     /* Frame: hat ein UI-Widget geklickt? */
static char s_status[80] = "";   /* Status-Meldung (Helden-Ansicht) */
static int s_statusTimer = 0;
int ActiveHeroSlots[4];
int ActiveHero;
int g_mouseDX = -1, g_mouseDY = -1;   /* Maus in Design-Space (1920x1080), -1 = ausserhalb */

// Texture_IDs
int Texture_head;
int Texture_leftHand;
int Texture_rightHand;
int Texture_leftWing1;
int Texture_rightWing1;
int CanvasBG;
int HeroBG;
int VoidBG;
int Texture_Sword;
int Texture_Staff;
int Texture_Bow;
int Texture_Arrow;
int Texture_ArcArrow;
int TargetIcon;
int Texture_monsterHuman;
int AutopilotOnIcon;
int AutopilotOffIcon;
int BarTexture;
int LifeTexture;
int ManaTexture;
int ManagedModeIcon;
int FullscreenIcon;
int Font[256];
int Texture_Skill_BG;
int Texture_Skill_Q;
int Texture_Skill_W;
int Texture_Skill_E;
int Texture_Skill_R;
int Texture_Skill_Active;
int Texture_Skill_5;
int Texture_Skill_Circle;
int Texture_Skill_Spray;
int Texture_Skill_Shotgun;
int Texture_Skill_None;
int Texture_Potion_1;
int Texture_Potion_2;
int Texture_Potion_3;
int Texture_Potion_BG;
int Texture_Potion_None;
int Texture_Potion_Empty;
int Texture_Potion_Green[101];
int Texture_Potion_Red[101];
int Texture_Potion_Blue[101];
int GameClearTex;
int GameLostTex;

#define M_PIMALDAUMEN 3.14159265358979323846

double LookAt(double x, double y, double target_x, double target_y)
{
    double dx = target_x - x;
    double dy = target_y - y;

    double angle = atan2(dy, dx) * (180.0 / M_PIMALDAUMEN);
    
    angle += 90;

    if (angle < 0.0) angle += 360.0;

    return angle;
}

void rotate_point(double *x, double *y, double a) {
    a = fmod(a, 360.0);
    if (a < 0.0) a += 360.0;

    double rad = a * (M_PIMALDAUMEN / 180.0);

    double new_x = (*x) * cos(rad) - (*y) * sin(rad);
    double new_y = (*x) * sin(rad) + (*y) * cos(rad);

    *x = new_x;
    *y = new_y;
}

int IsInside(int xPos, int yPos, int x, int y, int w, int h) {
    if ( xPos > x ) {
        if ( xPos < x+w ) {
            if ( yPos > y ) {
                if ( yPos < y+h ) {
                    return 1;
                }
            }
        }
    }
    return 0;
}

double ToPointDistance(double x1,double y1, double x2, double y2) {
    double x = x2-x1;
    double y = y2-y1;
    double d = sqrt(x*x + y*y);
    return d;
}

int CheckToPointDistance(double x1,double y1, double x2, double y2, double distance) {
    double d = ToPointDistance(x1,y1,x2,y2);
    return (d < distance);
}

int NearestWaypoint(int hero) {
    double distance = (double)BIGFLOAT;
    int waypoint = -1;
    for (int i=0; i<heroes[hero].waypoints; i++) {
        double nextDistance = ToPointDistance(heroes[hero].x,heroes[hero].y,heroWaypoints[hero][i].x,heroWaypoints[hero][i].y);
        if (nextDistance < distance) {
            distance = nextDistance;
            waypoint = i;
        }
    }
    return waypoint;
}

int HeroHasTarget(int hero, int range) {
    return ( CheckToPointDistance(heroes[hero].x,heroes[hero].y,heroes[hero].xTarget,heroes[hero].yTarget,range) == 0 );
}

/* FIX "Helden hängen auf Wegen": Ziel eines Helden auf das Strassennetz
 * (Node-Graph) mappen. Vorher lief der Held GERADE auf (xTarget,yTarget)
 * zu; bei Monsterverfolgung/Klicks quer über unpassierbares Gras blieb er
 * dann an der Gras-Kante stehen (Deadlock Held/Monster). Jetzt folgt der
 * Held dem Node-Graphen: BFS-Pfad vom eigenen Node zum Ziel-Node, dann
 * Node-zu-Node (jede Kante ist ein 500px-Weg => immer passierbar). */
static void HeroGraphGoal(int hero, int *goalX, int *goalY) {
    *goalX = heroes[hero].xTarget;
    *goalY = heroes[hero].yTarget;
    int map = heroes[hero].map;
    if (map < 0 || map >= MG_TOTAL_MAPS) return;
    int targetNode = MG_MapNearestNode(map, heroes[hero].xTarget, heroes[hero].yTarget);
    if (targetNode < 0) return;
    if (targetNode != heroes[hero].pathToNode || heroes[hero].pathLen <= 0) {
        /* Neues Ziel: Pfad vom aktuellen (nächsten) Node des Helden neu bauen */
        int fromNode = MG_MapNearestNode(map, heroes[hero].x, heroes[hero].y);
        if (fromNode < 0) fromNode = targetNode;
        heroes[hero].pathToNode = targetNode;
        heroes[hero].pathLen = MG_MapNodePath(map, fromNode, targetNode, heroes[hero].pathNodes, MAX_GRAPH_PATH);
        heroes[hero].pathIdx = 0;
        heroes[hero].pathFinal = 0;
        if (heroes[hero].pathLen <= 0) {
            heroes[hero].pathToNode = -1;  /* kein Graph-Pfad: Geraden-Fallback wie bisher */
            return;
        }
    }
    /* Ankunft am aktuellen Pfad-Knoten? Dann nächsten wählen (Schwelle wie
     * CheckHeroAtWaypoint: speed*1.1, damit der Schritt ihn nie überschusst). */
    double band = (double)heroes[hero].speed * 1.1 + 1.0;
    while (heroes[hero].pathIdx < heroes[hero].pathLen - 1) {
        int wx = 0, wy = 0;
        MG_MapNodeWorldPos(map, heroes[hero].pathNodes[heroes[hero].pathIdx], &wx, &wy);
        if (ToPointDistance(heroes[hero].x, heroes[hero].y, (double)wx, (double)wy) <= band)
            heroes[hero].pathIdx++;
        else
            break;
    }
    if (heroes[hero].pathFinal == 0 && heroes[hero].pathIdx >= heroes[hero].pathLen - 1) {
        /* End-Knoten erreicht? -> exaktes Ziel ansteuern (Monster sitzt auf einem
         * Weg; die Annäherung vom Knoten aus läuft entlang dieser Weges-Spurene).
         * GELATCHT: sonst würde der Held am Knoten zwischen Knoten/Ziel oszillieren. */
        int wx = 0, wy = 0;
        MG_MapNodeWorldPos(map, heroes[hero].pathNodes[heroes[hero].pathLen - 1], &wx, &wy);
        if (ToPointDistance(heroes[hero].x, heroes[hero].y, (double)wx, (double)wy) <= band)
            heroes[hero].pathFinal = 1;
    }
    if (heroes[hero].pathFinal != 0) return;   /* Ziel = exakte xTarget/yTarget (Defaults) */
    int wx = 0, wy = 0;
    MG_MapNodeWorldPos(map, heroes[hero].pathNodes[heroes[hero].pathIdx], &wx, &wy);
    *goalX = wx;
    *goalY = wy;
}

/* Kollisions-Abfragen laufen jetzt über den Chunk-Cache (mapgen.c).
 * Weltkoordinaten: jede Map hat einen eigenen Ursprung (Origin);
 * outside all maps gilt als unpassierbar. */
int getMapCollision(int xPos,int yPos) {
    int mc = MG_MapCount();
    for (int m = 0; m < mc; m++) {
        int ox = MG_MapOriginX(m), oy = MG_MapOriginY(m);
        if (xPos >= ox && xPos < ox + MG_MapWidth(m) &&
            yPos >= oy && yPos < oy + MG_MapHeight(m))
            return MG_Collision(m, xPos, yPos);
    }
    return 1;
}

int getMapCollisionBox(int map,int x1,int y1,int x2, int y2) {
    return MG_CollisionBox(map, x1, y1, x2, y2);
}

int getMapCollisionBoxCenter(int map,int x,int y,int r) {
    return MG_CollisionBoxCenter(map, x, y, r);
}

void StartMap(int hero,int map);

void HeroDies(int hero) {
    // Hero lost Map
    //StartMap(hero,heroes[hero].map);
    if (heroes[hero].GameCleared == 0) heroes[hero].GameLost = 1;
}

void HeroGetsFlatDamage(int hero,int monster, double damage) {
    int map = heroes[hero].map;
    if (map > -1) {
        if (monster > -1) {
            if (monster < MAX_MONSTERS) {
                heroes[hero].health -= damage;
                if (heroes[hero].health < 1) {
                    HeroDies(hero);
                }
            }
        }
    }
}
    
void MonsterAttacksHero(int hero,int monster) {
    int map = heroes[hero].map;
    if (map > -1) {
        if (monster > -1) {
            if (monster < MAX_MONSTERS) {
                if (mapdata[map].monsterExist[monster] != 0) {
                    if (mapdata[map].monsterAlive[monster] != 0) {
                        if (mapdata[map].monsterAttackCycle[monster] == 0) {
                            HeroGetsFlatDamage(hero,monster,mapdata[map].monsterAttack[monster]);
                            mapdata[map].monsterAttackCycle[monster] = 1;
                        }
                    }
                }
            }
        }
    }
}

void MonsterAttackDemon(int map, int monster) {
    if (mapdata[map].monsterAttackCycle[monster] != 0) mapdata[map].monsterAttackCycle[monster]++;
    if (mapdata[map].monsterAttackCycle[monster] > 30) mapdata[map].monsterAttackCycle[monster]=0;
}

void MonsterDeamon(int map, int monster) {
    int hero = mapdata[map].hero;
    MonsterAttackDemon(map,monster);
    if (mapdata[map].monsterHealth[monster] < 1) {
        mapdata[map].monsterAlive[monster] = 0;
    }
    if (mapdata[map].monsterAlive[monster] != 0) {
        mapdata[map].monsterAngle[monster] = LookAt(mapdata[map].monsterX[monster],mapdata[map].monsterY[monster],heroes[hero].x,heroes[hero].y);
        if (CheckToPointDistance(mapdata[map].monsterX[monster],mapdata[map].monsterY[monster],heroes[hero].x,heroes[hero].y,1000) != 0) {
            if (CheckToPointDistance(mapdata[map].monsterX[monster],mapdata[map].monsterY[monster],heroes[hero].x,heroes[hero].y,20) != 0) {
                MonsterAttacksHero(hero,monster);
            } else {
                double nextX = mapdata[map].monsterX[monster];
                double nextY = mapdata[map].monsterY[monster];
                double speed = ToPointDistance(mapdata[map].monsterX[monster],mapdata[map].monsterY[monster],heroes[hero].x,heroes[hero].y);
                if (speed > MonsterSpeed(mapdata[map].monsterType[monster])) speed = MonsterSpeed(mapdata[map].monsterType[monster]);
                nextX += sin(mapdata[map].monsterAngle[monster] / (180.0 / M_PIMALDAUMEN)) * speed;
                nextY -= cos(mapdata[map].monsterAngle[monster] / (180.0 / M_PIMALDAUMEN)) * speed;
                /* Collision-Debug: wie bei HeroDeamon (Radius 0 = Einzelpixel). */
                int mD = getMapCollisionBoxCenter(map,nextX,nextY,0);
                int mY = 0, mX = 0;
                if (mD != 0) {
                    mY = getMapCollisionBoxCenter(map,mapdata[map].monsterX[monster],nextY,0);
                    if (mY != 0) mX = getMapCollisionBoxCenter(map,nextX,mapdata[map].monsterY[monster],0);
                }
                if (Headless_CollisionLog() != NULL && (mD != 0 || mY != 0 || mX != 0)) {
                    CollDbg("M", monster, map,
                            mapdata[map].monsterX[monster], mapdata[map].monsterY[monster],
                            heroes[hero].x, heroes[hero].y,
                            nextX, nextY, mD, mY, mX,
                            MG_ChunkStateAt(map, (int)(nextX + 0.5), (int)(nextY + 0.5)),
                            MG_ChunkStateAt(map, (int)(mapdata[map].monsterX[monster] + 0.5), (int)(mapdata[map].monsterY[monster] + 0.5)));
                }
                if (mD == 0) {
                    mapdata[map].monsterX[monster] = nextX;
                    mapdata[map].monsterY[monster] = nextY;
                } else if (mY == 0) {
                    mapdata[map].monsterY[monster] = nextY;
                } else if (mX == 0) {
                    mapdata[map].monsterX[monster] = nextX;
                }
            }
        }
    }
}

void MonstersDeamon(int map) {
    int hero = mapdata[map].hero;
    for (int i=0; i<MAX_MONSTERS; i++) {
        if (mapdata[map].monsterExist[i] != 0) {
            if (mapdata[map].monsterAlive[i] != 0) {
                /* Monster außer Reichweite: vollständig idle (kein
                 * Bewegen, keine Kollisions-/Ziel-Abfragen). */
                if (monsterIdleRange > 0 && hero >= 0 && hero < MAX_HEROES) {
                    double dx = (double)mapdata[map].monsterX[i] - heroes[hero].x;
                    double dy = (double)mapdata[map].monsterY[i] - heroes[hero].y;
                    if (dx*dx + dy*dy > (double)monsterIdleRange * (double)monsterIdleRange) continue;
                }
                MonsterDeamon(map,i);
            }
        }
    }
}

void MapDeamon(int map) {
    if (mapdata[map].hero != -1) {
        MonstersDeamon(map);
    }
}

int IsMonsterInside(int map, int monster, int x, int y, int size) {
    if (mapdata[map].monsterX[monster] < (x+size)) {
        if (mapdata[map].monsterX[monster] > (x-size)) {
            if (mapdata[map].monsterY[monster] < (y+size)) {
                if (mapdata[map].monsterY[monster] > (y-size)) {
                    return 1;
                }
            }
        }
    }
    return 0;
}

void MonsterGetsFlatDamage(int hero,int monster, double damage);

void MonsterGetsArcaneDamage(int hero,int monster, double damage) {
    MonsterGetsFlatDamage(hero,monster,damage);
}

void MonsterGetsPiercingDamage(int hero,int monster, double damage) {
    MonsterGetsFlatDamage(hero,monster,damage);
}

void ProjectileDeamon(int projectil) {
    if (projectiles[projectil].valid != 0) {
        int map = projectiles[projectil].map;
        int hero = mapdata[map].hero;
        if (projectiles[projectil].type == PROJECTILE_Arcane) {
            projectiles[projectil].x += sin(projectiles[projectil].angle / (180.0 / M_PIMALDAUMEN)) * projectiles[projectil].speed;
            projectiles[projectil].y -= cos(projectiles[projectil].angle / (180.0 / M_PIMALDAUMEN)) * projectiles[projectil].speed;
            for (int monster=0; monster<MAX_MONSTERS; monster++) {
                if (projectiles[projectil].valid != 0) {
                    if (mapdata[map].monsterExist[monster]) {
                        if (mapdata[map].monsterAlive[monster]) {
                            if (IsMonsterInside(map,monster,projectiles[projectil].x,projectiles[projectil].y,32) != 0) {
                                MonsterGetsArcaneDamage(hero,monster,projectiles[projectil].damage);
                                projectiles[projectil].valid = 0;
                            }
                        }
                    }
                }
            }
            if (getMapCollision(projectiles[projectil].x,projectiles[projectil].y) != 0) projectiles[projectil].valid = 0;
        }
        if (projectiles[projectil].type == PROJECTILE_Arrow) {
            projectiles[projectil].x += sin(projectiles[projectil].angle / (180.0 / M_PIMALDAUMEN)) * projectiles[projectil].speed;
            projectiles[projectil].y -= cos(projectiles[projectil].angle / (180.0 / M_PIMALDAUMEN)) * projectiles[projectil].speed;
            for (int monster=0; monster<MAX_MONSTERS; monster++) {
                if (projectiles[projectil].valid != 0) {
                    if (mapdata[map].monsterExist[monster]) {
                        if (mapdata[map].monsterAlive[monster]) {
                            if (IsMonsterInside(map,monster,projectiles[projectil].x,projectiles[projectil].y,32) != 0) {
                                MonsterGetsPiercingDamage(hero,monster,projectiles[projectil].damage);
                                projectiles[projectil].valid = 0;
                            }
                        }
                    }
                }
            }
            if (getMapCollision(projectiles[projectil].x,projectiles[projectil].y) != 0) projectiles[projectil].valid = 0;
        }
    }
                
}

int CheckHeroAtWaypoint(int hero,int waypoint) {
    return CheckToPointDistance(heroes[hero].x,heroes[hero].y,heroWaypoints[hero][waypoint].x,heroWaypoints[hero][waypoint].y,(double)heroes[hero].speed*1.1);
}

double HeroMonsterDistance(int hero, int monster) {
    int map = heroes[hero].map;
    if (map > -1) {
        if (monster > -1) {
            if (monster < MAX_MONSTERS) {
                return ToPointDistance(heroes[hero].x,heroes[hero].y,mapdata[map].monsterX[monster],mapdata[map].monsterY[monster]);
            }
        }
    }
    return BIGFLOAT;
}

int HeroNearestMonster(int hero) {
    double distance = (double)BIGFLOAT;
    int monster = -1;
    int map = heroes[hero].map;
    if (map > -1) {
        for (int i=0; i<MAX_MONSTERS; i++) {
            if (mapdata[map].monsterExist[i] != 0) {
                if (mapdata[map].monsterAlive[i] != 0) {
                    double nextDistance = HeroMonsterDistance(hero,i);
                    if (nextDistance < distance) {
                        distance = nextDistance;
                        monster = i;
                    }
                }
            }
        }
    }
    return monster;
}

double HeroNearestMonsterDistance(int hero) {
    int monster = HeroNearestMonster(hero);
    return HeroMonsterDistance(hero,monster);
}

int IsAnyMonsterNearHero(int hero, double distance) {
    return (HeroNearestMonsterDistance(hero) < distance);
}

int IsMonsterNearHero(int hero, int monster, double distance) {
    return (HeroMonsterDistance(hero,monster) < distance);
}

void FillPotions(int hero);

void MonsterDies(int hero,int monster) {
    int map = heroes[hero].map;
    if (map > -1) {
        if (monster > -1) {
            if (monster < MAX_MONSTERS) {
                mapdata[map].monsterHealth[monster] = 0;
                mapdata[map].monsterAlive[monster] = 0;
                FillPotions(hero);
                /* Kisten-Drop: pro Typ unabhängig würfeln; Cap pro Held
                 * (chestCap) -> bei erreichtem Maximum wird verworfen. */
                ChestsRollKill(heroes[hero].chests, chestCapConf);
                if (mapdata[map].monsterBoss[monster] != 0) {
                    // Hero wins Map
                    //StartMap(hero,heroes[hero].map);
                    heroes[hero].GameCleared = 1;
                    heroes[hero].GameLost = 0;
                }
            }
        }
    }
}

void MonsterGetsFlatDamage(int hero,int monster, double damage) {
    int map = heroes[hero].map;
    if (map > -1) {
        if (monster > -1) {
            if (monster < MAX_MONSTERS) {
                mapdata[map].monsterHealth[monster] -= damage;
                if (mapdata[map].monsterHealth[monster] < 1) {
                    MonsterDies(hero,monster);
                }
            }
        }
    }
}

void SpawnProjectile(int map,double x,double y, double angle, int type, double speed) {
    for (int i=0; i<MAX_PROJECTILES; i++) {
        if (projectiles[i].valid == 0) {
            projectiles[i].valid = 1;
            projectiles[i].type = type;
            projectiles[i].map = map;
            projectiles[i].x = x;
            projectiles[i].y = y;
            projectiles[i].angle = angle;
            projectiles[i].speed = speed;
            {   /* Schaden = Angriffskraft des Helden der Map (Waffe ab -> 0) */
                int srcHero = (map >= 0 && map < MAX_MAPS) ? mapdata[map].hero : -1;
                projectiles[i].damage = (srcHero >= 0 && srcHero < MAX_HEROES && heroes[srcHero].isHero)
                                       ? HeroAttackPower(heroes[srcHero].equip) : 0;
            }
            return;
        }
    }
}

void KnightAttacksPoint(int hero,int x,int y) {
    int valid = 1;
    int map = heroes[hero].map;
    for (int monster=0; monster<MAX_MONSTERS; monster++) {
        if (valid != 0) {
            if (mapdata[map].monsterExist[monster]) {
                if (mapdata[map].monsterAlive[monster]) {
                    if (IsMonsterInside(map,monster,x,y,32) != 0) {
                        if (IsMonsterNearHero(hero,monster,100) != 0) {
                            MonsterGetsFlatDamage(hero,monster,HeroAttackPower(heroes[hero].equip));
                            valid = 0;
                        }
                    }
                }
            }
        }
    }
    heroes[hero].attackCycle = 0;
    heroes[hero].attacking = 1;
    heroes[hero].walking = 0;
    heroes[hero].skilling = 0;
}

void KnightAttacksMonster(int hero,int monster) {
    MonsterGetsFlatDamage(hero,monster,HeroAttackPower(heroes[hero].equip));
    heroes[hero].attackCycle = 0;
    heroes[hero].attacking = 1;
    heroes[hero].walking = 0;
    heroes[hero].skilling = 0;
}

void MageAttacksPoint(int hero,int x,int y) {
    if (heroes[hero].mana >= 1) {
        SpawnProjectile(heroes[hero].map,heroes[hero].x,heroes[hero].y,LookAt(heroes[hero].x,heroes[hero].y,x,y),PROJECTILE_Arcane,10);
        heroes[hero].mana -= 1;
        heroes[hero].attackCycle = 0;
        heroes[hero].attacking = 1;
        heroes[hero].walking = 0;
        heroes[hero].skilling = 0;
    }
}

void MageAttacksMonster(int hero,int monster) {
    if (heroes[hero].mana >= 1) {
        SpawnProjectile(heroes[hero].map,heroes[hero].x,heroes[hero].y,LookAt(heroes[hero].x,heroes[hero].y,mapdata[heroes[hero].map].monsterX[monster],mapdata[heroes[hero].map].monsterY[monster]),PROJECTILE_Arcane,10);
        heroes[hero].mana -= 1;
        heroes[hero].attackCycle = 0;
        heroes[hero].attacking = 1;
        heroes[hero].walking = 0;
        heroes[hero].skilling = 0;
    }
}

void ArcherAttacksPoint(int hero,int x,int y) {
    SpawnProjectile(heroes[hero].map,heroes[hero].x,heroes[hero].y,LookAt(heroes[hero].x,heroes[hero].y,x,y),PROJECTILE_Arrow,20);
    heroes[hero].attackCycle = 0;
    heroes[hero].attacking = 1;
    heroes[hero].walking = 0;
    heroes[hero].skilling = 0;
}

void ArcherAttacksMonster(int hero,int monster) {
    SpawnProjectile(heroes[hero].map,heroes[hero].x,heroes[hero].y,LookAt(heroes[hero].x,heroes[hero].y,mapdata[heroes[hero].map].monsterX[monster],mapdata[heroes[hero].map].monsterY[monster]),PROJECTILE_Arrow,20);
    heroes[hero].attackCycle = 0;
    heroes[hero].attacking = 1;
    heroes[hero].walking = 0;
    heroes[hero].skilling = 0;
}
    
void HeroAttacksPoint(int hero,int x,int y) {
    if (heroes[hero].map > -1) {
        if (heroes[hero].health > 0) {
            if (heroes[hero].attacking == 0) {
                if (heroes[hero].skilling == 0) {
                    heroes[hero].angle = LookAt(heroes[hero].x,heroes[hero].y,x,y);
                    if (heroes[hero].class == CLASS_Knight) KnightAttacksPoint(hero,x,y);
                    if (heroes[hero].class == CLASS_Mage)   MageAttacksPoint(hero,x,y);
                    if (heroes[hero].class == CLASS_Archer) ArcherAttacksPoint(hero,x,y);
                }
            }
        }
    }
}
    
void HeroAttacksMonster(int hero,int monster) {
    if (heroes[hero].map > -1) {
        if (heroes[hero].health > 0) {
            if (heroes[hero].attacking == 0) {
                if (heroes[hero].skilling == 0) {
                    heroes[hero].angle = LookAt(heroes[hero].x,heroes[hero].y,mapdata[heroes[hero].map].monsterX[monster],mapdata[heroes[hero].map].monsterY[monster]);
                    if (heroes[hero].class == CLASS_Knight) KnightAttacksMonster(hero,monster);
                    if (heroes[hero].class == CLASS_Mage)   MageAttacksMonster(hero,monster);
                    if (heroes[hero].class == CLASS_Archer) ArcherAttacksMonster(hero,monster);
                }
            }
        }
    }
}

void HeroAttackDemon(int hero) {
    heroes[hero].attackCycle++;
    if (heroes[hero].class == CLASS_Knight) {
        if (heroes[hero].attackCycle >= 12) {
            heroes[hero].attackCycle = 0;
            heroes[hero].attacking = 0;
        }
    }
    if (heroes[hero].class == CLASS_Mage) {
        if (heroes[hero].attackCycle >= 30) {
            heroes[hero].attackCycle = 0;
            heroes[hero].attacking = 0;
        }
    }
    if (heroes[hero].class == CLASS_Archer) {
        if (heroes[hero].attackCycle >= 30) {
            heroes[hero].attackCycle = 0;
            heroes[hero].attacking = 0;
        }
    }
}

#define SKILL_nil 0
#define SKILL_Archer_Penta 1
#define SKILL_Archer_Circle 2
#define SKILL_Archer_Spray 3
#define SKILL_Archer_Shotgun 4
#define SKILL_Mage_Penta 5
#define SKILL_Mage_Circle 6
#define SKILL_Mage_Spray 7
#define SKILL_Mage_Shotgun 8

int SkillManaCost(int skill) {
    if (skill == SKILL_Archer_Penta) return 10;
    if (skill == SKILL_Archer_Circle) return 50;
    if (skill == SKILL_Archer_Spray) return 2;
    if (skill == SKILL_Archer_Shotgun) return 100;
    if (skill == SKILL_Mage_Penta) return 10;
    if (skill == SKILL_Mage_Circle) return 50;
    if (skill == SKILL_Mage_Spray) return 2;
    if (skill == SKILL_Mage_Shotgun) return 100;
    return 0;
}

int SkillTime(int skill) {
    if (skill == SKILL_Archer_Penta) return 30;
    if (skill == SKILL_Archer_Circle) return 60;
    if (skill == SKILL_Archer_Spray) return 1;
    if (skill == SKILL_Archer_Shotgun) return 60;
    if (skill == SKILL_Mage_Penta) return 30;
    if (skill == SKILL_Mage_Circle) return 60;
    if (skill == SKILL_Mage_Spray) return 1;
    if (skill == SKILL_Mage_Shotgun) return 60;
    return 0;
}

void HeroUseSkill(int hero,int skill) {
    if (skill != 0) {
        if (heroes[hero].attacking == 0) {
            if (heroes[hero].skilling == 0) {
                if (heroes[hero].health > 0) {
                    if (heroes[hero].mana >= SkillManaCost(skill)) {
                        heroes[hero].walking = 0;
                        heroes[hero].walkCycle = 0;
                        heroes[hero].skill = skill;
                        heroes[hero].skilling = 1;
                        heroes[hero].skillCycle = 0;
                        heroes[hero].mana -= SkillManaCost(skill);
                    }
                }
            }
        }
    }
}

void HeroSkillDemon(int hero) {
    if (heroes[hero].health > 0) {
        if (heroes[hero].skilling == 1) {
            if (heroes[hero].skill == SKILL_Archer_Penta) {
                if (heroes[hero].skillCycle == 0) {
                    for (int i=-20; i<=20; i+=10) SpawnProjectile(heroes[hero].map,heroes[hero].x,heroes[hero].y,heroes[hero].angle+i,PROJECTILE_Arrow,20);
                }
            }
            if (heroes[hero].skill == SKILL_Archer_Circle) {
                if (heroes[hero].skillCycle == 0) {
                    for (int i=0; i<=350; i+=10) SpawnProjectile(heroes[hero].map,heroes[hero].x,heroes[hero].y,heroes[hero].angle+i,PROJECTILE_Arrow,20);
                }
            }
            if (heroes[hero].skill == SKILL_Archer_Spray) {
                if (heroes[hero].skillCycle == 0) {
                    SpawnProjectile(heroes[hero].map,heroes[hero].x,heroes[hero].y,heroes[hero].angle+((rand()%20)-10),PROJECTILE_Arrow,20);
                }
            }
            if (heroes[hero].skill == SKILL_Archer_Shotgun) {
                if (heroes[hero].skillCycle == 0) {
                    for (int i=-24; i<=24; i+=1) SpawnProjectile(heroes[hero].map,heroes[hero].x,heroes[hero].y,heroes[hero].angle+i,PROJECTILE_Arrow,20);
                }
            }
            if (heroes[hero].skill == SKILL_Mage_Penta) {
                if (heroes[hero].skillCycle == 0) {
                    for (int i=-20; i<=20; i+=10) SpawnProjectile(heroes[hero].map,heroes[hero].x,heroes[hero].y,heroes[hero].angle+i,PROJECTILE_Arcane,10);
                }
            }
            if (heroes[hero].skill == SKILL_Mage_Circle) {
                if (heroes[hero].skillCycle == 0) {
                    for (int i=0; i<=350; i+=10) SpawnProjectile(heroes[hero].map,heroes[hero].x,heroes[hero].y,heroes[hero].angle+i,PROJECTILE_Arcane,10);
                }
            }
            if (heroes[hero].skill == SKILL_Mage_Spray) {
                    SpawnProjectile(heroes[hero].map,heroes[hero].x,heroes[hero].y,heroes[hero].angle+((rand()%20)-10),PROJECTILE_Arcane,10);
                if (heroes[hero].skillCycle == 0) {
                }
            }
            if (heroes[hero].skill == SKILL_Mage_Shotgun) {
                if (heroes[hero].skillCycle == 0) {
                    for (int i=-24; i<=24; i+=1) SpawnProjectile(heroes[hero].map,heroes[hero].x,heroes[hero].y,heroes[hero].angle+i,PROJECTILE_Arcane,10);
                }
            }
            heroes[hero].skillCycle++;
            if (heroes[hero].skillCycle >= SkillTime(heroes[hero].skill)) {
                heroes[hero].skill = 0;
                heroes[hero].skilling = 0;
                heroes[hero].skillCycle = 0;
            }
        }
    }
}

#define POTION_nil 0
#define POTION_Health 1
#define POTION_Mana 2

void FillPotions(int hero) {
    if (heroes[hero].health > 0) {
        for (int i=0; i<3; i++) {
            if (heroes[hero].equip[EQ_BOTTLE1 + i] == POTION_Health) heroes[hero].potionState[i] += 10;
            if (heroes[hero].equip[EQ_BOTTLE1 + i] == POTION_Mana) heroes[hero].potionState[i] += 10;
            if (heroes[hero].potionState[i] > 100) heroes[hero].potionState[i] = 100;
        }
    }
}

void HeroUsePotion(int hero,int potion) {
    if (heroes[hero].health > 0) {
        if (heroes[hero].equip[EQ_BOTTLE1 + potion] == POTION_Health) {
            if (heroes[hero].potionState[potion] >= 10) {
                heroes[hero].potionState[potion] -= 10;
                heroes[hero].health += 500;
                if (heroes[hero].health > heroes[hero].healthMax) heroes[hero].health = heroes[hero].healthMax;
            }
        }
        if (heroes[hero].equip[EQ_BOTTLE1 + potion] == POTION_Mana) {
            if (heroes[hero].potionState[potion] >= 10) {
                heroes[hero].potionState[potion] -= 10;
                heroes[hero].mana += 50;
                if (heroes[hero].mana > heroes[hero].manaMax) heroes[hero].mana = heroes[hero].manaMax;
            }
        }
    }
}

void HeroPotionUseDemon(int hero) {
    if ( heroes[hero].autopilotEnabled != 0) {
        if (heroes[hero].health > 0) {
            for (int i=0; i<3; i++) {
                if (heroes[hero].equip[EQ_BOTTLE1 + i] == POTION_Health) {
                    if (heroes[hero].health*2 < heroes[hero].healthMax) HeroUsePotion(hero,i);
                }
                if (heroes[hero].equip[EQ_BOTTLE1 + i] == POTION_Mana) {
                    if (heroes[hero].mana*2 < heroes[hero].manaMax) HeroUsePotion(hero,i);
                }
            }
        }
    }
}

void HeroDeamon(int hero) {
    int attackDistance;
    if (heroes[hero].isHero!=0) {
        
        if ( heroes[hero].health > 0) {
        
            HeroAttackDemon(hero);
            HeroSkillDemon(hero);
            
            if ( heroes[hero].attacking == 0) {
                
                if ( heroes[hero].autopilot != 0) {
                    if ( heroes[hero].waypoint < heroes[hero].waypoints) {
                        if (CheckHeroAtWaypoint(hero,heroes[hero].waypoint) == 1) {
                            if ( heroes[hero].waypoint < heroes[hero].waypoints-1) {
                                heroes[hero].waypoint++;
                            } else {
                                heroes[hero].autopilot = 0;
                            }
                        }
                    }
                }
                if ( heroes[hero].autopilot != 0) {
                    heroes[hero].xTarget = heroWaypoints[hero][heroes[hero].waypoint].x;
                    heroes[hero].yTarget = heroWaypoints[hero][heroes[hero].waypoint].y;
                }
                
                heroes[hero].walking = HeroHasTarget(hero,10);
                
                if ( heroes[hero].autopilotEnabled != 0) {
                    if (IsAnyMonsterNearHero(hero,500) != 0) {
                        int monster = HeroNearestMonster(hero);
                        if (monster > -1) {
                            heroes[hero].xTarget = mapdata[heroes[hero].map].monsterX[monster];
                            heroes[hero].yTarget = mapdata[heroes[hero].map].monsterY[monster];
                            heroes[hero].angle = LookAt(heroes[hero].x,heroes[hero].y,heroes[hero].xTarget,heroes[hero].yTarget);
                            heroes[hero].walking = 1;
                        }
                    }
                }
                
                if ( heroes[hero].autopilotEnabled != 0) {
                    attackDistance = 20;
                    if (heroes[hero].class == CLASS_Knight) attackDistance = 20;
                    if (heroes[hero].class == CLASS_Mage) attackDistance = 500;
                    if (heroes[hero].class == CLASS_Archer) attackDistance = 500;
                    if (IsAnyMonsterNearHero(hero,attackDistance) != 0) {
                        int monster = HeroNearestMonster(hero);
                        if (monster > -1) {
                            heroes[hero].xTarget = mapdata[heroes[hero].map].monsterX[monster];
                            heroes[hero].yTarget = mapdata[heroes[hero].map].monsterY[monster];
                            heroes[hero].angle = LookAt(heroes[hero].x,heroes[hero].y,heroes[hero].xTarget,heroes[hero].yTarget);
                            heroes[hero].walking = 0;
                            HeroAttacksMonster(hero,monster);
                        }
                    }
                }
                
                if (heroes[hero].walking!=0) {
                    /* FIX "Helden hängen auf Wegen": Ziel auf das Strassen-
                     * netz (Node-Graph) legen; der Held folgt Wegen (Node-zu-
                     * Node) statt gerade durch unpassierbares Gras zu laufen. */
                    double preXDbg = heroes[hero].x, preYDbg = heroes[hero].y;
                    int goalX = heroes[hero].xTarget;
                    int goalY = heroes[hero].yTarget;
                    HeroGraphGoal(hero, &goalX, &goalY);
                    heroes[hero].angle = LookAt(heroes[hero].x,heroes[hero].y,goalX,goalY);
                    double nextX = heroes[hero].x;
                    double nextY = heroes[hero].y;
                    double speed = ToPointDistance(heroes[hero].x,heroes[hero].y,(double)goalX,(double)goalY);
                    if (speed > heroes[hero].speed) speed = heroes[hero].speed;
                    nextX += sin(heroes[hero].angle / (180.0 / M_PIMALDAUMEN)) * speed;
                    nextY -= cos(heroes[hero].angle / (180.0 / M_PIMALDAUMEN)) * speed;
                    /* Collision-Debug: jede blockierte Achse loggen (nur wenn
                     * PANOPTAI_DEBUGCOLLISION gesetzt; Verhalten unverändert). */
                    int cD = getMapCollisionBoxCenter(heroes[hero].map,nextX,nextY,32);
                    int cY = 0, cX = 0;
                    if (cD != 0) {
                        cY = getMapCollisionBoxCenter(heroes[hero].map,heroes[hero].x,nextY,32);
                        /* FIX: cX IMMER prüfen (nicht nur wenn cY!=0): bei
                         * achsalignierter Bewegung (Ziel exakt gleiche Zeile/
                         * Spalte, z.B. angle=90) ist der check der anderen
                         * Achse trivial = eigene Position = immer passierbar;
                         * der alte else-if-Zweig wählte dann den No-Op-Schritt
                         * (y=nextY=y bzw. x=nextX=x) -> PERMANENTER FREEZE. */
                        cX = getMapCollisionBoxCenter(heroes[hero].map,nextX,heroes[hero].y,32);
                    }
                    if (Headless_CollisionLog() != NULL && (cD != 0 || cY != 0 || cX != 0)) {
                        CollDbg("H", hero, heroes[hero].map,
                                heroes[hero].x, heroes[hero].y,
                                heroes[hero].xTarget, heroes[hero].yTarget,
                                nextX, nextY, cD, cY, cX,
                                MG_ChunkStateAt(heroes[hero].map, (int)(nextX + 0.5), (int)(nextY + 0.5)),
                                MG_ChunkStateAt(heroes[hero].map, (int)(heroes[hero].x + 0.5), (int)(heroes[hero].y + 0.5)));
                    }
                    if (cD == 0) {
                        heroes[hero].x = nextX;
                        heroes[hero].y = nextY;
                    } else {
                        /* FIX "Helden hängen": Achs-Slide nur ausführen, wenn er
                         * die Position WIRKLICH ändert. Bei achsalignierter
                         * Bewegung (Ziel exakt gleiche Zeile/Spalte) ist der
                         * Check der anderen Achse trivial passierbar (eigene
                         * Position) — der alte else-if wählte dann den No-Op-
                         * Schritt (y=nextY=y / x=nextX=x) => Freeze. */
                        int okY = (cY == 0) && (nextY != heroes[hero].y);
                        int okX = (cX == 0) && (nextX != heroes[hero].x);
                        if (okY) {
                            heroes[hero].y = nextY;
                        } else if (okX) {
                            heroes[hero].x = nextX;
                        }
                        /* else: wirklich blockiert -> stuckFrames zählt hoch */
                    }
                    if (Headless_CollisionLog() != NULL) {
                        /* MOV-Zeile: Pre/Post-Position + Ziel + GameState (Diagnose). */
                        FILE *mf = Headless_CollisionLog();
                        fprintf(mf, "%d,MOV,%d,%d,%.4f,%.4f,%.4f,%.4f,%d,%d,%.4f,%d,%d,%d,%d,%d,%d,%d,%d,%d\n",
                                engineStep, hero, heroes[hero].map,
                                preXDbg, preYDbg, heroes[hero].x, heroes[hero].y,
                                goalX, goalY, speed, heroes[hero].angle,
                                heroes[hero].health, heroes[hero].GameCleared,
                                heroes[hero].GameLost, heroes[hero].GameCooldown,
                                heroes[hero].waypoint, heroes[hero].autopilot,
                                heroes[hero].autopilotEnabled, heroes[hero].walking);
                    }
                    /* FIX "Helden hängen" (Rescue): wandernder Held bewegt sich
                     * seit 90 Frames nicht (eingeklemmt: Gras-Kante, Wand-Ecke,
                     * Ziel quer durch unpassierbares Gras) -> auf den nächsten
                     * Graph-Knoten snapen. Knoten liegen auf Wegen => passierbar;
                     * danach folgt der Held wieder dem Strassennetz. */
                    if (heroes[hero].x == preXDbg && heroes[hero].y == preYDbg) {
                        heroes[hero].stuckFrames++;
                    } else {
                        heroes[hero].stuckFrames = 0;
                    }
                    if (heroes[hero].stuckFrames >= 90) {
                        int rnode = MG_MapNearestNode(heroes[hero].map, heroes[hero].x, heroes[hero].y);
                        heroes[hero].stuckFrames = 0;
                        if (rnode >= 0) {
                            int wx = 0, wy = 0;
                            MG_MapNodeWorldPos(heroes[hero].map, rnode, &wx, &wy);
                            heroes[hero].x = (double)wx;
                            heroes[hero].y = (double)wy;
                            heroes[hero].pathToNode = -1;  /* Pfad neu bauen */
                            FILE *rf = Headless_CollisionLog();
                            if (rf != NULL)
                                fprintf(rf, "%d,RESCUE,%d,%d,%.4f,%.4f,node=%d,wx=%d,wy=%d\n",
                                        engineStep, hero, heroes[hero].map,
                                        preXDbg, preYDbg, rnode, wx, wy);
                        }
                    }
                }
                
                HeroPotionUseDemon(hero);
                
                if (heroes[hero].walking!=0) {
                    heroes[hero].walkCycle++;
                } else {
                    heroes[hero].walkCycle=0;
                }
                
                if (heroes[hero].mana < heroes[hero].manaMax) {
                    if (engineStep%30 == 0) {
                        heroes[hero].mana++;
                    }
                }
                
            }
        }
    }
}

void DisableAutopilot(int hero) {
    heroes[hero].autopilot = 0;
    heroes[hero].autopilotEnabled = 0;
    heroes[hero].xTarget = heroes[hero].x;
    heroes[hero].yTarget = heroes[hero].y;
}

void EnableAutopilot(int hero) {
    heroes[hero].autopilot = 1;
    heroes[hero].autopilotEnabled = 1;
    heroes[hero].waypoint = NearestWaypoint(hero);
}

void DrawMonster(int monster, int map) {
    if (mapdata[map].monsterExist[monster] != 0) {
        if (mapdata[map].monsterAlive[monster] != 0) {
            if (mapdata[map].monsterType[monster] == MONSTER_HUMAN) {
                DrawImageRotatedScaled(Texture_monsterHuman,960+mapdata[map].monsterX[monster]-heroes[mapdata[map].hero].x,540+mapdata[map].monsterY[monster]-heroes[mapdata[map].hero].y,0,0.5f);
            }
            double life = mapdata[map].monsterHealth[monster];
            life /= (double)mapdata[map].monsterHealthMax[monster];
            if (mapdata[map].monsterBoss[monster] != 0) {
                DrawImageScaled(BarTexture,810+mapdata[map].monsterX[monster]-heroes[mapdata[map].hero].x,400+mapdata[map].monsterY[monster]-heroes[mapdata[map].hero].y,300,50);
                DrawImageScaled(LifeTexture,811+mapdata[map].monsterX[monster]-heroes[mapdata[map].hero].x,401+mapdata[map].monsterY[monster]-heroes[mapdata[map].hero].y,(double)298*life,48);
            } else {
                DrawImageScaled(BarTexture,920+mapdata[map].monsterX[monster]-heroes[mapdata[map].hero].x,480+mapdata[map].monsterY[monster]-heroes[mapdata[map].hero].y,80,15);
                DrawImageScaled(LifeTexture,921+mapdata[map].monsterX[monster]-heroes[mapdata[map].hero].x,481+mapdata[map].monsterY[monster]-heroes[mapdata[map].hero].y,(double)78*life,13);
            }
    
        }
    }
}

void DrawProjectiles(int map) {
    int hero = mapdata[map].hero;
    for (int i=0; i<MAX_PROJECTILES; i++) {
        if (projectiles[i].valid != 0) {
            if (projectiles[i].map == map) {
                if (projectiles[i].type == PROJECTILE_Arrow) DrawImageRotatedScaled(Texture_Arrow,960+projectiles[i].x-heroes[hero].x,540+projectiles[i].y-heroes[hero].y,projectiles[i].angle,0.5f);
                if (projectiles[i].type == PROJECTILE_Arcane) DrawImageRotatedScaled(Texture_ArcArrow,960+projectiles[i].x-heroes[hero].x,540+projectiles[i].y-heroes[hero].y,projectiles[i].angle,0.5f);
            }
        }
    }
}

void DrawMonsters(int map) {
    for (int i=0; i<MAX_MONSTERS; i++) {
        if (mapdata[map].monsterExist[i] != 0) {
            DrawMonster(i,map);
        }
    }
}

void DrawValueFromValue(double x,double y,double scale,int value, int maxValue) {
    if (value < 0) value = 0;
    if (value > 1000000000) maxValue = 1000000000;
    if (maxValue < 0) value = 0;
    if (maxValue > 1000000000) maxValue = 1000000000;
    DrawImageScaled(Font[47],x,y,scale/2,scale);
    double xpos = 0;
    int v;
    if (value == 0) DrawImageScaled(Font['0'],x-scale/2,y,scale/2,scale);
    while (value != 0) {
        v = value%10;
        value /= 10;
        v+=48;
        xpos -= scale/2;
        DrawImageScaled(Font[v],x+xpos,y,scale/2,scale);
    }
    xpos = 0;
    value = 1000000000;
    int digits = 0;
    while (value >= 10) {
        value /= 10;
        v = maxValue / value;
        maxValue %= value;
        if (v > 0) digits = 1;
        if (digits != 0) {
            v+=48;
            xpos += scale/2;
            DrawImageScaled(Font[v],x+xpos,y,scale/2,scale);
        }
    }
}

int SkillTexture(int skill) {
    if (skill == SKILL_Archer_Penta) return Texture_Skill_5;
    if (skill == SKILL_Archer_Circle) return Texture_Skill_Circle;
    if (skill == SKILL_Archer_Spray) return Texture_Skill_Spray;
    if (skill == SKILL_Archer_Shotgun) return Texture_Skill_Shotgun;
    if (skill == SKILL_Mage_Penta) return Texture_Skill_5;
    if (skill == SKILL_Mage_Circle) return Texture_Skill_Circle;
    if (skill == SKILL_Mage_Spray) return Texture_Skill_Spray;
    if (skill == SKILL_Mage_Shotgun) return Texture_Skill_Shotgun;
    return Texture_Skill_None;
}

int PotionTexture(int potion,int state) {
    if (state >= 0) {
        if (state <= 100 ) {
            if (potion == POTION_Health) return Texture_Potion_Red[state];
            if (potion == POTION_Mana) return Texture_Potion_Blue[state];
        }
    }
    return Texture_Potion_None;
}

void DrawHeroGUI(int hero) {
    int pos_x1;
    int pos_x2;
    int pos_x3;
    int pos_x4;
    int pox_y;
    int size;
        
    if (heroes[hero].autopilotEnabled != 0) {
        DrawImageScaled(AutopilotOnIcon,1820,20,80,80);
    } else {
        DrawImageScaled(AutopilotOffIcon,1820,20,80,80);
    }
    
    if (viewMode == 0) {
        DrawImageScaled(ManagedModeIcon,1720,20,80,80);
    }
    
    if (viewMode == 0) {
        pos_x1 = 770;
        pos_x2 = 870;
        pos_x3 = 970;
        pos_x4 = 1070;
        pox_y = 980;
        size = 80;
    } else {
        pos_x1 = 580;
        pos_x2 = 780;
        pos_x3 = 980;
        pos_x4 = 1180;
        pox_y = 900;
        size = 160;
    }
    DrawImageScaled(Texture_Skill_BG,pos_x1,pox_y,size,size);
    DrawImageScaled(Texture_Skill_BG,pos_x2,pox_y,size,size);
    DrawImageScaled(Texture_Skill_BG,pos_x3,pox_y,size,size);
    DrawImageScaled(Texture_Skill_BG,pos_x4,pox_y,size,size);
    DrawImageScaled(SkillTexture(heroes[hero].skillSlots[0]),pos_x1,pox_y,size,size);
    DrawImageScaled(SkillTexture(heroes[hero].skillSlots[1]),pos_x2,pox_y,size,size);
    DrawImageScaled(SkillTexture(heroes[hero].skillSlots[2]),pos_x3,pox_y,size,size);
    DrawImageScaled(SkillTexture(heroes[hero].skillSlots[3]),pos_x4,pox_y,size,size);
    if (heroes[hero].skill != 0) {
        if (heroes[hero].skill == heroes[hero].skillSlots[0]) DrawImageScaled(Texture_Skill_Active,pos_x1,pox_y,size,size);
        if (heroes[hero].skill == heroes[hero].skillSlots[1]) DrawImageScaled(Texture_Skill_Active,pos_x2,pox_y,size,size);
        if (heroes[hero].skill == heroes[hero].skillSlots[2]) DrawImageScaled(Texture_Skill_Active,pos_x3,pox_y,size,size);
        if (heroes[hero].skill == heroes[hero].skillSlots[3]) DrawImageScaled(Texture_Skill_Active,pos_x4,pox_y,size,size);
    }
    DrawImageScaled(Texture_Skill_Q,pos_x1,pox_y,size,size);
    DrawImageScaled(Texture_Skill_W,pos_x2,pox_y,size,size);
    DrawImageScaled(Texture_Skill_E,pos_x3,pox_y,size,size);
    DrawImageScaled(Texture_Skill_R,pos_x4,pox_y,size,size);
    
    if (viewMode == 0) {
        pos_x1 = 1520;
        pos_x2 = 1620;
        pos_x3 = 1720;
        pox_y = 980;
        size = 80;
    } else {
        pos_x1 = 1380;
        pos_x2 = 1560;
        pos_x3 = 1740;
        pox_y = 900;
        size = 160;
    }
    DrawImageScaled(Texture_Potion_BG,pos_x1,pox_y,size,size);
    DrawImageScaled(Texture_Potion_BG,pos_x2,pox_y,size,size);
    DrawImageScaled(Texture_Potion_BG,pos_x3,pox_y,size,size);
    for (int i = 0; i < 3; i++) {
        int px_ = (i == 0) ? pos_x1 : ((i == 1) ? pos_x2 : pos_x3);
        int item = heroes[hero].equip[EQ_BOTTLE1 + i];
        const struct itemDef *pdef = (item != 0) ? ItemGet(item) : NULL;
        if (pdef)
            DrawImageScaled(ArtItemIcon(pdef->id), px_, pox_y, size, size);
        else
            DrawImageScaled(PotionTexture(item, heroes[hero].potionState[i]), px_, pox_y, size, size);
    }
    
    
    DrawImageScaled(BarTexture,20,20,320,150);
    double life = heroes[hero].health;
    life /= (double)heroes[hero].healthMax;
    double mana = heroes[hero].mana;
    mana /= (double)heroes[hero].manaMax;
    DrawImageScaled(LifeTexture,30,30,(double)300*life,60);
    DrawImageScaled(ManaTexture,30,100,(double)300*mana,60);
    DrawValueFromValue(170,40,40,heroes[hero].health,heroes[hero].healthMax);
    DrawValueFromValue(170,110,40,heroes[hero].mana,heroes[hero].manaMax);
}

void DrawHeroWings(int hero) {
    if (heroes[hero].walking!=0) {
        
        // Left Wing
        double x = -20;
        double y = 40;
        
        double a = heroes[hero].angle-sin(heroes[hero].walkCycle/10)*10;
        
        rotate_point(&x,&y,heroes[hero].angle);
        DrawImageRotatedScaled(Texture_leftWing1,960+x,540+y,a,0.5f);
        
        // Right Wing
        x = 20;
        y = 40;
        
        a = heroes[hero].angle+sin(heroes[hero].walkCycle/10)*10;
        
        rotate_point(&x,&y,heroes[hero].angle);
        DrawImageRotatedScaled(Texture_rightWing1,960+x,540+y,a,0.5f);
    }
    if (heroes[hero].walking==0) {
        
        // Left Wing
        double x = -20;
        double y = 40;
        
        double a = heroes[hero].angle;
        
        rotate_point(&x,&y,a);
        DrawImageRotatedScaled(Texture_leftWing1,960+x,540+y,a,0.5f);
        
        // Right Wing
        x = 20;
        y = 40;
        
        a = heroes[hero].angle;
        
        rotate_point(&x,&y,a);
        DrawImageRotatedScaled(Texture_rightWing1,960+x,540+y,a,0.5f);
    }
}

void DrawHeroHands(int hero) {
    int standing = 1;
    if (heroes[hero].walking!=0) {
        standing = 0;
        
        // Left Hand
        double x = -40;
        double y = 0;
        
        x += sin(heroes[hero].walkCycle/10)*8;
        y -= sin(heroes[hero].walkCycle/10)*8;
        double a = heroes[hero].angle-sin(heroes[hero].walkCycle/10)*10;
        
        rotate_point(&x,&y,heroes[hero].angle);
        DrawImageRotatedScaled(Texture_leftHand,960+x,540+y,a,0.5f);
        
        // Right Hand
        x = 40;
        y = 0;
        
        x += sin(heroes[hero].walkCycle/10)*8;
        y += sin(heroes[hero].walkCycle/10)*8;
        a = heroes[hero].angle-sin(heroes[hero].walkCycle/10)*10;
        
        rotate_point(&x,&y,heroes[hero].angle);
        if (heroes[hero].class == CLASS_Knight) DrawImageRotatedScaled(Texture_Sword,960+x,540+y,a,0.5f);
        if (heroes[hero].class == CLASS_Mage) DrawImageRotatedScaled(Texture_Staff,960+x,540+y,a,0.5f);
        if (heroes[hero].class == CLASS_Archer) DrawImageRotatedScaled(Texture_Bow,960+x,540+y,a,0.5f);
        DrawImageRotatedScaled(Texture_rightHand,960+x,540+y,a,0.5f);
    }
    if (heroes[hero].attacking!=0) {
        // standing = 0;
        // placeholder "standing" right now
    }
    if (heroes[hero].skilling!=0) {
        // standing = 0;
        // placeholder "standing" right now
    }
    if (standing!=0) {
        
        // Left Hand
        double x = -40;
        double y = 0;
        double a = heroes[hero].angle;
        
        rotate_point(&x,&y,a);
        DrawImageRotatedScaled(Texture_leftHand,960+x,540+y,a,0.5f);
        
        // Right Hand
        x = 40;
        y = 0;
        a = heroes[hero].angle;
        
        rotate_point(&x,&y,a);
        if (heroes[hero].class == CLASS_Knight) DrawImageRotatedScaled(Texture_Sword,960+x,540+y,a,0.5f);
        if (heroes[hero].class == CLASS_Mage) DrawImageRotatedScaled(Texture_Staff,960+x,540+y,a,0.5f);
        if (heroes[hero].class == CLASS_Archer) DrawImageRotatedScaled(Texture_Bow,960+x,540+y,a,0.5f);
        DrawImageRotatedScaled(Texture_rightHand,960+x,540+y,a,0.5f);
    }
}

void DrawHero(int canvas, int hero) {
    DrawOutput(canvas);
    /* Void in exakter bg.png-Farbe (255,199,153): areas ohne Chunks
     * gehen nahtlos im UI-Hintergrund auf. */
    FillRect(0, 0, renderWidth, renderHeight, RGBA(255, 199, 153, 255));
#ifdef MAPGEN_DEBUG
    if (engineStep % 100 == 0)
        fprintf(stderr, "[dbg] DrawHero hero=%d canvas=%d step=%d\n", hero, canvas, engineStep);
#endif
    DrawMapView(heroes[hero].map,heroes[hero].x,heroes[hero].y);
    if (heroes[hero].walking!=0) {
        if (heroes[hero].autopilotEnabled==0) {
            DrawImageScaled(TargetIcon,960+heroes[hero].xTarget-heroes[hero].x-32,540+heroes[hero].yTarget-heroes[hero].y-32,64,64);
        }
    }
    DrawImageRotatedScaled(Texture_head,960,540,heroes[hero].angle,0.5f);
    DrawHeroHands(hero);
    DrawHeroWings(hero);
    DrawMonsters(heroes[hero].map);
    DrawProjectiles(heroes[hero].map);
    DrawOverlayView();
    
    
    DrawImageScaled(BarTexture,900,440,120,30);
    double life = heroes[hero].health;
    life /= (double)heroes[hero].healthMax;
    double mana = heroes[hero].mana;
    mana /= (double)heroes[hero].manaMax;
    DrawImageScaled(LifeTexture,901,441,(double)118*life,18);
    DrawImageScaled(ManaTexture,901,461,(double)118*mana,8);
    
    DrawHeroGUI(hero);
    
    if (heroes[hero].GameCleared != 0) DrawImageScaled(GameClearTex,0,0,1920,1080);
    if (heroes[hero].GameLost != 0) DrawImageScaled(GameLostTex,0,0,1920,1080);
}

void InitProjectils() {
    for (int i = 0; i < MAX_PROJECTILES; i++) 
        ClearProjectiles(i);
}

void InitHeroes() {
    for (int i = 0; i < MAX_HEROES; i++) 
        ClearHero(i);
}

void HeroLeftClickCallback(int hero, int x, int y) {
    heroes[hero].xTarget = x;
    heroes[hero].yTarget = y;
}

void HeroRightClickCallback(int hero, int x, int y) {
    // right now only for debug and "fun to play"
    HeroAttacksPoint(hero,x,y);
}

void HeroClickCallback(int hero, int x, int y) {
    if ( IsInside(x,y,1720,20,80,80) != 0) {
        if ( GetMousePressed(MOUSEBUTTON_Left)!=0 ) {
            viewMode = 1;
        }
        return;
    }
    if ( IsInside(x,y,1820,20,80,80) != 0) {
        if ( GetMousePressed(MOUSEBUTTON_Left)!=0 ) {
            if (heroes[hero].autopilotEnabled != 0) {
                DisableAutopilot(hero);
            } else {
                EnableAutopilot(hero);
            }
        }
        return;
    }
    if (GetMouseIsPressed(MOUSEBUTTON_Left)!=0) HeroLeftClickCallback(hero,heroes[hero].x + (x-960),heroes[hero].y + (y-540));
    if (GetMouseIsPressed(MOUSEBUTTON_Right)!=0) HeroRightClickCallback(hero,heroes[hero].x + (x-960),heroes[hero].y + (y-540));
}

void ClickCallback(int x, int y) {
    if (viewMode==0) {
        HeroClickCallback(ActiveHero,x,y);
    } else if (viewMode==1) {
        /* Raster-Ansicht: Zellen-Klick -> Vollbild des jeweiligen Helden.
         * Nur wenn kein UI-Widget (Top-Reihe / Zellen-Button) den Klick
         * in der Frame-Schleife schon konsumiert hat. */
        if (!s_uiConsumed && GetMousePressed(MOUSEBUTTON_Left)!=0) {
            if ( IsInside(x,y,238,130,712,400) != 0) {
                ActiveHero = ActiveHeroSlots[0];
                viewMode = 0;
            }
            if ( IsInside(x,y,970,130,712,400) != 0) {
                ActiveHero = ActiveHeroSlots[1];
                viewMode = 0;
            }
            if ( IsInside(x,y,238,550,712,400) != 0) {
                ActiveHero = ActiveHeroSlots[2];
                viewMode = 0;
            }
            if ( IsInside(x,y,970,550,712,400) != 0) {
                ActiveHero = ActiveHeroSlots[3];
                viewMode = 0;
            }
        }
    }
    /* viewMode 2/3 (Helden-/Maps-Ansicht): ausschließlich UI-Widgets, keine Welt-Klicks */
}

void StartMap(int hero,int map) {
    InitMapInfo(hero,map);
    heroes[hero].x = mapdata[map].startx;
    heroes[hero].xTarget = mapdata[map].startx;
    heroes[hero].y = mapdata[map].starty;
    heroes[hero].yTarget = mapdata[map].starty;
    heroes[hero].angle = 0;
    heroes[hero].map = map;
    heroes[hero].mana = heroes[hero].manaMax;
    heroes[hero].health = heroes[hero].healthMax;
    mapdata[map].hero = hero;
    heroes[hero].angle = mapdata[map].angle;
    heroes[hero].autopilot = heroes[hero].autopilotEnabled;
    InitMapWaypoints(hero,map);
    heroes[hero].waypoint = 0;
    heroes[hero].walking = 0;
    heroes[hero].attacking = 0;
    heroes[hero].skilling = 0;
    heroes[hero].potionState[0] = 100;
    heroes[hero].potionState[1] = 100;
    heroes[hero].potionState[2] = 100;
    heroes[hero].GameCleared = 0;
    heroes[hero].GameLost = 0;
    heroes[hero].GameCooldown = 300;
    heroes[hero].pathToNode = -1;   /* Graph-Pfad-Cache zurücksetzen (Map-Wechsel!) */
    heroes[hero].pathLen = 0;
    heroes[hero].pathIdx = 0;
    heroes[hero].pathFinal = 0;
}

int LoadFont() {
    /* Alle Glyphen prozedural (art.c), keine assets/ mehr */
    for (int i=0; i<256; i++) {
        Font[i] = ArtGlyph(i);
    }
    for (int i=0; i<256; i++) {
        if (Font[i] == 0) return 0;
    }
    return 1;
}

void InitSettings(void) {
    renderHeight      = 1080;
    MapRenderDistance = 1024;

    FILE *f = fopen(CONFIG_FILE, "r");
    if (!f) return;

    struct {
        const char *key;
        int        *target;
    } settings[] = {
        { "renderHeight",     &renderHeight },
        { "renderDistance",   &MapRenderDistance },
        { "chunkSize",        &chunkSizeConf },
        { "genWorkers",       &genWorkersConf },
        { "preGen",           &preGenConf },
        { "chunkMemoryMB",    &chunkMemoryMBConf },
        { "chunkTimeoutMs",   &chunkTimeoutMsConf },
        { "monsterIdleRange", &monsterIdleRange },
        { "chestCap",         &chestCapConf },
    //  { "Setting",          &Variable},
    };
    const size_t n = sizeof(settings) / sizeof(settings[0]);

    char line[256];
    while (fgets(line, sizeof(line), f)) {
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        for (size_t i = 0; i < n; i++) {
            size_t keylen = strlen(settings[i].key);
            if (strncmp(p, settings[i].key, keylen) == 0) {
                p += keylen;
                while (*p == ' ' || *p == '\t' || *p == '=') p++;
                int value = 0;
                if (sscanf(p, "%d", &value) == 1 && value > 0) *settings[i].target = value;
                break;
            }
        }
    }
    fclose(f);
}

#define POTION_FULL 72  // it imagesize of 256 ... if image is smaller/larger you need to map it to 0...255)
#define POTION_EMPTY 198

void GeneratePotionTextures() {
    for (int i=0;i<100;i++) {
        int line = POTION_EMPTY - ((i*(POTION_EMPTY-POTION_FULL))/100);
        
        //red bottle
        Texture_Potion_Red[i] = CreateImage(256,256);
        DrawOutput(Texture_Potion_Red[i]);
        DrawImage(Texture_Potion_Red[100],0,0,256,256);
        DrawBox_(0,0,256,line,RGBA(255,255,255,0));
        DrawImage(Texture_Potion_Empty,0,0,256,256);
        
        //green bottle
        Texture_Potion_Green[i] = CreateImage(256,256);
        DrawOutput(Texture_Potion_Green[i]);
        DrawImage(Texture_Potion_Green[100],0,0,256,256);
        DrawBox_(0,0,256,line,RGBA(255,255,255,0));
        DrawImage(Texture_Potion_Empty,0,0,256,256);
        
        //blue bottle
        Texture_Potion_Blue[i] = CreateImage(256,256);
        DrawOutput(Texture_Potion_Blue[i]);
        DrawImage(Texture_Potion_Blue[100],0,0,256,256);
        DrawBox_(0,0,256,line,RGBA(255,255,255,0));
        DrawImage(Texture_Potion_Empty,0,0,256,256);
    }
}

#define LOAD(var, path) \
    do { if (((var) = ArtGet(path)) == 0) return 0; } while (0)

int LoadTextures() {
    
    // weapons
    
    LOAD(Texture_Sword   ,"sword");
    LOAD(Texture_Staff   ,"staff");
    LOAD(Texture_Bow     ,"bow");
    LOAD(Texture_Arrow   ,"arrow");
    LOAD(Texture_ArcArrow,"arc_arrow");
    
    // heros
    
    LOAD(Texture_head      ,"head");
    LOAD(Texture_leftHand  ,"handL");
    LOAD(Texture_rightHand ,"handR");
    LOAD(Texture_leftWing1 ,"wingL");
    LOAD(Texture_rightWing1,"wingR");
    
    // monsters
    
    LOAD(Texture_monsterHuman,"monster");
    
    // GUI
    
    LOAD(VoidBG          ,"canvas");
    LOAD(CanvasBG        ,"bg");
    LOAD(HeroBG          ,"bgHero");
    LOAD(TargetIcon      ,"target");
    LOAD(AutopilotOnIcon ,"autopilot_on");
    LOAD(AutopilotOffIcon,"autopilot_off");
    LOAD(BarTexture      ,"bar");
    LOAD(LifeTexture     ,"life");
    LOAD(ManaTexture     ,"mana");
    LOAD(ManagedModeIcon ,"tiled");
    LOAD(FullscreenIcon  ,"fullscreen");
    LOAD(GameClearTex    ,"won");
    LOAD(GameLostTex     ,"lost");
    
    // Skills
    
    LOAD(Texture_Skill_Q      ,"skill_Q");
    LOAD(Texture_Skill_W      ,"skill_W");
    LOAD(Texture_Skill_E      ,"skill_E");
    LOAD(Texture_Skill_R      ,"skill_R");
    LOAD(Texture_Skill_5      ,"skill_5");
    LOAD(Texture_Skill_BG     ,"skill_BG");
    LOAD(Texture_Skill_Active ,"skill_active");
    LOAD(Texture_Skill_Spray  ,"skill_spray");
    LOAD(Texture_Skill_Circle ,"skill_circle");
    LOAD(Texture_Skill_Shotgun,"skill_shotgun");
    LOAD(Texture_Skill_None   ,"skill_None");
    
    // Potions
    
    LOAD(Texture_Potion_1         ,"potion_1");
    LOAD(Texture_Potion_2         ,"potion_2");
    LOAD(Texture_Potion_3         ,"potion_3");
    LOAD(Texture_Potion_BG        ,"potion_BG");
    LOAD(Texture_Potion_None      ,"potion_None");
    LOAD(Texture_Potion_Empty     ,"potion_empty");
    LOAD(Texture_Potion_Green[100],"potion_green");
    LOAD(Texture_Potion_Red[100]  ,"potion_red");
    LOAD(Texture_Potion_Blue[100] ,"potion_blue");
    
    GeneratePotionTextures();
    
    // Font
    
    if (LoadFont() == 0) return 0;
    
    return 1;
}

void TestGame() {
    ActiveHeroSlots[0] = 0;
    ActiveHeroSlots[1] = 1;
    ActiveHeroSlots[2] = 2;
    ActiveHeroSlots[3] = 3;
    ActiveHero = 0;
    heroes[0].isHero = 1;
    snprintf(heroes[0].name,sizeof(heroes[0].name),"ALDRIC");
    heroes[0].equip[EQ_WEAPON] = 10; /* Klassen-Waffe */
    heroes[0].class = CLASS_Knight;
    heroes[0].speed = 10;
    heroes[0].autopilotEnabled = 1;
    heroes[0].healthMax = 1000;
    heroes[0].manaMax = 100;
    heroes[0].equip[EQ_BOTTLE1 + 0] = POTION_Health;
    heroes[0].equip[EQ_BOTTLE1 + 1] = POTION_Mana;
    heroes[0].equip[EQ_BOTTLE1 + 2] = POTION_Mana;
    heroes[1].isHero = 1;
    snprintf(heroes[1].name,sizeof(heroes[1].name),"BRUNHILDE");
    heroes[1].equip[EQ_WEAPON] = 10; /* Klassen-Waffe */
    heroes[1].class = CLASS_Knight;
    heroes[1].speed = 10;
    heroes[1].autopilotEnabled = 1;
    heroes[1].healthMax = 1000;
    heroes[1].manaMax = 100;
    heroes[1].equip[EQ_BOTTLE1 + 0] = POTION_Health;
    heroes[1].equip[EQ_BOTTLE1 + 1] = POTION_Mana;
    heroes[1].equip[EQ_BOTTLE1 + 2] = POTION_Mana;
    heroes[2].isHero = 1;
    snprintf(heroes[2].name,sizeof(heroes[2].name),"CYRA");
    heroes[2].equip[EQ_WEAPON] = 12; /* Klassen-Waffe */
    heroes[2].class = CLASS_Archer;
    heroes[2].speed = 10;
    heroes[2].autopilotEnabled = 1;
    heroes[2].healthMax = 1000;
    heroes[2].manaMax = 100;
    heroes[2].skillSlots[0] = 1;
    heroes[2].skillSlots[1] = 2;
    heroes[2].skillSlots[2] = 3;
    heroes[2].skillSlots[3] = 4;
    heroes[2].equip[EQ_BOTTLE1 + 0] = POTION_Health;
    heroes[2].equip[EQ_BOTTLE1 + 1] = POTION_Mana;
    heroes[2].equip[EQ_BOTTLE1 + 2] = POTION_Mana;
    heroes[3].isHero = 1;
    snprintf(heroes[3].name,sizeof(heroes[3].name),"DORN");
    heroes[3].equip[EQ_WEAPON] = 11; /* Klassen-Waffe */
    heroes[3].class = CLASS_Mage;
    heroes[3].speed = 10;
    heroes[3].autopilotEnabled = 1;
    heroes[3].healthMax = 1000;
    heroes[3].manaMax = 100;
    heroes[3].skillSlots[0] = 5;
    heroes[3].skillSlots[1] = 6;
    heroes[3].skillSlots[2] = 7;
    heroes[3].skillSlots[3] = 8;
    heroes[3].equip[EQ_BOTTLE1 + 0] = POTION_Health;
    heroes[3].equip[EQ_BOTTLE1 + 1] = POTION_Mana;
    heroes[3].equip[EQ_BOTTLE1 + 2] = POTION_Mana;
    
    heroes[4].isHero = 1;
    snprintf(heroes[4].name,sizeof(heroes[4].name),"EBO");
    heroes[4].equip[EQ_WEAPON] = 10; /* Klassen-Waffe */
    heroes[4].class = CLASS_Knight;
    heroes[4].speed = 50;
    heroes[4].autopilotEnabled = 1;
    heroes[4].healthMax = 1000;
    heroes[4].manaMax = 100;
    heroes[4].equip[EQ_BOTTLE1 + 0] = POTION_Health;
    heroes[4].equip[EQ_BOTTLE1 + 1] = POTION_Health;
    heroes[4].equip[EQ_BOTTLE1 + 2] = POTION_Mana;
    
    PlayerInvSeedDefault();

    StartMap(0,0);
    StartMap(1,1);
    StartMap(2,2);
    StartMap(3,3);
    StartMap(4,4);
}

void HeroGameDeamon(int hero) {
    if (heroes[hero].GameCleared != 0) heroes[hero].GameCooldown--;
    if (heroes[hero].GameLost != 0) heroes[hero].GameCooldown--;
    if (heroes[hero].GameCooldown <= 0) {
        if (heroes[hero].GameCleared != 0) {
            /* Option "Sieg -> nächste Map" (Helden-Ansicht, pro Held):
             * Map-ID + 1 läuft automatisch durch die Chapters (99 -> 0). */
            int nextMap = heroes[hero].map;
            if (heroes[hero].autoNextMap != 0) nextMap = (nextMap + 1) % MG_TOTAL_MAPS;
            StartMap(hero, nextMap);
            return;
        }
        if (heroes[hero].GameLost != 0) {
            StartMap(hero,heroes[hero].map); // lost ... restart same map
            return;
        }
    }
}

/* =====================================================================
 * UI-Integration: View-Modi, Klick-Konsum, Helden-/Ausrüstungs-/
 * Inventar-Ansichten. IDs der UI-Widgets:
 *   1..4        View-Buttons (Vollbild/Raster/Helden/Maps)
 *   100+cell    Raster-Zellen-Button (Held pro Zellen)
 *   200+k       Anordnungs-Buttons (4 Presets)
 *   300+hero    Helden-Liste (bis MAX_HEROES=16 Zeilen)
 *   400+slot    Ausrüstungs-Slots (14)
 *   500+slot    Spieler-Inventar (32)
 *   600+mapID   Map-Buttons der MAPS-Ansicht (10 Chapters x 10 Maps)
 *   700         Option "Sieg -> nächste Map" (Helden-Ansicht)
 * ===================================================================== */
#define UIID_VIEW_FULL    1
#define UIID_VIEW_GRID    2
#define UIID_VIEW_HEROES  3
#define UIID_VIEW_MAPS    4
#define UIID_CELL0       100
#define UIID_ARR0        200
#define UIID_HERO0       300
#define UIID_EQ0         400
#define UIID_INV0        500
#define UIID_MAP0        600
#define UIID_AUTONEXT    700

static const int CellRects[4][4] = {
    {238,130,712,400}, {970,130,712,400}, {238,550,712,400}, {970,550,712,400}
};

static int DefinedHeroCount(void) {
    int n = 0;
    for (int i = 0; i < MAX_HEROES; i++) if (heroes[i].isHero) n++;
    return n;
}

static const char *ClassName(int cls) {
    if (cls == CLASS_Knight) return "RITTER";
    if (cls == CLASS_Mage)   return "MAGIER";
    if (cls == CLASS_Archer) return "BOGENSCHÜTZE";
    return "?";
}

static void SetStatus(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s_status, sizeof(s_status), fmt, ap);
    va_end(ap);
    s_statusTimer = 240; /* ~4 Sekunden bei 60fps */
}

static int EnsureHeroCanvas(int hero) {
    if (hero < 0 || hero >= MAX_HEROES) return 0;
    if (HeroCanvas[hero] == 0) {
        HeroCanvas[hero] = CreateImage(renderWidth, renderHeight);
        if (HeroCanvas[hero] == 0)
            fprintf(stderr, "PanoptAI: HeroCanvas für Held %d fehlgeschlagen\n", hero);
    }
    return HeroCanvas[hero];
}

/* ---- Klick-Konsum (nach dem Zeichnen, vor ClickCallback) ---- */
static void ProcessUIClicks(void) {
    int consumed = 0;
    int id;
    while ((id = UI_PopClick()) >= 0) {
        consumed = 1;
        if (id >= UIID_VIEW_FULL && id <= UIID_VIEW_MAPS) {
            viewMode = id - UIID_VIEW_FULL;
        } else if (id >= UIID_CELL0 && id < UIID_CELL0 + 4) {
            /* Held der Zelle weiterschalten (nur definierte Helden) */
            int cell = id - UIID_CELL0;
            int n = DefinedHeroCount();
            if (n > 0) {
                int cur = ActiveHeroSlots[cell];
                int next = (cur < 0) ? 0 : cur + 1;
                if (next >= n) next = 0;
                ActiveHeroSlots[cell] = next;
            } else {
                ActiveHeroSlots[cell] = -1;
            }
        } else if (id >= UIID_ARR0 && id < UIID_ARR0 + 4) {
            /* Anordnungs-Preset k: Helden 4k..4k+3 (modulo auf definierte) */
            int k = id - UIID_ARR0;
            int n = DefinedHeroCount();
            for (int i = 0; i < 4; i++) {
                int v = 4 * k + i;
                ActiveHeroSlots[i] = (n > 0) ? (v % n) : -1;
            }
        } else if (id >= UIID_HERO0 && id < UIID_HERO0 + MAX_HEROES) {
            int hero = id - UIID_HERO0;
            if (hero < MAX_HEROES && heroes[hero].isHero) {
                SelectedHero = hero;
                SetStatus("HELD GEWÄHLT: %s", heroes[hero].name);
            }
        } else if (id >= UIID_EQ0 && id < UIID_EQ0 + EQUIP_SLOTS) {
            int slot = id - UIID_EQ0;
            int hero = SelectedHero;
            if (hero < MAX_HEROES && heroes[hero].isHero) {
                int item = heroes[hero].equip[slot];
                if (item != 0) {
                    if (TransferHeroToInv(heroes[hero].equip, slot))
                        SetStatus("%s -> INVENTAR", ItemGet(item)->name);
                    else
                        SetStatus("INVENTAR VOLL");
                } else {
                    SetStatus("SLOT LEER: %s", EquipSlotName(slot));
                }
            }
        } else if (id >= UIID_INV0 && id < UIID_INV0 + PLAYER_INV_SLOTS) {
            int slot = id - UIID_INV0;
            int hero = SelectedHero;
            if (hero < MAX_HEROES && heroes[hero].isHero) {
                int item = PlayerInvGet(slot);
                if (item != 0) {
                    if (TransferInvToHero(heroes[hero].equip, slot, heroes[hero].class))
                        SetStatus("%s -> %s", ItemGet(item)->name, heroes[hero].name);
                    else
                        SetStatus("PASST NICHT: %s (KLASSE %s)", ItemGet(item)->name, ClassName(heroes[hero].class));
                } else {
                    SetStatus("INVENTAR-SLOT LEER");
                }
            }
        } else if (id >= UIID_MAP0 && id < UIID_MAP0 + MG_TOTAL_MAPS) {
            /* MAPS-Ansicht: gewählten Helden auf Map-ID schicken */
            int mapID = id - UIID_MAP0;
            int hero = SelectedHero;
            if (hero >= 0 && hero < MAX_HEROES && heroes[hero].isHero) {
                StartMap(hero, mapID);
                SetStatus("%s -> MAP %02d: %s", heroes[hero].name, mapID, MG_MapFullName(mapID));
            } else {
                SetStatus("KEIN HELD GEWÄHLT");
            }
        } else if (id == UIID_AUTONEXT) {
            /* Option (Helden-Ansicht): Sieg -> nächste Map (pro Held) */
            int hero = SelectedHero;
            if (hero >= 0 && hero < MAX_HEROES && heroes[hero].isHero) {
                heroes[hero].autoNextMap = (heroes[hero].autoNextMap == 0) ? 1 : 0;
                SetStatus("SIEG -> NÄCHSTE MAP: %s (%s)", heroes[hero].autoNextMap ? "AN" : "AUS", heroes[hero].name);
            } else {
                SetStatus("KEIN HELD GEWÄHLT");
            }
        }
    }
    s_uiConsumed = consumed;
}

/* ---- Obere Button-Reihe (Vollbild / Raster / Helden) ---- */
static void DrawViewTopBar(void) {
    const char *labels[4] = { "VOLLBILD", "RASTER", "HELDEN", "MAPS" };
    for (int i = 0; i < 4; i++) {
        int x = 530 + i * 300;
        UI_Button(x, 15, 260, 60, labels[i], 3, UIID_VIEW_FULL + i);
    }
    /* aktiven View-Button hervorheben */
    if (viewMode >= 0 && viewMode < 4) {
        int x = 530 + viewMode * 300;
        UI_Frame(x - 3, 12, 266, 66, 3, UI_ACCENT_EXT);
    }
}

/* ---- Raster-Ansicht: Zellen-Buttons + Anordnungs-Buttons ---- */
static void DrawGridOverlayUI(void) {
    int n = DefinedHeroCount();
    for (int cell = 0; cell < 4; cell++) {
        int cx = CellRects[cell][0], cy = CellRects[cell][1];
        char label[48];
        int hero = ActiveHeroSlots[cell];
        if (hero >= 0 && hero < MAX_HEROES && heroes[hero].isHero)
            snprintf(label, sizeof(label), "%s", heroes[hero].name);
        else
            snprintf(label, sizeof(label), "LEER");
        UI_Button(cx + 8, cy + 8, 220, 44, label, 2, UIID_CELL0 + cell);
    }
    /* unterer Rand: 4 Anordnungs-Presets */
    for (int k = 0; k < 4; k++) {
        int x = 475 + k * 250;
        char label[16];
        snprintf(label, sizeof(label), "%d", k + 1);
        UI_Button(x, 985, 220, 60, label, 3, UIID_ARR0 + k);
    }
    if (n == 0)
        UI_Text(760, 1050, 2, UI_TEXT_DIM, "KEINE HELDEN DEFINIERT");
}

/* ---- Helden-Ansicht: Liste | Ausrüstung | Spieler-Inventar ---- */
static void DrawHeroesView(void) {
    int n = DefinedHeroCount();
    int hero = SelectedHero;
    int heroValid = (hero >= 0 && hero < MAX_HEROES && heroes[hero].isHero);

    /* Links: Helden-Liste (bis 16 Zeilen); pro Held Kisten-Gesamt X/cap */
    UI_Panel(20, 100, 400, 960, UI_BG_PANEL);
    UI_Text(40, 112, 3, UI_ACCENT, "HELDEN");
    for (int i = 0; i < MAX_HEROES; i++) {
        char label[128];
        int y = 160 + i * 56;
        if (i < n && heroes[i].isHero) {
            int total = ChestsTotal(heroes[i].chests);
            snprintf(label, sizeof(label), "%02d %s (%s) K:%d/%d", i + 1, heroes[i].name,
                     ClassName(heroes[i].class), total, chestCapConf);
        } else {
            snprintf(label, sizeof(label), "%02d LEER", i + 1);
        }
        UI_Button(36, y, 368, 48, label, 2, UIID_HERO0 + i);
        if (i == SelectedHero && heroes[i].isHero)
            UI_Frame(33, y - 3, 374, 54, 3, UI_ACCENT_EXT);
    }

    /* Mitte: Ausrüstung des gewählten Helden (14 Slots) */
    UI_Panel(440, 100, 740, 960, UI_BG_PANEL);
    {
        char title[64];
        if (heroValid) snprintf(title, sizeof(title), "AUSRÜSTUNG: %s", heroes[hero].name);
        else snprintf(title, sizeof(title), "AUSRÜSTUNG: -");
        UI_Text(460, 112, 3, UI_ACCENT, title);
    }
    for (int slot = 0; slot < EQUIP_SLOTS; slot++) {
        int col = slot / 7;          /* 2 Spalten à 7 */
        int row = slot % 7;
        int bx = 460 + col * 370;
        int by = 170 + row * 120;
        int item = heroValid ? heroes[hero].equip[slot] : 0;
        char label[80];
        UI_Button(bx, by, 72, 72, "", 2, UIID_EQ0 + slot);
        if (item != 0) {
            const struct itemDef *def = ItemGet(item);
            if (def) DrawImageScaled(ArtItemIcon(def->id), bx + 8, by + 8, 56, 56);
        }
        if (heroValid)
            snprintf(label, sizeof(label), "%s: %s", EquipSlotName(slot),
                     item != 0 ? ItemGet(item)->name : "LEER");
        else
            snprintf(label, sizeof(label), "%s", EquipSlotName(slot));
        UI_Text(bx + 84, by + 26, 2, item != 0 ? UI_TEXT : UI_TEXT_DIM, label);
    }

    /* Option (pro Held): Sieg -> nächste Map (Chapter-Progression) */
    {
        char lab[64];
        if (heroValid)
            snprintf(lab, sizeof(lab), "SIEG -> NÄCHSTE MAP: %s", heroes[hero].autoNextMap ? "AN" : "AUS");
        else
            snprintf(lab, sizeof(lab), "SIEG -> NÄCHSTE MAP: -");
        UI_Button(460, 980, 700, 52, lab, 2, UIID_AUTONEXT);
    }

    /* Rechts: Spieler-Inventar (8x4) + Infos */
    UI_Panel(1200, 100, 700, 960, UI_BG_PANEL);
    UI_Text(1220, 112, 3, UI_ACCENT, "SPIELER-INVENTAR");
    for (int slot = 0; slot < PLAYER_INV_SLOTS; slot++) {
        int col = slot % 8, row = slot / 8;
        int bx = 1216 + col * 84;
        int by = 170 + row * 84;
        int item = PlayerInvGet(slot);
        UI_Button(bx, by, 76, 76, "", 2, UIID_INV0 + slot);
        if (item != 0) {
            const struct itemDef *def = ItemGet(item);
            if (def) DrawImageScaled(ArtItemIcon(def->id), bx + 8, by + 8, 60, 60);
            int st = PlayerInvGetStack(slot);
            if (st > 1) {   /* Stapel-Anzeige */
                char sb[16];
                snprintf(sb, sizeof(sb), "x%d", st);
                UI_Text(bx + 40, by + 56, 2, UI_ACCENT_EXT, sb);
            }
        }
    }
    /* Hover-Info + Status + Helden-Stats */
    {
        char info[96];
        int hoverSlot = -1;
        if (g_mouseDX >= 0) {
            int col = (g_mouseDX - 1216) / 84, row = (g_mouseDY - 170) / 84;
            if (col >= 0 && col < 8 && row >= 0 && row < 4) {
                int bx = 1216 + col * 84, by = 170 + row * 84;
                if (g_mouseDX >= bx && g_mouseDX < bx + 76 && g_mouseDY >= by && g_mouseDY < by + 76)
                    hoverSlot = row * 8 + col;
            }
        }
        if (hoverSlot >= 0) {
            int item = PlayerInvGet(hoverSlot);
            if (item != 0) snprintf(info, sizeof(info), "%s", ItemGet(item)->name);
            else snprintf(info, sizeof(info), "LEER");
        } else {
            snprintf(info, sizeof(info), "%s", s_statusTimer > 0 ? s_status : "");
        }
        UI_Text(1220, 530, 2, UI_TEXT, info);
        if (heroValid) {
            char stats[96];
            snprintf(stats, sizeof(stats), "ANGRIFF: %d   LEBEN: %d/%d",
                     HeroAttackPower(heroes[hero].equip), heroes[hero].health, heroes[hero].healthMax);
            UI_Text(1220, 570, 2, UI_ACCENT, stats);
            UI_Text(1220, 610, 2, UI_TEXT_DIM, "KLICK: ITEM WECHSELN DIE SEITE");
        } else {
            UI_Text(1220, 570, 2, UI_TEXT_DIM, "KEIN HELD GEWÄHLT");
        }

        /* Kisten-Liste: 6 Typen mit Anzahl (gewählter Held) + Gesamt/cap.
         * G = alle Kisten aller Helden öffnen -> Beute ins Inventar. */
        UI_Text(1220, 660, 3, UI_ACCENT, "KISTEN");
        for (int t = 0; t < CHEST_TIERS; t++) {
            int y = 700 + t * 52;
            int cnt = heroValid ? heroes[hero].chests[t] : 0;
            int icon = ArtItemIcon(ChestLootItem(t, 0));
            if (icon) DrawImageScaled(icon, 1220, y, 40, 40);
            UI_Text(1272, y + 12, 2, ChestTierColor(t), ChestTierName(t));
            char cntbuf[32];
            snprintf(cntbuf, sizeof(cntbuf), "%d", cnt);
            UI_Text(1620, y + 12, 2, cnt > 0 ? UI_TEXT : UI_TEXT_DIM, cntbuf);
        }
        {
            char tot[64];
            int total = heroValid ? ChestsTotal(heroes[hero].chests) : 0;
            snprintf(tot, sizeof(tot), "GESAMT: %d/%d   G-TASTE ÖFFNET ALLES", total, chestCapConf);
            UI_Text(1220, 700 + CHEST_TIERS * 52 + 8, 2, total >= chestCapConf && chestCapConf > 0 ? UI_ACCENT_EXT : UI_TEXT_DIM, tot);
        }
    }
}

/* ---- MAPS-Ansicht: gewählten Helden auf eine der 100 Maps schicken ---- */
static void DrawMapsView(void) {
    int n = DefinedHeroCount();
    int hero = SelectedHero;
    int heroValid = (hero >= 0 && hero < MAX_HEROES && heroes[hero].isHero);

    /* Links: Helden-Liste (Klick wählt den Helden zum Schicken) */
    UI_Panel(20, 100, 400, 960, UI_BG_PANEL);
    UI_Text(40, 112, 3, UI_ACCENT, "HELDEN");
    for (int i = 0; i < MAX_HEROES; i++) {
        char label[128];
        int y = 160 + i * 56;
        if (i < n && heroes[i].isHero) {
            snprintf(label, sizeof(label), "%02d %s -> MAP %02d", i + 1, heroes[i].name, heroes[i].map);
        } else {
            snprintf(label, sizeof(label), "%02d LEER", i + 1);
        }
        UI_Button(36, y, 368, 48, label, 2, UIID_HERO0 + i);
        if (i == SelectedHero && heroes[i].isHero)
            UI_Frame(33, y - 3, 374, 54, 3, UI_ACCENT_EXT);
    }

    /* Rechts: 10 Chapter-Zeilen à 10 Map-Buttons (Map-ID = Chapter*10+Basis) */
    UI_Panel(440, 100, 1460, 960, UI_BG_PANEL);
    UI_Text(460, 112, 3, UI_ACCENT, "MAPS - HELD SCHICKEN");
    for (int ch = 0; ch < MG_CHAPTERS; ch++) {
        int y = 168 + ch * 84;
        const MG_ChapterDef *cd = MG_ChapterGet(ch);
        char rowlab[64];
        snprintf(rowlab, sizeof(rowlab), "K%02d %s", ch + 1, cd ? cd->name : "?");
        UI_Text(460, y + 16, 2, UI_TEXT_DIM, rowlab);
        for (int m = 0; m < MG_MAPS_PER_CHAPTER; m++) {
            int mapID = ch * MG_MAPS_PER_CHAPTER + m;
            int bx = 700 + m * 118;
            char lab[16];
            snprintf(lab, sizeof(lab), "%02d", mapID);
            UI_Button(bx, y, 108, 56, lab, 2, UIID_MAP0 + mapID);
            if (heroValid && heroes[hero].map == mapID)
                UI_Frame(bx - 3, y - 3, 114, 62, 3, UI_ACCENT_EXT);
        }
    }
    UI_Text(460, 1006, 2, UI_TEXT_DIM, "KLICK AUF EINE MAP SCHICKT DEN GEWÄHLTEN HELD HIN");
}

void GameMain(void) {
    engineStep = 0;
    InitSettings();
    {
        MG_Config mgcfg;
        mgcfg.chunkSize = chunkSizeConf;
        mgcfg.workers   = genWorkersConf;
        mgcfg.pregen    = preGenConf;
        mgcfg.memoryMB  = chunkMemoryMBConf;
        mgcfg.timeoutMs = chunkTimeoutMsConf;
        MG_Init(&mgcfg);
    }
    InitMapInfos();
    InitHeroes();
    InitProjectils();
    InitWaypoints();
  //renderHeight = 2160;
    renderWidth = renderHeight;
    renderWidth *= 16;
    renderWidth /= 9;
    scale = renderHeight;
    scale /= 1080;
  //MapRenderDistance = 1024;

    UI_Init();
    UI_SetScale(scale);

    int Canvas = CreateImage(renderWidth,renderHeight);
    if (Canvas==0) { MG_Shutdown(); return; }
    /* HeroCanvas[i] wird lazy erzeugt (EnsureHeroCanvas) - bei MAX_HEROES=16
     * würden 16 Voll-canvas sofort ~500MB belegen. */

    if (LoadTextures() == 0) { MG_Shutdown(); return; }

    {
        int hv = Headless_StartView();
        viewMode = (hv >= 0 && hv <= 3) ? hv : 1;
    }
    TestGame();
    {   /* Debug: Kisten für UI-Verifikation verteilt (PANOPTAI_DEBUGCHESTS);
         * muss NACH TestGame() laufen, das die Helden definiert. */
        long dbg = Headless_DebugChests();
        if (dbg > 0) {
            for (int i = 0; i < MAX_HEROES; i++) {
                if (!heroes[i].isHero) continue;
                for (int t = 0; t < CHEST_TIERS; t++)
                    heroes[i].chests[t] = (int)(dbg / CHEST_TIERS) + (t < (int)(dbg % CHEST_TIERS) ? 1 : 0);
            }
        }
    }
    
    while (!ShouldQuit() && !Headless_ShouldStop()) {
        
        for (int i=0; i<MAX_HEROES; i++) HeroDeamon(i);
        /* JEDE Held-Map warm halten: Helden, die in keinem Panel stehen
         * (z.B. EBO im Raster-View, ActiveHeroSlots=0..3), hätten sonst
         * nie Chunks um sich herum generiert — ihre Map bleibt EMPTY und
         * jeder Bewegungsversuch trifft "unsichtbare Wände" (Held friert
         * ein). MG_RequestView braucht kein Drawing: needed=1 + Request-Queue
         * treibt pregen/workers unabhängig von der Ansicht. */
        for (int i=0; i<MAX_HEROES; i++) {
            if (!heroes[i].isHero) continue;
            MG_RequestView(heroes[i].map, (int)heroes[i].x, (int)heroes[i].y, MapRenderDistance);
        }
        for (int i=0; i<MAX_MAPS; i++) MapDeamon(i);
        for (int i=0; i<MAX_PROJECTILES; i++) ProjectileDeamon(i);
        for (int i=0; i<MAX_HEROES; i++) HeroGameDeamon(i);
        MG_PumpTextures();
        if (s_statusTimer > 0) s_statusTimer--;

        /* Maus in Design-Space (1920x1080): UI-Widgets + ClickCallbacks */
        int windowWidth_ = WindowWidth();
        int windowHeight_ = WindowHeight();
        double scaleX = (double)windowWidth_ / ((double)windowHeight_ * (double)renderWidth / (double)renderHeight);
        double scaleY = (double)windowHeight_ / ((double)windowWidth_ * (double)renderHeight / (double)renderWidth);
        if (scaleY < scaleX) { scaleY = 1; } else { scaleX = 1; }
        int renderWidth_ = (double)windowWidth_ / scaleX;
        int renderHeight_ = (double)windowHeight_ / scaleY;
        int renderX_ = (windowWidth_ - renderWidth_) / 2;
        int renderY_ = (windowHeight_ - renderHeight_) / 2;
        int mouseX_ = (double)((double)GetMouseX() - (double)renderX_) / (double)renderWidth_ * (double)1920;
        int mouseY_ = (double)((double)GetMouseY() - (double)renderY_) / (double)renderHeight_ * (double)1080;
        g_mouseDX = (GetMouseX() < 0) ? -1 : mouseX_;
        g_mouseDY = (GetMouseY() < 0) ? -1 : mouseY_;
        UI_SetMouse(g_mouseDX, g_mouseDY);

        if (viewMode==0) {
            int cv = EnsureHeroCanvas(ActiveHero);
            if (ActiveHero>=0 && cv!=0) {
                DrawHero(cv,ActiveHero);
                DrawOutput(Canvas);
                DrawImage(cv,0,0,renderWidth,renderHeight);
            } else {
                DrawOutput(Canvas);
                DrawImage(HeroBG,0,0,renderWidth,renderHeight);
            }
        } else if (viewMode==1) {
            DrawOutput(Canvas);
            /* Hintergrund: bewusster Fill statt CanvasBG-Textur — der SW-Renderer
             * rendert grosse opaque CreateImageFromPixels-Texturen auf Render-
             * Targets als Weiss (Upstream-Verhalten); FillRect ist pixeltreu. */
            FillRect(0, 0, renderWidth, renderHeight, RGBA(30, 30, 42, 255));
            for (int slot=0; slot<4; slot++) {
                int h = ActiveHeroSlots[slot];
                int cv = EnsureHeroCanvas(h);
                if (h>=0 && cv!=0) {
                    DrawHero(cv,h);
                    DrawOutput(Canvas);
                    DrawImageScaled(cv,CellRects[slot][0],CellRects[slot][1],CellRects[slot][2],CellRects[slot][3]);
                } else {
                    DrawImageScaled(HeroBG,CellRects[slot][0],CellRects[slot][1],CellRects[slot][2],CellRects[slot][3]);
                }
            }
            DrawGridOverlayUI();
            DrawViewTopBar();
        } else if (viewMode==2) {
            DrawOutput(Canvas);
            /* Hintergrund: bewusster Fill statt CanvasBG-Textur — der SW-Renderer
             * rendert grosse opaque CreateImageFromPixels-Texturen auf Render-
             * Targets als Weiss (Upstream-Verhalten); FillRect ist pixeltreu. */
            FillRect(0, 0, renderWidth, renderHeight, RGBA(30, 30, 42, 255));
            DrawHeroesView();
            DrawViewTopBar();
        } else {
            DrawOutput(Canvas);
            FillRect(0, 0, renderWidth, renderHeight, RGBA(30, 30, 42, 255));
            DrawMapsView();
            DrawViewTopBar();
        }
        ProcessUIClicks();
        
        int key = GetKey();
        {   /* Headless-Test: injizierte Taste (PANOPTAI_DEBUGKEY) */
            int dk = Headless_PollDebugKey(engineStep);
            if (dk && key == 0) key = dk;
        }
        if (key==27) { MG_Shutdown(); return; }
        if (key=='g') {
            /* Alle Kisten aller Helden öffnen -> Beute ins Spieler-Inventar */
            int opened = 0;
            for (int i = 0; i < MAX_HEROES; i++)
                if (heroes[i].isHero) opened += ChestsOpenHero(heroes[i].chests);
            if (opened > 0) SetStatus("%d KISTEN GEÖFFNET: %d ITEMS IM INVENTAR", opened, opened);
            else SetStatus("KEINE KISTEN VORHANDEN");
        }
        if (key=='y') {
            ActiveHero = 0;
            viewMode = 0;
        }
        if (key=='x') {
            ActiveHero = 1;
            viewMode = 0;
        }
        if (key=='c') {
            ActiveHero = 2;
            viewMode = 0;
        }
        if (key=='v') {
            ActiveHero = 3;
            viewMode = 0;
        }
        if (key=='b') {
            ActiveHero = 4;
            viewMode = 0;
        }
        if (key=='1') {
            if (viewMode == 0) {
                if (heroes[ActiveHero].autopilotEnabled == 0) {
                    HeroUsePotion(ActiveHero,0);
                }
            }
        }
        if (key=='2') {
            if (viewMode == 0) {
                if (heroes[ActiveHero].autopilotEnabled == 0) {
                    HeroUsePotion(ActiveHero,1);
                }
            }
        }
        if (key=='3') {
            if (viewMode == 0) {
                if (heroes[ActiveHero].autopilotEnabled == 0) {
                    HeroUsePotion(ActiveHero,2);
                }
            }
        }
        if (key=='6') {
            for (int i=0; i<5; i++) {
                heroes[i].class = CLASS_Knight;
                heroes[i].skillSlots[0] = 0;
                heroes[i].skillSlots[1] = 0;
                heroes[i].skillSlots[2] = 0;
                heroes[i].skillSlots[3] = 0;
            }
        }
        if (key=='7') {
            for (int i=0; i<5; i++) {
                heroes[i].class = CLASS_Archer;
                heroes[i].skillSlots[0] = 1;
                heroes[i].skillSlots[1] = 2;
                heroes[i].skillSlots[2] = 3;
                heroes[i].skillSlots[3] = 4;
            }
        }
        if (key=='8') {
            for (int i=0; i<5; i++) {
                heroes[i].class = CLASS_Mage;
                heroes[i].skillSlots[0] = 5;
                heroes[i].skillSlots[1] = 6;
                heroes[i].skillSlots[2] = 7;
                heroes[i].skillSlots[3] = 8;
            }
        }
        if (key=='9') {
            viewMode = 1;
        }
        if (key=='h') {
            viewMode = 2;
        }
        if (key=='0') {
            StartMap(0,0);
            StartMap(1,1);
            StartMap(2,2);
            StartMap(3,3);
            StartMap(4,4);
        }
        if (key=='q') {
            if (viewMode == 0) {
                if (heroes[ActiveHero].autopilotEnabled == 0) {
                    HeroUseSkill(ActiveHero,heroes[ActiveHero].skillSlots[0]);
                }
            }
        }
        if (key=='w') {
            if (viewMode == 0) {
                if (heroes[ActiveHero].autopilotEnabled == 0) {
                    HeroUseSkill(ActiveHero,heroes[ActiveHero].skillSlots[1]);
                }
            }
        }
        if (key=='e') {
            if (viewMode == 0) {
                if (heroes[ActiveHero].autopilotEnabled == 0) {
                    HeroUseSkill(ActiveHero,heroes[ActiveHero].skillSlots[2]);
                }
            }
        }
        if (key=='r') {
            if (viewMode == 0) {
                if (heroes[ActiveHero].autopilotEnabled == 0) {
                    HeroUseSkill(ActiveHero,heroes[ActiveHero].skillSlots[3]);
                }
            }
        }
        if (key=='a') {
            if (viewMode == 0) {
                if (heroes[ActiveHero].autopilotEnabled != 0) {
                    DisableAutopilot(ActiveHero);
                } else {
                    EnableAutopilot(ActiveHero);
                }
            }
        }
        
        DrawOutput(0); /* ab jetzt wird direkt auf das Fenster gezeichnet */

        DrawImage(VoidBG,0,0,windowWidth_,windowHeight_);
        DrawImage(Canvas,renderX_,renderY_,renderWidth_,renderHeight_);

        if (GetMouseIsPressed(MOUSEBUTTON_Any)!=0) {
            ClickCallback(mouseX_,mouseY_);
        }
        
        if (viewMode == 0) {
            if (heroes[ActiveHero].attacking == 0) {
                if (heroes[ActiveHero].skilling == 0) {
                    heroes[ActiveHero].angle = LookAt(heroes[ActiveHero].x,heroes[ActiveHero].y,heroes[ActiveHero].x + (mouseX_-960),heroes[ActiveHero].y + (mouseY_-540));
                }
            }
        }

        FlipBuffers();
        Headless_PostFrame();
        engineStep++;
    }
}

