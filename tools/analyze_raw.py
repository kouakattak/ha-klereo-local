#!/usr/bin/env python3
"""Raw physical + frame-level analyzer for Klereo K-Link 868 MHz captures (.cs8 / .cu8).
Finds EVERY sync inside every burst, measures exact inter-burst and Q->R gaps,
and dumps preamble, sync, ALL Manchester bytes, EXTRA bytes after 12+L, and raw tail symbols.

Usage: python3 analyze_raw.py capture.(cs8|cu8) [fs] [fc]
"""
import sys
import re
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
    rem_bits = bitstr[n_full * 8 :]
    tail_start = viol_idx if viol_idx is not None else len(bitstr) * 2
    return all_bytes, rem_bits, tail_start


def analyze_capture(path: str, fs: float = 2e6, fc: float = 867.75e6, f0_guess: float = 868.249e6):
    if path.endswith(".cu8") or path.endswith(".u8"):
        raw = np.fromfile(path, dtype=np.uint8).astype(np.float32) - 127.5
        fmt = "uint8 (RTL-SDR)"
    else:
        raw = np.fromfile(path, dtype=np.int8).astype(np.float32)
        fmt = "int8 (HackRF)"
    iq = raw[0::2] + 1j * raw[1::2]
    n_samps = len(iq)
    print(f"File: {path} [{fmt}] | {n_samps} samples ({n_samps / fs:.3f} s) | fs={fs/1e6:.3f} Msps, fc={fc/1e6:.3f} MHz")

    t_idx = np.arange(n_samps, dtype=np.float64)
    x = iq * np.exp(-2j * np.pi * (f0_guess - fc) * t_idx / fs)

    lp_len = max(16, int(round(fs / 62500)))
    x_f = np.convolve(x, np.ones(lp_len, dtype=np.float32) / lp_len, mode="same")

    dphi = np.angle(x_f[1:] * np.conj(x_f[:-1]))
    smooth_len = max(8, int(round(fs / 125000)))
    freq_hz = np.convolve(dphi, np.ones(smooth_len, dtype=np.float32) / smooth_len, mode="same") * (fs / (2 * np.pi))

    # Sharp envelope (0.05 ms window) to separate tight Q->R gaps
    env_len = max(16, int(round(fs * 0.00005)))
    env = np.convolve(np.abs(x_f), np.ones(env_len, dtype=np.float32) / env_len, mode="same")
    noise_med = float(np.median(env))
    thresh = noise_med * 5.0
    on = env > thresh

    # Merge tiny glitches (< 0.2 ms)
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
    bursts = [(a, b) for a, b in bursts if (b - a) >= sps * 40]
    print(f"Noise median env={noise_med:.2f}, threshold={thresh:.2f}, bursts={len(bursts)}\n")

    hx = lambda v: " ".join(f"{q:02X}" for q in v)
    prev_end = None

    for b_idx, (a, b) in enumerate(bursts, 1):
        dur_ms = (b - a) / fs * 1000.0
        gap_ms = (a - prev_end) / fs * 1000.0 if prev_end is not None else 0.0
        prev_end = b

        seg_f = freq_hz[a:b]
        seg_env = env[a:b]
        peak_snr_db = 20.0 * np.log10(max(float(np.percentile(seg_env, 90)), 1e-6) / max(noise_med, 1e-6))

        f_hi = float(np.percentile(seg_f, 85))
        f_lo = float(np.percentile(seg_f, 15))
        f_mid = 0.5 * (f_hi + f_lo)
        dev_hz = 0.5 * (f_hi - f_lo)

        s = (seg_f > f_mid).astype(np.int8)
        ch = np.r_[0, np.flatnonzero(np.diff(s)) + 1, len(s)]
        runs = np.diff(ch)
        vals = s[ch[:-1]]

        mid_runs = runs[2:-2] if len(runs) > 6 else runs
        single_runs = mid_runs[(mid_runs > sps * 0.65) & (mid_runs < sps * 1.45)]
        est_sps = float(np.median(single_runs)) if len(single_runs) >= 10 else sps
        est_sr = fs / est_sps

        syms = "".join(str(int(v)) * max(1, int(round(r / est_sps))) for v, r in zip(vals, runs))

        print(
            f"=== Burst #{b_idx:02d} @ {a/fs:8.4f}s | dur={dur_ms:6.2f}ms | gap={gap_ms:7.2f}ms | "
            f"SNR={peak_snr_db:4.1f}dB | f_c={(f0_guess+f_mid)/1e6:.6f}MHz (±{dev_hz/1e3:.2f}kHz) | "
            f"SR≈{est_sr:.1f} | syms={len(syms)} ==="
        )

        # Find ALL valid frames inside this burst
        pos = 0
        found_any = False
        while pos < len(syms) - 32:
            m = re.search(r"111", syms[pos:])
            if not m:
                break
            sync_pos = pos + m.start()
            after = syms[sync_pos + 3 :]
            all_bytes, rem_bits, tail_start = decode_manchester(after)
            if len(all_bytes) >= 12 and all_bytes[0] == 0xF5:
                found_any = True
                pre = syms[pos:sync_pos]
                hdr = all_bytes[:12]
                hdr_ok = (sum(hdr) % 256) == 0xFF
                L = hdr[8]
                body = all_bytes[12 : 12 + L]
                extra = all_bytes[12 + L :]
                body_ok = (len(body) == L) and ((sum(body) % 256) == 0xFF)
                kind = {0x5A: "Q", 0x54: "R"}.get(body[0] if body else -1, "?")
                tail_end = sync_pos + 3 + tail_start
                tail_preview = syms[tail_end : tail_end + 32]
                print(
                    f"  [sym {sync_pos:4d}] {kind} src={hx(hdr[1:4])} sep={hdr[4]:02X} dst={hx(hdr[5:8])} "
                    f"L={L:2d} flags={hx(hdr[9:11])} hdr={'OK' if hdr_ok else 'BAD'} body={'OK' if body_ok else 'BAD'}"
                )
                print(f"    pre ({len(pre)}): {pre[-32:]} | sync: 111")
                print(f"    hdr+body ({len(hdr)+len(body)}B): {hx(hdr)} | {hx(body)}")
                print(f"    EXTRA ({len(extra)}B): [{hx(extra)}]  rem_bits='{rem_bits}'  tail_syms='{tail_preview}'")
                pos = tail_end + 4
            else:
                pos = sync_pos + 1
        if not found_any:
            print(f"  (no F5 frame decoded) syms[:100]={syms[:100]}")
        print()


if __name__ == "__main__":
    if len(sys.argv) < 2:
        print("usage: analyze_raw.py capture.(cs8|cu8) [fs] [fc]")
        sys.exit(2)
    fs = float(sys.argv[2]) if len(sys.argv) > 2 else 2e6
    fc = float(sys.argv[3]) if len(sys.argv) > 3 else 867.75e6
    analyze_capture(sys.argv[1], fs=fs, fc=fc)
