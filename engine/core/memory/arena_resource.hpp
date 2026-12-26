#pragma once

// Fixed-bound std::pmr::memory_resource backed strictly by a core::memory::Arena.
// Zero silent fallback to the global heap: throws std::bad_alloc on exhaustion.

#include <engine/core/memory/arena.hpp>

#include <memory_resource>
#include <new>

namespace core::memory {

class ArenaResource final : public std::pmr::memory_resource {
public:
    explicit ArenaResource(Arena& arena) noexcept : m_arena(&arena) {}

    ArenaResource(const ArenaResource&) = delete;
    ArenaResource& operator=(const ArenaResource&) = delete;

    [[nodiscard]] Arena* BoundArena() const noexcept { return m_arena; }

protected:
    [[nodiscard]] void* do_allocate(usize bytes, usize alignment) override {
        if (m_arena == nullptr) throw std::bad_alloc{};
        const usize eff_align = alignment == 0u ? kDefaultAlign : alignment;
        void* const ptr = m_arena->AllocBytesNoZero(bytes, eff_align);
        if (ptr == nullptr) throw std::bad_alloc{};
        return ptr;
    }

    void do_deallocate(void* ptr, usize /*bytes*/, usize /*alignment*/) override {
        if (m_arena != nullptr && ptr != nullptr) {
            (void)m_arena->FreeLast(ptr);
        }
    }

    [[nodiscard]] bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override {
        if (this == &other) return true;
        const auto* rhs = dynamic_cast<const ArenaResource*>(&other);
        return rhs != nullptr && rhs->m_arena == m_arena;
    }

private:
    Arena* m_arena = nullptr;
};

} // namespace core::memory

namespace core {

using memory::ArenaResource;

} // namespace core
