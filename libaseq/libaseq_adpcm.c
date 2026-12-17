/*
 * Small PCM -> VADPCM encoder used when only the uncompressed source AIFF
 * files are available (the build normally generates .aifc files with the
 * same codebook).  Loop points come from the AIFF MARK/INST chunks, and the
 * loop state is captured like vadpcm_enc does.  The core is adapted from
 * tools/sdk-tools/adpcm.
 */

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "libaseq_internal.h"

static int32_t lj_inner_product(int32_t length, int32_t *v1, int32_t *v2) {
    int32_t j;
    int32_t out = 0;
    int32_t dout;
    int32_t fiout;

    for (j = 0; j < length; j++) {
        out += *v1++ * *v2++;
    }
    dout = out / (1 << 11);
    fiout = dout * (1 << 11);
    return (out - fiout < 0) ? dout - 1 : dout;
}

static int16_t lj_qsample(float x, int32_t scale) {
    if (x > 0.0f) {
        return (int16_t) ((x / scale) + 0.4999999);
    }
    return (int16_t) ((x / scale) - 0.4999999);
}

static void lj_clamp_sample(int32_t fs, float *e, int32_t *ie, int32_t bits) {
    int32_t i;
    float llevel = -(float) (1 << (bits - 1));
    float ulevel = -llevel - 1.0f;

    for (i = 0; i < fs; i++) {
        if (e[i] > ulevel) {
            e[i] = ulevel;
        }
        if (e[i] < llevel) {
            e[i] = llevel;
        }
        if (e[i] > 0.0f) {
            ie[i] = (int32_t) (e[i] + 0.5);
        } else {
            ie[i] = (int32_t) (e[i] - 0.5);
        }
    }
}

static int32_t lj_clip(int32_t ix, int32_t llevel, int32_t ulevel) {
    if (ix < llevel) {
        return llevel;
    }
    if (ix > ulevel) {
        return ulevel;
    }
    return ix;
}

