#!/usr/bin/env python3
"""audio_glitch_scan.py - find clicks, crackles, clipping and dropouts in PES6 audio recordings.

Reads the final WAV written by PES6_AUDIO_OUT_DUMP (or a per-channel PES6_AUDIO_DUMP WAV, or raw
s16le with --rate/--channels) and measures:
  - peak/RMS in dBFS and clipped samples (the limiter/16-bit ceiling)
  - sample jumps (clicks/crackles) compared with the local derivative RMS
  - high-frequency bursts and spectral flux (broadband crunches, broken waveforms)
  - silent dropouts between active sound
With --log pes6.log it aligns the WAV time with the [audio] t=... events (underruns, cuts,
reserves, releases, xruns) using the "out dump ->" start line.

Requires numpy (available in Termux). Example:
  PES6_AUDIO_OUT_DUMP=/sdcard/PES6Recomp/audio/out.wav PES6_AUDIO_LOG=1 ...
  python3 tools/audio_glitch_scan.py out.wav --log pes6.log
"""
import argparse
import json
import re
import struct
import sys
from pathlib import Path

try:
    import numpy as np
except ImportError:
    print("audio_glitch_scan: falta numpy (pkg install python-numpy)", file=sys.stderr)
    sys.exit(2)


def read_wav(path):
    b = Path(path).read_bytes()
    if len(b) < 12 or b[:4] != b"RIFF" or b[8:12] != b"WAVE":
        raise ValueError("no es WAV RIFF")
    pos = 12
    fmt = None
    data_off = data_len = None
    while pos + 8 <= len(b):
        tag = b[pos:pos + 4]
        size = struct.unpack_from("<I", b, pos + 4)[0]
        body = pos + 8
        if tag == b"fmt ":
            afmt, ch, rate, _br, _ba, bits = struct.unpack_from("<HHIIHH", b, body)
            if afmt != 1 or bits != 16:
                raise ValueError("solo WAV PCM 16 bits (fmt=%d bits=%d)" % (afmt, bits))
            fmt = (ch, rate)
        elif tag == b"data":
            data_off = body
            avail = len(b) - body
            data_len = avail if size == 0 or size > avail or size == 0xFFFFFFFF else size
            break
        pos = body + size + (size & 1)
    if fmt is None or data_off is None:
        raise ValueError("WAV sin fmt/data")
    ch, rate = fmt
    raw = np.frombuffer(b, dtype="<i2", count=data_len // 2, offset=data_off)
    n = len(raw) // ch
    return raw[:n * ch].reshape(n, ch).astype(np.float32), rate


def read_raw(path, ch, rate):
    raw = np.fromfile(path, dtype="<i2")
    n = len(raw) // ch
    return raw[:n * ch].reshape(n, ch).astype(np.float32), rate


def rolling_rms(x, win):
    # x is square or positive; mean over centered-ish trailing window
    win = max(1, int(win))
    c = np.concatenate(([0.0], np.cumsum(x, dtype=np.float64)))
    i = np.arange(len(x))
    lo = np.maximum(0, i - win + 1)
    return np.sqrt(np.maximum(0.0, (c[i + 1] - c[lo]) / (i + 1 - lo)))


def db(v):
    return -120.0 if v <= 1e-9 else 20.0 * np.log10(v)


def analyze(x, rate, args):
    n, ch = x.shape
    out = {"frames": int(n), "rate": rate, "channels": ch, "seconds": n / rate}
    peak = float(np.max(np.abs(x))) if n else 0.0
    rms = float(np.sqrt(np.mean(x * x))) if n else 0.0
    out["peak_dbfs"] = round(db(peak / 32768.0), 2)
    out["rms_dbfs"] = round(db(rms / 32768.0), 2)

    # clipping / limiter ceiling (samples at or within 2 LSB of 16-bit full scale)
    clip_mask = (np.abs(x) >= 32760).any(axis=1)
    out["clipped_samples"] = int(clip_mask.sum())
    clip_ranges = []
    idx = np.flatnonzero(clip_mask)
    if len(idx):
        splits = np.flatnonzero(np.diff(idx) > max(1, int(rate * 0.005))) + 1
        for grp in np.split(idx, splits):
            clip_ranges.append({"t0": round(float(grp[0] / rate), 4),
                                "t1": round(float(grp[-1] / rate), 4), "samples": int(len(grp))})
    out["clipping"] = clip_ranges[:args.top]

    # sample jumps: local derivative RMS in a short window around each sample
    if n > 2:
        mono_abs = np.abs(x)
        # per-sample max jump across channels
        d = np.abs(np.diff(x, axis=0)).max(axis=1)
        win = max(3, int(rate * args.window_ms / 1000.0))
        local = rolling_rms(d * d, win)
        thr = np.maximum(args.min_jump, args.ratio * local)
        hits = np.flatnonzero(d > thr)
        jumps = []
        if len(hits):
            splits = np.flatnonzero(np.diff(hits) > max(1, int(rate * 0.002))) + 1
            for grp in np.split(hits, splits):
                k = int(grp[np.argmax(d[grp])])
                s0 = max(0, k - win // 2); s1 = min(n, k + win // 2 + 1)
                seg = x[s0:s1]
                pk = float(np.max(np.abs(seg))) if len(seg) else 0.0
                # rough high-band share around the click
                w = seg[:, 0] if seg.size else np.zeros(1)
                if len(w) >= 16:
                    spec = np.abs(np.fft.rfft(w * np.hanning(len(w)))) ** 2
                    freqs = np.fft.rfftfreq(len(w), 1.0 / rate)
                    hb = float(spec[freqs >= args.band_hz].sum() / max(1e-12, spec.sum()))
                    hb_db = round(10 * np.log10(max(hb, 1e-12)), 1)
                else:
                    hb_db = None
                jumps.append({"t": round(float(k / rate), 4), "jump": int(d[k]),
                              "local_rms": round(float(local[k]), 1),
                              "ratio": round(float(d[k] / max(1.0, local[k])), 1),
                              "peak_dbfs": round(db(pk / 32768.0), 2),
                              "hf_share_db": hb_db})
        jumps.sort(key=lambda e: e["jump"], reverse=True)
        out["jump_count"] = len(jumps)
        out["jumps"] = jumps[:args.top]
    else:
        out["jump_count"] = 0
        out["jumps"] = []

    # spectral flux / high-frequency burst per ~1024-sample frame (for crackles without a huge jump)
    bursts = []
    if n >= 1024:
        flen = 1024
        hop = max(128, flen // 2)
        frames = 1 + (n - flen) // hop
        if frames > 1:
            winf = np.hanning(flen).astype(np.float32)
            sel = slice(0, min(ch, 2))
            prev = None
            flux = np.zeros(frames, dtype=np.float32)
            hi = np.zeros(frames, dtype=np.float32)
            pks = np.zeros(frames, dtype=np.float32)
            freqs = np.fft.rfftfreq(flen, 1.0 / rate)
            hmask = freqs >= args.band_hz
            for f in range(frames):
                a = f * hop
                seg = x[a:a + flen, :]
                pks[f] = float(np.max(np.abs(seg)))
                # sum magnitude spectra of channels
                mag = np.zeros(len(freqs), dtype=np.float32)
                for c in range(seg.shape[1]):
                    mag += np.abs(np.fft.rfft(seg[:, c] * winf))
                if prev is not None:
                    flux[f] = float(np.maximum(0.0, mag - prev).sum())
                prev = mag
                tot = float(mag.sum())
                hi[f] = float(mag[hmask].sum() / tot) if tot > 0 else 0.0
            med = float(np.median(flux[1:])) if frames > 2 else 0.0
            mad = float(np.median(np.abs(flux[1:] - med))) if frames > 2 else 0.0
            th = med + max(6.0 * mad, med * 2.0)
            cand = np.flatnonzero(flux[1:] > th) + 1
            if len(cand):
                splits = np.flatnonzero(np.diff(cand) > max(1, int(0.03 * rate / hop))) + 1
                for grp in np.split(cand, splits):
                    k = int(grp[np.argmax(flux[grp])])
                    t = (k * hop + flen / 2) / rate
                    bursts.append({"t": round(float(t), 4), "flux_ratio": round(float(flux[k] / max(1e-9, med)), 1),
                                   "hf_share_db": round(10 * np.log10(max(float(hi[k]), 1e-12)), 1),
                                   "frame_peak_dbfs": round(db(pks[k] / 32768.0), 2)})
                bursts.sort(key=lambda e: e["flux_ratio"], reverse=True)
    out["burst_count"] = len(bursts)
    out["bursts"] = bursts[:args.top]

    # dropouts: short frames of near silence surrounded by audible content
    drops = []
    fw = max(64, int(rate * 0.005))
    hop = max(32, fw // 2)
    frames = 1 + max(0, (n - fw) // hop) if n >= fw else 0
    if frames >= 3:
        r = np.zeros(frames, dtype=np.float32)
        for f in range(frames):
            seg = x[f * hop:f * hop + fw]
            r[f] = float(np.sqrt(np.mean(seg * seg)))
        quiet = r < 32768.0 * 10 ** (args.dropout_db / 20.0)
        loud = r > 32768.0 * 10 ** (-45.0 / 20.0)
        i = 1
        while i < frames - 1:
            if quiet[i] and not quiet[i - 1]:
                j = i
                while j < frames and quiet[j]:
                    j += 1
                before = bool(loud[max(0, i - 6):i].any())
                after = bool(loud[j:min(frames, j + 6)].any())
                dur = (j - i) * hop / rate
                if before and after and dur <= 0.6:
                    drops.append({"t0": round(float(i * hop / rate), 4),
                                  "t1": round(float(j * hop / rate), 4),
                                  "seconds": round(float(dur), 4)})
                i = j
            else:
                i += 1
    out["dropout_count"] = len(drops)
    out["dropouts"] = drops[:args.top]
    return out


def load_log(path):
    ev = []
    dump_t0 = None
    try:
        for line in Path(path).read_text(errors="replace").splitlines():
            m = re.search(r"\[audio\]\s+t=([0-9.]+)\s+(.*)", line)
            if not m:
                continue
            t = float(m.group(1))
            msg = m.group(2)
            if "out dump ->" in msg:
                dump_t0 = t
            ev.append((t, msg))
    except OSError:
        return [], None
    return ev, dump_t0


def main():
    ap = argparse.ArgumentParser(description="Detect audio glitches (clicks, clipping, dropouts) in PES6 recordings.")
    ap.add_argument("file", help="WAV (PES6_AUDIO_OUT_DUMP / PES6_AUDIO_DUMP) or raw s16le")
    ap.add_argument("--raw", action="store_true", help="input is raw interleaved int16 little-endian")
    ap.add_argument("--rate", type=int, default=44100, help="sample rate for --raw (default 44100)")
    ap.add_argument("--channels", type=int, default=2, help="channels for --raw (default 2)")
    ap.add_argument("--min-jump", type=int, default=1200, help="minimum |delta| (16-bit units) for a click (default 1200)")
    ap.add_argument("--ratio", type=float, default=8.0, help="jump must exceed this times local derivative RMS (default 8)")
    ap.add_argument("--window-ms", type=float, default=10.0, help="local window for jump detection (default 10 ms)")
    ap.add_argument("--band-hz", type=float, default=8000.0, help="high-frequency band edge (default 8000 Hz)")
    ap.add_argument("--dropout-db", type=float, default=-70.0, help="RMS threshold for dropouts in dBFS (default -70)")
    ap.add_argument("--top", type=int, default=12, help="events of each kind to print (default 12)")
    ap.add_argument("--log", help="pes6.log with [audio] t=... lines to align/correlate")
    ap.add_argument("--json", action="store_true", help="emit JSON")
    args = ap.parse_args()

    if args.raw:
        x, rate = read_raw(args.file, args.channels, args.rate)
    else:
        x, rate = read_wav(args.file)
    out = analyze(x, rate, args)
    out["file"] = args.file

    if args.log:
        ev, dump_t0 = load_log(args.log)
        out["log_dump_t0"] = dump_t0
        if dump_t0 is not None:
            # events in WAV time
            events = [(t - dump_t0, msg) for t, msg in ev if t >= dump_t0]
            def near(t):
                return [{"dt": round(t2 - t, 3), "msg": msg} for t2, msg in events if abs(t2 - t) <= 0.75][:4]
            for kind in ("jumps", "bursts", "dropouts"):
                key = "t" if kind != "dropouts" else "t0"
                for e in out.get(kind, []):
                    e["log"] = near(e[key])
            out["log_events_near"] = True

    if args.json:
        print(json.dumps(out, indent=2, ensure_ascii=False))
        return
    print("file: %s  (%.2f s, %d Hz, %d ch)" % (out["file"], out["seconds"], out["rate"], out["channels"]))
    print("peak %.2f dBFS, rms %.2f dBFS, clipping %d samples in %d range(s)" %
          (out["peak_dbfs"], out["rms_dbfs"], out["clipped_samples"], len(out.get("clipping", []))))
    for c in out.get("clipping", []):
        print("  clip %.3f..%.3f s (%d samples)" % (c["t0"], c["t1"], c["samples"]))
    print("clicks/jumps: %d  (top %d)" % (out.get("jump_count", 0), len(out.get("jumps", []))))
    for j in out.get("jumps", []):
        extra = (" hf %.1f dB" % j["hf_share_db"]) if j.get("hf_share_db") is not None else ""
        print("  t=%.3f s jump %d (%sx local rms %.1f) peak %.2f dBFS%s" %
              (j["t"], j["jump"], j["ratio"], j["local_rms"], j["peak_dbfs"], extra))
        for lg in j.get("log", []):
            print("      log %+.3f: %s" % (lg["dt"], lg["msg"]))
    print("spectral bursts: %d  (top %d)" % (out.get("burst_count", 0), len(out.get("bursts", []))))
    for b in out.get("bursts", []):
        print("  t=%.3f s flux %.1fx median, hf %.1f dB, frame peak %.2f dBFS" %
              (b["t"], b["flux_ratio"], b["hf_share_db"], b["frame_peak_dbfs"]))
        for lg in b.get("log", []):
            print("      log %+.3f: %s" % (lg["dt"], lg["msg"]))
    print("dropouts: %d" % out.get("dropout_count", 0))
    for d in out.get("dropouts", []):
        print("  %.3f..%.3f s (%.1f ms)" % (d["t0"], d["t1"], d["seconds"] * 1000.0))
        for lg in d.get("log", []):
            print("      log %+.3f: %s" % (lg["dt"], lg["msg"]))


if __name__ == "__main__":
    main()
