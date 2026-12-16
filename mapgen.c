/* =====================================================================
 * mapgen.c - Chunk-Cache, Speicherkontingent, LRU-Eviction und Threads
 *
 * Thread-Modell:
 *   - Haupt-Thread: Spiellogik + Rendering. Markiert gebrauchte Chunks
 *     (MG_RequestView), sammelt fertige Chunks (MG_CollectViews),
 *     destroysTextures (MG_PumpTextures), Kollisions-Abfragen.
 *   - Pre-Gen-Thread: legt Chunk-Speicher an (Dummy: transparent +
 *     komplett unpassierbar) und reicht Generierungs-Aufträge an die
 *     Worker. Eviction (LRU / Timeout) passiert ebenfalls hier.
 *   - Worker-Threads (Anzahl konfigurierbar): füllen Chunk-Daten.
 *
 * Thread-Sicherheit:
 *   - Chunk-Inhalte werden NUR vom jeweiligen Worker geschrieben und
 *     erst nach atomic store(state=READY, release) gelesen (acquire).
 *   - Puffer zeiger werden nie seitwärts ausgetauscht: Zuordnung
 *     (alloc/free) macht ausschließlich der Pre-Gen-Thread (bzw. der
 *     Haupt-Thread, falls pregen=0) -> keine Concurrent-Mutation der
 *     Buffer-Felder aus zwei Threads.
 *   - Refcount schützt Lese-Zugriffe (Kollisions/Textur-Erzeugung)
 *     gegen gleichzeitige Eviction.
 *   - SDL-Zugriffe (Texturen) bleiben im Haupt-Thread.
 * ===================================================================== */

#include "mapgen.h"
#include "maplayout.h"
#include "sdl_wrapper.h"

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdatomic.h>
#include <pthread.h>
#include <time.h>
#include <stdint.h>

/* --- Wrapper-API-Anpassung ------------------------------------------
 * mapgen-interne Pixel sind uint32 im Format 0xRRGGBBAA (siehe PK() in
 * maplayout.c: R in den oberen Bits). CreateImageFromPixels() erwartet
 * RGBA-Bytes in der Speicherreihenfolge R,G,B,A - auf Little-Endian ist
 * das das pro Pixel byte-gespiegelte uint32 (SDL_PIXELFORMAT_RGBA32:
 * Rmask=0x000000FF, empirisch verifiziert). Die Konvertierung passiert
 * einmal pro Chunk beim Textur-Upload. */
static uint32_t MapgenBSwap32(uint32_t v)
{
    return ((v & 0x000000FFu) << 24) | ((v & 0x0000FF00u) << 8) |
           ((v & 0x00FF0000u) >> 8) | ((v & 0xFF000000u) >> 24);
}

static int MapgenUploadPixels(const uint32_t *px, int w, int h)
{
    size_t n = (size_t)w * (size_t)h;
    uint32_t *tmp = (uint32_t *)malloc(n * 4);
    if (!tmp) return 0;
    for (size_t i = 0; i < n; i++) tmp[i] = MapgenBSwap32(px[i]);
    int id = CreateImageFromPixels(w, h, tmp);
    free(tmp);
    return id;
}

/* Chunk-Zustände */
#define MG_STATE_EMPTY     0
#define MG_STATE_DUMMY     1   /* Speicher da, Inhalt = Dummy (unpassierbar) */
#define MG_STATE_GENERATING 2   /* Worker schreibt gerade */
#define MG_STATE_READY     3  /* fertig, spielbar */

/* Sichtfenster in Spiel-Einheiten (1920x1080, siehe game.c-Konvention
 * DrawMap-Offset 960/540). */
#define MG_VIEW_HW 960
#define MG_VIEW_HH 540

typedef struct {
    _Atomic int state;
    _Atomic int refcount;
    _Atomic long long lastUsedMs;
    _Atomic int needed;       /* 1 = Kamera will diesen Chunk */
    _Atomic int texDirty;     /* Eviction hat Textur markiert -> Pump räumt auf */
    int map, cx, cy;
    uint32_t *pixels;         /* cs*cs, 0xRRGGBBAA */
    uint8_t  *collision;      /* cs*cs, 1=unpassierbar */
    uint32_t *overlay;        /* cs*cs, Alpha=0 transparent (Torbögen) */
    int hasOverlay;           /* vom Generator gesetzt: Overlay-Inhalt vorhanden */
    int texId, ovTexId;       /* SDL-Bild-IDs (nur Haupt-Thread) */
    int lruPrev, lruNext;     /* nur Pre-Gen-Thread (bzw. Haupt-Thread) */
} MGSlot;

