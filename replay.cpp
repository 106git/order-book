#include "book.hpp"
#include <iostream>
#include <sstream>
#include <string>

int main() {
    lob::Book book;
    std::string line;
    while (std::getline(std::cin, line)) {
        std::istringstream input(line);
        std::string verb, side;
        lob::Number id{}, price{}, quantity{};
        if (!(input >> verb) || verb.starts_with('#')) continue;
        auto done = [&] { input >> std::ws; return input.eof(); };
        lob::Result result;
        if (verb == "show" && done()) {
            for (const auto& level : book.depth())
                std::cout << (level.side == lob::Side::buy ? "bid" : "ask") << ' '
                          << level.price << ' ' << level.quantity << ' ' << level.orders << '\n';
            if (auto spread = book.spread()) std::cout << "spread " << *spread << '\n';
            continue;
        }
        if (verb == "cancel" && (input >> id) && done()) {
            result.error = book.cancel(id);
        } else if (verb == "modify" && (input >> id >> price >> quantity) && done()) {
            result = book.modify(id, price, quantity);
        } else if ((verb == "limit" || verb == "market") && (input >> id >> side) &&
                   (side == "buy" || side == "sell") &&
                   (verb == "market" || (input >> price)) && (input >> quantity) && done()) {
            result = book.submit(id, side == "buy" ? lob::Side::buy : lob::Side::sell,
                                 verb == "limit" ? std::optional{price} : std::nullopt, quantity);
        } else {
            std::cerr << "invalid input: " << line << '\n';
            return 2;
        }
        for (const auto& trade : result.trades)
            std::cout << "trade " << trade.maker << ' ' << trade.taker << ' ' << trade.price
                      << ' ' << trade.quantity << '\n';
        std::cout << "result " << static_cast<int>(result.error) << ' ' << result.remaining << '\n';
    }
    return std::cin.bad() ? 1 : 0;
}
