# libaseq

`libaseq` is a small runtime front-end for the Super Mario 64 audio engine. It
lets you play retail `.m64` sequences while supplying the sound banks as the
repository's `sound/sound_banks/*.json` files and samples from either the
build's ADPCM `.aifc` files or the uncompressed source `.aiff` files.

It uses the existing sequence player and software synthesizer in `src/audio`:
the library only replaces the "load prebuilt sound_data.ctl/tbl/sequences.bin
blobs" part of `audio_init()`.

## What it does

* Loads a bank JSON with C comments and `ifdef`/`then`/`else` blocks, using
  `tools/json.h`.
* Resolves instruments, drums, envelopes and sample references exactly like
  `tools/assemble_sound.py`.
* Loads VADPCM samples (`.aifc`) and builds the in-memory `AudioBank`,
  `Instrument`, `Drum`, `AudioSample`, `AdpcmBook`, `AdpcmLoop` and envelope
  structures expected by the engine.
* If only an uncompressed source `.aiff` is available, it encodes the PCM to
  VADPCM using the codebook embedded in the source AIFF.
* Loads raw `.m64` sequence files and registers the sequence's bank set so
  `chan_setbank` works.
* Can load a bank from an explicit JSON path and sample folder, and can load a
  sequence directly from an `.m64` file without `sequences.json`.
* Drives sequence `00_sound_player` for sound effects by game sound bank and
  sound id, with basic priority/discrete-flag handling.
* Renders 16-bit stereo PCM through the normal `synthesis_execute()` path.

## Files

| File | Purpose |
| --- | --- |
| `libaseq/libaseq.h` | Public API |
| `libaseq/libaseq.c` | Engine init, playback, render, lifecycle |
| `libaseq/libaseq_bank.c` | Bank JSON parsing and bank allocation |
| `libaseq/libaseq_seq.c` | `.m64` and `sequences.json` loading |
| `libaseq/libaseq_aiff.c` | AIFF/AIFC chunk parsing |
| `libaseq/libaseq_adpcm.c` | PCM to VADPCM encoder fallback |
| `libaseq/libaseq_table.c` | ADPCM predictor-table generation for plain AIFFs |
| `libaseq/libaseq_util.c` | JSON/file/comment helpers |
| `libaseq/examples/libaseq_render_wav.c` | Command-line WAV renderer |
| `libaseq/examples/libaseq_play_sfx.c` | Command-line sound-effect renderer |
| `src/pc/stubs.c` / `src/pc/stubs.h` | Host stubs linked into the library |
| `src/audio/us_jp/` | JP/US audio engine sources |
| `src/audio/eu/` | EU audio engine sources |
| `src/audio/sh/` | SH/CN audio engine sources |
| `src/pc/mixer.c` | PC software mixer |
| `libaseq/python/libaseq.py` | ctypes bindings |
| `libaseq/python/build_libaseq.py` | Builds the shared library / DLL |
| `libaseq/python/play_sfx.py` | Python sound-effect example |
| `tools/seq_encoder.py` | Pure-Python sequence `.s` to `.m64` assembler |
| `tools/json.h` | JSON parser used by bank/sequence loading |

## Basic use

```c
#include "libaseq.h"

libaseq *la = libaseq_create("sound", "us");
if (la == NULL) {
    /* unreadable/bad asset tree */
}

/* Asset locations can be set explicitly instead of relying on defaults. */
libaseq_set_bank_dir(la, "sound/sound_banks");
libaseq_set_sample_dir(la, "sound/samples");
libaseq_set_sequence_dir(la, "sound/sequences/us");
libaseq_set_sequences_json(la, "sound/sequences.json");

/* Loads bank JSONs listed in sequences.json automatically. */
int seq = libaseq_load_sequence_name(la, "03_level_grass");
if (seq >= 0) {
    libaseq_play(la, 0, seq);
}

int16_t frame[544 * 2];
libaseq_render(la, frame, 544); /* 544 stereo frames */
libaseq_destroy(la);
```

The output rate is `libaseq_sample_rate()` (normally 32000 Hz) and
`libaseq_samples_per_frame()` is the preferred size for a 60 Hz tick. Feed the
interleaved buffer to SDL with `SDL_QueueAudio()`, just like
`src/pc/audio/audio_sdl2.c` does for the game.

