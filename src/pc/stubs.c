/*
 * Host-side platform stubs for the standalone libaseq build.
 *
 * The real game provides these through libultra / its PC platform layer and
 * src/audio/external.c.  libaseq only initializes the sequence player and the
 * software synthesizer, so simple in-memory implementations are sufficient.
 */

#include "stubs.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <ultra64.h>

#if defined(VERSION_EU)
#include "audio/eu/internal.h"
#include "audio/eu/data.h"
#elif defined(VERSION_SH) || defined(VERSION_CN)
#include "audio/sh/internal.h"
#include "audio/sh/data.h"
#else
#include "audio/us_jp/data.h"
#endif

/* Normally defined in src/buffers/buffers.c in the full game. */
ALIGNED16 u8 gAudioHeap[DOUBLE_SIZE_ON_64_BIT(AUDIO_HEAP_SIZE)];

/* ---- data symbols normally provided by src/audio/external.c ---- */

#if defined(VERSION_JP) || defined(VERSION_US)
s32 gAudioErrorFlags = 0;
#endif

#if defined(VERSION_SH) || defined(VERSION_CN)
/* audio_init() in src/audio/sh/load.c references the prebuilt data tables;
 * libaseq does not call audio_init(), but the symbols must exist for the
 * object file to link. */
u8 gShindouSequencesHeader[0x10];
u8 gShindouSoundBanksHeader[0x10];
u8 gShindouSampleBanksHeader[0x10];
struct UnkStruct80343D00 D_SH_80343D00;
s32 D_SH_80343CF0;
#endif

#if defined(VERSION_EU)
OSMesgQueue OSMesgQueue0Data;
OSMesgQueue OSMesgQueue1Data;
OSMesgQueue OSMesgQueue2Data;
OSMesgQueue OSMesgQueue3Data;
struct EuAudioCmd sAudioCmd[0x100];
OSMesg OSMesg0[1];
OSMesg OSMesg1[4];
OSMesg OSMesg2[1];
OSMesg OSMesg3[1];
#endif

/* Referenced by audio_init() in load.c, which libaseq does not use. */
u8 gSoundDataADSR[4];
u8 gSoundDataRaw[4];
u8 gMusicData[4];
u8 gBankSetsData[4];

/* RSP microcode labels referenced by create_next_audio_frame_task(). */
u64 rspF3DBootStart[1];
u64 rspF3DBootEnd[1];
u64 rspF3DStart[1];
u64 rspAspMainStart[1];
u64 rspAspMainDataStart[1];
u64 rspAspMainDataEnd[1];

/* ---- libultra / platform functions ---- */

void alSeqFileNew(ALSeqFile *file, u8 *base) {
    int i;
    for (i = 0; i < file->seqCount; i++) {
        file->seqArray[i].offset =
            (u8 *) ((uintptr_t) file->seqArray[i].offset + (uintptr_t) base);
    }
}

void *fs_load_file(const char *path, uint64_t *out_size) {
    (void) path;
    if (out_size != NULL) {
        *out_size = 0;
    }
    return NULL;
}

void sys_fatal(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    vfprintf(stderr, fmt, args);
    va_end(args);
    fputc('\n', stderr);
    abort();
}

s32 osPiStartDma(OSIoMesg *mb, s32 priority, s32 direction, uintptr_t devAddr,
                 void *vAddr, size_t nbytes, OSMesgQueue *mq) {
    (void) mb;
    (void) priority;
    (void) direction;
    (void) mq;
    if (vAddr != NULL) {
        memcpy(vAddr, (const void *) devAddr, nbytes);
    }
    return 0;
}

void osCreateMesgQueue(OSMesgQueue *mq, OSMesg *msgBuf, s32 count) {
    mq->validCount = 0;
    mq->first = 0;
    mq->msgCount = count;
    mq->msg = msgBuf;
}

s32 osRecvMesg(OSMesgQueue *mq, OSMesg *msg, s32 flag) {
    (void) mq;
    (void) msg;
    (void) flag;
    return 0;
}

s32 osSendMesg(OSMesgQueue *mq, OSMesg msg, s32 flag) {
    (void) mq;
    (void) msg;
    (void) flag;
    return 0;
}

void osInvalDCache(void *addr, size_t size) {
    (void) addr;
    (void) size;
}

void osWritebackDCache(void *addr, size_t size) {
    (void) addr;
    (void) size;
}

void osWritebackDCacheAll(void) {
}

s32 osAiSetFrequency(u32 freq) {
    u32 a1;
    u32 constant = 0x02E6D354;

    a1 = constant / (float) freq + 0.5f;
    if (a1 < 0x84) {
        return -1;
    }
    return constant / (s32) a1;
}

u32 osAiGetLength(void) {
    return 0;
}

s32 osAiSetNextBuffer(void *buf, u32 size) {
    (void) buf;
    (void) size;
    return 0;
}

uintptr_t osVirtualToPhysical(void *addr) {
    return (uintptr_t) addr;
}

OSPiHandle *osCartRomInit(void) {
    return NULL;
}

OSPiHandle *osDriveRomInit(void) {
    return NULL;
}

s32 osEPiStartDma(OSPiHandle *handle, OSIoMesg *mb, s32 direction) {
    (void) handle;
    (void) direction;
    if (mb != NULL && mb->dramAddr != NULL && mb->devAddr != 0) {
        memcpy(mb->dramAddr, (const void *) mb->devAddr, mb->size);
    }
    return 0;
}

u32 osGetCount(void) {
    return 0;
}
