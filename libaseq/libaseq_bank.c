#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "libaseq_internal.h"

typedef struct lj_env_build {
    const char *name;
    uint8_t *entries; /* big-endian AdsrEnvelope data */
    int count;
    struct AdsrEnvelope *dst;
} lj_env_build;

typedef struct lj_sample_build {
    const char *name;
    int sample_index; /* index into la->samples; stable across reallocs */
    struct AudioBankSample *dst;
} lj_sample_build;

static size_t lj_align_up(size_t value, size_t alignment) {
    return (value + alignment - 1u) & ~(alignment - 1u);
}

static void lj_put_be16(uint8_t *p, uint16_t value) {
    p[0] = (uint8_t) (value >> 8);
    p[1] = (uint8_t) value;
}

static const char *lj_basename(const char *path, char *buf, size_t cap) {
    const char *base = path;
    const char *p;
    size_t len;

    for (p = path; *p != '\0'; p++) {
        if (*p == '/' || *p == '\\') {
            base = p + 1;
        }
    }
    len = strlen(base);
    if (len > 5 && strcmp(base + len - 5, ".json") == 0) {
        len -= 5;
    }
    if (len >= cap) {
        len = cap - 1;
    }
    memcpy(buf, base, len);
    buf[len] = '\0';
    return buf;
}

lj_sample *lj_sample_get(libaseq *la, const char *sample_dir,
                         const char *sample_bank, const char *sample_name) {
    char key[512];
    char path[LJ_MAX_PATH];
    char dirs[3][LJ_MAX_PATH];
    char candidate[LJ_MAX_PATH];
    int dir_count = 0;
    int priority_dirs = 0;
    int pass;
    int d;
    int found = 0;
    lj_sample *sample;
    lj_sample *new_samples;
    int i;

    snprintf(key, sizeof(key), "%s/%s", sample_bank, sample_name);
    for (i = 0; i < la->sample_count; i++) {
        if (strcmp(la->samples[i].key, key) == 0) {
            return &la->samples[i];
        }
    }

    if (la->sample_count == la->sample_capacity) {
        int new_capacity = la->sample_capacity == 0 ? 32 : la->sample_capacity * 2;
        new_samples = (lj_sample *) realloc(la->samples,
                                            (size_t) new_capacity * sizeof(lj_sample));
        if (new_samples == NULL) {
            lj_set_error(la, "out of memory growing sample cache");
            return NULL;
        }
        la->samples = new_samples;
        la->sample_capacity = new_capacity;
    }

    sample = &la->samples[la->sample_count];
    memset(sample, 0, sizeof(*sample));
    sample->key = lj_strdup(key);
    if (sample->key == NULL) {
        lj_set_error(la, "out of memory copying sample key");
        return NULL;
    }

    if (sample_dir != NULL) {
        snprintf(dirs[dir_count++], LJ_MAX_PATH, "%s", sample_dir);
        priority_dirs++;
    }
    if (la->sample_dir != NULL) {
        snprintf(dirs[dir_count++], LJ_MAX_PATH, "%s", la->sample_dir);
        priority_dirs++;
    }
    /* Fallback only; callers should normally call libaseq_set_sample_dir(). */
    snprintf(dirs[dir_count++], LJ_MAX_PATH, "%s/samples", la->root);

    /* An explicitly selected sample directory wins over everything else.
     * It may be either the samples root (containing <sample_bank>/ folders)
     * or the specific sample-bank folder itself. */
    for (pass = 0; pass < 2 && !found; pass++) {
        const char *ext = pass == 0 ? "aifc" : "aiff";
        for (d = 0; d < priority_dirs && !found; d++) {
            snprintf(candidate, sizeof(candidate), "%s/%s/%s.%s", dirs[d],
                     sample_bank, sample_name, ext);
            if (lj_file_exists(candidate)) {
                snprintf(path, sizeof(path), "%s", candidate);
                found = 1;
            }
        }
    }
    for (pass = 0; pass < 2 && !found; pass++) {
        const char *ext = pass == 0 ? "aifc" : "aiff";
        for (d = 0; d < priority_dirs && !found; d++) {
            snprintf(candidate, sizeof(candidate), "%s/%s.%s", dirs[d],
                     sample_name, ext);
            if (lj_file_exists(candidate)) {
                snprintf(path, sizeof(path), "%s", candidate);
                found = 1;
            }
        }
    }
    /* Fallback search uses <samples root>/<sample_bank>/<name>. */
    for (pass = 0; pass < 2 && !found; pass++) {
        const char *ext = pass == 0 ? "aifc" : "aiff";
        for (d = priority_dirs; d < dir_count; d++) {
            snprintf(candidate, sizeof(candidate), "%s/%s/%s.%s", dirs[d],
                     sample_bank, sample_name, ext);
            if (lj_file_exists(candidate)) {
                snprintf(path, sizeof(path), "%s", candidate);
                found = 1;
                break;
            }
        }
    }

    if (!found) {
        snprintf(path, sizeof(path), "%s/samples/%s/%s.aifc", la->root,
                 sample_bank, sample_name);
        lj_set_error(la,
                     "could not find sample '%s' (looked in the configured "
                     "sample directories; expected %s or a .aiff file)",
                     sample_name, path);
        free(sample->key);
        sample->key = NULL;
        return NULL;
    }

    if (lj_aifc_parse_file(path, &sample->aifc) != 0) {
        lj_set_error(la, "could not parse sample '%s' (%s)", sample_name, path);
        free(sample->key);
        sample->key = NULL;
        return NULL;
    }

    if (sample->aifc.is_pcm) {
        if (lj_adpcm_encode(&sample->aifc) != 0) {
            lj_set_error(la, "could not encode PCM sample '%s' (%s)",
                         sample_name, path);
            lj_aifc_free(&sample->aifc);
            free(sample->key);
            sample->key = NULL;
            return NULL;
        }
    }

    la->sample_count++;
    return sample;
}

