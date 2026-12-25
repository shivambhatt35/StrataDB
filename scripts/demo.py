#!/usr/bin/env python3
"""Run the checked-in numerical fixture; validate and optionally compare DuckDB."""
import argparse
import json
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
EXPECTED = {
    "scan": [1750, 4],
    "row_scan": [1750, 4],
    "join": [[10, 800, 2], [11, 300, 1], [20, 250, 1]],
    "nested": [[10, 800, 2], [11, 300, 1], [20, 250, 1]],
}


def run(binary, query, *extra):
    return json.loads(subprocess.check_output([
        str(binary), "--query", query, "--fact-csv", "examples/transactions.csv",
        "--dim-csv", "examples/customers.csv", "--threshold", "100",
        "--batch", "2", "--repeats", "3", *extra,
    ], cwd=ROOT, text=True))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", type=Path, default=ROOT / "build/stratadb")
    parser.add_argument("--duckdb", action="store_true", help="Compare with DuckDB as well")
    parser.add_argument("--output", type=Path, help="Optional JSON file for observed results")
    args = parser.parse_args()
    binary = args.binary.resolve()
    observed = {}
    for query, expected in EXPECTED.items():
        result = run(binary, query)
        if result["result"] != expected:
            raise RuntimeError(f"{query}: expected {expected}, got {result['result']}")
        observed[query] = result["result"]
    payload = {"threshold": 100, "batch": 2, "cases": observed, "all_equal": True}
    if args.duckdb:
        import duckdb
        con = duckdb.connect()
        con.execute("CREATE TABLE transactions AS SELECT * FROM read_csv_auto(?)",
                    [str(ROOT / "examples/transactions.csv")])
        con.execute("CREATE TABLE customers AS SELECT * FROM read_csv_auto(?)",
                    [str(ROOT / "examples/customers.csv")])
        scan = list(con.execute("SELECT COALESCE(SUM(amount),0), COUNT(*) FROM transactions WHERE amount > 100").fetchone())
        join = [list(row) for row in con.execute("""
            SELECT c.region, SUM(t.amount), COUNT(*) FROM transactions t JOIN customers c
            ON t.customer_id=c.customer_id WHERE t.amount > 100 GROUP BY c.region ORDER BY c.region
        """).fetchall()]
        if scan != observed["scan"] or join != observed["join"]:
            raise RuntimeError("DuckDB fixture mismatch")
        payload["duckdb"] = {"scan": scan, "join": join, "all_equal": True}
    output = json.dumps(payload, indent=2) + "\n"
    print(output, end="")
    if args.output:
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(output)


if __name__ == "__main__":
    main()
