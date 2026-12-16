# TODO: Kisten-System

## Design (festgelegt)
- 6 Kisten-Typen: normal(grau 1/10), magisch(blau 1/100), selten(gelb 1/1000),
  einzigartig(orange 1/10k), boss(rot 1/100k), legendär(rosa 1/1M)
- Drop: bei jedem Monster-Tod wird PRO TIER unabhängig gewürfelt (p=1/Nenner).
  RNG in items.c (xorshift64, seedbar -> deterministische Tests, Spiel ohne srand).
- Cap pro Held: chestCap (game.conf, Default 10). Wenn Gesamt der offenen Kisten
  das Maximum erreicht -> weitere Drops verworfen. G öffnet alle -> Zähler reset.
- 12 Platzhalter-Items (2 pro Tier, IDs 30-41), Typ IT_LOOT=11, stackbar
  (PlayerInv-Stacks parallel zu PlayerInv).
- UI: Helden-Ansicht rechts: Kisten-Liste (6 Zeilen: Icon+Name+Anzahl) +
  Gesamt X/Y; Heldenliste (links): pro Zeile K:total/cap.
- Keys: G = alle Kisten öffnen. Debug-Env PANOPTAI_DEBUGCHESTS=<n> (Screenshot-Check).

## Aufgaben
- [x] Recherche: heroClass/MonsterDies/GetKey/DrawHeroesView/items.c kartiert
- [x] items.h/items.c: IT_LOOT, CHEST_TIERS, Chest-API, PlayerInv-Stacks
- [x] art.c: gen_icon_crate + IT_LOOT-Case
- [x] game.c: heroClass.chests, ClearHero, MonsterDies-Drop, G-Key, UI, chestCap-Config
- [x] game.conf: chestCap
- [x] tools/test_items.c: Kisten-Tests (Stats, Cap, Stacks, Öffnen)
- [x] Build + Tests + Headless-Screens (Helden-Ansicht) verifizieren
- [x] Commit + Push