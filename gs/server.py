"""Gigafloss EGSE Controller server.

Bridges the RS-422 link to the FMC (or a synthetic mock source if no port is
connected) onto a local web UI. One process, one port.

Responsibilities:
  - Open the serial port and run the framing decoder.
  - Decode every received frame, update an in-memory *state* model (live truth
    read back from the boards), append a record to the on-disk log, and
    broadcast a compact JSON envelope to every connected WebSocket client.
  - Hold the persistent *config* (StationConfig): actuator/sensor definitions,
    calibrations, the IMC binding, the lock flags and the log mode. Config is
    saved to disk and survives restarts; state is never persisted, it is
    always re-read from the boards.
  - Accept commands from the UI (set PWM, set load switch, arm/disarm the IMC,
    edit config, toggle locks, ...) and frame the hardware ones onto the link.
  - Periodically broadcast a status snapshot (state + config + link counters) so
    a freshly-(re)connected browser catches up without any explicit query.

Two log modes (config.log_mode):
  * "data"    (default), compact, low-volume: one short record per ADC sample
                (raw counts + volts + mA + calibrated-if-enabled), plus actuator,
                IMC and sensor-status records ON CHANGE, plus commands/session and
                online/offline transitions. Heartbeat/discovery/time-sync spam is
                dropped. This is what keeps the log out of the gigabytes.
  * "verbose", the full per-frame envelope for every frame (debugging).
"""
from __future__ import annotations

import argparse
import asyncio
import json
import os
import socket
import subprocess
import sys
import time
from pathlib import Path
from typing import Any

from aiohttp import web, WSMsgType

from config import StationConfig
from logger import EventLog
from protocol import (
    BoardKind, CanId, DecodedFrame, MsgType,
    SD_STATE_NAMES, RFD_FLAG_POWERED, RFD_FLAG_ENABLED,
    CHG_FLAG_PRESENT, CHG_FLAG_ENABLED, CHG_FLAG_VIN_GOOD, CHG_FLAG_CHARGING,
    CHARGER_STATE_NAMES, CHARGE_STATUS_NAMES,
    BUZZER_OP_BEGIN, BUZZER_OP_NOTE, BUZZER_OP_PLAY, BUZZER_OP_STOP,
    pack_buzzer, pack_can_id, pack_imc_cmd, pack_load_sw_set, pack_pwm_set,
    pack_pmb_chg_en, unpack_payload,
)
from serial_link import LinkConfig, SerialLink, list_serial_ports

# Optional buzzer-melody converter (audio upload to note list). Guarded so the
# server still starts if the module or its deps are missing; the upload endpoint
# reports the failure to the user instead.
try:
    from melody import audio_to_melody, melody_capabilities
except Exception:  # pragma: no cover - optional feature
    audio_to_melody = None
    melody_capabilities = None

HERE = Path(__file__).parent

MAX_UPLOAD_BYTES = 8 * 1024 * 1024     # cap audio uploads (the "max 5 min mp3")


# ---- ADC scaling ----------------------------------------------------------

# The firmware truncates the 24-bit code to int16 by arithmetic shift right by
# 8, so recover the original code by *256. Differential full scale is +/-1.2 V at
# gain 1, code range +/-2^23. The current-loop shunt is 100 ohm, so mA = V*10.
ADC_INT16_TO_V = 256.0 * 1.2 / (1 << 23)
ADC_INT16_TO_MA = ADC_INT16_TO_V * 1000.0 / 100.0


# ---- FMC onboard-sensor scaling -------------------------------------------
#
# The FMC sends each onboard sensor as a compact int (see rt_proto.h). These
# factors turn the wire value into the engineering unit the UI charts, exactly
# mirroring how ADC codes become volts/mA above. Datasheet-confirmed:
#   LSM6DSOX accel +/-2 g    to 0.061 mg/LSB  = 0.000061 g/LSB
#   LSM6DSOX gyro  +/-250dps to 8.75 mdps/LSB = 0.00875 dps/LSB
#   ADXL375 high-g sent as centi-g; MMC5983MA sent as milligauss.
IMU_ACCEL_LSB_TO_G = 0.000061
IMU_GYRO_LSB_TO_DPS = 0.00875
ACCEL_HG_CENTI_TO_G = 0.01
MAG_MILLIGAUSS_TO_UT = 0.1          # 1 mG = 0.1 uT
BARO_SEA_LEVEL_PA = 101325.0


def _fmc_altitude_m(pressure_pa: float) -> float:
    """Standard ISA barometric altitude from absolute pressure (pascals)."""
    if pressure_pa <= 0:
        return 0.0
    return 44330.0 * (1.0 - (pressure_pa / BARO_SEA_LEVEL_PA) ** 0.190295)


# ---- state model ----------------------------------------------------------

class StateModel:
    """Live truth about each board, read back from the bus. Never persisted."""

    HEARTBEAT_TIMEOUT_S = 3.0

    def __init__(self):
        self._boards: dict[str, dict[str, Any]] = {}    # key: "EPB:0", etc.
        self._actuators: dict[str, dict[int, dict]] = {}
        self._sensors: dict[str, dict] = {}
        self._imc: dict[str, dict] = {}

    @staticmethod
    def _key(kind: int, board_id: int) -> str:
        return f"{BoardKind(kind).name}:{board_id}"

    def update_heartbeat(self, kind: int, board_id: int, payload: dict):
        k = self._key(kind, board_id)
        prev = self._boards.get(k, {})
        self._boards[k] = {
            **prev,
            "kind": BoardKind(kind).name,
            "board_id": board_id,
            "online": True,
            "seen": True,
            "last_seen": time.time(),
            "uptime_ms": payload.get("uptime_ms", 0),
            "fw_version": payload.get("fw_version", prev.get("fw_version", 0)),
        }

    def update_announce(self, payload: dict) -> bool:
        """Returns True if this is a board transitioning to online (new or revived)."""
        kind = payload["board_kind"]
        bid = payload["board_id"]
        k = self._key(kind, bid)
        prev = self._boards.get(k, {})
        was_online = bool(prev.get("online"))
        self._boards[k] = {
            **prev,
            "kind": BoardKind(kind).name,
            "board_id": bid,
            "online": True,
            "seen": True,
            "last_seen": time.time(),
            "num_channels": payload["num_channels"],
            "num_sensors": payload["num_sensors"],
            "caps_mask": payload["caps_mask"],
            "fw_version": payload["fw_version"],
        }
        return not was_online

    def update_actuator_state(self, kind: int, board_id: int, payload: dict):
        k = self._key(kind, board_id)
        self._actuators.setdefault(k, {})[payload["channel_idx"]] = payload

    def update_sensor_status(self, kind: int, board_id: int, payload: dict):
        k = self._key(kind, board_id)
        self._sensors[k] = payload

    def update_imc_status(self, kind: int, board_id: int, payload: dict):
        k = self._key(kind, board_id)
        self._imc[k] = {**payload, "last_seen": time.time()}

    def tick_online(self) -> list[str]:
        now = time.time()
        gone = []
        for k, b in self._boards.items():
            if b.get("online") and (now - b.get("last_seen", 0)) > self.HEARTBEAT_TIMEOUT_S:
                b["online"] = False
                gone.append(k)
        return gone

    def snapshot(self) -> dict:
        return {
            "boards": list(self._boards.values()),
            "actuators": {
                k: [v for _, v in sorted(by_ch.items())]
                for k, by_ch in self._actuators.items()
            },
            "sensors": self._sensors,
            "imc": self._imc,
        }


