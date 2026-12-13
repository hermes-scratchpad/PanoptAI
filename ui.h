#ifndef UI_H
#define UI_H

/* =====================================================================
 * ui.h -grundlegendes UI-Toolkit für PanoptAI (Sofort-Modus).
 *
 * Koordinaten: design-space 1920x1080 (wie die Click-Callbacks in
 * game.c). Inside MULTIPLIZIERT mit dem globalen Scale (renderHeight/1080).
 *
 * Klick-Modell: UI_Button() merkt sich Klicks in einer Queue
 * (UI_PushClick/PopClick); die Spiel-Logik konsamieren sie nach dem
 * Zeichnen -> View-Wechsel wirken ab dem nächsten Frame (kein
 * Mid-Frame-State-Chaos).
 * ===================================================================== */

void UI_Init(void);                    /* Font-Texturen bauen */
void UI_SetScale(double s);             /* design->device Faktor */
void UI_SetMouse(int x, int y);         /* design-space; -1 =.outside */

void UI_Panel(int x, int y, int w, int h, int colorRGB);   /* gefülltes Panel */
void UI_Frame(int x, int y, int w, int h, int t, int colorRGB); /* Rahmen, t=Dicke */
void UI_Text(int x, int y, int size, int colorRGB, const char *text);
int  UI_TextWidth(int size, const char *text);             /* design-px */
int  UI_Button(int x, int y, int w, int h, const char *label, int size, int id);
                                                          /* -> 1 wenn geklickt */
void UI_PushClick(int id);
int  UI_PopClick(void);                 /* -1 wenn leer */
void UI_ClearClicks(void);

/* Widget-Farben (für game.c) */
#define UI_BG_PANEL   0x232330
#define UI_ACCENT_EXT 0xFFD700
#define UI_TEXT_DIM   0x9090A8
#define UI_TEXT       0xF0F0F0
#define UI_ACCENT     0xFFD700

#endif /* UI_H */