"""Summarize each independent run first. No pooling across rounds."""
import argparse
import csv
import json
import math
import statistics
from collections import defaultdict
from pathlib import Path

MODELS = ("meadow_room", "meadow_parallel", "meadow_graph")


def check(condition, what):
    if not condition:
        raise ValueError(what)


def group(path):
    runs = defaultdict(list)
    with path.open(encoding="utf8", newline="") as f:
        for row in csv.DictReader(f):
            runs[row.get("case", "network"), row["model"], int(row["round"])].append(row)
    return runs


def percentiles(rows, column):
    v = sorted(float(r[column]) for r in rows)
    check(all(math.isfinite(x) and x >= 0 for x in v), "invalid times")
    return [v[math.ceil(len(v)*p/100)-1] for p in (50, 95, 99)]


def summarize(folder):
    runs = group(folder/"ticks.csv")
    if (folder/"network.csv").is_file():
        runs.update(group(folder/"network.csv"))
    result = {}
    ai = any(key[0] == "ai" for key in runs)
    for case in dict.fromkeys(k[0] for k in runs):
        net = case == "network"
        rounds = max(k[2] for k in runs if k[0] == case)
        reference = runs[case, MODELS[0], 1]
        check(reference, "missing reference")
        def signatures(rows):
            keys = ("frame", "target_hp") if net else ("rooms", "players_per_room", "batch", "workers", "tick", "applied", "rejected", "hash")
            if ai and not net:
                keys += ("bots_per_room","thoughts","candidates","bot_attacks","bot_recovers","burst_hits","respawns")
            if net:
                check(all(int(row.get("bots",0)) == (128 if ai else 0) for row in rows), "network/replay workload mismatch")
            return [tuple(r[k] for k in keys) for r in rows]
        signature = signatures(reference)
        result[case] = {}
        for mode in MODELS:
            series = []
            for i in range(1, rounds+1):
                rows = runs[case, mode, i]
                check(signatures(rows) == signature, f"parity mismatch {case} {mode} {i}")
                cols = ("observed_batch_us", "ack_batch_us") if net else ("tick_us", "dispatch_us")
                series.append(percentiles(rows, cols[0]) + percentiles(rows, cols[1]))
            summary = list(map(statistics.median, zip(*series)))
            run_medians = [r[0] for r in series]
            rate = 0
            if not net:
                def throughput(sample):
                    count = sum(int(r["applied"]) + int(r["rejected"]) for r in sample)
                    return count / sum(float(r["tick_us"]) for r in sample)
                rate = statistics.median(throughput(runs[case, mode, i]) for i in range(1, rounds+1))
            result[case][mode] = dict(p50=summary[0], p95=summary[1], p99=summary[2], sub50=summary[3],
                sub95=summary[4], sub99=summary[5], low=min(run_medians), high=max(run_medians),
                runs=rounds, ticks=len(reference), jobs=statistics.median(int(row.get("jobs",0)) for row in rows), run_p50=run_medians, million_cmd_s=rate)
            if ai and not net:
                result[case][mode]["ai_p50"] = statistics.median(percentiles(runs[case, mode, i],"ai_us")[0] for i in range(1,rounds+1))
    expected = ["small", "open", "ai", "rooms", "wide"] if ai else ["small", "open", "rooms", "boss", "wide"]
    check(list(result)[:5] == expected, "incomplete suite")
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    args = parser.parse_args()
    data = summarize(args.folder)
    (args.folder/"comparison.json").write_text(json.dumps(data, indent=2), encoding="utf8")
    with (args.folder/"summary.csv").open("w", encoding="utf8", newline="") as f:
        writer = csv.writer(f)
        writer.writerow(["case","model","p50_us","p95_us","p99_us","dispatch_or_ack_p50_us","min_run_p50","max_run_p50","jobs","runs","samples_per_run","million_cmd_s","ai_p50_us"])
        for case, modes in data.items():
            for model, s in modes.items():
                writer.writerow([case,model]+[round(s[k], 4) for k in ("p50","p95","p99","sub50","low","high","jobs","runs","ticks","million_cmd_s")]+[round(s.get("ai_p50",0),4)])
                print(f"{case:8} {model:16} p50 {s['p50']:9.2f} us    p95 {s['p95']:9.2f} us")
