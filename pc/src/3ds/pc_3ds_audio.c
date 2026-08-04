/* pc_3ds_audio.c - GC AI (Audio Interface) -> 3DS NDSP.
 *
 * Mirrors pc/src/pc_audio.c: the game synthesises audio frames and pushes the
 * 32 kHz stereo s16 samples via AIInitDMA into a ring buffer; here that ring is
 * drained into NDSP wave buffers for playback.
 *
 * Unlike the desktop (which runs a dedicated producer thread), production is
 * driven from the game thread via pc_audio_tick() once per frame.  The audio
 * message queues use no-op mutexes on 3DS, so keeping everything on the game
 * thread (Na_GameFrame queues, process_frame consumes) avoids data races.
 *
 * Only this TU + the other pc_3ds_*.c touch libctru.
 */
#include <3ds.h>
#include "pc_3ds_backend.h"
#include <string.h>
#include <stdio.h>

/* --- diagnostics (written to sdmc:/audio.txt) --- */
static int  s_ndsp_rc   = -999;  /* ndspInit() return code (-999 = not called) */
static u32  s_dma_calls = 0;     /* # AIInitDMA calls                          */
static u32  s_dma_samp  = 0;     /* total s16 pushed via AIInitDMA             */
static int  s_peak      = 0;     /* peak |sample| seen via AIInitDMA           */
static u32  s_wbuf_adds = 0;     /* # ndspChnWaveBufAdd calls                  */
static u32  s_prod      = 0;     /* # pc_audio_process_frame calls             */

#define SR          32000
#define RING        32768            /* s16 samples (16384 stereo frames, ~512ms) */
#define RING_MASK   (RING - 1)
#define NWBUF       4
#define WBUF_FRAMES 1024             /* stereo frames per wave buffer (~32ms)      */
/* Keep ~4 game-frames of audio buffered; cap produce iterations per tick. */
#define TARGET_FILL (4 * 1067 * 2)   /* s16 */
#define MAX_PRODUCE 24

extern void pc_audio_process_frame(void);   /* decomp: synthesise one audio frame */

static s16 s_ring[RING];
static volatile u32 s_wp = 0;        /* write (AIInitDMA) */
static volatile u32 s_rp = 0;        /* read (NDSP feed)  */

static int s_inited = 0;
static int s_started = 0;

static ndspWaveBuf s_wbuf[NWBUF];
static s16* s_wmem = NULL;           /* linear: NWBUF * WBUF_FRAMES * 2 */

/* --- AI (Audio Interface) --- */
void AIInit(u8* stack) {
    (void)stack;
    if (s_inited) return;
    s_ndsp_rc = ndspInit();
    if (s_ndsp_rc != 0) return;      /* DSP firmware unavailable -> silent, no crash */

    ndspSetOutputMode(NDSP_OUTPUT_STEREO);
    ndspChnReset(0);
    ndspChnSetInterp(0, NDSP_INTERP_LINEAR);
    ndspChnSetRate(0, (float)SR);
    ndspChnSetFormat(0, NDSP_FORMAT_STEREO_PCM16);
    float mix[12];
    memset(mix, 0, sizeof(mix));
    mix[0] = mix[1] = 1.0f;          /* full L/R */
    ndspChnSetMix(0, mix);

    s_wmem = (s16*)linearAlloc(NWBUF * WBUF_FRAMES * 2 * sizeof(s16));
    if (!s_wmem) { ndspExit(); return; }
    memset(s_wmem, 0, NWBUF * WBUF_FRAMES * 2 * sizeof(s16));
    memset(s_wbuf, 0, sizeof(s_wbuf));
    for (int i = 0; i < NWBUF; i++)
        s_wbuf[i].data_vaddr = &s_wmem[i * WBUF_FRAMES * 2];  /* status = FREE (0) */

    s_inited = 1;
}

void AIInitDMA(u32 addr, u32 size) {
    const s16* src = (const s16*)(uintptr_t)addr;
    u32 n = (size / sizeof(s16)) & ~1u;          /* whole stereo frames */
    u32 freeS = RING - (s_wp - s_rp);
    if (n > freeS) n = freeS & ~1u;
    for (u32 i = 0; i < n; i++) {
        s16 v = src[i];
        s_ring[(s_wp + i) & RING_MASK] = v;
        int a = v < 0 ? -v : v;
        if (a > s_peak) s_peak = a;
    }
    s_wp += n;
    s_dma_calls++;
    s_dma_samp += n;
}

