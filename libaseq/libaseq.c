#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "libaseq_internal.h"

/* Defined in src/audio/load.c / load_sh.c but not exported through a header. */
extern OSMesgQueue gCurrAudioFrameDmaQueue;
extern OSMesg gCurrAudioFrameDmaMesgBufs[AUDIO_FRAME_DMA_QUEUE_SIZE];
extern OSMesgQueue gAudioDmaMesgQueue;
extern OSMesg gAudioDmaMesg;

#if defined(VERSION_SH) || defined(VERSION_CN)
extern OSMesgQueue gUnkQueue1;
extern OSMesg gUnkMesgBufs1[0x10];
extern OSMesgQueue gUnkQueue2;
extern OSMesg gUnkMesgBufs2[0x10];
extern u32 D_SH_80315EF0;
extern volatile u32 gAudioLoadLockSH;
#endif

#if defined(VERSION_EU) || defined(VERSION_SH) || defined(VERSION_CN)
extern void port_eu_init(void);
#endif

extern u16 gSequenceCount;

#define LJ_SOUND_DISCRETE 0x80
#define LJ_SOUND_BANK_COUNT 10

#define LJ_BANK_SET_SIZE                                                       \
    (LJ_MAX_SEQUENCES * 2u +                                                   \
     LJ_MAX_SEQUENCES * (1u + LJ_MAX_BANKS_PER_SEQ))

static const char *lj_default_version(void) {
#if defined(VERSION_EU)
    return "eu";
#elif defined(VERSION_JP)
    return "jp";
#elif defined(VERSION_SH)
    return "sh";
#elif defined(VERSION_CN)
    return "cn";
#else
    return "us";
#endif
}

static int lj_engine_init(libaseq *la) {
#if defined(TARGET_N64)
    (void) la;
    lj_set_error(la, "libaseq does not support the N64 target");
    return LIBASEQ_ERROR_UNSUPPORTED;
#else
    int i;
    int j;

#if defined(VERSION_SH) || defined(VERSION_CN)
    gAudioLoadLockSH = 0;
#else
    gAudioLoadLock = AUDIO_LOCK_UNINITIALIZED;
#endif
    memset(gAudioHeap, 0, (size_t) gAudioHeapSize);

    for (i = 0; i < NUMAIBUFFERS; i++) {
        gAiBufferLengths[i] = 0xa0;
    }

    gAudioFrameCount = 0;
    gAudioTaskIndex = 0;
    gCurrAiBufferIndex = 0;
    gSoundMode = 0;
    gAudioTask = NULL;
    gAudioTasks[0].task.t.data_size = 0;
    gAudioTasks[1].task.t.data_size = 0;

    osCreateMesgQueue(&gAudioDmaMesgQueue, &gAudioDmaMesg, 1);
    osCreateMesgQueue(&gCurrAudioFrameDmaQueue, gCurrAudioFrameDmaMesgBufs,
                      AUDIO_FRAME_DMA_QUEUE_SIZE);
#if defined(VERSION_SH) || defined(VERSION_CN)
    osCreateMesgQueue(&gUnkQueue1, gUnkMesgBufs1, 0x10);
    osCreateMesgQueue(&gUnkQueue2, gUnkMesgBufs2, 0x10);
#endif
    gCurrAudioFrameDmaCount = 0;
    gSampleDmaNumListItems = 0;

    sound_init_main_pools(gAudioInitPoolSize);

    for (i = 0; i < NUMAIBUFFERS; i++) {
        gAiBuffers[i] = soundAlloc(&gAudioInitPool, AIBUFFER_LEN);
        if (gAiBuffers[i] == NULL) {
            lj_set_error(la, "could not allocate AI buffers");
            return LIBASEQ_ERROR_MEMORY;
        }
        for (j = 0; j < (int) (AIBUFFER_LEN / sizeof(s16)); j++) {
            gAiBuffers[i][j] = 0;
        }
    }

#if defined(VERSION_SH) || defined(VERSION_CN)
    D_EU_802298D0 = 16.713f;
    gRefreshRate = 60;
    port_eu_init();
    gAudioResetPresetIdToLoad = 0;
    gAudioResetStatus = 1;
    audio_shut_down_and_reset_step();

    {
        void *unk_pool_mem = sound_alloc_uninitialized(&gAudioInitPool,
                                                       D_SH_80315EF0);
        if (unk_pool_mem == NULL) {
            D_SH_80315EF0 = 0;
        }
        sound_alloc_pool_init(&gUnkPool1.pool, unk_pool_mem, D_SH_80315EF0);
    }
#elif defined(VERSION_EU)
    D_EU_802298D0 = 20.03042f;
    gRefreshRate = 50;
    port_eu_init();
    audio_reset_session();
#else
    audio_reset_session(&gAudioSessionPresets[0]);
#endif

    init_sequence_players();

#if defined(VERSION_SH) || defined(VERSION_CN)
    gAudioLoadLockSH = 0;
#else
    gAudioLoadLock = AUDIO_LOCK_NOT_LOADING;
#endif

    gAlBankSets = (u8 *) la->bank_set_storage;
    gSeqFileHeader = NULL;
    gAlCtlHeader = NULL;
    gAlTbl = NULL;
    gSequenceCount = 0;
    la->ctl_entries = (struct CtlEntry *) calloc(MAX_NUM_SOUNDBANKS,
                                                 sizeof(struct CtlEntry));
    if (la->ctl_entries == NULL) {
        lj_set_error(la, "could not allocate control entries");
        return LIBASEQ_ERROR_MEMORY;
    }
    gCtlEntries = la->ctl_entries;
    la->engine_ready = 1;
    return LIBASEQ_OK;
#endif
}

