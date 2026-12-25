#pragma once

// Zero-heap single-threaded fixed-capacity circular ring buffer with STL container contract.

#include <engine/core/types.hpp>

#include <array>
#include <bit>
#include <cassert>
#include <iterator>
#include <memory>
#include <new>
#include <type_traits>
#include <utility>

namespace core {

template <class T, usize Capacity> class RingBuffer {
    static_assert(Capacity >= 1u, "RingBuffer Capacity must be >= 1");

public:
    using value_type = T;
    using size_type = usize;
    using difference_type = isize;
    using reference = T&;
    using const_reference = const T&;
    using pointer = T*;
    using const_pointer = const T*;

    RingBuffer() noexcept = default;
    RingBuffer(const RingBuffer& other) {
        for (size_type i = 0u; i < other.m_size; ++i) {
            (void)try_push_back(other[i]);
        }
    }
    RingBuffer(RingBuffer&& other) noexcept(std::is_nothrow_move_constructible_v<T>) {
        for (size_type i = 0u; i < other.m_size; ++i) {
            (void)try_push_back(std::move(other[i]));
        }
        other.clear();
    }
    RingBuffer& operator=(const RingBuffer& other) {
        if (this == &other) return *this;
        clear();
        for (size_type i = 0u; i < other.m_size; ++i) {
            (void)try_push_back(other[i]);
        }
        return *this;
    }
    RingBuffer& operator=(RingBuffer&& other) noexcept(std::is_nothrow_move_constructible_v<T>) {
        if (this == &other) return *this;
        clear();
        for (size_type i = 0u; i < other.m_size; ++i) {
            (void)try_push_back(std::move(other[i]));
        }
        other.clear();
        return *this;
    }
    ~RingBuffer() noexcept { clear(); }

    [[nodiscard]] bool empty() const noexcept { return m_size == 0u; }
    [[nodiscard]] bool Full() const noexcept { return m_size == Capacity; }
    [[nodiscard]] size_type size() const noexcept { return m_size; }
    [[nodiscard]] static constexpr size_type capacity() noexcept { return Capacity; }
    [[nodiscard]] static constexpr size_type MaxSize() noexcept { return Capacity; }

    [[nodiscard]] reference operator[](size_type index) noexcept {
        assert(index < m_size);
        return SlotPtr(WrapAdd(m_head, index))[0];
    }
    [[nodiscard]] const_reference operator[](size_type index) const noexcept {
        assert(index < m_size);
        return SlotPtr(WrapAdd(m_head, index))[0];
    }

    [[nodiscard]] reference front() noexcept {
        assert(m_size > 0u);
        return (*this)[0];
    }
    [[nodiscard]] const_reference front() const noexcept {
        assert(m_size > 0u);
        return (*this)[0];
    }
    [[nodiscard]] reference back() noexcept {
        assert(m_size > 0u);
        return (*this)[m_size - 1u];
    }
    [[nodiscard]] const_reference back() const noexcept {
        assert(m_size > 0u);
        return (*this)[m_size - 1u];
    }

    template <class... Args> bool TryEmplaceBack(Args&&... args) noexcept(std::is_nothrow_constructible_v<T, Args...>) {
        if (Full()) return false;
        const size_type tail = WrapAdd(m_head, m_size);
        std::construct_at(SlotPtr(tail), std::forward<Args>(args)...);
        ++m_size;
        return true;
    }

    bool TryPushBack(const T& value) noexcept(std::is_nothrow_copy_constructible_v<T>) {
        return try_emplace_back(value);
    }
    bool TryPushBack(T&& value) noexcept(std::is_nothrow_move_constructible_v<T>) {
        return TryEmplaceBack(std::move(value));
    }

    template <class... Args> reference emplace_back(Args&&... args) {
        assert(!Full());
        (void)try_emplace_back(std::forward<Args>(args)...);
        return back();
    }

    void push_back(const T& value) { (void)emplace_back(value); }
    void push_back(T&& value) { (void)emplace_back(std::move(value)); }

    void PushOverwrite(const T& value) {
        if (Full()) PopFront();
        (void)try_push_back(value);
    }

    void PushOverwrite(T&& value) {
        if (Full()) PopFront();
        (void)TryPushBack(std::move(value));
    }

    void PopFront() noexcept {
        assert(m_size > 0u);
        std::destroy_at(SlotPtr(m_head));
        m_head = WrapAdd(m_head, 1u);
        --m_size;
    }

    void clear() noexcept {
        if constexpr (!std::is_trivially_destructible_v<T>) {
            for (size_type i = 0u; i < m_size; ++i) {
                std::destroy_at(SlotPtr(WrapAdd(m_head, i)));
            }
        }
        m_head = 0u;
        m_size = 0u;
    }

private:
    template <bool IsConst> class Iterator {
    public:
        using iterator_category = std::forward_iterator_tag;
        using value_type = std::conditional_t<IsConst, const T, T>;
        using difference_type = isize;
        using pointer = value_type*;
        using reference = value_type&;
        using Owner = std::conditional_t<IsConst, const RingBuffer, RingBuffer>;

        Iterator() = default;
        Iterator(Owner* owner, size_type index) noexcept : m_owner(owner), m_index(index) {}

        [[nodiscard]] reference operator*() const noexcept { return (*m_owner)[m_index]; }
        [[nodiscard]] pointer operator->() const noexcept { return &(*m_owner)[m_index]; }

        Iterator& operator++() noexcept {
            ++m_index;
            return *this;
        }
        Iterator operator++(int) noexcept {
            Iterator copy = *this;
            ++m_index;
            return copy;
        }
        [[nodiscard]] friend bool operator==(const Iterator& a, const Iterator& b) noexcept {
            return a.m_owner == b.m_owner && a.m_index == b.m_index;
        }

    private:
        Owner* m_owner = nullptr;
        size_type m_index = 0u;
    };

public:
    using iterator = Iterator<false>;
    using const_iterator = Iterator<true>;

    [[nodiscard]] iterator begin() noexcept { return iterator{this, 0u}; }
    [[nodiscard]] iterator end() noexcept { return iterator{this, m_size}; }
    [[nodiscard]] const_iterator begin() const noexcept { return const_iterator{this, 0u}; }
    [[nodiscard]] const_iterator end() const noexcept { return const_iterator{this, m_size}; }
    [[nodiscard]] const_iterator cbegin() const noexcept { return begin(); }
    [[nodiscard]] const_iterator cend() const noexcept { return end(); }

private:
    [[nodiscard]] static constexpr size_type WrapAdd(size_type base, size_type offset) noexcept {
        if constexpr (std::has_single_bit(Capacity)) {
            return (base + offset) & (Capacity - 1u);
        } else {
            return (base + offset) % Capacity;
        }
    }

    [[nodiscard]] pointer SlotPtr(size_type i) noexcept {
        return std::launder(reinterpret_cast<T*>(m_storage.data())) + i;
    }
    [[nodiscard]] const_pointer SlotPtr(size_type i) const noexcept {
        return std::launder(reinterpret_cast<const T*>(m_storage.data())) + i;
    }

    alignas(T) std::array<byte, Capacity * sizeof(T)> m_storage;
    size_type m_head = 0u;
    size_type m_size = 0u;
};

} // namespace core
