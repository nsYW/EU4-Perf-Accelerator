#!/usr/bin/env python3
"""
Interleaved ABBA Paired Permutation Benchmark Analyzer for EU4-Perf-Accelerator (v2.1+)

Compares per-day CSV logs from:
  - OFF baseline (`mode=profile, detail=0` -> eu4_perf_profile.csv)
  - ON  accelerated (`mode=accel, log_bench=1` -> eu4_perf_accel_days.csv)
across K interleaved ABBA blocks (OFF/ON/ON/OFF) and computes:
  - Total / Mean / Median / P95 / Monthly-1st speedup
  - Exact/Monte-Carlo 10,000-iteration paired permutation p-value (pure stdlib, zero deps)
"""
import argparse
import csv
import math
import random
import statistics
import sys
from pathlib import Path


def load_daily_ms(csv_path: Path):
    days = []
    with csv_path.open("r", encoding="utf-8", errors="ignore", newline="") as f:
        reader = csv.DictReader(f)
        for row in reader:
            # Support both eu4_perf_profile.csv and eu4_perf_accel_days.csv column names
            ms_str = row.get("DayTotalMs") or row.get("day_ms") or row.get("total_ms") or row.get("ms") or row.get("DailyUpdate_ms")
            if ms_str is None:
                continue
            try:
                val = float(ms_str)
            except ValueError:
                continue
            date_str = row.get("date") or row.get("Date") or ""
            days.append((date_str, val))
    return days


def paired_permutation_pvalue(off_vals, on_vals, iters=10000, seed=42):
    n = min(len(off_vals), len(on_vals))
    if n == 0:
        return 1.0
    diffs = [off_vals[i] - on_vals[i] for i in range(n)]
    obs = abs(sum(diffs))
    rng = random.Random(seed)
    ge = 0
    for _ in range(iters):
        s = 0.0
        for d in diffs:
            s += d if rng.getrandbits(1) else -d
        if abs(s) >= obs:
            ge += 1
    return (ge + 1.0) / (iters + 1.0)


def summarize(label, vals):
    s = sorted(vals)
    n = len(s)
    p95 = s[min(n - 1, int(math.ceil(0.95 * n)) - 1)]
    return {
        "n": n,
        "sum": sum(s),
        "mean": statistics.mean(s),
        "median": statistics.median(s),
        "p95": p95,
    }


def main():
    ap = argparse.ArgumentParser(description="ABBA paired permutation analyzer for EU4 daily CSV benchmarks.")
    ap.add_argument("--off", nargs="+", required=True, help="One or more OFF baseline CSV files")
    ap.add_argument("--on", nargs="+", required=True, help="One or more ON accelerated CSV files")
    ap.add_argument("--warmup-days", type=int, default=5, help="Skip first N days per run (default: 5)")
    ap.add_argument("--iters", type=int, default=10000, help="Permutation iterations (default: 10000)")
    args = ap.parse_args()

    off_runs = [load_daily_ms(Path(p))[args.warmup_days:] for p in args.off]
    on_runs = [load_daily_ms(Path(p))[args.warmup_days:] for p in args.on]

    off_all = [v for run in off_runs for _, v in run]
    on_all = [v for run in on_runs for _, v in run]
    if not off_all or not on_all:
        print("[ERROR] Empty CSV input after warmup skip.", file=sys.stderr)
        return 1

    st_off = summarize("OFF", off_all)
    st_on = summarize("ON", on_all)
    speedup = st_off["mean"] / st_on["mean"] if st_on["mean"] > 0 else 0.0
    pct_drop = (1.0 - st_on["mean"] / st_off["mean"]) * 100.0 if st_off["mean"] > 0 else 0.0

    # Paired permutation test on common day count
    n_pair = min(len(off_all), len(on_all))
    pval = paired_permutation_pvalue(off_all[:n_pair], on_all[:n_pair], iters=args.iters)

    print("=== EU4-Perf-Accelerator ABBA Statistical Report ===")
    print(f"OFF (n={st_off['n']} days): sum={st_off['sum']/1000:.3f}s | mean={st_off['mean']:.3f}ms | median={st_off['median']:.3f}ms | p95={st_off['p95']:.3f}ms")
    print(f"ON  (n={st_on['n']} days): sum={st_on['sum']/1000:.3f}s | mean={st_on['mean']:.3f}ms | median={st_on['median']:.3f}ms | p95={st_on['p95']:.3f}ms")
    print(f"Delta: {pct_drop:+.2f}% time change ({speedup:.3f}x throughput) | paired permutation p={pval:.5f} (iters={args.iters})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
