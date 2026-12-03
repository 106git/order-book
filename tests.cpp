#include "book.hpp"
#include <cstdlib>
#include <iostream>
#include <random>

using namespace lob;
#define CHECK(x) do { if (!(x)) { std::cerr << __LINE__ << ": " << #x << '\n'; std::exit(1); } } while (false)

struct Reference {
    struct Order { Number id, price, quantity; Side side; };
    std::vector<Order> fifo;
    std::map<Number, State> states;

    Result cross(Number id, Side side, std::optional<Number> price, Number quantity,
                 Instruction instruction = Instruction::rest) {
        if (instruction == Instruction::fill_or_kill || instruction == Instruction::post_only) {
            auto available = Number{0};
            for (const auto& maker : fifo) {
                if (maker.side == side || (price && (side == Side::buy ? maker.price > *price : maker.price < *price)))
                    continue;
                if (instruction == Instruction::post_only) return {Error::would_cross, 0, {}};
                available += maker.quantity;
            }
            if (instruction == Instruction::fill_or_kill && available < quantity)
                return {Error::insufficient_liquidity, 0, {}};
        }
        const bool rest = price && (instruction == Instruction::rest || instruction == Instruction::post_only);
        Result result{Error::none, quantity, {}};
        while (result.remaining) {
            auto best = fifo.end();
            for (auto it = fifo.begin(); it != fifo.end(); ++it) {
                if (it->side == side) continue;
                if (price && (side == Side::buy ? it->price > *price : it->price < *price)) continue;
                if (best == fifo.end() || (side == Side::buy ? it->price < best->price : it->price > best->price))
                    best = it;
            }
            if (best == fifo.end()) break;
            auto fill = std::min(best->quantity, result.remaining);
            result.trades.push_back({best->id, id, best->price, fill});
            result.remaining -= fill;
            best->quantity -= fill;
            if (!best->quantity) {
                states[best->id] = State::filled;
                fifo.erase(best);
            }
        }
        states[id] = result.remaining ? (rest ? State::open : State::expired) : State::filled;
        if (result.remaining && rest) fifo.push_back({id, *price, result.remaining, side});
        return result;
    }

    Error cancel(Number id) {
        for (auto it = fifo.begin(); it != fifo.end(); ++it) {
            if (it->id != id) continue;
            fifo.erase(it);
            states[id] = State::cancelled;
            return Error::none;
        }
        return Error::not_open;
    }

    Result modify(Number id, Number price, Number quantity) {
        for (auto it = fifo.begin(); it != fifo.end(); ++it) {
            if (it->id != id) continue;
            if (it->price == price && quantity <= it->quantity) {
                it->quantity = quantity;
                return {Error::none, quantity, {}};
            }
            auto side = it->side;
            fifo.erase(it);
            return cross(id, side, price, quantity);
        }
        return {Error::not_open, 0, {}};
    }

    std::vector<Depth> depth() const {
        std::vector<Depth> result;
        for (const auto& order : fifo) {
            auto level = std::find_if(result.begin(), result.end(), [&](const auto& row) {
                return row.price == order.price && row.side == order.side;
            });
            if (level == result.end()) result.push_back({order.side, order.price, order.quantity, 1});
            else { level->quantity += order.quantity; ++level->orders; }
        }
        std::sort(result.begin(), result.end(), [](const auto& a, const auto& b) {
            if (a.side != b.side) return a.side == Side::buy;
            return a.side == Side::buy ? a.price > b.price : a.price < b.price;
        });
        return result;
    }
};

void boundaries() {
    Book book;
    CHECK(!book.best(Side::buy) && !book.spread());
    CHECK(book.submit(1, Side::buy, 0, 5).error == Error::invalid);
    CHECK(book.submit(1, Side::buy, 1, -1).error == Error::invalid);
    CHECK(book.submit(0, Side::buy, 1, 1).error == Error::invalid);
    CHECK(book.submit(1, Side::buy, std::nullopt, 5).remaining == 5);
    CHECK(book.state(1) == State::expired);
    CHECK(book.submit(1, Side::buy, 1, 1).error == Error::duplicate);
    CHECK(book.cancel(1) == Error::not_open);
    auto max = std::numeric_limits<Number>::max();
    CHECK(book.submit(2, Side::sell, max, max).remaining == max);
    CHECK(book.submit(3, Side::sell, max, 1).error == Error::invalid);
    CHECK(book.modify(2, max, max - 1).error == Error::none);
    CHECK(book.submit(3, Side::sell, max, 1).error == Error::none);
    CHECK(book.submit(4, Side::buy, max, max).trades.size() == 2);
    CHECK(book.state(2) == State::filled && book.state(3) == State::filled);
    CHECK(book.cancel(2) == Error::not_open && book.depth().empty());
}

