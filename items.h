#ifndef ITEMS_H
#define ITEMS_H

/* =====================================================================
 * items.h - Item-Katalog + Ausruestung/Inventar-Logik (SDL-frei, testbar)
 *
 * Ausruestungs-Slots pro Held (14):
 *   0 Waffe  1 Sekundaerwaffe  2 Tasche  3 Fluegel  4 Helm
 *   5 Brustpanzer  6 Handschuhe  7 Schuhe  8 Halskette
 *   9 Ring 1  10 Ring 2  11 Flasche 1  12 Flasche 2  13 Flasche 3
 *
 * Die Flaschen-Slots (11-13) sind die bisherigen potionSlots: Item-ID 1 =
 * Leiltrank, 2 = Manatrank (Werte identisch zu POTION_Health/POTION_Mana
 * in game.c, deshalb funktioniert die Trank-Logik unverändert).
 * ===================================================================== */

#define EQUIP_SLOTS      14
#define EQ_WEAPON         0
#define EQ_SECONDARY      1
#define EQ_BAG            2
#define EQ_WINGS          3
#define EQ_HELM           4
#define EQ_CHEST          5
#define EQ_GLOVES         6
#define EQ_BOOTS          7
#define EQ_AMULET         8
#define EQ_RING1          9
#define EQ_RING2         10
#define EQ_BOTTLE1       11
#define EQ_BOTTLE2       12
#define EQ_BOTTLE3       13

#define PLAYER_INV_SLOTS  32

/* Heldenklassen (Werte müssen zu game.c passen; game.c include diese hier) */
#define CLASS_Knight 0
#define CLASS_Mage   1
#define CLASS_Archer 2

/* Item-Typen (Kategorie für Slot-Kompatibilität) */
#define IT_WEAPON          1   /* Waffen-Slots 0/1: nur zur Heldenklasse passend */
#define IT_BAG             2
#define IT_WINGS           3
#define IT_HELM            4
#define IT_CHEST           5
#define IT_GLOVES          6
#define IT_BOOTS           7
#define IT_AMULET          8
#define IT_RING            9
#define IT_POTION          10  /* Flaschen-Slots 11-13 */

#define ITEM_NONE           0
#define ITEM_LEITRANK       1   /* == POTION_Health (1) */
#define ITEM_MANATRANK       2   /* == POTION_Mana    (2) */
#define IT_LOOT             11  /* Kisten-Beute (stackbar, passt in keinen Equip-Slot) */

/* =====================================================================
 * Kisten-System: 6 Typen mit Seltenheits-Drop-Chancen.
 * Bei jedem Monster-Tod wird pro Typ unabhängig gewürfelt (p = 1/Nenner).
 * ===================================================================== */
#define CHEST_TIERS 6
#define CHEST_NORMAL     0   /* grau      1/10     */
#define CHEST_MAGICAL    1   /* blau      1/100    */
#define CHEST_RARE       2   /* gelb      1/1k     */
#define CHEST_UNIQUE     3   /* orange    1/10k    */
#define CHEST_BOSS       4   /* rot       1/100k   */
#define CHEST_LEGENDARY  5   /* rosa     1/1M     */

const char *ChestTierName(int tier);     /* UI-Name (VERSALIEN) */
int         ChestTierColor(int tier);    /* 0xRRGGBB */
long        ChestTierDenom(int tier);    /* Drop-Nenner (10, 100, ...) */
int         ChestLootItem(int tier, int which); /* Platzhalter-Item-ID (which 0|1) */

/* RNG (xorshift64, in items.c): Seed für reproduzierbare Tests; Default ist
 * fest -> Spielläufe bleiben deterministisch (wie das Spiel ohne srand). */
void ChestsSeed(unsigned seed);
/* Ein Monster-Tod: pro Tier unabhängig würfeln; nur unter Cap legen.
 * Gibt zurück, wie viele Kisten tatsächlich dazugekommen sind (0 = alles
 * verworfen, weil Cap erreicht). chests[] muss CHEST_TIERS entries haben. */
int  ChestsRollKill(int *chests, int cap);
int  ChestsTotal(const int *chests);
/* Alle Kisten eines Helden öffnen: pro Kiste zufällig ein Platzhalter-Item
 * des Tiers ins Spieler-Inventar (gestapelt), Zähler auf 0. Gibt Anzahl
 * geöffneter Kisten zurück. */
int  ChestsOpenHero(int *chests);

struct itemDef {
    int  id;
    const char *name;     /* UTF-8, deutsch */
    int  type;            /* IT_* */
    int  classReq;        /* -1 = jede Klasse, sonst CLASS_* (nur IT_WEAPON) */
    int  attack;          /* Angriffs-Bonus (nur Waffen relevant) */
    int  colorRGB;        /* 0xRRGGBB für Slot-Darstellung */
};

/* Katalog-Zugriff; id 0 = LEER. IDs 1,2 = Tränke (feste Werte!). */
const struct itemDef *ItemGet(int id);
int  ItemCount(void);

/* Passt Item in den Ausrüstungs-Slot `slot` des Helden der Klasse `heroClass`? */
int  ItemFitsSlot(int itemID, int slot, int heroClass);

/* Angriffskraft eines Helden mit Ausrüstung equip[14]:
 * nur der Waffen-Slot (0) zählt (Anforderung: Waffe ab -> Angriff 0). */
int  HeroAttackPower(const int *equip);

/* Spieler-Inventar (universelle Slots) */
int  PlayerInvAdd(int itemID);          /* erster freier Slot, -1 wenn voll */
int  PlayerInvGet(int slot);             /* Item-ID oder 0 */
void PlayerInvSet(int slot, int itemID);
int  PlayerInvCount(void);
void PlayerInvClear(void);
void PlayerInvSeedDefault(void);         /* Start-Inhalt fürs Ausprobieren */
/* Stapel-Support (Kisten-Beute): gleiche Item-IDs werden gestapelt. */
int  PlayerInvAddStacked(int itemID);   /* vorhandenen Stapel erhöhen oder
                                            freier Slot; -1 wenn voll */
int  PlayerInvGetStack(int slot);        /* Stapelgröße (1 wenn Einzel-Item) */

/* Transfer Held <-> Inventar. Gibt zurück, ob etwas verschoben wurde. */
int  TransferHeroToInv(int *equip, int slot);
int  TransferInvToHero(int *equip, int invSlot, int heroClass);

/* Deutscher Slot-Name für die UI (UTF-8) */
const char *EquipSlotName(int slot);

#endif /* ITEMS_H */