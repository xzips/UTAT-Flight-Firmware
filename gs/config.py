"""Persistent ground-station configuration.

This holds everything the operator *sets up* and that must survive a server
restart or a browser reload:

  - actuator definitions  (name, type, named positions + pulse widths, nominals)
  - sensor names + calibrations (linear mA to physical unit)
  - the IMC binding         (which EPB the igniter/motor-controller is wired to)
  - the two lock flags      (config locked, actuators locked)
  - the active log mode      ("data" or "verbose")

It deliberately does NOT hold anything that reflects the live state of the
hardware, actuator positions, load-switch on/off, IMC armed/not, what is
online. That truth is always re-read from the boards (their periodic state
echoes), never assumed from a saved default. See server.py.

Storage is a single JSON file (gs/config.json, gitignored). Every mutation is
flushed immediately with an atomic replace so a crash never loses a setting.
The structure is permissive: the UI owns the rich shape of each actuator /
sensor entry and round-trips it verbatim; the server only reaches in for the
handful of fields it needs (calibration coefficients, the IMC binding, the
locks, the log mode).
"""
from __future__ import annotations

import json
import os
import tempfile
from pathlib import Path
from threading import Lock
from typing import Any


# A board+channel is addressed as ("EPB:0", "1"), board key, channel index as
# a string (JSON object keys are strings).

DEFAULTS: dict[str, Any] = {
    "version": 1,
    "log_mode": "data",                 # "data" (compact, default) | "verbose"
    "locks": {"config": True, "actuators": True},
    "imc": {
        "enabled": True,
        "epb_board_id": 0,              # which EPB is wired to the IMC
        "pulse_ms": 250,               # arm/disarm momentary pulse length (0 = latch)
    },
    # actuators["EPB:0"]["1"] = {short, long, type, positions[], nominal_pos, nominal_power}
    "actuators": {},
    # sensors["EPB:0"]["0"]  = {short, long, cal:{enabled,type,unit,a,b,points[]}}
    "sensors": {},
}


def _deep_merge(base: dict, over: dict) -> dict:
    """Recursively merge `over` onto a copy of `base` (dicts merge, others replace)."""
    out = dict(base)
    for k, v in over.items():
        if isinstance(v, dict) and isinstance(out.get(k), dict):
            out[k] = _deep_merge(out[k], v)
        else:
            out[k] = v
    return out


def _coerce_float(v: Any, default: float) -> float:
    try:
        return float(v)
    except (TypeError, ValueError):
        return default


