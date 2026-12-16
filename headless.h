#ifndef HEADLESS_H
#define HEADLESS_H

#include <stdio.h>

/* Headless-Test-Hooks fuer PanoptAI (Umgebungsvariablen).
 * Ohne gesetzte Variablen bleibt das Verhalten unverändert.
 *
 *   PANOPTAI_FRAMES=<n>    nach n Frames sauber beenden
 *   PANOPTAI_SHOT=<pfad>   Frame-Nr-Template fuer Screenshots; %d wird
 *                           durch die Frame-Nr ersetzt. Capture läuft über
 *                           SaveScreenshot() -> immer BMP-Inhalt.
 *   PANOPTAI_SHOT_AT=<l>   kommagetrennte Frame-Liste (Standard: 1)
 *
 * Die Hooks werden aus main.c (Headless_Init) und der Hauptschleife in
 * game.c (Headless_ShouldStop / Headless_PostFrame) benutzt. Sie liegen
 * bewusst NICHT in sdl_wrapper.c, damit die Wrapper-Dateien identisch zu
 * https://github.com/RonnyBarthmann/sdl_wrapper bleiben (sync-freundlich).
 */

void Headless_Init(void);          /* Umgebungsvariablen auswerten */
FILE *Headless_CollisionLog(void); /* PANOPTAI_DEBUGCOLLISION: Datei oder NULL */
int  Headless_StartView(void);     /* PANOPTAI_VIEW: 0=Vollbild 1=Raster 2=Helden, -1 = unsetzt */
long Headless_DebugChests(void);   /* PANOPTAI_DEBUGCHESTS: Kisten für UI-Check; 0 = aus */
int  Headless_PollDebugKey(long frame); /* PANOPTAI_DEBUGKEY(_AT): Test-Taste injizieren */
int  Headless_ShouldStop(void);    /* !=0, sobald das Frame-Limit erreicht ist */
void Headless_PostFrame(void);     /* nach FlipBuffers: zaehlen + ggf. capturen */

#endif /* HEADLESS_H */