libaseq *libaseq_create(const char *sound_root, const char *version) {
    libaseq *la;

    la = (libaseq *) calloc(1, sizeof(libaseq));
    if (la == NULL) {
        return NULL;
    }

    la->root = lj_strdup(sound_root != NULL ? sound_root : "sound");
    la->version = lj_strdup(version != NULL ? version : lj_default_version());
    la->bank_set_storage = (uint16_t *) calloc(1, LJ_BANK_SET_SIZE);
    if (la->root == NULL || la->version == NULL ||
        la->bank_set_storage == NULL) {
        lj_set_error(la, "out of memory creating libaseq");
        libaseq_destroy(la);
        return NULL;
    }
    la->bank_set_size = LJ_BANK_SET_SIZE;
    la->bank_set_next = LJ_MAX_SEQUENCES * 2u;
    la->sound_player_sequence = -1;

    if (lj_engine_init(la) != LIBASEQ_OK) {
        libaseq_destroy(la);
        return NULL;
    }
    return la;
}

void libaseq_set_bank_dir(libaseq *la, const char *dir) {
    char *copy = NULL;
    if (la == NULL) {
        return;
    }
    if (dir != NULL) {
        copy = lj_strdup(dir);
        if (copy == NULL) {
            return;
        }
    }
    free(la->bank_dir);
    la->bank_dir = copy;
}

void libaseq_set_sample_dir(libaseq *la, const char *sample_dir) {
    char *copy = NULL;
    if (la == NULL) {
        return;
    }
    if (sample_dir != NULL) {
        copy = lj_strdup(sample_dir);
        if (copy == NULL) {
            return;
        }
    }
    free(la->sample_dir);
    la->sample_dir = copy;
}

void libaseq_set_sequence_dir(libaseq *la, const char *dir) {
    char *copy = NULL;
    if (la == NULL) {
        return;
    }
    if (dir != NULL) {
        copy = lj_strdup(dir);
        if (copy == NULL) {
            return;
        }
    }
    free(la->sequence_dir);
    la->sequence_dir = copy;
}

void libaseq_set_sequences_json(libaseq *la, const char *path) {
    char *copy = NULL;
    if (la == NULL) {
        return;
    }
    if (path != NULL) {
        copy = lj_strdup(path);
        if (copy == NULL) {
            return;
        }
    }
    free(la->sequences_json);
    la->sequences_json = copy;
    if (la->seq_json_loaded) {
        json_free(&la->seq_json);
        la->seq_json_loaded = 0;
    }
}

void libaseq_set_sound_player(libaseq *la, const char *sequence_spec) {
    char *copy = NULL;
    if (la == NULL) {
        return;
    }
    if (sequence_spec != NULL) {
        copy = lj_strdup(sequence_spec);
        if (copy == NULL) {
            return;
        }
    }
    free(la->sound_player_name);
    la->sound_player_name = copy;
    la->sound_player_sequence = -1;
}

