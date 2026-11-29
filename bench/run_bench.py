#!/usr/bin/env python3
"""Score the Voice2Midi engine on real labelled singing (the vocadito data set).

Each track runs through tools/v2m_offline exactly as the plugin would hear it live.
The notes it plays are compared with the human note labels.

  python bench/run_bench.py --runner build/v2m_offline --data path/to/vocadito
         [--set name=value ...] [--json out.json] [--baseline bench/baseline.json --check]

Metrics (mean over tracks, each track scored against every annotator it has):
  noteF        note F-measure: onset within 50 ms and pitch correct (mir_eval)
  noteF_off    the same, and the note also ends near the label end (offset ratio 0.2)
  onsetF       onset F-measure, pitch ignored
  coverage     share of labelled singing time with the correct note sounding
  extraPerMin  played notes that match no label, per minute of audio
  fragments    extra notes per labelled note (broken sustains, passing notes)
  breaks       played notes that start inside a labelled note (after its first 60 ms
               and before its last 30 ms), per labelled note: broken sustained notes
  shortPerMin  played notes shorter than 30 ms, per minute (clicks, flicker)
  latencyMs    median delay of matched note-ons after the label onset
  latencyP90   90th percentile of that delay

Pitch: singers are often not tuned to A440. The script finds the tuning of each track
from the labels and rounds each label to its intended semitone, as a musician would.
The engine output must hit that semitone exactly.
"""
import argparse
import concurrent.futures as cf
import csv
import glob
import json
import os
import subprocess
import sys
import tempfile

import mir_eval
import numpy as np

ONSET_TOL = 0.05


def hz_to_midi(f):
    return 69.0 + 12.0 * np.log2(np.asarray(f, dtype=float) / 440.0)


def midi_to_hz(m):
    return 440.0 * 2.0 ** ((np.asarray(m, dtype=float) - 69.0) / 12.0)


def load_ref(path):
    rows = [r for r in csv.reader(open(path)) if r and r[0].strip()]
    a = np.array([[float(x) for x in r[:3]] for r in rows])
    if a.size == 0:
        return np.zeros((0, 2)), np.zeros(0)
    intervals = np.stack([a[:, 0], a[:, 0] + a[:, 2]], axis=1)
    midi = hz_to_midi(a[:, 1])
    # Tuning offset: circular mean of the deviation from the nearest semitone.
    dev = midi - np.round(midi)
    ang = np.angle(np.mean(np.exp(2j * np.pi * dev)))
    tuning = ang / (2 * np.pi)
    intended = np.round(midi - tuning)
    return intervals, intended


def load_est(path):
    rows = list(csv.DictReader(open(path)))
    if not rows:
        return np.zeros((0, 2)), np.zeros(0)
    iv = np.array([[float(r["onset_s"]), float(r["offset_s"])] for r in rows])
    notes = np.array([float(r["note"]) for r in rows])
    keep = iv[:, 1] > iv[:, 0]
    return iv[keep], notes[keep]


def coverage(ref_iv, ref_m, est_iv, est_m, step=0.005):
    """Share of labelled time where the correct note sounds."""
    total = hit = 0
    for (a, b), m in zip(ref_iv, ref_m):
        t = np.arange(a, b, step)
        total += len(t)
        for (c, d), e in zip(est_iv, est_m):
            if e == m and d > a and c < b:
                hit += np.count_nonzero((t >= c) & (t < d))
    return hit / total if total else 1.0


def fragments(ref_iv, est_iv, min_overlap=0.03):
    """Extra played notes per labelled note: notes that overlap a label beyond the first."""
    if len(ref_iv) == 0:
        return 0.0
    extra = 0
    for a, b in ref_iv:
        n = sum(1 for c, d in est_iv if min(b, d) - max(a, c) >= min_overlap)
        extra += max(0, n - 1)
    return extra / len(ref_iv)


def breaks(ref_iv, est_iv, head=0.06, tail=0.03):
    if len(ref_iv) == 0:
        return 0.0
    on = est_iv[:, 0] if len(est_iv) else np.zeros(0)
    n = sum(int(np.count_nonzero((on > a + head) & (on < b - tail))) for a, b in ref_iv)
    return n / len(ref_iv)


def score(ref_iv, ref_m, est_iv, est_m, seconds):
    ref_hz, est_hz = midi_to_hz(ref_m), midi_to_hz(est_m)
    out = {}
    if len(est_iv) == 0:
        return dict(noteF=0.0, noteF_off=0.0, onsetF=0.0, coverage=0.0, extraPerMin=0.0,
                    fragments=0.0, breaks=0.0, shortPerMin=0.0, delays=[])
    _, _, out["noteF"], _ = mir_eval.transcription.precision_recall_f1_overlap(
        ref_iv, ref_hz, est_iv, est_hz, onset_tolerance=ONSET_TOL, pitch_tolerance=50.0, offset_ratio=None)
    _, _, out["noteF_off"], _ = mir_eval.transcription.precision_recall_f1_overlap(
        ref_iv, ref_hz, est_iv, est_hz, onset_tolerance=ONSET_TOL, pitch_tolerance=50.0, offset_ratio=0.2)
    _, _, out["onsetF"] = mir_eval.transcription.onset_precision_recall_f1(ref_iv, est_iv, onset_tolerance=ONSET_TOL)
    matched = mir_eval.transcription.match_notes(ref_iv, ref_hz, est_iv, est_hz, onset_tolerance=ONSET_TOL,
                                                 pitch_tolerance=50.0, offset_ratio=None)
    out["extraPerMin"] = (len(est_iv) - len(matched)) / (seconds / 60.0)
    out["fragments"] = fragments(ref_iv, est_iv)
    out["breaks"] = breaks(ref_iv, est_iv)
    out["shortPerMin"] = float(np.count_nonzero(est_iv[:, 1] - est_iv[:, 0] < 0.03)) / (seconds / 60.0)
    out["coverage"] = coverage(ref_iv, ref_m, est_iv, est_m)
    # Latency: wider window, so late notes still count as late (not as missing).
    wide = mir_eval.transcription.match_notes(ref_iv, ref_hz, est_iv, est_hz, onset_tolerance=0.15,
                                              pitch_tolerance=50.0, offset_ratio=None)
    out["delays"] = [float(est_iv[j, 0] - ref_iv[i, 0]) for i, j in wide]
    return out


