#include "book.hpp"
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>

int main(int argc, char** argv) {
    const bool sequenced = argc == 2 && std::string_view(argv[1]) == "--sequenced";
    if (argc != 1 && !sequenced) return 2;
    std::uint64_t expected = 1;
    lob::Book book;
    std::string line;
    while (std::getline(std::cin, line)) {
        std::istringstream input(line);
        std::string verb, side;
        lob::Number id{}, price{}, quantity{};
        if (!(input >> verb) || verb.starts_with('#')) continue;
        if (sequenced) {
            std::uint64_t sequence = 0;
            std::istringstream token(verb);
            if (!(token >> sequence) || !token.eof() || sequence != expected || !(input >> verb)) {
                std::cerr << "unexpected command sequence; expected " << expected << '\n';
                return 2;
            }
            ++expected;
        }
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
        } else if ((verb == "limit" || verb == "market" || verb == "ioc" || verb == "fok" || verb == "post") && (input >> id >> side) &&
                   (side == "buy" || side == "sell") &&
                   (verb == "market" || (input >> price)) && (input >> quantity) && done()) {
            result = book.submit(id, side == "buy" ? lob::Side::buy : lob::Side::sell,
                                 verb != "market" ? std::optional{price} : std::nullopt, quantity,
                                 verb == "ioc" ? lob::Instruction::immediate_or_cancel :
                                 verb == "fok" ? lob::Instruction::fill_or_kill :
                                 verb == "post" ? lob::Instruction::post_only : lob::Instruction::rest);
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