void priority() {
    Book book;
    book.submit(1, Side::sell, 101, 8);
    book.submit(2, Side::sell, 101, 8);
    book.submit(3, Side::sell, 100, 3);
    CHECK(book.modify(1, 101, 6).remaining == 6);
    CHECK((book.submit(4, Side::buy, 101, 5).trades ==
           std::vector<Trade>{{3, 4, 100, 3}, {1, 4, 101, 2}}));
    CHECK(book.modify(1, 101, 7).remaining == 7);
    CHECK((book.submit(5, Side::buy, std::nullopt, 10).trades ==
           std::vector<Trade>{{2, 5, 101, 8}, {1, 5, 101, 2}}));
    CHECK(book.cancel(1) == Error::none && book.state(1) == State::cancelled);
    CHECK(book.submit(6, Side::buy, 99, 9).remaining == 9);
    CHECK(book.submit(7, Side::sell, 102, 6).remaining == 6);
    CHECK(book.spread() == 3);
    CHECK((book.modify(6, 102, 9).trades == std::vector<Trade>{{7, 6, 102, 6}}));
    CHECK((book.depth() == std::vector<Depth>{{Side::buy, 102, 3, 1}}));
}

void instructions() {
    Book book;
    book.submit(1, Side::sell, 100, 3);
    book.submit(2, Side::sell, 101, 4);
    const auto initial = book.depth();
    CHECK(book.submit(4, Side::buy, 100, 5, Instruction::fill_or_kill).error == Error::insufficient_liquidity);
    CHECK(book.submit(4, Side::buy, 100, 5, Instruction::post_only).error == Error::would_cross);
    CHECK(!book.state(4) && book.depth() == initial);
    auto ioc = book.submit(4, Side::buy, 100, 5, Instruction::immediate_or_cancel);
    CHECK((ioc.trades == std::vector<Trade>{{1, 4, 100, 3}}));
    CHECK(ioc.remaining == 2 && book.state(4) == State::expired && !book.best(Side::buy));
    auto fok = book.submit(5, Side::buy, 101, 4, Instruction::fill_or_kill);
    CHECK((fok.trades == std::vector<Trade>{{2, 5, 101, 4}}));
    CHECK(fok.remaining == 0 && book.state(5) == State::filled && book.depth().empty());
    CHECK(book.submit(6, Side::buy, 99, 6, Instruction::post_only).remaining == 6);
    CHECK(book.state(6) == State::open);
}

void resource_limits() {
    Book limited(Limits{4, 2, 2, 1});
    CHECK(limited.submit(1, Side::sell, 100, 3).error == Error::none);
    CHECK(limited.submit(2, Side::sell, 101, 3).error == Error::none);
    const auto before = limited.depth();
    CHECK(limited.submit(3, Side::sell, 102, 3).error == Error::capacity);
    CHECK(limited.submit(3, Side::buy, std::nullopt, 6).error == Error::capacity);
    CHECK(limited.depth() == before && !limited.state(3));
    CHECK(limited.submit(3, Side::buy, std::nullopt, 3).error == Error::none);
    CHECK(limited.submit(4, Side::sell, 102, 3).error == Error::none);
    CHECK(limited.cancel(4) == Error::none);
    CHECK(limited.submit(5, Side::buy, std::nullopt, 1).error == Error::capacity);
}

void differential() {
    for (unsigned seed = 0; seed < 16; ++seed) {
        std::mt19937 rng(seed);
        Book book, replay;
        Reference ref;
        Number id = 1;
        for (int i = 0; i < 2500; ++i) {
            auto action = rng() % 10;
            Number price = 90 + rng() % 21, qty = 1 + rng() % 40;
            Number target = 1 + rng() % static_cast<unsigned>(id);
            if (action == 0) {
                auto expected = ref.cancel(target);
                CHECK(book.cancel(target) == expected && replay.cancel(target) == expected);
            } else if (action < 3) {
                auto expected = ref.modify(target, price, qty);
                CHECK(book.modify(target, price, qty) == expected);
                CHECK(replay.modify(target, price, qty) == expected);
            } else {
                auto side = rng() % 2 ? Side::buy : Side::sell;
                auto limit = action == 3 ? std::nullopt : std::optional{price};
                const auto instruction = action < 7 || !limit ? Instruction::rest :
                    action == 7 ? Instruction::immediate_or_cancel :
                    action == 8 ? Instruction::fill_or_kill : Instruction::post_only;
                auto expected = ref.cross(id, side, limit, qty, instruction);
                CHECK(book.submit(id, side, limit, qty, instruction) == expected);
                CHECK(replay.submit(id, side, limit, qty, instruction) == expected);
                Number filled = 0;
                for (auto& trade : expected.trades) filled += trade.quantity;
                CHECK(expected.error != Error::none || filled + expected.remaining == qty);
                ++id;
            }
            CHECK(book.depth() == ref.depth());
            CHECK(replay.depth() == book.depth());
            CHECK(!book.spread() || *book.spread() > 0);
            CHECK(book.state(target) == replay.state(target));
            auto state = ref.states.find(target);
            CHECK(book.state(target) == (state == ref.states.end() ? std::nullopt : std::optional{state->second}));
        }
    }
}

int main() {
    boundaries();
    priority();
    instructions();
    resource_limits();
    differential();
    std::cout << "Boundary and priority cases passed; 40,000 events matched the flat reference and replay.\n";
}
