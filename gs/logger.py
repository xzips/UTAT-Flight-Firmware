"""Append-only NDJSON logger with periodic fsync, size rotation and retention.

Each line is one JSON object with at least a "t" field (host wall-clock
timestamp in seconds since epoch, millisecond precision) and a "kind" field
that names the rest of the record.

Durability vs throughput: the file is opened unbuffered append-binary, so every
write() lands in the OS page cache immediately (survives the GS process
crashing). We additionally os.fsync() to force data onto physical disk, but at
most once every FSYNC_INTERVAL_S rather than per record, a per-record fsync at
1 kHz x several boards issues hundreds of blocking syncs/second and stalls the
asyncio loop. A ~1 s cadence bounds worst-case loss on a hard power-pull to about
a second while keeping the hot path non-blocking.

Two things keep the log from growing without bound (the reason this rewrite
exists, the old logger ran into the gigabytes):

  * Size rotation. When the current file passes `max_bytes`, it is closed and a
    fresh one is opened automatically. The operator can still rotate on demand
    (rotate()) to mark a clean slate at the top of a test.
  * Retention. After each rotation, files older than `keep_hours` (and any beyond
    `keep_files`, if set) are deleted, so the directory self-limits to roughly the
    last day of capture by default.

WHAT goes into the log is decided by the server, not here, see server.py and
its "data" (compact, default) vs "verbose" (full frame envelopes) modes.
"""
from __future__ import annotations

import json
import os
import time
from pathlib import Path
from threading import Lock
from typing import Any


def _ts_filename() -> str:
    return time.strftime("rt-%Y%m%d-%H%M%S.ndjson", time.localtime())


# Force data to physical disk at most this often (seconds).
FSYNC_INTERVAL_S = 1.0

# Defaults sized so a day of compact capture fits comfortably and no single file
# grows unwieldy. Overridable from the server CLI.
DEFAULT_MAX_BYTES = 256 * 1024 * 1024     # rotate at 256 MB
DEFAULT_KEEP_HOURS = 24.0                  # delete files older than ~a day
DEFAULT_KEEP_FILES = 0                     # 0 = no count cap (time cap only)


class EventLog:
    def __init__(self, log_dir: str | os.PathLike = "logs",
                 max_bytes: int = DEFAULT_MAX_BYTES,
                 keep_hours: float = DEFAULT_KEEP_HOURS,
                 keep_files: int = DEFAULT_KEEP_FILES):
        self._dir = Path(log_dir).resolve()
        self._dir.mkdir(parents=True, exist_ok=True)
        self._lock = Lock()
        self._max_bytes = int(max_bytes) if max_bytes else 0
        self._keep_hours = float(keep_hours) if keep_hours else 0.0
        self._keep_files = int(keep_files) if keep_files else 0
        self._path: Path = self._dir / _ts_filename()
        self._fh = open(self._path, "ab", buffering=0)
        self._bytes = self._fh.tell()
        self._records = 0
        self._last_fsync = time.monotonic()
        self._prune_locked()

    @property
    def path(self) -> str:
        return str(self._path)

    @property
    def dir(self) -> str:
        return str(self._dir)

    @property
    def bytes(self) -> int:
        return self._bytes

    @property
    def records(self) -> int:
        return self._records

    def write(self, kind: str, payload: dict[str, Any]) -> None:
        record = {"t": round(time.time(), 3), "kind": kind, **payload}
        line = (json.dumps(record, separators=(",", ":"), ensure_ascii=True) + "\n").encode("utf-8")
        with self._lock:
            self._fh.write(line)
            now = time.monotonic()
            if now - self._last_fsync >= FSYNC_INTERVAL_S:
                try:
                    os.fsync(self._fh.fileno())
                except OSError:
                    pass
                self._last_fsync = now
            self._bytes += len(line)
            self._records += 1
            if self._max_bytes and self._bytes >= self._max_bytes:
                self._rotate_locked()

    def _rotate_locked(self) -> str:
        try:
            self._fh.flush()
            os.fsync(self._fh.fileno())
        except Exception:
            pass
        try:
            self._fh.close()
        except Exception:
            pass
        self._path = self._dir / _ts_filename()
        self._fh = open(self._path, "ab", buffering=0)
        self._bytes = self._fh.tell()
        self._records = 0
        self._last_fsync = time.monotonic()
        self._prune_locked()
        return str(self._path)

    def rotate(self) -> str:
        """Close the current file and open a fresh one. Returns the new path."""
        with self._lock:
            return self._rotate_locked()

    def _prune_locked(self) -> None:
        """Delete old log files past the retention policy. Never the current one."""
        if not self._keep_hours and not self._keep_files:
            return
        try:
            files = sorted(self._dir.glob("rt-*.ndjson"), key=lambda p: p.stat().st_mtime)
        except OSError:
            return
        now = time.time()
        # newest-first so an optional count cap keeps the most recent N.
        ordered = list(reversed(files))
        for idx, p in enumerate(ordered):
            if p == self._path:
                continue
            too_old = False
            if self._keep_hours:
                try:
                    too_old = (now - p.stat().st_mtime) > self._keep_hours * 3600.0
                except OSError:
                    too_old = False
            too_many = bool(self._keep_files) and idx >= self._keep_files
            if too_old or too_many:
                try:
                    p.unlink()
                except OSError:
                    pass

    def close(self) -> None:
        with self._lock:
            try:
                self._fh.flush()
                os.fsync(self._fh.fileno())
            except Exception:
                pass
            try:
                self._fh.close()
            except Exception:
                pass
