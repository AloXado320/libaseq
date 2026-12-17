/*
 * ADPCM predictor-table generation for source .aiff samples that do not carry
 * an embedded VADPCMCODES chunk.  This is a small in-memory port of the
 * relevant parts of tools/sdk-tools/tabledesign (order 2, 2 predictors), which
 * is what the Makefile invokes as:
 *
 *     tabledesign -s 1 sample.aiff > sample.table
 */

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "libaseq_internal.h"

#define LJ_TD_ORDER 2
#define LJ_TD_BITS 1
#define LJ_TD_FRAME 16
#define LJ_TD_REFINE_ITERS 2
#define LJ_TD_THRESH 10.0

static int lj_td_durbin(double *arg0, int n, double *arg2, double *arg3,
                        double *out_something) {
    int i;
    int j;
    double sum;
    double div;
    int ret = 0;

    arg3[0] = 1.0;
    div = arg0[0];
    for (i = 1; i <= n; i++) {
        sum = 0.0;
        for (j = 1; j <= i - 1; j++) {
            sum += arg3[j] * arg0[i - j];
        }
        arg3[i] = (div > 0.0 ? -(arg0[i] + sum) / div : 0.0);
        arg2[i] = arg3[i];
        if (fabs(arg2[i]) > 1.0) {
            ret++;
        }
        for (j = 1; j < i; j++) {
            arg3[j] += arg3[i - j] * arg3[i];
        }
        div *= 1.0 - arg3[i] * arg3[i];
    }
    *out_something = div;
    return ret;
}

static void lj_td_afromk(const double *in, double *out, int n) {
    int i;
    int j;

    out[0] = 1.0;
    for (i = 1; i <= n; i++) {
        out[i] = in[i];
        for (j = 1; j <= i - 1; j++) {
            out[j] += out[i - j] * out[i];
        }
    }
}

static int lj_td_kfroma(double *in, double *out, int n) {
    int i;
    int j;
    double div;
    double temp;
    double *next;
    int ret = 0;

    next = (double *) malloc((size_t) (n + 1) * sizeof(double));
    if (next == NULL) {
        return 1;
    }
    out[n] = in[n];
    for (i = n - 1; i >= 1; i--) {
        for (j = 0; j <= i; j++) {
            temp = out[i + 1];
            div = 1.0 - (temp * temp);
            if (div == 0.0) {
                free(next);
                return 1;
            }
            next[j] = (in[j] - in[i + 1 - j] * temp) / div;
        }
        for (j = 0; j <= i; j++) {
            in[j] = next[j];
        }
        out[i] = next[i];
        if (fabs(out[i]) > 1.0) {
            ret++;
        }
    }
    free(next);
    return ret;
}

static void lj_td_rfroma(const double *arg0, int n, double *arg2) {
    int i;
    int j;
    double **mat;
    double div;

    mat = (double **) malloc((size_t) (n + 1) * sizeof(double *));
    if (mat == NULL) {
        return;
    }
    mat[n] = (double *) malloc((size_t) (n + 1) * sizeof(double));
    if (mat[n] == NULL) {
        free(mat);
        return;
    }
    mat[n][0] = 1.0;
    for (i = 1; i <= n; i++) {
        mat[n][i] = -arg0[i];
    }
    for (i = n; i >= 1; i--) {
        mat[i - 1] = (double *) malloc((size_t) i * sizeof(double));
        if (mat[i - 1] == NULL) {
            for (j = i; j <= n; j++) {
                free(mat[j]);
            }
            free(mat);
            return;
        }
        div = 1.0 - mat[i][i] * mat[i][i];
        if (div == 0.0) {
            div = 1e-30;
        }
        for (j = 1; j <= i - 1; j++) {
            mat[i - 1][j] = (mat[i][i - j] * mat[i][i] + mat[i][j]) / div;
        }
    }
    arg2[0] = 1.0;
    for (i = 1; i <= n; i++) {
        arg2[i] = 0.0;
        for (j = 1; j <= i; j++) {
            arg2[i] += mat[i][j] * arg2[i - j];
        }
    }
    free(mat[n]);
    for (i = n; i > 0; i--) {
        free(mat[i - 1]);
    }
    free(mat);
}

