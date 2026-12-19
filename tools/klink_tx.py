#!/usr/bin/env python3
"""Build (and optionally transmit via HackRF One) K-Link 868 MHz frames with the exact verified wire format:
  preamble (36 syms 10...) + sync (111) + Manchester(hdr + body + 0x01) + postamble (11111)

Usage (set your own 24-bit RF IDs via env KLEREO_SRC/KLEREO_DST or --src/--dst):
  export KLEREO_SRC=112233   # Connect / gateway RF ID (example)
  export KLEREO_DST=AABBCC   # Kompact M9 RF ID (example)

  # Build .cs8 file:
  python3 klink_tx.py [--src 112233 --dst AABBCC] light_on  out.cs8 [cnt] [fs]
  python3 klink_tx.py [--src 112233 --dst AABBCC] light_off out.cs8 [cnt] [fs]
  python3 klink_tx.py pump_speed1|pump_speed2|pump_speed3|pump_speed4|pump_auto|pump_off out.cs8 [cnt] [fs]
  python3 klink_tx.py read_out0 out.cs8 [cnt] [fs]

  # Direct TX via HackRF One (3x repeats with 350 ms spacing):
  python3 klink_tx.py --tx set_redox 710
  python3 klink_tx.py --tx set_ph 7.3
  python3 klink_tx.py --tx set_param_f32 0x0E 710.0
  python3 klink_tx.py --tx set_extra_u8 0x0012 35
  python3 klink_tx.py --tx trait_hold 0
  python3 klink_tx.py --tx set_auto_off 0 240
  python3 klink_tx.py --tx set_plages 5 000000000000000000000000
  python3 klink_tx.py --tx set_clock
  python3 klink_tx.py --tx light_on
"""
import datetime
import os
import struct
import subprocess
import sys
import tempfile
import numpy as np

SR = 15625.0
DEV = 19600.0  # Hz (measured on the M9 and the Connect: ±19.6 kHz)
DEFAULT_F_OFF = 250_000.0  # LO=868.000 MHz -> RF=868.250 MHz (avoids HackRF TX DC LO leakage)

# Chemical dosing outputs protected against accidental writes
CHEM_OUTPUTS = {2, 3, 8, 15}


def parse_rf_addr(val: str, name: str) -> bytes:
    cleaned = val.strip().lower().removeprefix("0x").replace(":", "").replace(" ", "").replace("-", "")
    if len(cleaned) != 6:
        raise ValueError(f"{name} must be a 3-byte (6 hex digits) RF address (e.g. AABBCC), got {val!r}")
    return bytes.fromhex(cleaned)


def cksum(b: bytes) -> int:
    return (0xFF - (sum(b) & 0xFF)) & 0xFF


def build_frame(body_no_ck: bytes, src: bytes, dst: bytes) -> bytes:
    body = body_no_ck + bytes([cksum(body_no_ck)])
    hdr_no_ck = bytes([0xF5]) + src + bytes([0x87]) + dst + bytes([len(body), 0x00, 0x43])
    hdr = hdr_no_ck + bytes([cksum(hdr_no_ck)])
    return hdr + body + bytes([0x01])


def modulate_frame(frame_bytes: bytes, fs: float = 2_000_000.0, f_offset: float = DEFAULT_F_OFF, amp: float = 120.0) -> np.ndarray:
    syms = [1, 0] * 18 + [1, 1, 1]
    for byte in frame_bytes:
        for i in range(7, -1, -1):
            syms += [0, 1] if (byte >> i) & 1 else [1, 0]
    syms += [1, 1, 1, 1, 1]  # 5 high symbols EOP (~0.32 ms)
    syms_arr = np.array(syms, dtype=np.float64)

    sps = fs / SR
    n = int(round(len(syms_arr) * sps))
    idx = np.clip((np.arange(n) / sps).astype(int), 0, len(syms_arr) - 1)
    inst_f = f_offset + np.where(syms_arr[idx] > 0, DEV, -DEV)
    phase = 2.0 * np.pi * np.cumsum(inst_f) / fs

    iq = np.empty(n * 2, dtype=np.int8)
    iq[0::2] = np.clip(np.round(amp * np.cos(phase)), -127, 127).astype(np.int8)
    iq[1::2] = np.clip(np.round(amp * np.sin(phase)), -127, 127).astype(np.int8)
    return iq


