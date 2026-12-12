/* =====================================================================
 * maps.c - Map-/Monster-Metadaten auf Basis des prozeduralen
 *          Chunk-Mapsystems (mapgen.c / maplayout.c).
 *
 * Monster- und Wegpunkt-Positionen werden aus den Spawn-Punkten bzw.
 * Routen der aktiven Map-Layouts abgeleitet. Ein neues Map-Hinzufügen
 * erfordert hier KEINE Änderung mehr: einfach das Layout in
 * maplayout.c registrieren (Registry-Eintrag + gen*-Funktion).
 * ===================================================================== */

#include "mapgen.h"

#define MAX_MAPS 16
#define MAX_MONSTERS 40

#define MONSTER_NULL 0
#define MONSTER_HUMAN 1

struct map {
    int startx;
    int starty;
    int hero;
    int angle;
    int monsterExist[MAX_MONSTERS];
    int monsterType[MAX_MONSTERS];
    int monsterX[MAX_MONSTERS];
    int monsterY[MAX_MONSTERS];
    int monsterAngle[MAX_MONSTERS];
    int monsterAttack[MAX_MONSTERS];
    int monsterHealth[MAX_MONSTERS];
    int monsterHealthMax[MAX_MONSTERS];
    int monsterLevel[MAX_MONSTERS];
    int monsterAlive[MAX_MONSTERS];
    int monsterTier[MAX_MONSTERS];
    int monsterBoss[MAX_MONSTERS];
    int monsterAttackCycle[MAX_MONSTERS];
};

struct map mapdata[MAX_MAPS];

double MonsterSpeed(int type) {
    if (type == MONSTER_HUMAN) return 2;
    return 1;
}

void InitMapInfos() {

    for (int y=0; y<MAX_MAPS; y++) {
        mapdata[y].startx = 0;
        mapdata[y].starty = 0;
        mapdata[y].hero = -1;
        mapdata[y].angle = 0;
        for (int x=0; x<MAX_MONSTERS; x++) {
            mapdata[y].monsterExist[x] = 0;
            mapdata[y].monsterType[x] = MONSTER_NULL;
            mapdata[y].monsterX[x] = 0;
            mapdata[y].monsterY[x] = 0;
            mapdata[y].monsterAngle[x] = 0;
            mapdata[y].monsterHealth[x] = 0;
            mapdata[y].monsterAttack[x] = 0;
            mapdata[y].monsterHealthMax[x] = 0;
            mapdata[y].monsterLevel[x] = 0;
            mapdata[y].monsterAlive[x] = 0;
            mapdata[y].monsterTier[x] = 0;
            mapdata[y].monsterBoss[x] = 0;
            mapdata[y].monsterAttackCycle[x] = 0;
        }
    }
}

void AddMonster(int map, int monster, int type, int x, int y, int tier, int boss, int level, int atk, int hp) {
        mapdata[map].monsterExist[monster] = 1;
        mapdata[map].monsterType[monster] = type;
        mapdata[map].monsterX[monster] = x;
        mapdata[map].monsterY[monster] = y;
        mapdata[map].monsterAngle[monster] = 0;
        mapdata[map].monsterAttack[monster] = atk;
        mapdata[map].monsterHealth[monster] = hp;
        mapdata[map].monsterHealthMax[monster] = hp;
        mapdata[map].monsterLevel[monster] = level;
        mapdata[map].monsterAlive[monster] = 1;
        mapdata[map].monsterTier[monster] = tier;
        mapdata[map].monsterBoss[monster] = boss;
        mapdata[map].monsterAttackCycle[monster] = 0;
}

/* Monster-Zusammensetzung pro Map (Minions + ein Boss). Die Positionen
 * stammen aus den Spawn-Punkten des Layouts (liegen auf Wegen); ein
 * deterministischer Jitter (+-150 px) verhindert Stapelungen. */