static double lj_td_model_dist(const double *arg0, const double *arg1, int n) {
    double *sp3c;
    double *sp38;
    double ret;
    int i;
    int j;

    sp3c = (double *) malloc((size_t) (n + 1) * sizeof(double));
    sp38 = (double *) malloc((size_t) (n + 1) * sizeof(double));
    if (sp3c == NULL || sp38 == NULL) {
        free(sp3c);
        free(sp38);
        return 1e30;
    }
    lj_td_rfroma(arg1, n, sp3c);
    for (i = 0; i <= n; i++) {
        sp38[i] = 0.0;
        for (j = 0; j <= n - i; j++) {
            sp38[i] += arg0[j] * arg0[i + j];
        }
    }
    ret = sp38[0] * sp3c[0];
    for (i = 1; i <= n; i++) {
        ret += 2.0 * sp3c[i] * sp38[i];
    }
    free(sp3c);
    free(sp38);
    return ret;
}

static void lj_td_acmat(const int16_t *in, int n, int m, double **out) {
    int i;
    int j;
    int k;

    for (i = 1; i <= n; i++) {
        for (j = 1; j <= n; j++) {
            out[i][j] = 0.0;
            for (k = 0; k < m; k++) {
                out[i][j] += in[k - i] * in[k - j];
            }
        }
    }
}

static void lj_td_acvect(const int16_t *in, int n, int m, double *out) {
    int i;
    int j;

    for (i = 0; i <= n; i++) {
        out[i] = 0.0;
        for (j = 0; j < m; j++) {
            out[i] -= in[j - i] * in[j];
        }
    }
}

static int lj_td_lud(double **a, int n, int *indx, int *d) {
    int i;
    int imax = 0;
    int j;
    int k;
    double big;
    double dum;
    double sum;
    double temp;
    double min;
    double max;
    double *vv;

    vv = (double *) malloc((size_t) (n + 1) * sizeof(double));
    if (vv == NULL) {
        return 1;
    }
    *d = 1;
    for (i = 1; i <= n; i++) {
        big = 0.0;
        for (j = 1; j <= n; j++) {
            if ((temp = fabs(a[i][j])) > big) {
                big = temp;
            }
        }
        if (big == 0.0) {
            free(vv);
            return 1;
        }
        vv[i] = 1.0 / big;
    }
    for (j = 1; j <= n; j++) {
        for (i = 1; i < j; i++) {
            sum = a[i][j];
            for (k = 1; k < i; k++) {
                sum -= a[i][k] * a[k][j];
            }
            a[i][j] = sum;
        }
        big = 0.0;
        for (i = j; i <= n; i++) {
            sum = a[i][j];
            for (k = 1; k < j; k++) {
                sum -= a[i][k] * a[k][j];
            }
            a[i][j] = sum;
            if ((dum = vv[i] * fabs(sum)) >= big) {
                big = dum;
                imax = i;
            }
        }
        if (j != imax) {
            for (k = 1; k <= n; k++) {
                dum = a[imax][k];
                a[imax][k] = a[j][k];
                a[j][k] = dum;
            }
            *d = -*d;
            vv[imax] = vv[j];
        }
        indx[j] = imax;
        if (a[j][j] == 0.0) {
            free(vv);
            return 1;
        }
        if (j != n) {
            dum = 1.0 / a[j][j];
            for (i = j + 1; i <= n; i++) {
                a[i][j] *= dum;
            }
        }
    }
    free(vv);
    min = 1e10;
    max = 0.0;
    for (i = 1; i <= n; i++) {
        temp = fabs(a[i][i]);
        if (temp < min) {
            min = temp;
        }
        if (temp > max) {
            max = temp;
        }
    }
    return min / max < 1e-10 ? 1 : 0;
}

