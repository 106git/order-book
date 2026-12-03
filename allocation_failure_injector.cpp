#include <cstdlib>
#include <new>

namespace {
int remaining_allocations = -1;
}

void fail_after_allocations(int count) { remaining_allocations = count; }

void* operator new(std::size_t bytes) {
    if (remaining_allocations == 0) throw std::bad_alloc{};
    if (remaining_allocations > 0) --remaining_allocations;
    if (auto* memory = std::malloc(bytes ? bytes : 1)) return memory;
    throw std::bad_alloc{};
}
void operator delete(void* memory) noexcept { std::free(memory); }
void operator delete(void* memory, std::size_t) noexcept { std::free(memory); }
