# Limit order book and matching engine

A single-threaded C++20 matcher for one instrument, with integer ticks and quantities. The book accepts limit and market orders, matches best price first and oldest resting order first within each price, and executes at the resting price. Unfilled limit quantity rests. Unfilled market quantity expires. Filled, cancelled and expired IDs stay reserved for the life of the book.

Cancel removes the full remainder. A same-price quantity reduction keeps queue position. A price change or quantity increase takes fresh priority and can match immediately. Modification sets the remaining quantity, and zero is rejected. Positive signed 64-bit IDs, prices and quantities are required. A limit order or modification is conservatively rejected when its full remainder would overflow the destination level total, even if matching might otherwise reduce it.

## Run

Requires a C++20 compiler and CMake 3.20 or later.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
./build/replay < example.txt
./build/benchmark > measurements.csv
```

With Visual Studio use `build/Release/replay.exe` and `build/Release/benchmark.exe`. In PowerShell use `Get-Content example.txt | .\build\Release\replay.exe`.

The example posts two asks at 101, then a buy market order fills 6 from the first ask and 2 from the second. `show` prints depth in price priority and the spread if both sides exist. Replay consumes commands in file order and emits deterministic trade and result rows. Trade columns are maker ID, taker ID, ticks and quantity. Result columns are error code (0 success, 1 invalid, 2 duplicate, 3 missing or closed) and unfilled quantity. Depth columns are side, ticks, quantity and order count.

## Implementation

Each side is a price-ordered `std::map`. Each level owns its FIFO nodes in a `std::list`. An ID hash index holds stable level and order iterators for live orders and keeps the terminal status for historical IDs. The book owns the nodes and cannot be copied. Level totals update with each fill or edit.

| Operation | Complexity |
| --- | --- |
| Passive insertion | O(log L) for the price level, plus amortized expected O(1) ID insertion |
| Cancel | Expected O(1) ID lookup and amortized O(1) iterator removal, including an emptied level |
| Match | Expected amortized O(F) for F fills, plus O(log L) if the remainder rests |
| Best bid/offer and spread | O(1) |
| Full depth | O(L) time and output space |

L is the number of occupied price levels. Hash lookup can degrade to linear time. History grows with total accepted IDs. List nodes trade allocation and cache locality for direct cancellation and stable iterators.

## Measurements

One local CMake Release run used an AMD Ryzen 9 7900X, Windows NT 10.0.26300, GCC 16.2.0 and `-O3 -DNDEBUG`. Each scenario starts with 128 or 16,384 distinct asks and uses seed 42, an unreported 10,000-event warm-up and three fresh 100,000-event trials. An event is a limit submission, cancellation or market submission. Market submissions fill one resting order in this workload. Generation and seeding are outside the timed loop. The throughput timer includes per-operation timing and latency recording. Latencies include the engine call and result checks. The burst workload changes arrival mix in blocks, with no network pacing.

Trial 2 at starting depth 16,384 is shown below. The full results include both depths and all trials. [Raw CSV](measurements.csv)

| Scenario | Events/s | Trades/s | Operation | p50 / p95 / p99 |
| --- | ---: | ---: | --- | --- |
| Passive | 5,634,819 | 276,219 | Insert | 100 / 200 / 200 ns |
| Frequent cancel | 8,739,043 | 0 | Cancel | 0 / 100 / 100 ns |
| Aggressive | 6,918,404 | 3,316,475 | Match | 100 / 100 / 200 ns |
| Mixed | 7,033,140 | 1,591,740 | Match | 100 / 200 / 200 ns |
| Burst | 6,246,486 | 2,647,074 | Match | 100 / 200 / 300 ns |

Samples cluster at 100 ns increments. Zero means below the observed timer granularity. These are local processing measurements. Memory usage was not measured reliably.

## Tests and scope

The tests compare 40,000 commands across 16 fixed seeds with a flat-vector reference that searches every resting order for each fill. Both engines are checked after every command for trade and depth agreement, and the same command sequence is also applied to a second book. Boundary cases exercise overflowing levels, terminal IDs and priority changes. CTest checks the CLI output against the worked example.

This is a newly written standalone demonstration using synthetic orders. It does not model a named exchange, account risk, fees, auctions, hidden orders, self-trade prevention, network transport or persistence. A process restart requires replaying the command stream. If memory allocation fails during a command, discard the in-memory instance and replay from a trusted stream. Commands are not strongly exception-safe against allocation failure.

## Specialist checks

`ioc ID SIDE PRICE QUANTITY` crosses to the limit and expires the remainder. `fok` rejects with code 4 unless all quantity can be matched before mutation. `post` rejects with code 5 if it would cross. Rejections leave IDs reusable. Use `replay --sequenced` with a positive consecutive sequence number before each command. It rejects gaps and duplicate sequence numbers. Sequence validation does not provide on-disk durability or detect every possible input corruption.

`Book(Limits{...})` can bound historical IDs, outstanding orders, occupied levels and trades per command. Code 6 indicates a capacity rejection. Resting-capacity checks are conservative and run before fills. The limits constrain records, not allocator bytes. Unexpected exceptions during submit or modification make the book inaccessible until the caller constructs a new instance and replays. Controlled allocation failures exercise both a failed ID insertion and interrupted matching mutations. The implementation does not promise command rollback on allocation failure.

`compare` separates an elapsed-time throughput pass from 32-command batch timing. It compares three seeds and three trials at 128 and 16,384 starting orders. `compare --reserve` reserves the projected ID count before measurement. The benchmark emits batch duration quantiles. They describe groups of commands and cannot be interpreted as individual p99.9 latency. Use the original revision's header via `BASELINE_HEADER` for the control build. Define `MEASURE_ALLOCATIONS` for a separate pass counting requested bytes and allocations in the processing loop. It excludes reservation and pre-seeding and is not a live heap or resident-memory measure.
