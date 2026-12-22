#pragma once

// Bounded O(1) LRU cache with dual entry-count and byte-budget eviction and STL container contract.
// Zero third-party header leakage; uses flat contiguous slot storage with an intrusive
// index-based doubly-linked list and open-addressed hash table (zero per-node heap allocs).

#include <engine/base/containers/lru_cache_detail.hpp>
#include <engine/base/types.hpp>

#include <algorithm>
#include <functional>
#include <iterator>
#include <utility>
#include <vector>

namespace core {

template <class Key, class Value, class Hash = std::hash<Key>, class KeyEqual = std::equal_to<Key>>
class BoundedLRUCache {
public:
    using key_type = Key;
    using mapped_type = Value;
    using value_type = std::pair<const Key&, Value&>;
    using size_type = usize;
    using difference_type = isize;
    static constexpr u32 kInvalid = detail::kLRUInvalid;

    explicit BoundedLRUCache(usize max_entries = 256u, usize max_bytes = usize{16} * 1024 * 1024)
        : max_entries_(std::max<usize>(1u, max_entries)), max_bytes_(max_bytes),
          table_(std::max<usize>(16u, max_entries_ * 2u)) {
        slots_.reserve(std::min<usize>(max_entries_, 1024u));
    }

    BoundedLRUCache(const BoundedLRUCache&) = delete;
    BoundedLRUCache& operator=(const BoundedLRUCache&) = delete;
    BoundedLRUCache(BoundedLRUCache&&) noexcept = default;
    BoundedLRUCache& operator=(BoundedLRUCache&&) noexcept = default;

    // O(1) lookup; promotes hit to MRU head.
    template <class K> [[nodiscard]] Value* find(const K& key) {
        const u32 slot_idx = lookup_slot(key);
        if (slot_idx == kInvalid) {
            ++misses_;
            return nullptr;
        }
        ++hits_;
        move_to_front(slot_idx);
        return &slots_[slot_idx].value;
    }

    template <class K> [[nodiscard]] const Value* peek(const K& key) const {
        const u32 slot_idx = lookup_slot(key);
        if (slot_idx == kInvalid) return nullptr;
        return &slots_[slot_idx].value;
    }

    template <class K> [[nodiscard]] bool contains(const K& key) const { return lookup_slot(key) != kInvalid; }

    // O(1) insert or update; evicts LRU tail entries until within both entry and byte budgets.
    // Returns false if a single item exceeds max_bytes_ (when max_bytes_ > 0) and was not cached.
    bool put(Key key, Value value, usize byte_cost = 0u) {
        if (max_bytes_ > 0u && byte_cost > max_bytes_) {
            (void)erase(key);
            return false;
        }

        const u32 existing = lookup_slot(key);
        if (existing != kInvalid) {
            Slot& s = slots_[existing];
            bytes_used_ -= s.byte_cost;
            s.value = std::move(value);
            s.byte_cost = byte_cost;
            bytes_used_ += byte_cost;
            move_to_front(existing);
            evict_if_needed();
            return true;
        }

        // Ensure room before allocating a new slot if already at capacity.
        while (count_ >= max_entries_ || (max_bytes_ > 0u && bytes_used_ + byte_cost > max_bytes_ && count_ > 0u)) {
            evict_tail();
        }

        if (table_.needs_rehash(count_)) {
            rehash(table_.capacity() * 2u);
        }

        const u32 idx = allocate_slot();
        Slot& s = slots_[idx];
        s.key = std::move(key);
        s.value = std::move(value);
        s.byte_cost = byte_cost;
        s.occupied = true;
        s.prev = kInvalid;
        s.next = kInvalid;

        table_.insert_bucket(idx, compute_hash(s.key));
        detail::lru_push_front(slots_, head_, tail_, idx);
        ++count_;
        bytes_used_ += byte_cost;
        return true;
    }

    template <class... Args> bool emplace(Key key, Args&&... args) {
        return put(std::move(key), Value(std::forward<Args>(args)...), 0u);
    }

    template <class K> bool erase(const K& key) {
        const usize bucket_idx = find_bucket(key);
        if (bucket_idx == table_.capacity()) return false;
        release_slot(table_.slot_at(bucket_idx), bucket_idx);
        return true;
    }

    void clear() noexcept {
        slots_.clear();
        free_list_.clear();
        table_.clear();
        head_ = kInvalid;
        tail_ = kInvalid;
        count_ = 0u;
        bytes_used_ = 0u;
    }

    void set_budget(usize max_entries, usize max_bytes) {
        max_entries_ = std::max<usize>(1u, max_entries);
        max_bytes_ = max_bytes;
        evict_if_needed();
    }

    [[nodiscard]] size_type size() const noexcept { return count_; }
    [[nodiscard]] bool empty() const noexcept { return count_ == 0u; }
    [[nodiscard]] size_type capacity() const noexcept { return max_entries_; }
    [[nodiscard]] size_type max_size() const noexcept { return max_entries_; }
    [[nodiscard]] usize bytes_used() const noexcept { return bytes_used_; }
    [[nodiscard]] usize max_bytes() const noexcept { return max_bytes_; }
    [[nodiscard]] usize max_entries() const noexcept { return max_entries_; }

    [[nodiscard]] LRUCacheStats stats() const noexcept {
        return LRUCacheStats{count_, max_entries_, bytes_used_, max_bytes_, hits_, misses_, evictions_};
    }