/* ---- Globals ---- */
static MG_Config g_cfg;
static int g_inited = 0;
static _Atomic int g_shutdown = 0;
static int g_mapCount = 0;
static MGSlot *g_slots = NULL;
static int *g_mapBase = NULL;      /* Slot-Index der Chunk-(0,0) pro Map */
static int *g_chunksX = NULL;
static int *g_chunksY = NULL;
static int g_totalSlots = 0;
static size_t g_chunkBytes = 0;     /* Bytes proChunk (px+col+ov) */
static _Atomic long long g_usedBytes = 0;
static long long g_budgetBytes = 0;
static _Atomic long long g_generatedCount = 0;
static long long g_lastTimeoutCheck = 0;

/* ---- LRU (Mutation unter Mutex: Pre-Gen-Thread allokiert/evictet,
 *      Haupt-Thread erzwingt das Kontingent pro Frame in MG_PumpTextures) ---- */
static pthread_mutex_t g_lruM = PTHREAD_MUTEX_INITIALIZER;
static int g_lruHead = -1, g_lruTail = -1;

static void lruPushFront_locked(int idx)
{
    g_slots[idx].lruPrev = -1;
    g_slots[idx].lruNext = g_lruHead;
    if (g_lruHead >= 0) g_slots[g_lruHead].lruPrev = idx;
    g_lruHead = idx;
    if (g_lruTail < 0) g_lruTail = idx;
}
static void lruUnlink_locked(int idx)
{
    int p = g_slots[idx].lruPrev, n = g_slots[idx].lruNext;
    if (p >= 0) g_slots[p].lruNext = n; else g_lruHead = n;
    if (n >= 0) g_slots[n].lruPrev = p; else g_lruTail = p;
    g_slots[idx].lruPrev = g_slots[idx].lruNext = -1;
}

/* ---- Aufgaben-Queues ---- */
typedef struct {
    int *buf;
    int cap, head, count;
    pthread_mutex_t m;
    pthread_cond_t cv;
} MGQueue;

static void qInit(MGQueue *q, int cap)
{
    q->buf = malloc(sizeof(int) * (size_t)cap);
    q->cap = cap; q->head = 0; q->count = 0;
    pthread_mutex_init(&q->m, NULL);
    pthread_cond_init(&q->cv, NULL);
}
static void qFree(MGQueue *q)
{
    free(q->buf);
    pthread_mutex_destroy(&q->m);
    pthread_cond_destroy(&q->cv);
}
static void qPush(MGQueue *q, int val)
{
    pthread_mutex_lock(&q->m);
    while (q->count == q->cap && !atomic_load(&g_shutdown))
        pthread_cond_wait(&q->cv, &q->m);
    if (atomic_load(&g_shutdown)) { pthread_mutex_unlock(&q->m); return; }
    q->buf[(q->head + q->count) % q->cap] = val;
    q->count++;
    pthread_cond_signal(&q->cv);
    pthread_mutex_unlock(&q->m);
}
/* Blockiert bis ein Element da ist oder Shutdown; timeoutMs<0 = endlos.
 * Liefert -1 bei Shutdown. */
static int qPopTimeout(MGQueue *q, long long timeoutMs)
{
    pthread_mutex_lock(&q->m);
    while (q->count == 0 && !atomic_load(&g_shutdown)) {
        if (timeoutMs < 0) {
            pthread_cond_wait(&q->cv, &q->m);
        } else {
            struct timespec ts;
            clock_gettime(CLOCK_REALTIME, &ts);
            ts.tv_sec  += timeoutMs / 1000;
            ts.tv_nsec += (timeoutMs % 1000) * 1000000L;
            if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; }
            pthread_cond_timedwait(&q->cv, &q->m, &ts);
        }
    }
    int val = -1;
    if (q->count > 0) {
        val = q->buf[q->head];
        q->head = (q->head + 1) % q->cap;
        q->count--;
    }
    pthread_mutex_unlock(&q->m);
    return val;
}

static MGQueue g_reqQ;   /* Haupt-Thread -> Pre-Gen */
static MGQueue g_jobQ;   /* Pre-Gen (oder Haupt) -> Worker */
static pthread_t g_pregenThread;
static pthread_t g_workerThreads[64];
static int g_nWorkerThreads = 0;

static long long nowMs(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int floordiv(int a, int b)
{
    return (a >= 0) ? (a / b) : -(((-a) + b - 1) / b);
}

static long long memAvailableKB(void)
{
    FILE *f = fopen("/proc/meminfo", "r");
    if (!f) return 0;
    char line[256];
    long long kb = 0;
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, "MemAvailable:", 13) == 0) {
            sscanf(line + 13, "%lld", &kb);
            break;
        }
    }
    fclose(f);
    return kb;
}

