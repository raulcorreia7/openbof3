#include "allocation_counter.hpp"

#include <engine/core/memory/heap_box.hpp>
#include <engine/core/profile.hpp>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdlib>
#include <new>

#if defined(_WIN32)
  #include <malloc.h>
#endif

namespace {
using namespace core;
std::atomic<u64> allocations{};

void RecordAllocation() noexcept {
    allocations.fetch_add(1u, std::memory_order_relaxed);
}
} // namespace

#ifdef ENGINE_SANITIZER_ALLOCATOR
  #if defined(_WIN32)
    #define ALLOC_COUNTER_EXPORT __declspec(dllexport)
  #else
    #define ALLOC_COUNTER_EXPORT __attribute__((visibility("default")))
  #endif
extern "C" ALLOC_COUNTER_EXPORT void __sanitizer_malloc_hook(const volatile void*, core::usize) {
    RecordAllocation();
}
#else
void* operator new(usize size) {
    RecordAllocation();
    if (void* memory = std::malloc(size == 0u ? 1u : size)) return memory;
    throw std::bad_alloc();
}

void* operator new[](usize size) {
    return ::operator new(size);
}

void* operator new(usize size, std::align_val_t align) {
    RecordAllocation();
    const usize a = std::max(static_cast<usize>(align), alignof(std::max_align_t));
    const usize bytes = size == 0u ? 1u : size;
  #if defined(_WIN32)
    void* const memory = _aligned_malloc(bytes, a);
  #else
    const usize rounded = (bytes + a - 1u) & ~(a - 1u);
    void* const memory = rounded < bytes ? nullptr : std::aligned_alloc(a, rounded);
  #endif
    if (memory != nullptr) return memory;
    throw std::bad_alloc();
}

void* operator new[](usize size, std::align_val_t align) {
    return ::operator new(size, align);
}

void operator delete(void* ptr) noexcept {
    std::free(ptr);
}

void operator delete[](void* ptr) noexcept {
    std::free(ptr);
}

void operator delete(void* ptr, usize) noexcept {
    std::free(ptr);
}

void operator delete[](void* ptr, usize) noexcept {
    std::free(ptr);
}

void operator delete(void* ptr, std::align_val_t) noexcept {
  #if defined(_WIN32)
    _aligned_free(ptr);
  #else
    std::free(ptr);
  #endif
}

void operator delete[](void* ptr, std::align_val_t align) noexcept {
    ::operator delete(ptr, align);
}

void operator delete(void* ptr, usize, std::align_val_t align) noexcept {
    ::operator delete(ptr, align);
}

void operator delete[](void* ptr, usize, std::align_val_t align) noexcept {
    ::operator delete[](ptr, align);
}
#endif

namespace fixtures {

AllocationCounter::AllocationCounter() noexcept
    : m_baseline_new(allocations.load(std::memory_order_relaxed)), m_baseline_heap(core::HeapAllocCount()) {}

u64 AllocationCounter::Finish() const noexcept {
    const u64 new_delta = allocations.load(std::memory_order_relaxed) - m_baseline_new;
#ifdef ENGINE_SANITIZER_ALLOCATOR
    // ASan/TSan __sanitizer_malloc_hook observes both operator new and aligned platform::memory::Alloc.
    return new_delta;
#else
    const u64 heap_delta = core::HeapAllocCount() - m_baseline_heap;
    return new_delta + heap_delta;
#endif
}

bool AllocationCounter::VerifyHooked() noexcept {
    const AllocationCounter probe_counter;
    void* volatile probe = ::operator new(1u);
    ::operator delete(probe);
    return probe_counter.Finish() > 0u;
}

} // namespace fixtures
