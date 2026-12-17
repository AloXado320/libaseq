#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "libaseq_internal.h"

static const char *lj_seq_basename(const char *path, char *buf, size_t cap) {
    const char *base = path;
    const char *p;
    const char *dot;
    size_t len;

    for (p = path; *p != '\0'; p++) {
        if (*p == '/' || *p == '\\') {
            base = p + 1;
        }
    }
    dot = strrchr(base, '.');
    len = (dot != NULL && dot != base) ? (size_t) (dot - base) : strlen(base);
    if (len >= cap) {
        len = cap - 1;
    }
    memcpy(buf, base, len);
    buf[len] = '\0';
    return buf;
}

static int lj_seq_id_from_name(const char *name) {
    int value = 0;
    int digits = 0;
    const char *p = name;

    while (*p != '\0') {
        int digit;
        if (*p >= '0' && *p <= '9') {
            digit = *p - '0';
        } else if (*p >= 'a' && *p <= 'f') {
            digit = *p - 'a' + 10;
        } else if (*p >= 'A' && *p <= 'F') {
            digit = *p - 'A' + 10;
        } else {
            break;
        }
        value = value * 16 + digit;
        digits++;
        p++;
        if (value >= LJ_MAX_SEQUENCES) {
            return -1;
        }
    }
    if (digits == 0) {
        return -1;
    }
    /* Only accept a prefix like "03" (followed by '_' or end of string). */
    if (*p != '\0' && *p != '_') {
        return -1;
    }
    return value;
}

int lj_register_bank_set(libaseq *la, int sequence_id, const int *bank_ids,
                         int bank_count) {
    uint8_t *storage = (uint8_t *) la->bank_set_storage;
    size_t needed;
    int i;

    if (sequence_id < 0 || sequence_id >= LJ_MAX_SEQUENCES) {
        lj_set_error(la, "sequence id %d is out of range", sequence_id);
        return LIBASEQ_ERROR_RANGE;
    }
    if (bank_count <= 0 || bank_count > LJ_MAX_BANKS_PER_SEQ) {
        lj_set_error(la, "invalid bank count %d for sequence %d", bank_count,
                     sequence_id);
        return LIBASEQ_ERROR_RANGE;
    }

    needed = (size_t) bank_count + 1u;
    if (la->bank_set_next + needed > la->bank_set_size) {
        lj_set_error(la, "bank set table is full");
        return LIBASEQ_ERROR_MEMORY;
    }

    /* The in-memory layout expected by the engine is:
     *   u16 offsets[sequence_count]
     *   u8  count, bank_id (last JSON entry first), ...
     */
    la->bank_set_storage[sequence_id] = (uint16_t) la->bank_set_next;
    storage[la->bank_set_next] = (uint8_t) bank_count;
    for (i = 0; i < bank_count; i++) {
        int bank = bank_ids[bank_count - 1 - i];
        if (bank < 0 || bank > 0xFF) {
            lj_set_error(la, "bank id %d is out of range", bank);
            return LIBASEQ_ERROR_RANGE;
        }
        storage[la->bank_set_next + 1u + (size_t) i] = (uint8_t) bank;
    }
    la->bank_set_next += needed;
    if (la->bank_set_next & 1u) {
        la->bank_set_next++;
    }
    return LIBASEQ_OK;
}

