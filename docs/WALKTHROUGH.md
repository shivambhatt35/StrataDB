# From SQL to physical execution: hands-on walkthrough

This chapter walks one real fixture through each data structure, using the same executable as the benchmark. No external dataset or database installation is needed for the core example.

## 1. Execute the checked-in example

```bash
make verify
make demo
./build/stratadb --query join --threshold 100 --batch 2 --explain
```

The optional `python3 scripts/demo.py --duckdb` independently checks the fixture using DuckDB. Exact outputs are captured in [observed_results.json](../examples/observed_results.json).

## 2. Input schema

The fact table is six transactions; the dimension table deliberately contains a duplicate key (customer 1) and lacks customer 9. All fields are signed 64-bit integers.

| transaction key | amount | day |
|---:|---:|---:|
| 1 | 100 | 0 |
| 1 | 300 | 1 |
| 2 | 500 | 2 |
| 9 | 700 | 3 |
| 3 | 250 | 4 |
| 2 | 50 | 5 |

| customer key | region |
|---:|---:|
| 1 | 10 |
| 1 | 11 |
| 2 | 10 |
| 3 | 20 |

The column layout stores each attribute in one vector instead of interleaving the values of different attributes. A batch is a row range plus optional selection indices, not a copied table.

```mermaid
flowchart LR
    subgraph Row layout
      R0["1 | 100 | 0"] --> R1["1 | 300 | 1"] --> R2["2 | 500 | 2"]
    end
    subgraph Column layout
      K["key: 1, 1, 2"]
      A["amount: 100, 300, 500"]
      D["day: 0, 1, 2"]
    end
    A --> S["Scan amount without reading key/day"]
```

## 3. Explain the physical query plan

```text
StrataDB physical plan (join)
HashAggregate[region; SUM(amount), COUNT(*)]
  HashInnerJoin[customer_id; build=customers, probe=transactions]
    BuildHashIndex[customer_id -> region(s)]
      ColumnScan[customers]
    SelectionFilter[amount > 100]
      BatchScan[transactions; batch=2]
```

`--explain` is a static physical-plan description, not a SQL optimizer. It prints before data loading and makes the two fixed query paths visible.

## 4. Build, filter, probe, aggregate

```mermaid
sequenceDiagram
    participant C as CLI
    participant D as Dimension index
    participant F as Fact batches
    participant H as Hash probe
    participant G as Group state
    C->>D: Build key -> all matching regions
    C->>F: Scan batches of 2 rows
    F->>F: Filter amount > 100
    F->>H: Selected row offsets
    H->>D: Look up customer id
    D-->>H: Matching region list (possibly empty)
    H->>G: Add amount; increment count per match
    G-->>C: Sort group keys; emit result
```

The dimension hash index is logically `{1: [10, 11], 2: [10], 3: [20]}`. Strictly greater than 100 excludes the first and last fact rows. The qualifying orphan (key 9, amount 700) contributes to a scan aggregate but not to an inner join. Key 1 contributes once to each matching region.

| Region | SUM(amount) | COUNT(*) |
|---:|---:|---:|
| 10 | 800 | 2 |
| 11 | 300 | 1 |
| 20 | 250 | 1 |

The scan result is `[1750, 4]`; grouped join output is `[[10,800,2],[11,300,1],[20,250,1]]`. These are verified by the executable demo, not fabricated example timings.

## 5. Why correctness comes before timing

A fast join that drops duplicate keys or counts unmatched facts would give incorrect results. The fixture demonstrates the two semantic edge cases explicitly, while the C++ suite checks overflow, empty batches, and different batch sizes. The Python benchmark compares the complete result to DuckDB, not a hash or a sample.

## 6. Extend the engine

Start with [the public header](../include/stratadb/engine.hpp), then read [implementation](../src/engine.cpp). A useful next contribution is a flat hash table: implement it as a separate index abstraction, test repeated and unmatched keys, run the same fixture and benchmark, and document the correctness plus performance impact.
