#pragma once

// Zero-heap single-threaded fixed-capacity circular ring buffer with STL container contract.

#include <engine/base/types.hpp>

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
        for (size_type i = 0u; i < other.size_; ++i) {
            (void)try_push_back(other[i]);
        }
    }
    RingBuffer(RingBuffer&& other) noexcept(std::is_nothrow_move_constructible_v<T>) {
        for (size_type i = 0u; i < other.size_; ++i) {
            (void)try_push_back(std::move(other[i]));
        }
        other.clear();
    }
    RingBuffer& operator=(const RingBuffer& other) {
        if (this == &other) return *this;
        clear();
        for (size_type i = 0u; i < other.size_; ++i) {
            (void)try_push_back(other[i]);
        }
        return *this;
    }
    RingBuffer& operator=(RingBuffer&& other) noexcept(std::is_nothrow_move_constructible_v<T>) {
        if (this == &other) return *this;
        clear();
        for (size_type i = 0u; i < other.size_; ++i) {
            (void)try_push_back(std::move(other[i]));
        }
        other.clear();
        return *this;
    }
    ~RingBuffer() noexcept { clear(); }

    [[nodiscard]] bool empty() const noexcept { return size_ == 0u; }
    [[nodiscard]] bool full() const noexcept { return size_ == Capacity; }
    [[nodiscard]] size_type size() const noexcept { return size_; }
    [[nodiscard]] static constexpr size_type capacity() noexcept { return Capacity; }
    [[nodiscard]] static constexpr size_type max_size() noexcept { return Capacity; }

    [[nodiscard]] reference operator[](size_type index) noexcept {
        assert(index < size_);
        return slot_ptr(wrap_add(head_, index))[0];
    }
    [[nodiscard]] const_reference operator[](size_type index) const noexcept {
        assert(index < size_);
        return slot_ptr(wrap_add(head_, index))[0];
    }

    [[nodiscard]] reference front() noexcept {
        assert(size_ > 0u);
        return (*this)[0];
    }
    [[nodiscard]] const_reference front() const noexcept {
        assert(size_ > 0u);
        return (*this)[0];
    }
    [[nodiscard]] reference back() noexcept {
        assert(size_ > 0u);
        return (*this)[size_ - 1u];
    }
    [[nodiscard]] const_reference back() const noexcept {
        assert(size_ > 0u);
        return (*this)[size_ - 1u];
    }

    template <class... Args>
    bool try_emplace_back(Args&&... args) noexcept(std::is_nothrow_constructible_v<T, Args...>) {
        if (full()) return false;
        const size_type tail = wrap_add(head_, size_);
        std::construct_at(slot_ptr(tail), std::forward<Args>(args)...);
        ++size_;
        return true;
    }

    bool try_push_back(const T& value) noexcept(std::is_nothrow_copy_constructible_v<T>) {
        return try_emplace_back(value);
    }
    bool try_push_back(T&& value) noexcept(std::is_nothrow_move_constructible_v<T>) {
        return try_emplace_back(std::move(value));
    }

    template <class... Args> reference emplace_back(Args&&... args) {
        assert(!full());
        (void)try_emplace_back(std::forward<Args>(args)...);
        return back();
    }

    void push_back(const T& value) { (void)emplace_back(value); }
    void push_back(T&& value) { (void)emplace_back(std::move(value)); }

    void push_overwrite(const T& value) {
        if (full()) pop_front();
        (void)try_push_back(value);
    }

    void push_overwrite(T&& value) {
        if (full()) pop_front();
        (void)try_push_back(std::move(value));
    }

    void pop_front() noexcept {
        assert(size_ > 0u);
        std::destroy_at(slot_ptr(head_));
        head_ = wrap_add(head_, 1u);
        --size_;
    }

    void clear() noexcept {
        if constexpr (!std::is_trivially_destructible_v<T>) {
            for (size_type i = 0u; i < size_; ++i) {
                std::destroy_at(slot_ptr(wrap_add(head_, i)));
            }
        }
        head_ = 0u;
        size_ = 0u;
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
        Iterator(Owner* owner, size_type index) noexcept : owner_(owner), index_(index) {}

        [[nodiscard]] reference operator*() const noexcept { return (*owner_)[index_]; }
        [[nodiscard]] pointer operator->() const noexcept { return &(*owner_)[index_]; }

        Iterator& operator++() noexcept {
            ++index_;
            return *this;
        }
        Iterator operator++(int) noexcept {
            Iterator copy = *this;
            ++index_;
            return copy;
        }
        [[nodiscard]] friend bool operator==(const Iterator& a, const Iterator& b) noexcept {
            return a.owner_ == b.owner_ && a.index_ == b.index_;
        }

    private:
        Owner* owner_ = nullptr;
        size_type index_ = 0u;
    };

public:
    using iterator = Iterator<false>;
    using const_iterator = Iterator<true>;

    [[nodiscard]] iterator begin() noexcept { return iterator{this, 0u}; }
    [[nodiscard]] iterator end() noexcept { return iterator{this, size_}; }
    [[nodiscard]] const_iterator begin() const noexcept { return const_iterator{this, 0u}; }
    [[nodiscard]] const_iterator end() const noexcept { return const_iterator{this, size_}; }
    [[nodiscard]] const_iterator cbegin() const noexcept { return begin(); }
    [[nodiscard]] const_iterator cend() const noexcept { return end(); }

private:
    [[nodiscard]] static constexpr size_type wrap_add(size_type base, size_type offset) noexcept {
        if constexpr (std::has_single_bit(Capacity)) {
            return (base + offset) & (Capacity - 1u);
        } else {
            return (base + offset) % Capacity;
        }
    }

    [[nodiscard]] pointer slot_ptr(size_type i) noexcept {
        return std::launder(reinterpret_cast<T*>(storage_.data())) + i;
    }
    [[nodiscard]] const_pointer slot_ptr(size_type i) const noexcept {
        return std::launder(reinterpret_cast<const T*>(storage_.data())) + i;
    }

    alignas(T) std::array<byte, Capacity * sizeof(T)> storage_;
    size_type head_ = 0u;
    size_type size_ = 0u;
};

} // namespace core
