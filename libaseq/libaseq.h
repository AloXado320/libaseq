#ifndef LIBASEQ_H
#define LIBASEQ_H

/*
 * libaseq - a small runtime adapter for the SM64 audio engine.
 *
 * It lets you play .m64 sequences while supplying sound banks as JSON
 * files from sound/sound_banks and samples as AIFF files from
 * sound/samples, instead of the prebuilt sound_data.ctl/sound_data.tbl
 * blobs.
 *
 * The library uses the ordinary sequence player and software synthesizer
 * from src/audio.  The output is 16-bit stereo PCM at the engine's native
 * rate (normally 32000 Hz).
 */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct libaseq libaseq;

enum {
    LIBASEQ_OK = 0,
    LIBASEQ_ERROR = -1,
    LIBASEQ_ERROR_IO = -2,
    LIBASEQ_ERROR_JSON = -3,
    LIBASEQ_ERROR_FORMAT = -4,
    LIBASEQ_ERROR_MEMORY = -5,
    LIBASEQ_ERROR_RANGE = -6,
    LIBASEQ_ERROR_NOT_FOUND = -7,
    LIBASEQ_ERROR_ENGINE = -8,
    LIBASEQ_ERROR_UNSUPPORTED = -9
};

/*
 * sound_root is an optional base directory used only as a fallback when the
 * explicit setters below are not used.  version is likewise only a fallback
 * for <sound_root>/sequences/<version>.  Pass NULL for either to use
 * "sound" / the compile-time default.
 *
 * Only one libaseq instance should be alive at a time, as the underlying
 * audio engine keeps its state in globals.
 */
libaseq *libaseq_create(const char *sound_root, const char *version);
void libaseq_destroy(libaseq *la);

/*
 * Asset locations.  These are intentionally configured by the caller rather
 * than guessed by the library.  Passing NULL clears an override and falls
 * back to the <sound_root>-relative location.
 */
void libaseq_set_bank_dir(libaseq *la, const char *dir);
void libaseq_set_sample_dir(libaseq *la, const char *dir);
void libaseq_set_sequence_dir(libaseq *la, const char *dir);
void libaseq_set_sequences_json(libaseq *la, const char *path);

/*
 * Sequence used by libaseq_load_sound_player().  There is no built-in default;
 * call this with e.g. "00_sound_player" before loading sound effects.
 */
void libaseq_set_sound_player(libaseq *la, const char *sequence_spec);

/* Returns the most recent error message for this instance. */
const char *libaseq_last_error(const libaseq *la);

/*
 * Load a bank JSON.  bank_id may be -1 to allocate an id automatically.
 * Returns the bank id (>= 0) on success, or a negative LIBASEQ_ERROR_* value.
 * If a bank with the same file name is already loaded, its existing id is
 * returned.
 */
int libaseq_load_bank_file(libaseq *la, const char *json_path, int bank_id);

/*
 * Same as libaseq_load_bank_file(), but sample_dir is the directory that
 * contains the bank's sample folders (for example ".../sound/samples"), or
 * the specific sample-bank folder itself.  Passing NULL uses the normal
 * search path.
 */
int libaseq_load_bank_file_ex(libaseq *la, const char *json_path,
                              const char *sample_dir, int bank_id);

/*
 * Same as above, but the path is computed as
 * <bank_dir>/<bank_name>.json.  bank_dir is configured with
 * libaseq_set_bank_dir(), or defaults to <sound_root>/sound_banks.
 */
int libaseq_load_bank_name(libaseq *la, const char *bank_name);
int libaseq_load_bank_name_ex(libaseq *la, const char *bank_name,
                              const char *sample_dir);

/* Returns a loaded bank id, or LIBASEQ_ERROR_NOT_FOUND. */
int libaseq_find_bank(const libaseq *la, const char *bank_name);

/*
 * Load a raw .m64 sequence.  bank_ids is the ordered bank set as written in
 * sound/sequences.json (first entry becomes the default bank).  sequence_id
 * may be -1 to allocate an id automatically.  Returns the sequence id.
 */
int libaseq_load_sequence_file(libaseq *la, const char *m64_path,
                               int sequence_id, const int *bank_ids,
                               int bank_count);

/*
 * Load a sequence by name, reading the configured sequences.json to find its
 * banks.  All required banks are loaded automatically.  The numeric prefix of
 * the name (for example "03" in "03_level_grass") is used as the sequence id,
 * matching the retail game's layout.
 */
int libaseq_load_sequence_name(libaseq *la, const char *sequence_name);

/*
 * Convenience wrapper: sequence_spec may be either a full name
 * ("03_level_grass") or a numeric sequence id in hexadecimal ("03", "0x1A").
 */
int libaseq_load_sequence(libaseq *la, const char *sequence_spec);

/* Returns a loaded sequence id, or LIBASEQ_ERROR_NOT_FOUND. */
int libaseq_find_sequence(const libaseq *la, const char *sequence_name);

/*
 * Start a loaded sequence on one of the engine's sequence players:
 *   0 = level background music
 *   1 = secondary music
 *   2 = sound effects
 */
int libaseq_play(libaseq *la, int player, int sequence_id);
void libaseq_stop(libaseq *la, int player);

/*
 * Sound effects.
 *
 * SM64 plays sound effects through sequence 0 ("00_sound_player") on
 * SEQ_PLAYER_SFX.  Configure that sequence with libaseq_set_sound_player(),
 * then libaseq_load_sound_player() loads it and all banks listed for it in
 * sequences.json.  libaseq_play_sound() then selects one of the game's sound
 * banks (SOUND_BANK_ACTION ... SOUND_BANK_OBJ2) and a sound id within it.
 *
 * The priority and flags arguments use the same encoding as include/sounds.h
 * (SOUND_ARG_LOAD / SOUND_DISCRETE / SOUND_NO_VOLUME_LOSS / ...).  The
 * simplified mixer honours priority and SOUND_DISCRETE; the positional flags
 * are accepted but have no effect because libaseq does not have a camera.
 */
int libaseq_load_sound_player(libaseq *la);
int libaseq_play_sound(libaseq *la, int sound_bank, int sound_id,
                       int priority, uint32_t flags);
void libaseq_stop_sound(libaseq *la, int sound_bank);

/*
 * Returns nonzero while the last sound requested for sound_bank is still
 * playing, or is waiting to be applied by the next render.  This is useful for
 * rendering a sound effect until it finishes; a looping sound stays active.
 */
int libaseq_sound_active(const libaseq *la, int sound_bank);

/*
 * Render frame_count stereo frames into stereo_out.  The buffer must hold
 * frame_count * 2 int16_t values.  For real-time playback, call this with
 * libaseq_samples_per_frame() samples per 60 Hz tick.
 */
void libaseq_render(libaseq *la, int16_t *stereo_out, unsigned frame_count);

/* Engine output rate and the preferred per-60-Hz frame size. */
unsigned libaseq_sample_rate(const libaseq *la);
unsigned libaseq_samples_per_frame(const libaseq *la);

#ifdef __cplusplus
}
#endif

#endif /* LIBASEQ_H */