def build_body(cmd: str, args: list[str], cnt: int) -> bytes:
    c = cnt & 0xFF
    if cmd == "light_on":
        return bytes([0x5A, c, 0x07, 0x21, 0x00, 0x10, 0xC0, 0x00, 0x00, 0x00, 0x00])
    if cmd == "light_off":
        return bytes([0x5A, c, 0x07, 0x21, 0x00, 0x00, 0xC0, 0x00, 0x00, 0x00, 0x00])
    if cmd in ("pump_speed1", "pump_speed2", "pump_speed3", "pump_speed4"):
        spd = int(cmd[-1])
        return bytes([0x5A, c, 0x07, 0x21, 0x01, (spd << 4) | 0x00, 0xC0, 0x00, 0x00, 0x00, 0x00])
    if cmd == "pump_auto":
        return bytes([0x5A, c, 0x07, 0x21, 0x01, 0x23, 0xC0, 0x00, 0x00, 0x00, 0x00])
    if cmd == "pump_off":
        return bytes([0x5A, c, 0x07, 0x21, 0x01, 0x00, 0xC0, 0x00, 0x00, 0x00, 0x00])
    if cmd == "read_out0":
        return bytes([0x5A, c, 0x01, 0x1E, 0x00])
    if cmd == "set_redox":
        val = float(args[0])
        if not (200.0 <= val <= 1000.0):
            raise ValueError(f"ConsigneRedox out of safe range [200..1000]: {val}")
        return bytes([0x5A, c, 0x06, 0x14, 0x0E, 0x04]) + struct.pack("<f", val)
    if cmd == "set_ph":
        val = float(args[0])
        if not (6.0 <= val <= 8.5):
            raise ValueError(f"ConsignePH out of safe range [6.0..8.5]: {val}")
        return bytes([0x5A, c, 0x06, 0x14, 0x0A, 0x04]) + struct.pack("<f", val)
    if cmd == "set_param_f32":
        off = int(args[0], 0) & 0xFF
        val = float(args[1])
        return bytes([0x5A, c, 0x06, 0x14, off, 0x04]) + struct.pack("<f", val)
    if cmd == "set_extra_u8":
        off = int(args[0], 0)
        if not (0 <= off <= 0x00FF):
            raise ValueError(f"ExtraParams write offset must be 0..0xFF, got 0x{off:X}")
        val = int(args[1], 0) & 0xFF
        return bytes([0x5A, c, 0x04, 0x5D, off & 0xFF, (off >> 8) & 0xFF, 0x01, val])
    if cmd == "trait_hold":
        hours = int(args[0], 0) & 0xFF
        if len(args) > 1:
            target = int(args[1], 0) & 0xFF  # 2=pH only, 3=Trait only
            if target not in (2, 3):
                raise ValueError(f"trait_hold target must be 2 (pH) or 3 (Trait), got {target}")
            return bytes([0x5A, c, 0x02, 0x5B, hours, target])
        return bytes([0x5A, c, 0x01, 0x5B, hours])
    if cmd == "set_auto_off":
        out_idx = int(args[0], 0) & 0xFF
        if out_idx in CHEM_OUTPUTS:
            raise ValueError(f"Refusing chemical dosing output {out_idx}")
        mins = int(args[1], 0)
        if not (1 <= mins <= 600):
            raise ValueError(f"offDelay out of range [1..600]: {mins}")
        return bytes([0x5A, c, 0x03, 0x23, out_idx, mins & 0xFF, (mins >> 8) & 0xFF])
    if cmd == "set_plages":
        plan_idx = int(args[0], 0) & 0xFF
        slots = bytes.fromhex(args[1])
        if len(slots) not in (12, 36):
            raise ValueError(f"slots must be 12 or 36 bytes, got {len(slots)}")
        return bytes([0x5A, c, 1 + len(slots), 0x0D, plan_idx]) + slots
    if cmd == "set_clock":
        now = datetime.datetime.now()
        dow = (now.weekday() + 1) % 7  # 0=Sun..6=Sat
        return bytes([0x5A, c, 0x07, 0x04, dow, now.day, now.month, now.year - 2000, now.hour, now.minute, now.second])
    raise ValueError(f"Unknown cmd: {cmd}")