/* ---- LRU: thread-sichere Wrapper (Mutex) um die _locked-Primitive ---- */
static void lruPushFront(int idx)
{
    pthread_mutex_lock(&g_lruM);
    lruPushFront_locked(idx);
    pthread_mutex_unlock(&g_lruM);
}
static void lruUnlink(int idx)
{
    pthread_mutex_lock(&g_lruM);
    lruUnlink_locked(idx);
    pthread_mutex_unlock(&g_lruM);
}

static void freeSlotBuffers(int idx)
{
    MGSlot *s = &g_slots[idx];
    free(s->pixels); free(s->collision); free(s->overlay);
    s->pixels = NULL; s->collision = NULL; s->overlay = NULL;
    s->hasOverlay = 0;
    atomic_store(&g_usedBytes, atomic_load(&g_usedBytes) - (long long)g_chunkBytes);
}

/* Einen Chunk freiräumen: älteste Candidate mit refcount==0 und nicht
 * GENERATING. Erst needed=0-Chunks, notfalls auch needed-Chunks
 * (werden vom nächsten MG_RequestView neu angefordert). */
static int evictOne(int allowNeeded)
{
    pthread_mutex_lock(&g_lruM);
    int evicted = 0;
    for (int pass = 0; pass < 2 && !evicted; pass++) {
        if (pass == 1 && allowNeeded) break;
        for (int idx = g_lruTail; idx >= 0; idx = g_slots[idx].lruNext) {
            MGSlot *s = &g_slots[idx];
            int st = atomic_load_explicit(&s->state, memory_order_acquire);
            if (st == MG_STATE_EMPTY || st == MG_STATE_GENERATING) continue;
            if (atomic_load(&s->refcount) != 0) continue;
            if (!allowNeeded && atomic_load(&s->needed) != 0) continue;
            /* Eviction */
            if (s->texId || s->ovTexId) atomic_store(&s->texDirty, 1);
            atomic_store(&s->needed, 0);
            freeSlotBuffers(idx);
            lruUnlink_locked(idx);
            atomic_store_explicit(&s->state, MG_STATE_EMPTY, memory_order_release);
            evicted = 1;
            break;
        }
    }
    pthread_mutex_unlock(&g_lruM);
    return evicted;
}

static void ensureBudget(void)
{
    /* Solange Platz für einen Chunk fehlen,älteste Chunks verwerfen.
     * Wenn nichts evictbar ist (alles refcount>0/GENERATING), lieber
     * leicht übers Budget gehen als dead-locken. */
    int spins = 0, ev = 0;
    while (atomic_load(&g_usedBytes) + (long long)g_chunkBytes > g_budgetBytes && spins < 4096) {
        int e = evictOne(0); if (!e) e = evictOne(1);
        if (!e) break;
        ev++; spins++;
    }
#ifdef MAPGEN_DEBUG
    if (spins) fprintf(stderr, "[budget] used=%lldMB budget=%lldMB evicted=%d cache=%d\n",
                       atomic_load(&g_usedBytes)/1048576, g_budgetBytes/1048576, ev, MG_CacheChunks());
#endif
}

/* Chunk zuweisen: Speicher anlegen, Dummy-Inhalt, Job an Worker */
static void ensureChunk(int idx)
{
    MGSlot *s = &g_slots[idx];
    if (atomic_load_explicit(&s->state, memory_order_acquire) != MG_STATE_EMPTY) return;
    ensureBudget();
    /* Kontingent hart einhalten: liegt das Resident-Set über dem
     * konfigurierten Budget, wird dieser Chunk NICHT allokiert (Lücke in
     * der Ansicht, bis das Budget durch Eviction/Timeout Platz macht).
     * Ohne dieses Gate würde ein zu kleines chunkMemoryMB-Setting
     * ignoriert, weil das Arbeitsset (Sichtfenster-Chunks) allein schon
     * größer ist als das Budget. */
    if (g_budgetBytes > 0 &&
        atomic_load(&g_usedBytes) + (long long)g_chunkBytes > g_budgetBytes)
        return;
    size_t n = (size_t)g_cfg.chunkSize * g_cfg.chunkSize;
    const MG_LayoutDef *L = MG_LayoutDefGet(s->map);
    uint32_t *px = calloc(n, sizeof(uint32_t));
    uint8_t  *col = malloc(n);
    uint32_t *ov = L->usesOverlay ? calloc(n, sizeof(uint32_t)) : NULL;
    if (!px || !col || (L->usesOverlay && !ov)) {
        free(px); free(col); free(ov);
        atomic_store(&s->needed, 0);   /* Backoff: nächster View-Requestversuch */
        return;
    }
    memset(col, 1, n);                 /* Dummy: komplett unpassierbar */
    s->pixels = px; s->collision = col; s->overlay = ov;
    atomic_store(&g_usedBytes, atomic_load(&g_usedBytes) + (long long)g_chunkBytes);
    lruPushFront(idx);
    atomic_store(&s->lastUsedMs, nowMs());
    atomic_store_explicit(&s->state, MG_STATE_DUMMY, memory_order_release);
    qPush(&g_jobQ, idx);
}