static void lj_td_lubksb(double **a, int n, const int *indx, double *b) {
    int i;
    int ii = 0;
    int ip;
    int j;
    double sum;

    for (i = 1; i <= n; i++) {
        ip = indx[i];
        sum = b[ip];
        b[ip] = b[i];
        if (ii) {
            for (j = ii; j <= i - 1; j++) {
                sum -= a[i][j] * b[j];
            }
        } else if (sum) {
            ii = i;
        }
        b[i] = sum;
    }
    for (i = n; i >= 1; i--) {
        sum = b[i];
        for (j = i + 1; j <= n; j++) {
            sum -= a[i][j] * b[j];
        }
        b[i] = sum / a[i][i];
    }
}

static void lj_td_split(double **table, const double *delta, int order,
                        int npredictors, double scale) {
    int i;
    int j;

    for (i = 0; i < npredictors; i++) {
        for (j = 0; j <= order; j++) {
            table[i + npredictors][j] = table[i][j] + delta[j] * scale;
        }
    }
}

static void lj_td_refine(double **table, int order, int npredictors,
                         double **data, int data_size, int refine_iters) {
    int iter;
    double **rsums;
    int *counts;
    double *temp;
    double dummy;
    double best_value;
    double dist;
    int best_index;
    int i;
    int j;

    rsums = (double **) calloc((size_t) npredictors, sizeof(double *));
    counts = (int *) calloc((size_t) npredictors, sizeof(int));
    temp = (double *) malloc((size_t) (order + 1) * sizeof(double));
    if (rsums == NULL || counts == NULL || temp == NULL) {
        free(rsums);
        free(counts);
        free(temp);
        return;
    }
    for (i = 0; i < npredictors; i++) {
        rsums[i] = (double *) malloc((size_t) (order + 1) * sizeof(double));
        if (rsums[i] == NULL) {
            for (j = 0; j <= i; j++) {
                free(rsums[j]);
            }
            free(rsums);
            free(counts);
            free(temp);
            return;
        }
    }

    for (iter = 0; iter < refine_iters; iter++) {
        for (i = 0; i < npredictors; i++) {
            counts[i] = 0;
            for (j = 0; j <= order; j++) {
                rsums[i][j] = 0.0;
            }
        }
        for (i = 0; i < data_size; i++) {
            best_value = 1e30;
            best_index = 0;
            for (j = 0; j < npredictors; j++) {
                dist = lj_td_model_dist(table[j], data[i], order);
                if (dist < best_value) {
                    best_value = dist;
                    best_index = j;
                }
            }
            counts[best_index]++;
            lj_td_rfroma(data[i], order, temp);
            for (j = 0; j <= order; j++) {
                rsums[best_index][j] += temp[j];
            }
        }
        for (i = 0; i < npredictors; i++) {
            if (counts[i] > 0) {
                for (j = 0; j <= order; j++) {
                    rsums[i][j] /= counts[i];
                }
            }
        }
        for (i = 0; i < npredictors; i++) {
            lj_td_durbin(rsums[i], order, temp, table[i], &dummy);
            for (j = 1; j <= order; j++) {
                if (temp[j] >= 1.0) {
                    temp[j] = 0.9999999999;
                }
                if (temp[j] <= -1.0) {
                    temp[j] = -0.9999999999;
                }
            }
            lj_td_afromk(temp, table[i], order);
        }
    }

    for (i = 0; i < npredictors; i++) {
        free(rsums[i]);
    }
    free(rsums);
    free(counts);
    free(temp);
}

