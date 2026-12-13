/* =====================================================================
 * items.c - Item-Katalog + Ausrüstungs-/Inventar-Logik (SDL-frei).
 *
 * Design:
 *  - Item-IDs sind fixes Layout: 1=Leiltrank, 2=Manatrank (identisch zu
 *    POTION_Health/POTION_Mana in game.c), 10-12 = Klassenwaffen,
 *    20+ = generische Ausrüstungsteile.
 *  - Waffen-Slots (0/1) akzeptieren nur Waffen der eigenen Heldenklasse.
 *  - Flaschen-Slots (11-13) akzeptieren nur Tränke.
 *  - Angriffskraft = Angriff der Waffe im Slot 0 (leer -> 0).
 * ===================================================================== */

#include "items.h"
#include <string.h>

/* =====================================================================
 * Kisten-RNG: xorshift64. Default-Seed ist fest -> deterministische
 * Spielläufe (das Spiel ruft wie bisher kein srand auf). Tests seeden
 * explizit über ChestsSeed().
 * ===================================================================== */
static unsigned long long g_chestRng = 0x9E3779B97F4A7C15ULL;

void ChestsSeed(unsigned seed)
{
    g_chestRng = (unsigned long long)seed ? (unsigned long long)seed : 1;
}

static unsigned long long chest_rand64(void)
{
    unsigned long long x = g_chestRng;
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    g_chestRng = x ? x : 1;
    return g_chestRng;
}

/* =====================================================================
 * Kisten-Typen: Name, Farbe, Drop-Nenner (1/Drop-Chance pro Tod)
 * ===================================================================== */
static const struct { const char *name; int color; long denom; } ChestTiers[CHEST_TIERS] = {
    { "NORMALE",     0x909090, 10L },
    { "MAGISCHE",    0x4488FF, 100L },
    { "SELTENE",     0xFFD700, 1000L },
    { "EINZIGARTIGE",0xFF8800, 10000L },
    { "BOSS",        0xE03030, 100000L },
    { "LEGENDAERE",  0xFF69B4, 1000000L },
};

const char *ChestTierName(int tier)
{
    if (tier < 0 || tier >= CHEST_TIERS) return "?";
    return ChestTiers[tier].name;
}

int ChestTierColor(int tier)
{
    if (tier < 0 || tier >= CHEST_TIERS) return 0x000000;
    return ChestTiers[tier].color;
}

long ChestTierDenom(int tier)
{
    if (tier < 0 || tier >= CHEST_TIERS) return 1;
    return ChestTiers[tier].denom;
}

/* Platzhalter-Beute-Items: 2 pro Tier, IDs 30..41 (30+2*tier+which).
 * Namen + Farben unten im Item-Katalog (IT_LOOT). */
int ChestLootItem(int tier, int which)
{
    if (tier < 0 || tier >= CHEST_TIERS) return 0;
    which &= 1;
    return 30 + tier * 2 + which;
}

int ChestsTotal(const int *chests)
{
    int n = 0;
    for (int t = 0; t < CHEST_TIERS; t++) n += chests[t];
    return n;
}

int ChestsRollKill(int *chests, int cap)
{
    int added = 0;
    int total = ChestsTotal(chests);
    for (int t = 0; t < CHEST_TIERS; t++) {
        long denom = ChestTiers[t].denom;
        if ((long)(chest_rand64() % (unsigned long long)denom) == 0) {
            if (cap <= 0 || total < cap) {   /* Cap erreicht -> Drop verwerfen */
                chests[t]++;
                total++;
                added++;
            }
        }
    }
    return added;
}

int ChestsOpenHero(int *chests)
{
    int opened = 0;
    for (int t = 0; t < CHEST_TIERS; t++) {
        while (chests[t] > 0) {
            int which = (int)(chest_rand64() & 1);
            int id = ChestLootItem(t, which);
            if (PlayerInvAddStacked(id) < 0) break; /* Inventar voll -> Kiste bleibt liegen */
            chests[t]--;
            opened++;
        }
    }
    return opened;
}