/* ---- Worker ---- */
static void generateChunkJob(int idx)
{
    MGSlot *s = &g_slots[idx];
    int expected = MG_STATE_DUMMY;
    if (!atomic_compare_exchange_strong(&s->state, &expected, MG_STATE_GENERATING))
        return;   /* zwischenzeitlich evicted o.ä. */
    const MG_LayoutDef *L = MG_LayoutDefGet(s->map);
    int cs = g_cfg.chunkSize;
    L->generate(L, s->cx, s->cy, cs, s->pixels, s->collision, s->overlay);
    /* Overlay-Inhalt vorhanden? */
    int hasOv = 0;
    if (s->overlay) {
        size_t n = (size_t)cs * cs;
        for (size_t i = 0; i < n; i++)
            if (s->overlay[i] & 0xFFu) { hasOv = 1; break; }
    }
    s->hasOverlay = hasOv;
    atomic_store_explicit(&s->state, MG_STATE_READY, memory_order_release);
    atomic_fetch_add(&g_generatedCount, 1);
}

static void *workerMain(void *arg)
{
    (void)arg;
    while (!atomic_load(&g_shutdown)) {
        int idx = qPopTimeout(&g_jobQ, 200);
        /* idx < 0 = Timeout ODER Shutdown; nur Shutdown beendet die Schleife */
        if (idx >= 0) generateChunkJob(idx);
    }
    return NULL;
}

static void *pregenMain(void *arg)
{
    (void)arg;
    g_lastTimeoutCheck = nowMs();
    while (!atomic_load(&g_shutdown)) {
        int idx = qPopTimeout(&g_reqQ, 200);
        if (idx >= 0) ensureChunk(idx);
        if (g_cfg.timeoutMs > 0) {
            long long now = nowMs();
            if (now - g_lastTimeoutCheck >= g_cfg.timeoutMs / 4) {
                g_lastTimeoutCheck = now;
                /* Timeout-Eviction: am längsten ungenutzte Chunks verwerfen */
                int spins = 0;
                while (spins < 4096) {
                    /* ältesten Candidate finden */
                    int victim = -1;
                    pthread_mutex_lock(&g_lruM);
                    for (int idx = g_lruTail; idx >= 0; idx = g_slots[idx].lruNext) {
                        MGSlot *s = &g_slots[idx];
                        int st = atomic_load_explicit(&s->state, memory_order_acquire);
                        if (st == MG_STATE_EMPTY || st == MG_STATE_GENERATING) continue;
                        if (atomic_load(&s->refcount) != 0) continue;
                        if (now - atomic_load(&s->lastUsedMs) > g_cfg.timeoutMs) { victim = idx; break; }
                    }
                    pthread_mutex_unlock(&g_lruM);
                    if (victim < 0) break;
                    MGSlot *s = &g_slots[victim];
                    if (s->texId || s->ovTexId) atomic_store(&s->texDirty, 1);
                    atomic_store(&s->needed, 0);
                    freeSlotBuffers(victim);
                    lruUnlink(victim);
                    atomic_store_explicit(&s->state, MG_STATE_EMPTY, memory_order_release);
                    spins++;
                }
            }
        }
    }
    return NULL;
}

/* ---- Öffentliche API ---- */

