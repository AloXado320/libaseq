#!/usr/bin/env python3
"""
Python version of the sound-effect example.

By default this assembles
    sound/sequences/00_sound_player.s
into a temporary .m64 with tools/seq_encoder.py, then asks the libaseq ctypes
bindings to load and play it.  The sequence assembler is pure Python.

Usage:
    python3 libaseq/python/play_sfx.py <sound dir> <bank> <sound id> <out.wav>
                                      [seconds]
    python3 libaseq/python/play_sfx.py --sound-dir <sound dir> <bank>
                                      <sound id> <out.wav> [seconds]
    python3 libaseq/python/play_sfx.py --bank-dir DIR --sample-dir DIR
                                      --sequences-json FILE --sequence-s FILE
                                      <bank> <sound id> <out.wav> [seconds]

If seconds is 0, the sound effect is rendered until its sequence layers finish
(or until --max-seconds is reached for a looping/continuous sound).  The
sequence tick delays are handled by the engine, including chan_largenoteson.
A release tail is added by default so envelope tails are not cut off.

Options:
    --sound-dir DIR       Base sound directory.  Optional if --bank-dir,
                          --sample-dir, --sequences-json and --sequence-s (or
                          --sequence-dir) are supplied.
    --sequence-dir DIR    Use an existing directory of .m64 files instead of
                          assembling the .s file.
    --sequence-s FILE     Source .s to assemble (default: 00_sound_player.s).
    --sound-player NAME   Sound-player sequence name (default 00_sound_player).
    --bank-dir DIR        Bank JSON directory.
    --sample-dir DIR      Sample directory.  When omitted, <sound dir>/samples
                          is used.
    --sequences-json FILE sequences.json path.
    --version VER         Game version: jp, us, eu, sh or cn (default us).
    --priority N          Requested priority (default 128).
    --flags HEX           Sound flags (default 0x80, SOUND_DISCRETE).
    --max-seconds N       Auto-length cap (default 10 seconds).
    --tail N              Extra seconds rendered after the layers end
                          (default 0.25, to include the release tail).
"""

import argparse
import sys
import tempfile
import wave
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO_ROOT = HERE.parents[1]
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(REPO_ROOT / "tools"))

from libaseq import Libaseq, LibaseqError  # noqa: E402
import seq_encoder  # noqa: E402

SOUND_DISCRETE = 0x80
BANK_NAMES = [
    "action", "moving", "voice", "general", "env",
    "obj", "air", "menu", "general2", "obj2",
]


def parse_bank(value):
    try:
        return BANK_NAMES.index(value)
    except ValueError:
        return int(value, 0)


def render_sound_auto(la, out_wav, sound_bank, max_seconds, tail_seconds):
    """Render until the sound's layers stop, then add a release tail."""
    rate = la.sample_rate
    frame_size = la.samples_per_frame or 528
    max_frames = int(round(float(max_seconds) * rate))
    tail_frames = max(0, int(round(float(tail_seconds) * rate)))
    total = 0
    finished = False

    with wave.open(str(out_wav), "wb") as out:
        out.setnchannels(2)
        out.setsampwidth(2)
        out.setframerate(rate)

        while total < max_frames:
            chunk = min(frame_size, max_frames - total)
            out.writeframesraw(la.render(chunk))
            total += chunk
            if not la.sound_active(sound_bank):
                finished = True
                break

        if finished:
            while tail_frames > 0:
                chunk = min(frame_size, tail_frames)
                out.writeframesraw(la.render(chunk))
                total += chunk
                tail_frames -= chunk

    return total, finished


