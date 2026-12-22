#pragma once

// Small-buffer-optimized contiguous vector (inline storage up to InlineCapacity, heap fallback beyond).

#include <engine/base/types.hpp>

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

    SmallVector() noexcept : data_(inline_ptr()), capacity_(InlineCapacity) {}

    explicit SmallVector(size_type count) : SmallVector() { resize(count); }
    SmallVector(size_type count, const T& value) : SmallVector() {
        reserve(count);
        for (size_type i = 0u; i < count; ++i) {
            std::construct_at(data_ + i, value);
        }
        size_ = count;
    }

    SmallVector(std::initializer_list<T> init) : SmallVector() {
        reserve(init.size());
        for (const T& item : init) {
            std::construct_at(data_ + size_, item);
            ++size_;
        }
    }

    SmallVector(const SmallVector& other) : SmallVector() {
        reserve(other.size_);
        for (size_type i = 0u; i < other.size_; ++i) {
            std::construct_at(data_ + i, other.data_[i]);
        }
        size_ = other.size_;
    }

    SmallVector(SmallVector&& other) noexcept(std::is_nothrow_move_constructible_v<T>) : SmallVector() {
        if (!other.is_inline()) {
            data_ = other.data_;
            size_ = other.size_;
            capacity_ = other.capacity_;
            other.data_ = other.inline_ptr();
            other.size_ = 0u;
            other.capacity_ = InlineCapacity;
        } else {
            for (size_type i = 0u; i < other.size_; ++i) {
                std::construct_at(data_ + i, std::move(other.data_[i]));
            }
            size_ = other.size_;
            other.clear();
        }
    }

    SmallVector& operator=(const SmallVector& other) {
        if (this == &other) return *this;
        clear();
        reserve(other.size_);
        for (size_type i = 0u; i < other.size_; ++i) {
            std::construct_at(data_ + i, other.data_[i]);
        }
        size_ = other.size_;
        return *this;
    }

    SmallVector& operator=(SmallVector&& other) noexcept(std::is_nothrow_move_constructible_v<T>) {
        if (this == &other) return *this;
        clear();
        deallocate_heap();
        if (!other.is_inline()) {
            data_ = other.data_;
            size_ = other.size_;
            capacity_ = other.capacity_;
            other.data_ = other.inline_ptr();
            other.size_ = 0u;
            other.capacity_ = InlineCapacity;
        } else {
            data_ = inline_ptr();
            capacity_ = InlineCapacity;
            for (size_type i = 0u; i < other.size_; ++i) {
                std::construct_at(data_ + i, std::move(other.data_[i]));
            }
            size_ = other.size_;
            other.clear();
        }
        return *this;
    }

    ~SmallVector() noexcept {
        clear();
        deallocate_heap();
    }

    [[nodiscard]] bool is_inline() const noexcept { return data_ == inline_ptr(); }
    [[nodiscard]] bool empty() const noexcept { return size_ == 0u; }
    [[nodiscard]] size_type size() const noexcept { return size_; }
    [[nodiscard]] size_type capacity() const noexcept { return capacity_; }
    [[nodiscard]] static constexpr size_type max_size() noexcept {
        return std::numeric_limits<size_type>::max() / sizeof(T);
    }

    [[nodiscard]] pointer data() noexcept { return data_; }
    [[nodiscard]] const_pointer data() const noexcept { return data_; }
    [[nodiscard]] iterator begin() noexcept { return data_; }
    [[nodiscard]] iterator end() noexcept { return data_ + size_; }
    [[nodiscard]] const_iterator begin() const noexcept { return data_; }
    [[nodiscard]] const_iterator end() const noexcept { return data_ + size_; }
    [[nodiscard]] const_iterator cbegin() const noexcept { return data_; }
    [[nodiscard]] const_iterator cend() const noexcept { return data_ + size_; }

    [[nodiscard]] reference operator[](size_type i) noexcept {
        assert(i < size_);
        return data_[i];
    }
    [[nodiscard]] const_reference operator[](size_type i) const noexcept {
        assert(i < size_);
        return data_[i];
    }
    [[nodiscard]] reference front() noexcept {
        assert(size_ > 0u);
        return data_[0];
    }
    [[nodiscard]] const_reference front() const noexcept {
        assert(size_ > 0u);
        return data_[0];
    }
    [[nodiscard]] reference back() noexcept {
        assert(size_ > 0u);
        return data_[size_ - 1u];
    }
    [[nodiscard]] const_reference back() const noexcept {
        assert(size_ > 0u);
        return data_[size_ - 1u];
    }

    void reserve(size_type new_cap) {
        if (new_cap <= capacity_) return;
        T* next = allocate_heap(new_cap);
        for (size_type i = 0u; i < size_; ++i) {
            std::construct_at(next + i, std::move_if_noexcept(data_[i]));
        }
        destroy_elements(data_, size_);
        deallocate_heap();
        data_ = next;
        capacity_ = new_cap;
    }

    void push_back(const T& value) { (void)emplace_back(value); }
    void push_back(T&& value) { (void)emplace_back(std::move(value)); }

    template <class... Args> reference emplace_back(Args&&... args) {
        if (size_ == capacity_) {
            const size_type next_cap = std::max(capacity_ * 2u, capacity_ + 1u);
            reserve(next_cap);
        }
        T* elem = std::construct_at(data_ + size_, std::forward<Args>(args)...);
        ++size_;
        return *elem;
    }

    void pop_back() noexcept {
        assert(size_ > 0u);
        --size_;
        std::destroy_at(data_ + size_);
    }

    void clear() noexcept {
        destroy_elements(data_, size_);
        size_ = 0u;
    }

    void resize(size_type count) {
        if (count < size_) {
            destroy_elements(data_ + count, size_ - count);
            size_ = count;
            return;
        }
        if (count > size_) {
            reserve(count);
            for (size_type i = size_; i < count; ++i) {
                std::construct_at(data_ + i);
            }
            size_ = count;
        }
    }

    void resize(size_type count, const T& value) {
        if (count < size_) {
            destroy_elements(data_ + count, size_ - count);
            size_ = count;
            return;
        }
        if (count > size_) {
            reserve(count);
            for (size_type i = size_; i < count; ++i) {
                std::construct_at(data_ + i, value);
            }
            size_ = count;
        }
    }

    template <class... Args> iterator emplace(const_iterator pos, Args&&... args) {
        const auto index = static_cast<size_type>(pos - data_);
        assert(index <= size_);
        if (index == size_) {
            (void)emplace_back(std::forward<Args>(args)...);
            return data_ + index;
        }
        T temp(std::forward<Args>(args)...);
        if (size_ == capacity_) {
            reserve(std::max(capacity_ * 2u, capacity_ + 1u));
        }
        std::construct_at(data_ + size_, std::move(data_[size_ - 1u]));
        for (size_type i = size_ - 1u; i > index; --i) {
            data_[i] = std::move(data_[i - 1u]);
        }
        data_[index] = std::move(temp);
        ++size_;
        return data_ + index;
    }

    iterator erase(const_iterator pos) noexcept(std::is_nothrow_move_assignable_v<T>) {
        const auto index = static_cast<size_type>(pos - data_);
        assert(index < size_);
        for (size_type i = index + 1u; i < size_; ++i) {
            data_[i - 1u] = std::move(data_[i]);
        }
        --size_;
        std::destroy_at(data_ + size_);
        return data_ + index;
    }

    [[nodiscard]] friend bool operator==(const SmallVector& a, const SmallVector& b) {
        if (a.size_ != b.size_) return false;
        return std::equal(a.begin(), a.end(), b.begin());
    }