void MG_Init(const MG_Config *cfg)
{
    if (g_inited) return;
    g_cfg = *cfg;
    /* chunkSize validieren: Potenz von 2, 64..4096 */
    int cs = g_cfg.chunkSize;
    if (cs < 64) cs = 64;
    if (cs > 4096) cs = 4096;
    int p = 1; while (p < cs) p <<= 1;
    if (p != cs) cs = 512;   /* ungültig -> Default */
    g_cfg.chunkSize = cs;
    if (g_cfg.workers < 0) g_cfg.workers = 0;
    if (g_cfg.workers > 64) g_cfg.workers = 64;

    g_mapCount = MG_Layouts_Init();
    if (g_mapCount <= 0) return;

    /* Slot-Tabelle: pro Map direkter Index cx + cy*chunksX */
    g_mapBase = malloc(sizeof(int) * (size_t)g_mapCount);
    g_chunksX = malloc(sizeof(int) * (size_t)g_mapCount);
    g_chunksY = malloc(sizeof(int) * (size_t)g_mapCount);
    g_totalSlots = 0;
    for (int m = 0; m < g_mapCount; m++) {
        const MG_LayoutDef *L = MG_LayoutDefGet(m);
        g_chunksX[m] = L->worldW / cs;
        g_chunksY[m] = L->worldH / cs;
        g_mapBase[m] = g_totalSlots;
        g_totalSlots += g_chunksX[m] * g_chunksY[m];
    }
    g_slots = calloc((size_t)g_totalSlots, sizeof(MGSlot));
    if (!g_slots) return;
    for (int i = 0; i < g_totalSlots; i++) {
        g_slots[i].state = MG_STATE_EMPTY;
        g_slots[i].lruPrev = g_slots[i].lruNext = -1;
    }
    /* Map/CX/CY der Slots setzen */
    for (int m = 0; m < g_mapCount; m++) {
        for (int cy = 0; cy < g_chunksY[m]; cy++)
            for (int cx = 0; cx < g_chunksX[m]; cx++) {
                MGSlot *s = &g_slots[g_mapBase[m] + cy * g_chunksX[m] + cx];
                s->map = m; s->cx = cx; s->cy = cy;
            }
    }

    g_chunkBytes = (size_t)cs * cs * (sizeof(uint32_t) + 1 + sizeof(uint32_t));
    long long memKB = memAvailableKB();
    long long autoBytes = (memKB / 2) * 1024;          /* freier Speicher / 2 */
    if (autoBytes < 128LL * 1024 * 1024) autoBytes = 128LL * 1024 * 1024;
    if (autoBytes > 4LL * 1024 * 1024 * 1024) autoBytes = 4LL * 1024 * 1024 * 1024;
    g_budgetBytes = (g_cfg.memoryMB > 0) ? (long long)g_cfg.memoryMB * 1024 * 1024 : autoBytes;
    long long hardCap = (memKB > 0) ? (memKB * 1024 * 3 / 4) : g_budgetBytes;
    if (g_budgetBytes > hardCap) g_budgetBytes = hardCap;

    qInit(&g_reqQ, 1 << 16);
    qInit(&g_jobQ, 1 << 16);
    atomic_store(&g_shutdown, 0);
    atomic_store(&g_usedBytes, 0);
    atomic_store(&g_generatedCount, 0);
    g_lruHead = g_lruTail = -1;

    g_nWorkerThreads = 0;
    if (g_cfg.pregen != 0) {
        if (pthread_create(&g_pregenThread, NULL, pregenMain, NULL) != 0)
            g_cfg.pregen = 0;   /* Fallback: Haupt-Thread allokiert synchron */
    }
    int nw = g_cfg.workers;
    if (nw == 0) nw = 1;
    for (int i = 0; i < nw; i++) {
        if (pthread_create(&g_workerThreads[i], NULL, workerMain, NULL) != 0)
            break;
        g_nWorkerThreads++;
    }
    g_inited = 1;
}

void MG_Shutdown(void)
{
    if (!g_inited) return;
    atomic_store(&g_shutdown, 1);
    /* Queues aufwecken */
    pthread_mutex_lock(&g_reqQ.m); pthread_cond_broadcast(&g_reqQ.cv); pthread_mutex_unlock(&g_reqQ.m);
    pthread_mutex_lock(&g_jobQ.m); pthread_cond_broadcast(&g_jobQ.cv); pthread_mutex_unlock(&g_jobQ.m);
    if (g_cfg.pregen != 0) pthread_join(g_pregenThread, NULL);
    for (int i = 0; i < g_nWorkerThreads; i++) pthread_join(g_workerThreads[i], NULL);
    /* Texturenabbau nur im Haupt-Thread (SDL) */
    for (int i = 0; i < g_totalSlots; i++) {
        if (g_slots[i].texId) { DestroyImage(g_slots[i].texId); g_slots[i].texId = 0; }
        if (g_slots[i].ovTexId) { DestroyImage(g_slots[i].ovTexId); g_slots[i].ovTexId = 0; }
        freeSlotBuffers(i);
    }
    free(g_slots); g_slots = NULL;
    free(g_mapBase); g_mapBase = NULL;
    free(g_chunksX); g_chunksX = NULL;
    free(g_chunksY); g_chunksY = NULL;
    qFree(&g_reqQ); qFree(&g_jobQ);
    g_inited = 0;
}

int MG_MapCount(void) { return g_inited ? g_mapCount : 0; }

