#include "allocation_counter.hpp"

#include <engine/core/profile.hpp>

#include <atomic>
#include <cstdlib>
#include <new>

namespace {
using namespace core;
std::atomic<u64> allocations{};
} // namespace

#if !defined(ENGINE_SANITIZER_ALLOCATOR)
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

AllocationCounter::AllocationCounter() noexcept : m_baseline(allocations.load(std::memory_order_relaxed)) {}

u64 AllocationCounter::Finish() const noexcept {
    return allocations.load(std::memory_order_relaxed) - m_baseline;
}

} // namespace fixtures