# ---- rate meter -----------------------------------------------------------

class _RateMeter:
    """Sliding-window byte/frame rate over `window` seconds."""
    def __init__(self, window: float = 2.0):
        self.window = window
        self._events: list[tuple[float, int, int]] = []

    def note(self, byte_count: int):
        now = time.time()
        self._events.append((now, byte_count, 1))
        cut = now - self.window
        while self._events and self._events[0][0] < cut:
            self._events.pop(0)

    def rates(self) -> tuple[float, float]:
        if not self._events:
            return 0.0, 0.0
        cut = time.time() - self.window
        bytes_sum = frames_sum = 0
        for t, b, f in self._events:
            if t >= cut:
                bytes_sum += b
                frames_sum += f
        return bytes_sum / self.window, frames_sum / self.window


# ---- server ---------------------------------------------------------------

class GroundStation:
    def __init__(self, link: SerialLink, log: EventLog, cfg: StationConfig):
        self.link = link
        self.log = log
        self.cfg = cfg
        self.state = StateModel()
        self._clients: set[web.WebSocketResponse] = set()
        self._tx_seq = 0
        self._serial_task: asyncio.Task | None = None
        self._link_task: asyncio.Task | None = None
        self._lock = asyncio.Lock()
        self._total_rate = _RateMeter()
        self._board_rates: dict[str, _RateMeter] = {}
        self._discovery_inflight: float | None = None
        self._latency_ms: dict[str, float] = {}
        # On-change de-dup for compact "data" logging.
        self._last_log_act: dict[tuple[str, int], tuple] = {}
        self._last_log_imc: dict[str, tuple] = {}
        self._last_log_sens: dict[str, tuple] = {}
        self._last_log_gps: dict[tuple[str, int], tuple] = {}
        # Boards we've already pulled actuator state from since they came online.
        self._queried: set[str] = set()

    def _next_seq(self) -> int:
        self._tx_seq = (self._tx_seq + 1) & 0xFF
        return self._tx_seq

    # ---- snapshots ------------------------------------------------------

    def _rate_snapshot(self) -> dict:
        total_bps, total_fps = self._total_rate.rates()
        per_board = {}
        for key, meter in self._board_rates.items():
            bps, fps = meter.rates()
            per_board[key] = {"bytes_per_s": round(bps, 1), "frames_per_s": round(fps, 1)}
        return {
            "total": {"bytes_per_s": round(total_bps, 1), "frames_per_s": round(total_fps, 1)},
            "per_board": per_board,
        }

    def _status_payload(self) -> dict:
        return {
            "kind": "status",
            "snapshot": self.state.snapshot(),
            "config": self.cfg.public_dict(),
            "link": self.link.status,
            "log": {
                "path": self.log.path,
                "dir": self.log.dir,
                "bytes": self.log.bytes,
                "records": self.log.records,
                "mode": self.cfg.log_mode,
            },
            "rates": self._rate_snapshot(),
            "latency_ms": dict(self._latency_ms),
        }

    # ---- broadcast ------------------------------------------------------

    async def _broadcast(self, message: dict):
        if not self._clients:
            return
        text = json.dumps(message, separators=(",", ":"))
        dead: list[web.WebSocketResponse] = []
        for ws in list(self._clients):
            try:
                await ws.send_str(text)
            except (ConnectionResetError, RuntimeError):
                dead.append(ws)
        for d in dead:
            self._clients.discard(d)

    async def _notice(self, level: str, text: str):
        await self._broadcast({"kind": "notice", "level": level, "text": text})

    # ---- compact "data"-mode logging -----------------------------------

    def _log_data(self, cid: CanId, board_id: int, board_key: str,
                  msg: int, decoded: dict):
        """Write a compact, low-volume record for the high-value message types.

        Heartbeat / discovery / time-sync are intentionally dropped here; they
        carry no science or control value and are pure volume.
        """
        if msg in (MsgType.ADC_SAMPLE, MsgType.ADC_BURST) and "ch_int16" in decoded:
            rec: dict[str, Any] = {
                "k": "adc", "b": board_id,
                "raw": decoded["ch_int16"],
                "v": decoded.get("v"),
                "mA": decoded.get("mA"),
            }
            if "t_us" in decoded:
                rec["us"] = decoded["t_us"]
            if decoded.get("cal") is not None:
                rec["cal"] = decoded["cal"]
                rec["unit"] = decoded.get("unit")
            self.log.write("adc", rec)
        elif msg == MsgType.ACTUATOR_STATE:
            ch = decoded.get("channel_idx", 0)
            sig = (decoded.get("pulse_us"), decoded.get("period_us"),
                   decoded.get("load_sw_on"), decoded.get("fault_bits"))
            if self._last_log_act.get((board_key, ch)) != sig:
                self._last_log_act[(board_key, ch)] = sig
                self.log.write("act", {"b": board_id, "ch": ch,
                                       "pulse": decoded.get("pulse_us"),
                                       "period": decoded.get("period_us"),
                                       "on": decoded.get("load_sw_on"),
                                       "fault": decoded.get("fault_bits")})
        elif msg == MsgType.IMC_STATUS:
            sig = (decoded.get("armed"), decoded.get("arm_line"), decoded.get("disarm_line"))
            if self._last_log_imc.get(board_key) != sig:
                self._last_log_imc[board_key] = sig
                self.log.write("imc", {"b": board_id, "armed": decoded.get("armed"),
                                       "arm": decoded.get("arm_line"),
                                       "disarm": decoded.get("disarm_line")})
        elif msg == MsgType.SENSOR_STATUS:
            sig = (decoded.get("connected_mask"), decoded.get("saturated_mask"),
                   decoded.get("error_mask"))
            if self._last_log_sens.get(board_key) != sig:
                self._last_log_sens[board_key] = sig
                self.log.write("sens", {"b": board_id, "conn": decoded.get("connected_mask"),
                                        "sat": decoded.get("saturated_mask"),
                                        "err": decoded.get("error_mask")})
        elif msg in (MsgType.FMC_IMU_ACCEL, MsgType.FMC_IMU_GYRO,
                     MsgType.FMC_ACCEL_HG, MsgType.FMC_MAG) and "vals" in decoded:
            # High-rate inertial/mag: one compact record per sample (like adc).
            kind = {MsgType.FMC_IMU_ACCEL: "imu_a", MsgType.FMC_IMU_GYRO: "imu_g",
                    MsgType.FMC_ACCEL_HG: "accel", MsgType.FMC_MAG: "mag"}[MsgType(msg)]
            self.log.write(kind, {"b": board_id, "xyz": decoded["vals"],
                                  "unit": decoded.get("unit")})
        elif msg == MsgType.FMC_BARO and "pressure_pa" in decoded:
            self.log.write("baro", {"b": board_id, "pa": decoded["pressure_pa"],
                                    "tC": decoded.get("temp_c"),
                                    "alt": decoded.get("altitude_m")})
        elif msg in (MsgType.FMC_GPS_POS, MsgType.FMC_GPS_INFO):
            # GPS is slow + discrete: log on change only to keep volume down.
            sig = tuple(sorted(decoded.items()))
            if self._last_log_gps.get((board_key, msg)) != sig:
                self._last_log_gps[(board_key, msg)] = sig
                rec = {"b": board_id, **decoded}
                self.log.write("gps", rec)
        elif msg == MsgType.FMC_HEALTH and "imu_ok" in decoded:
            # Sensor presence rarely changes: log only on transition.
            sig = (decoded.get("imu_ok"), decoded.get("accel_ok"),
                   decoded.get("mag_ok"), decoded.get("baro_ok"),
                   decoded.get("gps_present"))
            if self._last_log_gps.get((board_key, "health")) != sig:
                self._last_log_gps[(board_key, "health")] = sig
                self.log.write("health", {"b": board_id,
                    "imu": decoded.get("imu_ok"), "accel": decoded.get("accel_ok"),
                    "mag": decoded.get("mag_ok"), "baro": decoded.get("baro_ok"),
                    "gps": decoded.get("gps_present")})
        elif msg == MsgType.PMB_PWR and "v_8v4" in decoded:
            self.log.write("pmb_pwr", {"v8": decoded["v_8v4"], "i8": decoded["i_8v4"],
                                       "v24": decoded["v_24v0"], "i24": decoded["i_24v0"]})
        elif msg == MsgType.PMB_VMON and "v_main" in decoded:
            self.log.write("pmb_vmon", {"vmain": decoded["v_main"], "vbatt": decoded["v_batt"],
                                        "vgse": decoded["v_gse"], "chg": decoded.get("charger")})
        elif msg == MsgType.PMB_TEMP and "t_amb" in decoded:
            self.log.write("pmb_temp", {"amb": decoded["t_amb"], "buck": decoded["t_buck"],
                                        "boost": decoded["t_boost"]})
        elif msg == MsgType.PMB_CHARGER and "i_chg_a" in decoded:
            self.log.write("pmb_chg", {"i": decoded["i_chg_a"], "vbat": decoded["v_bat"],
                                       "en": decoded["enabled"], "chg": decoded["charging"],
                                       "vin": decoded["vin_good"], "state": decoded["state"]})
        elif msg == MsgType.BOARD_STATUS and "i_8v4" in decoded:
            self.log.write("epb_pwr", {"b": board_id, "i8": decoded["i_8v4"],
                                       "i24": decoded["i_24v0"], "v8": decoded["v_8v4"],
                                       "v24": decoded["v_24v0"]})
        elif msg == MsgType.FMC_TEMP and "t_h7" in decoded:
            self.log.write("fmc_temp", {"h7": decoded["t_h7"], "pwr": decoded["t_pwr"]})
        elif msg == MsgType.FMC_SD_STATUS and "state_name" in decoded:
            sig = (decoded["state_name"], decoded["err"])
            if self._last_log_sens.get(("FMC_SD", board_key)) != sig:
                self._last_log_sens[("FMC_SD", board_key)] = sig
                self.log.write("fmc_sd", {"state": decoded["state_name"], "err": decoded["err"],
                                          "free_mb": decoded["free_mb"], "kb": decoded["written_kb"]})
        elif msg == MsgType.FMC_RADIO_STATUS and "enabled" in decoded:
            sig = (decoded["powered"], decoded["enabled"], decoded["every_n"])
            if self._last_log_sens.get(("FMC_RFD", board_key)) != sig:
                self._last_log_sens[("FMC_RFD", board_key)] = sig
                self.log.write("fmc_rfd", {"pwr": decoded["powered"], "en": decoded["enabled"],
                                           "n": decoded["every_n"], "frames": decoded["tx_frames"]})

    # ---- inbound frame handling ----------------------------------------

    async def _on_frame(self, frame: DecodedFrame):
        cid = CanId.from_int(frame.can_id)
        msg_name = MsgType(cid.msg).name if cid.msg in MsgType._value2member_map_ else f"0x{cid.msg:02x}"
        decoded = unpack_payload(cid.msg, frame.data) or {}

        wire_bytes = 1 + 2 + 4 + len(frame.data) + 2
        self._total_rate.note(wire_bytes)
        board_key = self.state._key(cid.kind, cid.board_id) if cid.kind in BoardKind._value2member_map_ else f"unknown:{cid.kind}.{cid.board_id}"
        self._board_rates.setdefault(board_key, _RateMeter()).note(wire_bytes)

        # update state
        if cid.msg == MsgType.HEARTBEAT:
            self.state.update_heartbeat(cid.kind, cid.board_id, decoded)
        elif cid.msg == MsgType.DISCOVERY_ANNOUNCE:
            newly_online = self.state.update_announce(decoded)
            if self._discovery_inflight is not None:
                dt_ms = (time.time() - self._discovery_inflight) * 1000.0
                key = self.state._key(cid.kind, cid.board_id)
                prev = self._latency_ms.get(key)
                self._latency_ms[key] = dt_ms if prev is None else 0.7 * prev + 0.3 * dt_ms
            # On (re)connect, pull the board's live actuator state immediately so
            # the UI shows real positions rather than waiting on the slow echo.
            if newly_online and decoded.get("board_kind") == BoardKind.EPB:
                await self._query_board_state(cid.board_id, decoded.get("num_channels", 2))
        elif cid.msg == MsgType.ACTUATOR_STATE:
            self.state.update_actuator_state(cid.kind, cid.board_id, decoded)
        elif cid.msg == MsgType.SENSOR_STATUS:
            self.state.update_sensor_status(cid.kind, cid.board_id, decoded)
        elif cid.msg == MsgType.IMC_STATUS:
            self.state.update_imc_status(cid.kind, cid.board_id, decoded)

        # Convert ADC samples to volts / mA / calibrated for the UI and log.
        if cid.msg in (MsgType.ADC_BURST, MsgType.ADC_SAMPLE) and "ch" in decoded:
            codes = decoded["ch"]
            volts = [round(v * ADC_INT16_TO_V, 6) for v in codes]
            mA = [round(v * ADC_INT16_TO_MA, 4) for v in codes]
            new = {"ch_int16": codes, "v": volts, "mA": mA}
            if "t_us" in decoded:
                new["t_us"] = decoded["t_us"]
            # Apply per-channel linear calibration if enabled, for both the live
            # readout and the on-disk calibrated value.
            cal_vals: list[Any] = []
            cal_units: list[Any] = []
            any_cal = False
            for i, ma in enumerate(mA):
                cal = self.cfg.sensor_cal(board_key, i)
                if cal:
                    any_cal = True
                    cal_vals.append(round(cal["a"] + cal["b"] * ma, 4))
                    cal_units.append(cal["unit"])
                else:
                    cal_vals.append(None)
                    cal_units.append(None)
            if any_cal:
                new["cal"] = cal_vals
                new["unit"] = cal_units
            decoded = new

        # Convert FMC onboard-sensor frames to engineering units so the UI can
        # plot them directly (same idea as the ADC->volts/mA step above).
        elif cid.msg in (MsgType.FMC_IMU_ACCEL, MsgType.FMC_ACCEL_HG) and "axes" in decoded:
            scale = (IMU_ACCEL_LSB_TO_G if cid.msg == MsgType.FMC_IMU_ACCEL
                     else ACCEL_HG_CENTI_TO_G)
            decoded = {"axes_raw": decoded["axes"], "unit": "g", "t_ms": decoded.get("t_ms"),
                       "vals": [round(v * scale, 5) for v in decoded["axes"]]}
        elif cid.msg == MsgType.FMC_IMU_GYRO and "axes" in decoded:
            decoded = {"axes_raw": decoded["axes"], "unit": "dps", "t_ms": decoded.get("t_ms"),
                       "vals": [round(v * IMU_GYRO_LSB_TO_DPS, 4) for v in decoded["axes"]]}
        elif cid.msg == MsgType.FMC_MAG and "axes" in decoded:
            decoded = {"axes_raw": decoded["axes"], "unit": "uT", "t_ms": decoded.get("t_ms"),
                       "vals": [round(v * MAG_MILLIGAUSS_TO_UT, 3) for v in decoded["axes"]]}
        elif cid.msg == MsgType.FMC_BARO and "pressure_pa" in decoded:
            pa = decoded["pressure_pa"]
            decoded = {"pressure_pa": pa,
                       "pressure_hpa": round(pa / 100.0, 3),
                       "temp_c": round(decoded["temp_cc"] / 100.0, 2),
                       "altitude_m": round(_fmc_altitude_m(pa), 2)}
        elif cid.msg == MsgType.FMC_GPS_POS and "lat_1e7" in decoded:
            decoded = {"lat": round(decoded["lat_1e7"] * 1e-7, 7),
                       "lon": round(decoded["lon_1e7"] * 1e-7, 7)}
        elif cid.msg == MsgType.FMC_GPS_INFO and "fix" in decoded:
            decoded = {"alt_m": decoded["alt_m"], "fix": decoded["fix"],
                       "sats": decoded["sats"],
                       "hdop": round(decoded["hdop_x10"] / 10.0, 1),
                       "speed_mps": round(decoded["speed_cms"] / 100.0, 2)}
        elif cid.msg == MsgType.FMC_HEALTH and "imu_id" in decoded:
            baro_c1 = decoded["baro_c1"]
            decoded = {
                **decoded,
                "imu_ok": decoded["imu_id"] == 0x6C,
                "accel_ok": decoded["accel_id"] == 0xE5,
                "mag_ok": decoded["mag_id"] == 0x30,
                "baro_ok": baro_c1 not in (0x0000, 0xFFFF),
                "gps_present": bool(decoded["present_mask"] & 0x10),
            }

        # PMB telemetry: firmware already sends engineering units (mV/mA/cC);
        # convert to V/A/C for the UI and decode the flag bits.
        elif cid.msg == MsgType.PMB_PWR and "v_8v4_mv" in decoded:
            decoded = {
                "v_8v4": round(decoded["v_8v4_mv"] / 1000.0, 3),
                "i_8v4": round(decoded["i_8v4_ma"] / 1000.0, 3),
                "v_24v0": round(decoded["v_24v0_mv"] / 1000.0, 3),
                "i_24v0": round(decoded["i_24v0_ma"] / 1000.0, 3),
                "p_8v4": round(decoded["v_8v4_mv"] * decoded["i_8v4_ma"] / 1e6, 2),
                "p_24v0": round(decoded["v_24v0_mv"] * decoded["i_24v0_ma"] / 1e6, 2),
            }
        elif cid.msg == MsgType.PMB_VMON and "v_main_mv" in decoded:
            f = decoded["flags"]
            decoded = {
                "v_main": round(decoded["v_main_mv"] / 1000.0, 3),
                "v_batt": round(decoded["v_batt_mv"] / 1000.0, 3),
                "v_gse": round(decoded["v_gse_mv"] / 1000.0, 3),
                "buck_on": bool(f & 0x01), "boost_on": bool(f & 0x02),
                "pg_3v3": bool(f & 0x04), "pg_8v4": bool(f & 0x08),
                "pg_24v0": bool(f & 0x10), "charger": bool(f & 0x20),
                "batt_src": bool(f & 0x40),
            }
        elif cid.msg == MsgType.PMB_TEMP and "temp_amb_cc" in decoded:
            def _t(cc):
                return None if cc == 0x7FFF else round(cc / 100.0, 2)
            decoded = {"t_amb": _t(decoded["temp_amb_cc"]),
                       "t_buck": _t(decoded["temp_buck_cc"]),
                       "t_boost": _t(decoded["temp_boost_cc"])}

        # PMB battery charger (LTC4162): amps/volts + decoded flags + state names.
        elif cid.msg == MsgType.PMB_CHARGER and "i_chg_ma" in decoded:
            f = decoded["flags"]
            decoded = {
                "i_chg_a": round(decoded["i_chg_ma"] / 1000.0, 3),
                "v_bat": round(decoded["v_bat_mv"] / 1000.0, 3),
                "present": bool(f & CHG_FLAG_PRESENT),
                "enabled": bool(f & CHG_FLAG_ENABLED),
                "vin_good": bool(f & CHG_FLAG_VIN_GOOD),
                "charging": bool(f & CHG_FLAG_CHARGING),
                "state": CHARGER_STATE_NAMES.get(decoded["state"], "?"),
                "status": CHARGE_STATUS_NAMES.get(decoded["status"], "?"),
                "cells": decoded["cells"],
            }

        # EPB bus current + rail voltage (rt_board_status_t). The current-sense
        # amp is unpopulated on some boards, so the amps may be meaningless-but-
        # stable noise, still surfaced as the raw averaged reading in amps.
        elif cid.msg == MsgType.BOARD_STATUS and "isense_8v4_ma" in decoded:
            decoded = {
                "i_8v4": round(decoded["isense_8v4_ma"] / 1000.0, 3),
                "i_24v0": round(decoded["isense_24v_ma"] / 1000.0, 3),
                "v_8v4": round(decoded["vmon_8v4_mv"] / 1000.0, 3),
                "v_24v0": round(decoded["vmon_24v_mv"] / 1000.0, 3),
            }

        # FMC board thermistor temps (centi-C to C; 0x7FFF = invalid to None).
        elif cid.msg == MsgType.FMC_TEMP and "temp_h7_cc" in decoded:
            def _ft(cc):
                return None if cc == 0x7FFF else round(cc / 100.0, 2)
            decoded = {"t_h7": _ft(decoded["temp_h7_cc"]),
                       "t_pwr": _ft(decoded["temp_pwr_cc"])}

        # FMC SD-card logger status.
        elif cid.msg == MsgType.FMC_SD_STATUS and "state" in decoded:
            decoded = {
                "state": decoded["state"],
                "state_name": SD_STATE_NAMES.get(decoded["state"], "?"),
                "err": decoded["err"],
                "free_mb": decoded["free_mb"],
                "written_kb": decoded["written_kb"],
            }

        # FMC RFD900x radio mirror status.
        elif cid.msg == MsgType.FMC_RADIO_STATUS and "flags" in decoded:
            f = decoded["flags"]
            decoded = {
                "powered": bool(f & RFD_FLAG_POWERED),
                "enabled": bool(f & RFD_FLAG_ENABLED),
                "every_n": decoded["every_n"],
                "tx_frames": decoded["tx_frames"],
                "tx_bytes": decoded["tx_bytes"],
            }

        envelope = {
            "kind": "frame",
            "can_id": frame.can_id,
            "msg": msg_name,
            "src_kind": BoardKind(cid.kind).name if cid.kind in BoardKind._value2member_map_ else cid.kind,
            "board_id": cid.board_id,
            "channel": cid.channel,
            "seq": cid.seq,
            "data_hex": frame.data.hex(),
            "decoded": decoded,
        }

        # Log: full envelope in verbose, compact + selective in data mode.
        if self.cfg.log_mode == "verbose":
            self.log.write("frame", envelope)
        else:
            self._log_data(cid, cid.board_id, board_key, cid.msg, decoded)

        await self._broadcast(envelope)

    async def _send_melody(self, notes: list) -> int:
        """Stream a note list to the FMC buzzer over RS-422 as
        BEGIN, NOTE x N, PLAY. The link's TX queue back-pressures naturally, so
        a long melody paces itself. Returns the number of notes sent."""
        def buz(op, idx=0, freq=0, dur=0):
            cid = pack_can_id(MsgType.FMC_BUZZER, BoardKind.FMC, 0, 0, 0, self._next_seq())
            return cid, pack_buzzer(op, idx, freq, dur)

        cid, data = buz(BUZZER_OP_BEGIN)
        await self.link.send(cid, data)
        sent = 0
        for i, note in enumerate(notes):
            freq, dur = int(note[0]), int(note[1])
            cid, data = buz(BUZZER_OP_NOTE, i & 0xFF, freq, dur)
            await self.link.send(cid, data)
            sent += 1
            if (i & 0x1F) == 0x1F:
                await asyncio.sleep(0.003)      # let the writer drain + yield
        cid, data = buz(BUZZER_OP_PLAY)
        await self.link.send(cid, data)
        return sent

    async def _query_board_state(self, board_id: int, num_channels: int):
        key = f"EPB:{board_id}"
        if key in self._queried:
            return
        self._queried.add(key)
        for ch in range(max(1, min(8, num_channels or 2))):
            can_id = pack_can_id(MsgType.ACTUATOR_QUERY, BoardKind.EPB, board_id, ch, 0, self._next_seq())
            await self.link.send(can_id, b"\x00" * 8)

    # ---- command handling from the UI ----------------------------------

    async def _on_client_cmd(self, cmd: dict):
        op = cmd.get("op")

        # ---- hardware actuator commands (gated by the actuator lock) ----
        if op == "pwm_set":
            if self.cfg.actuators_locked():
                await self._notice("warn", "Actuators are locked, unlock to command.")
                return
            bid = int(cmd["board_id"]); ch = int(cmd["channel"])
            pulse_us = int(cmd["pulse_us"]); period_us = int(cmd.get("period_us", 20000))
            duty_q15 = max(0, min(32767, int(round((pulse_us / max(1, period_us)) * 32767))))
            data = pack_pwm_set(duty_q15, period_us)
            can_id = pack_can_id(MsgType.PWM_SET, BoardKind.EPB, bid, ch, 0, self._next_seq())
            await self.link.send(can_id, data)
            self.log.write("cmd", {"op": op, "board_id": bid, "channel": ch,
                                   "pulse_us": pulse_us, "period_us": period_us})

        elif op == "load_sw_set":
            if self.cfg.actuators_locked():
                await self._notice("warn", "Actuators are locked, unlock to command.")
                return
            bid = int(cmd["board_id"]); ch = int(cmd["channel"]); enable = bool(cmd["enable"])
            data = pack_load_sw_set(enable)
            can_id = pack_can_id(MsgType.LOAD_SW_SET, BoardKind.EPB, bid, ch, 0, self._next_seq())
            await self.link.send(can_id, data)
            self.log.write("cmd", {"op": op, "board_id": bid, "channel": ch, "enable": enable})

        elif op == "failsafe":
            # Always allowed, failsafe is a safety action even when locked.
            bid = int(cmd.get("board_id", 0))
            can_id = pack_can_id(MsgType.ACTUATOR_FAILSAFE, BoardKind.EPB, bid, 0, 0, self._next_seq())
            await self.link.send(can_id, b"\x00" * 8)
            self.log.write("cmd", {"op": op, "board_id": bid})

        # ---- IMC arm / disarm (gated by the actuator lock) --------------
        elif op in ("imc_arm", "imc_disarm"):
            if self.cfg.actuators_locked():
                await self._notice("warn", "Actuators are locked, unlock to arm/disarm the IMC.")
                return
            if not self.cfg.imc_enabled():
                await self._notice("warn", "IMC is disabled in config.")
                return
            bid = self.cfg.imc_board_id()
            pulse = self.cfg.imc_pulse_ms()
            data = pack_imc_cmd(pulse)
            msg = MsgType.IGN_ARM if op == "imc_arm" else MsgType.IGN_DISARM
            can_id = pack_can_id(msg, BoardKind.EPB, bid, 0, 0, self._next_seq())
            await self.link.send(can_id, data)
            self.log.write("cmd", {"op": op, "board_id": bid, "pulse_ms": pulse})

        # ---- discovery / query ------------------------------------------
        elif op == "discover":
            can_id = pack_can_id(MsgType.DISCOVERY_REQ, BoardKind.GS, 0, 0, 0, self._next_seq())
            await self.link.send(can_id, b"\x00" * 8)
            self.log.write("cmd", {"op": op})

        elif op == "actuator_query":
            bid = int(cmd["board_id"]); ch = int(cmd["channel"])
            can_id = pack_can_id(MsgType.ACTUATOR_QUERY, BoardKind.EPB, bid, ch, 0, self._next_seq())
            await self.link.send(can_id, b"\x00" * 8)

        # ---- config mutations (persisted) -------------------------------
        elif op == "set_log_mode":
            self.cfg.set_log_mode(str(cmd.get("mode", "data")))
            self.log.write("cfg", {"set": "log_mode", "mode": self.cfg.log_mode})
            await self._broadcast(self._status_payload())

        elif op == "set_lock":
            self.cfg.set_lock(str(cmd.get("which", "")), bool(cmd.get("value", True)))
            self.log.write("cfg", {"set": "lock", "which": cmd.get("which"), "value": cmd.get("value")})
            await self._broadcast(self._status_payload())

        elif op == "set_actuator_config":
            if self.cfg.config_locked():
                await self._notice("warn", "Config is locked, unlock to edit.")
                return
            bid = int(cmd["board_id"]); ch = int(cmd["channel"])
            self.cfg.set_actuator(f"EPB:{bid}", ch, cmd.get("cfg", {}))
            await self._broadcast(self._status_payload())

        elif op == "set_sensor_config":
            if self.cfg.config_locked():
                await self._notice("warn", "Config is locked, unlock to edit.")
                return
            bid = int(cmd["board_id"]); ch = int(cmd["channel"])
            self.cfg.set_sensor(f"EPB:{bid}", ch, cmd.get("cfg", {}))
            await self._broadcast(self._status_payload())

        elif op == "set_imc_config":
            if self.cfg.config_locked():
                await self._notice("warn", "Config is locked, unlock to edit.")
                return
            self.cfg.set_imc(cmd.get("cfg", {}))
            await self._broadcast(self._status_payload())

        # ---- misc -------------------------------------------------------
        elif op == "rotate_log":
            new_path = self.log.rotate()
            self.log.write("session", {"event": "log_rotated", "new_path": new_path})
            await self._broadcast({"kind": "session", "event": "log_rotated", "new_path": new_path})

        elif op == "set_port":
            port = cmd.get("port") or None
            await self.swap_link(port, baud=int(cmd.get("baud", self.link.cfg.baud)))

        # ---- FMC buzzer melody (the "fun optional" feature) -------------
        elif op == "buzzer_stop":
            cid = pack_can_id(MsgType.FMC_BUZZER, BoardKind.FMC, 0, 0, 0, self._next_seq())
            await self.link.send(cid, pack_buzzer(BUZZER_OP_STOP))
            self.log.write("cmd", {"op": op})

        elif op == "buzzer_test":
            # Built-in chime so the buzzer path can be exercised without an upload.
            test = [(523, 180), (659, 180), (784, 180), (1047, 320), (0, 80),
                    (784, 160), (1047, 380)]
            n = await self._send_melody(test)
            self.log.write("cmd", {"op": op, "notes": n})
            await self._notice("info", f"Sent {n}-note test chime to the FMC buzzer.")

        # ---- PMB battery charging (DEFAULT-OFF; only enabled here) -------
        elif op == "pmb_charger_enable":
            allow = bool(cmd.get("enable", False))
            # i_setting/v_setting default to 0xFF = "leave unchanged" so toggling
            # enable never clobbers the configured charge current/voltage.
            i_set = int(cmd.get("i_setting", 0xFF)) & 0xFF
            v_set = int(cmd.get("v_setting", 0xFF)) & 0xFF
            cid = pack_can_id(MsgType.PMB_CHG_EN, BoardKind.PMB, 0, 0, 0, self._next_seq())
            await self.link.send(cid, pack_pmb_chg_en(allow, i_set, v_set))
            self.log.write("cmd", {"op": op, "enable": allow, "i": i_set, "v": v_set})
            if "i_setting" in cmd or "v_setting" in cmd:
                await self._notice("info", "PMB charge current/voltage updated.")
            else:
                await self._notice("warn" if allow else "info",
                                   f"PMB battery charging {'ENABLED' if allow else 'suspended'}.")

    # ---- runtime link replacement ---------------------------------------

    async def swap_link(self, port: str | None, baud: int = 115200):
        async with self._lock:
            target = (port or "").strip() or None
            self.log.write("session", {"event": "swap_link", "port": target or "auto", "baud": baud})
            # Build the replacement first (the constructor does no I/O) so that if
            # it ever raised, the existing link would be left untouched and running.
            new_link = SerialLink(LinkConfig(port=target, baud=baud))
            # Tear down the current link + its consumer.
            if self._serial_task:
                self._serial_task.cancel()
                try:
                    await self._serial_task
                except (asyncio.CancelledError, Exception):
                    pass
                self._serial_task = None
            if self.link:
                self.link.stop()
            if self._link_task:
                self._link_task.cancel()
                try:
                    await self._link_task
                except (asyncio.CancelledError, Exception):
                    pass
                self._link_task = None
            # Give the OS a moment to release the port before the new link opens
            # it, reconnecting to the SAME port otherwise races the just-closed
            # handle and can spuriously fall back to mock.
            await asyncio.sleep(0.3)
            # Swap in the fully-built link and start its tasks.
            self.link = new_link
            self._link_task = asyncio.create_task(self.link.run())
            self._serial_task = asyncio.create_task(self._serial_loop_body())
            self._queried.clear()
            await asyncio.sleep(0.1)

    async def _serial_loop_body(self):
        link = self.link
        try:
            while True:
                frame = await link.rx_queue.get()
                await self._on_frame(frame)
        except asyncio.CancelledError:
            return

    # ---- background loops ----------------------------------------------

    async def serial_loop(self):
        self._serial_task = asyncio.create_task(self._serial_loop_body())
        try:
            await self._serial_task
        except asyncio.CancelledError:
            pass

    async def periodic_loop(self):
        while True:
            await asyncio.sleep(0.5)
            gone = self.state.tick_online()
            for k in gone:
                self._queried.discard(k)
                # Drop this board's on-change log caches so the first state it
                # reports after reconnecting is logged as a fresh transition.
                self._last_log_imc.pop(k, None)
                self._last_log_sens.pop(k, None)
                for ck in [ck for ck in self._last_log_act if ck[0] == k]:
                    self._last_log_act.pop(ck, None)
                for gk in [gk for gk in self._last_log_gps if gk[0] == k]:
                    self._last_log_gps.pop(gk, None)
                self.log.write("session", {"event": "board_offline", "board": k})
            await self._broadcast(self._status_payload())

    async def discovery_loop(self):
        while True:
            await asyncio.sleep(2.0)
            try:
                cid = pack_can_id(MsgType.DISCOVERY_REQ, BoardKind.GS, 0, 0, 0, self._next_seq())
                self._discovery_inflight = time.time()
                await self.link.send(cid, b"\x00" * 8)
            except asyncio.QueueFull:
                pass

    # ---- websocket endpoint --------------------------------------------

    async def ws_handler(self, request: web.Request) -> web.WebSocketResponse:
        ws = web.WebSocketResponse(heartbeat=15.0)
        await ws.prepare(request)
        self._clients.add(ws)
        await ws.send_str(json.dumps(self._status_payload()))
        try:
            async for msg in ws:
                if msg.type == WSMsgType.TEXT:
                    try:
                        payload = json.loads(msg.data)
                    except json.JSONDecodeError:
                        continue
                    await self._on_client_cmd(payload)
                elif msg.type == WSMsgType.ERROR:
                    break
        finally:
            self._clients.discard(ws)
        return ws


