"""Python mirror of shared/protocol/rt_proto.h.

Every wire-format constant and packed struct here matches the C header
byte-for-byte. If you change one side, change the other.
"""
from __future__ import annotations

import struct
from dataclasses import dataclass
from enum import IntEnum
from typing import Optional


PROTO_VERSION_MAJOR = 0
PROTO_VERSION_MINOR = 3


class BoardKind(IntEnum):
    GS = 0
    FMC = 1
    EPB = 2
    IMC = 3
    RAB = 4
    PMB = 5


class MsgType(IntEnum):
    # liveness / discovery
    HEARTBEAT = 0x01
    DISCOVERY_REQ = 0x02
    DISCOVERY_ANNOUNCE = 0x03
    TIME_SYNC = 0x04

    # actuators
    PWM_SET = 0x10
    LOAD_SW_SET = 0x11
    ACTUATOR_QUERY = 0x12
    ACTUATOR_CONFIG = 0x13
    ACTUATOR_STATE = 0x14
    ACTUATOR_FAILSAFE = 0x1F

    # sensors
    ADC_BURST = 0x20
    SENSOR_STATUS = 0x21
    BOARD_STATUS = 0x22
    ADC_SAMPLE = 0x23

    # FMC onboard sensors (FMC to GS). Wire carries compact ints; the server
    # scales them to engineering units (see server.py post-process).
    FMC_IMU_ACCEL = 0x24    # 3x int16 raw LSM6DSOX accel counts
    FMC_IMU_GYRO = 0x25     # 3x int16 raw LSM6DSOX gyro counts
    FMC_ACCEL_HG = 0x26     # 3x int16 ADXL375 centi-g
    FMC_MAG = 0x27          # 3x int16 MMC5983MA milligauss
    FMC_BARO = 0x28         # int32 pressure_pa, int16 temp_cc
    FMC_GPS_POS = 0x29      # int32 lat_1e7, int32 lon_1e7
    FMC_GPS_INFO = 0x2A     # int16 alt_m, u8 fix, u8 sats, u16 hdop_x10, u16 speed_cms
    FMC_HEALTH = 0x2B       # per-sensor presence/ID beacon

    # PMB power-management telemetry (PMB to FMC bridge to GS)
    PMB_PWR = 0x2C          # 8V4/24V0 rail voltage+current
    PMB_VMON = 0x2D         # VMAIN/VBATT/VGSE + flags
    PMB_TEMP = 0x2E         # ambient/buck/boost temps
    FMC_TEMP = 0x2F         # FMC board NTC temperatures (H7 / power area)
    PMB_CHARGER = 0x39      # LTC4162 charge current + state
    PMB_CHG_EN = 0x3A       # GS to PMB: allow / suspend charging

    # ignition (IMC) / recovery
    IGN_ARM = 0x30          # GS to EPB: pulse IMC arm line
    IGN_FIRE = 0x31
    IGN_DISARM = 0x32       # GS to EPB: pulse IMC disarm line
    IMC_STATUS = 0x33       # EPB to GS: rt_imc_status_t

    # FMC peripheral status (FMC to GS) + buzzer melody downlink (GS to FMC)
    FMC_SD_STATUS = 0x34    # SD-card logger state
    FMC_RADIO_STATUS = 0x35 # RFD900x mirror state
    FMC_BUZZER = 0x36       # GS to FMC: melody note stream

    RECOVERY_ARM = 0x37
    RECOVERY_DEPLOY = 0x38

    # debug / acks
    DEBUG_LOG = 0x3E
    ACK = 0x3F


# Capability bits used in announce / actuator config payloads.
CAP_PWM = 1 << 0
CAP_LOAD_SW = 1 << 1
CAP_CURRENT = 1 << 2


# ---- CAN ID pack / unpack -------------------------------------------------