def transmit_direct(cmd: str, args: list[str], src: bytes, dst: bytes, base_cnt: int = 0xC1, repeats: int = 3, txvga: int = 40):
    fs = 2_000_000.0
    pad_edge = np.zeros(int(fs * 0.010) * 2, dtype=np.int8)
    gap = np.zeros(int(fs * 0.350) * 2, dtype=np.int8)
    chunks = [pad_edge]
    for r in range(repeats):
        fr = build_frame(build_body(cmd, args, (base_cnt + r) & 0xFF), src, dst)
        if r == 0:
            print(f"[TX] {cmd} {' '.join(args)} | {len(fr)}B: {fr.hex(' ')}")
        chunks.append(modulate_frame(fr, fs=fs, f_offset=DEFAULT_F_OFF))
        if r < repeats - 1:
            chunks.append(gap)
    chunks.append(pad_edge)
    out = np.concatenate(chunks)

    bin_dir = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "bin"))
    if not os.path.exists(os.path.join(bin_dir, "hackrf_transfer")):
        bin_dir = os.path.abspath(os.path.join(os.path.dirname(__file__), "bin"))

    with tempfile.NamedTemporaryFile(suffix=".cs8", delete=False) as tf:
        tmp_path = tf.name
        out.tofile(tmp_path)
    try:
        env = os.environ.copy()
        env["LD_LIBRARY_PATH"] = bin_dir
        proc = subprocess.run(
            [os.path.join(bin_dir, "hackrf_transfer"), "-t", tmp_path, "-f", "868000000", "-s", "2000000", "-x", str(txvga), "-a", "1"],
            env=env,
            capture_output=True,
            text=True,
        )
        if proc.returncode != 0:
            sys.stderr.write(proc.stderr)
            sys.exit(proc.returncode)
        print(f"[TX] Sent {repeats}x ({len(out)//2/fs*1e3:.0f} ms @ LO=868.000 MHz -> RF=868.250 MHz, txvga={txvga})")
    finally:
        if os.path.exists(tmp_path):
            os.remove(tmp_path)


def main():
    argv = sys.argv[1:]
    src_str = os.environ.get("KLEREO_SRC")
    dst_str = os.environ.get("KLEREO_DST")
    direct_tx = False
    pos = []
    i = 0
    while i < len(argv):
        if argv[i] == "--src" and i + 1 < len(argv):
            src_str = argv[i + 1]
            i += 2
        elif argv[i] == "--dst" and i + 1 < len(argv):
            dst_str = argv[i + 1]
            i += 2
        elif argv[i] == "--tx":
            direct_tx = True
            i += 1
        else:
            pos.append(argv[i])
            i += 1

    if not pos or (not direct_tx and len(pos) < 2):
        print(__doc__)
        sys.exit(2)

    if not src_str or not dst_str:
        sys.stderr.write(
            "Error: 24-bit RF addresses required. Set KLEREO_SRC & KLEREO_DST env vars or pass --src <HEX6> --dst <HEX6>.\n"
        )
        sys.exit(2)

    src = parse_rf_addr(src_str, "KLEREO_SRC/--src")
    dst = parse_rf_addr(dst_str, "KLEREO_DST/--dst")

    if direct_tx:
        transmit_direct(pos[0], pos[1:], src, dst)
        return

    cmd = pos[0]
    out_path = pos[1]
    cnt = int(pos[2], 0) & 0xFF if len(pos) > 2 else 0x01
    fs = float(pos[3]) if len(pos) > 3 else 2_000_000.0

    fr = build_frame(build_body(cmd, [], cnt), src, dst)
    iq = modulate_frame(fr, fs=fs, f_offset=DEFAULT_F_OFF)
    pad = np.zeros(int(fs * 0.005) * 2, dtype=np.int8)
    out = np.concatenate([pad, iq, pad])
    out.tofile(out_path)
    print(f"cmd={cmd} cnt=0x{cnt:02X} | {len(fr)}B: {fr.hex(' ')}")
    print(f"wrote {out_path} ({len(out)//2} samples, {len(out)//2/fs*1e3:.2f} ms @ fs={fs/1e6:.2f} Msps, TX LO=868.000 MHz -> RF=868.250 MHz)")


if __name__ == "__main__":
    main()