void libaseq_destroy(libaseq *la) {
    int i;

    if (la == NULL) {
        return;
    }

    for (i = 0; i < SEQUENCE_PLAYERS; i++) {
        libaseq_stop(la, i);
    }

    for (i = 0; i < la->sample_count; i++) {
        free(la->samples[i].key);
        lj_aifc_free(&la->samples[i].aifc);
    }
    free(la->samples);
    free(la->bank_dir);
    free(la->sample_dir);
    free(la->sequence_dir);
    free(la->sequences_json);
    free(la->sound_player_name);

    for (i = 0; i < LJ_MAX_BANKS; i++) {
        free(la->banks[i].name);
    }
    for (i = 0; i < LJ_MAX_SEQUENCES; i++) {
        free(la->seqs[i].name);
        free(la->seqs[i].data);
    }

    if (la->seq_json_loaded) {
        json_free(&la->seq_json);
    }

    if (gCtlEntries == la->ctl_entries) {
        gCtlEntries = NULL;
    }
    free(la->ctl_entries);
    if (gAlBankSets == (u8 *) la->bank_set_storage) {
        gAlBankSets = NULL;
    }
    free(la->bank_set_storage);

    free(la->render_pending);

    free(la->root);
    free(la->version);
    free(la);
}

const char *libaseq_last_error(const libaseq *la) {
    return la != NULL ? la->error : "invalid libaseq instance";
}

int libaseq_load_bank_file(libaseq *la, const char *json_path, int bank_id) {
    return libaseq_load_bank_file_ex(la, json_path, NULL, bank_id);
}

int libaseq_load_bank_file_ex(libaseq *la, const char *json_path,
                              const char *sample_dir, int bank_id) {
    if (la == NULL || json_path == NULL) {
        return LIBASEQ_ERROR;
    }
    if (!la->engine_ready) {
        lj_set_error(la, "audio engine is not initialized");
        return LIBASEQ_ERROR_ENGINE;
    }
    return lj_load_bank_file(la, json_path, sample_dir, bank_id);
}

int libaseq_load_bank_name(libaseq *la, const char *bank_name) {
    return libaseq_load_bank_name_ex(la, bank_name, NULL);
}

int libaseq_load_bank_name_ex(libaseq *la, const char *bank_name,
                              const char *sample_dir) {
    char path[LJ_MAX_PATH];
    char dir[LJ_MAX_PATH];
    size_t len;

    if (la == NULL || bank_name == NULL) {
        return LIBASEQ_ERROR;
    }
    if (strchr(bank_name, '/') != NULL || strchr(bank_name, '\\') != NULL ||
        strchr(bank_name, ':') != NULL) {
        snprintf(path, sizeof(path), "%s", bank_name);
    } else {
        if (la->bank_dir != NULL) {
            snprintf(dir, sizeof(dir), "%s", la->bank_dir);
        } else {
            snprintf(dir, sizeof(dir), "%s/sound_banks", la->root);
        }
        len = strlen(bank_name);
        if (len > 5 && strcmp(bank_name + len - 5, ".json") == 0) {
            snprintf(path, sizeof(path), "%s/%s", dir, bank_name);
        } else {
            snprintf(path, sizeof(path), "%s/%s.json", dir, bank_name);
        }
    }
    return libaseq_load_bank_file_ex(la, path, sample_dir, -1);
}

int libaseq_find_bank(const libaseq *la, const char *bank_name) {
    int i;
    if (la == NULL || bank_name == NULL) {
        return LIBASEQ_ERROR;
    }
    for (i = 0; i < LJ_MAX_BANKS; i++) {
        if (la->banks[i].loaded &&
            strcmp(la->banks[i].name, bank_name) == 0) {
            return i;
        }
    }
    return LIBASEQ_ERROR_NOT_FOUND;
}

