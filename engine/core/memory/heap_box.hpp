#pragma once

#include <engine/core/raii/scope_exit.hpp>
#include <engine/core/types.hpp>

#include <cstddef>
#include <memory>
#include <new>
#include <utility>

namespace core {

inline constexpr usize kDefaultAlign = alignof(std::max_align_t);

[[nodiscard]] void* HeapAlloc(usize size, usize align = kDefaultAlign) noexcept;
void HeapFree(void* ptr) noexcept;
[[nodiscard]] u64 HeapAllocCount() noexcept;

template <class T> struct HeapDeleter {
    void operator()(T* ptr) const noexcept {
        if (ptr != nullptr) {
            std::destroy_at(ptr);
            HeapFree(ptr);
        }
    }
};

template <class T> using HeapBox = std::unique_ptr<T, HeapDeleter<T>>;

template <class T, class... Args> [[nodiscard]] HeapBox<T> MakeHeapBox(Args&&... args) {
    void* const raw = HeapAlloc(sizeof(T), alignof(T));
    if (raw == nullptr) {
        throw std::bad_alloc();
    }
    auto rollback = raii::MakeScopeFail([raw]() noexcept { HeapFree(raw); });
    T* const obj = std::construct_at(static_cast<T*>(raw), std::forward<Args>(args)...);
    return HeapBox<T>(obj);
}

} // namespace core

namespace core::memory {

using core::HeapAlloc;
using core::HeapBox;
using core::HeapDeleter;
using core::HeapFree;
using core::kDefaultAlign;
using core::MakeHeapBox;

} // namespace core::memory
