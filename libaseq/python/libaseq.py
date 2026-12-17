"""
ctypes bindings for libaseq.

Build the shared library first (or let this module build it automatically):

    python3 libaseq/python/build_libaseq.py

Example:

    from libaseq import Libaseq

    la = Libaseq("sound", "us")
    la.set_bank_dir("sound/sound_banks")
    la.set_sample_dir("sound/samples")
    la.set_sequence_dir("sound/sequences/us")
    la.set_sequences_json("sound/sequences.json")

    seq = la.load_sequence("03_level_grass")
    la.play(0, seq)
    pcm = la.render(544)          # bytes, interleaved stereo int16
    la.render_wav("out.wav", 5.0)
    la.close()
"""

from __future__ import annotations

import array
import ctypes
import os
import subprocess
import sys
import wave
from pathlib import Path

_HERE = Path(__file__).resolve().parent
_LIB_NAMES = {
    "win32": ("libaseq.dll",),
    "cygwin": ("libaseq.dll",),
    "msys": ("libaseq.dll",),
    "darwin": ("libaseq.dylib",),
}
_DEFAULT_LIB_NAMES = ("libaseq.so",)


class LibaseqError(RuntimeError):
    pass


def _cstr(value):
    if value is None:
        return None
    return os.fsencode(str(value))


def _candidate_libraries(explicit=None):
    if explicit:
        yield Path(explicit)
        return
    env = os.environ.get("LIBASEQ_LIBRARY")
    if env:
        yield Path(env)
    names = _LIB_NAMES.get(sys.platform, _DEFAULT_LIB_NAMES)
    for name in names:
        yield _HERE / "lib" / name
        yield _HERE / name


def _build_library(version="us"):
    script = _HERE / "build_libaseq.py"
    cmd = [sys.executable, str(script)]
    if version and version != "us":
        cmd += ["--version", version]
    result = subprocess.run(
        cmd,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
    )
    if result.returncode != 0:
        raise LibaseqError(
            "could not build libaseq shared library:\n{}".format(
                result.stderr.strip() or result.stdout.strip()
            )
        )
    lines = result.stdout.strip().splitlines()
    if not lines:
        raise LibaseqError("libaseq build produced no output path")
    return Path(lines[-1])


def load_library(path=None, auto_build=True, version="us"):
    """Load the native libaseq shared library with ctypes."""
    for candidate in _candidate_libraries(path):
        if candidate.is_file():
            try:
                return ctypes.CDLL(str(candidate))
            except OSError as exc:
                raise LibaseqError(
                    "could not load {}: {}".format(candidate, exc))
    if auto_build and path is None:
        candidate = _build_library(version)
        if candidate.is_file():
            try:
                return ctypes.CDLL(str(candidate))
            except OSError as exc:
                raise LibaseqError(
                    "could not load {}: {}".format(candidate, exc))
    raise LibaseqError(
        "libaseq shared library not found. Run "
        "'python3 libaseq/python/build_libaseq.py' or set LIBASEQ_LIBRARY."
    )