@dataclass(frozen=True)
class CanId:
    msg: int
    kind: int
    board_id: int
    channel: int
    flags: int
    seq: int

    @classmethod
    def from_int(cls, raw: int) -> "CanId":
        return cls(
            msg=(raw >> 23) & 0x3F,
            kind=(raw >> 20) & 0x07,
            board_id=(raw >> 17) & 0x07,
            channel=(raw >> 11) & 0x3F,
            flags=(raw >> 8) & 0x07,
            seq=raw & 0xFF,
        )

    def to_int(self) -> int:
        return (
            ((self.msg & 0x3F) << 23)
            | ((self.kind & 0x07) << 20)
            | ((self.board_id & 0x07) << 17)
            | ((self.channel & 0x3F) << 11)
            | ((self.flags & 0x07) << 8)
            | (self.seq & 0xFF)
        )


def pack_can_id(msg: int, kind: int, board_id: int = 0,
                channel: int = 0, flags: int = 0, seq: int = 0) -> int:
    return CanId(msg, kind, board_id, channel, flags, seq).to_int()


# ---- Payload structs ------------------------------------------------------

# Heartbeat: uint32 uptime_ms, uint16 fw_version, u8 board_id, u8 flags
HEARTBEAT_FMT = "<IHBB"

# Announce: u8 board_kind, u8 board_id, u8 num_channels, u8 num_sensors,
#           uint16 fw_version, u8 caps_mask, u8 reserved
ANNOUNCE_FMT = "<BBBBHBB"

# PWM set: uint16 duty_q15, uint16 period_us, uint32 reserved
PWM_SET_FMT = "<HHI"

# Load sw set: u8 enable, u8 reserved8, uint16 hold_ms, uint32 reserved32
LOAD_SW_SET_FMT = "<BBHI"

# Actuator config: u8 channel_idx, u8 caps, u8 safe_state, u8 reserved, char[4] short_name
ACTUATOR_CONFIG_FMT = "<BBBB4s"

# Actuator state: u8 channel_idx, u8 load_sw_on, uint16 pulse_us, uint16 period_us,
#                 u8 fault_bits, u8 reserved
ACTUATOR_STATE_FMT = "<BBHHBB"

# ADC burst: 4 x int16 (legacy, untimestamped)
ADC_BURST_FMT = "<4h"

# Time sync: uint32 t_us, uint32 reserved
TIME_SYNC_FMT = "<II"

# ADC sample: uint32 t_us, int16 ch0, int16 ch1  (one stamped 2-channel sample)
ADC_SAMPLE_FMT = "<Ihh"

# FMC onboard sensors (mirror rt_fmc_* structs in rt_proto.h).
FMC_VEC3_FMT = "<3hH"         # int16 x,y,z + uint16 t_ms (accel/gyro/mag; unit per msg)
FMC_BARO_FMT = "<ih"         # int32 pressure_pa, int16 temp_cc
FMC_GPS_POS_FMT = "<ii"      # int32 lat_1e7, int32 lon_1e7
FMC_GPS_INFO_FMT = "<hBBHH"  # int16 alt_m, u8 fix, u8 sats, u16 hdop_x10, u16 speed_cms
FMC_HEALTH_FMT = "<BBBBHBB"  # imu_id, accel_id, mag_id, present_mask, baro_c1, gps_fix, gps_sats

# PMB telemetry (mirror rt_pmb_* in rt_proto.h)
PMB_PWR_FMT = "<HHHH"        # v_8v4_mv, i_8v4_ma, v_24v0_mv, i_24v0_ma
PMB_VMON_FMT = "<HHHBB"      # v_main_mv, v_batt_mv, v_gse_mv, flags, reserved
PMB_TEMP_FMT = "<hhhH"       # temp_amb_cc, temp_buck_cc, temp_boost_cc, reserved

# PMB charger (mirror rt_pmb_charger_t):
#   int16 i_chg_ma, uint16 v_bat_mv, u8 flags, u8 state, u8 status, u8 cells
PMB_CHARGER_FMT = "<hHBBBB"
PMB_CHG_EN_FMT = "<BBB5x"    # u8 enable, u8 i_setting, u8 v_setting + 5 reserved

# Charger flag bits (mirror RT_CHG_FLAG_*)
CHG_FLAG_PRESENT = 1 << 0
CHG_FLAG_ENABLED = 1 << 1
CHG_FLAG_VIN_GOOD = 1 << 2
CHG_FLAG_CHARGING = 1 << 3

