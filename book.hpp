#pragma once

#include <algorithm>
#include <cstdint>
#include <limits>
#include <list>
#include <map>
#include <optional>
#include <unordered_map>
#include <vector>

namespace lob {
using Number = std::int64_t;
enum class Side { buy, sell };
enum class State { open, filled, cancelled, expired };
enum class Error { none, invalid, duplicate, not_open };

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
        if (level.fifo.empty()) levels(entry.side).erase(entry.level);
        entry = Entry{terminal, entry.side};
    }

    Result cross(Number id, Entry& entry, std::optional<Number> limit, Number quantity) {
        auto& opposite = levels(entry.side == Side::buy ? Side::sell : Side::buy);
        Result result{Error::none, quantity, {}};
        while (result.remaining && !opposite.empty()) {
            auto& [price, level] = *opposite.begin();
            if (limit && (entry.side == Side::buy ? price > *limit : price < *limit)) break;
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
        } else if (!limit) {
            entry.state = State::expired;
        } else {
            auto& own = levels(entry.side);
            auto level = own.try_emplace(*limit).first;
            level->second.fifo.push_back({id, result.remaining});
            level->second.total += result.remaining;
            entry = Entry{State::open, entry.side, level, std::prev(level->second.fifo.end())};
        }
        return result;
    }

public:
    Book() = default;
    Book(const Book&) = delete;
    Book& operator=(const Book&) = delete;

    Result submit(Number id, Side side, std::optional<Number> price, Number quantity) {
        if (id <= 0 || quantity <= 0 || (price && (*price <= 0 || !room(side, *price, quantity))))
            return {Error::invalid, 0, {}};
        auto [entry, inserted] = ids_.try_emplace(id, Entry{State::expired, side});
        if (!inserted) return {Error::duplicate, 0, {}};
        return cross(id, entry->second, price, quantity);
    }

    Error cancel(Number id) {
        auto entry = ids_.find(id);
        if (entry == ids_.end() || entry->second.state != State::open) return Error::not_open;
        unlink(entry->second, State::cancelled);
        return Error::none;
    }

    Result modify(Number id, Number price, Number quantity) {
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
        unlink(entry, State::expired);
        return cross(id, entry, price, quantity);
    }

    std::optional<State> state(Number id) const {
        auto entry = ids_.find(id);
        if (entry == ids_.end()) return std::nullopt;
        return entry->second.state;
    }

    std::optional<Number> best(Side side) const {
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