const char *MG_MapName(int map)
{
    const MG_LayoutDef *L = MG_LayoutDefGet(map);
    return L ? L->name : "";
}
int MG_MapWidth(int map)
{
    const MG_LayoutDef *L = MG_LayoutDefGet(map);
    return L ? L->worldW : 0;
}
int MG_MapHeight(int map)
{
    const MG_LayoutDef *L = MG_LayoutDefGet(map);
    return L ? L->worldH : 0;
}
int MG_MapOriginX(int map)
{
    const MG_LayoutDef *L = MG_LayoutDefGet(map);
    return L ? L->originX : 0;
}
int MG_MapOriginY(int map)
{
    const MG_LayoutDef *L = MG_LayoutDefGet(map);
    return L ? L->originY : 0;
}
int MG_MapSpawnCount(int map)
{
    const MG_LayoutDef *L = MG_LayoutDefGet(map);
    return L ? L->nSpawns : 0;
}
void MG_MapSpawnPos(int map, int idx, int *x, int *y)
{
    const MG_LayoutDef *L = MG_LayoutDefGet(map);
    if (!L || idx < 0 || idx >= L->nSpawns) { if (x) *x = 0; if (y) *y = 0; return; }
    if (x) *x = L->originX + L->spawns[idx * 2];
    if (y) *y = L->originY + L->spawns[idx * 2 + 1];
}
int MG_MapRouteCount(int map)
{
    const MG_LayoutDef *L = MG_LayoutDefGet(map);
    return L ? L->nRoute : 0;
}
void MG_MapRoutePos(int map, int idx, int *x, int *y)
{
    const MG_LayoutDef *L = MG_LayoutDefGet(map);
    if (!L || idx < 0 || idx >= L->nRoute) { if (x) *x = 0; if (y) *y = 0; return; }
    if (x) *x = L->originX + L->route[idx * 2];
    if (y) *y = L->originY + L->route[idx * 2 + 1];
}

static int slotIndexOf(int map, int worldX, int worldY, int *outCX, int *outCY)
{
    if (!g_inited || map < 0 || map >= g_mapCount) return -1;
    const MG_LayoutDef *L = MG_LayoutDefGet(map);
    int cs = g_cfg.chunkSize;
    int lx = worldX - L->originX;
    int ly = worldY - L->originY;
    int cx = floordiv(lx, cs), cy = floordiv(ly, cs);
    if (cx < 0) cx = 0;
    if (cy < 0) cy = 0;
    if (cx >= g_chunksX[map]) cx = g_chunksX[map] - 1;
    if (cy >= g_chunksY[map]) cy = g_chunksY[map] - 1;
    if (outCX) *outCX = cx;
    if (outCY) *outCY = cy;
    return g_mapBase[map] + cy * g_chunksX[map] + cx;
}

int MG_ChunkStateAt(int map, int worldX, int worldY)
{
    if (!g_inited || map < 0 || map >= g_mapCount) return -1;
    const MG_LayoutDef *L = MG_LayoutDefGet(map);
    if (!L) return -1;
    if (worldX < L->originX || worldY < L->originY ||
        worldX >= L->originX + L->worldW || worldY >= L->originY + L->worldH)
        return -1;   /* ausserhalb der Map */
    int idx = slotIndexOf(map, worldX, worldY, NULL, NULL);
    if (idx < 0) return -1;
    return atomic_load_explicit(&g_slots[idx].state, memory_order_acquire);
}
int MG_Collision(int map, int worldX, int worldY)
{
    if (!g_inited) return 1;
    int cx, cy;
    int idx = slotIndexOf(map, worldX, worldY, &cx, &cy);
    if (idx < 0) return 1;
    MGSlot *s = &g_slots[idx];
    atomic_fetch_add(&s->refcount, 1);
    int v = 1;
    if (atomic_load_explicit(&s->state, memory_order_acquire) == MG_STATE_READY && s->collision) {
        int cs = g_cfg.chunkSize;
        int lx = (worldX - MG_LayoutDefGet(map)->originX) - cx * cs;
        int ly = (worldY - MG_LayoutDefGet(map)->originY) - cy * cs;
        v = s->collision[ly * cs + lx];
    }
    atomic_fetch_sub(&s->refcount, 1);
    return v;
}

