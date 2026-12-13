/* =====================================================================
 * test_items.c - Unit-Tests für items.c (SDL-frei).
 * Deckt ab: Slot-Kompatibilität (Klassen-Filter), Angriffskraft
 * (Waffe ab -> 0), Held<->Inventar-Transfers, Inventar-Füllstand.
 * ===================================================================== */
#include "items.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

static int failures = 0;

#define CHECK(cond, msg, ...) do { \
    if (!(cond)) { failures++; printf("FAIL: " msg "\n", ##__VA_ARGS__); } \
    else { printf("ok:   " msg "\n", ##__VA_ARGS__); } \
} while (0)

int main(void)
{
    int equip[EQUIP_SLOTS];

    /* ---- Katalog ---- */
    CHECK(ItemGet(0) != NULL && ItemGet(0)->id == 0, "ItemGet(0) = LEER");
    CHECK(ItemGet(1) != NULL && ItemGet(1)->id == 1, "ItemGet(1) = Leiltrank");
    CHECK(ItemGet(2) != NULL && ItemGet(2)->id == 2, "ItemGet(2) = Manatrank");
    CHECK(ItemGet(999) == NULL, "ItemGet(999) = NULL (unbekannt)");
    CHECK(ItemCount() >= 14, "ItemCount >= 14 (%d)", ItemCount());

    /* ---- Slot-Kompatibilität: Waffen nur für eigene Klasse ---- */
    CHECK(ItemFitsSlot(10, EQ_WEAPON, CLASS_Knight) == 1, "Schwert passt Ritter-Waffe");
    CHECK(ItemFitsSlot(10, EQ_WEAPON, CLASS_Mage)   == 0, "Schwert passt NICHT Magier-Waffe");
    CHECK(ItemFitsSlot(10, EQ_WEAPON, CLASS_Archer) == 0, "Schwert passt NICHT Bogenschütze-Waffe");
    CHECK(ItemFitsSlot(11, EQ_WEAPON, CLASS_Mage)   == 1, "Stab passt Magier-Waffe");
    CHECK(ItemFitsSlot(12, EQ_WEAPON, CLASS_Archer) == 1, "Bogen passt Bogenschütze-Waffe");
    CHECK(ItemFitsSlot(10, EQ_SECONDARY, CLASS_Knight) == 1, "Schwert passt Ritter-Sekundärwaffe");
    CHECK(ItemFitsSlot(11, EQ_SECONDARY, CLASS_Knight) == 0, "Stab passt NICHT Ritter-Sekundärwaffe");

    /* ---- Slot-Kompatibilität: Tränke nur in Flaschen ---- */
    CHECK(ItemFitsSlot(1, EQ_BOTTLE1, CLASS_Knight) == 1, "Leiltrank passt Flasche 1");
    CHECK(ItemFitsSlot(2, EQ_BOTTLE3, CLASS_Mage)   == 1, "Manatrank passt Flasche 3");
    CHECK(ItemFitsSlot(1, EQ_WEAPON, CLASS_Knight)  == 0, "Leiltrank passt NICHT Waffe");
    CHECK(ItemFitsSlot(1, EQ_HELM, CLASS_Knight)    == 0, "Leiltrank passt NICHT Helm");

    /* ---- Slot-Kompatibilität: generische Teile ---- */
    CHECK(ItemFitsSlot(22, EQ_HELM, CLASS_Knight) == 1, "Eishelm passt Helm");
    CHECK(ItemFitsSlot(27, EQ_RING1, CLASS_Mage)  == 1, "Ring passt Ring 1");
    CHECK(ItemFitsSlot(27, EQ_RING2, CLASS_Archer)== 1, "Ring passt Ring 2");
    CHECK(ItemFitsSlot(20, EQ_BAG, CLASS_Knight)  == 1, "Tasche passt Tasche");
    CHECK(ItemFitsSlot(23, EQ_CHEST, CLASS_Mage)  == 1, "Brustpanzer passt Brustpanzer");
    CHECK(ItemFitsSlot(0, EQ_HELM, CLASS_Knight)  == 0, "LEER passt nie");

    /* ---- Angriffskraft: Waffe ab -> 0 ---- */
    memset(equip, 0, sizeof(equip));
    CHECK(HeroAttackPower(equip) == 0, "ohne Waffe: Angriff 0");
    equip[EQ_WEAPON] = 10;
    CHECK(HeroAttackPower(equip) == 120, "Schwert: Angriff 120");
    equip[EQ_WEAPON] = 11;
    CHECK(HeroAttackPower(equip) == 200, "Stab: Angriff 200");
    equip[EQ_WEAPON] = 12;
    CHECK(HeroAttackPower(equip) == 100, "Bogen: Angriff 100");
    equip[EQ_WEAPON] = 0;
    CHECK(HeroAttackPower(equip) == 0, "Waffe entfernt: Angriff wieder 0");

    /* ---- Held <-> Inventar ---- */
    PlayerInvClear();
    memset(equip, 0, sizeof(equip));
    equip[EQ_WEAPON] = 10;                 /* Ritter startet mit Schwert */
    equip[EQ_BOTTLE1] = 1;
    equip[EQ_BOTTLE2] = 2;
    equip[EQ_BOTTLE3] = 2;

    /* Waffe ab -> Inventar */
    CHECK(TransferHeroToInv(equip, EQ_WEAPON) == 1, "Waffe -> Inventar");
    CHECK(equip[EQ_WEAPON] == 0, "Waffen-Slot leer nach Transfer");
    CHECK(HeroAttackPower(equip) == 0, "Angriff 0 nach Waffe-ab");
    CHECK(PlayerInvGet(0) == 10, "Schwert liegt in Inventar-Slot 0");

    /* Inventar -> falscher Held (Klassen-Filter): Stab passt nicht in Ritter */
    PlayerInvSet(1, 11);                   /* Stab ins Inventar */
    CHECK(TransferInvToHero(equip, 1, CLASS_Knight) == 0, "Stab wird vom Ritter abgelehnt");
    CHECK(PlayerInvGet(1) == 11, "Stab bleibt im Inventar");
    CHECK(TransferInvToHero(equip, 1, CLASS_Mage) == 1, "Stab passt zum Magier");
    CHECK(equip[EQ_WEAPON] == 11, "Magier trägt Stab");
    CHECK(HeroAttackPower(equip) == 200, "Magier-Angriff 200");

    /* Trank aus Inventar -> Flaschen-Slot (erst einen Slot leeren:
     * alle 3 Flaschen sind voll, der Filter muss also korrekt ablehnen) */
    CHECK(TransferHeroToInv(equip, EQ_BOTTLE1) == 1, "Flasche 1 geleert");
    PlayerInvSet(2, 2);                     /* Manatrank */
    CHECK(TransferInvToHero(equip, 2, CLASS_Knight) == 1, "Manatrank -> Ritter-Flasche");
    CHECK(equip[EQ_BOTTLE1] == 2, "Manatrank in Flasche 1");

    /* Inventar voll -> Transfer scheitert */
    PlayerInvClear();
    for (int i = 0; i < PLAYER_INV_SLOTS; i++) PlayerInvSet(i, 1);
    CHECK(PlayerInvCount() == PLAYER_INV_SLOTS, "Inventar voll");
    memset(equip, 0, sizeof(equip));
    CHECK(TransferHeroToInv(equip, EQ_HELM) == 0, "leerer Helm-Slot: nichts zu transferieren");
    equip[EQ_HELM] = 22;
    CHECK(TransferHeroToInv(equip, EQ_HELM) == 0, "Inventar voll -> Transfer scheitert");
    CHECK(equip[EQ_HELM] == 22, "Item bleibt im Ausrüstungsslot");

    /* ---- Slot-Namen ---- */
    CHECK(strcmp(EquipSlotName(EQ_WEAPON), "Waffe") == 0, "Slot-Name Waffe");
    CHECK(strcmp(EquipSlotName(EQ_SECONDARY), "Sekundärwaffe") == 0, "Slot-Name Sekundärwaffe");
    CHECK(strcmp(EquipSlotName(EQ_BOTTLE3), "Flasche 3") == 0, "Slot-Name Flasche 3");
    CHECK(EquipSlotName(-1) != NULL && EquipSlotName(EQUIP_SLOTS) != NULL, "Slot-Name außerhalb -> ?");

    /* ---- Kisten: Katalog (12 Platzhalter-Items, 2 pro Tier) ---- */
    for (int t = 0; t < CHEST_TIERS; t++) {
        int id0 = ChestLootItem(t, 0), id1 = ChestLootItem(t, 1);
        CHECK(id0 == 30 + t * 2 && id1 == id0 + 1, "Loot-ID-Paar Tier %d", t);
        const struct itemDef *d0 = ItemGet(id0), *d1 = ItemGet(id1);
        CHECK(d0 && d0->type == IT_LOOT, "Loot %d ist IT_LOOT", id0);
        CHECK(d1 && d1->type == IT_LOOT, "Loot %d ist IT_LOOT", id1);
        /* Loot passt in KEINEN Ausrüstungs-Slot */
        int fits = 0;
        for (int s = 0; s < EQUIP_SLOTS; s++)
            if (ItemFitsSlot(id0, s, CLASS_Knight)) fits++;
        CHECK(fits == 0, "Loot %d passt in keinen Equip-Slot", id0);
    }
    CHECK(ChestTierDenom(CHEST_NORMAL) == 10 && ChestTierDenom(CHEST_MAGICAL) == 100 &&
          ChestTierDenom(CHEST_RARE) == 1000 && ChestTierDenom(CHEST_UNIQUE) == 10000 &&
          ChestTierDenom(CHEST_BOSS) == 100000 && ChestTierDenom(CHEST_LEGENDARY) == 1000000,
          "Drop-Nenner 10/100/1k/10k/100k/1M");
    CHECK(ChestTierName(CHEST_NORMAL) != NULL && ChestTierColor(CHEST_LEGENDARY) == 0xFF69B4,
          "Tier-Name/Farbe verfügbar");

    /* ---- Kisten: Drop-Statistik (seeded, deterministisch) ---- */
    ChestsSeed(12345u);
    {
        int chests[CHEST_TIERS] = {0};
        const long N = 2000000;
        for (long i = 0; i < N; i++) ChestsRollKill(chests, 0); /* cap 0 = unbegrenzt */
        long expect[CHEST_TIERS];
        for (int t = 0; t < CHEST_TIERS; t++) expect[t] = N / ChestTierDenom(t);
        /* Toleranz: max(±15%, Poisson-Rauschen 3σ+2) — bei kleinen Expected
         * Werten (legendär: 2 pro 2M Tods) dominiert die Statistik-Streuung. */
        for (int t = 0; t < CHEST_TIERS; t++) {
            long tol = expect[t] / 5;
            long pois = (long)(3.0 * sqrt((double)expect[t]) + 2.0);
            if (pois > tol) tol = pois;
            CHECK(chests[t] >= expect[t] - tol && chests[t] <= expect[t] + tol,
                  "Drop-Rate Tier %d: %ld ~ erwartet %ld (±%ld)", t, (long)chests[t], expect[t], tol);
        }
    }

    /* ---- Kisten: Cap wird erzwungen ---- */
    ChestsSeed(999u);
    {
        int chests[CHEST_TIERS] = {0};
        const int CAP = 10;
        for (int i = 0; i < 100000; i++) ChestsRollKill(chests, CAP);
        CHECK(ChestsTotal(chests) == CAP, "Cap erzwungen: Gesamt == %d (ist %d)", CAP, ChestsTotal(chests));
    }

    /* ---- Kisten: Öffnen -> gestapelte Items im Inventar ---- */
    PlayerInvClear();
    ChestsSeed(7u);
    {
        int chests[CHEST_TIERS] = {0};
        chests[CHEST_NORMAL] = 50;
        chests[CHEST_MAGICAL] = 20;
        chests[CHEST_RARE] = 5;
        int opened = ChestsOpenHero(chests);
        CHECK(opened == 75, "Öffnen: 75 Kisten -> 75 Items (ist %d)", opened);
        CHECK(ChestsTotal(chests) == 0, "Öffnen: Zähler auf 0");
        /* Alle Beute-Items sind IT_LOOT und gestapelt */
        int lootSlots = 0, stacked = 0, maxStack = 0;
        for (int s = 0; s < PLAYER_INV_SLOTS; s++) {
            int id = PlayerInvGet(s);
            if (id == 0) continue;
            const struct itemDef *d = ItemGet(id);
            CHECK(d && d->type == IT_LOOT, "Inventar-Slot %d = IT_LOOT", s);
            int st = PlayerInvGetStack(s);
            CHECK(st >= 1, "Stapel >= 1");
            if (st > 1) stacked++;
            if (st > maxStack) maxStack = st;
            lootSlots++;
        }
        CHECK(lootSlots <= PLAYER_INV_SLOTS, "Loot-Slots <= Inventargröße");
        CHECK(stacked > 0 && maxStack > 1, "Stapelung wirkt (max. Stapel %d)", maxStack);
        /* 75 Items auf max. 12 verschiedenen IDs -> Mindestens ein Stapel > 1 (Pigeonhole) */
        CHECK(maxStack >= 7, "75 Items auf <=12 IDs -> max. Stapel >= 7 (ist %d)", maxStack);
    }

    /* ---- Kisten: Inventar voll -> Öffnen bleibt erhalten ---- */
    PlayerInvClear();
    for (int i = 0; i < PLAYER_INV_SLOTS; i++) PlayerInvSet(i, 1); /* voll mit Tränken */
    {
        int chests[CHEST_TIERS] = {0};
        chests[CHEST_NORMAL] = 5;
        int opened = ChestsOpenHero(chests);
        CHECK(opened == 0, "Volles Inventar: keine Kiste öffnet (ist %d)", opened);
        CHECK(chests[CHEST_NORMAL] == 5, "Kisten bleiben liegen bei vollem Inventar");
    }
    PlayerInvClear();

    printf("\n%s (%d Fehler)\n", failures == 0 ? "ALLE TESTS BESTANDEN" : "TEST FEHLGESCHLAGEN", failures);
    return failures == 0 ? 0 : 1;
}