### Loading a bank or sequence explicitly

```c
int bank = libaseq_load_bank_name(la, "22");          /* <bank_dir>/22.json */
int bank2 = libaseq_load_bank_file(la, "/path/to/22.json", -1);

/* Use a specific sample folder for this bank. */
int bank3 = libaseq_load_bank_file_ex(la, "/path/to/22.json",
                                      "/path/to/samples", -1);

int banks[] = { bank };
int seq2 = libaseq_load_sequence_file(la, "sound/sequences/us/03_level_grass.m64",
                                      -1, banks, 1);
```

`-1` assigns the next free id. If an id is supplied, it must be free.

`libaseq_load_sequence()` accepts either a full name or a hexadecimal id:

```c
int a = libaseq_load_sequence(la, "03_level_grass");
int b = libaseq_load_sequence(la, "03");   /* same sequence */
```

Sequence lookup uses only the configured sequence directory (or the
`<sound_root>/sequences/<version>` fallback). For assembled-only sequences such
as `00_sound_player`, point `libaseq_set_sequence_dir()` at the build output
(`build/<version>_pc/sound/sequences`). CN falls back to the SH sequence
directory because the Chinese release uses the Shindou sequences.

### Sound effects

SM64's sound effects are driven by sequence `00_sound_player` on
`SEQ_PLAYER_SFX`. Configure that sequence with `libaseq_set_sound_player()`;
`libaseq_load_sound_player()` then loads it with its normal bank set from
`sequences.json`. `libaseq_play_sound()` selects a game sound bank
(`SOUND_BANK_ACTION`, `SOUND_BANK_MOVING`, ...) and a sound id:

```c
libaseq_set_sequence_dir(la, "build/us_pc/sound/sequences");
libaseq_set_sound_player(la, "00_sound_player");

int sfx_seq = libaseq_load_sound_player(la);
libaseq_play(la, 2, sfx_seq);

/* action bank, sound id 0x44 (SOUND_ACTION_HIT) */
libaseq_play_sound(la, 0, 0x44, 0xC0,
                   0x80 /* SOUND_DISCRETE */);
libaseq_render(la, frame, 544);
```

Priority uses the same convention as the game: a higher requested priority
value wins over a lower one in the same sound bank. `SOUND_DISCRETE` makes an
already-playing sound restart; without it, repeated calls for the same sound id
refresh it instead of stuttering. The positional flags (`SOUND_NO_VOLUME_LOSS`,
`SOUND_VIBRATO`, etc.) are accepted but have no effect because libaseq has no
camera position.

`libaseq_sound_active()` returns nonzero while the requested sound's layers are
still running (or while the request is waiting for the next render). It is
useful for rendering a sound effect until it finishes; looping sounds remain
active.

## Sample lookup

Samples are looked up in this order:

1. The `sample_dir` passed to `libaseq_load_bank_file_ex()` / `_name_ex()`,
   trying `.aifc` then `.aiff`.  This may be either the samples root
   (containing `<sample_bank>/` folders) or the specific sample-bank folder.
2. The global `libaseq_set_sample_dir()` directory, with the same two layouts.
3. `<sound_root>/samples/<sample_bank>/<name>` as a last-resort fallback.

An explicitly selected sample directory is always preferred. There is no
implicit build-directory lookup inside the library or examples. The C
examples and `python/play_sfx.py` use `<sound_root>/samples` when no
`--sample-dir` is given; if you want the encoded `.aifc` files, point
`--sample-dir` at them yourself.

The source files in `sound/samples` are uncompressed PCM extracted from the
ROM. The build converts them to VADPCM with `tabledesign` and `vadpcm_enc`.
For bit-exact game audio, let the library use the generated
`build/<version>_pc/sound/samples/**/*.aifc` files. If no encoded file exists,
`libaseq_adpcm.c` encodes the source PCM. It reads loop points from the AIFF
`MARK`/`INST` chunks, and if the AIFF has no embedded `VADPCMCODES` table it
generates one in memory with the same default settings as the Makefile
(`tabledesign -s 1`: order 2, two predictors). The `.table` files produced by
the Makefile are ADPCM predictor tables, not loop data. Encoding with the
embedded codebook can differ very slightly from the regenerated build table,
but the loop points and loop state are preserved.