# Compacted LTC4162 state / status codes (set in pmb charger.c)
CHARGER_STATE_NAMES = {
    0: "off", 1: "bat-detect", 2: "suspended", 3: "precharge", 4: "CC/CV",
    5: "ntc-pause", 6: "timer-term", 7: "full", 8: "max-time-fault",
    9: "bat-missing", 10: "bat-short",
}
CHARGE_STATUS_NAMES = {
    0: "off", 1: "ilim", 2: "thermal", 3: "vin-uvcl", 4: "iin-limit",
    5: "const-current", 6: "const-voltage",
}

# PMB status flag bits (mirror RT_PMB_FLAG_*)
PMB_FLAG_BUCK_ON = 1 << 0
PMB_FLAG_BOOST_ON = 1 << 1
PMB_FLAG_PG_3V3 = 1 << 2
PMB_FLAG_PG_8V4 = 1 << 3
PMB_FLAG_PG_24V0 = 1 << 4
PMB_FLAG_CHARGER = 1 << 5
PMB_FLAG_BATT_SRC = 1 << 6

# Board status (EPB bus V+I, mirror rt_board_status_t):
#   u16 vmon_8v4_mv, u16 vmon_24v_mv, u16 isense_8v4_ma, u16 isense_24v_ma
BOARD_STATUS_FMT = "<HHHH"

# FMC board temps (mirror rt_fmc_temp_t): int16 temp_h7_cc, int16 temp_pwr_cc, u32 reserved
FMC_TEMP_FMT = "<hhI"

# FMC SD status (mirror rt_fmc_sd_status_t): u8 state, u8 err, u16 free_mb, u32 written_kb
FMC_SD_STATUS_FMT = "<BBHI"

# FMC RFD900x radio status (mirror rt_fmc_radio_status_t):
#   u8 flags, u8 every_n, u16 tx_frames, u32 tx_bytes
FMC_RADIO_STATUS_FMT = "<BBHI"

# FMC buzzer command (mirror rt_fmc_buzzer_t):
#   u8 op, u8 idx, u16 freq_hz, u16 dur_ms, u16 reserved
FMC_BUZZER_FMT = "<BBHHH"

# SD logger states (mirror RT_SD_STATE_*)
SD_STATE_NAMES = {0: "absent", 1: "no-fs", 2: "mounted", 3: "logging", 4: "error"}

# RFD900x status flag bits (mirror RT_RFD_FLAG_*)
RFD_FLAG_POWERED = 1 << 0
RFD_FLAG_ENABLED = 1 << 1

# Buzzer command ops (mirror RT_BUZZER_OP_*)
BUZZER_OP_BEGIN = 0
BUZZER_OP_NOTE = 1
BUZZER_OP_PLAY = 2
BUZZER_OP_STOP = 3

# Sensor status: u8 connected_mask, u8 saturated_mask, u8 error_mask,
#                u8 reserved, uint32 reserved32
SENSOR_STATUS_FMT = "<BBBBI"

# IMC command: uint16 pulse_ms, u8 reserved8, u8 reserved8b, uint32 reserved32
IMC_CMD_FMT = "<HBBI"

# IMC status: u8 armed, u8 arm_line, u8 disarm_line, u8 flags, uint32 reserved
IMC_STATUS_FMT = "<BBBBI"


