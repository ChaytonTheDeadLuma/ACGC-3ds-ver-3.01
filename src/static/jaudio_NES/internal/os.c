#include "jaudio_NES/os.h"
#include "dolphin/os.h"
#include "jaudio_NES/dummyrom.h"
#include "jaudio_NES/sample.h"

#ifdef TARGET_PC
#ifdef PC_PLATFORM_3DS
/* 3DS bring-up: the audio producer thread isn't wired yet, so the message queue
 * is accessed single-threaded and the lock is a no-op. Map the handful of SDL
 * primitives used below to no-ops so every call site compiles unchanged. (Use a
 * libctru LightLock when the ndsp audio thread lands.) Deliberately avoids
 * including <3ds.h> here: this TU also sees libultra, whose osGetTime() collides
 * with libctru's. */
typedef int SDL_mutex;
static SDL_mutex* z_mq_mutex = NULL;
static inline SDL_mutex* SDL_CreateMutex(void) { static SDL_mutex m; return &m; }
static inline void SDL_DestroyMutex(SDL_mutex* m) { (void)m; }
static inline void SDL_LockMutex(SDL_mutex* m) { (void)m; }
static inline void SDL_UnlockMutex(SDL_mutex* m) { (void)m; }
static inline void SDL_Delay(unsigned ms) { (void)ms; }
#else
#include <SDL.h>
static SDL_mutex* z_mq_mutex = NULL;
#endif

void pc_audio_mq_init(void) {
    if (!z_mq_mutex) z_mq_mutex = SDL_CreateMutex();
}

void pc_audio_mq_shutdown(void) {
    if (z_mq_mutex) {
        SDL_DestroyMutex(z_mq_mutex);
        z_mq_mutex = NULL;
    }
}
#endif

extern void Z_osWritebackDCacheAll() {
}

extern void osInvalDCache2(void* src, s32 size) {
#ifndef TARGET_PC
    DCInvalidateRange(src, size);
#endif
    (void)src; (void)size;
}

extern void osWritebackDCache2(void* src, s32 size) {
#ifndef TARGET_PC
    DCStoreRange(src, size);
#endif
    (void)src; (void)size;
}

extern void Z_osCreateMesgQueue(OSMesgQueue* mq, OSMesg* msg, s32 count) {
    mq->msg = msg;
    mq->msgCount = count;
    mq->validCount = 0;
    mq->first = 0;
}

extern s32 Z_osSendMesg(OSMesgQueue* mq, OSMesg msg, s32 flags) {
#ifdef TARGET_PC
    if (z_mq_mutex) SDL_LockMutex(z_mq_mutex);
#endif
    int msgCount = mq->msgCount;
    if (mq->validCount == mq->msgCount) {
#ifdef TARGET_PC
        if (z_mq_mutex) SDL_UnlockMutex(z_mq_mutex);
#endif
        return -1;
    }

    int count = mq->first + mq->validCount;

    if (count >= mq->msgCount) {
        count -= mq->msgCount;
    }

    mq->msg[count] = msg;

    mq->validCount++;

#ifdef TARGET_PC
    if (z_mq_mutex) SDL_UnlockMutex(z_mq_mutex);
#endif
    return 0;
}

extern s32 Z_osRecvMesg(OSMesgQueue* mq, OSMesg* msg, s32 flags) {
#ifdef TARGET_PC
    if (z_mq_mutex) SDL_LockMutex(z_mq_mutex);
#endif
    if (flags == OS_MESG_BLOCK) {
#ifdef TARGET_PC
        /* On PC with threading, spin-wait with mutex release */
        while (!mq->validCount) {
            if (z_mq_mutex) SDL_UnlockMutex(z_mq_mutex);
            SDL_Delay(1);
            if (z_mq_mutex) SDL_LockMutex(z_mq_mutex);
        }
#else
        while (!mq->validCount) {};
#endif
    }

    if (mq->validCount == 0) {
        if (msg != NULL) {
            *msg = NULL;
        }
#ifdef TARGET_PC
        if (z_mq_mutex) SDL_UnlockMutex(z_mq_mutex);
#endif
        return -1;
    }

    mq->validCount -= 1;

    if (msg != NULL) {
        *msg = mq->msg[mq->first];
    }

    mq->first++;

    if (mq->first == mq->msgCount) {
        mq->first = 0;
    }

#ifdef TARGET_PC
    if (z_mq_mutex) SDL_UnlockMutex(z_mq_mutex);
#endif
    return 0;
}

extern s32 Z_osEPiStartDma(OSPiHandle* handler, OSIoMesg* msg, s32 dir) {
    ARAMStartDMAmesg(1, (uintptr_t)msg->dramAddr, msg->devAddr, msg->size, 0, msg->hdr.retQueue);
    return 0;
}

void Z_bcopy(void* src, void* dst, size_t size) {
    Jac_bcopy(src, dst, size);
}