## Building

The root Makefile builds the static library `libaseq.a` together with the two
examples:

```sh
make                 # US (default)
make VERSION=jp      # JP, US, EU, SH or CN
make VERSION=eu
make VERSION=sh
make VERSION=cn
make clean
```

This produces `libaseq.a`, `libaseq_render_wav` and `libaseq_play_sfx` in the
repository root (with `.exe` on Windows). The examples are also buildable
in-place with the Makefile in `libaseq/examples/`:

```sh
cd libaseq/examples
make
make VERSION=sh
```

# Name or hexadecimal id
./libaseq_render_wav ../../sound 03_level_grass out.wav 8
./libaseq_render_wav ../../sound 03 out.wav 8

# Explicit bank/sample/sequence selection
./libaseq_render_wav \
    --sequence-file ../../sound/sequences/us/03_level_grass.m64 \
    --bank-json ../../sound/sound_banks/22.json \
    --sample-dir ../../sound/samples \
    ../../sound out.wav 8

# Sound effect: action bank (0), sound id 0x44 (hit)
./libaseq_play_sfx \
    --sequence-dir ../../build/us_pc/sound/sequences \
    ../../sound 0 0x44 out.wav 2

./libaseq_play_sfx \
    --sequence-dir ../../build/us_pc/sound/sequences \
    --priority 0xC0 --flags 0x80 \
    ../../sound action 0x44 out.wav 2

# Omit the sound directory and select the assets directly.
./libaseq_render_wav \
    --bank-dir ../../sound/sound_banks \
    --sample-dir ../../sound/samples \
    --sequences-json ../../sound/sequences.json \
    --sequence-dir ../../sound/sequences/us \
    03 out.wav 8

./libaseq_render_wav \
    --sequence-file ../../sound/sequences/us/03_level_grass.m64 \
    --bank-json ../../sound/sound_banks/22.json \
    --bank-dir ../../sound/sound_banks \
    --sample-dir ../../sound/samples \
    out.wav 8

./libaseq_play_sfx \
    --bank-dir ../../sound/sound_banks \
    --sample-dir ../../sound/samples \
    --sequences-json ../../sound/sequences.json \
    --sequence-dir ../../build/us_pc/sound/sequences \
    0 0x44 out.wav 2

# SH/CN engine builds use the version-specific load/synthesis sources.
make clean
make VERSION=sh
./libaseq_render_wav \
    --sequence-file ../../sound/sequences/sh/03_level_grass.m64 \
    --bank-json ../../sound/sound_banks/22.json \
    --sample-dir ../../sound/samples \
    out_sh.wav 8
```

On Windows, use the same sources with MinGW or WSL. The examples link the
library directly; the host stubs in `src/pc/stubs.c` replace the
save-file/filesystem parts that the renderers do not need and are part of the
library build.

## Python bindings (ctypes)

Build the shared library:

```sh
python3 libaseq/python/build_libaseq.py
```

On Windows, build a DLL with MinGW (from a MinGW shell):

```sh
python libaseq/python/build_libaseq.py
```

Or cross-build it from WSL:

```sh
python3 libaseq/python/build_libaseq.py --target windows \
    --cc x86_64-w64-mingw32-gcc
```

The library is written to `libaseq/python/lib/` (`libaseq.so`,
`libaseq.dylib` or `libaseq.dll`). `libaseq.py` searches that folder
automatically; set `LIBASEQ_LIBRARY` to use a different file. If the library
is missing and `auto_build` is enabled, the wrapper tries to build it. Pass
`--version jp`, `--version us`, `--version eu`, `--version sh` or
`--version cn` to the build script when building a library for a non-default
revision.

```python
import sys

sys.path.insert(0, "libaseq/python")
from libaseq import Libaseq

with Libaseq("sound", "us") as la:
    la.set_bank_dir("sound/sound_banks")
    la.set_sample_dir("sound/samples")
    la.set_sequence_dir("sound/sequences/us")
    la.set_sequences_json("sound/sequences.json")

    seq = la.load_sequence("03_level_grass")  # or "03"
    la.play(0, seq)

    pcm = la.render(544)          # bytes, interleaved stereo int16
    samples = la.render_array(544)
    la.render_wav("out.wav", 8.0)