def main(argv=None):
    parser = argparse.ArgumentParser(
        description=__doc__,
        usage="%(prog)s [options] [sound_dir] bank sound_id out.wav [seconds]")
    parser.add_argument("items", nargs="+",
                        metavar="[sound_dir] bank sound_id out.wav [seconds]")
    parser.add_argument("--sound-dir")
    parser.add_argument("--sequence-dir")
    parser.add_argument("--sequence-s")
    parser.add_argument("--sound-player", default="00_sound_player")
    parser.add_argument("--bank-dir")
    parser.add_argument("--sample-dir")
    parser.add_argument("--sequences-json")
    parser.add_argument("--version", default="us",
                        choices=["jp", "us", "eu", "sh", "cn"])
    parser.add_argument("--priority", type=lambda x: int(x, 0), default=0x80)
    parser.add_argument("--flags", type=lambda x: int(x, 0),
                        default=SOUND_DISCRETE)
    parser.add_argument("--max-seconds", type=float, default=10.0)
    parser.add_argument("--tail", type=float, default=0.25)
    args = parser.parse_args(argv)

    items = list(args.items)
    explicit_sound_dir = Path(args.sound_dir) if args.sound_dir else None

    if explicit_sound_dir is not None:
        if len(items) not in (3, 4):
            parser.error("when --sound-dir is used, expected: "
                         "<bank> <sound_id> <out.wav> [seconds]")
        bank_text, sound_text, out_wav = items[:3]
        seconds_text = items[3] if len(items) == 4 else "2.0"
        sound_dir = explicit_sound_dir
    elif (len(items) in (4, 5) and
          not (len(items) == 4 and args.bank_dir and args.sample_dir)):
        # Backwards-compatible form with the sound directory as the first
        # positional argument.
        sound_dir = Path(items[0])
        bank_text, sound_text, out_wav = items[1:4]
        seconds_text = items[4] if len(items) == 5 else "2.0"
    elif len(items) in (3, 4):
        if not args.bank_dir or not args.sample_dir:
            parser.error("without a sound directory, --bank-dir and "
                         "--sample-dir are required")
        sound_dir = None
        bank_text, sound_text, out_wav = items[:3]
        seconds_text = items[3] if len(items) == 4 else "2.0"
    else:
        parser.error("expected '[sound_dir] bank sound_id out.wav [seconds]'")

    try:
        bank = parse_bank(bank_text)
        sound_id = int(sound_text, 0)
        seconds = float(seconds_text)
    except ValueError:
        parser.error("bank must be a name or number, sound_id an integer, "
                     "and seconds a number")

    if seconds < 0:
        parser.error("seconds cannot be negative")
    if args.max_seconds <= 0:
        parser.error("--max-seconds must be positive")
    if args.tail < 0:
        parser.error("--tail cannot be negative")

    if sound_dir is not None:
        bank_dir = (Path(args.bank_dir) if args.bank_dir
                    else sound_dir / "sound_banks")
        if args.sample_dir:
            sample_dir = Path(args.sample_dir)
        else:
            sample_dir = sound_dir / "samples"
        sequences_json = (Path(args.sequences_json) if args.sequences_json
                          else sound_dir / "sequences.json")
        default_sequence_s = (sound_dir / "sequences" /
                              (args.sound_player + ".s"))
        sound_root = sound_dir
    else:
        if not args.sequences_json:
            parser.error("--sequences-json is required when "
                         "the sound directory is omitted")
        bank_dir = Path(args.bank_dir)
        sample_dir = Path(args.sample_dir)
        sequences_json = Path(args.sequences_json)
        default_sequence_s = None
        sound_root = Path(".")

    sequence_s = (Path(args.sequence_s) if args.sequence_s
                  else default_sequence_s)

    temp_dir = None
    try:
        if args.sequence_dir:
            sequence_dir = Path(args.sequence_dir)
        else:
            if sequence_s is None:
                parser.error("--sequence-s is required when the sound "
                             "directory is omitted (or use --sequence-dir)")
            temp_dir = tempfile.TemporaryDirectory(prefix="libaseq_sfx_")
            sequence_dir = Path(temp_dir.name)
            seq_encoder.encode(
                sequence_s,
                sequence_dir / (args.sound_player + ".m64"),
                version=args.version,
            )
            print("assembled {} -> {}".format(
                sequence_s, sequence_dir / (args.sound_player + ".m64")))

        la = Libaseq(str(sound_root), args.version)
        with la:
            la.set_bank_dir(str(bank_dir))
            la.set_sample_dir(str(sample_dir))
            la.set_sequences_json(str(sequences_json))
            la.set_sequence_dir(str(sequence_dir))
            la.set_sound_player(args.sound_player)

            seq = la.load_sound_player()
            la.play(2, seq)
            la.play_sound(bank, sound_id, args.priority, args.flags)

            if seconds == 0:
                frames, finished = render_sound_auto(
                    la, out_wav, bank, args.max_seconds, args.tail)
                if not finished:
                    print("warning: sound still active after {:.3f}s; "
                          "increase --max-seconds for a looping sound"
                          .format(args.max_seconds))
            else:
                frames = la.render_wav(out_wav, seconds)
            rate = la.sample_rate

        bank_label = (BANK_NAMES[bank] if 0 <= bank < len(BANK_NAMES)
                      else "bank {}".format(bank))
        print("sound bank {} ({}), sound id 0x{:02X}, wrote {} frames "
              "({:.3f}s) to {}"
              .format(bank, bank_label, sound_id, frames,
                      frames / rate if rate else 0.0, out_wav))
        return 0
    except (LibaseqError, OSError, RuntimeError, ValueError) as exc:
        print("play_sfx: {}".format(exc), file=sys.stderr)
        return 1
    finally:
        if temp_dir is not None:
            temp_dir.cleanup()


if __name__ == "__main__":
    sys.exit(main())
