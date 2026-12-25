"""Audio clip to piezo-buzzer note melody (all heavy lifting on the GS).

The microcontroller on the far end can only do one thing musically: drive a
single piezo buzzer at one frequency at a time. So a "song" for it is just a
short monophonic note list, (frequency_Hz, duration_ms) tuples, where a
frequency of 0 means "rest" (silence). This module turns an uploaded audio
clip (primarily MP3, also WAV) into exactly that, doing every expensive step
here so the firmware only ever receives a few hundred small integers.

The pipeline, end to end:

  1. DECODE   Sniff the bytes / filename to pick WAV vs MP3.
              WAV is decoded with the stdlib (`wave` + `audioop`), this path
              needs no third-party packages at all. MP3 is decoded by shelling
              out to `ffmpeg` if present, else `pydub`, else `audioread`; if
              none exist we raise a clear ValueError telling the user to
              install ffmpeg or upload a WAV.
              Everything is downmixed to mono and resampled to ~8 kHz, and we
              only ever keep the first ~5 minutes.

  2. FRAME    Slide a window over the mono signal with a ~50 ms hop (so at most
              ~20 candidate notes per second before merging).

  3. PITCH    Per frame: short-time energy gates rests (adaptive threshold).
              Voiced frames get a fundamental-frequency estimate by
              autocorrelation over the lag range for ~150 Hz..2000 Hz (a sane
              band for a small buzzer). Frames whose best autocorrelation peak
              is weak (not clearly periodic) are also treated as rests.
              numpy is used for the autocorrelation if it imports, otherwise a
              pure-Python estimator runs, same result, just slower.

  4. QUANTIZE Snap each frequency to the nearest 12-TET semitone (A4 = 440 Hz),
              clamped to ~C3..C7.

  5. MERGE    Collapse consecutive frames that land on the same note (or are
              both rests) into one note. Enforce a minimum note length (~70 ms)
              by folding too-short notes into a neighbour.

  6. COMPRESS Force the result under `max_notes` and under a sane wall-clock
              budget (~90 s) by trimming silence first, then iteratively merging
              the shortest adjacent similar notes. The goal is a recognisable
              ringtone, not a faithful 5-minute transcription.

Public API (imported elsewhere, keep the signatures stable):
    audio_to_melody(data, filename="", max_notes=480) to list[(freq_hz, dur_ms)]
    melody_capabilities() to dict
"""
from __future__ import annotations

import io
import math
import os
import shutil
import struct
import subprocess
import tempfile
import wave

# audioop was removed from the stdlib in 3.13; it is present here on 3.14 only
# if the back-compat shim is installed. We use it when available (fast C
# stereo->mono / width / resample) and fall back to pure Python otherwise.
try:
    import audioop  # type: ignore
except Exception:  # pragma: no cover - audioop may be gone on newer Pythons
    try:
        import audioop_lts as audioop  # type: ignore
    except Exception:
        audioop = None  # type: ignore

# numpy is optional, only used to speed up the autocorrelation.
try:
    import numpy as _np  # type: ignore
except Exception:
    _np = None


# --------------------------------------------------------------------------- #
# Tunables. These are the knobs that shape "how it sounds", kept together so
# the behaviour is easy to reason about and adjust.
# --------------------------------------------------------------------------- #

TARGET_RATE = 8000          # Hz we resample everything to before analysis
MAX_SECONDS = 5 * 60        # only ever analyse the first 5 minutes of audio
HOP_MS = 50                 # frame hop to <=20 candidate notes/sec
FRAME_MS = 50               # analysis window length (== hop: contiguous frames)

# Pitch search band. A piezo buzzer is happiest in the low-kHz range; we look
# for fundamentals from ~150 Hz to ~2000 Hz and let octave-quantising place the
# rest sensibly.
F_MIN = 150.0
F_MAX = 2000.0

MIN_NOTE_MS = 70            # notes shorter than this get merged into a neighbour
MAX_WALL_MS = 90_000        # cap the whole melody to ~90 s of playback

# Voicing gates.
SILENCE_FACTOR = 0.12       # frame is a rest if its energy < this * adaptive ref
AUTOCORR_MIN = 0.30         # normalised autocorr peak below this so unvoiced/rest

