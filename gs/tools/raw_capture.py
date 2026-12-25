"""Open a serial port and dump raw bytes for a fixed time window.

Usage:
    raw_capture.py COM3 --baud 115200 --seconds 5
"""
import argparse
import time
import sys

import serial


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("port")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("--seconds", type=float, default=5.0)
    args = ap.parse_args()

    s = serial.Serial(args.port, baudrate=args.baud, timeout=0.05)
    print(f"capturing from {args.port} for {args.seconds} s")
    t_end = time.time() + args.seconds
    total = bytearray()
    while time.time() < t_end:
        c = s.read(4096)
        if c:
            total.extend(c)
    s.close()

    print(f"total bytes: {len(total)}")
    # Dump first 256 bytes as canonical hex
    n = min(len(total), 512)
    for i in range(0, n, 16):
        row = total[i:i+16]
        hexpart = " ".join(f"{b:02x}" for b in row)
        ascii_part = "".join(chr(b) if 32 <= b < 127 else "." for b in row)
        print(f"{i:04x}  {hexpart:<48}  {ascii_part}")

    # Find every 0xAA byte and look at the next few bytes
    pos = []
    for i, b in enumerate(total):
        if b == 0xAA:
            pos.append(i)
    print(f"\n0xAA byte positions (first 16): {pos[:16]}")
    print(f"total 0xAA occurrences: {len(pos)}")

    # Show what follows the first few 0xAA bytes
    for p in pos[:8]:
        sample = total[p:p+18]
        print(f"  @{p}: " + " ".join(f"{b:02x}" for b in sample))


if __name__ == "__main__":
    sys.exit(main())