# ---- bootstrap ------------------------------------------------------------

def _port_in_use(port: int) -> bool:
    """True if something is currently listening on 127.0.0.1:port."""
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    try:
        return s.connect_ex(("127.0.0.1", port)) == 0
    finally:
        s.close()


def _free_tcp_port(port: int) -> bool:
    """Best-effort: terminate any *other* process already listening on `port`
    so a restart never dies with 'address already in use' (WinError 10048).
    Never kills the current process. Returns True if it killed something."""
    me = os.getpid()
    victims: set[int] = set()

    # Preferred path: psutil (cross-platform, exact).
    try:
        import psutil  # type: ignore
        for c in psutil.net_connections(kind="inet"):
            la = getattr(c, "laddr", None)
            if la and la.port == port and c.status == psutil.CONN_LISTEN and c.pid and c.pid != me:
                victims.add(c.pid)
        for pid in victims:
            try:
                proc = psutil.Process(pid)
                proc.terminate()
                try:
                    proc.wait(2)
                except psutil.TimeoutExpired:
                    proc.kill()
            except psutil.Error:
                pass
        if victims:
            print(f"[gs] freed port {port}: killed prior instance(s) {sorted(victims)}")
            return True
        return False
    except Exception:
        pass

    # Fallbacks without psutil.
    try:
        if sys.platform.startswith("win"):
            out = subprocess.run(["netstat", "-ano", "-p", "TCP"],
                                 capture_output=True, text=True, timeout=5).stdout
            for line in out.splitlines():
                parts = line.split()
                if len(parts) >= 5 and parts[0].upper() == "TCP" and parts[3].upper() == "LISTENING" \
                        and parts[1].endswith(f":{port}"):
                    try:
                        pid = int(parts[4])
                    except ValueError:
                        continue
                    if pid and pid != me:
                        victims.add(pid)
            for pid in victims:
                subprocess.run(["taskkill", "/F", "/PID", str(pid)], capture_output=True, timeout=5)
        else:
            out = subprocess.run(["lsof", "-ti", f"tcp:{port}", "-sTCP:LISTEN"],
                                 capture_output=True, text=True, timeout=5).stdout
            import signal
            for tok in out.split():
                try:
                    pid = int(tok)
                except ValueError:
                    continue
                if pid != me:
                    victims.add(pid)
                    try:
                        os.kill(pid, signal.SIGTERM)
                    except (ProcessLookupError, PermissionError):
                        pass
    except Exception:
        pass

    if victims:
        print(f"[gs] freed port {port}: killed prior instance(s) {sorted(victims)}")
        return True
    return False