# Emitted-value clamps (must match what the firmware will accept).
EMIT_F_MIN = 150
EMIT_F_MAX = 4000
EMIT_DUR_MIN = 40
EMIT_DUR_MAX = 2000

# Quantiser range: clamp notes to ~C3..C7 (MIDI 48..96).
MIDI_LO = 48
MIDI_HI = 96


# --------------------------------------------------------------------------- #
# Capabilities
# --------------------------------------------------------------------------- #

def _have_module(name: str) -> bool:
    """True if `name` can be imported, without keeping it loaded permanently."""
    import importlib.util
    try:
        return importlib.util.find_spec(name) is not None
    except Exception:
        return False


def melody_capabilities() -> dict:
    """Describe which decode paths are available, for the UI to surface.

    The server can use this to warn the operator up front if, say, they upload
    an MP3 on a machine with no ffmpeg and no pydub/audioread.
    """
    have_ffmpeg = shutil.which("ffmpeg") is not None
    have_pydub = _have_module("pydub")
    have_audioread = _have_module("audioread")
    return {
        "wav": True,                                   # always (stdlib)
        "mp3_ffmpeg": have_ffmpeg,
        "mp3_pydub": have_pydub,
        "mp3_audioread": have_audioread,
        "mp3": have_ffmpeg or have_pydub or have_audioread,
        "numpy": _np is not None,
        "audioop": audioop is not None,
    }


# --------------------------------------------------------------------------- #
# Format sniffing
# --------------------------------------------------------------------------- #

def _sniff_format(data: bytes, filename: str) -> str:
    """Return "wav", "mp3", or "unknown" from header bytes (then extension)."""
    head = data[:16]
    # RIFF....WAVE
    if len(head) >= 12 and head[0:4] == b"RIFF" and head[8:12] == b"WAVE":
        return "wav"
    # ID3v2-tagged MP3
    if head[0:3] == b"ID3":
        return "mp3"
    # Raw MPEG audio frame sync: 11 set bits (0xFF 0xEx). Covers MP3 without a
    # tag. We also accept 0xF2/0xF3/0xFA/0xFB which are common MPEG-1/2 L3 syncs.
    if len(head) >= 2 and head[0] == 0xFF and (head[1] & 0xE0) == 0xE0:
        return "mp3"

    # Fall back to the filename extension.
    ext = os.path.splitext(filename or "")[1].lower()
    if ext in (".wav", ".wave"):
        return "wav"
    if ext in (".mp3", ".mpeg", ".mpga", ".m4a", ".aac", ".ogg", ".flac"):
        # Anything not-WAV we route through the MP3 (ffmpeg) decoder, which
        # handles most of these too.
        return "mp3"
    return "unknown"


# --------------------------------------------------------------------------- #
# Decoding to (samples: list[int]/array, rate: int), mono, ~TARGET_RATE
# --------------------------------------------------------------------------- #

def _decode_wav_bytes(data: bytes) -> tuple[list[int], int]:
    """Decode a WAV byte string to mono 16-bit samples at TARGET_RATE.

    Uses only the stdlib. Handles 8/16/24/32-bit PCM widths and stereo->mono
    via audioop when present; otherwise a pure-Python path covers 8/16-bit.
    """
    try:
        wf = wave.open(io.BytesIO(data), "rb")
    except (wave.Error, EOFError, OSError) as exc:
        raise ValueError(f"Could not read WAV file: {exc}") from exc

    with wf:
        n_channels = wf.getnchannels()
        sampwidth = wf.getsampwidth()
        rate = wf.getframerate()
        n_frames = wf.getnframes()
        if rate <= 0 or n_channels <= 0:
            raise ValueError("WAV file has an invalid header (0 channels/rate).")

        # Only read up to MAX_SECONDS so a huge file can't blow up memory.
        max_frames = int(rate * MAX_SECONDS)
        to_read = min(n_frames if n_frames > 0 else max_frames, max_frames)
        raw = wf.readframes(to_read)

    if not raw:
        raise ValueError("WAV file contains no audio samples.")

    samples, rate = _pcm_to_mono16(raw, sampwidth, n_channels, rate)
    samples = _resample_to_target(samples, rate)
    return samples, TARGET_RATE