def wav_seconds(path):
    import wave
    with wave.open(path) as w:
        return w.getnframes() / w.getframerate()


def run_track(args, wav, refs):
    with tempfile.TemporaryDirectory() as tmp:
        notes = os.path.join(tmp, "notes.csv")
        cmd = [args.runner, wav, "--notes", notes]
        if args.params:
            cmd += ["--params", args.params]
        for kv in args.set or []:
            cmd += ["--set", kv]
        subprocess.run(cmd, check=True, stderr=subprocess.DEVNULL)
        est_iv, est_m = load_est(notes)
    seconds = wav_seconds(wav)
    results = [score(*load_ref(r), est_iv, est_m, seconds) for r in refs]
    return results


KEYS = ["noteF", "noteF_off", "onsetF", "coverage", "extraPerMin", "fragments", "breaks", "shortPerMin"]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--runner", required=True)
    ap.add_argument("--data", required=True, help="vocadito folder (with Audio/ and Annotations/)")
    ap.add_argument("--params", help="engine parameter file (name=value lines)")
    ap.add_argument("--set", action="append", help="engine parameter name=value")
    ap.add_argument("--json", help="write the summary to this file")
    ap.add_argument("--baseline", help="baseline summary JSON")
    ap.add_argument("--check", action="store_true", help="exit 1 if the result is worse than the baseline")
    ap.add_argument("--per-track", action="store_true")
    ap.add_argument("--subset", choices=["all", "odd", "even"], default="all",
                    help="use only odd or even track numbers (tune on one, check on the other)")
    args = ap.parse_args()

    wavs = sorted(glob.glob(os.path.join(args.data, "Audio", "*.wav")),
                  key=lambda p: int("".join(c for c in os.path.basename(p) if c.isdigit()) or 0))
    jobs = []
    for wav in wavs:
        base = os.path.splitext(os.path.basename(wav))[0]
        refs = sorted(glob.glob(os.path.join(args.data, "Annotations", "Notes", base + "_notes*.csv")))
        num = int("".join(c for c in base if c.isdigit()) or 0)
        if args.subset != "all" and (num % 2 == 1) != (args.subset == "odd"):
            continue
        if refs:
            jobs.append((wav, refs))
    if not jobs:
        sys.exit("no tracks found in " + args.data)

    per_track = {}
    delays = []
    with cf.ThreadPoolExecutor(max_workers=os.cpu_count() or 4) as ex:
        futs = {ex.submit(run_track, args, w, r): w for w, r in jobs}
        for f in cf.as_completed(futs):
            name = os.path.splitext(os.path.basename(futs[f]))[0]
            res = f.result()
            per_track[name] = {k: float(np.mean([r[k] for r in res])) for k in KEYS}
            delays += res[0]["delays"]

    summary = {k: float(np.mean([t[k] for t in per_track.values()])) for k in KEYS}
    d = np.array(delays) * 1000.0
    summary["latencyMs"] = float(np.median(d)) if len(d) else 0.0
    summary["latencyP90"] = float(np.percentile(d, 90)) if len(d) else 0.0
    summary["tracks"] = len(per_track)

    if args.per_track:
        print("%-14s " % "track" + " ".join("%10s" % k for k in KEYS))
        for name in sorted(per_track, key=lambda n: int("".join(c for c in n if c.isdigit()))):
            print("%-14s " % name + " ".join("%10.3f" % per_track[name][k] for k in KEYS))
    print("\nSummary over %d tracks" % summary["tracks"])
    for k in KEYS + ["latencyMs", "latencyP90"]:
        print("  %-12s %8.3f" % (k, summary[k]))

    if args.json:
        with open(args.json, "w") as f:
            json.dump({"summary": summary, "tracks": per_track}, f, indent=1, sort_keys=True)

    if args.baseline and os.path.exists(args.baseline):
        base = json.load(open(args.baseline))["summary"]
        # Higher is better for these. Lower is better for the others.
        higher = {"noteF": 0.01, "noteF_off": 0.01, "onsetF": 0.01, "coverage": 0.01}
        lower = {"extraPerMin": 1.0, "fragments": 0.02, "breaks": 0.02, "shortPerMin": 1.0, "latencyMs": 3.0}
        worse = []
        print("\nCompared with the baseline")
        for k, tol in list(higher.items()) + list(lower.items()):
            if k not in base:
                continue
            delta = summary[k] - base[k]
            bad = (delta < -tol) if k in higher else (delta > tol)
            print("  %-12s %8.3f -> %8.3f (%+.3f)%s" % (k, base[k], summary[k], delta, "  WORSE" if bad else ""))
            if bad:
                worse.append(k)
        if args.check and worse:
            sys.exit("benchmark is worse than the baseline: " + ", ".join(worse))


if __name__ == "__main__":
    main()