```

Python sound effects use the same API:

```python
la.set_sequence_dir("build/us_pc/sound/sequences")
la.set_sound_player("00_sound_player")
seq = la.load_sound_player()
la.play(2, seq)                  # 2 = SEQ_PLAYER_SFX
la.play_sound(0, 0x44, 0xC0, 0x80)  # action bank, SOUND_ACTION_HIT
la.render_wav("sfx.wav", 2.0)
```

`libaseq/python/play_sfx.py` is a complete example. By default it assembles
`00_sound_player.s` through `tools/seq_encoder.py`, then asks the bindings to
play the resulting `.m64` (pure Python, no compiler required):

```sh
python3 libaseq/python/play_sfx.py sound action 0x44 sfx.wav 2

# Auto length: render until the sequence's sound layers finish.
python3 libaseq/python/play_sfx.py sound voice 0 sfx.wav 0

# The sound directory is optional when the asset paths are supplied directly.
python3 libaseq/python/play_sfx.py \
    --bank-dir sound/sound_banks \
    --sample-dir sound/samples \
    --sequences-json sound/sequences.json \
    --sequence-s sound/sequences/00_sound_player.s \
    voice 0 sfx.wav 0

# Reuse an already-built sequence directory instead of assembling:
python3 libaseq/python/play_sfx.py \
    --sequence-dir build/us_pc/sound/sequences \
    sound 0 0x44 sfx.wav 2
```

With `seconds = 0`, `play_sfx.py` renders until all of the sound's layers have
finished. This uses the engine's sequence ticks, so it respects
`chan_largenoteson` and the note/delay commands automatically. A short release
tail is rendered by default; use `--tail 0` to stop exactly when the layers
end, or `--max-seconds N` for looping sounds.

For example, `layer_note1 38, 0x24, 120` in the voice bank's `.channel2`
(which calls `chan_largenoteson`) uses `0x24` = 36 ticks as the layer delay;
`120` is the note velocity, not seconds. At the sequence tempo of 120 BPM and
48 tatums per beat, 36 ticks is 0.375 s nominally (the engine's tick timing is
about 0.38 s). Without `chan_largenoteson`, the arguments to `layer_note1` do
not carry that tick delay, which is why the runtime auto-length is safer than
parsing the source by hand.

## Sequence assembly (`seq_encoder.py`)

`tools/seq_encoder.py` is the counterpart to `tools/seq_decoder.py`. It is a
pure-Python assembler for the sequence `.s` sources: it handles the
`#include`/`#if` preprocessor pieces, the `.macro` definitions in
`include/seq_macros.inc`, `.set`, `.align`, labels and `.byte` expressions,
and writes the resulting `.rodata` bytes directly as a raw `.m64`.

```sh
python3 tools/seq_encoder.py \
    sound/sequences/00_sound_player.s \
    /tmp/00_sound_player.m64
```

It accepts `--version jp|us|eu|sh|cn`, repeatable `-D NAME=VALUE` and `-I DIR`
options. It needs no C compiler or `objcopy`; the output is byte-identical to
the game's `objcopy -j .rodata -O binary` build rule for JP, US, EU, SH and CN
versions.

## Notes and limitations

* Asset paths are configured explicitly with `libaseq_set_bank_dir()`,
  `libaseq_set_sample_dir()`, `libaseq_set_sequence_dir()` and
  `libaseq_set_sequences_json()`.  The `<sound_root>`-relative locations are
  fallbacks only; the library no longer guesses `build/` directories.
* One `libaseq` instance at a time; the engine uses global state.
* JP, US, EU, SH and CN audio-engine revisions are supported. SH/CN use the
  newer audio ucode and their version-specific load/synthesis code.
* Bank allocations come from the normal bank pool. A very large number of
  simultaneously loaded banks can hit the pool limit; reload or create a
  smaller set if that happens.
* Bank ids and sequence ids are assigned by the library, independently of the
  retail ROM's numeric bank indices. Everything internal (bank sets, default
  banks, `chan_setbank`) uses the assigned ids consistently.
* A sequence is kept in a writable heap buffer so `chan_writeseq` and similar
  commands work as usual.
