# TODO: Helden laufen gegen unsichtbare Hindernisse — GELÖST

Status: RESOLVED (2026-12-16)

## Anweisung (Nutzer)
- Debug-Ausgabe, die JEDE Collision der AI niederschreibt
- Spiel laufen lassen, Daten analysieren
- Jede AI-Collision ist "verdächtig" (Helden sollen nie gegen Wände laufen)

## Root Causes (in dieser Reihenfolge gefunden, alle behoben)
1. **Helden ohne View bekamen nie Chunks** — Map-Generierung lief nur für
   gesehene Helden. Fix: `MG_RequestView` pro Held im Hauptloop (game.c).
2. **int-Truncation tötet subpixel-Bewegung** — heroClass x/y und
   map monsterX/Y waren int; bei flachen Winkeln (dx=0.87/Frame) blieb x
   konstant. Fix: Positionen auf `double` (game.c, maps.c).
3. **3-Wege-Fallback war No-Op bei achsalignierter Bewegung** — der Zweig
   `else if (cY==0) { y = nextY; }` writbei reinem x-Move nichts (nextY==y).
   Fix: okY/okX-Checks nur bei echter Positionsänderung + Rescue-Snap ab 90
   stuck-Frames auf nächsten Graph-Knoten (game.c).
4. **MG_CollisionBox: map-lokale x-Koordinaten als chunk-lokale Indizes**
   (mapgen.c, der eigentliche Kern von "visual!=collision"): `crow[x]` mit
   x = map-lokal (z.B. 5609) statt chunk-lokal (x - xlo, z.B. 489) →
   Out-of-Bounds-Lesung in fremde Zeilen/Chunks → willkürlich "unpassierbar"
   AUF gerenderten Wegen. Symptom: Box-Query lieferte 19971 für eine
   65x65-Box (4225 px) — strukturell unmöglich, war der Beweis.
   Fix: `for (int x = a - xlo; x <= b - xlo; x++) total += crow[x];`
   Verifikation: tools/test_colpath liefert nachher 0 (vorher 19971);
   3000-Frame-Lauf: RESCUE=0, alle Helden frei (longest run 1..30, vor dem
   Fix bis 2455).

## lessons
- **Simulationen müssen den ECHTEN Spiel-Collisionspfad abfragen**
  (tools/test_colpath linked mapgen.c), nicht ihre eigene Kopie —
  test_stuck hatte eine korrekte eigene boxBlocked() und therefore false
  confidence (40/40 "green" während das Spiel friert).
- Werte > Fläche der Box = Indiz für Index-/Bounds-Bug, nicht für Terrain.
- headless-Logs per PANOPTAI_DEBUGCOLLISION=<datei>: CollDbg-CSV 20 Felder
  (frame,art,id,map,x,y,ziel,versuch,colDiag,colY,colX,state,stateAktuell,
  distNode,boxEcke00/10/01/11), MOV-Zeile 20 Felder, RESCUE-Zeile.

## Werkzeuge (neu, im Repo)
- tools/test_colpath.c — fragt den echten Spiel-Collisions-Cache an
  (SDL_Image-Stubs fürs Linken). Aufruf: test_colpath <map> <x> <y>
- tools/probe_freeze.c — Topologie + ASCII-Kollisions-Karte + Barrierenanalyse

## Offene Beobachtungen (nicht blockierend)
- Monster 9 (Map 3) hing 276 Frames an einer Stelle, dann befreit — Monster
  haben keinen Rescue-Snap; vorübergehend, akzeptiert.
- End-to-end-Verifikation von autoNextMap (Sieg -> Map+1) fehlt: braucht
  echten Kampfsieg; Code-Pfad geprüft (game.c:1902, 2044-2049), Button
  layout-verifiziert per Screenshot (Helden-Reiter, unten mittig).