void AIStartDMA(void) { if (s_inited) ndspChnSetPaused(0, false); }
void AIStopDMA(void)  { if (s_inited) ndspChnSetPaused(0, true);  }

void AISetDSPSampleRate(u32 rate) { (void)rate; }  /* synthesised output is fixed 32 kHz */
u32  AIGetDSPSampleRate(void)     { return SR; }

void* AIRegisterDMACallback(void* cb) { (void)cb; return NULL; }  /* PC path: thread/tick driven */

/* --- AI streaming (DVD ADP audio) --- not used on this port; inert stubs so
 * streamctrl.c links. Mirrors the desktop pc_audio.c stream no-ops. */
u32  AIGetStreamTrigger(void)        { return 0; }
u32  AIGetStreamSampleCount(void)    { return 0; }
void AISetStreamPlayState(u32 s)     { (void)s; }
u32  AIGetStreamPlayState(void)      { return 0; }
void AISetStreamSampleRate(u32 r)    { (void)r; }
u32  AIGetStreamSampleRate(void)     { return SR; }
void AISetStreamVolLeft(u8 v)        { (void)v; }
void AISetStreamVolRight(u8 v)       { (void)v; }
u8   AIGetStreamVolLeft(void)        { return 0; }
u8   AIGetStreamVolRight(void)       { return 0; }
void AIResetStreamSampleCount(void)  {}

int pc_audio_get_buffer_fill(void) { return (int)(s_wp - s_rp); }

/* Started from the decomp's StartAudioThread; we don't spawn a thread (see file
 * header) — just mark audio active so pc_audio_tick() begins producing. */
void pc_audio_start_producer_thread(void) { s_started = 1; }

/* Drive audio once per game frame: top up the ring and feed NDSP. */
void pc_audio_tick(void) {
    static u32 calls = 0;
    calls++;

    if (s_inited && s_started) {
        int iters = 0;
        while ((int)(s_wp - s_rp) < TARGET_FILL && iters < MAX_PRODUCE) {
            pc_audio_process_frame();
            s_prod++;
            iters++;
        }

        for (int i = 0; i < NWBUF; i++) {
            if (s_wbuf[i].status != NDSP_WBUF_FREE && s_wbuf[i].status != NDSP_WBUF_DONE)
                continue;
            u32 want = WBUF_FRAMES * 2;
            if ((s_wp - s_rp) < want) break;     /* not enough buffered yet */
            s16* dst = (s16*)s_wbuf[i].data_vaddr;
            for (u32 k = 0; k < want; k++)
                dst[k] = (s16)((s32)s_ring[(s_rp + k) & RING_MASK] >> 1);  /* -6dB headroom (matches desktop) */
            s_rp += want;
            DSP_FlushDataCache(dst, want * sizeof(s16));
            s_wbuf[i].nsamples = WBUF_FRAMES;
            ndspChnWaveBufAdd(0, &s_wbuf[i]);
            s_wbuf_adds++;
        }
    }

    /* diagnostics: dump audio pipeline state to SD ~once a second.
     * Gated on PC_3DS_NO_DEBUG_TEXT so release builds never touch sdmc. */
#ifndef PC_3DS_NO_DEBUG_TEXT
    if ((calls % 60) == 0) {
        FILE* f = fopen("sdmc:/audio.txt", "w");
        if (f) {
            fprintf(f, "ndsp_rc=%d inited=%d started=%d\n"
                       "dma_calls=%lu dma_samp=%lu peak=%d\n"
                       "prod=%lu wbuf_adds=%lu fill=%d wp=%lu rp=%lu\n"
                       "wbuf_status=%d,%d,%d,%d\n",
                    s_ndsp_rc, s_inited, s_started,
                    (unsigned long)s_dma_calls, (unsigned long)s_dma_samp, s_peak,
                    (unsigned long)s_prod, (unsigned long)s_wbuf_adds,
                    (int)(s_wp - s_rp), (unsigned long)s_wp, (unsigned long)s_rp,
                    s_wbuf[0].status, s_wbuf[1].status, s_wbuf[2].status, s_wbuf[3].status);
            fclose(f);
        }
    }
#endif
}
