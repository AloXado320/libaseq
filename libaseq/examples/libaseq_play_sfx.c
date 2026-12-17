/*
 * Example: play one SM64 sound effect and write it to a WAV file.
 *
 * This drives sequence 0 ("00_sound_player") on the effect player.  The
 * sound-bank argument is the game's sound bank enum:
 *
 *   0 action   1 moving   2 voice   3 general   4 env
 *   5 obj      6 air      7 menu    8 general2  9 obj2
 *
 * Usage:
 *   libaseq_play_sfx [options] [sound dir] <bank> <sound id> <out.wav>
 *                    [seconds]
 *
 * Options:
 *   --sound-dir DIR       Base sound directory.  Optional when --bank-dir,
 *                         --sample-dir, --sequences-json and --sequence-dir
 *                         are used as the asset locations.
 *   --version VER         Version subfolder used by the default sequence dir.
 *   --bank-dir DIR        Directory containing <name>.json bank files.
 *   --sample-dir DIR      Look for sample banks in DIR first.  When omitted,
 *                         <sound dir>/samples is used.
 *   --sequence-dir DIR    Directory containing the sound-player .m64.
 *   --sequences-json FILE Path to sequences.json.
 *   --sound-player NAME   Sound-player sequence (default 00_sound_player).
 *   --priority N          Requested priority (0-255, default 128).
 *   --flags HEX           Sound flags from include/sounds.h (default
 *                         SOUND_DISCRETE).
 *
 * When <sound dir> is omitted, --bank-dir and --sample-dir are treated as the
 * asset locations, and --sequences-json plus --sequence-dir are required.
 *
 * For the assembled-only 00_sound_player, point --sequence-dir at the build
 * output, e.g. --sequence-dir build/us_pc/sound/sequences.
 *
 * Examples:
 *   libaseq_play_sfx sound 0 0x44 out.wav 2
 *   libaseq_play_sfx --sequence-dir build/us_pc/sound/sequences \
 *       sound 0 0x44 out.wav 2
 *   libaseq_play_sfx --bank-dir sound/sound_banks \
 *       --sample-dir sound/samples --sequences-json sound/sequences.json \
 *       --sequence-dir build/us_pc/sound/sequences 0 0x44 out.wav 2
 *   libaseq_play_sfx --priority 0xC0 sound 1 0x10 out.wav 2
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../libaseq.h"
#include "sounds.h"

static void write_u16(FILE *f, uint16_t v) {
    fputc(v & 0xFF, f);
    fputc((v >> 8) & 0xFF, f);
}

static void write_u32(FILE *f, uint32_t v) {
    write_u16(f, (uint16_t) (v & 0xFFFF));
    write_u16(f, (uint16_t) (v >> 16));
}

static void write_wav_header(FILE *f, uint32_t data_bytes, uint32_t rate) {
    fwrite("RIFF", 1, 4, f);
    write_u32(f, 36u + data_bytes);
    fwrite("WAVE", 1, 4, f);
    fwrite("fmt ", 1, 4, f);
    write_u32(f, 16);
    write_u16(f, 1);
    write_u16(f, 2);
    write_u32(f, rate);
    write_u32(f, rate * 4u);
    write_u16(f, 4);
    write_u16(f, 16);
    fwrite("data", 1, 4, f);
    write_u32(f, data_bytes);
}

static int bank_from_name(const char *name) {
    static const char *names[] = {
        "action", "moving", "voice", "general", "env",
        "obj", "air", "menu", "general2", "obj2",
    };
    int i;
    for (i = 0; i < 10; i++) {
        if (strcmp(name, names[i]) == 0) {
            return i;
        }
    }
    return -1;
}

static void usage(const char *argv0) {
    fprintf(stderr,
            "usage: %s [--sound-dir DIR] [--version VER] [--bank-dir DIR] "
            "[--sample-dir DIR] [--sequence-dir DIR] [--sequences-json FILE] "
            "[--sound-player NAME] [--priority N] [--flags HEX] "
            "[sound dir] <bank> <sound id> <out.wav> [seconds]\n",
            argv0);
}

int main(int argc, char **argv) {
    const char *sound_root = NULL;
    const char *sound_dir_opt = NULL;
    const char *bank_arg = NULL;
    const char *sound_id_arg = NULL;
    const char *out_path = NULL;
    const char *sample_dir = NULL;
    const char *bank_dir = NULL;
    const char *sequence_dir = NULL;
    const char *sequences_json = NULL;
    const char *version = "us";
    const char *sound_player = "00_sound_player";
    const char *positional[5];
    int positional_count = 0;
    int positional_index = 0;
    int have_sound_root = 0;
    char path[1024];
    double seconds = 2.0;
    int priority = 0x80;
    uint32_t flags = SOUND_DISCRETE;
    int sound_bank;
    int sound_id;
    int sequence_id;
    int result;
    libaseq *la;
    FILE *out;
    uint32_t rate;
    uint32_t frame_count;
    uint32_t frames_written = 0;
    unsigned chunk_frames;
    int16_t *buffer;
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
        } else if (strcmp(argv[i], "--sound-player") == 0 && i + 1 < argc) {
            sound_player = argv[++i];
        } else if (strcmp(argv[i], "--priority") == 0 && i + 1 < argc) {
            priority = (int) strtol(argv[++i], NULL, 0);
        } else if (strcmp(argv[i], "--flags") == 0 && i + 1 < argc) {
            flags = (uint32_t) strtoul(argv[++i], NULL, 0);
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            usage(argv[0]);
            return 0;
        } else if (positional_count < (int) (sizeof(positional) / sizeof(positional[0]))) {
            positional[positional_count++] = argv[i];
        } else {
            usage(argv[0]);
            return 1;
        }
    }

    if (sound_dir_opt != NULL) {
        sound_root = sound_dir_opt;
        have_sound_root = 1;
    } else if (bank_dir != NULL && sample_dir != NULL) {
        have_sound_root = 0;
    } else {
        if (positional_count < 4) {
            usage(argv[0]);
            return 1;
        }
        sound_root = positional[0];
        positional_index = 1;
        have_sound_root = 1;
    }

    if (positional_count - positional_index < 3) {
        usage(argv[0]);
        return 1;
    }
    bank_arg = positional[positional_index++];
    sound_id_arg = positional[positional_index++];
    out_path = positional[positional_index++];
    if (positional_count - positional_index >= 1) {
        seconds = atof(positional[positional_index++]);
    }
    if (positional_count != positional_index) {
        usage(argv[0]);
        return 1;
    }

    if (!have_sound_root) {
        if (sequences_json == NULL || sequence_dir == NULL) {
            fprintf(stderr,
                    "without a sound dir, --sequences-json and "
                    "--sequence-dir are required\n");
            return 1;
        }
    }


    sound_bank = bank_from_name(bank_arg);
    if (sound_bank < 0) {
        sound_bank = (int) strtol(bank_arg, NULL, 0);
    }
    sound_id = (int) strtol(sound_id_arg, NULL, 0);
    if (sound_bank < 0 || sound_bank >= 10 || sound_id < 0 || sound_id > 0xFF) {
        fprintf(stderr, "invalid sound bank or sound id\n");
        return 1;
    }
    if (seconds <= 0.0) {
        seconds = 2.0;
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
    libaseq_set_sound_player(la, sound_player);

    sequence_id = libaseq_load_sound_player(la);
    if (sequence_id < 0) {
        fprintf(stderr,
                "failed to load sound player '%s': %s\n"
                "(for assembled-only 00_sound_player, pass "
                "--sequence-dir pointing at build/<version>_pc/sound/sequences)\n",
                sound_player, libaseq_last_error(la));
        libaseq_destroy(la);
        return 1;
    }

    result = libaseq_play(la, 2, sequence_id);
    if (result != LIBASEQ_OK) {
        fprintf(stderr, "failed to start sound player: %s\n",
                libaseq_last_error(la));
        libaseq_destroy(la);
        return 1;
    }

    result = libaseq_play_sound(la, sound_bank, sound_id, priority, flags);
    if (result != LIBASEQ_OK) {
        fprintf(stderr, "failed to request sound: %s\n",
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

    printf("sound bank %d, sound id 0x%02X, wrote %u frames to %s\n", sound_bank,
           sound_id, frames_written, out_path);
    libaseq_destroy(la);
    return 0;
}
