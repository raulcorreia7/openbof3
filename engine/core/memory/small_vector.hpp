#pragma once

// Small-buffer-optimized contiguous vector (inline storage up to InlineCapacity, heap fallback beyond).

#include <engine/core/types.hpp>

#include <algorithm>
#include <array>
#include <cassert>
#include <limits>
#include <memory>
#include <new>
#include <type_traits>
#include <utility>

namespace core {

template <class T, usize InlineCapacity> class SmallVector {
    static_assert(InlineCapacity >= 1u, "SmallVector InlineCapacity must be >= 1");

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

    SmallVector() noexcept : m_data(InlinePtr()), m_capacity(InlineCapacity) {}

    explicit SmallVector(size_type count) : SmallVector() { resize(count); }
    SmallVector(size_type count, const T& value) : SmallVector() {
        reserve(count);
        for (size_type i = 0u; i < count; ++i) {
            std::construct_at(m_data + i, value);
        }
        m_size = count;
    }

    SmallVector(std::initializer_list<T> init) : SmallVector() {
        reserve(init.size());
        for (const T& item : init) {
            std::construct_at(m_data + m_size, item);
            ++m_size;
        }
    }

    SmallVector(const SmallVector& other) : SmallVector() {
        reserve(other.m_size);
        for (size_type i = 0u; i < other.m_size; ++i) {
            std::construct_at(m_data + i, other.m_data[i]);
        }
        m_size = other.m_size;
    }

    SmallVector(SmallVector&& other) noexcept(std::is_nothrow_move_constructible_v<T>) : SmallVector() {
        if (!other.IsInline()) {
            m_data = other.m_data;
            m_size = other.m_size;
            m_capacity = other.m_capacity;
            other.m_data = other.InlinePtr();
            other.m_size = 0u;
            other.m_capacity = InlineCapacity;
        } else {
            for (size_type i = 0u; i < other.m_size; ++i) {
                std::construct_at(m_data + i, std::move(other.m_data[i]));
            }
            m_size = other.m_size;
            other.clear();
        }
    }

    SmallVector& operator=(const SmallVector& other) {
        if (this == &other) return *this;
        clear();
        reserve(other.m_size);
        for (size_type i = 0u; i < other.m_size; ++i) {
            std::construct_at(m_data + i, other.m_data[i]);
        }
        m_size = other.m_size;
        return *this;
    }

    SmallVector& operator=(SmallVector&& other) noexcept(std::is_nothrow_move_constructible_v<T>) {
        if (this == &other) return *this;
        clear();
        DeallocateHeap();
        if (!other.IsInline()) {
            m_data = other.m_data;
            m_size = other.m_size;
            m_capacity = other.m_capacity;
            other.m_data = other.InlinePtr();
            other.m_size = 0u;
            other.m_capacity = InlineCapacity;
        } else {
            m_data = InlinePtr();
            m_capacity = InlineCapacity;
            for (size_type i = 0u; i < other.m_size; ++i) {
                std::construct_at(m_data + i, std::move(other.m_data[i]));
            }
            m_size = other.m_size;
            other.clear();
        }
        return *this;
    }

    ~SmallVector() noexcept {
        clear();
        DeallocateHeap();
    }

    [[nodiscard]] bool IsInline() const noexcept { return m_data == InlinePtr(); }
    [[nodiscard]] bool empty() const noexcept { return m_size == 0u; }
    [[nodiscard]] size_type size() const noexcept { return m_size; }
    [[nodiscard]] size_type capacity() const noexcept { return m_capacity; }
    [[nodiscard]] static constexpr size_type MaxSize() noexcept {
        return std::numeric_limits<size_type>::max() / sizeof(T);
    }

    [[nodiscard]] pointer data() noexcept { return m_data; }
    [[nodiscard]] const_pointer data() const noexcept { return m_data; }
    [[nodiscard]] iterator begin() noexcept { return m_data; }
    [[nodiscard]] iterator end() noexcept { return m_data + m_size; }
    [[nodiscard]] const_iterator begin() const noexcept { return m_data; }
    [[nodiscard]] const_iterator end() const noexcept { return m_data + m_size; }
    [[nodiscard]] const_iterator cbegin() const noexcept { return m_data; }
    [[nodiscard]] const_iterator cend() const noexcept { return m_data + m_size; }

    [[nodiscard]] reference operator[](size_type i) noexcept {
        assert(i < m_size);
        return m_data[i];
    }
    [[nodiscard]] const_reference operator[](size_type i) const noexcept {
        assert(i < m_size);
        return m_data[i];
    }
    [[nodiscard]] reference front() noexcept {
        assert(m_size > 0u);
        return m_data[0];
    }
    [[nodiscard]] const_reference front() const noexcept {
        assert(m_size > 0u);
        return m_data[0];
    }
    [[nodiscard]] reference back() noexcept {
        assert(m_size > 0u);
        return m_data[m_size - 1u];
    }
    [[nodiscard]] const_reference back() const noexcept {
        assert(m_size > 0u);
        return m_data[m_size - 1u];
    }

    void reserve(size_type new_cap) {
        if (new_cap <= m_capacity) return;
        T* next = AllocateHeap(new_cap);
        for (size_type i = 0u; i < m_size; ++i) {
            std::construct_at(next + i, std::move_if_noexcept(m_data[i]));
        }
        DestroyElements(m_data, m_size);
        DeallocateHeap();
        m_data = next;
        m_capacity = new_cap;
    }

    void push_back(const T& value) { (void)emplace_back(value); }
    void push_back(T&& value) { (void)emplace_back(std::move(value)); }

    template <class... Args> reference emplace_back(Args&&... args) {
        if (m_size == m_capacity) {
            const size_type next_cap = std::max(m_capacity * 2u, m_capacity + 1u);
            reserve(next_cap);
        }
        T* elem = std::construct_at(m_data + m_size, std::forward<Args>(args)...);
        ++m_size;
        return *elem;
    }

    void pop_back() noexcept {
        assert(m_size > 0u);
        --m_size;
        std::destroy_at(m_data + m_size);
    }

    void clear() noexcept {
        DestroyElements(m_data, m_size);
        m_size = 0u;
    }

    void resize(size_type count) {
        if (count < m_size) {
            DestroyElements(m_data + count, m_size - count);
            m_size = count;
            return;
        }
        if (count > m_size) {
            reserve(count);
            for (size_type i = m_size; i < count; ++i) {
                std::construct_at(m_data + i);
            }
            m_size = count;
        }
    }

    void resize(size_type count, const T& value) {
        if (count < m_size) {
            DestroyElements(m_data + count, m_size - count);
            m_size = count;
            return;
        }
        if (count > m_size) {
            reserve(count);
            for (size_type i = m_size; i < count; ++i) {
                std::construct_at(m_data + i, value);
            }
            m_size = count;
        }
    }

    template <class... Args> iterator emplace(const_iterator pos, Args&&... args) {
        const auto index = static_cast<size_type>(pos - m_data);
        assert(index <= m_size);
        if (index == m_size) {
            (void)emplace_back(std::forward<Args>(args)...);
            return m_data + index;
        }
        T temp(std::forward<Args>(args)...);
        if (m_size == m_capacity) {
            reserve(std::max(m_capacity * 2u, m_capacity + 1u));
        }
        std::construct_at(m_data + m_size, std::move(m_data[m_size - 1u]));
        for (size_type i = m_size - 1u; i > index; --i) {
            m_data[i] = std::move(m_data[i - 1u]);
        }
        m_data[index] = std::move(temp);
        ++m_size;
        return m_data + index;
    }

    iterator erase(const_iterator pos) noexcept(std::is_nothrow_move_assignable_v<T>) {
        const auto index = static_cast<size_type>(pos - m_data);
        assert(index < m_size);
        for (size_type i = index + 1u; i < m_size; ++i) {
            m_data[i - 1u] = std::move(m_data[i]);
        }
        --m_size;
        std::destroy_at(m_data + m_size);
        return m_data + index;
    }

    [[nodiscard]] friend bool operator==(const SmallVector& a, const SmallVector& b) {
        if (a.m_size != b.m_size) return false;
        return std::equal(a.begin(), a.end(), b.begin());
    }

private:
    [[nodiscard]] pointer InlinePtr() noexcept { return std::launder(reinterpret_cast<T*>(m_inline_buf.data())); }
    [[nodiscard]] const_pointer InlinePtr() const noexcept {
        return std::launder(reinterpret_cast<const T*>(m_inline_buf.data()));
    }

    [[nodiscard]] static pointer AllocateHeap(size_type count) {
        const size_type bytes = count * sizeof(T);
        if constexpr (alignof(T) > __STDCPP_DEFAULT_NEW_ALIGNMENT__) {
            return static_cast<pointer>(::operator new(bytes, std::align_val_t{alignof(T)}));
        } else {
            return static_cast<pointer>(::operator new(bytes));
        }
    }

    void DeallocateHeap() noexcept {
        if (IsInline()) return;
        if constexpr (alignof(T) > __STDCPP_DEFAULT_NEW_ALIGNMENT__) {
            ::operator delete(m_data, std::align_val_t{alignof(T)});
        } else {
            ::operator delete(m_data);
        }
    }

    static void DestroyElements(pointer ptr, size_type count) noexcept {
        if constexpr (!std::is_trivially_destructible_v<T>) {
            std::destroy_n(ptr, count);
        } else {
            (void)ptr;
            (void)count;
        }
    }

    alignas(T) std::array<byte, InlineCapacity * sizeof(T)> m_inline_buf;
    pointer m_data = nullptr;
    size_type m_size = 0u;
    size_type m_capacity = InlineCapacity;
};

} // namespace core
