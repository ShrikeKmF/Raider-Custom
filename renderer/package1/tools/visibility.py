#!/usr/bin/env python3
"""RTG renderer package 1: score the distant-unit test screenshots.

  visibility.py <arma3_x64_*.rpt> <screenshots folder> [--run vis_12345] [--csv out.csv]

For each object distance the mission takes two screenshots from the same camera: units shown
and units hidden. An object's signature is how much its screen box changes between the two.
It counts as drawn when its signature is at least half of what it was at 10 km.
Objects with no clear signature even at 10 km (off screen, behind terrain, under one pixel)
are left out and counted separately. Needs numpy and Pillow.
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
NAME = re.compile(r"^(?P<run>.+)_(?P<mode>none|feature)_(?P<ovd>\d+)_(?P<what>units2|units|empty)$")


def load(path):
    return np.asarray(Image.open(path).convert("RGB"), dtype=np.float32)


def box_diff(a, b, box):
    x0, y0, x1, y1 = box
    return float(np.abs(a[y0:y1, x0:x1] - b[y0:y1, x0:x1]).mean())


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("rpt")
    ap.add_argument("shots")
    ap.add_argument("--run", help="run id, default: the last visibility run in the RPT")
    ap.add_argument("--csv", help="write one row per object and step")
    ap.add_argument("--keep", type=float, default=0.5, help="share of the 10 km signature that counts as drawn")
    args = ap.parse_args()

    starts, layout, shots = {}, defaultdict(list), defaultdict(list)
    with open(args.rpt, encoding="utf-8", errors="replace") as f:
        for raw in f:
            m = LINE.search(raw.rstrip("\r\n"))
            if not m:
                continue
            kind, data = m.group(1), json.loads(m.group(2))
            if kind == "visstart":
                starts[data[0]] = data
            elif kind == "layout":
                layout[data[0]].extend(data[1])
            elif kind == "shot":
                shots[data[0]].append(data[1])
    if not starts:
        sys.exit("No distant-unit run found in this RPT.")
    run = args.run or list(starts)[-1]
    _, szx, szy, szw, szh, *_ = starts[run]
    objs = layout[run]

    folder = Path(args.shots)
    images = {}
    for name in shots[run]:
        m = NAME.match(name)
        p = folder / f"{name}.png"
        if not m:
            continue
        if not p.exists():
            sys.exit(f"Missing screenshot {p}. Copy all {run}_*.png files into {folder}.")
        images[(m["mode"], int(m["ovd"]), m["what"])] = p

    steps = sorted({k[1] for k in images})
    top = max(steps)
    first = load(images[("none", top, "units")])
    h, w = first.shape[:2]

    def box(o):
        _, _, _, _, sx, sy, shalf = o
        if sx < 0:
            return None
        cx = (sx - szx) / szw * w
        cy = (sy - szy) / szh * h
        half = max(3, int(round(shalf / szh * h * 1.2)))
        x0, y0 = max(0, int(cx) - half), max(0, int(cy) - half)
        x1, y1 = min(w, int(cx) + half + 1), min(h, int(cy) + half + 1)
        return (x0, y0, x1, y1) if x1 > x0 and y1 > y0 else None

    boxes = [box(o) for o in objs]

    # Reference signature and noise floor at the longest distance.
    ref_units, ref_empty = first, load(images[("none", top, "empty")])
    noise_img = load(images[("none", top, "units2")]) if ("none", top, "units2") in images else None
    ref = []
    for b in boxes:
        if b is None:
            ref.append((0.0, 0.0))
            continue
        sig = box_diff(ref_units, ref_empty, b)
        noise = box_diff(ref_units, noise_img, b) if noise_img is not None else 0.0
        ref.append((sig, noise))
    has_sig = [s > max(3 * n, 2.0) for s, n in ref]

    rows = []
    results = defaultdict(dict)
    for mode in ("none", "feature"):
        for ovd in steps:
            if (mode, ovd, "units") not in images:
                continue
            u, e = load(images[(mode, ovd, "units")]), load(images[(mode, ovd, "empty")])
            missing = []
            for o, b, (rs, _), ok in zip(objs, boxes, ref, has_sig):
                if not ok:
                    continue
                s = box_diff(u, e, b)
                drawn = s >= args.keep * rs
                if not drawn:
                    missing.append(o)
                rows.append([mode, ovd, o[0], o[1], o[2], o[3], round(rs, 2), round(s, 2), int(drawn)])
            results[mode][ovd] = missing

    total = sum(has_sig)
    print(f"## Distant-unit test {run}\n")
    print(f"{len(objs)} objects placed; {total} clearly visible at {top} m and scored. "
          f"{len(objs) - total} left out (off screen, hidden by terrain or too small).\n")
    print("| Feature types | Object distance (m) | Drawn | Missing infantry | Missing vehicles | Missing fortifications | Nearest missing (m) |")
    print("|---|---:|---:|---:|---:|---:|---:|")
    for mode in ("none", "feature"):
        for ovd in steps:
            if ovd not in results[mode]:
                continue
            miss = results[mode][ovd]
            k = defaultdict(int)
            for o in miss:
                k[o[1]] += 1
            near = min((o[3] for o in miss), default=None)
            print(f"| {mode} | {ovd} | {total - len(miss)}/{total} | {k['inf']} | {k['veh']} | {k['static']} | {near if near is not None else '-'} |")
    print()
    for mode in ("none", "feature"):
        ok = [ovd for ovd in steps if ovd in results[mode] and not results[mode][ovd]]
        print(f"Shortest object distance with nothing missing ({mode}): {min(ok) if ok else 'none of the steps'}")
    print("\nCheck the worst steps by eye too: open the units and empty screenshots side by side.")

    if args.csv:
        with open(args.csv, "w", newline="") as f:
            wr = csv.writer(f)
            wr.writerow(["mode", "ovd", "id", "kind", "type", "distance_m", "signature_10km", "signature", "drawn"])
            wr.writerows(rows)


if __name__ == "__main__":
    main()