def _pcm_to_mono16(raw: bytes, sampwidth: int, n_channels: int,
                   rate: int) -> tuple[list[int], int]:
    """Convert raw interleaved PCM to a flat list of mono 16-bit ints."""
    if audioop is not None:
        try:
            if sampwidth != 2:
                raw = audioop.lin2lin(raw, sampwidth, 2)
                sampwidth = 2
            if n_channels > 1:
                raw = audioop.tomono(raw, 2, 0.5, 0.5) if n_channels == 2 \
                    else _mix_to_mono_py(raw, 2, n_channels)
            return list(struct.unpack("<%dh" % (len(raw) // 2), raw)), rate
        except Exception:
            pass  # fall through to the pure-Python path

    # Pure-Python fallback: supports 8- and 16-bit PCM (the common cases). For
    # exotic widths without audioop we give a clear error rather than guessing.
    if sampwidth == 1:
        # 8-bit PCM is unsigned, centred at 128.
        ints = [(b - 128) << 8 for b in raw]
    elif sampwidth == 2:
        ints = list(struct.unpack("<%dh" % (len(raw) // 2), raw))
    else:
        raise ValueError(
            "This WAV uses %d-bit samples; install the 'audioop-lts' package "
            "or upload 8/16-bit PCM." % (sampwidth * 8)
        )

    if n_channels > 1:
        ints = _downmix_channels(ints, n_channels)
    return ints, rate


def _mix_to_mono_py(raw: bytes, width: int, n_channels: int) -> bytes:
    """Average >2 channels down to mono (16-bit) without audioop.tomono."""
    ints = list(struct.unpack("<%dh" % (len(raw) // 2), raw))
    mono = _downmix_channels(ints, n_channels)
    return struct.pack("<%dh" % len(mono), *mono)


def _downmix_channels(ints: list[int], n_channels: int) -> list[int]:
    """Average every group of `n_channels` interleaved samples into one."""
    if n_channels <= 1:
        return ints
    n = len(ints) // n_channels
    out = [0] * n
    for i in range(n):
        base = i * n_channels
        out[i] = sum(ints[base:base + n_channels]) // n_channels
    return out


def _resample_to_target(samples: list[int], rate: int) -> list[int]:
    """Resample a mono 16-bit list to TARGET_RATE.

    Prefers audioop.ratecv (good quality); otherwise does simple linear
    interpolation, which is plenty for pitch detection.
    """
    if rate == TARGET_RATE or not samples:
        return samples

    if audioop is not None:
        try:
            raw = struct.pack("<%dh" % len(samples), *samples)
            converted, _ = audioop.ratecv(raw, 2, 1, rate, TARGET_RATE, None)
            return list(struct.unpack("<%dh" % (len(converted) // 2), converted))
        except Exception:
            pass

    # Linear-interpolation resample.
    ratio = TARGET_RATE / float(rate)
    n_out = int(len(samples) * ratio)
    out = [0] * n_out
    for i in range(n_out):
        src = i / ratio
        i0 = int(src)
        i1 = min(i0 + 1, len(samples) - 1)
        frac = src - i0
        out[i] = int(samples[i0] * (1.0 - frac) + samples[i1] * frac)
    return out


def _decode_mp3_bytes(data: bytes, filename: str) -> tuple[list[int], int]:
    """Decode MP3 (or other compressed audio) to mono 16-bit at TARGET_RATE.

    Tries, in order: ffmpeg (subprocess), pydub, audioread. Raises a clear
    ValueError if none are usable.
    """
    # (a) ffmpeg: decode straight to the format we want and read it back as WAV.
    if shutil.which("ffmpeg"):
        wav_bytes = _ffmpeg_decode_to_wav(data)
        if wav_bytes:
            return _decode_wav_bytes(wav_bytes)

    # (b) pydub (which itself usually needs ffmpeg/avconv, but may be set up).
    pydub_result = _pydub_decode(data, filename)
    if pydub_result is not None:
        return pydub_result

    # (c) audioread (uses whatever backend the OS provides).
    audioread_result = _audioread_decode(data, filename)
    if audioread_result is not None:
        return audioread_result

    raise ValueError(
        "MP3 decoding requires ffmpeg (or pydub/audioread). "
        "Install ffmpeg or upload a WAV file."
    )


def _ffmpeg_decode_to_wav(data: bytes) -> bytes | None:
    """Run ffmpeg to produce mono 16-bit PCM WAV at TARGET_RATE.

    Input is fed via a temp file (robust on Windows where stdin piping of
    large blobs can be flaky); output is read from stdout. Bounded by
    MAX_SECONDS and a wall-clock timeout so it can never hang the server.
    """
    tmp_path = None
    try:
        fd, tmp_path = tempfile.mkstemp(suffix=".mp3")
        with os.fdopen(fd, "wb") as f:
            f.write(data)

        cmd = [
            "ffmpeg",
            "-v", "error",          # quiet; errors only
            "-nostdin",
            "-i", tmp_path,
            "-t", str(MAX_SECONDS),  # cap duration
            "-ac", "1",             # mono
            "-ar", str(TARGET_RATE),  # target rate
            "-f", "wav",            # WAV container
            "-acodec", "pcm_s16le",  # 16-bit little-endian PCM
            "pipe:1",               # write to stdout
        ]
        proc = subprocess.run(
            cmd,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            timeout=120,            # hard ceiling, never hang
            check=False,
        )
        if proc.returncode != 0 or not proc.stdout:
            msg = proc.stderr.decode("utf-8", "replace").strip()[:300]
            raise ValueError("ffmpeg could not decode the audio: %s" % (msg or "unknown error"))
        return proc.stdout
    except subprocess.TimeoutExpired as exc:
        raise ValueError("Audio decoding timed out (file too long/complex).") from exc
    finally:
        if tmp_path:
            try:
                os.unlink(tmp_path)
            except OSError:
                pass


def _pydub_decode(data: bytes, filename: str) -> tuple[list[int], int] | None:
    """Decode via pydub if it imports; return None if unavailable."""
    try:
        from pydub import AudioSegment  # type: ignore
    except Exception:
        return None
    try:
        ext = os.path.splitext(filename or "")[1].lstrip(".").lower() or "mp3"
        seg = AudioSegment.from_file(io.BytesIO(data), format=ext)
        seg = seg[: MAX_SECONDS * 1000]          # trim to 5 minutes (ms)
        seg = seg.set_channels(1).set_frame_rate(TARGET_RATE).set_sample_width(2)
        samples = list(struct.unpack("<%dh" % (len(seg.raw_data) // 2), seg.raw_data))
        if not samples:
            raise ValueError("Decoded audio was empty.")
        return samples, TARGET_RATE
    except ValueError:
        raise
    except Exception as exc:
        raise ValueError("pydub could not decode the audio: %s" % exc) from exc


def _audioread_decode(data: bytes, filename: str) -> tuple[list[int], int] | None:
    """Decode via audioread if it imports; return None if unavailable."""
    try:
        import audioread  # type: ignore
    except Exception:
        return None

    tmp_path = None
    try:
        ext = os.path.splitext(filename or "")[1] or ".mp3"
        fd, tmp_path = tempfile.mkstemp(suffix=ext)
        with os.fdopen(fd, "wb") as f:
            f.write(data)

        pcm = bytearray()
        with audioread.audio_open(tmp_path) as src:
            in_rate = src.samplerate
            in_ch = src.channels
            limit_bytes = int(in_rate * in_ch * 2 * MAX_SECONDS)
            for buf in src:
                pcm.extend(buf)
                if len(pcm) >= limit_bytes:
                    break
        if not pcm:
            raise ValueError("Decoded audio was empty.")
        ints = list(struct.unpack("<%dh" % (len(pcm) // 2), bytes(pcm)))
        if in_ch > 1:
            ints = _downmix_channels(ints, in_ch)
        ints = _resample_to_target(ints, in_rate)
        return ints, TARGET_RATE
    except ValueError:
        raise
    except Exception as exc:
        raise ValueError("audioread could not decode the audio: %s" % exc) from exc
    finally:
        if tmp_path:
            try:
                os.unlink(tmp_path)
            except OSError:
                pass


def _decode(data: bytes, filename: str) -> tuple[list[int], int]:
    """Top-level decode: sniff format and dispatch. Returns (samples, rate)."""
    if not data:
        raise ValueError("No audio data was provided.")

    fmt = _sniff_format(data, filename)
    if fmt == "wav":
        return _decode_wav_bytes(data)
    if fmt == "mp3":
        return _decode_mp3_bytes(data, filename)

    # Unknown: try WAV first (cheap, stdlib), then the MP3/ffmpeg path.
    try:
        return _decode_wav_bytes(data)
    except ValueError:
        return _decode_mp3_bytes(data, filename)


# --------------------------------------------------------------------------- #
# Pitch detection (autocorrelation, monophonic)
# --------------------------------------------------------------------------- #

def _autocorr_pitch(frame: list[int], rate: int) -> tuple[float, float]:
    """Estimate (frequency_Hz, normalised_peak) for one frame.

    Returns (0.0, 0.0) if no acceptable periodicity is found. The normalised
    peak is autocorr(lag)/autocorr(0) at the chosen lag, a confidence in
    [0, 1] used to reject unvoiced frames.
    """
    n = len(frame)
    if n < 8:
        return 0.0, 0.0

    lag_min = max(2, int(rate / F_MAX))
    lag_max = min(n - 1, int(rate / F_MIN))
    if lag_max <= lag_min:
        return 0.0, 0.0

    if _np is not None:
        return _autocorr_pitch_np(frame, rate, lag_min, lag_max)
    return _autocorr_pitch_py(frame, rate, lag_min, lag_max)


def _autocorr_pitch_np(frame, rate, lag_min, lag_max):
    """numpy autocorrelation via FFT, O(n log n), used when numpy is present."""
    x = _np.asarray(frame, dtype=_np.float64)
    x = x - x.mean()
    energy0 = float(_np.dot(x, x))
    if energy0 <= 1e-9:
        return 0.0, 0.0

    # Full autocorrelation through the FFT (zero-padded to avoid wraparound).
    n = len(x)
    size = 1
    while size < 2 * n:
        size <<= 1
    spec = _np.fft.rfft(x, size)
    acf = _np.fft.irfft(spec * _np.conjugate(spec), size)[:n]

    seg = acf[lag_min:lag_max + 1]
    if seg.size == 0:
        return 0.0, 0.0
    k = int(_np.argmax(seg)) + lag_min
    peak = float(acf[k])
    norm = peak / energy0
    if norm < AUTOCORR_MIN:
        return 0.0, 0.0

    lag = _parabolic_refine(acf[k - 1], acf[k], acf[k + 1], k) if 0 < k < n - 1 else float(k)
    if lag <= 0:
        return 0.0, 0.0
    return rate / lag, norm


def _autocorr_pitch_py(frame, rate, lag_min, lag_max):
    """Pure-Python autocorrelation, correct, just slower than the numpy path."""
    n = len(frame)
    mean = sum(frame) / n
    x = [s - mean for s in frame]

    energy0 = 0.0
    for v in x:
        energy0 += v * v
    if energy0 <= 1e-9:
        return 0.0, 0.0

    best_lag = 0
    best_val = float("-inf")
    # Track neighbours of the best lag for sub-sample parabolic refinement.
    prev_at_best = next_at_best = 0.0
    acf_prev = None
    for lag in range(lag_min, lag_max + 1):
        s = 0.0
        for i in range(n - lag):
            s += x[i] * x[i + lag]
        if s > best_val:
            best_val = s
            best_lag = lag
            prev_at_best = acf_prev if acf_prev is not None else s
            next_at_best = s  # provisional; fixed up below
        if lag == best_lag + 1:
            next_at_best = s
        acf_prev = s

    norm = best_val / energy0
    if best_lag == 0 or norm < AUTOCORR_MIN:
        return 0.0, 0.0

    lag = _parabolic_refine(prev_at_best, best_val, next_at_best, best_lag)
    if lag <= 0:
        lag = float(best_lag)
    return rate / lag, norm


def _parabolic_refine(y_prev: float, y_mid: float, y_next: float,
                      k: int) -> float:
    """Sub-sample peak location via 3-point parabolic interpolation."""
    denom = (y_prev - 2.0 * y_mid + y_next)
    if abs(denom) < 1e-12:
        return float(k)
    delta = 0.5 * (y_prev - y_next) / denom
    # Guard against an interpolation that runs away from the sampled peak.
    if delta < -1.0 or delta > 1.0:
        return float(k)
    return k + delta


# --------------------------------------------------------------------------- #
# Quantisation: frequency to 12-TET semitone to frequency
# --------------------------------------------------------------------------- #

def _freq_to_midi(freq: float) -> int:
    """Nearest equal-tempered MIDI note number for a frequency (A4=440=69)."""
    return int(round(69 + 12 * math.log2(freq / 440.0)))


def _midi_to_freq(midi: int) -> float:
    return 440.0 * (2.0 ** ((midi - 69) / 12.0))


def _quantize_freq(freq: float) -> int:
    """Snap a frequency to the nearest semitone in C3..C7 and return its Hz."""
    if freq <= 0:
        return 0
    midi = _freq_to_midi(freq)
    midi = max(MIDI_LO, min(MIDI_HI, midi))
    return int(round(_midi_to_freq(midi)))


# --------------------------------------------------------------------------- #
# Framing + per-frame analysis to raw (freq, dur_ms) frames
# --------------------------------------------------------------------------- #

def _frame_energy(frame: list[int]) -> float:
    """Mean-square energy of a frame (cheap, no sqrt needed for thresholding)."""
    if not frame:
        return 0.0
    if _np is not None:
        a = _np.asarray(frame, dtype=_np.float64)
        return float(_np.dot(a, a) / len(a))
    s = 0.0
    for v in frame:
        s += v * v
    return s / len(frame)


def _analyze_frames(samples: list[int], rate: int) -> list[tuple[int, int]]:
    """Slide over the signal and emit one (quantised_freq, hop_ms) per frame.

    Rests are emitted as freq 0. The energy gate is adaptive: a frame counts as
    silence if its energy is below SILENCE_FACTOR times a running reference of
    the louder frames (so quiet recordings still produce notes, and noisy ones
    don't turn every gap into a note).
    """
    hop = max(1, int(rate * HOP_MS / 1000))
    win = max(hop, int(rate * FRAME_MS / 1000))
    n = len(samples)
    if n < win:
        return []

    # First pass: energies, to set an adaptive silence threshold.
    energies: list[float] = []
    for start in range(0, n - win + 1, hop):
        energies.append(_frame_energy(samples[start:start + win]))
    if not energies:
        return []

    # Reference = a high percentile of frame energy (robust to a few loud
    # transients). Anything well below it is treated as silence.
    ordered = sorted(energies)
    ref = ordered[int(0.90 * (len(ordered) - 1))]
    silence_thresh = ref * SILENCE_FACTOR

    hop_ms = int(round(hop * 1000 / rate))
    frames: list[tuple[int, int]] = []
    for idx, start in enumerate(range(0, n - win + 1, hop)):
        if energies[idx] < silence_thresh or energies[idx] <= 1e-6:
            frames.append((0, hop_ms))           # rest
            continue
        frame = samples[start:start + win]
        freq, conf = _autocorr_pitch(frame, rate)
        if freq <= 0 or conf < AUTOCORR_MIN:
            frames.append((0, hop_ms))           # unvoiced to rest
        else:
            frames.append((_quantize_freq(freq), hop_ms))
    return frames


# --------------------------------------------------------------------------- #
# Merge + minimum-duration enforcement
# --------------------------------------------------------------------------- #

def _merge_runs(frames: list[tuple[int, int]]) -> list[tuple[int, int]]:
    """Collapse consecutive equal-frequency frames into single notes."""
    if not frames:
        return []
    out: list[tuple[int, int]] = []
    cur_f, cur_d = frames[0]
    for f, d in frames[1:]:
        if f == cur_f:
            cur_d += d
        else:
            out.append((cur_f, cur_d))
            cur_f, cur_d = f, d
    out.append((cur_f, cur_d))
    return out


def _enforce_min_duration(notes: list[tuple[int, int]]) -> list[tuple[int, int]]:
    """Fold notes shorter than MIN_NOTE_MS into an adjacent note, then re-merge.

    A too-short note is absorbed by whichever neighbour it more resembles: a
    short rest is dropped (its time given to a neighbour); a short pitched note
    is given to the longer neighbour, adopting that neighbour's pitch.
    """
    if not notes:
        return []

    changed = True
    while changed and len(notes) > 1:
        changed = False
        for i in range(len(notes)):
            f, d = notes[i]
            if d >= MIN_NOTE_MS:
                continue
            # Pick the neighbour to merge into: prefer the longer one.
            left = notes[i - 1] if i > 0 else None
            right = notes[i + 1] if i + 1 < len(notes) else None
            if left is None and right is None:
                break
            if left is None:
                target = i + 1
            elif right is None:
                target = i - 1
            else:
                target = i - 1 if left[1] >= right[1] else i + 1

            tf, td = notes[target]
            notes[target] = (tf, td + d)          # neighbour keeps its pitch
            del notes[i]
            changed = True
            break

    return _merge_runs(notes)


# --------------------------------------------------------------------------- #
# Compression: fit under max_notes and the wall-clock budget
# --------------------------------------------------------------------------- #

def _total_ms(notes: list[tuple[int, int]]) -> int:
    return sum(d for _, d in notes)


def _trim_to_walltime(notes: list[tuple[int, int]],
                      budget_ms: int) -> list[tuple[int, int]]:
    """Bring total playback under `budget_ms`, dropping silence first.

    Leading/trailing rests go first, then we keep a prefix of the melody (a
    ringtone is the *start* of the song, so trimming the tail is natural). If
    the remaining pitched material still overflows we proportionally scale
    every note's duration down to fit.
    """
    # Strip leading/trailing rests outright.
    while notes and notes[0][0] == 0:
        notes.pop(0)
    while notes and notes[-1][0] == 0:
        notes.pop()
    if not notes:
        return []

    if _total_ms(notes) <= budget_ms:
        return notes

    # Keep a prefix up to the budget.
    kept: list[tuple[int, int]] = []
    acc = 0
    for f, d in notes:
        if acc + d > budget_ms:
            remain = budget_ms - acc
            if remain >= EMIT_DUR_MIN:
                kept.append((f, remain))
            break
        kept.append((f, d))
        acc += d

    if not kept:
        return []

    # If still over (e.g. a single very long note), scale durations down.
    total = _total_ms(kept)
    if total > budget_ms:
        scale = budget_ms / total
        kept = [(f, max(EMIT_DUR_MIN, int(d * scale))) for f, d in kept]
    return kept


def _note_distance(a: tuple[int, int], b: tuple[int, int]) -> float:
    """Similarity cost between two notes for merge ordering (lower = closer).

    Two rests are identical. A rest vs a pitched note is far apart. Two pitched
    notes are close if their pitches are within a few semitones.
    """
    fa, fb = a[0], b[0]
    if fa == 0 and fb == 0:
        return 0.0
    if fa == 0 or fb == 0:
        return 1e6
    return abs(_freq_to_midi(fa) - _freq_to_midi(fb))


def _compress_to_budget(notes: list[tuple[int, int]],
                        max_notes: int) -> list[tuple[int, int]]:
    """Iteratively merge the cheapest adjacent pair until <= max_notes.

    "Cheapest" = the adjacent pair with the smallest combined cost of (pitch
    distance) and (duration of the shorter note). This drops short ornaments
    and tiny rests first while preserving the melodic contour. The surviving
    note keeps the pitch of whichever member was longer.
    """
    if max_notes < 1:
        max_notes = 1
    notes = list(notes)

    while len(notes) > max_notes:
        # Find the adjacent pair whose merge costs the least.
        best_i = 0
        best_cost = float("inf")
        for i in range(len(notes) - 1):
            a, b = notes[i], notes[i + 1]
            shorter = min(a[1], b[1])
            cost = _note_distance(a, b) * 10.0 + shorter
            if cost < best_cost:
                best_cost = cost
                best_i = i

        a, b = notes[best_i], notes[best_i + 1]
        keep_f = a[0] if a[1] >= b[1] else b[0]   # longer note's pitch wins
        notes[best_i] = (keep_f, a[1] + b[1])
        del notes[best_i + 1]

    return notes


# --------------------------------------------------------------------------- #
# Final clamping
# --------------------------------------------------------------------------- #

def _clamp_emit(notes: list[tuple[int, int]]) -> list[tuple[int, int]]:
    """Clamp every (freq, dur) into the firmware's accepted ranges, as ints."""
    out: list[tuple[int, int]] = []
    for f, d in notes:
        if f <= 0:
            ef = 0                                # rest
        else:
            ef = int(max(EMIT_F_MIN, min(EMIT_F_MAX, round(f))))
        ed = int(max(EMIT_DUR_MIN, min(EMIT_DUR_MAX, round(d))))
        out.append((ef, ed))
    return out


# --------------------------------------------------------------------------- #
# Public entry point
# --------------------------------------------------------------------------- #

def audio_to_melody(data: bytes, filename: str = "",
                    max_notes: int = 480) -> list[tuple[int, int]]:
    """Convert an audio clip to a small monophonic piezo melody.

    Args:
        data:      raw bytes of the uploaded file (WAV or MP3/compressed).
        filename:  original name, used only as a format hint.
        max_notes: hard cap on the number of emitted notes.

    Returns:
        A list of (freq_hz, dur_ms) int tuples. freq_hz == 0 is a rest.

    Raises:
        ValueError: with a human-readable message if the audio cannot be
                    decoded or contains no usable signal.
    """
    if not isinstance(data, (bytes, bytearray)):
        raise ValueError("Audio data must be bytes.")
    if max_notes < 1:
        max_notes = 1

    # 1) Decode to mono ~8 kHz samples (raises ValueError on failure).
    samples, rate = _decode(bytes(data), filename)
    if not samples:
        raise ValueError("The audio file decoded to an empty signal.")

    # 2-4) Frame to pitch to quantise.
    frames = _analyze_frames(samples, rate)
    if not frames:
        raise ValueError("The audio was too short to extract any notes.")

    # 5) Merge same-pitch runs and enforce the minimum note length.
    notes = _merge_runs(frames)
    notes = _enforce_min_duration(notes)

    # If detection found nothing but silence, say so rather than emit nothing.
    if not any(f > 0 for f, _ in notes):
        raise ValueError(
            "No clear pitched melody was detected in the audio "
            "(it may be too noisy, percussive, or quiet)."
        )

    # 6) Compress to the time budget, then to the note-count budget.
    notes = _trim_to_walltime(notes, MAX_WALL_MS)
    notes = _enforce_min_duration(notes)
    notes = _compress_to_budget(notes, max_notes)

    # Final safety clamps and integer rounding.
    notes = _clamp_emit(notes)

    # Strip any rests that ended up at the very edges after clamping/merging.
    while notes and notes[0][0] == 0:
        notes.pop(0)
    while notes and notes[-1][0] == 0:
        notes.pop()

    if not notes:
        raise ValueError("No playable notes remained after processing.")
    return notes


# --------------------------------------------------------------------------- #
# Smoke test / CLI
# --------------------------------------------------------------------------- #

def _format_notes(notes: list[tuple[int, int]], limit: int = 20) -> str:
    shown = notes[:limit]
    parts = ["(%d Hz, %d ms)" % (f, d) for f, d in shown]
    tail = "" if len(notes) <= limit else "  ... (+%d more)" % (len(notes) - limit)
    return ", ".join(parts) + tail


if __name__ == "__main__":
    import sys

    print("capabilities:", melody_capabilities())

    if len(sys.argv) < 2:
        print("usage: python melody.py <audio-file>")
        sys.exit(0)

    path = sys.argv[1]
    try:
        with open(path, "rb") as fh:
            blob = fh.read()
    except OSError as exc:
        print("could not read file:", exc)
        sys.exit(1)

    try:
        melody = audio_to_melody(blob, filename=os.path.basename(path))
    except ValueError as exc:
        print("error:", exc)
        sys.exit(1)

    total_ms = sum(d for _, d in melody)
    print("notes:", len(melody), "  total: %.2f s" % (total_ms / 1000.0))
    print("first 20:", _format_notes(melody))
