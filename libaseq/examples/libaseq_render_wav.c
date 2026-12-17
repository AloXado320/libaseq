/*
 * Example: render an .m64 sequence to a 16-bit stereo WAV file using
 * libaseq and the JSON/AIFF assets in the repository's sound directory.
 *
 * Usage:
 *   libaseq_render_wav [options] [sound dir] <sequence|id|.m64> <out.wav>
 *                      [seconds]
 *
 * <sequence> can be:
 *   - a sequence name from sequences.json, e.g. 03_level_grass
 *   - a hexadecimal sequence id, e.g. 03 or 0x1A
 *   - a direct .m64 path (then at least one --bank-json is required)
 *
 * Options:
 *   --sound-dir DIR       Base sound directory.  Optional when --bank-dir and
 *                         --sample-dir are used as the asset locations.
 *   --version VER         Version subfolder used by the default sequence dir.
 *   --bank-dir DIR        Directory containing <name>.json bank files.
 *   --sample-dir DIR      Look for sample banks in DIR first.  When omitted,
 *                         <sound dir>/samples is used.
 *   --sequence-dir DIR    Directory containing <name>.m64 files.
 *   --sequences-json FILE Path to sequences.json.
 *   --bank-json FILE      Load this bank JSON (repeatable).  Use together
 *                         with a direct .m64 sequence.
 *   --sequence-file FILE  Load this .m64 directly instead of sequences.json.
 *
 * When <sound dir> is omitted, --bank-dir and --sample-dir must be supplied.
 * For a name/id sequence, --sequences-json and --sequence-dir are also needed.
 *
 * To load an assembled-only sequence such as 00_sound_player, point
 * --sequence-dir at the build output, e.g.
 * --sequence-dir build/us_pc/sound/sequences.
 *
 * Examples:
 *   libaseq_render_wav sound 03_level_grass out.wav 8
 *   libaseq_render_wav sound 03 out.wav 8
 *   libaseq_render_wav --sample-dir sound/samples \
 *       sound 03_level_grass out.wav 8
 *   libaseq_render_wav --bank-dir sound/sound_banks \
 *       --sample-dir sound/samples --sequences-json sound/sequences.json \
 *       --sequence-dir sound/sequences/us 03 out.wav 8
 *   libaseq_render_wav --sequence-file custom.m64 --bank-json 22.json \
 *       --sample-dir sound/samples --bank-dir sound/sound_banks out.wav 8
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../libaseq.h"

#define MAX_BANK_FILES 16

static void write_u16(FILE *f, uint16_t v) {
    fputc(v & 0xFF, f);
    fputc((v >> 8) & 0xFF, f);
}

static void write_u32(FILE *f, uint32_t v) {
    write_u16(f, (uint16_t) (v & 0xFFFF));
    write_u16(f, (uint16_t) (v >> 16));
}

static int write_wav_header(FILE *f, uint32_t data_bytes, uint32_t rate) {
    uint32_t byte_rate = rate * 2u * 2u;
    fwrite("RIFF", 1, 4, f);
    write_u32(f, 36u + data_bytes);
    fwrite("WAVE", 1, 4, f);
    fwrite("fmt ", 1, 4, f);
    write_u32(f, 16);
    write_u16(f, 1);      /* PCM */
    write_u16(f, 2);      /* stereo */
    write_u32(f, rate);
    write_u32(f, byte_rate);
    write_u16(f, 4);      /* block align */
    write_u16(f, 16);     /* bits per sample */
    fwrite("data", 1, 4, f);
    write_u32(f, data_bytes);
    return 0;
}

static int has_suffix(const char *s, const char *suffix) {
    size_t slen = strlen(s);
    size_t tlen = strlen(suffix);
    return slen >= tlen && strcmp(s + slen - tlen, suffix) == 0;
}

static void usage(const char *argv0) {
    fprintf(stderr,
            "usage: %s [--sound-dir DIR] [--version VER] [--bank-dir DIR] "
            "[--sample-dir DIR] [--sequence-dir DIR] [--sequences-json FILE] "
            "[--bank-json FILE]... [--sequence-file FILE] "
            "[sound dir] <sequence|id|.m64> <out.wav> [seconds]\n",
            argv0);
}