int libaseq_load_sequence_file(libaseq *la, const char *m64_path,
                               int sequence_id, const int *bank_ids,
                               int bank_count) {
    if (la == NULL || m64_path == NULL) {
        return LIBASEQ_ERROR;
    }
    if (!la->engine_ready) {
        lj_set_error(la, "audio engine is not initialized");
        return LIBASEQ_ERROR_ENGINE;
    }
    return lj_load_sequence_file(la, m64_path, sequence_id, bank_ids,
                                 bank_count);
}

int libaseq_find_sequence(const libaseq *la, const char *sequence_name) {
    int i;
    if (la == NULL || sequence_name == NULL) {
        return LIBASEQ_ERROR;
    }
    for (i = 0; i < LJ_MAX_SEQUENCES; i++) {
        if (la->seqs[i].loaded &&
            strcmp(la->seqs[i].name, sequence_name) == 0) {
            return i;
        }
    }
    return LIBASEQ_ERROR_NOT_FOUND;
}

int libaseq_play(libaseq *la, int player, int sequence_id) {
    struct SequencePlayer *seq_player;
    lj_seq *seq;

    if (la == NULL || !la->engine_ready) {
        return LIBASEQ_ERROR_ENGINE;
    }
    if (player < 0 || player >= SEQUENCE_PLAYERS) {
        lj_set_error(la, "sequence player %d is out of range", player);
        return LIBASEQ_ERROR_RANGE;
    }
    if (sequence_id < 0 || sequence_id >= LJ_MAX_SEQUENCES ||
        !la->seqs[sequence_id].loaded) {
        lj_set_error(la, "sequence %d is not loaded", sequence_id);
        return LIBASEQ_ERROR_NOT_FOUND;
    }

    seq = &la->seqs[sequence_id];
    seq_player = &gSequencePlayers[player];

    sequence_player_disable(seq_player);
    init_sequence_player((u32) player);
    seq_player->seqId = (u8) sequence_id;
    seq_player->defaultBank[0] = (u8) seq->default_bank;
    seq_player->scriptState.depth = 0;
    seq_player->delay = 0;
    seq_player->enabled = TRUE;
    seq_player->seqData = seq->data;
    seq_player->scriptState.pc = seq->data;
    return LIBASEQ_OK;
}

void libaseq_stop(libaseq *la, int player) {
    if (la == NULL || !la->engine_ready) {
        return;
    }
    if (player < 0 || player >= SEQUENCE_PLAYERS) {
        return;
    }
    sequence_player_disable(&gSequencePlayers[player]);
    gSequencePlayers[player].enabled = FALSE;
}

static struct SequenceChannel *lj_sound_channel(libaseq *la, int sound_bank) {
    struct SequencePlayer *seq_player = &gSequencePlayers[SEQ_PLAYER_SFX];
    struct SequenceChannel *channel;

    (void) la;
    if (sound_bank < 0 || sound_bank >= LJ_SOUND_BANK_COUNT) {
        return NULL;
    }
    if (!seq_player->enabled) {
        return NULL;
    }
    channel = seq_player->channels[sound_bank];
    if (channel == NULL || channel == &gSequenceChannelNone) {
        return NULL;
    }
    return channel;
}

static void lj_apply_pending_sounds(libaseq *la) {
    int i;

    for (i = 0; i < LJ_SOUND_BANK_COUNT; i++) {
        lj_sound_state *sound = &la->sounds[i];
        struct SequenceChannel *channel;

        if (!sound->pending) {
            continue;
        }
        channel = lj_sound_channel(la, i);
        if (channel == NULL) {
            continue;
        }

        /* A continuous sound that is already playing is refreshed in
         * libaseq_play_sound(); anything still pending is a new sound or a
         * discrete restart. */
        channel->volume = 1.0f;
        channel->pan = 0.5f;
        channel->freqScale = 1.0f;
        channel->reverbVol = 0;
        channel->soundScriptIO[4] = (s8) sound->sound_id;
        channel->soundScriptIO[0] = 1;

        sound->active = 1;
        sound->pending = 0;
    }
}

