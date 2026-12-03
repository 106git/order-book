#pragma once

#include <algorithm>
#include <cstdint>
#include <limits>
#include <iterator>
#include <stdexcept>
#include <list>
#include <map>
#include <optional>
#include <unordered_map>
#include <vector>

namespace lob {
using Number = std::int64_t;
enum class Side { buy, sell };
enum class State { open, filled, cancelled, expired };
enum class Error { none, invalid, duplicate, not_open, insufficient_liquidity, would_cross, capacity };
enum class Instruction { rest, immediate_or_cancel, fill_or_kill, post_only };

struct Trade {
    Number maker, taker, price, quantity;
    bool operator==(const Trade&) const = default;
};
struct Result {
    Error error = Error::none;
    Number remaining = 0;
    std::vector<Trade> trades;
    bool operator==(const Result&) const = default;
};
struct Depth {
    Side side;
    Number price, quantity;
    std::size_t orders;
    bool operator==(const Depth&) const = default;
};

struct Limits {
    std::size_t ids = std::numeric_limits<std::size_t>::max();
    std::size_t open_orders = std::numeric_limits<std::size_t>::max();
    std::size_t price_levels = std::numeric_limits<std::size_t>::max();
    std::size_t trades_per_command = std::numeric_limits<std::size_t>::max();
};

class Book {
    struct Order { Number id, quantity; };
    struct Level { Number total = 0; std::list<Order> fifo; };
    struct Priority {
        bool descending;
        bool operator()(Number a, Number b) const { return descending ? a > b : a < b; }
    };
    using Levels = std::map<Number, Level, Priority>;
    struct Entry {
        State state;
        Side side;
        Levels::iterator level{};
        std::list<Order>::iterator order{};
    };
    Levels bids_{Priority{true}}, asks_{Priority{false}};
    std::unordered_map<Number, Entry> ids_;
    Limits limits_;
    std::size_t open_orders_ = 0;
    bool failed_ = false;

    // An unexpected exception after mutation begins invalidates this instance.
    // Recovery replays the caller's trusted command stream into a fresh book.
    struct Mutation {
        bool& failed;
        bool completed = false;
        ~Mutation() { if (!completed) failed = true; }
    };

    void require_healthy() const {
        if (failed_) throw std::logic_error("book requires replay after an interrupted mutation");
    }


    Levels& levels(Side side) { return side == Side::buy ? bids_ : asks_; }

    bool room(Side side, Number price, Number quantity, Number replacing = 0) {
        auto& own = levels(side);
        auto level = own.find(price);
        return level == own.end() ||
            quantity <= std::numeric_limits<Number>::max() - (level->second.total - replacing);
    }

    void unlink(Entry& entry, State terminal) {
        auto& level = entry.level->second;
        level.total -= entry.order->quantity;
        level.fifo.erase(entry.order);
        --open_orders_;
        if (level.fifo.empty()) levels(entry.side).erase(entry.level);
        entry = Entry{terminal, entry.side};
    }

    const Levels& levels(Side side) const { return side == Side::buy ? bids_ : asks_; }

    bool eligible(Side side, Number price, std::optional<Number> limit) const {
        return !limit || (side == Side::buy ? price <= *limit : price >= *limit);
    }

    bool rest_capacity(Side side, Number price, const Entry* replacing = nullptr) const {
        if (!replacing && open_orders_ >= limits_.open_orders) return false;
        auto count = bids_.size() + asks_.size();
        if (count < limits_.price_levels || levels(side).contains(price)) return true;
        return replacing && replacing->level->second.fifo.size() == 1;
    }

    bool trade_capacity(Side side, std::optional<Number> price, Number quantity) const {
        if (limits_.trades_per_command == std::numeric_limits<std::size_t>::max()) return true;
        std::size_t trades = 0;
        for (const auto& [ticks, level] : levels(side == Side::buy ? Side::sell : Side::buy)) {
            if (!eligible(side, ticks, price)) break;
            for (const auto& maker : level.fifo) {
                if (trades++ == limits_.trades_per_command) return false;
                quantity -= std::min(quantity, maker.quantity);
                if (!quantity) return true;
            }
        }
        return true;
    }

    Result cross(Number id, Entry& entry, std::optional<Number> limit, Number quantity,
                 bool rest = true) {
        auto& opposite = levels(entry.side == Side::buy ? Side::sell : Side::buy);
        Result result{Error::none, quantity, {}};
        while (result.remaining && !opposite.empty()) {
            auto& [price, level] = *opposite.begin();
            if (!eligible(entry.side, price, limit)) break;
            auto& maker = level.fifo.front();
            const Number fill = std::min(maker.quantity, result.remaining);
            result.trades.push_back({maker.id, id, price, fill});
            result.remaining -= fill;
            maker.quantity -= fill;
            level.total -= fill;
            if (maker.quantity == 0) {
                auto maker_id = maker.id;
                unlink(ids_.at(maker_id), State::filled);
            }
        }
        if (!result.remaining) {
            entry.state = State::filled;
        } else if (!limit || !rest) {
            entry.state = State::expired;
        } else {
            auto& own = levels(entry.side);
            auto level = own.try_emplace(*limit).first;
            level->second.fifo.push_back({id, result.remaining});
            level->second.total += result.remaining;
            ++open_orders_;
            entry = Entry{State::open, entry.side, level, std::prev(level->second.fifo.end())};
        }
        return result;
    }

public:
    explicit Book(Limits limits = {}) : limits_(limits) {}
    Book(const Book&) = delete;
    Book& operator=(const Book&) = delete;

