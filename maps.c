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
#include "maplayout.h"

#define MAX_MAPS MG_TOTAL_MAPS
#define MAX_MONSTERS 160

#define MONSTER_NULL 0
#define MONSTER_HUMAN 1

struct map {
    int startx;
    int starty;
    int hero;
    int angle;
    int monsterExist[MAX_MONSTERS];
    int monsterType[MAX_MONSTERS];
    double monsterX[MAX_MONSTERS];   /* DOUBLE s. heroClass.x (Truncation-Freeze) */
    double monsterY[MAX_MONSTERS];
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

/* Monster-Zusammensetzung pro BASIS-Map (Minions + ein Boss). Chapter 0..9
 * skaliert diese Werte über MG_ChapterDef (minionPct/atkPct/hpPct):
 * spätere Chapters = mehr und stärkere Monster. Spawn-Semantik
 * der funktionalen Node-Graph-Layouts: spawn[0] = Held-Start (Pfad-Anfang),
 * spawn[1] = Boss (Pfad-Ziel), spawn[2..] = Monster-Spawn-Punkte random
 * auf dem Wegnetz; dazu ein deterministischer Jitter (+-150 px), der die
 * Monster auf den 500px-Wegen hält (max. 212 px von der Mittellinie). */
static const struct {
    int minions;
    int bossAtk, bossHP;
    int minionAtk, minionHP;
} BASE_MONSTER_CONF[MG_MAPS_PER_CHAPTER] = {
    {  6,  10,  1000,  1,  100 },  /* 0 Village Vale      */
    { 36,  50,  1000, 10,  100 },  /* 1 City Blocks       */
    { 30,  50,  1000, 20,  100 },  /* 2 River Marches     */
    { 24, 100,  1000, 20,  100 },  /* 3 Hedge Labyrinth   */
    {  2, 100, 10000, 50, 2000 },  /* 4 Keep Lands        */
    { 18,  40,  2000,  8,  150 },  /* 5 Moor Fens         */
    { 28,  60,  1500, 12,  120 },  /* 6 Old Orchard       */
    { 12,  30,  1200,  5,  110 },  /* 7 Steppe Camp       */
    { 32,  80,  1800, 15,  160 },  /* 8 Ash Hollow        */
    { 40,  55,  1200, 10,  110 },  /* 9 Canal Towns       */
};

/* Chapter-Skalierung: effektive Monster-Werte für Map 0..99 */
static void MapMonsterConf(int map, int *minions, int *bossAtk, int *bossHP,
                           int *minionAtk, int *minionHP)
{
    int base = MG_MapBaseMap(map);
    const MG_ChapterDef *cd = MG_ChapterGet(MG_MapChapter(map));
    if (base < 0 || base >= MG_MAPS_PER_CHAPTER) base = 0;
    int mp = cd ? cd->minionPct : 100;
    int ap = cd ? cd->atkPct    : 100;
    int hp = cd ? cd->hpPct     : 100;
    *minions   = BASE_MONSTER_CONF[base].minions   * mp / 100;
    *bossAtk   = BASE_MONSTER_CONF[base].bossAtk   * ap / 100;
    *bossHP    = BASE_MONSTER_CONF[base].bossHP    * hp / 100;
    *minionAtk = BASE_MONSTER_CONF[base].minionAtk * ap / 100;
    *minionHP  = BASE_MONSTER_CONF[base].minionHP  * hp / 100;
    if (*minions < 0) *minions = 0;
}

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

    int minions, bossAtk, bossHP, minionAtk, minionHP;
    MapMonsterConf(map, &minions, &bossAtk, &bossHP, &minionAtk, &minionHP);
    const int total = minions + 1 > MAX_MONSTERS
                        ? MAX_MONSTERS : minions + 1;
    /* Boss am Pfad-Ziel (spawn 1 = Ziel-Node des Node-Graphen) */
    int bossIdx = ns > 1 ? 1 : 0;
    {
        int bx = 0, by = 0;
        MG_MapSpawnPos(map, bossIdx, &bx, &by);
        AddMonster(map, 0, MONSTER_HUMAN, bx, by, 0, 1, 1,
                   bossAtk, bossHP);
    }
    for (int m = 1; m < total; m++) {
        /* Monster random auf dem Wegnetz: Spawn-Punkte ab Index 2, zyklisch */
        int si = ns > 2 ? 2 + ((m - 1) % (ns - 2)) : 0;
        int x = 0, y = 0;
        MG_MapSpawnPos(map, si, &x, &y);
        unsigned int h = hash3((unsigned int)map, (unsigned int)m, (unsigned int)si);
        int jx = (int)(h % 301u) - 150;     /* +-150 px Jitter */
        int jy = (int)((h / 301u) % 301u) - 150;
        AddMonster(map, m, MONSTER_HUMAN, x + jx, y + jy, 0, 0, 1,
                   minionAtk, minionHP);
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