#include <engine/core/profile.hpp>
#include <engine/core/scalars.hpp>

#include <cstdlib>
#include <new>
#include <optional>

// Keep the replacement operators in their own translation unit, separate from
// callers whose delete expressions already represent a release to the analyzer.
#if !defined(ENGINE_SANITIZER_ALLOCATOR)
namespace headless {
thread_local std::optional<core::u64> steady_allocations;
}

void* operator new(core::usize size) {
    if (headless::steady_allocations) ++*headless::steady_allocations;
    if (void* memory = std::malloc(size == 0 ? 1 : size)) return memory;
    throw std::bad_alloc();
}

void operator delete(void* ptr) noexcept {
    std::free(ptr);
}

void operator delete(void* ptr, core::usize) noexcept {
    ::operator delete(ptr);
}
#endif