def unpack_payload(msg: int, data: bytes) -> Optional[dict]:
    """Return a dict of decoded fields, or None if the msg isn't recognised."""
    try:
        m = MsgType(msg)
    except ValueError:
        return None
    if m == MsgType.HEARTBEAT and len(data) >= struct.calcsize(HEARTBEAT_FMT):
        uptime, fw, bid, flags = struct.unpack(HEARTBEAT_FMT, data[:8])
        return {
            "uptime_ms": uptime, "fw_version": fw,
            "board_id": bid, "flags": flags,
        }
    if m == MsgType.DISCOVERY_ANNOUNCE and len(data) >= struct.calcsize(ANNOUNCE_FMT):
        kind, bid, nch, nse, fw, caps, _ = struct.unpack(ANNOUNCE_FMT, data[:8])
        return {
            "board_kind": kind, "board_id": bid,
            "num_channels": nch, "num_sensors": nse,
            "fw_version": fw, "caps_mask": caps,
        }
    if m == MsgType.ACTUATOR_CONFIG and len(data) >= struct.calcsize(ACTUATOR_CONFIG_FMT):
        ch, caps, safe, _, name = struct.unpack(ACTUATOR_CONFIG_FMT, data[:8])
        return {
            "channel_idx": ch, "caps": caps, "safe_state": safe,
            "short_name": name.decode("ascii", errors="replace").rstrip("\x00"),
        }
    if m == MsgType.ACTUATOR_STATE and len(data) >= struct.calcsize(ACTUATOR_STATE_FMT):
        ch, on, pulse, period, faults, _ = struct.unpack(ACTUATOR_STATE_FMT, data[:8])
        return {
            "channel_idx": ch, "load_sw_on": on,
            "pulse_us": pulse, "period_us": period, "fault_bits": faults,
        }
    if m == MsgType.ADC_BURST and len(data) >= struct.calcsize(ADC_BURST_FMT):
        c0, c1, c2, c3 = struct.unpack(ADC_BURST_FMT, data[:8])
        return {"ch": [c0, c1, c2, c3]}
    if m == MsgType.ADC_SAMPLE and len(data) >= struct.calcsize(ADC_SAMPLE_FMT):
        t_us, c0, c1 = struct.unpack(ADC_SAMPLE_FMT, data[:8])
        return {"t_us": t_us, "ch": [c0, c1]}
    if m in (MsgType.FMC_IMU_ACCEL, MsgType.FMC_IMU_GYRO,
             MsgType.FMC_ACCEL_HG, MsgType.FMC_MAG) \
            and len(data) >= struct.calcsize(FMC_VEC3_FMT):
        x, y, z, t_ms = struct.unpack(FMC_VEC3_FMT, data[:8])
        return {"axes": [x, y, z], "t_ms": t_ms}
    if m == MsgType.FMC_BARO and len(data) >= struct.calcsize(FMC_BARO_FMT):
        pressure_pa, temp_cc = struct.unpack(FMC_BARO_FMT, data[:6])
        return {"pressure_pa": pressure_pa, "temp_cc": temp_cc}
    if m == MsgType.FMC_GPS_POS and len(data) >= struct.calcsize(FMC_GPS_POS_FMT):
        lat_1e7, lon_1e7 = struct.unpack(FMC_GPS_POS_FMT, data[:8])
        return {"lat_1e7": lat_1e7, "lon_1e7": lon_1e7}
    if m == MsgType.FMC_GPS_INFO and len(data) >= struct.calcsize(FMC_GPS_INFO_FMT):
        alt_m, fix, sats, hdop_x10, speed_cms = struct.unpack(FMC_GPS_INFO_FMT, data[:8])
        return {"alt_m": alt_m, "fix": fix, "sats": sats,
                "hdop_x10": hdop_x10, "speed_cms": speed_cms}
    if m == MsgType.FMC_HEALTH and len(data) >= struct.calcsize(FMC_HEALTH_FMT):
        imu, accel, mag, present, baro_c1, gfix, gsats = struct.unpack(FMC_HEALTH_FMT, data[:8])
        return {"imu_id": imu, "accel_id": accel, "mag_id": mag,
                "present_mask": present, "baro_c1": baro_c1,
                "gps_fix": gfix, "gps_sats": gsats}
    if m == MsgType.PMB_PWR and len(data) >= struct.calcsize(PMB_PWR_FMT):
        v8, i8, v24, i24 = struct.unpack(PMB_PWR_FMT, data[:8])
        return {"v_8v4_mv": v8, "i_8v4_ma": i8, "v_24v0_mv": v24, "i_24v0_ma": i24}
    if m == MsgType.PMB_VMON and len(data) >= struct.calcsize(PMB_VMON_FMT):
        vmain, vbatt, vgse, flags, _ = struct.unpack(PMB_VMON_FMT, data[:8])
        return {"v_main_mv": vmain, "v_batt_mv": vbatt, "v_gse_mv": vgse, "flags": flags}
    if m == MsgType.PMB_TEMP and len(data) >= struct.calcsize(PMB_TEMP_FMT):
        ta, tb, tc, _ = struct.unpack(PMB_TEMP_FMT, data[:8])
        return {"temp_amb_cc": ta, "temp_buck_cc": tb, "temp_boost_cc": tc}
    if m == MsgType.PMB_CHARGER and len(data) >= struct.calcsize(PMB_CHARGER_FMT):
        i_chg, v_bat, flags, state, status, cells = struct.unpack(PMB_CHARGER_FMT, data[:8])
        return {"i_chg_ma": i_chg, "v_bat_mv": v_bat, "flags": flags,
                "state": state, "status": status, "cells": cells}
    if m == MsgType.BOARD_STATUS and len(data) >= struct.calcsize(BOARD_STATUS_FMT):
        v8, v24, i8, i24 = struct.unpack(BOARD_STATUS_FMT, data[:8])
        return {"vmon_8v4_mv": v8, "vmon_24v_mv": v24,
                "isense_8v4_ma": i8, "isense_24v_ma": i24}
    if m == MsgType.FMC_TEMP and len(data) >= struct.calcsize(FMC_TEMP_FMT):
        t_h7, t_pwr, _ = struct.unpack(FMC_TEMP_FMT, data[:8])
        return {"temp_h7_cc": t_h7, "temp_pwr_cc": t_pwr}
    if m == MsgType.FMC_SD_STATUS and len(data) >= struct.calcsize(FMC_SD_STATUS_FMT):
        state, err, free_mb, written_kb = struct.unpack(FMC_SD_STATUS_FMT, data[:8])
        return {"state": state, "err": err, "free_mb": free_mb, "written_kb": written_kb}
    if m == MsgType.FMC_RADIO_STATUS and len(data) >= struct.calcsize(FMC_RADIO_STATUS_FMT):
        flags, every_n, tx_frames, tx_bytes = struct.unpack(FMC_RADIO_STATUS_FMT, data[:8])
        return {"flags": flags, "every_n": every_n,
                "tx_frames": tx_frames, "tx_bytes": tx_bytes}
    if m == MsgType.TIME_SYNC and len(data) >= struct.calcsize(TIME_SYNC_FMT):
        t_us, _ = struct.unpack(TIME_SYNC_FMT, data[:8])
        return {"t_us": t_us}
    if m == MsgType.SENSOR_STATUS and len(data) >= struct.calcsize(SENSOR_STATUS_FMT):
        conn, sat, err, _, _ = struct.unpack(SENSOR_STATUS_FMT, data[:8])
        return {
            "connected_mask": conn,
            "saturated_mask": sat,
            "error_mask": err,
        }
    if m == MsgType.IMC_STATUS and len(data) >= struct.calcsize(IMC_STATUS_FMT):
        armed, arm_line, disarm_line, flags, _ = struct.unpack(IMC_STATUS_FMT, data[:8])
        return {
            "armed": armed,
            "arm_line": arm_line,
            "disarm_line": disarm_line,
            "flags": flags,
        }
    return {"raw_hex": data.hex()}


