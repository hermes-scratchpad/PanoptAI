#include "headless.h"
#include "sdl_wrapper.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------------------------------------------------------------- */
/* Headless-Screenshot-Hooks (Umgebungsvariablen).                   */
/*                                                                    */
/*   PANOPTAI_FRAMES=<n>    nach n Frames sauber beenden              */
/*   PANOPTAI_SHOT=<pfad>   Bild schreiben; %d = Frame-Nr;            */
/*                           SaveScreenshot() schreibt BMP             */
/*   PANOPTAI_SHOT_AT=<l>   kommagetrennte Frame-Liste (Default: 1)   */
/* ---------------------------------------------------------------- */

static long headlessFrameCap      = 0;
static char headlessShotTpl[1024] = "";
static long headlessShotAt[64];
static int  headlessShotAtCount   = 0;
static long headlessFrameNo       = 0;
static int  headlessStartView     = -1;  /* PANOPTAI_VIEW: Start-Ansicht */

int Headless_StartView(void) { return headlessStartView; }

void Headless_Init(void)
{
    const char *e;

    headlessFrameCap    = 0;
    headlessShotTpl[0]  = '\0';
    headlessShotAtCount = 0;
    headlessFrameNo     = 0;
    headlessStartView   = -1;

    e = getenv("PANOPTAI_VIEW");
    if (e && *e) {
        int v = atoi(e);
        if (v >= 0 && v <= 2) headlessStartView = v; /* 0=Vollbild 1=Raster 2=Helden */
    }

    e = getenv("PANOPTAI_FRAMES");
    if (e && *e) headlessFrameCap = atol(e);

    e = getenv("PANOPTAI_SHOT");
    if (e) {
        strncpy(headlessShotTpl, e, sizeof(headlessShotTpl) - 1);
        headlessShotTpl[sizeof(headlessShotTpl) - 1] = '\0';
    }

    e = getenv("PANOPTAI_SHOT_AT");
    if (e && *e) {
        const char *p = e;
        while (*p && headlessShotAtCount < 64) {
            headlessShotAt[headlessShotAtCount++] = atol(p);
            while (*p && *p != ',') p++;
            if (*p == ',') p++;
        }
    }
    if (headlessShotTpl[0] && headlessShotAtCount == 0) {
        headlessShotAt[0] = 1; /* ohne Liste: Frame 1 captured werden */
        headlessShotAtCount = 1;
    }
}

static int HeadlessWantedShot(long frame)
{
    for (int i = 0; i < headlessShotAtCount; i++) {
        if (headlessShotAt[i] == frame) return 1;
    }
    return 0;
}

int Headless_ShouldStop(void)
{
    return headlessFrameCap > 0 && headlessFrameNo >= headlessFrameCap;
}

void Headless_PostFrame(void)
{
    headlessFrameNo++;

    if (headlessShotTpl[0] && HeadlessWantedShot(headlessFrameNo)) {
        char path[1024];
        /* %d im Template -> Frame-Nr; ohne %d bleibt das Template literal */
        snprintf(path, sizeof(path), headlessShotTpl, (int)headlessFrameNo);
        if (SaveScreenshot(path) != 0) {
            fprintf(stderr, "[headless] SaveScreenshot(%s) fehlgeschlagen\n", path);
        } else {
            fprintf(stderr, "[headless] Frame %ld -> %s\n", headlessFrameNo, path);
        }
    }
}