def parse_args(argv):
    p = argparse.ArgumentParser(description="Gigafloss EGSE Controller server")
    p.add_argument("--port", default="auto",
                   help="serial port, 'auto' to autodetect, or 'MOCK' for synthetic")
    p.add_argument("--baud", default=115200, type=int)
    p.add_argument("--http-port", default=8765, type=int)
    p.add_argument("--log-dir", default=str(HERE / "logs"))
    p.add_argument("--config", default=str(HERE / "config.json"),
                   help="path to the persistent station config file")
    p.add_argument("--log-mode", choices=["data", "verbose"], default=None,
                   help="override + persist the log mode at startup")
    p.add_argument("--log-max-mb", type=float, default=256.0,
                   help="rotate the log file when it passes this many MB")
    p.add_argument("--log-keep-hours", type=float, default=24.0,
                   help="delete log files older than this many hours (0 = keep all)")
    p.add_argument("--log-keep-files", type=int, default=0,
                   help="also cap the number of retained log files (0 = no cap)")
    p.add_argument("--list-ports", action="store_true",
                   help="enumerate available serial ports and exit")
    return p.parse_args(argv)


@web.middleware
async def _no_cache(request: web.Request, handler):
    """Tell the browser never to cache the UI assets. Without this, an old
    cached app.js/index.html survives a server upgrade and the UI looks stale
    (e.g. missing the FMC sensor panel) until a manual hard-refresh."""
    resp = await handler(request)
    if not isinstance(resp, web.WebSocketResponse):
        try:
            resp.headers["Cache-Control"] = "no-store, must-revalidate"
            resp.headers["Pragma"] = "no-cache"
        except (RuntimeError, AttributeError):
            pass
    return resp