int lj_load_sequence_file(libaseq *la, const char *path, int requested_id,
                          const int *bank_ids, int bank_count) {
    char sequence_name[256];
    char *data = NULL;
    size_t size = 0;
    int sequence_id;
    int i;

    if (la == NULL || path == NULL || bank_ids == NULL) {
        return LIBASEQ_ERROR;
    }

    lj_seq_basename(path, sequence_name, sizeof(sequence_name));

    for (i = 0; i < LJ_MAX_SEQUENCES; i++) {
        if (la->seqs[i].loaded &&
            strcmp(la->seqs[i].name, sequence_name) == 0) {
            return i;
        }
    }

    if (requested_id < 0) {
        sequence_id = lj_seq_id_from_name(sequence_name);
        if (sequence_id < 0 || sequence_id >= LJ_MAX_SEQUENCES ||
            la->seqs[sequence_id].loaded) {
            sequence_id = -1;
            for (i = 0; i < LJ_MAX_SEQUENCES; i++) {
                if (!la->seqs[i].loaded) {
                    sequence_id = i;
                    break;
                }
            }
        }
        if (sequence_id < 0) {
            lj_set_error(la, "no free sequence ids");
            return LIBASEQ_ERROR_RANGE;
        }
    } else {
        sequence_id = requested_id;
        if (sequence_id >= LJ_MAX_SEQUENCES) {
            lj_set_error(la, "sequence id %d is out of range", sequence_id);
            return LIBASEQ_ERROR_RANGE;
        }
        if (la->seqs[sequence_id].loaded) {
            lj_set_error(la, "sequence id %d is already in use by '%s'",
                         sequence_id, la->seqs[sequence_id].name);
            return LIBASEQ_ERROR_RANGE;
        }
    }

    if (lj_read_file(path, &data, &size) != 0) {
        lj_set_error(la, "could not read sequence '%s'", path);
        return LIBASEQ_ERROR_IO;
    }
    if (size == 0 || size > 0x7FFFFFFFu) {
        free(data);
        lj_set_error(la, "sequence '%s' has an invalid size", path);
        return LIBASEQ_ERROR_FORMAT;
    }

    if (lj_register_bank_set(la, sequence_id, bank_ids, bank_count) != LIBASEQ_OK) {
        free(data);
        return LIBASEQ_ERROR;
    }

    la->seqs[sequence_id].name = lj_strdup(sequence_name);
    if (la->seqs[sequence_id].name == NULL) {
        free(data);
        lj_set_error(la, "out of memory recording sequence '%s'",
                     sequence_name);
        return LIBASEQ_ERROR_MEMORY;
    }
    la->seqs[sequence_id].data = (uint8_t *) data;
    la->seqs[sequence_id].size = size;
    la->seqs[sequence_id].bank_count = bank_count;
    la->seqs[sequence_id].default_bank = bank_ids[0];
    la->seqs[sequence_id].loaded = 1;
    gSeqLoadStatus[sequence_id] = SOUND_LOAD_STATUS_COMPLETE;
    if (sequence_id >= la->seq_count) {
        la->seq_count = sequence_id + 1;
    }
    return sequence_id;
}

static int lj_ensure_sequence_json(libaseq *la) {
    char path[LJ_MAX_PATH];
    json_error json_err;

    if (la->seq_json_loaded) {
        return 0;
    }
    if (la->sequences_json != NULL) {
        snprintf(path, sizeof(path), "%s", la->sequences_json);
    } else {
        snprintf(path, sizeof(path), "%s/sequences.json", la->root);
    }
    if (lj_parse_json_file(path, &la->seq_json, &json_err) != 0) {
        lj_set_error(la, "could not parse '%s'", path);
        return -1;
    }
    la->seq_json_loaded = 1;
    return 0;
}

int lj_find_sequence_name_by_id(libaseq *la, unsigned sequence_id,
                                char *out_name, size_t out_size) {
    const json_value *top;
    size_t count;
    size_t i;

    if (la == NULL || out_name == NULL || out_size == 0) {
        return LIBASEQ_ERROR;
    }
    if (lj_ensure_sequence_json(la) != 0) {
        return LIBASEQ_ERROR_JSON;
    }
    top = json_root_value(&la->seq_json);
    count = json_object_size(top);
    for (i = 0; i < count; i++) {
        const char *key;
        size_t key_len;
        int id;
        json_object_member_at(top, i, &key, &key_len);
        (void) key_len;
        id = lj_seq_id_from_name(key);
        if (id == (int) sequence_id) {
            snprintf(out_name, out_size, "%s", key);
            return LIBASEQ_OK;
        }
    }
    return LIBASEQ_ERROR_NOT_FOUND;
}

static int lj_find_sequence_path(libaseq *la, const char *name, char *out_path,
                                 size_t out_size) {
    char dirs[3][LJ_MAX_PATH];
    int dir_count = 0;
    int i;

    if (la->sequence_dir != NULL) {
        snprintf(dirs[dir_count++], LJ_MAX_PATH, "%s", la->sequence_dir);
    } else {
        snprintf(dirs[dir_count++], LJ_MAX_PATH, "%s/sequences/%s", la->root,
                 la->version);
        if (strcmp(la->version, "cn") == 0) {
            snprintf(dirs[dir_count++], LJ_MAX_PATH, "%s/sequences/sh",
                     la->root);
        }
        snprintf(dirs[dir_count++], LJ_MAX_PATH, "%s/sequences", la->root);
    }

    for (i = 0; i < dir_count; i++) {
        snprintf(out_path, out_size, "%s/%s.m64", dirs[i], name);
        if (lj_file_exists(out_path)) {
            return LIBASEQ_OK;
        }
    }
    return LIBASEQ_ERROR_NOT_FOUND;
}

