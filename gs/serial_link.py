"""Serial-port glue for the RS-422 link to the FMC.

This module is async-friendly. It opens the port on a background thread and runs
a read loop that decodes inbound frames and pushes them onto an asyncio.Queue.
Writing is funnelled through a small queue so the read and write paths don't
fight over the port.

If no port is available (transceiver not plugged in, or mock mode requested) the
link runs in "mock" mode and produces synthetic traffic. The mock is a small
loopback *simulator*: it emits timestamped ADC samples, actuator-state echoes and
IMC status, and it REACTS to commands (PWM, load switch, arm/disarm, query,
failsafe) so the whole UI, including the actuator state buttons and the IMC
arm/confirm loop, can be exercised end to end without hardware.
"""
from __future__ import annotations

import asyncio
import math
import struct
import time
from dataclasses import dataclass, field
from typing import Optional

import serial
import serial.tools.list_ports

from protocol import (
    BoardKind, CanId, MsgType, FrameParser, DecodedFrame, encode_frame,
    pack_can_id, ANNOUNCE_FMT, HEARTBEAT_FMT, ADC_SAMPLE_FMT, ACTUATOR_STATE_FMT,
    IMC_STATUS_FMT, SENSOR_STATUS_FMT, PWM_SET_FMT, LOAD_SW_SET_FMT, IMC_CMD_FMT,
    TIME_SYNC_FMT, CAP_PWM, CAP_LOAD_SW, CAP_CURRENT,
    FMC_VEC3_FMT, FMC_BARO_FMT, FMC_GPS_POS_FMT, FMC_GPS_INFO_FMT, FMC_HEALTH_FMT,
    PMB_PWR_FMT, PMB_VMON_FMT, PMB_TEMP_FMT,
    BOARD_STATUS_FMT, FMC_TEMP_FMT, FMC_SD_STATUS_FMT, FMC_RADIO_STATUS_FMT,
    PMB_CHARGER_FMT, PMB_CHG_EN_FMT,
    CHG_FLAG_PRESENT, CHG_FLAG_ENABLED, CHG_FLAG_VIN_GOOD, CHG_FLAG_CHARGING,
)


@dataclass
class LinkConfig:
    port: Optional[str] = None      # None = autodetect, "MOCK" = synthetic
    baud: int = 115200
    mock_epb_ids: tuple = (0, 1)    # which board IDs the mock pretends to have


def list_serial_ports() -> list[dict]:
    out = []
    for p in serial.tools.list_ports.comports():
        out.append({
            "device": p.device,
            "description": p.description or "",
            "hwid": p.hwid or "",
        })
    return out


@dataclass
class _MockBoard:
    bid: int
    pulse: list = field(default_factory=lambda: [1500, 1500])
    period: int = 20000
    load: list = field(default_factory=lambda: [0, 0])
    imc_armed: int = 0
    imc_arm_line: int = 0
    imc_disarm_line: int = 0
    imc_line_clear_at: float = 0.0


