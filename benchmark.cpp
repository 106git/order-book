#include "book.hpp"
#include <array>
#include <chrono>
#include <iomanip>
#include <iostream>
#include <random>
#include <string_view>

using namespace lob;
using Clock = std::chrono::steady_clock;
enum Kind { insert, cancel, match };
struct Event { Kind kind; Number id, price; };
constexpr std::array names{"insert", "cancel", "match"};

std::vector<Event> workload(std::string_view scenario, Number depth, unsigned seed, int count) {
    std::mt19937 rng(seed);
    std::vector<Event> result;
    Number id = depth + 1, queued = depth;
    // Seeded orders use distinct ascending ask prices, so markets consume the oldest.
    for (int i = 0; i < count; ++i) {
        unsigned roll = rng() % 100;
        unsigned removes = scenario == "passive" ? 5 : scenario == "cancel-heavy" ? 47
                         : scenario == "aggressive" ? 48 : 45;
        if (scenario == "burst") removes = i % 128 < 64 ? 0 : 85;
        if (queued && roll < removes) {
            bool cancel_order = scenario == "cancel-heavy" || (scenario == "mixed" && rng() % 2);
            if (cancel_order) result.push_back({cancel, 0, 0});
            else { result.push_back({match, id++, 0}); }
            // Market event IDs are not resting IDs. Resolve removals after generation below.
            --queued;
        } else {
            result.push_back({insert, id, 100 + id});
            ++id;
            ++queued;
        }
    }
    std::vector<Number> resting;
    for (Number start = 1; start <= depth; ++start) resting.push_back(start);
    std::size_t front = 0;
    for (auto& event : result) {
        if (event.kind == insert) resting.push_back(event.id);
        else {
            if (event.kind == cancel) event.id = resting[front];
            ++front;
        }
    }
    return result;
}

void run(std::string_view scenario, Number depth, unsigned seed, int count, int trial) {
    Book book;
    for (Number id = 1; id <= depth; ++id) book.submit(id, Side::sell, 100 + id, 1);
    const auto events = workload(scenario, depth, seed, count);
    std::array<std::vector<long long>, 3> latencies;
    for (auto& values : latencies) values.reserve(events.size());
    const auto start = Clock::now();
    std::size_t fills = 0;
    for (const auto& event : events) {
        const auto t = Clock::now();
        if (event.kind == insert) {
            if (book.submit(event.id, Side::sell, event.price, 1).error != Error::none) std::abort();
        } else if (event.kind == cancel) {
            if (book.cancel(event.id) != Error::none) std::abort();
        } else {
            auto result = book.submit(event.id, Side::buy, std::nullopt, 1);
            if (result.remaining || result.trades.size() != 1) std::abort();
            fills += result.trades.size();
        }
        const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - t).count();
        latencies[event.kind].push_back(ns);
    }
    const double seconds = std::chrono::duration<double>(Clock::now() - start).count();
    if (trial < 0) return;
    for (std::size_t i = 0; i < latencies.size(); ++i) {
        auto& values = latencies[i];
        if (values.empty()) continue;
        std::sort(values.begin(), values.end());
        auto pct = [&](std::size_t p) { return values[(p * values.size() + 99) / 100 - 1]; };
        std::cout << scenario << ',' << depth << ',' << trial << ',' << names[i] << ',' << values.size()
                  << ',' << std::fixed << std::setprecision(0) << count / seconds << ',' << fills / seconds
                  << ',' << pct(50) << ',' << pct(95) << ',' << pct(99) << '\n';
    }
}

int main() {
    std::cout << "scenario,initial_depth,trial,operation,samples,events_per_s,trades_per_s,p50_ns,p95_ns,p99_ns\n";
    for (std::string_view scenario : {"passive", "cancel-heavy", "aggressive", "mixed", "burst"}) {
        for (Number depth : {128, 16384}) {
            run(scenario, depth, 42, 10000, -1);
            for (int trial = 1; trial <= 3; ++trial) run(scenario, depth, 42, 100000, trial);
        }
    }
}