async def build_app(gs: GroundStation, link: SerialLink) -> web.Application:
    app = web.Application(middlewares=[_no_cache], client_max_size=MAX_UPLOAD_BYTES + 1024 * 1024)
    app.router.add_get("/ws", gs.ws_handler)

    async def index(request: web.Request) -> web.Response:
        return web.FileResponse(HERE / "static" / "index.html")

    app.router.add_get("/", index)
    app.router.add_static("/static/", HERE / "static")

    async def ports(request: web.Request) -> web.Response:
        return web.json_response(list_serial_ports())

    async def set_port(request: web.Request) -> web.Response:
        body = await request.json()
        port = body.get("port") or ""
        baud = int(body.get("baud", 115200))
        await gs.swap_link(port, baud)
        return web.json_response({"ok": True, "port": port or "auto", "baud": baud})

    async def melody_caps(request: web.Request) -> web.Response:
        caps = melody_capabilities() if melody_capabilities else {}
        caps["available"] = audio_to_melody is not None
        return web.json_response(caps)

    async def upload_audio(request: web.Request) -> web.Response:
        """Accept an audio file (mp3/wav), compress it to a buzzer melody on the
        host, and stream the note list down to the FMC to play. All the heavy
        lifting stays here; the firmware just receives a few hundred notes."""
        if audio_to_melody is None:
            return web.json_response(
                {"ok": False, "error": "melody converter unavailable on the server"},
                status=503)
        try:
            post = await request.post()
        except Exception as e:  # body too large, malformed multipart, ...
            return web.json_response({"ok": False, "error": f"bad upload: {e}"}, status=400)
        field = post.get("audio") or post.get("mp3") or post.get("file")
        if field is None or not hasattr(field, "file"):
            return web.json_response(
                {"ok": False, "error": "no audio file (form field 'audio')"}, status=400)
        raw = field.file.read(MAX_UPLOAD_BYTES + 1)
        if len(raw) > MAX_UPLOAD_BYTES:
            return web.json_response({"ok": False, "error": "file too large (max 8 MB)"}, status=413)
        filename = getattr(field, "filename", "") or ""
        try:
            notes = audio_to_melody(raw, filename, max_notes=480)
        except ValueError as e:
            return web.json_response({"ok": False, "error": str(e)}, status=422)
        except Exception as e:
            return web.json_response({"ok": False, "error": f"conversion failed: {e}"}, status=500)
        if not notes:
            return web.json_response({"ok": False, "error": "no notes detected in the audio"}, status=422)
        sent = await gs._send_melody(notes)
        gs.log.write("cmd", {"op": "upload_audio", "file": filename, "notes": sent})
        return web.json_response({"ok": True, "notes": sent, "filename": filename})

    app.router.add_get("/api/ports", ports)
    app.router.add_post("/api/set_port", set_port)
    app.router.add_get("/api/melody_caps", melody_caps)
    app.router.add_post("/api/upload_audio", upload_audio)
    return app