static void lj_encode_frame(uint8_t *out, int16_t *in_buffer, int32_t *state,
                            int32_t ***coef_table, int32_t order,
                            int32_t npredictors, int32_t nsam) {
    int16_t ix[16];
    int32_t prediction[16];
    int32_t in_vector[16];
    int32_t save_state[16];
    int32_t optimalp = 0;
    int32_t scale;
    int32_t llevel = -8;
    int32_t ulevel = 7;
    int32_t i;
    int32_t j;
    int32_t k;
    int32_t ie[16];
    int32_t n_iter;
    int32_t max;
    int32_t c_v;
    int32_t max_clip;
    uint8_t header;
    uint8_t c;
    float e[16];
    float se;
    float min;

    for (i = nsam; i < 16; i++) {
        in_buffer[i] = 0;
    }

    /* Choose the best predictor. */
    min = 1e30f;
    for (k = 0; k < npredictors; k++) {
        for (i = 0; i < order; i++) {
            in_vector[i] = state[16 - order + i];
        }
        for (i = 0; i < 8; i++) {
            prediction[i] = lj_inner_product(order + i, coef_table[k][i],
                                             in_vector);
            in_vector[i + order] = in_buffer[i] - prediction[i];
            e[i] = (float) in_vector[i + order];
        }
        for (i = 0; i < order; i++) {
            in_vector[i] = prediction[8 - order + i] + in_vector[8 + i];
        }
        for (i = 0; i < 8; i++) {
            prediction[8 + i] = lj_inner_product(order + i, coef_table[k][i],
                                                 in_vector);
            in_vector[i + order] = in_buffer[8 + i] - prediction[8 + i];
            e[8 + i] = (float) in_vector[i + order];
        }
        se = 0.0f;
        for (j = 0; j < 16; j++) {
            se += e[j] * e[j];
        }
        if (se < min) {
            min = se;
            optimalp = k;
        }
    }

    /* Repeat with the chosen predictor to estimate the scale. */
    for (i = 0; i < order; i++) {
        in_vector[i] = state[16 - order + i];
    }
    for (i = 0; i < 8; i++) {
        prediction[i] = lj_inner_product(order + i, coef_table[optimalp][i],
                                         in_vector);
        in_vector[i + order] = in_buffer[i] - prediction[i];
        e[i] = (float) in_vector[i + order];
    }
    for (i = 0; i < order; i++) {
        in_vector[i] = prediction[8 - order + i] + in_vector[8 + i];
    }
    for (i = 0; i < 8; i++) {
        prediction[8 + i] = lj_inner_product(order + i,
                                             coef_table[optimalp][i], in_vector);
        in_vector[i + order] = in_buffer[8 + i] - prediction[8 + i];
        e[8 + i] = (float) in_vector[i + order];
    }

    lj_clamp_sample(16, e, ie, 16);

    max = 0;
    for (i = 0; i < 16; i++) {
        if (fabs((double) ie[i]) > fabs((double) max)) {
            max = ie[i];
        }
    }
    for (scale = 0; scale <= 12; scale++) {
        if (max <= ulevel && max >= llevel) {
            break;
        }
        max /= 2;
    }

    for (i = 0; i < 16; i++) {
        save_state[i] = state[i];
    }

    scale--;
    n_iter = 0;
    do {
        n_iter++;
        max_clip = 0;
        scale++;
        if (scale > 12) {
            scale = 12;
        }

        for (i = 0; i < order; i++) {
            in_vector[i] = save_state[16 - order + i];
        }
        for (i = 0; i < 8; i++) {
            prediction[i] = lj_inner_product(order + i,
                                             coef_table[optimalp][i],
                                             in_vector);
            se = (float) in_buffer[i] - (float) prediction[i];
            ix[i] = lj_qsample(se, 1 << scale);
            c_v = (int16_t) lj_clip(ix[i], llevel, ulevel) - ix[i];
            if (max_clip < abs(c_v)) {
                max_clip = abs(c_v);
            }
            ix[i] += c_v;
            in_vector[i + order] = ix[i] * (1 << scale);
            state[i] = prediction[i] + in_vector[i + order];
        }
        for (i = 0; i < order; i++) {
            in_vector[i] = state[8 - order + i];
        }
        for (i = 0; i < 8; i++) {
            prediction[8 + i] = lj_inner_product(order + i,
                                                 coef_table[optimalp][i],
                                                 in_vector);
            se = (float) in_buffer[8 + i] - (float) prediction[8 + i];
            ix[8 + i] = lj_qsample(se, 1 << scale);
            c_v = (int16_t) lj_clip(ix[8 + i], llevel, ulevel) - ix[8 + i];
            if (max_clip < abs(c_v)) {
                max_clip = abs(c_v);
            }
            ix[8 + i] += c_v;
            in_vector[i + order] = ix[8 + i] * (1 << scale);
            state[8 + i] = prediction[8 + i] + in_vector[i + order];
        }
    } while (max_clip >= 2 && n_iter < 2);

    header = (uint8_t) ((scale << 4) | (optimalp & 0xf));
    out[0] = header;
    for (i = 0; i < 16; i += 2) {
        c = (uint8_t) ((ix[i] << 4) | (ix[i + 1] & 0xf));
        out[1 + i / 2] = c;
    }
}

static void lj_free_coef_table(int32_t ***table, int32_t npredictors) {
    int32_t i;
    int32_t j;
    if (table == NULL) {
        return;
    }
    for (i = 0; i < npredictors; i++) {
        if (table[i] != NULL) {
            for (j = 0; j < 8; j++) {
                free(table[i][j]);
            }
            free(table[i]);
        }
    }
    free(table);
}

static int32_t ***lj_build_coef_table(const int16_t *book_table,
                                      int32_t order, int32_t npredictors) {
    int32_t ***table;
    int32_t i;
    int32_t j;
    int32_t k;

    table = (int32_t ***) calloc((size_t) npredictors, sizeof(int32_t **));
    if (table == NULL) {
        return NULL;
    }
    for (i = 0; i < npredictors; i++) {
        table[i] = (int32_t **) calloc(8, sizeof(int32_t *));
        if (table[i] == NULL) {
            lj_free_coef_table(table, npredictors);
            return NULL;
        }
        for (j = 0; j < 8; j++) {
            table[i][j] = (int32_t *) calloc((size_t) (order + 8),
                                             sizeof(int32_t));
            if (table[i][j] == NULL) {
                lj_free_coef_table(table, npredictors);
                return NULL;
            }
        }
    }

    for (i = 0; i < npredictors; i++) {
        for (j = 0; j < order; j++) {
            for (k = 0; k < 8; k++) {
                table[i][k][j] =
                    book_table[((size_t) i * (size_t) order + (size_t) j) * 8u +
                               (size_t) k];
            }
        }
        for (k = 1; k < 8; k++) {
            table[i][k][order] = table[i][k - 1][order - 1];
        }
        table[i][0][order] = 1 << 11;
        for (k = 1; k < 8; k++) {
            for (j = 0; j < k; j++) {
                table[i][j][k + order] = 0;
            }
            for (; j < 8; j++) {
                table[i][j][k + order] = table[i][j - k][order];
            }
        }
    }
    return table;
}

