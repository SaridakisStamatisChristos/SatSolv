#!/usr/bin/env python3
"""Verify the frozen competition split without running or tuning a solver."""
import csv
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1] / "benchmarks"

def fold(family):
    n = 2166136261
    for b in ("SatSolv-X-2026-v1:" + family).encode("ascii"):
        n = ((n ^ b) * 16777619) & 0xffffffff
    return n % 3

def verify():
    e = json.loads((ROOT / "x2026-exclusions.json").read_text())
    m = json.loads((ROOT / "x2026-split.json").read_text())
    ids, families = set(e["known_identifiers"]), set(e["known_families"])
    with (ROOT / "x2026-official-metadata.csv").open(newline="") as f:
        source = list(csv.DictReader(f))
    assert len(source) == 400
    assert len({r["hash"] for r in source}) == 400
    assert len(ids) == 162 and len(families) == 41
    rows = []
    for r in source:
        family = r["family"]
        split = ("exposed" if r["hash"] in ids or r["isohash2"] in ids else
                 "final" if family not in families else
                 "validation" if fold(family) == 0 else "train")
        rows.append(dict(isohash2=r["isohash2"], gbd_hash=r["hash"],
                         author=r["author"], family=family,
                         expected=r["result"], split=split))
    assert rows == m["rows"]
    counts = {s: sum(r["split"] == s for r in rows) for s in set(r["split"] for r in rows)}
    assert counts == m["counts"] and counts["final"] == 167
    groups = {s: {r["family"] for r in rows if r["split"] == s}
              for s in ("train", "validation", "final")}
    assert not (groups["train"] & groups["validation"] or
                groups["train"] & groups["final"] or groups["validation"] & groups["final"])
    print(json.dumps(counts, sort_keys=True))
    return counts

if __name__ == "__main__":
    verify()