int main(int argc, char **argv) {
    const char *sound_root = NULL;
    const char *sound_dir_opt = NULL;
    const char *sequence_arg = NULL;
    const char *out_path = NULL;
    const char *sample_dir = NULL;
    const char *bank_dir = NULL;
    const char *sequence_dir = NULL;
    const char *sequences_json = NULL;
    const char *version = "us";
    const char *sequence_file = NULL;
    const char *bank_files[MAX_BANK_FILES];
    const char *positional[5];
    int positional_count = 0;
    int positional_index = 0;
    int have_sound_root = 0;
    int bank_count = 0;
    double seconds = 8.0;
    char path[1024];
    libaseq *la;
    FILE *out;
    uint32_t rate;
    uint32_t frame_count;
    uint32_t frames_written = 0;
    int16_t *buffer;
    unsigned chunk_frames;
    int sequence_id;
    int result;
    int i;

    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--sound-dir") == 0 && i + 1 < argc) {
            sound_dir_opt = argv[++i];
        } else if (strcmp(argv[i], "--sample-dir") == 0 && i + 1 < argc) {
            sample_dir = argv[++i];
        } else if (strcmp(argv[i], "--bank-dir") == 0 && i + 1 < argc) {
            bank_dir = argv[++i];
        } else if (strcmp(argv[i], "--sequence-dir") == 0 && i + 1 < argc) {
            sequence_dir = argv[++i];
        } else if (strcmp(argv[i], "--sequences-json") == 0 && i + 1 < argc) {
            sequences_json = argv[++i];
        } else if (strcmp(argv[i], "--version") == 0 && i + 1 < argc) {
            version = argv[++i];
        } else if (strcmp(argv[i], "--bank-json") == 0 && i + 1 < argc) {
            if (bank_count < MAX_BANK_FILES) {
                bank_files[bank_count++] = argv[++i];
            }
        } else if (strcmp(argv[i], "--sequence-file") == 0 && i + 1 < argc) {
            sequence_file = argv[++i];
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            usage(argv[0]);
            return 0;
        } else if (positional_count < (int) (sizeof(positional) / sizeof(positional[0]))) {
            positional[positional_count++] = argv[i];
        }
    }

    if (sound_dir_opt != NULL) {
        sound_root = sound_dir_opt;
        have_sound_root = 1;
    } else if (sequence_file != NULL) {
        /* A direct .m64 with explicit bank JSONs does not need a sound root. */
        have_sound_root = 0;
    } else if (bank_dir != NULL && sample_dir != NULL) {
        have_sound_root = 0;
    } else {
        if (positional_count < (sequence_file != NULL ? 2 : 3)) {
            usage(argv[0]);
            return 1;
        }
        sound_root = positional[0];
        positional_index = 1;
        have_sound_root = 1;
    }

    if (sequence_file != NULL) {
        if (positional_count - positional_index < 1) {
            usage(argv[0]);
            return 1;
        }
        out_path = positional[positional_index++];
        if (positional_count - positional_index >= 1) {
            seconds = atof(positional[positional_index++]);
        }
    } else {
        if (positional_count - positional_index < 2) {
            usage(argv[0]);
            return 1;
        }
        sequence_arg = positional[positional_index++];
        out_path = positional[positional_index++];
        if (positional_count - positional_index >= 1) {
            seconds = atof(positional[positional_index++]);
        }
    }
    if (positional_count != positional_index) {
        usage(argv[0]);
        return 1;
    }
    if (seconds <= 0.0) {
        seconds = 8.0;
    }

    if (sequence_file == NULL && sequence_arg != NULL &&
        has_suffix(sequence_arg, ".m64")) {
        sequence_file = sequence_arg;
    }

    if (!have_sound_root && sequence_file == NULL) {
        if (sequences_json == NULL || sequence_dir == NULL) {
            fprintf(stderr,
                    "without a sound dir, a named sequence needs "
                    "--sequences-json and --sequence-dir\n");
            return 1;
        }
    }

    la = libaseq_create(sound_root, version);
    if (la == NULL) {
        fprintf(stderr, "failed to create libaseq\n");
        return 1;
    }

    /* All asset locations are configured explicitly from the outside. */
    if (bank_dir != NULL) {
        libaseq_set_bank_dir(la, bank_dir);
    } else if (have_sound_root) {
        snprintf(path, sizeof(path), "%s/sound_banks", sound_root);
        libaseq_set_bank_dir(la, path);
    }
    if (sample_dir != NULL) {
        libaseq_set_sample_dir(la, sample_dir);
    } else if (have_sound_root) {
        snprintf(path, sizeof(path), "%s/samples", sound_root);
        libaseq_set_sample_dir(la, path);
    }
    if (sequences_json != NULL) {
        libaseq_set_sequences_json(la, sequences_json);
    } else if (have_sound_root) {
        snprintf(path, sizeof(path), "%s/sequences.json", sound_root);
        libaseq_set_sequences_json(la, path);
    }
    if (sequence_dir != NULL) {
        libaseq_set_sequence_dir(la, sequence_dir);
    } else if (have_sound_root) {
        snprintf(path, sizeof(path), "%s/sequences/%s", sound_root,
                 strcmp(version, "cn") == 0 ? "sh" : version);
        libaseq_set_sequence_dir(la, path);
    }

    if (sequence_file != NULL) {
        int bank_ids[MAX_BANK_FILES];
        if (bank_count == 0) {
            fprintf(stderr,
                    "a direct .m64 sequence needs at least one --bank-json\n");
            libaseq_destroy(la);
            return 1;
        }
        for (i = 0; i < bank_count; i++) {
            bank_ids[i] = libaseq_load_bank_file_ex(la, bank_files[i],
                                                    sample_dir, -1);
            if (bank_ids[i] < 0) {
                fprintf(stderr, "failed to load bank '%s': %s\n", bank_files[i],
                        libaseq_last_error(la));
                libaseq_destroy(la);
                return 1;
            }
        }
        sequence_id = libaseq_load_sequence_file(la, sequence_file, -1,
                                                 bank_ids, bank_count);
    } else {
        sequence_id = libaseq_load_sequence(la, sequence_arg);
    }

    if (sequence_id < 0) {
        fprintf(stderr, "failed to load sequence '%s': %s\n", sequence_arg,
                libaseq_last_error(la));
        libaseq_destroy(la);
        return 1;
    }

    result = libaseq_play(la, 0, sequence_id);
    if (result != LIBASEQ_OK) {
        fprintf(stderr, "failed to start sequence: %s\n",
                libaseq_last_error(la));
        libaseq_destroy(la);
        return 1;
    }

    rate = libaseq_sample_rate(la);
    frame_count = (uint32_t) (seconds * (double) rate + 0.5);
    if (frame_count == 0) {
        frame_count = rate;
    }
    chunk_frames = libaseq_samples_per_frame(la);
    if (chunk_frames == 0) {
        chunk_frames = 528;
    }

    out = fopen(out_path, "wb");
    if (out == NULL) {
        fprintf(stderr, "could not open '%s' for writing\n", out_path);
        libaseq_destroy(la);
        return 1;
    }

    write_wav_header(out, frame_count * 4u, rate);

    buffer = (int16_t *) malloc((size_t) chunk_frames * 2u * sizeof(int16_t));
    if (buffer == NULL) {
        fclose(out);
        libaseq_destroy(la);
        return 1;
    }

    while (frames_written < frame_count) {
        unsigned todo = frame_count - frames_written;
        if (todo > chunk_frames) {
            todo = chunk_frames;
        }
        libaseq_render(la, buffer, todo);
        fwrite(buffer, sizeof(int16_t), (size_t) todo * 2u, out);
        frames_written += todo;
    }

    free(buffer);
    fclose(out);

    {
        FILE *patch = fopen(out_path, "r+b");
        if (patch != NULL) {
            uint32_t data_bytes = frames_written * 4u;
            fseek(patch, 4, SEEK_SET);
            write_u32(patch, 36u + data_bytes);
            fseek(patch, 40, SEEK_SET);
            write_u32(patch, data_bytes);
            fclose(patch);
        }
    }

    printf("loaded sequence %d, wrote %u frames at %u Hz to %s\n", sequence_id,
           frames_written, rate, out_path);

    libaseq_destroy(la);
    return 0;
}
