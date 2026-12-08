#!/usr/bin/env python3
"""audio_ab.py - compare two audio captures of the same scene: levels and spectrum bands.

    tools/audio_ab.py REF.wav TEST.wav [--control REF2.wav] [--max-db 0.5]

Both captures play the same game scene (same warp and fakeinput), so they match in content but not
sample for sample: the two runs reach the same sounds a little apart in time. The comparison therefore
aligns the 10 ms RMS envelopes (the lag that maximises their correlation, within +-2 s) and reports:

  overall   RMS level of each capture over the aligned span, and the difference in dB
  windows   the same level difference per 250 ms window: mean, spread, worst
  bands     RMS level per spectral band over the aligned span, and the difference in dB

--control is a second capture of the REFERENCE engine: the same comparison of REF against it is the
noise floor of the method (run-to-run differences with nothing changed). Exit status is 1 when the
overall difference exceeds --max-db.
"""
import argparse
import sys
import wave

import numpy as np

BANDS = [(50, 250), (250, 500), (500, 1000), (1000, 2000), (2000, 4000), (4000, 11000)]
ENV_MS = 10
WINDOW_MS = 250
MAX_LAG_S = 2.0
FLOOR = 1e-9


def load(path):
    with wave.open(path, "rb") as w:
        assert w.getsampwidth() == 2, "16-bit PCM only"
        ch, rate = w.getnchannels(), w.getframerate()
        data = np.frombuffer(w.readframes(w.getnframes()), dtype="<i2").astype(np.float64) / 32768.0
    return data.reshape(-1, ch).mean(axis=1), rate


def db(x):
    return 20.0 * np.log10(max(x, FLOOR))


def rms(x):
    return float(np.sqrt(np.mean(x * x))) if len(x) else 0.0


def envelope(x, rate):
    n = int(rate * ENV_MS / 1000)
    k = len(x) // n
    return np.sqrt((x[: k * n].reshape(k, n) ** 2).mean(axis=1)), n


def align(a, b, rate):
    """Shift (in samples) to apply to b so it lines up with a, from the envelope correlation."""
    ea, n = envelope(a, rate)
    eb, _ = envelope(b, rate)
    m = min(len(ea), len(eb))
    ea, eb = ea[:m] - ea[:m].mean(), eb[:m] - eb[:m].mean()
    maxlag = int(MAX_LAG_S * 1000 / ENV_MS)
    best, best_lag = -2.0, 0
    for lag in range(-maxlag, maxlag + 1):
        x = ea[max(0, lag): m + min(0, lag)]
        y = eb[max(0, -lag): m + min(0, -lag)]
        if len(x) < 50:
            continue
        c = float(np.dot(x, y) / (np.linalg.norm(x) * np.linalg.norm(y) + FLOOR))
        if c > best:
            best, best_lag = c, lag
    return best_lag * n, best


def overlap(a, b, shift):
    """a and b restricted to the span they share when b is delayed by `shift` samples relative to a."""
    if shift >= 0:
        a, b = a[shift:], b
    else:
        a, b = a, b[-shift:]
    n = min(len(a), len(b))
    return a[:n], b[:n]


def band_levels(x, rate):
    spec = np.abs(np.fft.rfft(x * np.hanning(len(x)))) ** 2
    freq = np.fft.rfftfreq(len(x), 1.0 / rate)
    scale = 1.0 / (np.sum(np.hanning(len(x)) ** 2) * len(x) / 2.0 + FLOOR)
    return [10.0 * np.log10(max(spec[(freq >= lo) & (freq < hi)].sum() * scale, FLOOR)) for lo, hi in BANDS]


def compare(ref, test, rate):
    shift, corr = align(ref, test, rate)
    a, b = overlap(ref, test, shift)
    out = {"lag_ms": 1000.0 * shift / rate, "corr": corr, "span_s": len(a) / rate}
    out["ref_db"], out["test_db"] = db(rms(a)), db(rms(b))
    out["overall"] = out["test_db"] - out["ref_db"]
    w = int(rate * WINDOW_MS / 1000)
    diffs = []
    for i in range(0, len(a) - w + 1, w):
        ra, rb = rms(a[i:i + w]), rms(b[i:i + w])
        if ra > 10 ** (-60 / 20) or rb > 10 ** (-60 / 20):         # skip windows silent in both
            diffs.append(db(rb) - db(ra))
    diffs = np.array(diffs) if diffs else np.zeros(1)
    out["win_mean"], out["win_std"], out["win_worst"] = float(diffs.mean()), float(diffs.std()), float(np.abs(diffs).max())
    ba, bb = band_levels(a, rate), band_levels(b, rate)
    out["bands"] = [y - x for x, y in zip(ba, bb)]
    return out


def show(name, r):
    print(f"{name}: aligned lag {r['lag_ms']:+.0f} ms (corr {r['corr']:.3f}), span {r['span_s']:.1f} s")
    print(f"  overall   ref {r['ref_db']:.2f} dB  test {r['test_db']:.2f} dB  diff {r['overall']:+.2f} dB")
    print(f"  windows   mean {r['win_mean']:+.2f} dB  std {r['win_std']:.2f}  worst {r['win_worst']:.2f}")
    print("  bands     " + "  ".join(f"{lo}-{hi}Hz {d:+.2f}" for (lo, hi), d in zip(BANDS, r["bands"])))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("ref")
    ap.add_argument("test")
    ap.add_argument("--control", help="a second capture of the reference engine (noise floor)")
    ap.add_argument("--max-db", type=float, default=0.5, help="fail when |overall diff| exceeds this")
    args = ap.parse_args()
    ref, rate = load(args.ref)
    test, rate2 = load(args.test)
    assert rate == rate2, "sample rates differ"
    r = compare(ref, test, rate)
    show("test vs ref", r)
    if args.control:
        ctl, _ = load(args.control)
        show("control vs ref (noise floor)", compare(ref, ctl, rate))
    return 1 if abs(r["overall"]) > args.max_db else 0


if __name__ == "__main__":
    sys.exit(main())
