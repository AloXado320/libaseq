#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "libaseq_internal.h"

static uint16_t lj_be16(const uint8_t *p) {
    return (uint16_t) (((uint16_t) p[0] << 8) | p[1]);
}

static uint32_t lj_be32(const uint8_t *p) {
    return ((uint32_t) p[0] << 24) | ((uint32_t) p[1] << 16) |
           ((uint32_t) p[2] << 8) | (uint32_t) p[3];
}

static uint64_t lj_be64(const uint8_t *p) {
    return ((uint64_t) lj_be32(p) << 32) | (uint64_t) lj_be32(p + 4);
}

static double lj_extended_to_double(const uint8_t *p) {
    uint16_t exp_bits = lj_be16(p);
    uint64_t mantissa = lj_be64(p + 2);
    int sign;
    int exponent;
    double fraction;

    sign = (exp_bits & 0x8000) ? -1 : 1;
    exponent = exp_bits & 0x7FFF;
    if (exponent == 0 && mantissa == 0) {
        return 0.0;
    }
    if (exponent == 0x7FFF) {
        return 0.0;
    }
    /* The explicit integer bit means the mantissa is in [1, 2). */
    fraction = (double) mantissa / 9223372036854775808.0;
    return sign * ldexp(fraction, exponent - 0x3FFF);
}

static int lj_parse_codes(const uint8_t *data, size_t size,
                          lj_aifc_sample *out) {
    int32_t order;
    int32_t npredictors;
    size_t table_values;
    size_t i;

    if (size < 6) {
        return -1;
    }
    if (lj_be16(data) != 1) {
        return -1;
    }
    order = (int16_t) lj_be16(data + 2);
    npredictors = (int16_t) lj_be16(data + 4);
    if (order <= 0 || npredictors <= 0 || order > 16 || npredictors > 64) {
        return -1;
    }
    table_values = (size_t) order * (size_t) npredictors * 8u;
    if (size < 6 + table_values * 2u) {
        return -1;
    }
    out->book_table = (int16_t *) malloc(table_values * sizeof(int16_t));
    if (out->book_table == NULL) {
        return -1;
    }
    for (i = 0; i < table_values; i++) {
        out->book_table[i] = (int16_t) lj_be16(data + 6 + i * 2u);
    }
    out->order = order;
    out->npredictors = npredictors;
    return 0;
}

static int lj_parse_loops(const uint8_t *data, size_t size,
                          lj_aifc_sample *out) {
    int32_t count;
    size_t i;

    if (size < 16) {
        return -1;
    }
    if (lj_be16(data) != 1 || lj_be16(data + 2) != 1) {
        return -1;
    }
    out->loop_start = lj_be32(data + 4);
    out->loop_end = lj_be32(data + 8);
    count = (int32_t) lj_be32(data + 12);
    out->loop_count = count;
    if (count != 0) {
        if (size < 16 + 32) {
            return -1;
        }
        for (i = 0; i < 16; i++) {
            out->loop_state[i] = (int16_t) lj_be16(data + 16 + i * 2u);
        }
    } else {
        memset(out->loop_state, 0, sizeof(out->loop_state));
    }
    return 0;
}