int libaseq_load_sequence_name(libaseq *la, const char *sequence_name) {
    char name[256];
    char path[LJ_MAX_PATH];
    const json_value *top;
    const json_value *entry;
    const json_value *banks_value;
    const json_value *bank_value;
    size_t bank_count;
    int bank_ids[LJ_MAX_BANKS_PER_SEQ];
    int i;
    int sequence_id;

    if (la == NULL || sequence_name == NULL) {
        return LIBASEQ_ERROR;
    }

    lj_seq_basename(sequence_name, name, sizeof(name));

    if (lj_ensure_sequence_json(la) != 0) {
        return LIBASEQ_ERROR_JSON;
    }

    top = json_root_value(&la->seq_json);
    entry = lj_resolve_if(lj_object_get(top, name));
    if (entry == NULL) {
        lj_set_error(la, "sequence '%s' is not listed in sequences.json", name);
        return LIBASEQ_ERROR_NOT_FOUND;
    }

    banks_value = entry;
    if (json_type_get(banks_value) == JSON_OBJECT) {
        const json_value *ifdef = json_object_get(entry, "ifdef");
        if (ifdef != NULL && !lj_ifdef_matches(ifdef)) {
            lj_set_error(la, "sequence '%s' is not enabled for this version",
                         name);
            return LIBASEQ_ERROR_NOT_FOUND;
        }
        banks_value = lj_resolve_if(lj_object_get(entry, "banks"));
    }
    if (banks_value == NULL || json_type_get(banks_value) != JSON_ARRAY) {
        lj_set_error(la, "sequence '%s' has no bank list", name);
        return LIBASEQ_ERROR_JSON;
    }

    bank_count = lj_array_size(banks_value);
    if (bank_count == 0 || bank_count > LJ_MAX_BANKS_PER_SEQ) {
        lj_set_error(la, "sequence '%s' has invalid bank count %lu", name,
                     (unsigned long) bank_count);
        return LIBASEQ_ERROR_FORMAT;
    }

    for (i = 0; i < (int) bank_count; i++) {
        const char *bank_name;
        int bank_id;
        bank_value = lj_resolve_if(lj_array_get(banks_value, (size_t) i));
        bank_name = lj_json_string(bank_value);
        if (bank_name == NULL) {
            lj_set_error(la, "sequence '%s' has an invalid bank list", name);
            return LIBASEQ_ERROR_JSON;
        }
        bank_id = libaseq_load_bank_name(la, bank_name);
        if (bank_id < 0) {
            return bank_id;
        }
        bank_ids[i] = bank_id;
    }

    sequence_id = lj_seq_id_from_name(name);
    if (sequence_id < 0) {
        sequence_id = -1;
    }

    if (lj_find_sequence_path(la, name, path, sizeof(path)) != LIBASEQ_OK) {
        lj_set_error(la,
                     "could not find sequence file for '%s' in the configured "
                     "sequence directory",
                     name);
        return LIBASEQ_ERROR_NOT_FOUND;
    }

    return lj_load_sequence_file(la, path, sequence_id, bank_ids, (int) bank_count);
}

int libaseq_load_sequence(libaseq *la, const char *sequence_spec) {
    char name[256];
    char *end = NULL;
    unsigned long id;

    if (la == NULL || sequence_spec == NULL) {
        return LIBASEQ_ERROR;
    }

    /* A bare number selects the sequence with that hex id from sequences.json. */
    id = strtoul(sequence_spec, &end, 16);
    if (end != sequence_spec && end != NULL && *end == '\0' &&
        id < LJ_MAX_SEQUENCES) {
        if (lj_find_sequence_name_by_id(la, (unsigned) id, name,
                                        sizeof(name)) != LIBASEQ_OK) {
            lj_set_error(la, "sequence id %lu is not listed in sequences.json",
                         id);
            return LIBASEQ_ERROR_NOT_FOUND;
        }
        return libaseq_load_sequence_name(la, name);
    }

    return libaseq_load_sequence_name(la, sequence_spec);
}