    void reset_stats() noexcept {
        hits_ = 0u;
        misses_ = 0u;
        evictions_ = 0u;
    }

private:
    struct Slot {
        Key key{};
        Value value{};
        usize byte_cost = 0u;
        u32 prev = kInvalid;
        u32 next = kInvalid;
        bool occupied = false;
    };

    template <bool IsConst> class Iterator {
    public:
        using iterator_category = std::forward_iterator_tag;
        using mapped_ref = std::conditional_t<IsConst, const Value&, Value&>;
        using value_type = std::pair<const Key&, mapped_ref>;
        using difference_type = isize;
        using SlotVec = std::conditional_t<IsConst, const std::vector<Slot>, std::vector<Slot>>;

        struct ArrowProxy {
            value_type pair;
            [[nodiscard]] const value_type* operator->() const noexcept { return &pair; }
        };

        Iterator() = default;
        Iterator(SlotVec* slots, u32 idx) noexcept : slots_(slots), idx_(idx) {}

        [[nodiscard]] value_type operator*() const noexcept {
            auto& s = (*slots_)[idx_];
            return {s.key, s.value};
        }

        [[nodiscard]] ArrowProxy operator->() const noexcept { return ArrowProxy{**this}; }

        Iterator& operator++() noexcept {
            if (slots_ != nullptr && idx_ != kInvalid) {
                idx_ = (*slots_)[idx_].next;
            }
            return *this;
        }
        Iterator operator++(int) noexcept {
            Iterator copy = *this;
            ++(*this);
            return copy;
        }

        [[nodiscard]] friend bool operator==(const Iterator& a, const Iterator& b) noexcept {
            return a.slots_ == b.slots_ && a.idx_ == b.idx_;
        }

    private:
        SlotVec* slots_ = nullptr;
        u32 idx_ = kInvalid;
    };

public:
    using iterator = Iterator<false>;
    using const_iterator = Iterator<true>;

    // Iterates in MRU -> LRU order.
    [[nodiscard]] iterator begin() noexcept { return iterator{&slots_, head_}; }
    [[nodiscard]] iterator end() noexcept { return iterator{&slots_, kInvalid}; }
    [[nodiscard]] const_iterator begin() const noexcept { return const_iterator{&slots_, head_}; }
    [[nodiscard]] const_iterator end() const noexcept { return const_iterator{&slots_, kInvalid}; }
    [[nodiscard]] const_iterator cbegin() const noexcept { return begin(); }
    [[nodiscard]] const_iterator cend() const noexcept { return end(); }

private:
    template <class K> [[nodiscard]] u64 compute_hash(const K& key) const {
        const u64 h = static_cast<u64>(hasher_(key));
        return h == 0u ? 1u : h;
    }

    template <class K> [[nodiscard]] usize find_bucket(const K& key) const {
        return table_.find_bucket(compute_hash(key), count_, [&](u32 slot) { return eq_(slots_[slot].key, key); });
    }

    template <class K> [[nodiscard]] u32 lookup_slot(const K& key) const { return table_.slot_at(find_bucket(key)); }

    void rehash(usize new_cap) {
        table_.reset(new_cap);
        for (u32 i = 0; i < static_cast<u32>(slots_.size()); ++i) {
            if (slots_[i].occupied) {
                table_.insert_bucket(i, compute_hash(slots_[i].key));
            }
        }
    }

    [[nodiscard]] u32 allocate_slot() {
        if (!free_list_.empty()) {
            const u32 idx = free_list_.back();
            free_list_.pop_back();
            return idx;
        }
        const u32 idx = static_cast<u32>(slots_.size());
        slots_.emplace_back();
        return idx;
    }

    void release_slot(u32 slot_idx, usize bucket_idx) {
        table_.mark_tombstone(bucket_idx);
        detail::lru_unlink(slots_, head_, tail_, slot_idx);
        bytes_used_ -= slots_[slot_idx].byte_cost;
        slots_[slot_idx].occupied = false;
        slots_[slot_idx].key = Key{};
        slots_[slot_idx].value = Value{};
        slots_[slot_idx].byte_cost = 0u;
        free_list_.push_back(slot_idx);
        --count_;
    }

    void move_to_front(u32 idx) noexcept {
        if (head_ == idx) return;
        detail::lru_unlink(slots_, head_, tail_, idx);
        detail::lru_push_front(slots_, head_, tail_, idx);
    }

    void evict_tail() {
        if (tail_ == kInvalid) return;
        const u32 victim = tail_;
        release_slot(victim, find_bucket(slots_[victim].key));
        ++evictions_;
    }

    void evict_if_needed() {
        while (count_ > max_entries_ || (max_bytes_ > 0u && bytes_used_ > max_bytes_ && count_ > 0u)) {
            evict_tail();
        }
    }

    usize max_entries_ = 256u;
    usize max_bytes_ = usize{16} * 1024 * 1024;
    usize count_ = 0u;
    usize bytes_used_ = 0u;
    u32 head_ = kInvalid;
    u32 tail_ = kInvalid;
    u64 hits_ = 0u;
    u64 misses_ = 0u;
    u64 evictions_ = 0u;

    std::vector<Slot> slots_;
    std::vector<u32> free_list_;
    detail::LRUHashTable table_;
    Hash hasher_{};
    KeyEqual eq_{};
};

} // namespace core