static void lj_update_active_sounds(libaseq *la) {
    int i;

    for (i = 0; i < LJ_SOUND_BANK_COUNT; i++) {
        lj_sound_state *sound = &la->sounds[i];
        struct SequenceChannel *channel;
        int layers = 0;
        int j;

        if (!sound->active) {
            continue;
        }
        channel = lj_sound_channel(la, i);
        if (channel != NULL) {
            for (j = 0; j < LAYERS_MAX; j++) {
                if (channel->layers[j] != NULL &&
                    channel->layers[j]->enabled) {
                    layers++;
                }
            }
        }
        if (layers > 0) {
            sound->started = 1;
        } else if (sound->started) {
            sound->active = 0;
        }
    }
}

int libaseq_load_sound_player(libaseq *la) {
    int sequence_id;

    if (la == NULL || !la->engine_ready) {
        return LIBASEQ_ERROR_ENGINE;
    }
    if (la->sound_player_name == NULL) {
        lj_set_error(la,
                     "sound player sequence is not configured; call "
                     "libaseq_set_sound_player() first");
        return LIBASEQ_ERROR_NOT_FOUND;
    }
    sequence_id = libaseq_load_sequence(la, la->sound_player_name);
    if (sequence_id < 0) {
        return sequence_id;
    }
    la->sound_player_sequence = sequence_id;
    return sequence_id;
}

int libaseq_play_sound(libaseq *la, int sound_bank, int sound_id,
                       int priority, uint32_t flags) {
    lj_sound_state *sound;

    if (la == NULL || !la->engine_ready) {
        return LIBASEQ_ERROR_ENGINE;
    }
    if (sound_bank < 0 || sound_bank >= LJ_SOUND_BANK_COUNT) {
        lj_set_error(la, "sound bank %d is out of range", sound_bank);
        return LIBASEQ_ERROR_RANGE;
    }
    if (sound_id < 0 || sound_id > 0xFF) {
        lj_set_error(la, "sound id %d is out of range", sound_id);
        return LIBASEQ_ERROR_RANGE;
    }
    if (la->sound_player_sequence < 0) {
        int sequence_id = libaseq_load_sound_player(la);
        if (sequence_id < 0) {
            return sequence_id;
        }
    }

    /* Make sure sequence 0 is running on the effect player. */
    if (!gSequencePlayers[SEQ_PLAYER_SFX].enabled ||
        gSequencePlayers[SEQ_PLAYER_SFX].seqId !=
            (u8) la->sound_player_sequence) {
        int result = libaseq_play(la, SEQ_PLAYER_SFX,
                                  la->sound_player_sequence);
        if (result != LIBASEQ_OK) {
            return result;
        }
    }

    sound = &la->sounds[sound_bank];
    if (sound->active &&
        (sound->flags & LJ_SOUND_DISCRETE) == 0 &&
        sound->sound_id == sound_id) {
        /* Refresh a continuous sound instead of restarting it. */
        sound->priority = priority;
        sound->flags = flags;
        return LIBASEQ_OK;
    }
    /* Higher priority values win, matching the game's same-source rules. */
    if (sound->active && priority < sound->priority) {
        return LIBASEQ_OK;
    }

    sound->active = 0;
    sound->pending = 1;
    sound->started = 0;
    sound->sound_bank = sound_bank;
    sound->sound_id = sound_id;
    sound->priority = priority;
    sound->flags = flags;
    return LIBASEQ_OK;
}

void libaseq_stop_sound(libaseq *la, int sound_bank) {
    struct SequenceChannel *channel;

    if (la == NULL || !la->engine_ready) {
        return;
    }
    if (sound_bank < 0 || sound_bank >= LJ_SOUND_BANK_COUNT) {
        return;
    }
    la->sounds[sound_bank].active = 0;
    la->sounds[sound_bank].pending = 0;
    la->sounds[sound_bank].started = 0;
    channel = lj_sound_channel(la, sound_bank);
    if (channel != NULL) {
        channel->soundScriptIO[0] = 0;
    }
}

int libaseq_sound_active(const libaseq *la, int sound_bank) {
    if (la == NULL || sound_bank < 0 || sound_bank >= LJ_SOUND_BANK_COUNT) {
        return 0;
    }
    return (la->sounds[sound_bank].active ||
            la->sounds[sound_bank].pending) ? 1 : 0;
}