static const struct itemDef ItemCatalog[] = {
    { 0, "LEER",            0,        -1,   0, 0x000000 },
    { 1, "Leiltrank",       IT_POTION,-1,   0, 0xCC3333 },
    { 2, "Manatrank",       IT_POTION,-1,   0, 0x3366CC },
    {10, "Schwert",         IT_WEAPON, CLASS_Knight, 120, 0xC0C0C0 },
    {11, "Stab",            IT_WEAPON, CLASS_Mage,   200, 0x8B5A2B },
    {12, "Bogen",           IT_WEAPON, CLASS_Archer, 100, 0x9ACD32 },
    {20, "Tasche",          IT_BAG,   -1,   0, 0x8B6F47 },
    {21, "Flügel",          IT_WINGS, -1,   0, 0xE6E6FA },
    {22, "Eishelm",         IT_HELM,  -1,   0, 0x708090 },
    {23, "Brustpanzer",     IT_CHEST, -1,   0, 0x4682B4 },
    {24, "Handschuhe",       IT_GLOVES,-1,   0, 0x6B4226 },
    {25, "Schuhe",          IT_BOOTS, -1,   0, 0x3B2F2F },
    { 26, "Halskette",       IT_AMULET,-1,   0, 0xFFD700 },
    { 27, "Ring",            IT_RING,  -1,   0, 0xB76E79 },
    /* Kisten-Beute (Platzhalter, 2 pro Tier, stackbar): IDs 30..41 */
    { 30, "Normale Beute I",       IT_LOOT, -1, 0, 0x909090 },
    { 31, "Normale Beute II",      IT_LOOT, -1, 0, 0x909090 },
    { 32, "Magische Beute I",      IT_LOOT, -1, 0, 0x4488FF },
    { 33, "Magische Beute II",     IT_LOOT, -1, 0, 0x4488FF },
    { 34, "Seltene Beute I",       IT_LOOT, -1, 0, 0xFFD700 },
    { 35, "Seltene Beute II",      IT_LOOT, -1, 0, 0xFFD700 },
    { 36, "Einzigartige Beute I",  IT_LOOT, -1, 0, 0xFF8800 },
    { 37, "Einzigartige Beute II", IT_LOOT, -1, 0, 0xFF8800 },
    { 38, "Boss-Beute I",          IT_LOOT, -1, 0, 0xE03030 },
    { 39, "Boss-Beute II",         IT_LOOT, -1, 0, 0xE03030 },
    { 40, "Legendäre Beute I",     IT_LOOT, -1, 0, 0xFF69B4 },
    { 41, "Legendäre Beute II",    IT_LOOT, -1, 0, 0xFF69B4 },
};
#define ITEM_CATALOG_COUNT ((int)(sizeof(ItemCatalog)/sizeof(ItemCatalog[0])))

const struct itemDef *ItemGet(int id)
{
    for (int i = 0; i < ITEM_CATALOG_COUNT; i++) {
        if (ItemCatalog[i].id == id) return &ItemCatalog[i];
    }
    return NULL; /* unbekannte ID -> wie LEER behandeln */
}

int ItemCount(void) { return ITEM_CATALOG_COUNT; }

/* Erwarteter Item-Typ pro Ausrüstungs-Slot */
static int SlotItemType(int slot)
{
    switch (slot) {
        case EQ_WEAPON: case EQ_SECONDARY: return IT_WEAPON;
        case EQ_BAG:    return IT_BAG;
        case EQ_WINGS:  return IT_WINGS;
        case EQ_HELM:   return IT_HELM;
        case EQ_CHEST:  return IT_CHEST;
        case EQ_GLOVES: return IT_GLOVES;
        case EQ_BOOTS:  return IT_BOOTS;
        case EQ_AMULET: return IT_AMULET;
        case EQ_RING1: case EQ_RING2: return IT_RING;
        case EQ_BOTTLE1: case EQ_BOTTLE2: case EQ_BOTTLE3: return IT_POTION;
    }
    return -1;
}

int ItemFitsSlot(int itemID, int slot, int heroClass)
{
    const struct itemDef *it = ItemGet(itemID);
    if (!it || it->id == 0) return 0;
    if (slot < 0 || slot >= EQUIP_SLOTS) return 0;
    int want = SlotItemType(slot);
    if (it->type == IT_WEAPON) {
        /* Waffen-Slots: nur Waffen, die zur Heldenklasse passen */
        if (want != IT_WEAPON) return 0;
        return (it->classReq == -1 || it->classReq == heroClass);
    }
    return (it->type == want);
}

int HeroAttackPower(const int *equip)
{
    const struct itemDef *w = ItemGet(equip[EQ_WEAPON]);
    if (!w || w->id == 0) return 0;   /* keine Waffe -> Angriff 0 */
    return w->attack;
}

