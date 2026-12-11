#!/usr/bin/env python3
"""
Rebuild request_body.json for ml-fin-pos-test-input-CASE1_1.

These test files are assumed to ALREADY be in the ML-canonical basis — no
rotation is applied here. The only transformation is FPS downsampling to
exactly 1024 points per cloud (matches PointCloudUtils::farthestPointSampleDeterministic).

If the repo still contains the ORIGINAL Crown_*.xyz files (in clouds/ subdir),
this script reads them, FPS-samples to 1024, writes flat to root, and zips.

If clouds/ is absent (already flattened by a previous run), the script instead
assumes Crown_*.xyz at root are already FPS'd and just zips them.

Result:
  <root>/bases.json
  <root>/Crown_XX.xyz   (exactly 1024 lines each)
  <root>/request_body.json
"""

import base64
import io
import json
import math
import shutil
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).parent.resolve()
CLOUDS_DIR = ROOT / "clouds"
BASES_JSON = ROOT / "bases.json"
OUTPUT_JSON = ROOT / "request_body.json"
CASE_ID = "CASE1_1"
FPS_SAMPLE_COUNT = 1024


# ---------- Deterministic FPS, matches PointCloudUtils::farthestPointSampleDeterministic ----------

def _len_sq(p):
    return p[0] * p[0] + p[1] * p[1] + p[2] * p[2]


def farthest_point_sample_deterministic(points, num_samples):
    n = len(points)
    if n == 0:
        raise ValueError("empty cloud")
    if num_samples == 0:
        raise ValueError("num_samples must be > 0")

    for i, p in enumerate(points):
        if not (math.isfinite(p[0]) and math.isfinite(p[1]) and math.isfinite(p[2])):
            raise ValueError(f"non-finite point at index {i}")

    num_unique = min(num_samples, n)

    # Seed: farthest-from-origin, first index on ties (strict >).
    best_norm_sq = _len_sq(points[0])
    farthest_idx = 0
    for i in range(1, n):
        ns = _len_sq(points[i])
        if ns > best_norm_sq:
            best_norm_sq = ns
            farthest_idx = i

    selected = []
    is_selected = [False] * n
    INF = float("inf")
    min_dist_sq = [INF] * n

    for it in range(num_unique):
        selected.append(farthest_idx)
        is_selected[farthest_idx] = True
        cx, cy, cz = points[farthest_idx]
        for j in range(n):
            px, py, pz = points[j]
            dx = px - cx
            dy = py - cy
            dz = pz - cz
            d = dx * dx + dy * dy + dz * dz
            if d < min_dist_sq[j]:
                min_dist_sq[j] = d
        if it + 1 >= num_unique:
            break
        best = -INF
        farthest_idx = n
        for j in range(n):
            if is_selected[j]:
                continue
            if min_dist_sq[j] > best:
                best = min_dist_sq[j]
                farthest_idx = j
        if farthest_idx == n:
            raise RuntimeError("FPS internal: no unselected point found")

    if num_unique == num_samples:
        return selected

    padded = list(selected)
    for i in range(num_samples - num_unique):
        padded.append(selected[i % num_unique])
    return padded


# ---------- XYZ I/O ----------

def read_xyz(path):
    pts = []
    with open(path, "r") as f:
        for line in f:
            s = line.split()
            if len(s) < 3:
                continue
            pts.append((float(s[0]), float(s[1]), float(s[2])))
    return pts


def write_xyz(path, points):
    with open(path, "w") as f:
        for x, y, z in points:
            f.write(f"{x} {y} {z}\n")


# ---------- Main ----------

def main():
    # Accept xyz files in either clouds/ or at root. Always FPS to 1024 and write flat at root.
    if CLOUDS_DIR.exists():
        src_dir = CLOUDS_DIR
    else:
        src_dir = ROOT
    xyz_files = sorted(src_dir.glob("Crown_*.xyz"))
    if not xyz_files:
        print(f"no Crown_*.xyz files found in {src_dir}", file=sys.stderr)
        sys.exit(1)

    generated = []
    for xyz in xyz_files:
        pts = read_xyz(xyz)
        if not pts:
            print(f"skipping empty cloud: {xyz.name}")
            continue
        if len(pts) == FPS_SAMPLE_COUNT:
            sampled = pts  # already sampled, no-op
        else:
            idx = farthest_point_sample_deterministic(pts, FPS_SAMPLE_COUNT)
            sampled = [pts[i] for i in idx]
        out_path = ROOT / xyz.name
        write_xyz(out_path, sampled)
        generated.append(out_path.name)
        print(f"{xyz.name}: {len(pts)} -> {len(sampled)} pts (no rotation)")

    if CLOUDS_DIR.exists():
        shutil.rmtree(CLOUDS_DIR)
        print(f"removed subdir: {CLOUDS_DIR.name}/")

    # Zip at root (bases.json + Crown_XX.xyz). bases.json is taken verbatim.
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w", zipfile.ZIP_DEFLATED) as zf:
        zf.write(BASES_JSON, arcname="bases.json")
        for name in generated:
            zf.write(ROOT / name, arcname=name)
    zip_bytes = buf.getvalue()
    zip_b64 = base64.b64encode(zip_bytes).decode("ascii")
    print(f"zip size: {len(zip_bytes)} bytes, b64 size: {len(zip_b64)} chars")

    body = {
        "case_id": CASE_ID,
        "zip_bytes_b64": zip_b64,
    }
    with open(OUTPUT_JSON, "w") as f:
        json.dump(body, f, indent=2)
    print(f"wrote {OUTPUT_JSON}")


if __name__ == "__main__":
    main()