private:
    [[nodiscard]] pointer inline_ptr() noexcept { return std::launder(reinterpret_cast<T*>(inline_buf_.data())); }
    [[nodiscard]] const_pointer inline_ptr() const noexcept {
        return std::launder(reinterpret_cast<const T*>(inline_buf_.data()));
    }

    [[nodiscard]] static pointer allocate_heap(size_type count) {
        const size_type bytes = count * sizeof(T);
        if constexpr (alignof(T) > __STDCPP_DEFAULT_NEW_ALIGNMENT__) {
            return static_cast<pointer>(::operator new(bytes, std::align_val_t{alignof(T)}));
        } else {
            return static_cast<pointer>(::operator new(bytes));
        }
    }

    void deallocate_heap() noexcept {
        if (is_inline()) return;
        if constexpr (alignof(T) > __STDCPP_DEFAULT_NEW_ALIGNMENT__) {
            ::operator delete(data_, std::align_val_t{alignof(T)});
        } else {
            ::operator delete(data_);
        }
    }

    static void destroy_elements(pointer ptr, size_type count) noexcept {
        if constexpr (!std::is_trivially_destructible_v<T>) {
            std::destroy_n(ptr, count);
        } else {
            (void)ptr;
            (void)count;
        }
    }

    alignas(T) std::array<byte, InlineCapacity * sizeof(T)> inline_buf_;
    pointer data_ = nullptr;
    size_type size_ = 0u;
    size_type capacity_ = InlineCapacity;
};

} // namespace core