int MG_CollisionBox(int map, int x1, int y1, int x2, int y2)
{
    if (!g_inited) return 1;
    if (x1 > x2) { int t = x1; x1 = x2; x2 = t; }
    if (y1 > y2) { int t = y1; y1 = y2; y2 = t; }
    if (map < 0 || map >= g_mapCount) return 1;
    const MG_LayoutDef *L = MG_LayoutDefGet(map);
    int cs = g_cfg.chunkSize;
    int ox = L->originX, oy = L->originY;
    int total = 0;
    /* Zeilen außerhalb der Map (y) -> vollständig unpassierbar */
    if (y1 < oy) total += (x2 - x1 + 1) * (oy - y1);
    if (y2 >= oy + L->worldH) total += (x2 - x1 + 1) * (y2 - (oy + L->worldH - 1));
    int yy1 = y1 < oy ? oy : y1;
    int yy2 = y2 >= oy + L->worldH ? oy + L->worldH - 1 : y2;
    /* Spalten außerhalb der Map (x) -> vollständig unpassierbar */
    int leftOut = x1 < ox ? (ox - x1) : 0;
    int rightOut = x2 >= ox + L->worldW ? (x2 - (ox + L->worldW - 1)) : 0;
    int xx1 = x1 < ox ? ox : x1;
    int xx2 = x2 >= ox + L->worldW ? ox + L->worldW - 1 : x2;
    total += (long long)(yy2 - yy1 + 1) * (leftOut + rightOut);
    if (xx1 > xx2) return total;
    for (int y = yy1; y <= yy2; y++) {
        int cy = floordiv(y - oy, cs);
        if (cy < 0) cy = 0;
        if (cy >= g_chunksY[map]) cy = g_chunksY[map] - 1;
        int cx0 = floordiv(xx1 - ox, cs), cx1 = floordiv(xx2 - ox, cs);
        if (cx0 < 0) cx0 = 0;
        if (cx1 >= g_chunksX[map]) cx1 = g_chunksX[map] - 1;
        for (int cx = cx0; cx <= cx1; cx++) {
            int idx = g_mapBase[map] + cy * g_chunksX[map] + cx;
            MGSlot *s = &g_slots[idx];
            int xlo = cx * cs, xhi = xlo + cs - 1;   /* map-lokal */
            int a = xx1 - ox; if (a < xlo) a = xlo;
            int b = xx2 - ox; if (b > xhi) b = xhi;
            atomic_fetch_add(&s->refcount, 1);
            if (atomic_load_explicit(&s->state, memory_order_acquire) == MG_STATE_READY && s->collision) {
                int ly = (y - oy) % cs;
                const uint8_t *crow = s->collision + (size_t)ly * cs;
                /* FIX "Helden hängen" (visual!=collision): a..b sind MAP-LOKALE
                 * x-Koordinaten; crow ist chunk-lokal (cs Einträge). Vorher wurde
                 * crow[x] mit map-lokalem x indiziert -> Out-of-Bounds-Lesung in
                 * fremde Zeilen/Chunks -> willkürliches "unpassierbar" auf
                 * gerenderten Wegen. Jetzt chunk-lokal indexieren. */
                int ax = a - xlo, bx = b - xlo;
                for (int x = ax; x <= bx; x++) total += crow[x];
            } else {
                total += (b - a + 1);   /* Chunk fehlt -> unpassierbar */
            }
            atomic_fetch_sub(&s->refcount, 1);
        }
    }
    return total;
}

int MG_CollisionBoxCenter(int map, int x, int y, int r)
{
    return MG_CollisionBox(map, x - r, y - r, x + r, y + r);
}

void MG_RequestView(int map, int worldX, int worldY, int margin)
{
    if (!g_inited || map < 0 || map >= g_mapCount) return;
    const MG_LayoutDef *L = MG_LayoutDefGet(map);
    int cs = g_cfg.chunkSize;
    int lx1 = worldX - MG_VIEW_HW - margin - L->originX;
    int ly1 = worldY - MG_VIEW_HH - margin - L->originY;
    int lx2 = worldX + MG_VIEW_HW + margin - L->originX;
    int ly2 = worldY + MG_VIEW_HH + margin - L->originY;
    int cx0 = floordiv(lx1, cs), cx1 = floordiv(lx2 - 1, cs);
    int cy0 = floordiv(ly1, cs), cy1 = floordiv(ly2 - 1, cs);
    if (cx0 < 0) cx0 = 0;
    if (cy0 < 0) cy0 = 0;
    if (cx1 >= g_chunksX[map]) cx1 = g_chunksX[map] - 1;
    if (cy1 >= g_chunksY[map]) cy1 = g_chunksY[map] - 1;
    for (int cy = cy0; cy <= cy1; cy++) {
        for (int cx = cx0; cx <= cx1; cx++) {
            int idx = g_mapBase[map] + cy * g_chunksX[map] + cx;
            int was = atomic_exchange(&g_slots[idx].needed, 1);
            if (!was) {
                if (g_cfg.pregen == 0) ensureChunk(idx);  /* sync-Fallback */
                else qPush(&g_reqQ, idx);
            }
        }
    }
}

