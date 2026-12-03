# Matched order-book benchmark

Baseline `2620b6ce01156e1d0c23dc2fd0100a7fe77f0c53`; current implementation `6646370339a71858393e18bb653b377ee16aa1c9`. Runs used Windows on an AMD Ryzen 9 7900X, MSYS2 GCC 16.2, C++20 and `-O3 -DNDEBUG`. The current default path was measured without optional ID reservation or finite capacity limits. Both sides used the same generated commands and produced matching workload and outcome counts.

## Repeat it

Use a shell with Git and GCC. From a clone containing both revisions:

```sh
mkdir -p build-compare
git show 2620b6ce01156e1d0c23dc2fd0100a7fe77f0c53:book.hpp > build-compare/original.hpp
g++ -std=c++20 -O3 -DNDEBUG '-DBASELINE_HEADER="build-compare/original.hpp"' compare.cpp -o build-compare/original
g++ -std=c++20 -O3 -DNDEBUG compare.cpp -o build-compare/current
./build-compare/original > build-compare/original.csv
./build-compare/current > build-compare/current.csv
```

Rotate the order of the two binaries across repetitions. For separate allocation runs, add `-DMEASURE_ALLOCATIONS` to each compile. Use `--reserve` with the current binary to evaluate ID reservation separately.

Each timed trial runs 100,000 events after untimed seeding with 128 or 16,384 initial orders. Seeds are 17, 42 and 98. Three trials per seed and three rotating rounds give 27 trial pairs at each depth. The mix includes two-sided prices, varied quantities, arbitrary live cancellations and market orders crossing multiple fills. Throughput uses an outer timer. A separate pass records 32-command batch durations. Initial seeding and workload generation are excluded.

| Initial orders | Version | Median events/s | Min–max events/s | Median trades/s | p50 / p95 / p99 / p99.9 batch duration (µs) |
| ---: | --- | ---: | ---: | ---: | --- |
| 128 | Original | 9,035,709 | 7,367,622–9,455,102 | 2,589,111 | 2.8 / 4.2 / 21.5 / 36.4 |
| 128 | Current | 8,973,036 | 8,519,629–9,216,844 | 2,577,489 | 2.8 / 4.3 / 21.0 / 36.6 |
| 16,384 | Original | 8,961,296 | 8,685,456–9,143,860 | 2,567,533 | 2.8 / 4.2 / 21.3 / 30.5 |
| 16,384 | Current | 8,761,554 | 6,355,945–9,046,417 | 2,498,269 | 2.8 / 4.2 / 21.7 / 32.1 |

Percentiles are medians of trial percentiles. The observed minimum nonzero clock sample was 100 ns. Batch percentiles cannot be converted to individual order latency. Windows scheduling and cache state were not controlled. These runs measure in-process work without a network, persistence or venue.

| Initial orders | Original median allocations / bytes | Current median allocations / bytes |
| ---: | ---: | ---: |
| 128 | 186,726 / 9,127,320 | 186,726 / 9,127,320 |
| 16,384 | 179,093 / 9,786,512 | 179,093 / 9,786,512 |

The allocation build counts ordinary allocation requests during processing, excluding book seeding and reservation. It does not measure resident or live heap size. Final-revision RSS, individual-operation tails and hardware counters were not measured. The default-path median was lower at both depths. Opt-in reservation changes where hash allocation occurs; this comparison does not credit it as a default gain.

[Raw timing](bench-comparison.csv) · [Raw allocations](bench-allocations.csv) · [Earlier, separately timed workloads](measurements.csv)
