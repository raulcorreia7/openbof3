#pragma once

#include <engine/core/memory/arena_concepts.hpp>
#include <engine/core/raii/scope_exit.hpp>

#include <memory>
#include <new>
#include <utility>

namespace core {

[[nodiscard]] void* HeapAlloc(usize size, usize align = kDefaultAlign) noexcept;
void HeapFree(void* ptr) noexcept;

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
