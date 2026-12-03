# Limit order book and matching engine

A single-threaded C++20 matcher for one instrument. Prices and quantities are positive integer ticks and units. Orders trade at the resting order's price, using best price and then FIFO within a price level.

| Instruction | Behaviour |
| --- | --- |
| Limit | Crosses eligible prices and rests any remainder. |
| Market | Crosses available prices and expires any remainder. |
| IOC | Crosses to its limit and expires any remainder. |
| FOK | Preflights eligible liquidity and rejects without a fill if the entire order cannot execute. |
| Post-only | Rests unless it would cross, in which case it rejects. |

Cancel removes the remaining quantity. A same-price reduction preserves priority; a price change or size increase re-enters at fresh priority. Accepted IDs remain reserved for the life of the book. Instruction and capacity rejections leave new IDs reusable.

## Run

Use a C++20 compiler and CMake 3.20+.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
./build/replay < example.txt
./build/compare
```

Visual Studio places binaries in `build/Release`. In PowerShell, use `Get-Content example.txt | .\build\Release\replay.exe`.

The example executes two FIFO fills at 101 and prints the final depth and spread. The CLI also accepts `ioc`, `fok` and `post` with the same arguments as `limit`. Trade rows contain maker ID, taker ID, price and quantity. Result codes are 0 success, 1 invalid, 2 duplicate, 3 missing or closed, 4 insufficient liquidity, 5 post-only would cross, and 6 capacity exceeded. `replay --sequenced` expects each command to start with a consecutive sequence number beginning at 1.

## Implementation and recovery

Price-ordered maps own FIFO lists. A hash index keeps stable locators for active orders and terminal status for retired IDs. Passive insertion is O(log L) with L occupied levels, cancellation is expected amortized O(1), and crossing is expected amortized O(F) for F fills plus insertion for a resting remainder. Best prices are O(1), depth is O(L), and FOK or configured trade-limit preflight may scan eligible liquidity before matching.

Optional limits bound historical IDs, live orders, price levels and trades per command. Resting-capacity checks are conservative. The limits count records and do not bound allocator bytes. An interrupted mutation makes the instance unusable; recovery requires a fresh book and the caller's trusted command stream. Sequence validation does not provide journalling, snapshot restore or a checksum.

The test suite covers 40,000 commands against a flat-vector reference, replay and injected allocation failures. This is a synthetic matching model without a named exchange's auction, risk, fee or self-trade rules.

## Performance

In rotating matched runs on a Ryzen 9 7900X with GCC 16.2 Release, median default throughput was 9.04M versus 8.97M events/s at 128 initial orders and 8.96M versus 8.76M at 16,384, original versus current code. The additional checks have a measurable cost in this workload. [Method, trade-offs and raw data](BENCHMARKS.md)
