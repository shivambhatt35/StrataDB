<div align="center">

# StrataDB

**A C++17 columnar query execution engine, built to explore database internals**

[![C++17](https://img.shields.io/badge/C%2B%2B-17-00599C?style=flat-square)](https://en.cppreference.com/w/cpp)
[![DuckDB](https://img.shields.io/badge/Reference-DuckDB%201.4.3-FFD700?style=flat-square)](https://duckdb.org/)
[![Build and correctness](https://github.com/shivambhatt35/StrataDB/actions/workflows/ci.yml/badge.svg)](https://github.com/shivambhatt35/StrataDB/actions/workflows/ci.yml)
[![Benchmark](https://img.shields.io/badge/Tested%20scale-50M%20rows-2563eb?style=flat-square)](benchmarks/results.json)

**Columnar storage · Batched execution · Hash joins · Grouped aggregation · Differential testing**

[Architecture](#architecture) · [Quick start](#quick-start) · [Live demo](#a-runnable-csv-example) · [Benchmarks](#measured-benchmarks) · [Design notes](docs/DESIGN.md)

</div>

---

## Overview

StrataDB is a learning-oriented, in-memory analytical execution engine implemented directly in C++17, without delegating execution to an external database. It investigates how physical data layout, filtering, hash builds and probes, and fused aggregation affect performance. DuckDB is used independently to verify results and provide a meaningful reference for equivalent SQL workloads.

Unlike a production DBMS, StrataDB deliberately focuses on two executable fixed physical plans. This keeps the implementation small enough to understand, inspect, profile, and extend.

### Project at a glance

| 50M tested transactions | 1.2 GB logical fact payload | Exact DuckDB result equality |
|---|---|---|
| 28.1× hash vs. nested-loop join (10K × 1K) | 2.02× column vs. row scan (10M) | Four fixed physical-plan modes |

Performance figures refer to the recorded single-thread workloads below. They are not claims of production database superiority.

### What is implemented?

| Feature | Status | Implementation |
|---|---|---|
| Column-oriented storage | Implemented | Named, contiguous int64 columns |
| Table scans | Implemented | Non-owning batch ranges (default 2,048 rows) |
| Predicate filtering | Implemented | Selection vectors and fused scan predicate |
| Projection | Implemented | Non-owning column references by name |
| Hash inner join | Implemented | Build/probe, duplicate keys, unmatched keys |
| Hash aggregation | Implemented | Grouped SUM and COUNT, checked int64 arithmetic |
| Row-store baseline | Implemented | Array of structures scan |
| Nested-loop baseline | Implemented | Reference join and group algorithm |
| CSV import | Implemented | Simple numeric CSV, strict integer parsing |
| Benchmarking | Implemented | Single-thread DuckDB differential testing, raw timings, RSS |
| SQL parser / optimizer / transactions | Not implemented | Future work |

## Architecture

![StrataDB physical architecture](docs/architecture.svg)

The key design choice is **structure of arrays (SoA)** for storage. Each int64 column has contiguous memory. A sequential scan of a numeric measure accesses only that array rather than loading unrelated fields.

The join pipeline builds a key-to-payload index on the dimension table, filters fact-table batches, probes the index, and accumulates grouped aggregates without materializing an intermediate join table. The index retains all duplicate-key payloads.

| Layer | Files | Responsibilities |
|---|---|---|
| Data | [engine.hpp](include/stratadb/engine.hpp), [engine.cpp](src/engine.cpp) | Table, numeric CSV, deterministic input |
| Execution | [engine.cpp](src/engine.cpp) | Scan, filter, projection, hash index, group aggregation |
| CLI | [main.cpp](src/main.cpp) | Physical plan choice, configuration, JSON results |
| Verification | [test_engine.cpp](tests/test_engine.cpp) | Edge cases, nested-loop oracle, differential checks |
| Experiments | [run.py](benchmarks/run.py) | Isolated processes, DuckDB SQL, metrics |
| Design | [DESIGN.md](docs/DESIGN.md) | Complexity, architecture, semantics, trade-offs |

### Physical join plan

```mermaid
flowchart TD
    F["Transactions: customer_id, amount, day"] --> S["Batch scan"]
    S --> P["Filter: amount > threshold"]
    D["Customers: customer_id, region"] --> B["Build hash index"]
    P --> H["Probe hash index"]
    B --> H
    H --> A["Group region: SUM + COUNT"]
    A --> O["Ordered JSON results"]
    O --> V["Exact comparison"]
    R["DuckDB reference SQL"] --> V
```

## Quick start

Requires a C++17 compiler and Make (or CMake 3.16+). The C++ engine itself has no Python dependency; Python 3.10+ is required for the demo, CLI tests, and benchmark harness. DuckDB is required only for independent reference comparisons.

```bash
git clone https://github.com/shivambhatt35/StrataDB.git
cd StrataDB
make -j4 verify
./build/stratadb --rows 1000000 --customers 10000 --query join --repeats 5
```

Alternative build:

```bash
cmake -S . -B build-cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build-cmake --parallel
ctest --test-dir build-cmake --output-on-failure
```

### A runnable CSV example

Try the complete checked-in example first; it runs without DuckDB.

```bash
make demo
./build/stratadb --query join --threshold 100 --batch 2 --explain
```

The first command executes and verifies all four plans on six transactions and four dimension rows. The sample includes a duplicate customer key and an unmatched transaction deliberately.

| Physical plan | Actual result |
|---|---|
| Column scan / row scan | total = 1,750; count = 4 |
| Hash join / nested-loop join | (10, 800, 2), (11, 300, 1), (20, 250, 1) |

Each group tuple means (region, sum, count). The unmatched transaction contributes to the scan but not the inner join. The duplicate dimension key contributes to two groups, exactly as SQL specifies.

```text
HashAggregate[region; SUM(amount), COUNT(*)]
  HashInnerJoin[customer_id; build=customers, probe=transactions]
    BuildHashIndex[customer_id -> region(s)]
      ColumnScan[customers]
    SelectionFilter[amount > 100]
      BatchScan[transactions; batch=2]
```

Run the independent oracle after installing the pinned dependency:

```bash
python3 -m pip install -r requirements.txt
python3 scripts/demo.py --duckdb
```

See [the concrete data and physical-operator walkthrough](docs/WALKTHROUGH.md), [sample SQL](examples/queries.sql), and [captured outputs](examples/observed_results.json).

### Example workload

```sql
SELECT c.region, SUM(t.amount), COUNT(*)
FROM transactions t
JOIN customers c ON t.customer_id = c.customer_id
WHERE t.amount > 5000
GROUP BY c.region
ORDER BY c.region;
```

StrataDB does not parse this SQL string: the corresponding physical plan is selected with `--query join`. The Python reference executes SQL in DuckDB.

```bash
# Fused selective scan
./build/stratadb --rows 1000000 --query scan --threshold 5000

# Row-oriented baseline, same result
./build/stratadb --rows 1000000 --query row_scan --threshold 5000

# Join algorithm baseline (limited candidate pairs)
./build/stratadb --rows 10000 --customers 1000 --query nested

# Tunable batch size
./build/stratadb --rows 10000000 --query join --batch 8192
```

To use your own numeric data, pass `--fact-csv PATH --dim-csv PATH` with headers `customer_id,amount,day` and `customer_id,region`. Columns must contain non-null integers; quoted or escaped CSV fields are not supported.

## Measured benchmarks

**All tested query outputs matched DuckDB exactly**, including every SUM and COUNT for each group. The checked-in run used 100K, 1M, 10M and 50M fact rows, with 10K dimension rows. At 50M rows, the fact's three int64 columns represent 1.2 GB of uncompressed logical payload (before allocation overhead).

![Benchmarks: median wall time](docs/benchmarks.svg)

### Single-thread median execution time

| Fact rows | StrataDB scan | DuckDB scan | StrataDB join | DuckDB join |
|---:|---:|---:|---:|---:|
| 100,000 | 0.057 ms | 2.271 ms | 2.766 ms | 3.214 ms |
| 1,000,000 | 0.906 ms | 3.937 ms | 11.138 ms | 14.355 ms |
| 10,000,000 | 6.880 ms | 25.485 ms | 118.680 ms | 74.605 ms |
| 50,000,000 | 42.100 ms | 141.081 ms | 638.929 ms | 423.234 ms |

### Fresh verification run

The 50M measurements above are the archived original benchmark. After the CLI and demo improvements, a separate five-repeat run independently verified 100K and 1M rows against DuckDB. The execution operators are unchanged.

| Fact rows | StrataDB scan | DuckDB scan | StrataDB join | DuckDB join |
|---:|---:|---:|---:|---:|
| 100,000 | 0.057 ms | 1.420 ms | 4.769 ms | 3.360 ms |
| 1,000,000 | 1.357 ms | 3.695 ms | 13.595 ms | 17.149 ms |

Raw data: [verification_run.json](benchmarks/verification_run.json) and [verification_run.csv](benchmarks/verification_run.csv). Absolute timings vary substantially by run; exact result equality is the invariant.

### Internal algorithm comparisons

| Experiment | Scale | Baseline median | StrataDB optimized median | Observed speedup |
|---|---:|---:|---:|---:|
| Row-oriented vs. column-oriented scan | 10M fact rows | 13.909 ms | 6.880 ms | 2.02× |
| Row-oriented vs. column-oriented scan | 50M fact rows | 62.023 ms | 42.100 ms | 1.47× |
| Nested-loop vs. hash join + group | 10K fact, 1K dimension | 3.922 ms | 0.140 ms | 28.1× |

### Batch-size sensitivity

A separate five-run sweep on 10M rows kept results identical across all batch sizes. Median join + group times were 111.387 ms (64), 108.384 ms (256), 105.245 ms (2,048), 143.520 ms (8,192), and 123.881 ms (32,768). The default 2,048 performed best in this one sweep; the shared host and variability mean repeated sweeps are needed before claiming an optimum. See [raw sweep results](benchmarks/batch_sweep.json).

Recreate a batch-size sweep without modifying the archived original:

```bash
python3 benchmarks/sweep.py --rows 10000000 --repeats 5 --output /tmp/batch_sweep.json
```

### Process peak RSS at 50M rows

| Query | StrataDB | DuckDB |
|---|---:|---:|
| Scan | 1,146 MiB | 1,595 MiB |
| Join | 1,147 MiB | 1,597 MiB |

**Interpretation:** the specialized scan reads only a contiguous numeric column using a fixed physical plan and does less work than a general SQL database at query startup. DuckDB is faster for the large join workload (about 1.51× at 50M rows), highlighting the relative efficiency of its mature execution internals. These are workload-specific observations, not a claim that StrataDB is a faster database overall. RSS includes setup and the Python runtime for DuckDB; it must not be interpreted as operator-only memory.

### Reproduce

```bash
python -m pip install -r requirements.txt
python3 benchmarks/run.py --rows 100000 1000000 10000000 50000000 --repeats 5 --output /tmp/stratadb-results.json
```

For a fast run, use `--rows 100000 1000000 --repeats 3`. The largest row baseline may require at least 3 GB of available RAM. The harness writes the specified JSON with individual timings, outputs, environment and configuration, plus a sibling CSV. The archived 50M run is [results.json](benchmarks/results.json) and [results.csv](benchmarks/results.csv); using a separate output path preserves it.

Methodology: GCC 14.2.0 release build (`-O3`), AMD EPYC 9V74 environment, DuckDB 1.4.3, one execution thread, one excluded warm-up and five timed repetitions per case. Tables are generated outside the timer; the hash build and final result production are included; DuckDB SQL planning and Python result extraction are included. Separate processes isolate each run. The deterministic input formulas are documented in [DESIGN.md](docs/DESIGN.md). This is a shared virtual environment, not a dedicated benchmarking host.

## Correctness

```bash
make verify
g++ -Iinclude -std=c++17 -O1 -g -fsanitize=address,undefined \
  -fno-omit-frame-pointer tests/test_engine.cpp src/engine.cpp -o build/test_sanitized
./build/test_sanitized
```

- CLI integration tests cover invalid flags, explain without loading data, the CSV join fixture, and zero-row scans.
- Tests cover partial batches, filters with no matches, projection order, duplicate keys, unmatched keys, empty relations, invalid widths, overflow and CSV input.
- Differential checks compare hash aggregation and nested-loop results across batch sizes and selectivities.
- The independent DuckDB harness compares results exactly, not merely hash checksums.
- Address/undefined-behavior sanitizer tests passed locally with leak checking disabled because the sandbox disallows LeakSanitizer under tracing. Leak coverage is not claimed.

## Repository layout

```text
StrataDB/
├── include/stratadb/engine.hpp  # Public data/operator interface
├── src/
│   ├── engine.cpp               # Storage and query operators
│   └── main.cpp                 # CLI and timing
├── tests/                       # C++ correctness + Python CLI integration
├── examples/                    # CSV fixtures, equivalent SQL, observed output
├── scripts/demo.py              # Executable, self-checking demonstration
├── benchmarks/
│   ├── run.py                   # DuckDB oracle + metrics
│   ├── sweep.py                 # Reproducible batch-size sensitivity
│   ├── results.csv              # Summary of measured timings
│   ├── results.json             # Raw outputs and metadata
│   └── batch_sweep.json         # Configurable batch-size experiment
├── docs/
│   ├── architecture.svg         # Rendered architecture
│   ├── architecture.dot         # Editable diagram source
│   ├── benchmarks.svg          # Measured latency chart
│   ├── DESIGN.md                # Internals, complexity, trade-offs
│   ├── WALKTHROUGH.md           # End-to-end query trace
│   └── INTERVIEW.md             # Project walkthrough and exercises
├── CMakeLists.txt
├── Makefile
├── Dockerfile
└── requirements.txt
```

## Containerized reproduction

A Dockerfile is provided for consistent compiler and Python dependencies:

```bash
docker build -t stratadb:local .
docker run --rm stratadb:local
```

The container performs a release build and C++ tests, then runs a small reference benchmark. Benchmark times inside a container are not directly interchangeable with the archived host results.

## Engineering workflow

See [CONTRIBUTING.md](CONTRIBUTING.md) for the test and benchmark protocol. CI builds the C++ engine with CMake and Make, runs unit and integration tests, verifies the sample against DuckDB, and performs a small generated-data benchmark.

## Roadmap

- Typed columns and validity bitmaps for SQL NULL semantics.
- General physical operator composition and SQL parser.
- Flat/open-addressed hash tables, explicit SIMD kernels, parallel execution.
- Arrow/Parquet ingestion, disk spilling, optimizer statistics.

The focus of the current implementation is analytical execution, not storage durability or concurrency. See [engineering design](docs/DESIGN.md) for detailed limitations and [interview walkthrough](docs/INTERVIEW.md) for experiments that help develop independent familiarity with the code.

## Acknowledgements

DuckDB is an independent reference implementation, not part of StrataDB's execution engine. The project uses the standard C++ library and is a learning prototype. The initial implementation was developed with AI assistance; reproduce, study and extend the engine before presenting personal engineering contributions.
