#!/usr/bin/env python3
"""RTG renderer package 1: turn test output into tables and the Gate 1 answer.

  analyse.py rpt   <arma3_x64_*.rpt>        bench, AI sight, bullet and sensor results from the test mission
  analyse.py frames <csv> [<csv> ...]       PresentMon or CapFrameX frame logs, grouped by folder, median of runs
  analyse.py cores <typeperf.csv>           per-core and per-thread load from capture.ps1
  analyse.py gate1 --ft10 26.8 --ft-short 18.0 --draw-share 0.45

Standard library only. Output is Markdown on stdout.
"""
import argparse
import csv
import glob
import json
import re
import statistics
import sys
from collections import defaultdict
from pathlib import Path

LINE = re.compile(r"RTGB\|(\w+)\|(.*)$")


def frame_stats(ms):
    """Average frame time (ms), average FPS and 1% low FPS (1000 / mean of slowest 1% of frames)."""
    ms = [x for x in ms if x > 0]
    if not ms:
        return None
    avg = sum(ms) / len(ms)
    worst = sorted(ms, reverse=True)
    k = max(1, -(-len(ms) // 100))
    low = 1000 / (sum(worst[:k]) / k)
    return {"frames": len(ms), "avg_ms": avg, "avg_fps": 1000 / avg, "low1_fps": low}


def med(values):
    values = [v for v in values if v is not None]
    return statistics.median(values) if values else None


def fmt(x, nd=1):
    return "-" if x is None else f"{x:.{nd}f}"


# ---------- rpt ----------

def read_rpt(path):
    records = []
    with open(path, encoding="utf-8", errors="replace") as f:
        for raw in f:
            m = LINE.search(raw.rstrip("\r\n"))
            if not m:
                continue
            try:
                records.append((m.group(1), json.loads(m.group(2))))
            except json.JSONDecodeError:
                print(f"<!-- skipped unreadable line: {raw.strip()[:120]} -->")
    return records


def cmd_rpt(args):
    recs = read_rpt(args.rpt)
    if not recs:
        sys.exit("No RTGB lines found. Is this the RPT from a session that ran the test mission?")

    settings = [d for k, d in recs if k == "init"]
    if settings:
        s = dict((p[0], p[1]) for p in settings[-1])
        prod = s.get("product", [])
        print(f"Game {prod[2] if len(prod) > 2 else '?'}.{prod[3] if len(prod) > 3 else '?'}"
              f" ({prod[4] if len(prod) > 4 else '?'}), map {s.get('world')}, resolution {s.get('resolution')}\n")

    # Bench: raw frames per (run, rep, ovd); stats per rep, then median across reps.
    frames = defaultdict(list)
    meta = {}
    accepted = defaultdict(list)
    for kind, d in recs:
        if kind == "start" and len(d) > 1 and d[1] == "bench":
            meta[d[0]] = (d[2], d[3])
        elif kind == "frames":
            run, rep, ovd, _start, chunk = d
            if str(run).startswith("profile_"):
                continue  # profiling build with capture hitches: not comparable with stable runs
            frames[(run, rep, ovd)].extend(chunk)
        elif kind == "step":
            run, rep, ovd, _actual, acc, _st = d
            if acc is not None and acc >= 0:
                accepted[(run, ovd)].append(acc)

    by_run = defaultdict(lambda: defaultdict(list))
    for (run, rep, ovd), ms in frames.items():
        st = frame_stats(ms)
        if st:
            by_run[run][ovd].append(st)

    for run in sorted(by_run):
        mode, feats = meta.get(run, ("?", False))
        print(f"## Bench {run} (units: {mode}{', as features' if feats else ''})\n")
        print("| Object distance (m) | Runs | Avg frame time (ms) | Range (ms) | Avg FPS | 1% low FPS | Features accepted |")
        print("|---:|---:|---:|---:|---:|---:|---:|")
        for ovd in sorted(by_run[run]):
            sts = by_run[run][ovd]
            avgs = [s["avg_ms"] for s in sts]
            acc = accepted.get((run, ovd))
            print(f"| {ovd} | {len(sts)} | {fmt(med(avgs), 2)} | {fmt(min(avgs), 1)}–{fmt(max(avgs), 1)} | "
                  f"{fmt(med([s['avg_fps'] for s in sts]))} | {fmt(med([s['low1_fps'] for s in sts]))} | "
                  f"{fmt(med(acc), 0) if acc else '-'} |")
        print()

    # AI sight
    sight = defaultdict(lambda: defaultdict(list))
    for kind, d in recs:
        if kind == "sight":
            run, ovd, _rep, dists, first = d
            for dist, t in zip(dists, first):
                sight[ovd][dist].append(t)
    if sight:
        dists = sorted({d for o in sight.values() for d in o})
        print("## AI sight: spotted / runs (median seconds)\n")
        print("| Object distance (m) | " + " | ".join(f"{d} m" for d in dists) + " |")
        print("|---:|" + "---:|" * len(dists))
        for ovd in sorted(sight):
            cells = []
            for d in dists:
                ts = sight[ovd].get(d, [])
                hit = [t for t in ts if t >= 0]
                cells.append(f"{len(hit)}/{len(ts)} ({fmt(med(hit), 0)})" if ts else "-")
            print(f"| {ovd} | " + " | ".join(cells) + " |")
        print()

    # Bullets
    bullets = defaultdict(dict)
    for kind, d in recs:
        if kind == "bullets":
            _run, ovd, dist, hits, shots = d
            bullets[ovd][dist] = f"{hits}/{shots}"
    if bullets:
        dists = sorted({d for o in bullets.values() for d in o})
        print("## Bullet hits / shots\n")
        print("| Object distance (m) | " + " | ".join(f"{d} m" for d in dists) + " |")
        print("|---:|" + "---:|" * len(dists))
        for ovd in sorted(bullets):
            print(f"| {ovd} | " + " | ".join(bullets[ovd].get(d, "-") for d in dists) + " |")
        print()

    # Sensors
    sensors = {}
    for kind, d in recs:
        if kind == "sensors":
            _run, ovd, dists, seen = d
            sensors[ovd] = dict(zip(dists, seen))
    if sensors:
        dists = sorted({d for o in sensors.values() for d in o})
        print("## Sensor contacts (experimental)\n")
        print("| Object distance (m) | " + " | ".join(f"{d} m" for d in dists) + " |")
        print("|---:|" + "---:|" * len(dists))
        for ovd in sorted(sensors):
            print(f"| {ovd} | " + " | ".join("seen" if sensors[ovd].get(d) else "no" for d in dists) + " |")
        print()


# ---------- frames ----------

FRAME_COLUMNS = ["MsBetweenPresents", "msBetweenPresents", "FrameTime", "frameTime"]


def read_frame_csv(path, process):
    with open(path, newline="", encoding="utf-8-sig", errors="replace") as f:
        reader = csv.DictReader(f)
        cols = reader.fieldnames or []
        col = next((c for c in FRAME_COLUMNS if c in cols), None)
        if not col:
            sys.exit(f"{path}: no frame-time column found. Columns: {', '.join(cols[:15])}")
        app = next((c for c in ("Application", "ProcessName") if c in cols), None)
        ms = []
        for row in reader:
            if app and process and row[app].lower() != process.lower():
                continue
            try:
                ms.append(float(row[col]))
            except (TypeError, ValueError):
                continue
    return ms


def cmd_frames(args):
    groups = defaultdict(list)
    paths = []
    for pattern in args.csv:  # Windows shells don't expand *, so do it here
        found = sorted(glob.glob(pattern))
        if not found:
            sys.exit(f"No files match {pattern}")
        paths.extend(found)
    for p in paths:
        p = Path(p)
        st = frame_stats(read_frame_csv(p, args.process))
        if st:
            groups[p.parent.name].append((p.name, st))
    print("| Test | Runs | Avg frame time (ms) | Range (ms) | Avg FPS | 1% low FPS |")
    print("|---|---:|---:|---:|---:|---:|")
    for g in sorted(groups):
        sts = [s for _, s in groups[g]]
        avgs = [s["avg_ms"] for s in sts]
        print(f"| {g} | {len(sts)} | {fmt(med(avgs), 2)} | {fmt(min(avgs), 1)}–{fmt(max(avgs), 1)} | "
              f"{fmt(med([s['avg_fps'] for s in sts]))} | {fmt(med([s['low1_fps'] for s in sts]))} |")
        if len(sts) < 5:
            print(f"<!-- {g}: only {len(sts)} runs; the plan asks for five -->")


# ---------- cores ----------

def cmd_cores(args):
    with open(args.csv, newline="", encoding="utf-8-sig", errors="replace") as f:
        rows = list(csv.reader(f))
    if len(rows) < 3:
        sys.exit("Not enough samples in the file.")
    head, data = rows[0], rows[1:]
    series = defaultdict(list)
    for row in data:
        for name, val in zip(head[1:], row[1:]):
            try:
                series[name].append(float(val))
            except ValueError:
                continue
    cores, threads = {}, {}
    for name, vals in series.items():
        if not vals:
            continue
        m = re.search(r"\\Processor\(([^)]+)\)", name)
        if m and m.group(1) != "_Total":
            cores[m.group(1)] = statistics.mean(vals)
        t = re.search(r"\\Thread\(([^)]+)\)", name)
        if t:
            threads[t.group(1)] = (statistics.mean(vals), max(vals))
    print(f"Samples: {len(data)} (one a second)\n")
    if cores:
        loads = sorted(cores.values(), reverse=True)
        print(f"Logical cores: {len(cores)}. Average load: {fmt(statistics.mean(loads))}%. "
              f"Cores above 50%: {sum(1 for x in loads if x > 50)}. Cores below 10%: {sum(1 for x in loads if x < 10)}.\n")
    if threads:
        total = sum(v[0] for v in threads.values()) / 100
        top = sorted(threads.items(), key=lambda kv: kv[1][0], reverse=True)
        print(f"Arma threads: {len(threads)}, using {fmt(total, 2)} cores' worth of CPU on average.")
        print(f"Busiest thread (normally the main thread): {fmt(top[0][1][0])}% of one core. "
              "Near 100% means the main thread is the limit.\n")
        print("| Thread | Avg % of one core | Peak % |")
        print("|---|---:|---:|")
        for name, (avg, peak) in top[:10]:
            print(f"| {name} | {fmt(avg)} | {fmt(peak)} |")


# ---------- gate1 ----------

def cmd_gate1(args):
    saved = args.ft10 - args.ft_short - args.capture
    share = saved / args.ft10
    print(f"10 km frame time: {args.ft10:.2f} ms. Shortest safe object distance: {args.ft_short:.2f} ms.")
    print(f"Saving after {args.capture:.1f} ms capture allowance: {saved:.2f} ms, {share:.0%} of the 10 km frame time.")
    print(f"Drawing share of the frame: {args.draw_share:.0%}.\n")
    if share >= 0.25:
        print("Gate 1: CONTINUE. At least 25% of the 10 km frame time is saved.")
    elif args.draw_share >= 0.40:
        print("Gate 1: VISUAL ONLY at level 1. Saving is under 25%, but drawing is at least 40% of the frame. "
              "Decide now whether level 2 is acceptable.")
    else:
        print("Gate 1: STOP. Saving is under 25% and drawing is under 40% of the frame. "
              "The renderer is not the bottleneck.")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("rpt"); p.add_argument("rpt"); p.set_defaults(fn=cmd_rpt)
    p = sub.add_parser("frames"); p.add_argument("csv", nargs="+")
    p.add_argument("--process", default="arma3_x64.exe"); p.set_defaults(fn=cmd_frames)
    p = sub.add_parser("cores"); p.add_argument("csv"); p.set_defaults(fn=cmd_cores)
    p = sub.add_parser("gate1")
    p.add_argument("--ft10", type=float, required=True, help="median frame time at 10 km object distance, ms")
    p.add_argument("--ft-short", type=float, required=True, help="median frame time at the shortest object distance that keeps every unit visible, ms")
    p.add_argument("--draw-share", type=float, required=True, help="share of the frame spent drawing, 0 to 1, from the profiling captures")
    p.add_argument("--capture", type=float, default=2.0, help="capture cost allowance, ms (plan: 2)")
    p.set_defaults(fn=cmd_gate1)
    args = ap.parse_args()
    args.fn(args)


if __name__ == "__main__":
    main()