/* ---- Spieler-Inventar (universelle Slots) ---- */
static int PlayerInv[PLAYER_INV_SLOTS];
static int PlayerInvStack[PLAYER_INV_SLOTS];   /* parallel: Stapelgröße */

int PlayerInvAdd(int itemID)
{
    if (itemID == 0) return -1;
    for (int i = 0; i < PLAYER_INV_SLOTS; i++) {
        if (PlayerInv[i] == 0) { PlayerInv[i] = itemID; PlayerInvStack[i] = 1; return i; }
    }
    return -1; /* voll */
}

/* Kisten-Beute: gleiche Item-IDs stapeln; sonst erster freier Slot. */
int PlayerInvAddStacked(int itemID)
{
    if (itemID == 0) return -1;
    for (int i = 0; i < PLAYER_INV_SLOTS; i++) {
        if (PlayerInv[i] == itemID) { PlayerInvStack[i]++; return i; }
    }
    return PlayerInvAdd(itemID);
}

int PlayerInvGetStack(int slot)
{
    if (slot < 0 || slot >= PLAYER_INV_SLOTS) return 0;
    if (PlayerInv[slot] == 0) return 0;
    return PlayerInvStack[slot] > 0 ? PlayerInvStack[slot] : 1;
}

int PlayerInvGet(int slot)
{
    if (slot < 0 || slot >= PLAYER_INV_SLOTS) return 0;
    return PlayerInv[slot];
}

void PlayerInvSet(int slot, int itemID)
{
    if (slot < 0 || slot >= PLAYER_INV_SLOTS) return;
    PlayerInv[slot] = itemID;
    PlayerInvStack[slot] = (itemID != 0) ? 1 : 0;
}

int PlayerInvCount(void)
{
    int n = 0;
    for (int i = 0; i < PLAYER_INV_SLOTS; i++) if (PlayerInv[i] != 0) n++;
    return n;
}

void PlayerInvClear(void)
{
    memset(PlayerInv, 0, sizeof(PlayerInv));
    memset(PlayerInvStack, 0, sizeof(PlayerInvStack));
}

void PlayerInvSeedDefault(void)
{
    PlayerInvClear();
    /* reserve-Waffen aller Klassen + etwas generisches zum Ausprobieren */
    PlayerInvAdd(10); /* Schwert  */
    PlayerInvAdd(11); /* Stab     */
    PlayerInvAdd(12); /* Bogen    */
    PlayerInvAdd(22); /* Eishelm  */
    PlayerInvAdd(27); /* Ring     */
    PlayerInvAdd(20); /* Tasche   */
    PlayerInvAdd(1);  /* Leiltrank*/
    PlayerInvAdd(2);  /* Manatrank*/
}

/* ---- Transfers ---- */

/* Held -> Inventar: Item aus Slot entfernen, in ersten freien Inventar-Slot.
 * Gibt 1 zurück wenn verschoben, 0 wenn leer oder Inventar voll. */
int TransferHeroToInv(int *equip, int slot)
{
    if (slot < 0 || slot >= EQUIP_SLOTS) return 0;
    int id = equip[slot];
    if (id == 0) return 0;
    int inv = PlayerInvAdd(id);
    if (inv < 0) return 0;
    equip[slot] = 0;
    return 1;
}

/* Inventar -> Held: Item in ersten passenden Slot des Helden (Klassen-Filter).
 * Gibt 1 zurück wenn angelegt, 0 wenn leer oder nichts passt. */
int TransferInvToHero(int *equip, int invSlot, int heroClass)
{
    if (invSlot < 0 || invSlot >= PLAYER_INV_SLOTS) return 0;
    int id = PlayerInvGet(invSlot);
    if (id == 0) return 0;
    for (int s = 0; s < EQUIP_SLOTS; s++) {
        if (equip[s] != 0) continue;
        if (ItemFitsSlot(id, s, heroClass)) {
            equip[s] = id;
            PlayerInvSet(invSlot, 0);
            return 1;
        }
    }
    return 0;
}

static const char *SlotNames[EQUIP_SLOTS] = {
    "Waffe", "Sekundärwaffe", "Tasche", "Flügel", "Helm",
    "Brustpanzer", "Handschuhe", "Schuhe", "Halskette",
    "Ring 1", "Ring 2", "Flasche 1", "Flasche 2", "Flasche 3",
};

const char *EquipSlotName(int slot)
{
    if (slot < 0 || slot >= EQUIP_SLOTS) return "?";
    return SlotNames[slot];
}