#if !defined(TARGET_N64)
static void lj_render_frame(libaseq *la, int16_t *stereo_out,
                            unsigned frame_count) {
    s32 written_cmds;
    /* DMA is synchronous on the PC port, so it is safe to recycle the
     * per-frame message slots on every call. */
    gCurrAudioFrameDmaCount = 0;
    gAudioFrameCount++;
    lj_apply_pending_sounds(la);
    synthesis_execute(gAudioCmdBuffers[0], &written_cmds, (s16 *) stereo_out,
                      (s32) frame_count);
    lj_apply_pending_sounds(la);
    lj_update_active_sounds(la);
    gAudioRandom = ((gAudioRandom + gAudioFrameCount) * gAudioFrameCount);
    decrease_sample_dma_ttls();
    (void) written_cmds;
}
#endif

void libaseq_render(libaseq *la, int16_t *stereo_out, unsigned frame_count) {
    if (stereo_out == NULL) {
        return;
    }
    if (la == NULL || !la->engine_ready) {
        memset(stereo_out, 0, (size_t) frame_count * 2u * sizeof(int16_t));
        return;
    }
#if defined(TARGET_N64)
    memset(stereo_out, 0, (size_t) frame_count * 2u * sizeof(int16_t));
#else
    unsigned chunk;
    if (frame_count == 0) {
        return;
    }

    /* Output left over from the last partial frame. */
    if (la->render_pending_frames > 0) {
        unsigned take = frame_count < la->render_pending_frames
                            ? frame_count
                            : la->render_pending_frames;
        memcpy(stereo_out, la->render_pending,
               (size_t) take * 2u * sizeof(int16_t));
        stereo_out += take * 2u;
        frame_count -= take;
        if (take < la->render_pending_frames) {
            unsigned left = la->render_pending_frames - take;
            memmove(la->render_pending, la->render_pending + take * 2u,
                    (size_t) left * 2u * sizeof(int16_t));
            la->render_pending_frames = left;
        } else {
            free(la->render_pending);
            la->render_pending = NULL;
            la->render_pending_frames = 0;
        }
        if (frame_count == 0) {
            return;
        }
    }

    chunk = libaseq_samples_per_frame(la);
    if (chunk == 0) {
        chunk = 528;
    }
    while (frame_count > 0) {
        unsigned todo = frame_count > chunk ? chunk : frame_count;
        if (todo == chunk) {
            lj_render_frame(la, stereo_out, chunk);
        } else {
            /* synthesis_execute() splits the buffer into updatesPerFrame
             * chunks.  A buffer smaller than one update makes those chunks
             * negative, so render a full frame into scratch space and copy
             * the requested prefix.  Keep the rest for the next call. */
            int16_t *scratch =
                (int16_t *) malloc((size_t) chunk * 2u * sizeof(int16_t));
            if (scratch != NULL) {
                unsigned extra = chunk - todo;
                lj_render_frame(la, scratch, chunk);
                memcpy(stereo_out, scratch,
                       (size_t) todo * 2u * sizeof(int16_t));
                if (extra > 0) {
                    int16_t *pending = (int16_t *) malloc(
                        (size_t) extra * 2u * sizeof(int16_t));
                    if (pending != NULL) {
                        memcpy(pending, scratch + todo * 2u,
                               (size_t) extra * 2u * sizeof(int16_t));
                        free(la->render_pending);
                        la->render_pending = pending;
                        la->render_pending_frames = extra;
                    }
                }
                free(scratch);
            } else {
                memset(stereo_out, 0,
                       (size_t) todo * 2u * sizeof(int16_t));
            }
        }
        stereo_out += todo * 2u;
        frame_count -= todo;
    }
#endif
}

unsigned libaseq_sample_rate(const libaseq *la) {
    (void) la;
#if defined(TARGET_N64)
    return 32000;
#elif defined(VERSION_EU) || defined(VERSION_SH) || defined(VERSION_CN)
    return (unsigned) gAudioBufferParameters.frequency;
#else
    return (unsigned) gAiFrequency;
#endif
}

unsigned libaseq_samples_per_frame(const libaseq *la) {
    (void) la;
#if defined(TARGET_N64)
    return 528;
#elif defined(VERSION_EU) || defined(VERSION_SH) || defined(VERSION_CN)
    return (unsigned) gAudioBufferParameters.samplesPerFrameTarget;
#else
    return (unsigned) gSamplesPerFrameTarget;
#endif
}