class _MockSource:
    """Synthetic, command-reactive traffic so the UI works without hardware."""

    def __init__(self, board_ids: tuple[int, ...]):
        self._t0 = time.time()
        self._seq = 0
        self._boards = {bid: _MockBoard(bid) for bid in board_ids}
        self._next_adc = 0.0
        self._next_hb = 0.0
        self._next_state = 0.0
        self._next_status = 0.0
        self._next_imc = 0.0
        self._next_fmc = 0.0
        self._next_fmc_baro = 0.0
        self._next_fmc_gps = 0.0
        self._next_pmb = 0.0
        self._next_epbstat = 0.0
        self._next_fmcaux = 0.0
        self._next_pmbchg = 0.0
        self._chg_allow = False     # PMB charging starts suspended (matches firmware)
        self._sent_initial = False
        self._pending: list[DecodedFrame] = []

    def _seq_next(self) -> int:
        self._seq = (self._seq + 1) & 0xFF
        return self._seq

    def _us(self) -> int:
        return int((time.time() - self._t0) * 1e6) & 0xFFFFFFFF

    def _frame(self, msg, bid, payload, channel=0) -> DecodedFrame:
        cid = pack_can_id(msg, BoardKind.EPB, bid, channel, 0, self._seq_next())
        return DecodedFrame(can_id=cid, data=payload)

    # ---- responses to commands from the UI ------------------------------
    def on_command(self, can_id: int, data: bytes) -> None:
        cid = CanId.from_int(can_id)
        b = self._boards.get(cid.board_id)
        if cid.msg == MsgType.DISCOVERY_REQ:
            for bid in self._boards:
                self._pending.append(self._announce(bid))
            self._pending.append(self._heartbeat(BoardKind.FMC, 0))
            self._pending.append(self._pmb_announce())
            return
        if cid.msg == MsgType.PMB_CHG_EN and len(data) >= 1:
            self._chg_allow = (data[0] != 0)
            self._pending.append(self._pmb_charger(time.time() - self._t0))
            return
        if b is None:
            return
        if cid.msg == MsgType.PWM_SET and len(data) >= struct.calcsize(PWM_SET_FMT):
            duty, period, _ = struct.unpack(PWM_SET_FMT, data[:8])
            if period:
                b.period = period
            ch = min(cid.channel, 1)
            b.pulse[ch] = int(round(duty / 32767 * b.period))
            self._pending.append(self._act_state(b, ch))
        elif cid.msg == MsgType.LOAD_SW_SET and len(data) >= struct.calcsize(LOAD_SW_SET_FMT):
            enable, _, _, _ = struct.unpack(LOAD_SW_SET_FMT, data[:8])
            ch = min(cid.channel, 1)
            b.load[ch] = 1 if enable else 0
            self._pending.append(self._act_state(b, ch))
        elif cid.msg == MsgType.ACTUATOR_QUERY:
            ch = min(cid.channel, 1)
            self._pending.append(self._act_state(b, ch))
        elif cid.msg == MsgType.ACTUATOR_FAILSAFE:
            b.pulse = [1500, 1500]; b.load = [0, 0]
            self._pending.append(self._act_state(b, 0))
            self._pending.append(self._act_state(b, 1))
        elif cid.msg == MsgType.IGN_ARM:
            pulse_ms = 250
            if len(data) >= struct.calcsize(IMC_CMD_FMT):
                pulse_ms, _, _, _ = struct.unpack(IMC_CMD_FMT, data[:8])
            b.imc_armed = 1
            b.imc_arm_line = 1
            b.imc_line_clear_at = time.time() + (pulse_ms / 1000.0 if pulse_ms else 0.0)
            self._pending.append(self._imc_status(b))
        elif cid.msg == MsgType.IGN_DISARM:
            pulse_ms = 250
            if len(data) >= struct.calcsize(IMC_CMD_FMT):
                pulse_ms, _, _, _ = struct.unpack(IMC_CMD_FMT, data[:8])
            b.imc_armed = 0
            b.imc_disarm_line = 1
            b.imc_line_clear_at = time.time() + (pulse_ms / 1000.0 if pulse_ms else 0.0)
            self._pending.append(self._imc_status(b))

    # ---- synthetic frame builders --------------------------------------
    def _announce(self, bid: int) -> DecodedFrame:
        payload = struct.pack(ANNOUNCE_FMT, BoardKind.EPB, bid, 2, 4,
                              (0 << 8) | 3, CAP_PWM | CAP_LOAD_SW | CAP_CURRENT, 0)
        return self._frame(MsgType.DISCOVERY_ANNOUNCE, bid, payload)

    def _heartbeat(self, kind, bid: int) -> DecodedFrame:
        payload = struct.pack(HEARTBEAT_FMT, int((time.time() - self._t0) * 1000), (0 << 8) | 3, bid, 0)
        cid = pack_can_id(MsgType.HEARTBEAT, kind, bid, 0, 0, self._seq_next())
        return DecodedFrame(can_id=cid, data=payload)

    def _adc(self, bid: int, t: float) -> DecodedFrame:
        base = (bid + 1) * 600
        v0 = int(base + 200 * math.sin(t * 0.8))
        v1 = int(base * 0.5 + 150 * math.sin(t * 0.8 + math.pi / 2))
        payload = struct.pack(ADC_SAMPLE_FMT, self._us(), v0, v1)
        return self._frame(MsgType.ADC_SAMPLE, bid, payload)

    def _act_state(self, b: _MockBoard, ch: int) -> DecodedFrame:
        payload = struct.pack(ACTUATOR_STATE_FMT, ch, b.load[ch], b.pulse[ch], b.period, 0, 0)
        return self._frame(MsgType.ACTUATOR_STATE, b.bid, payload, channel=ch)

    def _imc_status(self, b: _MockBoard) -> DecodedFrame:
        payload = struct.pack(IMC_STATUS_FMT, b.imc_armed, b.imc_arm_line, b.imc_disarm_line, 0, 0)
        return self._frame(MsgType.IMC_STATUS, b.bid, payload)

    def _sensor_status(self, bid: int) -> DecodedFrame:
        payload = struct.pack(SENSOR_STATUS_FMT, 0b0011, 0, 0, 0, 0)
        return self._frame(MsgType.SENSOR_STATUS, bid, payload)

    def _board_status(self, bid: int, t: float) -> DecodedFrame:
        # EPB bus V+I. On the real bench board the current-sense amp is
        # unpopulated, so model the ISENSE pins as noisy floats while the rail
        # voltages read sensibly. (vmon_8v4_mv, vmon_24v_mv, isns_8v4_ma, isns_24v_ma)
        v8 = int(8400 + 30 * math.sin(t * 0.8 + bid))
        v24 = int(24000 + 90 * math.sin(t * 0.6 + bid))
        noise8 = int(1500 + 1200 * math.sin(t * 7.3 + bid) * math.sin(t * 3.1))
        noise24 = int(1200 + 1000 * math.sin(t * 6.1 + bid) * math.cos(t * 2.7))
        payload = struct.pack(BOARD_STATUS_FMT, v8, v24, max(0, noise8), max(0, noise24))
        return self._frame(MsgType.BOARD_STATUS, bid, payload)

    def _time_sync(self) -> DecodedFrame:
        payload = struct.pack(TIME_SYNC_FMT, self._us(), 0)
        cid = pack_can_id(MsgType.TIME_SYNC, BoardKind.FMC, 0, 0, 0, self._seq_next())
        return DecodedFrame(can_id=cid, data=payload)

    # ---- synthetic FMC onboard-sensor frames (board_kind=FMC, id=0) ------
    def _fmc_frame(self, msg, payload, channel=0) -> DecodedFrame:
        cid = pack_can_id(msg, BoardKind.FMC, 0, channel, 0, self._seq_next())
        return DecodedFrame(can_id=cid, data=payload)

    def _fmc_sensors(self, t: float) -> list[DecodedFrame]:
        """A plausible at-rest IMU/mag/baro plus a slowly drifting GPS fix."""
        out: list[DecodedFrame] = []
        tms = self._us() // 1000 & 0xFFFF   # 16-bit ms acquisition stamp
        # IMU accel: ~1 g on Z (raw counts, 0.061 mg/LSB to 1 g ~= 16393) + wobble
        ax = int(120 * math.sin(t * 1.7)); ay = int(120 * math.cos(t * 1.3))
        az = int(16393 + 300 * math.sin(t * 0.9))
        out.append(self._fmc_frame(MsgType.FMC_IMU_ACCEL, struct.pack(FMC_VEC3_FMT, ax, ay, az, tms)))
        # IMU gyro: near zero (raw counts, 8.75 mdps/LSB) + small motion
        out.append(self._fmc_frame(MsgType.FMC_IMU_GYRO, struct.pack(
            FMC_VEC3_FMT, int(40 * math.sin(t * 2.1)), int(40 * math.sin(t * 1.1)), int(25 * math.cos(t * 0.7)), tms)))
        # High-g accel (ADXL375), centi-g: ~1 g on Z = 100 cg
        out.append(self._fmc_frame(MsgType.FMC_ACCEL_HG, struct.pack(
            FMC_VEC3_FMT, int(3 * math.sin(t)), int(3 * math.cos(t)), int(100 + 4 * math.sin(t * 0.5)), tms)))
        # Mag (milligauss): Earth field ~ 250-500 mG spread across axes
        out.append(self._fmc_frame(MsgType.FMC_MAG, struct.pack(
            FMC_VEC3_FMT, int(210 + 15 * math.sin(t * 0.4)), int(-140 + 15 * math.cos(t * 0.4)), int(380 + 10 * math.sin(t * 0.6)), tms)))
        return out

    def _fmc_baro(self, t: float) -> DecodedFrame:
        # ~101 kPa with a slow breathing drift; ~22 C.
        pa = int(101325 + 60 * math.sin(t * 0.3))
        return self._fmc_frame(MsgType.FMC_BARO, struct.pack(FMC_BARO_FMT, pa, 2200))

    def _fmc_gps(self) -> list[DecodedFrame]:
        # Toronto-ish fixed location with a tiny wander; healthy fix.
        t = time.time() - self._t0
        lat = int((43.6629 + 0.00002 * math.sin(t * 0.1)) * 1e7)
        lon = int((-79.3957 + 0.00002 * math.cos(t * 0.1)) * 1e7)
        pos = self._fmc_frame(MsgType.FMC_GPS_POS, struct.pack(FMC_GPS_POS_FMT, lat, lon))
        info = self._fmc_frame(MsgType.FMC_GPS_INFO, struct.pack(
            FMC_GPS_INFO_FMT, 96, 1, 11, 9, int(30 + 10 * math.sin(t * 0.2))))
        return [pos, info]

    def _fmc_health(self) -> DecodedFrame:
        # Mock: all sensors healthy (real IDs), GPS fix.
        payload = struct.pack(FMC_HEALTH_FMT, 0x6C, 0xE5, 0x30, 0x1F, 40961, 1, 11)
        return self._fmc_frame(MsgType.FMC_HEALTH, payload)

    def _fmc_temp(self, t: float) -> DecodedFrame:
        # Board thermistors (centi-C): H7 area ~31 C, power area ~43 C, drift.
        th7 = int(3100 + 120 * math.sin(t * 0.25))
        tpwr = int(4300 + 200 * math.sin(t * 0.2))
        return self._fmc_frame(MsgType.FMC_TEMP, struct.pack(FMC_TEMP_FMT, th7, tpwr, 0))

    def _fmc_sd(self, t: float) -> DecodedFrame:
        # state=3 LOGGING, no error, ~14.5 GB free, written grows with time.
        written_kb = int((time.time() - self._t0) * 4)   # ~4 KB/s of telemetry
        return self._fmc_frame(MsgType.FMC_SD_STATUS,
                               struct.pack(FMC_SD_STATUS_FMT, 3, 0, 14500, written_kb))

    def _fmc_radio(self, t: float) -> DecodedFrame:
        # flags = powered|enabled, full rate, counters grow.
        frames = int((time.time() - self._t0) * 60) & 0xFFFF
        tx_bytes = int((time.time() - self._t0) * 60 * 17)
        return self._fmc_frame(MsgType.FMC_RADIO_STATUS,
                               struct.pack(FMC_RADIO_STATUS_FMT, 0x03, 1, frames, tx_bytes))

    # ---- synthetic PMB telemetry (board_kind=PMB, id=0) -----------------
    def _pmb_frame(self, msg, payload) -> DecodedFrame:
        cid = pack_can_id(msg, BoardKind.PMB, 0, 0, 0, self._seq_next())
        return DecodedFrame(can_id=cid, data=payload)

    def _pmb(self, t: float) -> list[DecodedFrame]:
        out = []
        # plausible rails with a little load ripple
        v8 = int(8400 + 40 * math.sin(t * 0.9)); i8 = int(1500 + 400 * math.sin(t * 0.6) + 400)
        v24 = int(24000 + 120 * math.sin(t * 0.7)); i24 = int(900 + 300 * math.sin(t * 1.1) + 300)
        out.append(self._pmb_frame(MsgType.PMB_PWR, struct.pack(PMB_PWR_FMT, v8, max(0, i8), v24, max(0, i24))))
        # VMAIN ~ GSE 12V; battery 16.1V present; flags: buck+boost on, all PG, charger present
        flags = 0x01 | 0x02 | 0x04 | 0x08 | 0x10 | 0x20
        out.append(self._pmb_frame(MsgType.PMB_VMON, struct.pack(PMB_VMON_FMT, 12000, 16100, 11950, flags, 0)))
        # temps in centi-C: ambient ~26, buck ~48, boost ~41 with drift
        ta = int(2600 + 80 * math.sin(t * 0.3)); tb = int(4800 + 200 * math.sin(t * 0.5)); tc = int(4100 + 150 * math.sin(t * 0.4))
        out.append(self._pmb_frame(MsgType.PMB_TEMP, struct.pack(PMB_TEMP_FMT, ta, tb, tc, 0)))
        return out

    def _pmb_announce(self) -> DecodedFrame:
        payload = struct.pack(ANNOUNCE_FMT, BoardKind.PMB, 0, 0, 10, (0 << 8) | 3, 0, 0)
        return self._pmb_frame(MsgType.DISCOVERY_ANNOUNCE, payload)

    def _pmb_charger(self, t: float) -> DecodedFrame:
        # LTC4162 mock: present, VGSE pretended available; charges only when the
        # GUI has allowed it (mirrors the default-off firmware).
        vin_good = True
        charging = self._chg_allow and vin_good
        i_chg = int(110 + 15 * math.sin(t * 0.5)) if charging else 0   # ~111 mA trickle
        flags = CHG_FLAG_PRESENT
        if self._chg_allow: flags |= CHG_FLAG_ENABLED
        if vin_good:        flags |= CHG_FLAG_VIN_GOOD
        if charging:        flags |= CHG_FLAG_CHARGING
        state = 4 if charging else 2          # CC/CV vs suspended
        status = 5 if charging else 0         # constant-current vs off
        payload = struct.pack(PMB_CHARGER_FMT, i_chg, 16000, flags, state, status, 4)
        return self._pmb_frame(MsgType.PMB_CHARGER, payload)

    def tick(self) -> list[DecodedFrame]:
        now = time.time() - self._t0
        out: list[DecodedFrame] = []
        out.extend(self._pending)
        self._pending.clear()

        # auto-clear IMC pulse lines after their pulse window
        for b in self._boards.values():
            if (b.imc_arm_line or b.imc_disarm_line) and time.time() >= b.imc_line_clear_at:
                b.imc_arm_line = 0
                b.imc_disarm_line = 0
                out.append(self._imc_status(b))

        if not self._sent_initial:
            for bid in self._boards:
                out.append(self._announce(bid))
            out.append(self._heartbeat(BoardKind.FMC, 0))
            out.append(self._pmb_announce())
            self._sent_initial = True
            self._next_hb = now + 1.0
            self._next_adc = now + 0.005
            self._next_state = now + 0.25
            self._next_status = now + 1.0
            self._next_imc = now + 0.5
            return out

        if now >= self._next_adc:
            for bid in self._boards:
                out.append(self._adc(bid, now))
            self._next_adc = now + 0.005          # ~200 Hz/board mock stream

        if now >= self._next_state:
            for b in self._boards.values():
                out.append(self._act_state(b, 0))
                out.append(self._act_state(b, 1))
            self._next_state = now + 0.25

        if now >= self._next_imc:
            for b in self._boards.values():
                out.append(self._imc_status(b))
            self._next_imc = now + 0.5

        if now >= self._next_hb:
            out.append(self._heartbeat(BoardKind.FMC, 0))
            out.append(self._time_sync())
            for bid in self._boards:
                out.append(self._heartbeat(BoardKind.EPB, bid))
            self._next_hb = now + 1.0

        if now >= self._next_status:
            for bid in self._boards:
                out.append(self._sensor_status(bid))
            self._next_status = now + 1.0

        # FMC onboard sensors: inertial/mag ~50 Hz, baro ~10 Hz, GPS ~1 Hz.
        if now >= self._next_fmc:
            out.extend(self._fmc_sensors(now))
            self._next_fmc = now + 0.02
        if now >= self._next_fmc_baro:
            out.append(self._fmc_baro(now))
            self._next_fmc_baro = now + 0.1
        if now >= self._next_fmc_gps:
            out.extend(self._fmc_gps())
            out.append(self._fmc_health())
            self._next_fmc_gps = now + 1.0

        if now >= self._next_pmb:
            out.extend(self._pmb(now))
            self._next_pmb = now + 0.1     # 10 Hz PMB telemetry
            if int(now) != int(now - 0.1): # ~1 Hz PMB heartbeat
                out.append(self._heartbeat(BoardKind.PMB, 0))

        # EPB bus current/voltage at 10 Hz (matches the firmware cadence).
        if now >= self._next_epbstat:
            for bid in self._boards:
                out.append(self._board_status(bid, now))
            self._next_epbstat = now + 0.1

        # FMC temps / SD / radio status at ~1 Hz.
        if now >= self._next_fmcaux:
            out.append(self._fmc_temp(now))
            out.append(self._fmc_sd(now))
            out.append(self._fmc_radio(now))
            self._next_fmcaux = now + 1.0

        # PMB charger telemetry at 2 Hz.
        if now >= self._next_pmbchg:
            out.append(self._pmb_charger(now))
            self._next_pmbchg = now + 0.5

        return out


