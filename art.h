#ifndef ART_H
#define ART_H

/* =====================================================================
 * art.h - Prozedurale Texturen für PanoptAI.
 *
 * ALLE Grafiken des Spiels werden hier in Software erzeugt (keine
 * Dateien). Erzeugte Texturen werden über den Wrapper hochgeladen
 * (CreateImageFromPixels) und nach Name gecacht.
 *
 * Pixel-Format der internen Buffer: uint32 = (A<<24)|(B<<16)|(G<<8)|R,
 * was auf Little-Endian genau der Speicherreihenfolge R,G,B,A entspricht
 * (SDL_PIXELFORMAT_RGBA32, Rmask=0x000000FF) - das erwartet
 * CreateImageFromPixels() direkt, ohne Konvertierung.
 * ===================================================================== */

/* Benannte Textur erzeugen (oder Cache-Lieferung). 0 = fehlgeschlagen.
 * Namen: "sword","staff","bow","arrow","arc_arrow","head","handL","handR",
 * "wingL","wingR","monster","canvas","bg","bgHero","target","autopilot_on",
 * "autopilot_off","bar","life","mana","tiled","fullscreen","won","lost",
 * "skill_Q".."skill_R","skill_5","skill_BG","skill_active","skill_spray",
 * "skill_circle","skill_shotgun","skill_None","potion_1".."potion_3",
 * "potion_BG","potion_None","potion_empty","potion_red","potion_green",
 * "potion_blue", "font_*" (siehe ArtGlyph). */
int ArtGet(const char *name);

/* 128x256 Font-Glyphe für Codepoint ch (Ziffern 0-9, '/', Schachbrett-
 * Fallback für alle anderen). wird gecacht. */
int ArtGlyph(int ch);

/* 128x128 Item-Icon für Item-ID (items.h-Katalog). 0 = unbekannt/LEER. */
int ArtItemIcon(int itemID);

#endif /* ART_H */