class Libaseq:
    """Python wrapper around one libaseq engine instance."""

    def __init__(self, sound_root="sound", version="us", library=None,
                 auto_build=True):
        self._lib = load_library(library, auto_build=auto_build,
                                 version=version)
        self._f = {}
        self._setup_prototypes()
        self._handle = self._f["libaseq_create"](_cstr(sound_root),
                                                 _cstr(version))
        if not self._handle:
            raise LibaseqError("libaseq_create failed")

    # ---- ctypes plumbing -------------------------------------------------

    def _symbol(self, name):
        try:
            return getattr(self._lib, name)
        except AttributeError:
            return getattr(self._lib, "_" + name)

    def _setup_prototypes(self):
        c = ctypes
        specs = {
            "libaseq_create": (c.c_void_p, [c.c_char_p, c.c_char_p]),
            "libaseq_destroy": (None, [c.c_void_p]),
            "libaseq_last_error": (c.c_char_p, [c.c_void_p]),
            "libaseq_set_bank_dir": (None, [c.c_void_p, c.c_char_p]),
            "libaseq_set_sample_dir": (None, [c.c_void_p, c.c_char_p]),
            "libaseq_set_sequence_dir": (None, [c.c_void_p, c.c_char_p]),
            "libaseq_set_sequences_json": (None, [c.c_void_p, c.c_char_p]),
            "libaseq_set_sound_player": (None, [c.c_void_p, c.c_char_p]),
            "libaseq_load_bank_file": (c.c_int,
                                       [c.c_void_p, c.c_char_p, c.c_int]),
            "libaseq_load_bank_file_ex": (
                c.c_int, [c.c_void_p, c.c_char_p, c.c_char_p, c.c_int]),
            "libaseq_load_bank_name": (c.c_int, [c.c_void_p, c.c_char_p]),
            "libaseq_load_bank_name_ex": (
                c.c_int, [c.c_void_p, c.c_char_p, c.c_char_p]),
            "libaseq_find_bank": (c.c_int, [c.c_void_p, c.c_char_p]),
            "libaseq_load_sequence_file": (
                c.c_int,
                [c.c_void_p, c.c_char_p, c.c_int, c.POINTER(c.c_int), c.c_int]),
            "libaseq_load_sequence_name": (c.c_int, [c.c_void_p, c.c_char_p]),
            "libaseq_load_sequence": (c.c_int, [c.c_void_p, c.c_char_p]),
            "libaseq_find_sequence": (c.c_int, [c.c_void_p, c.c_char_p]),
            "libaseq_play": (c.c_int, [c.c_void_p, c.c_int, c.c_int]),
            "libaseq_stop": (None, [c.c_void_p, c.c_int]),
            "libaseq_load_sound_player": (c.c_int, [c.c_void_p]),
            "libaseq_play_sound": (
                c.c_int, [c.c_void_p, c.c_int, c.c_int, c.c_int, c.c_uint32]),
            "libaseq_stop_sound": (None, [c.c_void_p, c.c_int]),
            "libaseq_sound_active": (c.c_int, [c.c_void_p, c.c_int]),
            "libaseq_render": (None, [c.c_void_p, c.POINTER(c.c_int16), c.c_uint]),
            "libaseq_sample_rate": (c.c_uint, [c.c_void_p]),
            "libaseq_samples_per_frame": (c.c_uint, [c.c_void_p]),
        }
        for name, (restype, argtypes) in specs.items():
            fn = self._symbol(name)
            fn.restype = restype
            fn.argtypes = argtypes
            self._f[name] = fn

    def _last_error(self):
        if not self._handle:
            return ""
        value = self._f["libaseq_last_error"](self._handle)
        return value.decode("utf-8", "replace") if value else ""

    def _check(self, result, what):
        if result < 0:
            message = self._last_error()
            if message:
                raise LibaseqError("{}: {}".format(what, message))
            raise LibaseqError("{} failed ({})".format(what, result))
        return result

    # ---- lifecycle -------------------------------------------------------

    def close(self):
        handle = getattr(self, "_handle", None)
        if handle:
            self._f["libaseq_destroy"](handle)
            self._handle = None

    def __del__(self):
        self.close()

    def __enter__(self):
        return self

    def __exit__(self, exc_type, exc, tb):
        self.close()

    # ---- paths -----------------------------------------------------------

    def set_bank_dir(self, directory):
        self._f["libaseq_set_bank_dir"](self._handle, _cstr(directory))

    def set_sample_dir(self, directory):
        self._f["libaseq_set_sample_dir"](self._handle, _cstr(directory))

    def set_sequence_dir(self, directory):
        self._f["libaseq_set_sequence_dir"](self._handle, _cstr(directory))

    def set_sequences_json(self, path):
        self._f["libaseq_set_sequences_json"](self._handle, _cstr(path))

    def set_sound_player(self, sequence_spec):
        self._f["libaseq_set_sound_player"](self._handle,
                                            _cstr(sequence_spec))

    # ---- banks -----------------------------------------------------------

    def load_bank_file(self, json_path, bank_id=-1, sample_dir=None):
        result = self._f["libaseq_load_bank_file_ex"](
            self._handle, _cstr(json_path), _cstr(sample_dir), bank_id)
        return self._check(result, "loading bank " + str(json_path))

    def load_bank_name(self, bank_name, sample_dir=None):
        result = self._f["libaseq_load_bank_name_ex"](
            self._handle, _cstr(bank_name), _cstr(sample_dir))
        return self._check(result, "loading bank " + str(bank_name))

    def find_bank(self, bank_name):
        result = self._f["libaseq_find_bank"](self._handle, _cstr(bank_name))
        return None if result < 0 else result

    # ---- sequences -------------------------------------------------------

    def load_sequence_file(self, m64_path, bank_ids, sequence_id=-1):
        bank_ids = list(bank_ids)
        if not bank_ids:
            raise ValueError("at least one bank id is required")
        arr = (ctypes.c_int * len(bank_ids))(*bank_ids)
        result = self._f["libaseq_load_sequence_file"](
            self._handle, _cstr(m64_path), sequence_id, arr, len(bank_ids))
        return self._check(result, "loading sequence " + str(m64_path))

    def load_sequence_name(self, sequence_name):
        result = self._f["libaseq_load_sequence_name"](self._handle,
                                                       _cstr(sequence_name))
        return self._check(result, "loading sequence " + str(sequence_name))

    def load_sequence(self, sequence_spec):
        result = self._f["libaseq_load_sequence"](self._handle,
                                                  _cstr(sequence_spec))
        return self._check(result, "loading sequence " + str(sequence_spec))

    def find_sequence(self, sequence_name):
        result = self._f["libaseq_find_sequence"](self._handle,
                                                  _cstr(sequence_name))
        return None if result < 0 else result

    # ---- playback --------------------------------------------------------

    def play(self, player, sequence_id):
        result = self._f["libaseq_play"](self._handle, player, sequence_id)
        return self._check(result, "starting sequence")

    def stop(self, player):
        self._f["libaseq_stop"](self._handle, player)

    @property
    def sample_rate(self):
        return int(self._f["libaseq_sample_rate"](self._handle))

    @property
    def samples_per_frame(self):
        return int(self._f["libaseq_samples_per_frame"](self._handle))

    def render(self, frame_count=None):
        """Render interleaved stereo int16 PCM and return it as bytes."""
        if frame_count is None:
            frame_count = self.samples_per_frame
        frame_count = int(frame_count)
        if frame_count <= 0:
            return b""

        # Render in frame-sized blocks so arbitrary request lengths do not
        # feed the engine a partial synthesis frame.
        chunk = int(self.samples_per_frame or 528)
        if chunk <= 0:
            chunk = 528
        if frame_count <= chunk:
            buffer = (ctypes.c_int16 * (frame_count * 2))()
            self._f["libaseq_render"](self._handle, buffer, frame_count)
            return bytes(buffer)

        out = bytearray()
        remaining = frame_count
        while remaining > 0:
            todo = min(chunk, remaining)
            buffer = (ctypes.c_int16 * (todo * 2))()
            self._f["libaseq_render"](self._handle, buffer, todo)
            out.extend(bytes(buffer))
            remaining -= todo
        return bytes(out)

    def render_array(self, frame_count=None):
        """Render and return an array('h') of interleaved stereo samples."""
        data = self.render(frame_count)
        samples = array.array("h")
        samples.frombytes(data)
        return samples

    def render_wav(self, path, seconds, chunk_frames=None):
        """Render a sequence to a 16-bit stereo WAV file."""
        rate = self.sample_rate
        total = int(round(float(seconds) * rate))
        if total <= 0:
            total = rate
        chunk_frames = chunk_frames or self.samples_per_frame or 528
        written = 0
        with wave.open(str(path), "wb") as out:
            out.setnchannels(2)
            out.setsampwidth(2)
            out.setframerate(rate)
            while written < total:
                todo = min(chunk_frames, total - written)
                out.writeframesraw(self.render(todo))
                written += todo
        return written

    # ---- sound effects ---------------------------------------------------

    def load_sound_player(self):
        result = self._f["libaseq_load_sound_player"](self._handle)
        return self._check(result, "loading sound player")

    def play_sound(self, sound_bank, sound_id, priority=0x80, flags=0x80):
        result = self._f["libaseq_play_sound"](
            self._handle, int(sound_bank), int(sound_id), int(priority),
            int(flags) & 0xFFFFFFFF)
        return self._check(result, "playing sound")

    def stop_sound(self, sound_bank):
        self._f["libaseq_stop_sound"](self._handle, int(sound_bank))

    def sound_active(self, sound_bank):
        """Return True while the requested sound effect is still playing."""
        return bool(self._f["libaseq_sound_active"](
            self._handle, int(sound_bank)))


__all__ = ["Libaseq", "LibaseqError", "load_library"]