class SerialLink:
    def __init__(self, cfg: LinkConfig):
        self.cfg = cfg
        self.rx_queue: asyncio.Queue = asyncio.Queue(maxsize=8192)
        self._tx_queue: asyncio.Queue = asyncio.Queue(maxsize=256)
        self._parser = FrameParser()
        self._stop = False
        self._port_open = False
        self._port_name: Optional[str] = None
        self._mock: Optional[_MockSource] = None
        self._rx_bytes = 0
        self._tx_bytes = 0

    @property
    def status(self) -> dict:
        return {
            "port": self._port_name or "",
            "open": self._port_open,
            "mock": self._mock is not None,
            "rx_bytes": self._rx_bytes,
            "tx_bytes": self._tx_bytes,
            "decoded": self._parser.stats["decoded"],
            "dropped": self._parser.stats["dropped"],
        }

    async def send(self, can_id: int, data: bytes) -> None:
        # In mock mode, feed the command straight to the simulator so it can
        # react (and don't fill a TX queue nothing drains).
        if self._mock is not None:
            self._mock.on_command(can_id, bytes(data))
            self._tx_bytes += 1 + 2 + 4 + len(data) + 2
            return
        frame = encode_frame(can_id, data)
        await self._tx_queue.put(frame)

    async def run(self):
        if self.cfg.port == "MOCK":
            await self._run_mock()
            return

        loop = asyncio.get_running_loop()
        port = await loop.run_in_executor(None, self._open_port)
        if port is None:
            print("[serial_link] no port available, running in mock mode")
            await self._run_mock()
            return

        self._port_name = port.port
        self._port_open = True
        try:
            await asyncio.gather(self._reader(port), self._writer(port))
        finally:
            self._port_open = False
            try:
                port.close()
            except Exception:
                pass

    def _open_port(self) -> Optional[serial.Serial]:
        target = self.cfg.port
        if not target or target.lower() in ("auto", "autodetect"):
            candidates = []
            for p in serial.tools.list_ports.comports():
                desc = (p.description or "").lower()
                if any(k in desc for k in ("usb serial", "uart", "ch340", "ftdi", "cp210", "stm32", "stlink")):
                    candidates.append(p.device)
            if not candidates:
                return None
            target = candidates[0]
        # Retry once after a short pause: when reconnecting to the SAME port, the
        # OS / the previous link's reader thread may not have released it yet.
        for attempt in range(2):
            try:
                return serial.Serial(target, baudrate=self.cfg.baud, timeout=0.05)
            except (serial.SerialException, OSError) as e:
                if attempt == 0:
                    time.sleep(0.3)
                    continue
                print(f"[serial_link] could not open {target}: {e}")
                return None

    async def _reader(self, port: serial.Serial):
        loop = asyncio.get_running_loop()
        while not self._stop:
            try:
                first = await loop.run_in_executor(None, port.read, 1)
                if not first:
                    continue
                waiting = port.in_waiting
                if waiting:
                    rest = await loop.run_in_executor(None, port.read, waiting)
                    chunk = first + rest
                else:
                    chunk = first
            except (serial.SerialException, OSError):
                # Port went away (unplugged, or closed under us during a swap).
                # Exit cleanly; swap_link / run() owns bringing a link back up.
                break
            self._rx_bytes += len(chunk)
            frames = self._parser.feed(chunk)
            for f in frames:
                try:
                    self.rx_queue.put_nowait(f)
                except asyncio.QueueFull:
                    pass

    async def _writer(self, port: serial.Serial):
        loop = asyncio.get_running_loop()
        while not self._stop:
            frame = await self._tx_queue.get()
            try:
                await loop.run_in_executor(None, port.write, frame)
            except (serial.SerialException, OSError):
                break
            self._tx_bytes += len(frame)

    async def _run_mock(self):
        self._mock = _MockSource(self.cfg.mock_epb_ids)
        self._port_name = "MOCK"
        self._port_open = True
        try:
            while not self._stop:
                for f in self._mock.tick():
                    try:
                        self.rx_queue.put_nowait(f)
                    except asyncio.QueueFull:
                        pass
                await asyncio.sleep(0.005)
        finally:
            self._port_open = False
            self._mock = None

    def stop(self):
        self._stop = True