def pack_pwm_set(duty_q15: int, period_us: int = 0) -> bytes:
    return struct.pack(PWM_SET_FMT, duty_q15 & 0xFFFF, period_us & 0xFFFF, 0)


def pack_load_sw_set(enable: bool, hold_ms: int = 0) -> bytes:
    return struct.pack(LOAD_SW_SET_FMT, 1 if enable else 0, 0, hold_ms & 0xFFFF, 0)


def pack_imc_cmd(pulse_ms: int = 0) -> bytes:
    """Arm/disarm command payload. pulse_ms = 0 latches the line (level mode)."""
    return struct.pack(IMC_CMD_FMT, pulse_ms & 0xFFFF, 0, 0, 0)


def pack_buzzer(op: int, idx: int = 0, freq_hz: int = 0, dur_ms: int = 0) -> bytes:
    """Buzzer melody command payload (GS to FMC). See FMC_BUZZER_FMT."""
    return struct.pack(FMC_BUZZER_FMT, op & 0xFF, idx & 0xFF,
                       freq_hz & 0xFFFF, dur_ms & 0xFFFF, 0)


def pack_pmb_chg_en(enable: bool, i_setting: int = 0xFF, v_setting: int = 0xFF) -> bytes:
    """PMB charger command (GS to PMB): allow/suspend + optional charge
    current/voltage DAC codes (0..31). 0xFF leaves a setting unchanged."""
    return struct.pack(PMB_CHG_EN_FMT, 1 if enable else 0,
                       i_setting & 0xFF, v_setting & 0xFF)