int lj_adpcm_encode(lj_aifc_sample *sample) {
    int32_t ***coef_table;
    int16_t *pcm;
    size_t sample_count;
    size_t frames;
    size_t frame;
    size_t i;
    uint8_t *encoded;
    void *allocation;
    size_t encoded_size;
    int32_t state[16];
    int32_t loop_state[16];
    int loop_frame;
    int have_loop_state = 0;

    if (sample == NULL || sample->data == NULL || sample->data_size < 2) {
        return -1;
    }
    if (!sample->is_pcm) {
        return 0;
    }

    sample_count = sample->pcm_samples;
    if (sample_count == 0 || sample_count * 2u > sample->data_size) {
        sample_count = sample->data_size / 2u;
    }

    pcm = (int16_t *) sample->data;
#if !IS_BIG_ENDIAN
    for (i = 0; i < sample->data_size / 2u; i++) {
        uint8_t *p = (uint8_t *) &pcm[i];
        uint8_t tmp = p[0];
        p[0] = p[1];
        p[1] = tmp;
    }
#endif

    if (sample->book_table == NULL) {
        if (lj_generate_adpcm_book(sample) != 0) {
            return -1;
        }
    }
    if (sample->book_table == NULL || sample->order <= 0 ||
        sample->npredictors <= 0) {
        return -1;
    }

    frames = (sample_count + 15u) / 16u;
    if (frames == 0) {
        return -1;
    }
    encoded_size = frames * 9u;
    allocation = malloc(encoded_size + 15u + LJ_SAMPLE_TAIL_PADDING);
    if (allocation == NULL) {
        return -1;
    }
    memset(allocation, 0, encoded_size + 15u + LJ_SAMPLE_TAIL_PADDING);
    encoded = (uint8_t *) (((uintptr_t) allocation + 15u) & ~(uintptr_t) 15u);

    coef_table = lj_build_coef_table(sample->book_table, sample->order,
                                     sample->npredictors);
    if (coef_table == NULL) {
        free(allocation);
        return -1;
    }

    memset(state, 0, sizeof(state));
    loop_frame = (int) (sample->loop_start / 16u);

    for (frame = 0; frame < frames; frame++) {
        int16_t in_buffer[16];
        size_t base = frame * 16u;

        for (i = 0; i < 16; i++) {
            if (base + i < sample_count) {
                in_buffer[i] = pcm[base + i];
            } else {
                in_buffer[i] = 0;
            }
        }
        lj_encode_frame(encoded + frame * 9u, in_buffer, state, coef_table,
                        sample->order, sample->npredictors,
                        (int32_t) ((base + 16u <= sample_count)
                                       ? 16
                                       : (sample_count - base)));

        /* vadpcm_enc stores the state after the 16-sample frame containing
         * the loop start. This works for unaligned loop points too. */
        if (sample->loop_count != 0 && !have_loop_state &&
            (int) frame == loop_frame) {
            for (i = 0; i < 16; i++) {
                loop_state[i] = state[i];
                if (loop_state[i] < -0x7fff) {
                    loop_state[i] = -0x7fff;
                } else if (loop_state[i] >= 0x8000) {
                    loop_state[i] = 0x7fff;
                }
            }
            have_loop_state = 1;
        }
    }

    lj_free_coef_table(coef_table, sample->npredictors);
    free(sample->allocation);

    sample->allocation = allocation;
    sample->data = encoded;
    sample->data_size = encoded_size;
    sample->is_pcm = 0;
    if (sample->loop_count != 0) {
        if (have_loop_state) {
            for (i = 0; i < 16; i++) {
                sample->loop_state[i] = (int16_t) loop_state[i];
            }
        } else {
            sample->loop_count = 0;
        }
        if (sample->loop_end > frames * 16u) {
            sample->loop_end = (uint32_t) (frames * 16u);
        }
        if (sample->loop_start >= sample->loop_end) {
            sample->loop_count = 0;
        }
    }
    return 0;
}