class StationConfig:
    def __init__(self, path: str | os.PathLike):
        self._path = Path(path)
        self._lock = Lock()
        self._data: dict[str, Any] = json.loads(json.dumps(DEFAULTS))  # deep copy
        self._load()

    # ---- persistence ----------------------------------------------------

    def _load(self) -> None:
        if not self._path.exists():
            self._save_locked()
            return
        try:
            on_disk = json.loads(self._path.read_text(encoding="utf-8"))
            if isinstance(on_disk, dict):
                # Merge so newly-added default keys appear for old config files.
                self._data = _deep_merge(self._data, on_disk)
        except (json.JSONDecodeError, OSError):
            # Corrupt or unreadable: keep defaults, back the bad file up once.
            try:
                self._path.replace(self._path.with_suffix(".bad"))
            except OSError:
                pass
            self._save_locked()

    def _save_locked(self) -> None:
        """Atomic write. Caller must hold self._lock."""
        self._path.parent.mkdir(parents=True, exist_ok=True)
        fd, tmp = tempfile.mkstemp(dir=str(self._path.parent), suffix=".tmp")
        try:
            with os.fdopen(fd, "w", encoding="utf-8") as f:
                json.dump(self._data, f, indent=2, sort_keys=True)
                f.flush()
                os.fsync(f.fileno())
            os.replace(tmp, self._path)
        except OSError:
            try:
                os.unlink(tmp)
            except OSError:
                pass

    def save(self) -> None:
        with self._lock:
            self._save_locked()

    @property
    def path(self) -> str:
        return str(self._path)

    # ---- whole-config access -------------------------------------------

    def public_dict(self) -> dict:
        """A JSON-serialisable snapshot for the UI."""
        with self._lock:
            return json.loads(json.dumps(self._data))

    # ---- typed accessors the server relies on --------------------------

    @property
    def log_mode(self) -> str:
        with self._lock:
            return self._data.get("log_mode", "data")

    def set_log_mode(self, mode: str) -> None:
        mode = "verbose" if mode == "verbose" else "data"
        with self._lock:
            self._data["log_mode"] = mode
            self._save_locked()

    @property
    def locks(self) -> dict:
        with self._lock:
            return dict(self._data.get("locks", {}))

    def actuators_locked(self) -> bool:
        with self._lock:
            return bool(self._data.get("locks", {}).get("actuators", True))

    def config_locked(self) -> bool:
        with self._lock:
            return bool(self._data.get("locks", {}).get("config", True))

    def set_lock(self, which: str, value: bool) -> None:
        if which not in ("config", "actuators"):
            return
        with self._lock:
            self._data.setdefault("locks", {})[which] = bool(value)
            self._save_locked()

    @property
    def imc(self) -> dict:
        with self._lock:
            return dict(self._data.get("imc", DEFAULTS["imc"]))

    def imc_board_id(self) -> int:
        with self._lock:
            try:
                return int(self._data.get("imc", {}).get("epb_board_id", 0))
            except (TypeError, ValueError):
                return 0

    def imc_pulse_ms(self) -> int:
        with self._lock:
            try:
                return max(0, int(self._data.get("imc", {}).get("pulse_ms", 250)))
            except (TypeError, ValueError):
                return 250

    def imc_enabled(self) -> bool:
        with self._lock:
            return bool(self._data.get("imc", {}).get("enabled", True))

    def set_imc(self, patch: dict) -> None:
        with self._lock:
            imc = self._data.setdefault("imc", {})
            if "enabled" in patch:
                imc["enabled"] = bool(patch["enabled"])
            if "epb_board_id" in patch:
                try:
                    imc["epb_board_id"] = max(0, min(7, int(patch["epb_board_id"])))
                except (TypeError, ValueError):
                    pass
            if "pulse_ms" in patch:
                try:
                    imc["pulse_ms"] = max(0, min(60000, int(patch["pulse_ms"])))
                except (TypeError, ValueError):
                    pass
            self._save_locked()

    # ---- actuator config -----------------------------------------------

    def set_actuator(self, board_key: str, channel: int, cfg: dict) -> None:
        """Replace the stored config for one actuator channel with `cfg`."""
        with self._lock:
            acts = self._data.setdefault("actuators", {})
            chans = acts.setdefault(board_key, {})
            chans[str(int(channel))] = cfg
            self._save_locked()

    def actuator(self, board_key: str, channel: int) -> dict | None:
        return self._data.get("actuators", {}).get(board_key, {}).get(str(int(channel)))

    # ---- sensor config + calibration -----------------------------------

    def set_sensor(self, board_key: str, channel: int, cfg: dict) -> None:
        """Replace the stored config for one sensor channel with `cfg`."""
        with self._lock:
            sens = self._data.setdefault("sensors", {})
            chans = sens.setdefault(board_key, {})
            chans[str(int(channel))] = cfg
            self._save_locked()

    def sensor(self, board_key: str, channel: int) -> dict | None:
        return self._data.get("sensors", {}).get(board_key, {}).get(str(int(channel)))

    def sensor_cal(self, board_key: str, channel: int) -> dict | None:
        """Return {enabled, unit, a, b} for the channel, or None if no usable cal.

        Linear model: physical = a + b * mA.
        """
        s = self.sensor(board_key, channel)
        if not s:
            return None
        cal = s.get("cal")
        if not isinstance(cal, dict) or not cal.get("enabled"):
            return None
        return {
            "enabled": True,
            "unit": str(cal.get("unit", "")),
            "a": _coerce_float(cal.get("a"), 0.0),
            "b": _coerce_float(cal.get("b"), 1.0),
        }