async def amain(argv):
    args = parse_args(argv)

    if args.list_ports:
        for p in list_serial_ports():
            print(f"{p['device']}\t{p['description']}")
        return 0

    cfg = StationConfig(args.config)
    if args.log_mode:
        cfg.set_log_mode(args.log_mode)

    link_cfg = LinkConfig(port=args.port if args.port and args.port != "auto" else None,
                          baud=args.baud)
    link = SerialLink(link_cfg)
    log = EventLog(args.log_dir,
                   max_bytes=int(args.log_max_mb * 1024 * 1024),
                   keep_hours=args.log_keep_hours,
                   keep_files=args.log_keep_files)
    gs = GroundStation(link, log, cfg)

    log.write("session", {"event": "startup", "port_request": args.port,
                          "baud": args.baud, "log_mode": cfg.log_mode})

    app = await build_app(gs, link)
    runner = web.AppRunner(app)
    await runner.setup()

    # Kill any previous instance still holding the port, then wait until the port
    # is actually free before binding once. (aiohttp registers the site on the
    # first start() even if the bind then fails, so we must NOT retry start() on
    # the same site, instead make sure the port is free first.)
    _free_tcp_port(args.http_port)
    for _ in range(25):                      # up to ~5 s
        if not _port_in_use(args.http_port):
            break
        await asyncio.sleep(0.2)
        _free_tcp_port(args.http_port)
    site = web.TCPSite(runner, "127.0.0.1", args.http_port)
    try:
        await site.start()
    except OSError as e:
        print(f"[gs] could not bind port {args.http_port}: {e}", file=sys.stderr)
        raise

    print(f"[gs] http://127.0.0.1:{args.http_port}/")
    print(f"[gs] config {cfg.path}")
    print(f"[gs] logging to {log.path} (mode={cfg.log_mode})")

    gs._link_task = asyncio.create_task(link.run())
    gs._serial_task = asyncio.create_task(gs._serial_loop_body())
    background = [
        gs._link_task,
        gs._serial_task,
        asyncio.create_task(gs.periodic_loop()),
        asyncio.create_task(gs.discovery_loop()),
    ]
    try:
        await asyncio.gather(*background[2:])
    except (KeyboardInterrupt, asyncio.CancelledError):
        pass
    finally:
        log.write("session", {"event": "shutdown"})
        log.close()
        if gs.link:
            gs.link.stop()
        for t in background:
            if not t.done():
                t.cancel()
        await runner.cleanup()
    return 0


def main():
    try:
        sys.exit(asyncio.run(amain(sys.argv[1:])))
    except KeyboardInterrupt:
        sys.exit(0)


if __name__ == "__main__":
    main()
