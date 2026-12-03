#ifdef BASELINE_HEADER
#include BASELINE_HEADER
#else
#include "book.hpp"
#endif
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <random>
#include <new>
#include <string_view>

#ifdef MEASURE_ALLOCATIONS
namespace {
bool counting;
std::size_t allocations;
std::size_t allocated_bytes;
}
void* operator new(std::size_t size) {
    if (void* pointer = std::malloc(size ? size : 1)) {
        if (counting) { ++allocations; allocated_bytes += size; }
        return pointer;
    }
    throw std::bad_alloc{};
}
void operator delete(void* pointer) noexcept { std::free(pointer); }
void operator delete(void* pointer, std::size_t) noexcept { std::free(pointer); }
#endif

using namespace lob;
using Clock = std::chrono::steady_clock;
struct Command {
    Side side;
    Number id, price, quantity;
    bool cancel;
};

bool apply(Book& book, const Command& command, std::size_t& trades) {
    if (command.cancel) return book.cancel(command.id) == Error::none;
    auto result = book.submit(command.id, command.side,
                              command.price ? std::optional{command.price} : std::nullopt,
                              command.quantity);
    trades += result.trades.size();
    return result.error == Error::none;
}

std::vector<Command> generate(std::size_t count, int depth, unsigned seed) {
    std::mt19937 rng(seed);
    std::vector<Command> commands;
    std::vector<Number> candidates;
    Book oracle;
    std::size_t trades = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const Number id = static_cast<Number>(i + 1);
        const bool seeded = i < static_cast<std::size_t>(depth);
        const auto side = rng() % 2 ? Side::buy : Side::sell;
        const auto roll = rng() % 100;
        if (!seeded && roll < 25 && !candidates.empty()) {
            const auto selected = rng() % candidates.size();
            const auto target = candidates[selected];
            candidates[selected] = candidates.back();
            candidates.pop_back();
            if (oracle.state(target) == State::open) {
                commands.push_back({side, target, 0, 0, true});
                if (!apply(oracle, commands.back(), trades)) std::abort();
                continue;
            }
        }
        const auto offset = static_cast<Number>(rng() % 256);
        const Number price = !seeded && roll >= 85 ? 0 :
                             side == Side::buy ? 1000 - offset : 1001 + offset;
        commands.push_back({side, id, price, 1 + static_cast<Number>(rng() % 20), false});
        if (!apply(oracle, commands.back(), trades)) std::abort();
        if (price) candidates.push_back(id);
    }
    return commands;
}

void run(const std::vector<Command>& commands, int depth, unsigned seed, int trial, bool batches,
         bool reserve) {
    Book book;
#ifndef BASELINE_HEADER
    if (reserve) book.reserve_ids(commands.size());
#else
    (void)reserve;
#endif
    std::size_t trades = 0, cancelled = 0, markets = 0;
    for (int i = 0; i < depth; ++i)
        if (!apply(book, commands[static_cast<std::size_t>(i)], trades)) std::abort();
    const std::size_t batch = 32;
    std::vector<long long> timings;
    timings.reserve(commands.size() / batch + 1);
#ifdef MEASURE_ALLOCATIONS
    allocations = allocated_bytes = 0;
    counting = true;
#endif
    const auto start = Clock::now();
    for (std::size_t i = depth; i < commands.size();) {
        const auto end = batches ? std::min(i + batch, commands.size()) : commands.size();
        auto t = batches ? Clock::now() : start;
        while (i < end) {
            if (!apply(book, commands[i], trades)) std::abort();
            ++i;
        }
        if (batches) timings.push_back(
            std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - t).count());
    }
#ifdef MEASURE_ALLOCATIONS
    counting = false;
    std::cout << depth << ',' << seed << ',' << trial << ',' << reserve
              << ',' << allocations << ',' << allocated_bytes << '\n';
    return;
#endif
    const double seconds = std::chrono::duration<double>(Clock::now() - start).count();
    for (std::size_t i = depth; i < commands.size(); ++i) {
        const auto& c = commands[i];
        cancelled += c.cancel;
        markets += !c.cancel && c.price == 0;
    }
    const auto levels = book.depth();
    std::size_t resting = 0;
    for (const auto& level : levels) resting += level.orders;
    std::cout << depth << ',' << seed << ',' << trial << ',' << (reserve ? "reserved" : "default")
              << ',' << (batches ? "batch32" : "throughput") << ',' << commands.size() - depth
              << ',' << cancelled << ',' << markets << ',' << trades << ',' << resting << ',' << levels.size()
              << ',' << static_cast<long long>((commands.size() - depth) / seconds)
              << ',' << static_cast<long long>(trades / seconds);
    if (batches) {
        std::sort(timings.begin(), timings.end());
        for (std::size_t p : {500, 950, 990, 999})
            std::cout << ',' << timings[(p * timings.size() + 999) / 1000 - 1];
    }
    std::cout << '\n';
}

int main(int argc, char** argv) {
    const bool reserve = argc == 2 && std::string_view(argv[1]) == "--reserve";
    std::vector<long long> clock;
    for (int i = 0; i < 10000; ++i) {
        auto t = Clock::now();
        clock.push_back(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - t).count());
    }
    std::sort(clock.begin(), clock.end());
    auto nonzero = std::upper_bound(clock.begin(), clock.end(), 0);
    std::cerr << "clock median " << clock[clock.size() / 2] << " ns; min nonzero "
              << (nonzero == clock.end() ? 0 : *nonzero) << " ns\n";
#ifdef MEASURE_ALLOCATIONS
    std::cout << "initial_orders,seed,trial,reserved,allocations,allocated_bytes\n";
#else
    std::cout << "initial_orders,seed,trial,id_index,mode,events,cancels,markets,trades,resting,levels,events_per_s,trades_per_s,p50_batch_ns,p95_batch_ns,p99_batch_ns,p999_batch_ns\n";
#endif
    for (int depth : {128, 16384}) {
        for (unsigned seed : {17, 42, 98}) {
            auto commands = generate(static_cast<std::size_t>(depth) + 100000, depth, seed);
            for (int trial = 1; trial <= 3; ++trial) {
                run(commands, depth, seed, trial, false, reserve);
#ifndef MEASURE_ALLOCATIONS
                run(commands, depth, seed, trial, true, reserve);
#endif
            }
        }
    }
}
