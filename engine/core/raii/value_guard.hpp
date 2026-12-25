#pragma once

#include <concepts>
#include <type_traits>
#include <utility>

namespace core::raii {

template <class T> class [[nodiscard]] ScopedValue {
public:
    explicit ScopedValue(T& target) noexcept(std::is_nothrow_copy_constructible_v<T>)
        : m_target(&target), m_saved(target) {}

    template <class U>
    ScopedValue(T& target,
                U&& next) noexcept(std::is_nothrow_move_constructible_v<T> && std::is_nothrow_assignable_v<T&, U>)
        : m_target(&target), m_saved(std::exchange(target, std::forward<U>(next))) {}

    ScopedValue(ScopedValue&& other) noexcept(std::is_nothrow_move_constructible_v<T>)
        : m_target(std::exchange(other.m_target, nullptr)), m_saved(std::move(other.m_saved)) {}

    ScopedValue(const ScopedValue&) = delete;
    ScopedValue& operator=(const ScopedValue&) = delete;
    ScopedValue& operator=(ScopedValue&&) = delete;

    ~ScopedValue() noexcept(std::is_nothrow_move_assignable_v<T>) {
        if (m_target != nullptr) {
            *m_target = std::move(m_saved);
        }
    }

    void Release() noexcept { m_target = nullptr; }
    [[nodiscard]] const T& Saved() const noexcept { return m_saved; }

private:
    T* m_target = nullptr;
    T m_saved;
};

template <std::integral T> class [[nodiscard]] ScopedCounter {
public:
    explicit ScopedCounter(T& counter) noexcept : m_counter(&counter) { ++(*m_counter); }

    ScopedCounter(ScopedCounter&& other) noexcept : m_counter(std::exchange(other.m_counter, nullptr)) {}

    ScopedCounter(const ScopedCounter&) = delete;
    ScopedCounter& operator=(const ScopedCounter&) = delete;
    ScopedCounter& operator=(ScopedCounter&&) = delete;

    ~ScopedCounter() noexcept {
        if (m_counter != nullptr) {
            --(*m_counter);
        }
    }

    void Release() noexcept { m_counter = nullptr; }
    [[nodiscard]] T Value() const noexcept { return m_counter != nullptr ? *m_counter : T{0}; }

private:
    T* m_counter = nullptr;
};

} // namespace core::raii
