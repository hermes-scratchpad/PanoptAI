# TODO: Alle Grafiken software-generieren, assets/ löschen — FERTIG

## Recherche
- [x] assets-Inventar (48 Dateien): font/ (13 Glyphen 128x256), weapons (sword/staff/bow/arrow/arc_arrow 512x512),
      head 256x256, handL/R 64x64, wings 512x512, monsters/human 128x128,
      bg/bgHero 1920x1080, canvas 2x2, target 32x32, icons 256x256, skills 256x256, potions 256/512
- [x] Nutzungsstellen in game.c gemappt (LoadTextures Z.1539, LoadFont Z.1443, Item-Icons in DrawHeroesView)

## Design
- [x] art.h/art.c: prozedurale Textur-Generatoren (RGBA-Puffer -> CreateImageFromPixels),
      Pixel-Vertrag PX(r,g,b,a)=(a<<24)|(b<<16)|(g<<8)|R (Little-Endian = RGBA-Bytes)
- [x] game.c: LOAD-Makro -> ArtGet(name); alle assets-Pfade raus; LoadFont -> ArtGlyph(0..255)
- [x] Item-Icons generieren (ArtItemIcon(id): Tränke, Waffen, Rüstung, Schmuck, Pfeile) und
      in DrawHeroesView statt flacher Farbquadrate gezeichnet
- [x] assets/ gelöscht (48 Dateien), .gitignore ergänzt (art_dump/, *.ppm, stub*.log), Makefile: tools/test_art

## Verifikation
- [x] Build 0 Fehler; test_items 44 Checks, test_layouts 5/5, test_art 70 Texturen/0 Fehler
- [x] Montage-Vision-Check: sprites/icons/misc alle erkennbar (shots/art_*.png)
- [x] In-Game-Check ohne assets/: shots/final_view2_zoom.png zeigt gezeichnete Item-Icons
- [x] Commit + Push

## Offener Befund (nicht durch diese Änderung verursacht)
- Map-Chunks rendern headless aktuell NICHT (view0/1 zeigen Void): tritt auch mit
  komplett originalem game.c+Makefile auf (B3-Test) => umgebungs-/binarylayoutsabhängige
  Anomalie der SW-Pipeline (Void-Farbe peach vs. R/B-getauscht je nach Build), unabhängig
  von art.c/ArtGet. Separat zu untersuchen.
- UPDATE: headless-BMPs enthalten die Scene nur in der linken oberen 256×256-Ecke
  (SW-Fenstersurface clamped); der Rest ist schwarzes Padding. Verifikation via
  Crop+8x-UpScale (funktioniert, siehe shots_new/z_*.png). Nicht regressionsursächlich.

## UI-Feedback-Runde (Commit 2e28494) — FERTIG
- [x] Flügel gespiegelt: gen_wing side0 fächert unten-links, side1 unten-rechts
- [x] Blick/Waffen nach oben (-y): rot90ccw auf head/sword/staff/bow (Original-Konvention)
- [x] Helden-UI-Flaschen nutzen ArtItemIcon (Inventar-Qualität) statt flacher Modelle
- [x] Skill-Buchstaben verkleinert (80×96-Box), Skill-Icons darunter sichtbar
- [x] art_text: Seitenabstand cw/4 => Lücken bei SIEG!/NIEDERLAGE
- [x] Raster-/Helden-Ansicht: Hintergrund FillRect(30,30,42) statt CanvasBG-Textur
      (sdl_wrapper_sw rendert grosse opaque FromPixels-Texturen auf Render-Targets weiss)
- [x] Verifikation: Vision-Crops (z_hero_f1, z_row, won_band, z_w1) + test_art/test_items/
      test_layouts 0 Fehler; Commit 2e28494 gepusht (origin/main)