/*
 * Host-side platform stubs for the standalone libaseq build.
 *
 * The real SM64 PC port links its own platform layer (filesystem, save files,
 * SDL, game loop).  The standalone library only needs the few OS/N64 routines
 * and data symbols referenced by the audio engine, so they live here as part
 * of the library instead of in each example.
 */

#ifndef LIBASEQ_PC_STUBS_H
#define LIBASEQ_PC_STUBS_H

#include <stddef.h>
#include <stdint.h>

#include <ultra64.h>

#ifdef __cplusplus
extern "C" {
#endif

/* libultra sequence helper implemented locally. */
void alSeqFileNew(ALSeqFile *file, u8 *base);

/* Optional platform helpers kept as weak standalone implementations. */
void *fs_load_file(const char *path, uint64_t *out_size);
void sys_fatal(const char *fmt, ...);

#ifdef __cplusplus
}
#endif

#endif /* LIBASEQ_PC_STUBS_H */
