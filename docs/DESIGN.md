# Engineering design

## Scope and goals

StrataDB is an educational, single-process analytical execution engine. It demonstrates the machinery beneath a data warehouse rather than replacing a production database. The implemented workloads are scan/filter/SUM/COUNT and filtered inner equi-join with grouped SUM/COUNT. The C++ engine uses standard-library data structures and has no external runtime dependency. DuckDB is only used in the Python benchmark harness as an independent oracle.

![Physical architecture](architecture.svg)

## Physical data model

Every table contains a vector of column names and one contiguous `std::vector<int64_t>` per column. All columns have equal length. Each logical row is represented by the same offset into each vector. Compared with an array of structures, a scan of the amount column reads one eight-byte value per row instead of pulling unrelated keys and dates into the cache. A projection is a non-owning, name-resolved view over the underlying columns. The caller must keep the table alive.

```text
AoS (row layout)   [key, amount, day] [key, amount, day] ...
SoA (column layout)
  key:             [k0, k1, k2, ...]
  amount:          [a0, a1, a2, ...]  <- scan this contiguous stream
  day:             [d0, d1, d2, ...]
```

The built-in generator creates deterministic non-null signed 64-bit columns:
- fact: customer_id = (48271 * i + 17) mod customer_count; amount = (7919 * i + 23) mod 10000; day = i mod 365
- customer: customer_id = i; region = i mod 32

The default 2,048-row batch processes 16 KiB of one int64 column, plus selection indices and other data when needed. This is a tunable design parameter, not a guarantee of L1-cache residency. Batches hold row ranges and optional selected row offsets. Filtering never copies full tuples; the fused scalar scan bypasses selection materialization entirely.

## Operators and algorithms

| operator | implementation | typical complexity |
|---|---|---|
| Scan | advancing bounded ranges over column vectors | O(N), O(1) batch metadata |
| Predicate filter | comparison on one column; selected offsets | O(N), O(B) temporary offsets |
| Projection | map names to column indices; non-owning view | O(P × C) name resolution |
| Hash index build | unordered_map from key to vector of payloads | expected O(M) time and memory |
| Hash probe | lookup key; emit one aggregate contribution per matching payload | expected O(N + J) |
| Grouping | unordered_map region -> {sum,count}; sorted output | expected O(J), O(G) state |
| Nested-loop baseline | inspect each qualifying fact against every dimension row | O(N × M) |

N: fact rows; M: dimension rows; J: matched row pairs; B: batch size; G: groups; P: projection width; C: number of columns. Hash operations have worst-case collision behavior, so the linear claims are expected rather than guaranteed.

The join uses inner join semantics, including duplicate dimension keys and missing-key exclusion. Groups are sorted for deterministic output. SUM and COUNT use checked int64 accumulation; overflow throws instead of silently wrapping. SQL NULL, strings, outer joins, arbitrary SQL parsing, persisted files, transactions, concurrency, SIMD intrinsics and spills are explicitly out of scope.

## Execution plans

### Q1 — selective scan
```sql
SELECT COALESCE(SUM(amount), 0), COUNT(*)
FROM transactions WHERE amount > 5000;
```
Physical plan: column scan -> fused threshold + aggregate. The row-store baseline computes the exact same output using `vector<Row>`.

### Q2 — filtered join aggregation
```sql
SELECT c.region, SUM(t.amount), COUNT(*)
FROM transactions t INNER JOIN customers c
ON t.customer_id = c.customer_id
WHERE t.amount > 5000
GROUP BY c.region ORDER BY c.region;
```
Physical plan: build dimension hash index -> scan fact batches -> filter amounts -> probe hash index -> hash aggregate -> ordered output. Join and aggregate are fused, so there is no materialized intermediate result table.

## Trade-offs

- Building the hash table per invocation includes build cost in benchmark timings; caching a dimension index would improve repeated queries but change workload semantics.
- `unordered_map<Value, vector<Value>>` handles one-to-many matches correctly, at some allocation cost. An open-addressed flat hash table and unique-key fast path are reasonable future experiments.
- Batch execution reduces iterator overhead and gives tighter loops but does not imply hardware SIMD; compiler vectorization depends on the compiled loop.
- The scan stores all three fact columns but only reads amount. The row baseline temporarily constructs an additional layout; process peak RSS therefore includes both layouts and must not be interpreted as query-only overhead.
- DuckDB is a mature database with an optimized planner, compressed vectors and native kernels. StrataDB is a specialized fixed-plan engine. A timing comparison is informative, not a general performance ranking.

## Correctness and validation

The C++ tests exercise non-divisible batch lengths, empty selections, projection order, duplicate and unmatched join keys, empty relations, malformed row widths, overflow, CSV and differential comparison against a nested-loop implementation. The benchmark independently compares every result against DuckDB, including every group count and sum. Repeated tests cover several batch sizes and selectivities. No correctness claim is made for unsupported SQL semantics.

## Future roadmap

1. Add nullable columns with validity bitmaps and typed vector kernels.
2. Implement a general operator interface with composable iterator/volcano plans and a small SQL grammar.
3. Replace hash structures with open addressing; compare compact and generic layouts.
4. Add selection-aware SIMD and optional parallel scans, with measured scaling.
5. Implement Parquet/Arrow import, spilling and a cost-aware optimizer.