    void reserve_ids(std::size_t expected) {
        require_healthy();
        if (expected > limits_.ids) throw std::length_error("reservation exceeds ID limit");
        ids_.reserve(expected);
    }

    Result submit(Number id, Side side, std::optional<Number> price, Number quantity,
                  Instruction instruction = Instruction::rest) {
        require_healthy();
        if (id <= 0 || quantity <= 0 || (price && *price <= 0)
            || (!price && instruction == Instruction::post_only))
            return {Error::invalid, 0, {}};
        const bool can_rest = instruction == Instruction::rest || instruction == Instruction::post_only;
        if (price && can_rest && !room(side, *price, quantity)) return {Error::invalid, 0, {}};
        if (instruction != Instruction::rest && ids_.contains(id)) return {Error::duplicate, 0, {}};
        const auto& opposite = levels(side == Side::buy ? Side::sell : Side::buy);
        if (instruction == Instruction::post_only && !opposite.empty()
            && eligible(side, opposite.begin()->first, price))
            return {Error::would_cross, 0, {}};
        if (instruction == Instruction::fill_or_kill) {
            Number needed = quantity;
            for (const auto& [ticks, level] : opposite) {
                if (!eligible(side, ticks, price)) break;
                needed -= std::min(needed, level.total);
                if (needed == 0) break;
            }
            if (needed) return {Error::insufficient_liquidity, 0, {}};
        }
        if (ids_.size() >= limits_.ids)
            return {ids_.contains(id) ? Error::duplicate : Error::capacity, 0, {}};
        if (price && can_rest && !rest_capacity(side, *price)) return {Error::capacity, 0, {}};
        if (!trade_capacity(side, price, quantity)) return {Error::capacity, 0, {}};
        // Single-element insertion leaves the index unchanged if allocation fails.
        auto [entry, inserted] = ids_.try_emplace(id, Entry{State::expired, side});
        if (!inserted) return {Error::duplicate, 0, {}};
        Mutation mutation{failed_};
        auto result = cross(id, entry->second, price, quantity, can_rest);
        mutation.completed = true;
        return result;
    }

    Error cancel(Number id) {
        require_healthy();
        auto entry = ids_.find(id);
        if (entry == ids_.end() || entry->second.state != State::open) return Error::not_open;
        unlink(entry->second, State::cancelled);
        return Error::none;
    }

    Result modify(Number id, Number price, Number quantity) {
        require_healthy();
        auto found = ids_.find(id);
        if (found == ids_.end() || found->second.state != State::open) return {Error::not_open, 0, {}};
        auto& entry = found->second;
        auto& old = entry.order->quantity;
        const bool same_price = price == entry.level->first;
        if (price <= 0 || quantity <= 0 || !room(entry.side, price, quantity, same_price ? old : 0))
            return {Error::invalid, 0, {}};
        if (same_price && quantity <= old) {
            entry.level->second.total -= old - quantity;
            old = quantity;
            return {Error::none, quantity, {}};
        }
        if (!rest_capacity(entry.side, price, &entry) || !trade_capacity(entry.side, price, quantity))
            return {Error::capacity, 0, {}};
        Mutation mutation{failed_};
        unlink(entry, State::expired);
        auto result = cross(id, entry, price, quantity);
        mutation.completed = true;
        return result;
    }

    std::optional<State> state(Number id) const {
        require_healthy();
        auto entry = ids_.find(id);
        if (entry == ids_.end()) return std::nullopt;
        return entry->second.state;
    }

    std::optional<Number> best(Side side) const {
        require_healthy();
        const auto& book = side == Side::buy ? bids_ : asks_;
        if (book.empty()) return std::nullopt;
        return book.begin()->first;
    }

    std::optional<Number> spread() const {
        auto bid = best(Side::buy), ask = best(Side::sell);
        if (!bid || !ask) return std::nullopt;
        return *ask - *bid;
    }

    std::vector<Depth> depth() const {
        require_healthy();
        std::vector<Depth> result;
        result.reserve(bids_.size() + asks_.size());
        auto append = [&](const auto& book, Side side) {
            for (const auto& [price, level] : book)
                result.push_back({side, price, level.total, level.fifo.size()});
        };
        append(bids_, Side::buy);
        append(asks_, Side::sell);
        return result;
    }
};
}
