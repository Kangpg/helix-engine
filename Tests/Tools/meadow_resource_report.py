"""Validate the four-model TCP captures and report per-run percentile medians."""
import argparse
import csv
import json
from pathlib import Path

from meadow_contention import load_runs, require, timings


def compare(pairs, raid):
    groups = load_runs(pairs,False,pairs=True,four=True) + load_runs(raid,False,four=True)
    require(len({(r["sessions"], r["bots"], r["waves"]) for r in groups}) == 1, "different load settings")
    models = ("room","locked","sector","resource")
    layouts = ("pairs","spread","focus")
    result = timings(groups, layouts, models)
    require(len({r["runs"] for r in result}) == 1, "different round counts")
    for key in layouts:
        sub = [r for r in groups if r["layout"]==key]
        require(len({r["bytes"] for r in sub})==1, "different request sizes for "+key)
        require(len({r["damaged"] for r in sub})==1, "different final count at 90 HP for "+key)
    return dict(sessions=groups[0]["sessions"], bots=groups[0]["bots"], waves=groups[0]["waves"],
                runs=len(groups), replies=sum(r["replies"] for r in groups), timing=result)


if __name__=="__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("pairs","raid","output"):
        parser.add_argument(name,type=Path)
    args=parser.parse_args()
    report=compare(args.pairs,args.raid)
    args.output.mkdir(parents=True,exist_ok=True)
    rows=report["timing"]
    (args.output/"comparison.json").write_text(json.dumps(report,indent=2),encoding="utf8")
    with (args.output/"timing.csv").open("w",encoding="utf8",newline="") as f:
        writer=csv.DictWriter(f,fieldnames=list(rows[0]))
        writer.writeheader()
        writer.writerows(rows)
    print(report["runs"],"runs,",report["replies"],"responses")
    for r in rows:
        print(f"{r['layout']:6} {r['model']:10} {r['tick_p50_ms']:8.3f} / {r['tick_p95_ms']:8.3f} ms  {r['jobs']} jobs")