# LTC4162 DAC code to/from engineering unit helpers (RSNSB = 10 mOhm on the PMB).
def chg_isetting_to_ma(setting: int) -> int:
    return round((setting + 1) * 111.25)           # (s+1)/32 * 35.6mV/Rsnsb

def chg_ma_to_isetting(ma: float) -> int:
    return max(0, min(31, round(ma / 111.25) - 1))

def chg_vsetting_to_vcell(setting: int) -> float:
    return round(3.8125 + setting * 0.0125, 4)     # Li-ion volts per cell

def chg_vcell_to_vsetting(vcell: float) -> int:
    return max(0, min(31, round((vcell - 3.8125) / 0.0125)))


# ---- RS-422 framing -------------------------------------------------------

RS422_MAGIC = 0xAA
RS422_PAYLOAD_MAX = 4 + 8


def crc16_ccitt_false(data: bytes) -> int:
    crc = 0xFFFF
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            if crc & 0x8000:
                crc = ((crc << 1) ^ 0x1021) & 0xFFFF
            else:
                crc = (crc << 1) & 0xFFFF
    return crc


def encode_frame(can_id: int, data: bytes) -> bytes:
    """Build a wire frame ready to ship over the RS-422 link."""
    if len(data) > 8:
        raise ValueError("CAN data must be 0..8 bytes")
    payload = (can_id & 0xFFFFFFFF).to_bytes(4, "little") + bytes(data)
    plen = len(payload)
    header = bytes([plen & 0xFF, (plen >> 8) & 0xFF])
    crc = crc16_ccitt_false(header + payload)
    return (
        bytes([RS422_MAGIC])
        + header
        + payload
        + bytes([crc & 0xFF, (crc >> 8) & 0xFF])
    )


@dataclass
class DecodedFrame:
    can_id: int
    data: bytes


class FrameParser:
    """Byte-stream decoder mirroring the FMC's framing state machine."""

    def __init__(self):
        self._state = "WAIT_MAGIC"
        self._need = 0
        self._buf = bytearray()
        self._crc_lo = 0
        self._frames_dropped = 0
        self._frames_decoded = 0

    @property
    def stats(self) -> dict:
        return {"decoded": self._frames_decoded, "dropped": self._frames_dropped}

    def feed(self, chunk: bytes) -> list[DecodedFrame]:
        out: list[DecodedFrame] = []
        for b in chunk:
            f = self._step(b)
            if f is not None:
                out.append(f)
        return out

    def _step(self, b: int) -> Optional[DecodedFrame]:
        s = self._state
        if s == "WAIT_MAGIC":
            if b == RS422_MAGIC:
                self._state = "WAIT_LEN_LO"
            return None
        if s == "WAIT_LEN_LO":
            self._need = b
            self._state = "WAIT_LEN_HI"
            return None
        if s == "WAIT_LEN_HI":
            self._need |= b << 8
            if self._need < 4 or self._need > RS422_PAYLOAD_MAX:
                self._reset()
                self._frames_dropped += 1
                return None
            self._buf = bytearray()
            self._state = "READ_PAYLOAD"
            return None
        if s == "READ_PAYLOAD":
            self._buf.append(b)
            if len(self._buf) == self._need:
                self._state = "WAIT_CRC_LO"
            return None
        if s == "WAIT_CRC_LO":
            self._crc_lo = b
            self._state = "WAIT_CRC_HI"
            return None
        if s == "WAIT_CRC_HI":
            crc_rx = self._crc_lo | (b << 8)
            hdr = bytes([self._need & 0xFF, (self._need >> 8) & 0xFF])
            payload = bytes(self._buf)
            crc_calc = crc16_ccitt_false(hdr + payload)
            self._reset()
            if crc_rx != crc_calc:
                self._frames_dropped += 1
                return None
            can_id = int.from_bytes(payload[:4], "little")
            data = payload[4:]
            self._frames_decoded += 1
            return DecodedFrame(can_id=can_id, data=data)
        return None

    def _reset(self):
        self._state = "WAIT_MAGIC"
        self._need = 0
        self._buf = bytearray()
