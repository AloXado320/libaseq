#ifndef LIBASEQ_INTERNAL_H
#define LIBASEQ_INTERNAL_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include <ultra64.h>

#if defined(VERSION_EU)
#include "audio/eu/data.h"
#include "audio/eu/heap.h"
#include "audio/eu/internal.h"
#include "audio/eu/load.h"
#include "audio/eu/seqplayer.h"
#include "audio/eu/synthesis.h"
#elif defined(VERSION_SH) || defined(VERSION_CN)
#include "audio/sh/data.h"
#include "audio/sh/heap.h"
#include "audio/sh/internal.h"
#include "audio/sh/load.h"
#include "audio/sh/seqplayer.h"
#include "audio/sh/synthesis.h"
#else
#include "audio/us_jp/data.h"
#include "audio/us_jp/heap.h"
#include "audio/us_jp/internal.h"
#include "audio/us_jp/load.h"
#include "audio/us_jp/seqplayer.h"
#include "audio/us_jp/synthesis.h"
#endif

#include "audio/external.h"

#include "../tools/json.h"
#include "libaseq.h"

#define LJ_MAX_BANKS 256
#define LJ_MAX_SEQUENCES 256
#define LJ_MAX_BANKS_PER_SEQ 64
#define LJ_MAX_PATH 1024

/* Some of the split audio headers predate these constants. */
#ifndef DMA_BUF_SIZE_0
#if defined(VERSION_EU)
#define DMA_BUF_SIZE_0 0x400
#else
#define DMA_BUF_SIZE_0 (144 * 9)
#endif
#endif
#ifndef MAX_NUM_SOUNDBANKS
#define MAX_NUM_SOUNDBANKS 0x40
#endif

/* Allocate a little tail padding after samples: dma_sample_data() can
 * transfer a whole cache line worth of data starting at the last sample
 * offset, even when only a few bytes are logically used. */
#define LJ_SAMPLE_TAIL_PADDING (DMA_BUF_SIZE_0 + 64)

typedef struct lj_aifc_sample {
    void *allocation; /* base pointer returned by malloc */
    uint8_t *data;    /* 16-byte aligned compressed sample data */
    size_t data_size;
    int32_t order;
    int32_t npredictors;
    int16_t *book_table; /* 8 * order * npredictors host-endian values */
    uint32_t loop_start;
    uint32_t loop_end;
    int32_t loop_count;
    int16_t loop_state[16];
    double sample_rate;
    int is_pcm;
    size_t pcm_samples;
} lj_aifc_sample;

typedef struct lj_sample {
    char *key; /* "<sample_bank>/<sample_name>" */
    lj_aifc_sample aifc;
} lj_sample;

typedef struct lj_bank {
    int loaded;
    int id;
    char *name;
    struct AudioBank *bank;
} lj_bank;

typedef struct lj_seq {
    int loaded;
    char *name;
    uint8_t *data;
    size_t size;
    int bank_count;
    int default_bank;
} lj_seq;

#define LJ_SOUND_BANKS 16

typedef struct lj_sound_state {
    int active;
    int pending;
    int started;
    int sound_bank;
    int sound_id;
    int priority;
    uint32_t flags;
} lj_sound_state;

struct libaseq {
    char *root;
    char *version;
    char *bank_dir;
    char *sample_dir;
    char *sequence_dir;
    char *sequences_json;
    char *sound_player_name;

    lj_bank banks[LJ_MAX_BANKS];
    int bank_count;

    lj_seq seqs[LJ_MAX_SEQUENCES];
    int seq_count;

    lj_sample *samples;
    int sample_count;
    int sample_capacity;

    json_root seq_json;
    int seq_json_loaded;

    uint16_t *bank_set_storage;
    size_t bank_set_size;
    size_t bank_set_next;

    struct CtlEntry *ctl_entries;
    int engine_ready;

    int sound_player_sequence;
    lj_sound_state sounds[LJ_SOUND_BANKS];

    int16_t *render_pending;
    unsigned render_pending_frames;

    char error[256];
};

/* ---- util (libaseq_util.c) ---- */

void lj_set_error(libaseq *la, const char *fmt, ...);
const char *lj_version_name(void);
char *lj_strdup(const char *s);
int lj_file_exists(const char *path);
int lj_read_file(const char *path, char **out_data, size_t *out_size);
char *lj_strip_comments(const char *text);
const json_value *lj_resolve_if(const json_value *value);
int lj_ifdef_matches(const json_value *array);
const char *lj_json_string(const json_value *value);
const json_value *lj_object_get(const json_value *object, const char *key);
const json_value *lj_array_get(const json_value *array, size_t index);
size_t lj_array_size(const json_value *array);
int lj_number_double(const json_value *value, double *out);
int lj_number_long(const json_value *value, long *out);
int lj_member_present(const json_value *object, const char *key);
int lj_parse_json_file(const char *path, json_root *out, json_error *err);

/* ---- AIFC parsing (libaseq_aiff.c) ---- */

int lj_aifc_parse_file(const char *path, lj_aifc_sample *out);
void lj_aifc_free(lj_aifc_sample *sample);
int lj_adpcm_encode(lj_aifc_sample *sample);

/* ---- sample cache (libaseq_bank.c) ---- */

lj_sample *lj_sample_get(libaseq *la, const char *sample_dir,
                         const char *sample_bank, const char *sample_name);

/* ---- predictor table generation (libaseq_table.c) ---- */

int lj_generate_adpcm_book(lj_aifc_sample *sample);

/* ---- bank loading (libaseq_bank.c) ---- */

int lj_load_bank_file(libaseq *la, const char *path, const char *sample_dir,
                      int requested_id);

/* ---- sequence loading (libaseq_seq.c) ---- */

int lj_load_sequence_file(libaseq *la, const char *path, int requested_id,
                          const int *bank_ids, int bank_count);
int lj_register_bank_set(libaseq *la, int sequence_id, const int *bank_ids,
                         int bank_count);
int lj_find_sequence_name_by_id(libaseq *la, unsigned sequence_id,
                                char *out_name, size_t out_size);

#endif /* LIBASEQ_INTERNAL_H */
