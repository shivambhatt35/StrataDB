#!/usr/bin/env python3
"""Compare physical batch sizes using identical input and exact-result checks."""
import argparse
import json
from pathlib import Path
import statistics
import subprocess

ROOT = Path(__file__).resolve().parents[1]


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--rows", type=int, default=10_000_000)
    p.add_argument("--customers", type=int, default=10_000)
    p.add_argument("--repeats", type=int, default=5)
    p.add_argument("--threshold", type=int, default=5000)
    p.add_argument("--batches", nargs="+", type=int, default=[64, 256, 2048, 8192, 32768])
    p.add_argument("--output", type=Path, default=ROOT / "benchmarks/batch_sweep.json")
    args = p.parse_args()
    if min(args.batches) <= 0 or args.rows <= 0 or args.customers <= 0:
        p.error("rows, customers and batch sizes must be positive")
    baseline = None
    cases = []
    for batch in args.batches:
        cmd = [str(ROOT / "build/stratadb"), "--query", "join", "--rows", str(args.rows),
               "--customers", str(args.customers), "--repeats", str(args.repeats),
               "--threshold", str(args.threshold), "--batch", str(batch)]
        result = json.loads(subprocess.check_output(cmd, text=True, cwd=ROOT))
        if baseline is None:
            baseline = result["result"]
        elif result["result"] != baseline:
            raise RuntimeError(f"Result mismatch for batch size {batch}")
        cases.append(result)
        print(f"batch={batch:>6}  median={statistics.median(result['times_ms']):.3f} ms")
    payload = {"rows": args.rows, "customers": args.customers, "threshold": args.threshold,
               "all_results_equal": True, "raw": cases}
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(payload, indent=2) + "\n")


if __name__ == "__main__":
    main()