int MG_CollectViews(int camMap, int camX, int camY, int margin,
                    MG_ChunkView *out, int maxOut)
{
    (void)margin;
    if (!g_inited || camMap < 0 || camMap >= g_mapCount || !out) return 0;
    const MG_LayoutDef *L = MG_LayoutDefGet(camMap);
    int cs = g_cfg.chunkSize;
    int n = 0;
    int lx1 = camX - MG_VIEW_HW - L->originX;
    int ly1 = camY - MG_VIEW_HH - L->originY;
    int lx2 = camX + MG_VIEW_HW - L->originX;
    int ly2 = camY + MG_VIEW_HH - L->originY;
    int cx0 = floordiv(lx1, cs), cx1 = floordiv(lx2 - 1, cs);
    int cy0 = floordiv(ly1, cs), cy1 = floordiv(ly2 - 1, cs);
    if (cx0 < 0) cx0 = 0;
    if (cy0 < 0) cy0 = 0;
    if (cx1 >= g_chunksX[camMap]) cx1 = g_chunksX[camMap] - 1;
    if (cy1 >= g_chunksY[camMap]) cy1 = g_chunksY[camMap] - 1;
    long long now = nowMs();
    for (int cy = cy0; cy <= cy1 && n < maxOut; cy++) {
        for (int cx = cx0; cx <= cx1 && n < maxOut; cx++) {
            int idx = g_mapBase[camMap] + cy * g_chunksX[camMap] + cx;
            MGSlot *s = &g_slots[idx];
            if (atomic_load_explicit(&s->state, memory_order_acquire) != MG_STATE_READY)
                continue;
            atomic_fetch_add(&s->refcount, 1);
            /* Re-Check nach Refcount-Erhöhung */
            if (atomic_load_explicit(&s->state, memory_order_acquire) != MG_STATE_READY || !s->pixels) {
                atomic_fetch_sub(&s->refcount, 1);
                continue;
            }
            int texId = s->texId;
            if (texId == 0) {
                texId = MapgenUploadPixels(s->pixels, cs, cs);
                s->texId = texId;
            }
            int ovTexId = 0;
            if (s->hasOverlay && s->overlay) {
                ovTexId = s->ovTexId;
                if (ovTexId == 0) {
                    ovTexId = MapgenUploadPixels(s->overlay, cs, cs);
                    s->ovTexId = ovTexId;
                }
            }
            atomic_fetch_sub(&s->refcount, 1);
            atomic_store(&s->lastUsedMs, now);
            out[n].map = camMap;
            out[n].cx = cx; out[n].cy = cy;
            out[n].worldX = L->originX + cx * cs;
            out[n].worldY = L->originY + cy * cs;
            out[n].size = cs;
            out[n].texId = texId;
            out[n].ovTexId = ovTexId;
            n++;
        }
    }
    return n;
}

void MG_ReleaseViews(const MG_ChunkView *views, int n)
{
    (void)views; (void)n;
    /* Refcounting erfolgt intern synchron in MG_CollectViews/MG_Collision;
     * Textur-Handles bleiben bis zur Eviction+Pump gültig. */
}

void MG_PumpTextures(void)
{
    if (!g_inited) return;
    for (int i = 0; i < g_totalSlots; i++) {
        MGSlot *s = &g_slots[i];
        if (atomic_load_explicit(&s->texDirty, memory_order_acquire)) {
            if (s->texId) { DestroyImage(s->texId); s->texId = 0; }
            if (s->ovTexId) { DestroyImage(s->ovTexId); s->ovTexId = 0; }
            atomic_store(&s->texDirty, 0);
        }
    }
    /* Speicherkontingent pro Frame durchsetzen: liegt das Arbeitsset über
     * dem konfigurierten Kontingent, werden die ältesten Chunks verworfen
     * (sie werden über MG_RequestView neu angefordert). Ein zu kleines
     * Kontingent verursacht dadurch Churn - gewollte, dokumentierte
     * Konsequenz der Konfiguration. */
    if (g_budgetBytes > 0) {
        int spins = 0;
        while (atomic_load(&g_usedBytes) + (long long)g_chunkBytes > g_budgetBytes && spins < 4096) {
            if (!evictOne(0) && !evictOne(1)) break;
            spins++;
        }
    }
}

int MG_CacheChunks(void)
{
    if (!g_inited) return 0;
    int n = 0;
    for (int i = 0; i < g_totalSlots; i++)
        if (atomic_load(&g_slots[i].state) != MG_STATE_EMPTY) n++;
    return n;
}
long MG_CacheBytes(void) { return g_inited ? (long)atomic_load(&g_usedBytes) : 0; }
long MG_BudgetBytes(void) { return g_inited ? g_budgetBytes : 0; }
long long MG_GeneratedCount(void) { return g_inited ? atomic_load(&g_generatedCount) : 0; }