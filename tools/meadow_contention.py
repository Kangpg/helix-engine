"""Check matched raid/probe captures and aggregate independently timed runs."""
import argparse
import csv
import json
import math
from pathlib import Path
from statistics import median


def require(ok, reason):
    if not ok:
        raise ValueError(reason)


def percentile(values, p):
    return sorted(values)[math.ceil(len(values)*p/100)-1]


def load_runs(folder, probe, pairs=False, four=False):
    rows = json.loads((folder/"runs.json").read_text(encoding="utf8"))
    models = ["locked"] if probe else ["room", "locked", "sector"]
    if four:
        require(not probe, "four-model comparison requires uninstrumented runs")
        models.append("resource")
    layouts = ["pairs"] if pairs else ["spread", "focus"]
    require(rows, "empty suite")
    rounds = max(r["round"] for r in rows)
    expected = {(i, m, k) for i in range(1, rounds+1) for m in models for k in layouts}
    for r in rows:
        model, layout, i = r["model"], r["layout"], r["round"]
        require((i,model,layout) in expected and r["instrument"] == probe, "duplicate or wrong suite")
        expected.remove((i,model,layout))
        file = f"{i}-{model}.csv" if pairs else f"{i}-{layout}-{model}.csv"
        with (folder/file).open(encoding="utf8", newline="") as f:
            ticks = list(csv.DictReader(f))
        n = r["sessions"]
        waves = r["live"]["count"]
        sent = ((2 if pairs else 3)*n+12)*waves
        require(len(ticks) == r["tick"]["count"] and waves > 0, file)
        require(r["checks"] == n and r["sent"] == r["replies"] == sent, file)
        for kind in ("move", "attack", "recover", "burst", "radar", "look"):
            count = n*waves if kind == "move" else n*waves//5
            if kind == "attack" and not pairs:
                count += n*waves
            if kind == "look":
                count += 12*waves
            require(r["packet"][kind]["count"] == count, file+" "+kind)
        if not pairs:
            require(r["damage"] == n*(waves+10)*10 and r["targets"] == (1 if layout == "focus" else n//64), file)
        for j, t in enumerate(ticks):
            require(int(t["tick"]) == int(ticks[0]["tick"])+j, file+" tick gap")
            require(int(t["entities"]) == n+r["bots"]+(0 if pairs else 64), file+" population")
            require(int(t["thoughts"]) == r["bots"], file+" missing AI")
            require(int(t["applied"])+int(t["rejected"]) == int(t["processed"]), file+" accounting")
            if pairs and four:
                require("lock_attempts" not in t, file+" unexpected counters")
                continue
            for a,m,w in (("lock_attempts","lock_misses","wait_ns"),("target_attempts","target_misses","target_wait_ns")):
                require(0 <= int(t[m]) <= int(t[a]) and int(t[w]) >= 0, file+" counters")
                require(probe or int(t[a]) == 0, file+" unexpected instrumentation")
        for section in ("tick","ai"):
            for p in (50,95,99):
                x = percentile([float(t[section+"_us"]) for t in ticks],p)
                require(abs(x-r[section][f"p{p}"])<0.001, file+" percentile")
        for k in ("lock_attempts","lock_misses","wait_ns","target_attempts","target_misses","target_wait_ns"):
            r[k] = sum(int(t.get(k,0)) for t in ticks)
        if probe:
            require(r["lock_attempts"]>0 and (pairs or r["target_attempts"]>0), file+" no probe")
        r["jobs"] = percentile([int(t["jobs"]) for t in ticks],50)
        r["waves"] = waves
        if four:
            require(r["bots"]==3840 and r["ack"]["count"]==sent-r["packet"]["radar"]["count"]-
                    r["packet"]["look"]["count"], file+" response counts")
            require(all(0 <= float(t["ai_us"]) <= float(t["tick_us"]) for t in ticks), file+" timing")
            r["rest_us"] = percentile([float(t["tick_us"])-float(t["ai_us"]) for t in ticks],50)
            r["rules_rejected"] = sum(int(t["rejected"]) for t in ticks)
            r["processed"] = sum(int(t["processed"]) for t in ticks)
            require(int(r["totals"][6])==r["processed"] and int(r["totals"][8])==r["rules_rejected"],
                    file+" server totals")
            require(r["radars"]>0 and r["replies"]==sum(p["count"] for p in r["packet"].values()), file+" packets")
    require(not expected, "missing runs")
    return rows


def summarize(raid, probe, pairs=None):
    measured = load_runs(raid,False)
    probes = load_runs(probe,True)
    if pairs:
        probes += load_runs(pairs,True,True)
    require(len({(r["sessions"],r["bots"],r["waves"]) for r in measured+probes}) == 1,"unmatched inputs")
    perf = timings(measured, ("spread","focus"), ("room","locked","sector"))
    return perf, lock_summary(probes)


def timings(measured, layouts, models):
    perf = []
    for key in layouts:
        for m in models:
            group = [r for r in measured if r["layout"] == key and r["model"] == m]
            row = dict(layout=key,model=m,runs=len(group),sent=sum(r["sent"] for r in group),
                       ticks=sum(r["tick"]["count"] for r in group),rps=median(r["rps"] for r in group),
                       jobs=median(r["jobs"] for r in group))
            for col in ("tick","ai","period","ack","live"):
                for p in ("p50","p95","p99"):
                    row[f"{col}_{p}_ms"] = round(median(r[col][p] for r in group)/(1000 if col in ("tick","ai") else 1),5)
            for fn in (min,max):
                row["tick_"+fn.__name__+"_ms"] = round(fn(r["tick"]["p50"] for r in group)/1000,5)
            if "rest_us" in group[0]:
                row["outside_ai_p50_ms"] = round(median(r["rest_us"] for r in group)/1000,5)
                row["max_send_lag_p95_ms"] = max(r["drift"]["p95"] for r in group)
                for packet in ("move","attack","recover","burst","look","radar"):
                    row[packet+"_p95_ms"] = median(r["packet"][packet]["p95"] for r in group)
            perf.append(row)
    return perf


def lock_summary(probes):
    locks = []
    for key in ("pairs","spread","focus"):
        group = [r for r in probes if r["layout"] == key]
        if not group:
            continue
        for scope in (["all"] if key=="pairs" else ["all","targets"]):
            a,m,w = ("lock_attempts","lock_misses","wait_ns") if scope=="all" else ("target_attempts","target_misses","target_wait_ns")
            attempts, misses, ns = [sum(r[k] for r in group) for k in (a,m,w)]
            ticks = sum(r["tick"]["count"] for r in group)
            locks.append(dict(layout=key,scope=scope,runs=len(group),ticks=ticks,attempts=attempts,misses=misses,
                              miss_pct=round(100*misses/attempts,5),total_wait_ms=round(ns/1e6,5),
                              worker_wait_us_per_tick=round(ns/1000/ticks,4),
                              mean_wait_us_per_miss=round(ns/1000/misses,4) if misses else None))
    return locks


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("raid",type=Path)
    parser.add_argument("probe",type=Path)
    parser.add_argument("output",type=Path)
    parser.add_argument("--pairs",type=Path)
    args = parser.parse_args()
    data = dict(zip(("timing","locks"),summarize(args.raid,args.probe,args.pairs)))
    args.output.mkdir(parents=True,exist_ok=True)
    for name, rows in data.items():
        with (args.output/(name+".csv")).open("w",encoding="utf8",newline="") as f:
            writer = csv.DictWriter(f,fieldnames=list(rows[0]))
            writer.writeheader()
            writer.writerows(rows)
    (args.output/"comparison.json").write_text(json.dumps(data,indent=2), encoding="utf8")
    print("OK: matched raid and lock captures")