static const struct {
    int minions;
    int bossAtk, bossHP;
    int minionAtk, minionHP;
} MAP_MONSTER_CONF[MAX_MAPS] = {
    {  6,  10,  1000,  1,  100 },  /* 0 Gitterdorf        */
    { 36,  50,  1000, 10,  100 },  /* 1 Ringstadt          */
    { 30,  50,  1000, 20,  100 },  /* 2 Flussdurchgang     */
    { 24, 100,  1000, 20,  100 },  /* 3 Labyrinth-Gärten   */
    {  2, 100, 10000, 50, 2000 },  /* 4 Kreuzungsfeste     */
};

static unsigned int hash3(unsigned int a, unsigned int b, unsigned int c)
{
    unsigned int h = 2166136261u;
    h = (h ^ a) * 16777619u;
    h = (h ^ b) * 16777619u;
    h = (h ^ c) * 16777619u;
    return h;
}

void InitMapInfo(int hero,int map) {
    if (map < 0 || map >= MAX_MAPS) return;
    mapdata[map].hero = hero;
    mapdata[map].angle = 90;
    int ns = MG_MapSpawnCount(map);
    if (ns <= 0) {
        mapdata[map].startx = 0;
        mapdata[map].starty = 0;
        return;
    }
    int hx = 0, hy = 0;
    MG_MapSpawnPos(map, 0, &hx, &hy);
    mapdata[map].startx = hx;
    mapdata[map].starty = hy;

    const int total = MAP_MONSTER_CONF[map].minions + 1 > MAX_MONSTERS
                        ? MAX_MONSTERS : MAP_MONSTER_CONF[map].minions + 1;
    /* Boss an den vom Helden-Start am weitesten entfernten Spawn-Punkt */
    int bossIdx = 0;
    if (ns > 1) {
        double best = -1.0;
        for (int i = 1; i < ns; i++) {
            int x = 0, y = 0;
            MG_MapSpawnPos(map, i, &x, &y);
            double dx = (double)x - hx, dy = (double)y - hy;
            double d = dx*dx + dy*dy;
            if (d > best) { best = d; bossIdx = i; }
        }
    }
    {
        int bx = 0, by = 0;
        MG_MapSpawnPos(map, bossIdx, &bx, &by);
        AddMonster(map, 0, MONSTER_HUMAN, bx, by, 0, 1, 1,
                   MAP_MONSTER_CONF[map].bossAtk, MAP_MONSTER_CONF[map].bossHP);
    }
    for (int m = 1; m < total; m++) {
        int si = (m - 1) % ns;               /* Spawn-Punkte zyklisch nutzen */
        int x = 0, y = 0;
        MG_MapSpawnPos(map, si, &x, &y);
        unsigned int h = hash3((unsigned int)map, (unsigned int)m, (unsigned int)si);
        int jx = (int)(h % 301u) - 150;     /* +-150 px Jitter */
        int jy = (int)((h / 301u) % 301u) - 150;
        AddMonster(map, m, MONSTER_HUMAN, x + jx, y + jy, 0, 0, 1,
                   MAP_MONSTER_CONF[map].minionAtk, MAP_MONSTER_CONF[map].minionHP);
    }
}

/* Helden-Wegpunkte = Route des Layouts (Patrouillenweg durch die Map).
 * MAX_WAYPOINTS ist in game.c definiert; maps.c wird dort eingebettet. */
void InitMapWaypoints(int hero,int map) {
    int nr = MG_MapRouteCount(map);
    if (nr > MAX_WAYPOINTS) nr = MAX_WAYPOINTS;
    heroes[hero].waypoints = nr;
    heroes[hero].waypoint = 0;
    for (int i = 0; i < nr; i++) {
        int x = 0, y = 0;
        MG_MapRoutePos(map, i, &x, &y);
        heroWaypoints[hero][i].x = x;
        heroWaypoints[hero][i].y = y;
    }
}