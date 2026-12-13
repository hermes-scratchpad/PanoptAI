# UI-Feature TODO (Raster/Vollbild/Helden-Ansicht)

## Recherche
- [x] Code-Ueberblick: heroClass (game.c), manageMode (0=Vollbild,1=Raster), ClickCallback,
      Font nur Ziffern (assets/font: 0,47,48-57) -> eigener Bitmap-Font noetig (ui.c)
- [x] Design festgelegt (siehe unten)

## Design
- ViewMode: 0=VOLLBILD (alt manageMode=0), 1=RASTER (alt manageMode=1), 2=HELDEN (neu)
- MAX_HEROES 8 -> 16 (Heldenliste bis 16, 5 definiert); HeroCanvas lazy (EnsureHeroCanvas)
- heroClass: int equip[14] ersetzt potionSlots[3] (Slots 11-13 == Flaschen, Item-IDs
  1=Leiltrank,2=Manatrank passen zu POTION_Health/Mana=1/2 -> Logic bleibt)
- items.c: Item-Katalog (Typ, Klassen-Anforderung, Angriff), Kompatibilitaet,
  Spieler-Inventar (32 universelle Slots), Transfer-Logik (SDL-frei, testbar)
- ui.c/ui.h: Widget-Toolkit (Panel, Frame, Button mit Text, Text) + 5x8-Bitmap-Font
  (A-Z,0-9,AEOEUE/SS-Umlaute) als Textur-Cache; Klick = GetMousePressed-Flanke + Queue
- Angriffskraft = HeroAttackPower(equip) (Waffen-Slot leer -> 0); Projektil damage-Feld
- Raster: Top-Buttons VOLLBILD/RASTER/HELDEN, pro Zelle Held-Wechsel-Button,
  unten 4 Anordnungs-Buttons (Layout k -> Helden 4k..4k+3 mod n)
- Helden-Ansicht: links Held-Liste (16 Zeilen), Mitte 14 Equip-Slots, rechts Inventar 8x4
- Headless: PANOPTAI_VIEW=0|1|2 Start-Ansicht fuer Screenshot-Tests

## Implementierung
- [x] items.h/items.c (+CLASS_ARCHER-Tippfehler in items.c gefixt)
- [x] ui.h/ui.c (Font+Widgets); Font deterministisch per tools/test_font.c verifiziert
      (SDL-Stubs, ui.c inkludiert, Glyphen als ASCII dumped)
- [x] game.c Umbau (viewMode, equip[14], HeroAttackPower, 3 Views, Klick-Queue,
      Keys h/9, Lazy-Canvas, Maus-Design-Space vor Zeichnen)
- [x] headless.c/h PANOPTAI_VIEW + Headless_StartView()
- [x] Makefile (ui.c items.c, tools/test_items) + tools/test_items.c (44 Checks gruene)
- [x] Build, Unit-Tests, Screenshots aller 3 Views, Vision-Check (alles korrekt;
      kleine Texte in 1280px-Captures wirken matschig = Downsampling, nicht Font-Bug)

## Abschluss
- [x] Performance: view0 3.4s / view1 6.4s / view2 2.6s pro 120 Frames (--sw-threads 4)
- [ ] skill/memory update, Commit + Push