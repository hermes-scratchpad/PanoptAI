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
    {26, "Halskette",       IT_AMULET,-1,   0, 0xFFD700 },
    {27, "Ring",            IT_RING,  -1,   0, 0xB76E79 },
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

int PlayerInvAdd(int itemID)
{
    if (itemID == 0) return -1;
    for (int i = 0; i < PLAYER_INV_SLOTS; i++) {
        if (PlayerInv[i] == 0) { PlayerInv[i] = itemID; return i; }
    }
    return -1; /* voll */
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