#!/usr/bin/env python3
"""Memory-efficient chunked decoder for large K-Link captures (.cs8 / .cu8).
Decodes all frames, prints summary of all command types, and dumps frames to a log file.
Usage: python3 decode_full.py capture.(cs8|cu8) out_frames.txt [fs] [fc]
"""
import sys
import re
import collections
import numpy as np


def decode_manchester(after_sync: str):
    bits = []
    viol_idx = None
    for i in range(0, len(after_sync) - 1, 2):
        p = after_sync[i : i + 2]
        if p == "01":
            bits.append("1")
        elif p == "10":
            bits.append("0")
        else:
            viol_idx = i
            break
    bitstr = "".join(bits)
    n_full = len(bitstr) // 8
    all_bytes = [int(bitstr[i : i + 8], 2) for i in range(0, n_full * 8, 8)]
    tail_start = viol_idx if viol_idx is not None else len(bitstr) * 2
    return all_bytes, tail_start


def process_chunk(iq: np.ndarray, t0: float, fs: float, fc: float, f0_guess: float, out_f, stats):
    n_samps = len(iq)
    t_idx = np.arange(n_samps, dtype=np.float64)
    x = iq * np.exp(-2j * np.pi * (f0_guess - fc) * t_idx / fs)

    lp_len = max(16, int(round(fs / 62500)))
    x_f = np.convolve(x, np.ones(lp_len, dtype=np.float32) / lp_len, mode="same")

    dphi = np.angle(x_f[1:] * np.conj(x_f[:-1]))
    smooth_len = max(8, int(round(fs / 125000)))
    freq_hz = np.convolve(dphi, np.ones(smooth_len, dtype=np.float32) / smooth_len, mode="same") * (fs / (2 * np.pi))

    env_len = max(16, int(round(fs * 0.00005)))
    env = np.convolve(np.abs(x_f), np.ones(env_len, dtype=np.float32) / env_len, mode="same")
    noise_med = float(np.median(env))
    thresh = max(noise_med * 5.0, 0.8)
    on = env > thresh

    min_gap = int(round(fs * 0.0002))
    edges = np.flatnonzero(np.diff(on.astype(np.int8)))
    if on[0]:
        edges = np.r_[0, edges]
    if on[-1]:
        edges = np.r_[edges, len(on) - 1]
    bursts = []
    for a, b in zip(edges[0::2], edges[1::2]):
        if bursts and (a - bursts[-1][1]) < min_gap:
            bursts[-1] = (bursts[-1][0], b)
        else:
            bursts.append((a, b))

    sps = fs / 15625.0
    hx = lambda v: " ".join(f"{q:02X}" for q in v)

    for a, b in bursts:
        if (b - a) < sps * 40:
            continue
        seg_f = freq_hz[a:b]
        f_hi = float(np.percentile(seg_f, 85))
        f_lo = float(np.percentile(seg_f, 15))
        f_mid = 0.5 * (f_hi + f_lo)

        s = (seg_f > f_mid).astype(np.int8)
        ch = np.r_[0, np.flatnonzero(np.diff(s)) + 1, len(s)]
        runs = np.diff(ch)
        vals = s[ch[:-1]]
        syms = "".join(str(int(v)) * max(1, int(round(r / sps))) for v, r in zip(vals, runs))

        pos = 0
        while pos < len(syms) - 32:
            m = re.search(r"111", syms[pos:])
            if not m:
                break
            sync_pos = pos + m.start()
            all_bytes, tail_start = decode_manchester(syms[sync_pos + 3 :])
            if len(all_bytes) >= 12 and all_bytes[0] == 0xF5 and (sum(all_bytes[:12]) % 256) == 0xFF:
                hdr = all_bytes[:12]
                L = hdr[8]
                body = all_bytes[12 : 12 + L]
                extra = all_bytes[12 + L :]
                okb = (len(body) == L) and ((sum(body) % 256) == 0xFF)
                kind = {0x5A: "Q", 0x54: "R"}.get(body[0] if body else -1, "?")
                ts = t0 + (a + sync_pos * sps) / fs
                line = (
                    f"{ts:8.3f}s {kind} {hx(hdr[1:4])} [{hdr[4]:02X}] {hx(hdr[5:8])} "
                    f"L={L:3d} x={hx(hdr[9:11])} body{'OK' if okb else 'BAD'}: {hx(body)} | ex={hx(extra)}"
                )
                out_f.write(line + "\n")
                if okb and len(body) >= 4:
                    stats[(kind, body[3])] += 1
                elif not okb:
                    stats[("BAD", -1)] += 1
                pos = sync_pos + 3 + tail_start + 4
            else:
                pos = sync_pos + 1


def main():
    if len(sys.argv) < 3:
        print("usage: decode_full.py capture.(cs8|cu8) out_frames.txt [fs] [fc]")
        sys.exit(2)
    path, out_path = sys.argv[1], sys.argv[2]
    fs = float(sys.argv[3]) if len(sys.argv) > 3 else 2e6
    fc = float(sys.argv[4]) if len(sys.argv) > 4 else 867.75e6
    is_u8 = path.endswith(".cu8") or path.endswith(".u8")
    dtype = np.uint8 if is_u8 else np.int8

    chunk_sec = 10.0
    chunk_samps = int(fs * chunk_sec)
    overlap_samps = int(fs * 0.2)
    stats = collections.Counter()

    with open(path, "rb") as f, open(out_path, "w") as out_f:
        sample_offset = 0
        while True:
            f.seek(sample_offset * 2)
            raw = np.fromfile(f, dtype=dtype, count=(chunk_samps + overlap_samps) * 2)
            if len(raw) < int(fs * 0.05) * 2:
                break
            vals = raw.astype(np.float32) - (127.5 if is_u8 else 0.0)
            iq = vals[0::2] + 1j * vals[1::2]
            process_chunk(iq, sample_offset / fs, fs, fc, 868.249e6, out_f, stats)
            if len(raw) < (chunk_samps + overlap_samps) * 2:
                break
            sample_offset += chunk_samps

    print(f"Decoded {path} -> {out_path}")
    for (k, cmd), c in sorted(stats.items(), key=lambda x: (x[0][0], x[0][1])):
        lbl = f"0x{cmd:02X}" if cmd >= 0 else "ERR"
        print(f"  {k:3s} cmd={lbl}: {c} frames")


if __name__ == "__main__":
    main()
