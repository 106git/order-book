#include "book.hpp"

#include <iostream>
#include <new>

void fail_after_allocations(int count);

namespace {

struct AllocationFailure {
    explicit AllocationFailure(int after) { fail_after_allocations(after); }
    ~AllocationFailure() { fail_after_allocations(-1); }
};

template<class Operation>
bool fails_after(int allocations, Operation operation) {
    try {
        AllocationFailure failure(allocations);
        operation();
    } catch (const std::bad_alloc&) {
        return true;
    }
    return false;
}

bool requires_replay(const lob::Book& book) {
    try { (void)book.depth(); }
    catch (const std::logic_error&) { return true; }
    return false;
}
}

int main() {
    using namespace lob;
    Book book;
    book.reserve_ids(16);
    book.submit(1, Side::sell, 100, 1);
    book.submit(2, Side::sell, 101, 1);
    const auto initial = book.depth();
    auto submit = [&] { book.submit(3, Side::buy, 101, 2); };

    // The ID node allocation precedes any matching mutation.
    if (!fails_after(0, submit) || book.depth() != initial || book.state(3)) return 1;

    // With the table reserved, the ID and first trade allocate successfully.
    // Failing the growth for the second trade interrupts an already partial fill.
    if (!fails_after(2, submit) || !requires_replay(book)) return 2;

    Book replacement;
    replacement.submit(1, Side::buy, 99, 1);
    replacement.submit(2, Side::sell, 101, 1);
    if (!fails_after(0, [&] { replacement.modify(1, 101, 1); }) ||
        !requires_replay(replacement)) return 3;

    std::cout << "Allocation failures preserve unmodified books and quarantine interrupted mutations.\n";
}
