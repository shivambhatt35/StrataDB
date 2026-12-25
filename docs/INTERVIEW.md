# Systems interview walkthrough

This project is a study aid and a working reference implementation. Before presenting it in an interview, compile it locally, read each operator, reproduce the benchmarks, and make a substantive improvement yourself.

## A 90-second explanation

A simple relational workload transforms from row-by-row processing into a columnar physical plan. StrataDB stores int64 columns in contiguous vectors, scans bounded batches, uses selection indices for filtering, constructs a hash index from a dimension, and probes that index to aggregate by region. Fusing join and aggregation avoids storing matching tuples. A benchmark harness compares complete sums and counts to DuckDB on independently generated identical inputs, with single-thread, warm-query timing and process peak RSS.

## Questions to be ready for

| Question | Where to investigate |
|---|---|
| Why columnar rather than row-oriented? | `scan_sum` vs `row_scan_sum`; cache-line utilization and access pattern. |
| Why hash join? | `build_index`, `join_group`, `nested_loop_group`; build/probe complexity and skew. |
| Why batches of 2,048? | `Scan::next`; try different batch sizes; inspect actual results. |
| How are duplicate keys handled? | Hash value stores a vector of region payloads; test duplicate matches. |
| How do you prevent bad results? | Checked aggregate addition, validation, differential tests against two independent algorithms. |
| What's missing from a real engine? | Null semantics, optimizer, types, disk spill, transactions, parallelism and generalized query plans. |
| What did you personally contribute? | Be transparent about AI-assisted scaffolding; describe your own reviewed changes, experiments, and findings. |
| How do results relate to Redshift and Spark? | Distributed engines add network shuffle, partitioning and replication; this prototype implements local physical operators, not distributed scheduling. |

## Experiment exercises

- Sweep `--batch 64`, `512`, `2048`, `8192` on the same join workload. Plot median and variation, explain the result.
- Change selectivity using `--threshold 0`, `5000`, `9500`, `9999`; explain selection-vector costs.
- Add an open-addressed hash table, measure duplicate and skew-heavy key workloads, and compare with the baseline.
- Build and run under AddressSanitizer and UndefinedBehaviorSanitizer, then profile release builds with available system tools.
