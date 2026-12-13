/* =====================================================================
 * test_items.c - Unit-Tests für items.c (SDL-frei).
 * Deckt ab: Slot-Kompatibilität (Klassen-Filter), Angriffskraft
 * (Waffe ab -> 0), Held<->Inventar-Transfers, Inventar-Füllstand.
 * ===================================================================== */
#include "items.h"
#include <stdio.h>
#include <string.h>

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

    printf("\n%s (%d Fehler)\n", failures == 0 ? "ALLE TESTS BESTANDEN" : "TEST FEHLGESCHLAGEN", failures);
    return failures == 0 ? 0 : 1;
}