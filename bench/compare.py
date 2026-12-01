#!/usr/bin/env python3
"""Turn Google Benchmark JSON output into a Markdown table.

    python3 bench/compare.py bench/results/baseline.json
        -> table of one run

    python3 bench/compare.py bench/results/baseline.json bench/results/new.json
        -> side-by-side comparison with % change in throughput

Expects runs made with --benchmark_repetitions=N --benchmark_report_aggregates_only=true,
and uses the median of the repetitions.
"""
import json
import sys


def load(path):
    """Returns {benchmark name: (median ns per item, median items/s, cv %)}."""
    with open(path) as f:
        data = json.load(f)
    rows = {}
    for b in data["benchmarks"]:
        name, agg = b["run_name"], b.get("aggregate_name")
        if agg == "median":
            ips = b.get("items_per_second", 0.0)
            rows.setdefault(name, {})["ips"] = ips
            rows[name]["ns"] = 1e9 / ips if ips else float("nan")
        elif agg == "cv":
            rows.setdefault(name, {})["cv"] = b.get("items_per_second", 0.0) * 100
    return rows


def fmt_rate(ips):
    return f"{ips / 1e6:.2f}M/s"


def main(argv):
    if len(argv) not in (2, 3):
        print(__doc__)
        return 1

    base = load(argv[1])
    if len(argv) == 2:
        print("| Benchmark | ns / item | Throughput | Noise (CV) |")
        print("|---|--:|--:|--:|")
        for name, r in base.items():
            print(f"| {name} | {r['ns']:.1f} | {fmt_rate(r['ips'])} | {r.get('cv', 0):.1f}% |")
        return 0

    new = load(argv[2])
    print("| Benchmark | Before | After | Change |")
    print("|---|--:|--:|--:|")
    for name, r in base.items():
        if name not in new:
            continue
        change = (new[name]["ips"] / r["ips"] - 1) * 100
        # Anything within the measurement noise is not a real difference.
        noise = max(r.get("cv", 0), new[name].get("cv", 0))
        flag = "" if abs(change) > 2 * noise else " (noise)"
        print(f"| {name} | {fmt_rate(r['ips'])} | {fmt_rate(new[name]['ips'])} | {change:+.1f}%{flag} |")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
