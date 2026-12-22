#pragma once

// Zero-heap fixed-capacity contiguous vector with STL container contract.

#include <engine/base/types.hpp>

#include <algorithm>
#include <array>
#include <cassert>
#include <initializer_list>
#include <memory>
#include <new>
#include <type_traits>
#include <utility>

namespace core {

template <class T, usize Capacity> class FixedVector {
    static_assert(Capacity >= 1u, "FixedVector Capacity must be >= 1");

public:
    using value_type = T;
    using size_type = usize;
    using difference_type = isize;
    using reference = T&;
    using const_reference = const T&;
    using pointer = T*;
    using const_pointer = const T*;
    using iterator = T*;
    using const_iterator = const T*;

    FixedVector() noexcept = default;

    FixedVector(std::initializer_list<T> init) {
        assert(init.size() <= Capacity);
        for (const T& item : init) {
            (void)try_push_back(item);
        }
    }

    FixedVector(const FixedVector& other) {
        for (size_type i = 0u; i < other.m_size; ++i) {
            std::construct_at(data() + i, other.data()[i]);
        }
        m_size = other.m_size;
    }

    FixedVector(FixedVector&& other) noexcept(std::is_nothrow_move_constructible_v<T>) {
        for (size_type i = 0u; i < other.m_size; ++i) {
            std::construct_at(data() + i, std::move(other.data()[i]));
        }
        m_size = other.m_size;
        other.clear();
    }

    FixedVector& operator=(const FixedVector& other) {
        if (this == &other) return *this;
        clear();
        for (size_type i = 0u; i < other.m_size; ++i) {
            std::construct_at(data() + i, other.data()[i]);
        }
        m_size = other.m_size;
        return *this;
    }

    FixedVector& operator=(FixedVector&& other) noexcept(std::is_nothrow_move_constructible_v<T>) {
        if (this == &other) return *this;
        clear();
        for (size_type i = 0u; i < other.m_size; ++i) {
            std::construct_at(data() + i, std::move(other.data()[i]));
        }
        m_size = other.m_size;
        other.clear();
        return *this;
    }

    ~FixedVector() noexcept { clear(); }

    [[nodiscard]] bool empty() const noexcept { return m_size == 0u; }
    [[nodiscard]] bool Full() const noexcept { return m_size == Capacity; }
    [[nodiscard]] size_type size() const noexcept { return m_size; }
    [[nodiscard]] static constexpr size_type capacity() noexcept { return Capacity; }
    [[nodiscard]] static constexpr size_type MaxSize() noexcept { return Capacity; }

    [[nodiscard]] pointer data() noexcept { return std::launder(reinterpret_cast<T*>(m_storage.data())); }
    [[nodiscard]] const_pointer data() const noexcept {
        return std::launder(reinterpret_cast<const T*>(m_storage.data()));
    }
    [[nodiscard]] iterator begin() noexcept { return data(); }
    [[nodiscard]] iterator end() noexcept { return data() + m_size; }
    [[nodiscard]] const_iterator begin() const noexcept { return data(); }
    [[nodiscard]] const_iterator end() const noexcept { return data() + m_size; }
    [[nodiscard]] const_iterator cbegin() const noexcept { return data(); }
    [[nodiscard]] const_iterator cend() const noexcept { return data() + m_size; }

    [[nodiscard]] reference operator[](size_type i) noexcept {
        assert(i < m_size);
        return data()[i];
    }
    [[nodiscard]] const_reference operator[](size_type i) const noexcept {
        assert(i < m_size);
        return data()[i];
    }
    [[nodiscard]] reference front() noexcept {
        assert(m_size > 0u);
        return data()[0];
    }
    [[nodiscard]] const_reference front() const noexcept {
        assert(m_size > 0u);
        return data()[0];
    }
    [[nodiscard]] reference back() noexcept {
        assert(m_size > 0u);
        return data()[m_size - 1u];
    }
    [[nodiscard]] const_reference back() const noexcept {
        assert(m_size > 0u);
        return data()[m_size - 1u];
    }

    bool TryPushBack(const T& value) noexcept(std::is_nothrow_copy_constructible_v<T>) {
        return TryEmplaceBack(value) != nullptr;
    }

    bool TryPushBack(T&& value) noexcept(std::is_nothrow_move_constructible_v<T>) {
        return TryEmplaceBack(std::move(value)) != nullptr;
    }

    template <class... Args>
    [[nodiscard]] pointer TryEmplaceBack(Args&&... args) noexcept(std::is_nothrow_constructible_v<T, Args...>) {
        if (m_size >= Capacity) return nullptr;
        pointer elem = std::construct_at(data() + m_size, std::forward<Args>(args)...);
        ++m_size;
        return elem;
    }

    void push_back(const T& value) { (void)emplace_back(value); }
    void push_back(T&& value) { (void)emplace_back(std::move(value)); }

    template <class... Args> reference emplace_back(Args&&... args) {
        pointer elem = try_emplace_back(std::forward<Args>(args)...);
        assert(elem != nullptr);
        return *elem;
    }

    void pop_back() noexcept {
        assert(m_size > 0u);
        --m_size;
        std::destroy_at(data() + m_size);
    }

    void clear() noexcept {
        if constexpr (!std::is_trivially_destructible_v<T>) {
            std::destroy_n(data(), m_size);
        }
        m_size = 0u;
    }

    void resize(size_type count) {
        assert(count <= Capacity);
        if (count < m_size) {
            if constexpr (!std::is_trivially_destructible_v<T>) {
                std::destroy_n(data() + count, m_size - count);
            }
            m_size = count;
            return;
        }
        for (size_type i = m_size; i < count; ++i) {
            std::construct_at(data() + i);
        }
        m_size = count;
    }

    iterator erase(const_iterator pos) noexcept(std::is_nothrow_move_assignable_v<T>) {
        const auto index = static_cast<size_type>(pos - data());
        assert(index < m_size);
        for (size_type i = index + 1u; i < m_size; ++i) {
            data()[i - 1u] = std::move(data()[i]);
        }
        --m_size;
        std::destroy_at(data() + m_size);
        return data() + index;
    }

    [[nodiscard]] friend bool operator==(const FixedVector& a, const FixedVector& b) {
        if (a.m_size != b.m_size) return false;
        return std::equal(a.begin(), a.end(), b.begin());
    }

private:
    alignas(T) std::array<byte, Capacity * sizeof(T)> m_storage;
    size_type m_size = 0u;
};

} // namespace core
