#!/usr/bin/env python3
"""RTG renderer package 1: score the distant-unit test screenshots.

  visibility.py <arma3_x64_*.rpt> <screenshots folder> [--run vis_12345] [--csv out.csv]

For each view and object distance the mission takes two screenshots from the same camera:
units shown and units hidden. An object's signature is how much its screen box changes between
the two. It counts as drawn when its signature is at least half of what it was at the longest
distance. An object counts as missing at a distance if it is missing in any view where it had a
clear signature. Objects with no clear signature in any view (behind terrain, under a pixel)
are left out and listed by distance band, so a gap can't hide. Needs numpy and Pillow.
"""
import argparse
import csv
import json
import re
import sys
from collections import defaultdict
from pathlib import Path

import numpy as np
from PIL import Image

LINE = re.compile(r"RTGB\|(\w+)\|(.*)$")


def load(path):
    return np.asarray(Image.open(path).convert("RGB"), dtype=np.float32)


def box_diff(a, b, box):
    x0, y0, x1, y1 = box
    return float(np.abs(a[y0:y1, x0:x1] - b[y0:y1, x0:x1]).mean())


def band(dist):
    return f"{dist // 1000}–{dist // 1000 + 1} km"


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("rpt")
    ap.add_argument("shots")
    ap.add_argument("--run", help="run id, default: the last distant-unit run in the RPT")
    ap.add_argument("--csv", help="write one row per object, view and step")
    ap.add_argument("--keep", type=float, default=0.5, help="share of the reference signature that counts as drawn")
    args = ap.parse_args()

    starts, layout, shots = {}, defaultdict(dict), defaultdict(list)
    with open(args.rpt, encoding="utf-8", errors="replace") as f:
        for raw in f:
            m = LINE.search(raw.rstrip("\r\n"))
            if not m:
                continue
            try:
                data = json.loads(m.group(2))
            except json.JSONDecodeError:
                print(f"<!-- skipped unreadable line: {raw.strip()[:120]} -->")
                continue
            kind = m.group(1)
            if kind == "visstart":
                starts[data[0]] = data
            elif kind == "layout":
                run, view, chunk = data
                for o in chunk:
                    layout[(run, view)][o[0]] = o
            elif kind == "shot":
                shots[data[0]].append((data[1], data[2] if len(data) > 2 else True))
    if not starts:
        sys.exit("No distant-unit run found in this RPT.")
    run = args.run or list(starts)[-1]
    _, szx, szy, szw, szh, count, views, *_ = starts[run]
    if not (isinstance(views, list) and views and all(isinstance(v, list) and isinstance(v[0], str) for v in views)):
        sys.exit("This RPT is from an older version of the test mission. Run the distant-unit test again with this version.")
    view_names = [v[0] for v in views]
    name_re = re.compile(rf"^{re.escape(run)}_(?P<view>{'|'.join(map(re.escape, view_names))})_"
                         r"(?P<mode>none|feature)_(?P<ovd>\d+)_(?P<what>units2|units|empty)$")

    failed = [n for n, ok in shots[run] if not ok]
    if failed:
        print(f"Warning: {len(failed)} screenshots failed in the game; their steps are skipped.\n")
    folder = Path(args.shots)
    images = {}
    for name, ok in shots[run]:
        m = name_re.match(name)
        if not m or not ok:
            continue
        p = folder / f"{name}.png"
        if not p.exists():
            sys.exit(f"Missing screenshot {p}. Copy all {run}_*.png files into {folder}.")
        images[(m["view"], m["mode"], int(m["ovd"]), m["what"])] = p

    steps = sorted({k[2] for k in images})
    if not steps:
        sys.exit("No usable screenshots for this run. Check the Screenshots folder limit and run the test again.")
    top = max(steps)
    ids = sorted({i for v in view_names for i in layout[(run, v)]})
    info = {}
    for v in view_names:
        for i, o in layout[(run, v)].items():
            info[i] = o

    # Per view: boxes, reference signature at the longest distance, noise floor.
    ref, rows = {}, []
    for v in view_names:
        if (v, "none", top, "units") not in images:
            continue
        ref_units = load(images[(v, "none", top, "units")])
        ref_empty = load(images[(v, "none", top, "empty")])
        noise_key = (v, "none", top, "units2")
        noise_img = load(images[noise_key]) if noise_key in images else None
        h, w = ref_units.shape[:2]
        for i, o in layout[(run, v)].items():
            _, _, _, _, sx, sy, shalf = o
            if sx < szx or sx > szx + szw or sy < szy or sy > szy + szh:
                continue
            cx, cy = (sx - szx) / szw * w, (sy - szy) / szh * h
            half = max(3, int(round(shalf / szh * h * 1.2)))
            b = (max(0, int(cx) - half), max(0, int(cy) - half), min(w, int(cx) + half + 1), min(h, int(cy) + half + 1))
            if b[2] <= b[0] or b[3] <= b[1]:
                continue
            sig = box_diff(ref_units, ref_empty, b)
            noise = box_diff(ref_units, noise_img, b) if noise_img is not None else 0.0
            if sig > max(3 * noise, 2.0):
                ref[(v, i)] = (b, sig)

    scored = {i for (_, i) in ref}
    left_out = [i for i in ids if i not in scored]

    missing = defaultdict(set)  # (mode, ovd) -> ids
    tested = defaultdict(set)   # (mode, ovd) -> views with a usable pair
    for mode in ("none", "feature"):
        for ovd in steps:
            for v in view_names:
                if (v, mode, ovd, "units") not in images or (v, mode, ovd, "empty") not in images:
                    continue
                tested[(mode, ovd)].add(v)
                u = load(images[(v, mode, ovd, "units")])
                e = load(images[(v, mode, ovd, "empty")])
                for (rv, i), (b, rs) in ref.items():
                    if rv != v:
                        continue
                    s = box_diff(u, e, b)
                    drawn = s >= args.keep * rs
                    if not drawn:
                        missing[(mode, ovd)].add(i)
                    o = info[i]
                    rows.append([v, mode, ovd, i, o[1], o[2], o[3], round(rs, 2), round(s, 2), int(drawn)])

    total = len(scored)
    print(f"## Distant-unit test {run}\n")
    print(f"{len(ids)} objects placed, {len(view_names)} views. {total} scored (clearly visible at {top} m in at least one view).\n")
    # An object is untested at a step if any view it was scored in has no usable screenshot pair there.
    ref_views = defaultdict(set)
    for (v, i) in ref:
        ref_views[i].add(v)
    untested = {}
    for mode in ("none", "feature"):
        for ovd in steps:
            done = tested.get((mode, ovd), set())
            untested[(mode, ovd)] = {i for i in scored
                                     if not ref_views[i] <= done and i not in missing.get((mode, ovd), ())}

    print("| Feature types | Object distance (m) | Drawn | Missing infantry | Missing vehicles | Missing fortifications | Nearest missing (m) | Not tested |")
    print("|---|---:|---:|---:|---:|---:|---:|---:|")
    for mode in ("none", "feature"):
        for ovd in steps:
            if not tested.get((mode, ovd)):
                print(f"| {mode} | {ovd} | no screenshots | | | | | {total} |")
                continue
            miss = [info[i] for i in missing.get((mode, ovd), ())]
            unt = len(untested[(mode, ovd)])
            k = defaultdict(int)
            for o in miss:
                k[o[1]] += 1
            near = min((o[3] for o in miss), default=None)
            print(f"| {mode} | {ovd} | {total - len(miss) - unt}/{total} | {k['inf']} | {k['veh']} | {k['static']} | "
                  f"{near if near is not None else '-'} | {unt} |")
    print()
    for mode in ("none", "feature"):
        ok = [ovd for ovd in steps
              if tested.get((mode, ovd)) and not missing.get((mode, ovd)) and not untested[(mode, ovd)]]
        print(f"Shortest object distance with nothing missing ({mode}): {min(ok) if ok else 'none of the steps'}")

    print("\nLeft out (not clearly visible in any view, even at the longest distance):\n")
    bands = defaultdict(lambda: defaultdict(int))
    totals = defaultdict(int)
    for i in ids:
        totals[band(info[i][3])] += 1
    for i in left_out:
        bands[band(info[i][3])][info[i][1]] += 1
    print("| Distance band | Placed | Left out: infantry | vehicles | fortifications |")
    print("|---|---:|---:|---:|---:|")
    for b in sorted(totals, key=lambda s: int(s.split("–")[0])):
        print(f"| {b} | {totals[b]} | {bands[b]['inf']} | {bands[b]['veh']} | {bands[b]['static']} |")
    print("\nIf a band is mostly left out, the result says nothing about that band: check those screenshots by eye.")

    if args.csv:
        with open(args.csv, "w", newline="") as f:
            wr = csv.writer(f)
            wr.writerow(["view", "mode", "ovd", "id", "kind", "type", "distance_m", "signature_ref", "signature", "drawn"])
            wr.writerows(rows)


if __name__ == "__main__":
    main()
