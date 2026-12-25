# Contributing

StrataDB is an educational C++17 database-internals prototype. Prefer small changes with explicit correctness and performance evidence.

1. Build and run `make verify`.
2. Run the CSV fixture against DuckDB with `python3 scripts/demo.py --duckdb`.
3. Add a C++ unit test or CLI integration test for each new behavior.
4. If modifying a hot path, run `python3 benchmarks/run.py --rows 100000 1000000 --repeats 5 --output /tmp/baseline.json` before and after. Record compiler flags, input size, and environment. Do not overwrite the archived 50M reference run unless intentionally publishing a new benchmark.
5. Update the physical-plan documentation and limitations when changing execution semantics.

The engine uses integer-only, non-null columns and fixed physical query plans. Keep unsupported SQL behavior explicit rather than returning silently incorrect results. Code changes should use descriptive identifiers, clear ownership and lifetime boundaries, and checked arithmetic where needed.
