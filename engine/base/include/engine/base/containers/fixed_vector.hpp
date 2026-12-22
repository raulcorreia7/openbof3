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
        for (size_type i = 0u; i < other.size_; ++i) {
            std::construct_at(data() + i, other.data()[i]);
        }
        size_ = other.size_;
    }

    FixedVector(FixedVector&& other) noexcept(std::is_nothrow_move_constructible_v<T>) {
        for (size_type i = 0u; i < other.size_; ++i) {
            std::construct_at(data() + i, std::move(other.data()[i]));
        }
        size_ = other.size_;
        other.clear();
    }

    FixedVector& operator=(const FixedVector& other) {
        if (this == &other) return *this;
        clear();
        for (size_type i = 0u; i < other.size_; ++i) {
            std::construct_at(data() + i, other.data()[i]);
        }
        size_ = other.size_;
        return *this;
    }

    FixedVector& operator=(FixedVector&& other) noexcept(std::is_nothrow_move_constructible_v<T>) {
        if (this == &other) return *this;
        clear();
        for (size_type i = 0u; i < other.size_; ++i) {
            std::construct_at(data() + i, std::move(other.data()[i]));
        }
        size_ = other.size_;
        other.clear();
        return *this;
    }

    ~FixedVector() noexcept { clear(); }

    [[nodiscard]] bool empty() const noexcept { return size_ == 0u; }
    [[nodiscard]] bool full() const noexcept { return size_ == Capacity; }
    [[nodiscard]] size_type size() const noexcept { return size_; }
    [[nodiscard]] static constexpr size_type capacity() noexcept { return Capacity; }
    [[nodiscard]] static constexpr size_type max_size() noexcept { return Capacity; }

    [[nodiscard]] pointer data() noexcept { return std::launder(reinterpret_cast<T*>(storage_.data())); }
    [[nodiscard]] const_pointer data() const noexcept {
        return std::launder(reinterpret_cast<const T*>(storage_.data()));
    }
    [[nodiscard]] iterator begin() noexcept { return data(); }
    [[nodiscard]] iterator end() noexcept { return data() + size_; }
    [[nodiscard]] const_iterator begin() const noexcept { return data(); }
    [[nodiscard]] const_iterator end() const noexcept { return data() + size_; }
    [[nodiscard]] const_iterator cbegin() const noexcept { return data(); }
    [[nodiscard]] const_iterator cend() const noexcept { return data() + size_; }

    [[nodiscard]] reference operator[](size_type i) noexcept {
        assert(i < size_);
        return data()[i];
    }
    [[nodiscard]] const_reference operator[](size_type i) const noexcept {
        assert(i < size_);
        return data()[i];
    }
    [[nodiscard]] reference front() noexcept {
        assert(size_ > 0u);
        return data()[0];
    }
    [[nodiscard]] const_reference front() const noexcept {
        assert(size_ > 0u);
        return data()[0];
    }
    [[nodiscard]] reference back() noexcept {
        assert(size_ > 0u);
        return data()[size_ - 1u];
    }
    [[nodiscard]] const_reference back() const noexcept {
        assert(size_ > 0u);
        return data()[size_ - 1u];
    }

    bool try_push_back(const T& value) noexcept(std::is_nothrow_copy_constructible_v<T>) {
        return try_emplace_back(value) != nullptr;
    }

    bool try_push_back(T&& value) noexcept(std::is_nothrow_move_constructible_v<T>) {
        return try_emplace_back(std::move(value)) != nullptr;
    }

    template <class... Args>
    [[nodiscard]] pointer try_emplace_back(Args&&... args) noexcept(std::is_nothrow_constructible_v<T, Args...>) {
        if (size_ >= Capacity) return nullptr;
        pointer elem = std::construct_at(data() + size_, std::forward<Args>(args)...);
        ++size_;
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
        assert(size_ > 0u);
        --size_;
        std::destroy_at(data() + size_);
    }

    void clear() noexcept {
        if constexpr (!std::is_trivially_destructible_v<T>) {
            std::destroy_n(data(), size_);
        }
        size_ = 0u;
    }

    void resize(size_type count) {
        assert(count <= Capacity);
        if (count < size_) {
            if constexpr (!std::is_trivially_destructible_v<T>) {
                std::destroy_n(data() + count, size_ - count);
            }
            size_ = count;
            return;
        }
        for (size_type i = size_; i < count; ++i) {
            std::construct_at(data() + i);
        }
        size_ = count;
    }

    iterator erase(const_iterator pos) noexcept(std::is_nothrow_move_assignable_v<T>) {
        const auto index = static_cast<size_type>(pos - data());
        assert(index < size_);
        for (size_type i = index + 1u; i < size_; ++i) {
            data()[i - 1u] = std::move(data()[i]);
        }
        --size_;
        std::destroy_at(data() + size_);
        return data() + index;
    }

    [[nodiscard]] friend bool operator==(const FixedVector& a, const FixedVector& b) {
        if (a.size_ != b.size_) return false;
        return std::equal(a.begin(), a.end(), b.begin());
    }

private:
    alignas(T) std::array<byte, Capacity * sizeof(T)> storage_;
    size_type size_ = 0u;
};

} // namespace core
