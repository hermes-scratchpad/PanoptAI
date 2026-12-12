#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sdl_wrapper.h"
#include "game.h"
#include "headless.h"

#define WINDOW_WIDTH  1280
#define WINDOW_HEIGHT 720
#define WINDOW_TITLE  "Idle Heroes Manager"

int main(int argc, char **argv)
{
    int width  = WINDOW_WIDTH;
    int height = WINDOW_HEIGHT;
    int software = 0;    /* 0 = automatisch (HW -> SW -> X11), 1 = SW erzwingen */
    int swThreads = 0;
    int haveSwThreads = 0;

    /* Programmparameter:
     *   --software     erzwingt die Software-Rendering-Pipeline (sdl_wrapper_sw)
     *   --sw-threads N Thread-Pool des SW-Renderers:
     *                  0 = aus (Sofort-Modus), -1 = halbe System-CPU-Anzahl,
     *                  N > 0 = feste Anzahl */
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--software")) {
            software = 1;
        } else if (!strcmp(argv[i], "--sw-threads") && i + 1 < argc) {
            swThreads = atoi(argv[++i]);
            haveSwThreads = 1;
        } else if (!strncmp(argv[i], "--sw-threads=", 13)) {
            swThreads = atoi(argv[i] + 13);
            haveSwThreads = 1;
        }
    }

    /* Headless-Test-Hook: PANOPTAI_WINDOW="3840x2160" erzwingt eine
     * bestimmte Fenstergröße (z.B. 1:1 zur Game-Canvas-Auflösung).
     * Ohne die Variable gilt das Standard-Fenster. */
    const char *winEnv = getenv("PANOPTAI_WINDOW");
    if (winEnv && *winEnv) {
        int w = 0, h = 0;
        if (sscanf(winEnv, "%dx%d", &w, &h) == 2 && w > 0 && h > 0) {
            width = w;
            height = h;
        }
    }

    /* MUSS vor SDL_Wrapper_Init() erfolgen */
    if (haveSwThreads) SDL_Wrapper_SetSoftwareThreads(swThreads);

    Headless_Init();

    if (SDL_Wrapper_Init(width, height, WINDOW_TITLE, software) != 0) {
        fprintf(stderr, "Fehler: SDL konnte nicht initialisiert werden.\n");
        return 1;
    }

    GameMain();

    SDL_Wrapper_Quit();

    return 0;
}