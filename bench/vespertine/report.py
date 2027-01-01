# SPDX-License-Identifier: Apache-2.0
"""Summarize complete BedholdStreamTests output. Supply one or more Swift test logs."""
import json
from pathlib import Path
from statistics import mean, median
import sys

sources = {"scene": 17, "joc-714.ec3": 10, "joc-916.ec3": 10}
modes = ("player", "off", "retry", "follow", "both")
rows = {}


def require(condition, message):
    if not condition:
        raise ValueError(message)


def signature(row):
    return {**row, "trace": {k: v for k, v in row["trace"].items() if k not in ("refill", "core", "bedRender")}}


for path in sys.argv[1:]:
    for line in Path(path).read_text().splitlines():
        if not line.startswith("STREAM "):
            continue
        data = json.loads(line[7:])
        key = data["source"], data["name"], data["mode"]
        runs = rows.setdefault(key, [])
        if runs:
            require(signature(runs[0]) == signature(data), f"results changed on repeat for {key}")
        runs.append(data)

expected = {(src, name, m) for src, n in sources.items() for m in modes
            for name in ["long0", "long1", "long2", "long3"] + [f"short{i}" for i in range(n + 1)]}
require(set(rows) == expected, f"missing {len(expected - set(rows))}, extra {len(set(rows) - expected)}")
for key, runs in rows.items():
    src, name, m = key
    r = runs[0]
    t = r["trace"]
    require(r["damage"] == rows[src, name, "player"][0]["damage"], f"damage differs for {key}")
    clean = name in ("short0", "long0")
    require(len(r["damage"]) == (0 if clean else 5 if name.startswith("long") else 1), f"bad fault count for {key}")
    require(bool(t["bed"]) != clean, f"unexpected bed transition for {key}")
    if not r["damage"] or m == "player":
        require(r["controlDifferences"] == 0, f"control mismatch for {key}")
    if name.startswith("short") and m == "retry":
        off = rows[src, name, "off"][0]
        require(t["back"] == off["trace"]["back"] and r["fullObjectFrames"] == off["fullObjectFrames"]
                and r["pcmSHA256"] == off["pcmSHA256"], f"initial recovery changed for {key}")
    if name.startswith("long"):
        require(r["frames"] == 8640000 and len(r["errorsLU"]) == 18, f"bad duration for {key}")
    require(len(t["back"]) == len(t["candidateMismatch"]) == len(r["mismatches"]), f"incomplete check for {key}")


def wrong(row):
    return sum(a + b > 0 for a, b in zip(row["mismatches"], row["trace"]["candidateMismatch"]))


print("All clean timelines matched the player bit for bit.")
print("Short damage: source mode returns copies full_s recovered_s wrong differing_samples_vs_player postfade_samples")
for src in [*sources, "all"]:
    for m in modes:
        group = [runs[0] for (s, n, mode), runs in rows.items()
                 if (s == src or src == "all") and mode == m and n.startswith("short") and n != "short0"]
        print(src, m, sum(len(r["trace"]["back"]) for r in group), len(group),
              "%.6f" % (sum(r["fullObjectFrames"] for r in group) / 48000),
              "%.6f" % (sum(sum(r["recoveredFrames"]) for r in group) / 48000),
              sum(map(wrong, group)), sum(r["controlDifferences"] for r in group),
              sum(sum(r["recoveredFrames"]) * (16 if r["source"] == "joc-916.ec3" else 12) for r in group))

print("Player stayed: source copy packet fresh audio windows partial quiet_dBFS rejected")
for (src, name, m), runs in rows.items():
    r = runs[0]
    t = r["trace"]
    if m == "player" and name.startswith("short") and r["damage"] and not t["back"]:
        print(src, name, r["damage"][0]["packet"], t["fresh"], t["audio"], t["windows"],
              t["checked"], t["quiet"], t["failed"])

print("Short returns changed by retry: source copy packet off_frame retry_frame")
for (src, name, m), runs in rows.items():
    if m == "off" and name.startswith("short"):
        before = runs[0]["trace"]["back"]
        after = rows[src, name, "retry"][0]["trace"]["back"]
        if before != after:
            print(src, name, runs[0]["damage"][0]["packet"], before, after)

for layout in ("long1", "long2", "long3"):
    print(layout, "source mode returns full_s mean_LU max_LU wrong return_frames mismatch_vs_player")
    for src in sources:
        for m in modes:
            r = rows[src, layout, m][0]
            back = r["trace"]["back"]
            print(src, m, len(back), "%.6f %.6f %.6f" % (r["fullObjectFrames"] / 48000,
                  mean(r["errorsLU"]), max(r["errorsLU"])), wrong(r), back, r["controlDifferences"])

print("Long damage: source mode repeats core_CPU_ms/s refill_CPU_ms/s core_max_wall_ms core_max_CPU_ms refill_max_wall_ms")
for src in sources:
    for m in modes:
        group = rows[src, "long1", m]
        traces = [r["trace"] for r in group]
        print(src, m, len(group), *("%.5f" % (1000 * median(t[c]["cpu"] for t in traces) / 180)
                                   for c in ("core", "refill")),
              *("%.5f" % (1000 * max(t[c][f] for t in traces))
                for c, f in (("core", "maxWall"), ("core", "maxCPU"), ("refill", "maxWall"))))
for c in ("core", "refill"):
    for f in ("maxCPU", "maxWall"):
        value, key = max((r["trace"][c][f], k) for k, group in rows.items() for r in group)
        print(c, f, "all calls: %.6f ms" % (value * 1000), key)
trials = [group[0] for k, group in rows.items() if k[2] != "player"]
print("Wrong Bedhold returns / accepted, excluding repeats:", sum(map(wrong, trials)), "/",
      sum(len(r["trace"]["back"]) for r in trials))