static int lj_env_find(lj_env_build *envs, int count, const char *name) {
    int i;
    if (name == NULL) {
        return -1;
    }
    for (i = 0; i < count; i++) {
        if (envs[i].name != NULL && strcmp(envs[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

static int lj_sample_find(lj_sample_build *samples, int count,
                          const char *name) {
    int i;
    if (name == NULL) {
        return -1;
    }
    for (i = 0; i < count; i++) {
        if (samples[i].name != NULL && strcmp(samples[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

static int lj_parse_envelope(const json_value *value, lj_env_build *out) {
    size_t count = lj_array_size(value);
    uint8_t *entries;
    size_t i;

    if (count == 0) {
        return -1;
    }
    entries = (uint8_t *) calloc(count, 4);
    if (entries == NULL) {
        return -1;
    }

    for (i = 0; i < count; i++) {
        const json_value *entry = lj_array_get(value, i);
        const char *word;
        long delay = 0;
        long arg = 0;

        if (entry == NULL) {
            free(entries);
            return -1;
        }
        if (json_type_get(entry) == JSON_STRING) {
            word = lj_json_string(entry);
            if (word == NULL) {
                free(entries);
                return -1;
            }
            if (strcmp(word, "stop") == 0) {
                delay = 0;
                arg = 0;
            } else if (strcmp(word, "hang") == 0) {
                delay = 0xFFFF;
                arg = 0;
            } else if (strcmp(word, "restart") == 0) {
                delay = 0xFFFD;
                arg = 0;
            } else {
                free(entries);
                return -1;
            }
        } else if (json_type_get(entry) == JSON_ARRAY && lj_array_size(entry) == 2) {
            const json_value *first = lj_array_get(entry, 0);
            const json_value *second = lj_array_get(entry, 1);
            if (json_type_get(first) == JSON_STRING) {
                const char *op = lj_json_string(first);
                if (op == NULL || strcmp(op, "goto") != 0) {
                    free(entries);
                    return -1;
                }
                delay = 0xFFFE;
                if (!lj_number_long(second, &arg)) {
                    free(entries);
                    return -1;
                }
            } else if (!lj_number_long(first, &delay) ||
                       !lj_number_long(second, &arg)) {
                free(entries);
                return -1;
            }
        } else {
            free(entries);
            return -1;
        }

        lj_put_be16(entries + i * 4, (uint16_t) delay);
        lj_put_be16(entries + i * 4 + 2, (uint16_t) arg);
    }

    out->entries = entries;
    out->count = (int) count;
    return 0;
}

static void lj_collect_sound_name(const json_value *value,
                                  const char **names, int *count, int capacity) {
    const char *name = NULL;
    const json_value *resolved = lj_resolve_if(value);
    int i;

    if (resolved == NULL) {
        return;
    }
    if (json_type_get(resolved) == JSON_STRING) {
        name = lj_json_string(resolved);
    } else if (json_type_get(resolved) == JSON_OBJECT) {
        name = lj_json_string(lj_resolve_if(json_object_get(resolved, "sample")));
    }
    if (name == NULL || *count >= capacity) {
        return;
    }
    for (i = 0; i < *count; i++) {
        if (strcmp(names[i], name) == 0) {
            return;
        }
    }
    names[(*count)++] = name;
}

static int lj_make_sound(libaseq *la, const json_value *value,
                         lj_sample_build *samples, int sample_count,
                         struct AudioBankSound *out) {
    const json_value *resolved = lj_resolve_if(value);
    const char *name = NULL;
    const json_value *tuning_value = NULL;
    int index;
    double tuning = 0.0;
    int have_tuning = 0;

    out->sample = NULL;
    out->tuning = 0.0f;

    if (resolved == NULL) {
        return 0;
    }
    if (json_type_get(resolved) == JSON_STRING) {
        name = lj_json_string(resolved);
    } else if (json_type_get(resolved) == JSON_OBJECT) {
        name = lj_json_string(lj_resolve_if(json_object_get(resolved, "sample")));
        tuning_value = lj_resolve_if(json_object_get(resolved, "tuning"));
        if (tuning_value != NULL) {
            have_tuning = lj_number_double(tuning_value, &tuning);
        }
    }

    if (name == NULL) {
        return 0;
    }

    index = lj_sample_find(samples, sample_count, name);
    if (index < 0) {
        return -1;
    }
    out->sample = samples[index].dst;
    if (have_tuning) {
        out->tuning = (f32) tuning;
    } else {
        out->tuning = (f32) (la->samples[samples[index].sample_index].aifc.sample_rate /
                             32000.0);
    }
    return 0;
}

static int lj_instrument_enabled(const json_value *instrument) {
    const json_value *ifdef;
    if (instrument == NULL ||
        json_type_get(instrument) == JSON_NULL) {
        return 0;
    }
    ifdef = json_object_get(instrument, "ifdef");
    if (ifdef == NULL) {
        return 1;
    }
    return lj_ifdef_matches(ifdef);
}

int lj_load_bank_file(libaseq *la, const char *path, const char *sample_dir,
                      int requested_id) {
    json_root root;
    json_error json_err;
    const json_value *top;
    const json_value *envelopes_obj;
    const json_value *instruments_obj;
    const json_value *instrument_list;
    const json_value *percussion;
    const json_value *sample_bank_value;
    const char *sample_bank;
    char bank_name[256];
    char json_error_text[64];
    size_t num_envelopes = 0;
    size_t num_instruments = 0;
    size_t num_drums = 0;
    int drum_index;
    int i;
    int env_index;
    int sample_capacity;
    int sample_count = 0;
    const char **sample_names = NULL;
    lj_env_build *envs = NULL;
    lj_sample_build *samples = NULL;
    size_t *book_offs = NULL;
    size_t *loop_offs = NULL;
    size_t *env_offs = NULL;
    size_t header_size;
    size_t drums_array_off = 0;
    size_t instruments_off;
    size_t drums_off;
    size_t samples_off;
    size_t total_size;
    struct AudioBank *bank;
    int bank_id;
    int result = LIBASEQ_ERROR;

    memset(&root, 0, sizeof(root));

    lj_basename(path, bank_name, sizeof(bank_name));

    /* Already loaded? */
    for (i = 0; i < LJ_MAX_BANKS; i++) {
        if (la->banks[i].loaded &&
            strcmp(la->banks[i].name, bank_name) == 0) {
            return la->banks[i].id;
        }
    }

    if (lj_parse_json_file(path, &root, &json_err) != 0) {
        if (json_err.code != JSON_OK) {
            snprintf(json_error_text, sizeof(json_error_text), "%s at %lu",
                     json_error_to_string(json_err.code),
                     (unsigned long) json_err.offset);
            lj_set_error(la, "could not parse bank JSON '%s': %s", path,
                         json_error_text);
        } else {
            lj_set_error(la, "could not read bank JSON '%s'", path);
        }
        return LIBASEQ_ERROR_JSON;
    }

    top = json_root_value(&root);
    if (top == NULL || json_type_get(top) != JSON_OBJECT) {
        lj_set_error(la, "bank JSON '%s' has no top-level object", path);
        result = LIBASEQ_ERROR_JSON;
        goto cleanup;
    }

    sample_bank_value = lj_resolve_if(json_object_get(top, "sample_bank"));
    sample_bank = lj_json_string(sample_bank_value);
    if (sample_bank == NULL) {
        lj_set_error(la, "bank '%s' has no sample_bank string", bank_name);
        result = LIBASEQ_ERROR_JSON;
        goto cleanup;
    }

    envelopes_obj = lj_resolve_if(json_object_get(top, "envelopes"));
    instruments_obj = lj_resolve_if(json_object_get(top, "instruments"));
    instrument_list = lj_resolve_if(json_object_get(top, "instrument_list"));

    if (envelopes_obj == NULL || json_type_get(envelopes_obj) != JSON_OBJECT ||
        instruments_obj == NULL || json_type_get(instruments_obj) != JSON_OBJECT ||
        instrument_list == NULL || json_type_get(instrument_list) != JSON_ARRAY) {
        lj_set_error(la, "bank '%s' is missing envelopes/instruments/instrument_list",
                     bank_name);
        result = LIBASEQ_ERROR_JSON;
        goto cleanup;
    }

    num_envelopes = json_object_size(envelopes_obj);
    num_instruments = lj_array_size(instrument_list);
    if (num_instruments == 0 || num_instruments > 255) {
        lj_set_error(la, "bank '%s' has invalid instrument_list size %lu",
                     bank_name, (unsigned long) num_instruments);
        result = LIBASEQ_ERROR_FORMAT;
        goto cleanup;
    }

    percussion = lj_resolve_if(json_object_get(instruments_obj, "percussion"));
    num_drums = lj_array_size(percussion);
    if (num_drums > 255) {
        lj_set_error(la, "bank '%s' has too many drums (%lu)", bank_name,
                     (unsigned long) num_drums);
        result = LIBASEQ_ERROR_FORMAT;
        goto cleanup;
    }

    envs = (lj_env_build *) calloc(num_envelopes, sizeof(lj_env_build));
    if (envs == NULL) {
        lj_set_error(la, "out of memory parsing bank '%s'", bank_name);
        result = LIBASEQ_ERROR_MEMORY;
        goto cleanup;
    }

    for (i = 0; i < (int) num_envelopes; i++) {
        const char *key;
        size_t key_len;
        const json_value *value =
            json_object_member_at(envelopes_obj, (size_t) i, &key, &key_len);
        (void) key_len;
        envs[i].name = key;
        value = lj_resolve_if(value);
        if (lj_parse_envelope(value, &envs[i]) != 0) {
            lj_set_error(la, "bank '%s' has an invalid envelope '%s'", bank_name,
                         key);
            result = LIBASEQ_ERROR_FORMAT;
            goto cleanup;
        }
    }

    /* Collect every distinct sample referenced by the bank. */
    sample_capacity = (int) (num_instruments * 3 + num_drums);
    if (sample_capacity < 1) {
        sample_capacity = 1;
    }
    sample_names = (const char **) calloc((size_t) sample_capacity,
                                          sizeof(const char *));
    if (sample_names == NULL) {
        lj_set_error(la, "out of memory parsing bank '%s'", bank_name);
        result = LIBASEQ_ERROR_MEMORY;
        goto cleanup;
    }

    for (i = 0; i < (int) num_instruments; i++) {
        const char *name = lj_json_string(lj_array_get(instrument_list, (size_t) i));
        const json_value *instrument;
        if (name == NULL) {
            continue;
        }
        instrument = json_object_get(instruments_obj, name);
        if (!lj_instrument_enabled(instrument)) {
            continue;
        }
        lj_collect_sound_name(json_object_get(instrument, "sound_lo"),
                              sample_names, &sample_count, sample_capacity);
        lj_collect_sound_name(json_object_get(instrument, "sound"),
                              sample_names, &sample_count, sample_capacity);
        lj_collect_sound_name(json_object_get(instrument, "sound_hi"),
                              sample_names, &sample_count, sample_capacity);
    }

    for (drum_index = 0; drum_index < (int) num_drums; drum_index++) {
        const json_value *drum = lj_array_get(percussion, (size_t) drum_index);
        lj_collect_sound_name(lj_resolve_if(json_object_get(drum, "sound")),
                              sample_names, &sample_count, sample_capacity);
    }

    samples = (lj_sample_build *) calloc((size_t) sample_count,
                                         sizeof(lj_sample_build));
    if (samples == NULL && sample_count != 0) {
        lj_set_error(la, "out of memory parsing bank '%s'", bank_name);
        result = LIBASEQ_ERROR_MEMORY;
        goto cleanup;
    }

    for (i = 0; i < sample_count; i++) {
        lj_sample *sample;
        samples[i].name = sample_names[i];
        sample = lj_sample_get(la, sample_dir, sample_bank, sample_names[i]);
        if (sample == NULL) {
            result = LIBASEQ_ERROR_IO;
            goto cleanup;
        }
        samples[i].sample_index = (int) (sample - la->samples);
    }

    book_offs = (size_t *) calloc((size_t) sample_count, sizeof(size_t));
    loop_offs = (size_t *) calloc((size_t) sample_count, sizeof(size_t));
    env_offs = (size_t *) calloc(num_envelopes, sizeof(size_t));
    if ((book_offs == NULL && sample_count != 0) ||
        (loop_offs == NULL && sample_count != 0) ||
        (env_offs == NULL && num_envelopes != 0)) {
        lj_set_error(la, "out of memory laying out bank '%s'", bank_name);
        result = LIBASEQ_ERROR_MEMORY;
        goto cleanup;
    }

    header_size = offsetof(struct AudioBank, instruments) +
                  num_instruments * sizeof(struct Instrument *);
    total_size = lj_align_up(header_size, 16);
    drums_array_off = total_size;
    total_size += num_drums * sizeof(struct Drum *);
    total_size = lj_align_up(total_size, 16);
    instruments_off = total_size;
    total_size += num_instruments * sizeof(struct Instrument);
    total_size = lj_align_up(total_size, 16);
    drums_off = total_size;
    total_size += num_drums * sizeof(struct Drum);
    total_size = lj_align_up(total_size, 16);
    samples_off = total_size;
    total_size += (size_t) sample_count * sizeof(struct AudioBankSample);
    total_size = lj_align_up(total_size, 16);

    for (i = 0; i < sample_count; i++) {
        const lj_sample *sample = &la->samples[samples[i].sample_index];
        size_t book_size = offsetof(struct AdpcmBook, book) +
                           (size_t) sample->aifc.order *
                               (size_t) sample->aifc.npredictors * 16u;
        book_offs[i] = total_size;
        total_size += book_size;
        total_size = lj_align_up(total_size, 16);
        loop_offs[i] = total_size;
        total_size += sizeof(struct AdpcmLoop);
        total_size = lj_align_up(total_size, 16);
    }

    for (i = 0; i < (int) num_envelopes; i++) {
        env_offs[i] = total_size;
        total_size += (size_t) envs[i].count * sizeof(struct AdsrEnvelope);
        total_size = lj_align_up(total_size, 8);
    }

    if (total_size > 0x7FFFFFFFu) {
        lj_set_error(la, "bank '%s' is too large", bank_name);
        result = LIBASEQ_ERROR_RANGE;
        goto cleanup;
    }

    if (requested_id < 0) {
        bank_id = -1;
        for (i = 0; i < LJ_MAX_BANKS; i++) {
            if (!la->banks[i].loaded) {
                bank_id = i;
                break;
            }
        }
        if (bank_id < 0) {
            lj_set_error(la, "no free bank ids");
            result = LIBASEQ_ERROR_RANGE;
            goto cleanup;
        }
    } else {
        bank_id = requested_id;
        if (bank_id >= LJ_MAX_BANKS || bank_id >= MAX_NUM_SOUNDBANKS) {
            lj_set_error(la, "bank id %d is out of range", bank_id);
            result = LIBASEQ_ERROR_RANGE;
            goto cleanup;
        }
        if (la->banks[bank_id].loaded) {
            lj_set_error(la, "bank id %d is already in use by '%s'", bank_id,
                         la->banks[bank_id].name);
            result = LIBASEQ_ERROR_RANGE;
            goto cleanup;
        }
    }

    if (gCtlEntries == NULL) {
        lj_set_error(la, "audio engine is not initialized");
        result = LIBASEQ_ERROR_ENGINE;
        goto cleanup;
    }

#if defined(VERSION_SH) || defined(VERSION_CN)
    bank = (struct AudioBank *) alloc_bank_or_seq(1, (s32) total_size, 1,
                                                  bank_id);
#else
    bank = (struct AudioBank *) alloc_bank_or_seq(&gBankLoadedPool, 1,
                                                  (u32) total_size, 1, bank_id);
#endif
    if (bank == NULL) {
        lj_set_error(la, "not enough bank pool memory for '%s' (%lu bytes)",
                     bank_name, (unsigned long) total_size);
        result = LIBASEQ_ERROR_MEMORY;
        goto cleanup;
    }
    memset(bank, 0, total_size);

    bank->drums = num_drums != 0
                      ? (struct Drum **) ((uint8_t *) bank + drums_array_off)
                      : NULL;
    for (i = 0; i < (int) num_instruments; i++) {
        bank->instruments[i] = NULL;
    }

    for (i = 0; i < sample_count; i++) {
        lj_sample *sample = &la->samples[samples[i].sample_index];
        struct AudioBankSample *bank_sample =
            (struct AudioBankSample *) ((uint8_t *) bank + samples_off +
                                        (size_t) i * sizeof(struct AudioBankSample));
        struct AdpcmBook *book =
            (struct AdpcmBook *) ((uint8_t *) bank + book_offs[i]);
        struct AdpcmLoop *loop =
            (struct AdpcmLoop *) ((uint8_t *) bank + loop_offs[i]);

#if defined(VERSION_SH) || defined(VERSION_CN)
        bank_sample->codec = CODEC_ADPCM;
        bank_sample->medium = 0;
        bank_sample->bit1 = 0;
        bank_sample->isPatched = 1;
        bank_sample->size = (u32) sample->aifc.data_size;
#else
        bank_sample->unused = 0;
        bank_sample->loaded = 1;
        bank_sample->sampleSize = (u32) sample->aifc.data_size;
#endif
        bank_sample->sampleAddr = sample->aifc.data;
        bank_sample->loop = loop;
        bank_sample->book = book;

        book->order = sample->aifc.order;
        book->npredictors = sample->aifc.npredictors;
        memcpy(book->book, sample->aifc.book_table,
               (size_t) sample->aifc.order * (size_t) sample->aifc.npredictors *
                   sizeof(int16_t) * 8u);

        loop->start = sample->aifc.loop_start;
        loop->end = sample->aifc.loop_end;
        loop->count = (u32) sample->aifc.loop_count;
        loop->pad = 0;
        memcpy(loop->state, sample->aifc.loop_state, sizeof(loop->state));

        samples[i].dst = bank_sample;
    }

    for (i = 0; i < (int) num_envelopes; i++) {
        envs[i].dst = (struct AdsrEnvelope *) ((uint8_t *) bank + env_offs[i]);
        memcpy(envs[i].dst, envs[i].entries,
               (size_t) envs[i].count * sizeof(struct AdsrEnvelope));
    }

    for (i = 0; i < (int) num_instruments; i++) {
        const char *name =
            lj_json_string(lj_array_get(instrument_list, (size_t) i));
        const json_value *instrument;
        struct Instrument *dst;
        const char *envelope_name;
        long value;

        if (name == NULL) {
            continue;
        }
        instrument = json_object_get(instruments_obj, name);
        if (!lj_instrument_enabled(instrument)) {
            continue;
        }
        envelope_name = lj_json_string(lj_resolve_if(
            json_object_get(instrument, "envelope")));
        env_index = lj_env_find(envs, (int) num_envelopes, envelope_name);
        if (env_index < 0) {
            lj_set_error(la, "instrument '%s' references unknown envelope '%s'",
                         name, envelope_name != NULL ? envelope_name : "(null)");
            result = LIBASEQ_ERROR_FORMAT;
            goto cleanup;
        }

        dst = (struct Instrument *) ((uint8_t *) bank + instruments_off +
                                     (size_t) i * sizeof(struct Instrument));
        dst->loaded = 1;
        dst->normalRangeLo = 0;
        dst->normalRangeHi = 127;
        if (lj_number_long(lj_resolve_if(json_object_get(instrument,
                                                         "normal_range_lo")),
                           &value)) {
            dst->normalRangeLo = (u8) value;
        }
        if (lj_number_long(lj_resolve_if(json_object_get(instrument,
                                                         "normal_range_hi")),
                           &value)) {
            dst->normalRangeHi = (u8) value;
        }
        dst->releaseRate = 0;
        if (lj_number_long(lj_resolve_if(json_object_get(instrument,
                                                         "release_rate")),
                           &value)) {
            dst->releaseRate = (u8) value;
        }
        dst->envelope = envs[env_index].dst;

        if (lj_make_sound(la, json_object_get(instrument, "sound_lo"), samples,
                          sample_count, &dst->lowNotesSound) != 0 ||
            lj_make_sound(la, json_object_get(instrument, "sound"), samples,
                          sample_count, &dst->normalNotesSound) != 0 ||
            lj_make_sound(la, json_object_get(instrument, "sound_hi"), samples,
                          sample_count, &dst->highNotesSound) != 0) {
            lj_set_error(la, "instrument '%s' references an unknown sample",
                         name);
            result = LIBASEQ_ERROR_FORMAT;
            goto cleanup;
        }

        bank->instruments[i] = dst;
    }

    for (drum_index = 0; drum_index < (int) num_drums; drum_index++) {
        const json_value *drum = lj_array_get(percussion, (size_t) drum_index);
        struct Drum *dst = (struct Drum *) ((uint8_t *) bank + drums_off +
                                            (size_t) drum_index * sizeof(struct Drum));
        const char *envelope_name;
        long value;

        if (drum == NULL || json_type_get(drum) != JSON_OBJECT) {
            lj_set_error(la, "bank '%s' has an invalid drum %d", bank_name,
                         drum_index);
            result = LIBASEQ_ERROR_FORMAT;
            goto cleanup;
        }
        envelope_name = lj_json_string(lj_resolve_if(
            json_object_get(drum, "envelope")));
        env_index = lj_env_find(envs, (int) num_envelopes, envelope_name);
        if (env_index < 0) {
            lj_set_error(la, "drum %d references unknown envelope '%s'",
                         drum_index,
                         envelope_name != NULL ? envelope_name : "(null)");
            result = LIBASEQ_ERROR_FORMAT;
            goto cleanup;
        }

        dst->loaded = 1;
        dst->releaseRate = 0;
        dst->pan = 0;
        if (lj_number_long(lj_resolve_if(json_object_get(drum, "release_rate")),
                           &value)) {
            dst->releaseRate = (u8) value;
        }
        if (lj_number_long(lj_resolve_if(json_object_get(drum, "pan")), &value)) {
            dst->pan = (u8) value;
        }
        dst->envelope = envs[env_index].dst;
        if (lj_make_sound(la, json_object_get(drum, "sound"), samples,
                          sample_count, &dst->sound) != 0) {
            lj_set_error(la, "drum %d references an unknown sample", drum_index);
            result = LIBASEQ_ERROR_FORMAT;
            goto cleanup;
        }

        bank->drums[drum_index] = dst;
    }

    gCtlEntries[bank_id].numInstruments = (u8) num_instruments;
    gCtlEntries[bank_id].numDrums = (u8) num_drums;
#if defined(VERSION_SH) || defined(VERSION_CN)
    gCtlEntries[bank_id].bankId1 = 0xFF;
    gCtlEntries[bank_id].bankId2 = 0xFF;
#endif
    gCtlEntries[bank_id].instruments = bank->instruments;
    gCtlEntries[bank_id].drums = bank->drums;
    gBankLoadStatus[bank_id] = SOUND_LOAD_STATUS_COMPLETE;

    la->banks[bank_id].name = lj_strdup(bank_name);
    if (la->banks[bank_id].name == NULL) {
        lj_set_error(la, "out of memory recording bank '%s'", bank_name);
        memset(&gCtlEntries[bank_id], 0, sizeof(gCtlEntries[bank_id]));
        gBankLoadStatus[bank_id] = SOUND_LOAD_STATUS_NOT_LOADED;
        result = LIBASEQ_ERROR_MEMORY;
        goto cleanup;
    }
    la->banks[bank_id].loaded = 1;
    la->banks[bank_id].id = bank_id;
    la->banks[bank_id].bank = bank;
    if (bank_id >= la->bank_count) {
        la->bank_count = bank_id + 1;
    }

    result = bank_id;

cleanup:
    free(sample_names);
    free(samples);
    free(book_offs);
    free(loop_offs);
    free(env_offs);
    if (envs != NULL) {
        for (i = 0; i < (int) num_envelopes; i++) {
            free(envs[i].entries);
        }
    }
    free(envs);
    json_free(&root);
    return result;
}