static void lj_td_encode_entry(int16_t *out, const double *row, int order) {
    double table[8][2];
    double fval;
    int ival;
    int i;
    int j;
    int k;

    for (i = 0; i < order; i++) {
        for (j = 0; j < i; j++) {
            table[i][j] = 0.0;
        }
        for (j = i; j < order; j++) {
            table[i][j] = -row[order - j + i];
        }
    }
    for (i = order; i < 8; i++) {
        for (j = 0; j < order; j++) {
            table[i][j] = 0.0;
        }
    }
    for (i = 1; i < 8; i++) {
        for (j = 1; j <= order; j++) {
            if (i - j >= 0) {
                for (k = 0; k < order; k++) {
                    table[i][k] -= row[j] * table[i - j][k];
                }
            }
        }
    }
    for (i = 0; i < order; i++) {
        for (j = 0; j < 8; j++) {
            fval = table[j][i] * 2048.0;
            if (fval < 0.0) {
                ival = (int) (fval - 0.5);
                if (ival < -0x8000) {
                    ival = -0x8000;
                }
            } else {
                ival = (int) (fval + 0.5);
                if (ival >= 0x8000) {
                    ival = 0x7fff;
                }
            }
            out[i * 8 + j] = (int16_t) ival;
        }
    }
}

int lj_generate_adpcm_book(lj_aifc_sample *sample) {
    int16_t frame[LJ_TD_FRAME * 2];
    double **data;
    int data_capacity;
    int data_size = 0;
    double **mat;
    int perm[LJ_TD_ORDER + 1];
    int perm_det;
    double vec[LJ_TD_ORDER + 1];
    double k[LJ_TD_ORDER + 1];
    double **table;
    double split_delta[LJ_TD_ORDER + 1];
    double dummy;
    size_t sample_count;
    size_t frame_count;
    size_t f;
    int i;
    int j;
    int cur_bits;
    int npredictors;
    int16_t *book;

    if (sample == NULL || sample->data == NULL || !sample->is_pcm) {
        return -1;
    }
    sample_count = sample->pcm_samples;
    if (sample_count == 0 || sample_count * 2u > sample->data_size) {
        sample_count = sample->data_size / 2u;
    }
    if (sample_count < LJ_TD_FRAME) {
        return -1;
    }

    frame_count = sample_count / LJ_TD_FRAME;
    data_capacity = (int) frame_count;
    data = (double **) calloc((size_t) data_capacity, sizeof(double *));
    mat = (double **) malloc((size_t) (LJ_TD_ORDER + 1) * sizeof(double *));
    table = (double **) calloc(1u << LJ_TD_BITS, sizeof(double *));
    if (data == NULL || mat == NULL || table == NULL) {
        free(data);
        free(mat);
        free(table);
        return -1;
    }
    for (i = 0; i <= LJ_TD_ORDER; i++) {
        mat[i] = (double *) malloc((size_t) (LJ_TD_ORDER + 1) *
                                   sizeof(double));
        if (mat[i] == NULL) {
            for (j = 0; j <= i; j++) {
                free(mat[j]);
            }
            free(mat);
            free(data);
            free(table);
            return -1;
        }
    }
    for (i = 0; i < (1 << LJ_TD_BITS); i++) {
        table[i] = (double *) calloc((size_t) (LJ_TD_ORDER + 1),
                                     sizeof(double));
        if (table[i] == NULL) {
            for (j = 0; j < i; j++) {
                free(table[j]);
            }
            free(table);
            free(mat[0]);
            free(mat[1]);
            free(mat[2]);
            free(mat);
            free(data);
            return -1;
        }
    }

    memset(frame, 0, sizeof(frame));
    for (f = 0; f < frame_count; f++) {
        const int16_t *pcm = (const int16_t *) sample->data;
        memcpy(frame, frame + LJ_TD_FRAME,
               LJ_TD_FRAME * sizeof(int16_t));
        memcpy(frame + LJ_TD_FRAME, pcm + f * LJ_TD_FRAME,
               LJ_TD_FRAME * sizeof(int16_t));
        lj_td_acvect(frame + LJ_TD_FRAME, LJ_TD_ORDER, LJ_TD_FRAME, vec);
        if (fabs(vec[0]) > LJ_TD_THRESH) {
            lj_td_acmat(frame + LJ_TD_FRAME, LJ_TD_ORDER, LJ_TD_FRAME, mat);
            if (lj_td_lud(mat, LJ_TD_ORDER, perm, &perm_det) == 0) {
                lj_td_lubksb(mat, LJ_TD_ORDER, perm, vec);
                vec[0] = 1.0;
                if (lj_td_kfroma(vec, k, LJ_TD_ORDER) == 0) {
                    double *row = (double *) malloc(
                        (size_t) (LJ_TD_ORDER + 1) * sizeof(double));
                    if (row == NULL) {
                        break;
                    }
                    row[0] = 1.0;
                    for (i = 1; i <= LJ_TD_ORDER; i++) {
                        if (k[i] >= 1.0) {
                            k[i] = 0.9999999999;
                        }
                        if (k[i] <= -1.0) {
                            k[i] = -0.9999999999;
                        }
                    }
                    lj_td_afromk(k, row, LJ_TD_ORDER);
                    data[data_size++] = row;
                }
            }
        }
    }

    if (data_size == 0) {
        /* Silent or too-short sample: a zero predictor is still encodable. */
        book = (int16_t *) calloc(
            (size_t) (1 << LJ_TD_BITS) * LJ_TD_ORDER * 8u, sizeof(int16_t));
        if (book == NULL) {
            goto fail;
        }
        sample->book_table = book;
        sample->order = LJ_TD_ORDER;
        sample->npredictors = 1 << LJ_TD_BITS;
        goto success;
    }

    for (j = 0; j <= LJ_TD_ORDER; j++) {
        vec[j] = (j == 0) ? 1.0 : 0.0;
    }
    for (i = 0; i < data_size; i++) {
        lj_td_rfroma(data[i], LJ_TD_ORDER, table[0]);
        for (j = 1; j <= LJ_TD_ORDER; j++) {
            vec[j] += table[0][j];
        }
    }
    for (j = 1; j <= LJ_TD_ORDER; j++) {
        vec[j] /= data_size;
    }
    lj_td_durbin(vec, LJ_TD_ORDER, k, table[0], &dummy);
    for (j = 1; j <= LJ_TD_ORDER; j++) {
        if (k[j] >= 1.0) {
            k[j] = 0.9999999999;
        }
        if (k[j] <= -1.0) {
            k[j] = -0.9999999999;
        }
    }
    lj_td_afromk(k, table[0], LJ_TD_ORDER);

    cur_bits = 0;
    while (cur_bits < LJ_TD_BITS) {
        for (j = 0; j <= LJ_TD_ORDER; j++) {
            split_delta[j] = 0.0;
        }
        split_delta[LJ_TD_ORDER - 1] = -1.0;
        lj_td_split(table, split_delta, LJ_TD_ORDER, 1 << cur_bits, 0.01);
        cur_bits++;
        lj_td_refine(table, LJ_TD_ORDER, 1 << cur_bits, data, data_size,
                     LJ_TD_REFINE_ITERS);
    }

    npredictors = 1 << cur_bits;
    book = (int16_t *) calloc(
        (size_t) npredictors * LJ_TD_ORDER * 8u, sizeof(int16_t));
    if (book == NULL) {
        goto fail;
    }
    for (i = 0; i < npredictors; i++) {
        lj_td_encode_entry(book + (size_t) i * LJ_TD_ORDER * 8u, table[i],
                           LJ_TD_ORDER);
    }
    sample->book_table = book;
    sample->order = LJ_TD_ORDER;
    sample->npredictors = npredictors;

success:
    for (i = 0; i < data_size; i++) {
        free(data[i]);
    }
    free(data);
    for (i = 0; i <= LJ_TD_ORDER; i++) {
        free(mat[i]);
    }
    free(mat);
    for (i = 0; i < (1 << LJ_TD_BITS); i++) {
        free(table[i]);
    }
    free(table);
    return 0;

fail:
    for (i = 0; i < data_size; i++) {
        free(data[i]);
    }
    free(data);
    for (i = 0; i <= LJ_TD_ORDER; i++) {
        free(mat[i]);
    }
    free(mat);
    for (i = 0; i < (1 << LJ_TD_BITS); i++) {
        free(table[i]);
    }
    free(table);
    return -1;
}
