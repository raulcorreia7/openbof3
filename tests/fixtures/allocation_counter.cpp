#include "allocation_counter.hpp"

#include <atomic>
#include <cstdlib>
#include <new>

namespace {
using namespace foundation::scalars;
std::atomic<u64> allocations{};
} // namespace

#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
void* operator new(usize size) {
    allocations.fetch_add(1, std::memory_order_relaxed);
    if (void* memory = std::malloc(size == 0 ? 1 : size)) return memory;
    throw std::bad_alloc();
}

void operator delete(void* ptr) noexcept {
    std::free(ptr);
}

void operator delete(void* ptr, usize) noexcept {
    std::free(ptr);
}
#endif

namespace fixtures {

AllocationCounter::AllocationCounter() noexcept : baseline_(allocations.load(std::memory_order_relaxed)) {}

u64 AllocationCounter::finish() const noexcept {
    return allocations.load(std::memory_order_relaxed) - baseline_;
}

} // namespace fixtures