int lj_aifc_parse_file(const char *path, lj_aifc_sample *out) {
    char *raw = NULL;
    size_t file_size = 0;
    uint8_t *file;
    const uint8_t *ssnd_data = NULL;
    size_t ssnd_size = 0;
    size_t i;
    int have_comm = 0;
    int have_book = 0;
    int have_loop = 0;
    int have_inst = 0;
    int is_pcm = 1;
    size_t pcm_samples = 0;
    double sample_rate = 32000.0;
    int marker_ids[64];
    uint32_t marker_positions[64];
    int marker_count = 0;
    int sustain_mode = 0;
    int sustain_begin = 0;
    int sustain_end = 0;
    int release_mode = 0;
    int release_begin = 0;
    int release_end = 0;

    memset(out, 0, sizeof(*out));

    if (lj_read_file(path, &raw, &file_size) != 0) {
        return -1;
    }
    file = (uint8_t *) raw;
    if (file_size < 12) {
        free(raw);
        return -1;
    }
    if (memcmp(file, "FORM", 4) != 0) {
        free(raw);
        return -1;
    }
    if (memcmp(file + 8, "AIFF", 4) != 0 && memcmp(file + 8, "AIFC", 4) != 0) {
        free(raw);
        return -1;
    }

    i = 12;
    while (i + 8 <= file_size) {
        const uint8_t *chunk = file + i;
        uint32_t chunk_size = lj_be32(chunk + 4);
        const uint8_t *payload = chunk + 8;
        size_t payload_size = chunk_size;

        i += 8;
        if (payload_size > file_size - i) {
            free(raw);
            lj_aifc_free(out);
            return -1;
        }

        if (memcmp(chunk, "COMM", 4) == 0) {
            if (payload_size >= 18) {
                pcm_samples = lj_be32(payload + 2);
                sample_rate = lj_extended_to_double(payload + 8);
                if (sample_rate <= 0.0) {
                    sample_rate = 32000.0;
                }
                /* AIFC keeps the compression type after the classic AIFF
                 * common chunk fields.  Plain AIFF (and NONE/sowt AIFC) is
                 * uncompressed PCM, while the game's samples use VAPC. */
                is_pcm = 1;
                if (payload_size >= 22) {
                    if (memcmp(payload + 18, "VAPC", 4) == 0) {
                        is_pcm = 0;
                    }
                }
                have_comm = 1;
            }
        } else if (memcmp(chunk, "SSND", 4) == 0) {
            if (payload_size >= 8) {
                ssnd_data = payload + 8;
                ssnd_size = payload_size - 8;
            }
        } else if (memcmp(chunk, "MARK", 4) == 0) {
            if (payload_size >= 2) {
                int count = (int16_t) lj_be16(payload);
                size_t p = 2;
                int m;
                for (m = 0; m < count && marker_count < 64; m++) {
                    uint8_t name_len;
                    if (p + 7 > payload_size) {
                        break;
                    }
                    marker_ids[marker_count] = (int16_t) lj_be16(payload + p);
                    marker_positions[marker_count] = lj_be32(payload + p + 2);
                    marker_count++;
                    name_len = payload[p + 6];
                    p += 7u + (size_t) name_len;
                    if ((name_len & 1u) == 0) {
                        p++;
                    }
                }
            }
        } else if (memcmp(chunk, "INST", 4) == 0) {
            if (payload_size >= 20) {
                sustain_mode = (int16_t) lj_be16(payload + 8);
                sustain_begin = (int16_t) lj_be16(payload + 10);
                sustain_end = (int16_t) lj_be16(payload + 12);
                release_mode = (int16_t) lj_be16(payload + 14);
                release_begin = (int16_t) lj_be16(payload + 16);
                release_end = (int16_t) lj_be16(payload + 18);
                have_inst = 1;
            }
        } else if (memcmp(chunk, "APPL", 4) == 0) {
            if (payload_size >= 5 && memcmp(payload, "stoc", 4) == 0) {
                uint8_t name_len = payload[4];
                size_t name_offset = 5;
                size_t data_offset;
                const char *name;
                if (name_offset + name_len > payload_size) {
                    free(raw);
                    lj_aifc_free(out);
                    return -1;
                }
                name = (const char *) (payload + name_offset);
                data_offset = name_offset + name_len;
                if (data_offset & 1u) {
                    data_offset++;
                }
                if (data_offset > payload_size) {
                    free(raw);
                    lj_aifc_free(out);
                    return -1;
                }
                if (name_len == 11 && memcmp(name, "VADPCMCODES", 11) == 0) {
                    if (lj_parse_codes(payload + data_offset,
                                       payload_size - data_offset, out) != 0) {
                        free(raw);
                        lj_aifc_free(out);
                        return -1;
                    }
                    have_book = 1;
                } else if (name_len == 11 &&
                           memcmp(name, "VADPCMLOOPS", 11) == 0) {
                    if (lj_parse_loops(payload + data_offset,
                                       payload_size - data_offset, out) != 0) {
                        free(raw);
                        lj_aifc_free(out);
                        return -1;
                    }
                    have_loop = 1;
                }
            }
        }

        i += payload_size;
        if (i & 1u) {
            i++;
        }
    }

    if (!have_comm || ssnd_data == NULL || (!have_book && !is_pcm)) {
        free(raw);
        lj_aifc_free(out);
        return -1;
    }

    /* Plain AIFF files store loop points in MARK+INST instead of the AIFC
     * VADPCMLOOPS chunk.  Honour the sustain loop first, then the release
     * loop, using the marker IDs referenced by INST. */
    if (!have_loop && have_inst && is_pcm) {
        int begin_id = 0;
        int end_id = 0;
        uint32_t begin_pos = 0;
        uint32_t end_pos = 0;
        int found_begin = 0;
        int found_end = 0;
        int m;

        if (sustain_mode == 1) {
            begin_id = sustain_begin;
            end_id = sustain_end;
        } else if (release_mode == 1) {
            begin_id = release_begin;
            end_id = release_end;
        }

        if (begin_id > 0 && end_id > 0) {
            for (m = 0; m < marker_count; m++) {
                if (marker_ids[m] == begin_id) {
                    begin_pos = marker_positions[m];
                    found_begin = 1;
                }
                if (marker_ids[m] == end_id) {
                    end_pos = marker_positions[m];
                    found_end = 1;
                }
            }
        }
        if (found_begin && found_end) {
            uint32_t sample_limit = pcm_samples != 0
                                        ? (uint32_t) pcm_samples
                                        : (uint32_t) (ssnd_size / 2u);
            if (end_pos > sample_limit) {
                end_pos = sample_limit;
            }
            if (begin_pos < end_pos) {
                out->loop_start = begin_pos;
                out->loop_end = end_pos;
                out->loop_count = -1;
                have_loop = 1;
            }
        }
    }

    if (!have_loop) {
        out->loop_start = 0;
        out->loop_end = is_pcm
                            ? (uint32_t) pcm_samples
                            : (uint32_t) (ssnd_size / 9u * 16u +
                                          (ssnd_size % 2u) + (ssnd_size % 9u));
        out->loop_count = 0;
    }

    out->data_size = ssnd_size;
    out->sample_rate = sample_rate;
    out->is_pcm = is_pcm;
    out->pcm_samples = pcm_samples;
    out->allocation = malloc(ssnd_size + 15u + LJ_SAMPLE_TAIL_PADDING);
    if (out->allocation == NULL) {
        free(raw);
        lj_aifc_free(out);
        return -1;
    }
    memset(out->allocation, 0, ssnd_size + 15u + LJ_SAMPLE_TAIL_PADDING);
    out->data = (uint8_t *) (((uintptr_t) out->allocation + 15u) & ~(uintptr_t) 15u);
    if (ssnd_size != 0) {
        memcpy(out->data, ssnd_data, ssnd_size);
    }

    free(raw);
    return 0;
}

void lj_aifc_free(lj_aifc_sample *sample) {
    if (sample == NULL) {
        return;
    }
    free(sample->allocation);
    free(sample->book_table);
    memset(sample, 0, sizeof(*sample));
}
