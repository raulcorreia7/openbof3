#pragma once

// Bounded O(1) LRU cache with dual entry-count and byte-budget eviction.
// Zero third-party header leakage; uses flat contiguous slot storage with an intrusive
// index-based doubly-linked list and open-addressed hash table (zero per-node heap allocs).

#include <engine/core/types.hpp>

#include <algorithm>
#include <bit>
#include <functional>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

namespace engine::core {

using namespace engine::types;

struct LruCacheStats {
    usize entries = 0;
    usize max_entries = 0;
    usize bytes_used = 0;
    usize max_bytes = 0;
    u64 hits = 0;
    u64 misses = 0;
    u64 evictions = 0;
};

template <class Key, class Value, class Hash = std::hash<Key>, class KeyEqual = std::equal_to<Key>>
class BoundedLruCache {
public:
    static constexpr u32 kInvalid = std::numeric_limits<u32>::max();

    explicit BoundedLruCache(usize max_entries = 256u, usize max_bytes = usize{16} * 1024 * 1024)
        : max_entries_(std::max<usize>(1u, max_entries)), max_bytes_(max_bytes) {
        const usize table_cap = std::bit_ceil(std::max<usize>(16u, max_entries_ * 2u));
        table_.assign(table_cap, Bucket{});
        slots_.reserve(std::min<usize>(max_entries_, 1024u));
    }

    BoundedLruCache(const BoundedLruCache&) = delete;
    BoundedLruCache& operator=(const BoundedLruCache&) = delete;
    BoundedLruCache(BoundedLruCache&&) noexcept = default;
    BoundedLruCache& operator=(BoundedLruCache&&) noexcept = default;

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

        if ((count_ + tombstones_ + 1u) * 10u >= table_.size() * 7u) {
            rehash(table_.size() * 2u);
        }

        const u32 idx = allocate_slot();
        Slot& s = slots_[idx];
        s.key = std::move(key);
        s.value = std::move(value);
        s.byte_cost = byte_cost;
        s.occupied = true;
        s.prev = kInvalid;
        s.next = kInvalid;

        const u64 h = compute_hash(s.key);
        insert_bucket(idx, h);
        push_front(idx);
        ++count_;
        bytes_used_ += byte_cost;
        return true;
    }

    template <class K> bool erase(const K& key) {
        const usize bucket_idx = find_bucket(key);
        if (bucket_idx == table_.size()) return false;
        const u32 slot_idx = table_[bucket_idx].slot;
        table_[bucket_idx].state = BucketState::Tombstone;
        table_[bucket_idx].slot = kInvalid;
        ++tombstones_;

        unlink(slot_idx);
        bytes_used_ -= slots_[slot_idx].byte_cost;
        slots_[slot_idx].occupied = false;
        slots_[slot_idx].key = Key{};
        slots_[slot_idx].value = Value{};
        slots_[slot_idx].byte_cost = 0u;
        free_list_.push_back(slot_idx);
        --count_;
        return true;
    }

    void clear() noexcept {
        slots_.clear();
        free_list_.clear();
        std::fill(table_.begin(), table_.end(), Bucket{});
        head_ = kInvalid;
        tail_ = kInvalid;
        count_ = 0u;
        tombstones_ = 0u;
        bytes_used_ = 0u;
    }

    void set_budget(usize max_entries, usize max_bytes) {
        max_entries_ = std::max<usize>(1u, max_entries);
        max_bytes_ = max_bytes;
        evict_if_needed();
    }

    [[nodiscard]] usize size() const noexcept { return count_; }
    [[nodiscard]] bool empty() const noexcept { return count_ == 0u; }
    [[nodiscard]] usize bytes_used() const noexcept { return bytes_used_; }
    [[nodiscard]] usize max_bytes() const noexcept { return max_bytes_; }
    [[nodiscard]] usize max_entries() const noexcept { return max_entries_; }

    [[nodiscard]] LruCacheStats stats() const noexcept {
        return LruCacheStats{count_, max_entries_, bytes_used_, max_bytes_, hits_, misses_, evictions_};
    }

    void reset_stats() noexcept {
        hits_ = 0u;
        misses_ = 0u;
        evictions_ = 0u;
    }

private:
    enum class BucketState : u8 { Empty = 0, Occupied = 1, Tombstone = 2 };

    struct Bucket {
        u64 hash = 0u;
        u32 slot = kInvalid;
        BucketState state = BucketState::Empty;
    };

    struct Slot {
        Key key{};
        Value value{};
        usize byte_cost = 0u;
        u32 prev = kInvalid;
        u32 next = kInvalid;
        bool occupied = false;
    };

    template <class K> [[nodiscard]] u64 compute_hash(const K& key) const {
        const u64 h = static_cast<u64>(hasher_(key));
        return h == 0u ? 1u : h;
    }

    template <class K> [[nodiscard]] usize find_bucket(const K& key) const {
        if (table_.empty() || count_ == 0u) return table_.size();
        const u64 h = compute_hash(key);
        const usize mask = table_.size() - 1u;
        usize idx = static_cast<usize>(h) & mask;
        for (usize probe = 0; probe < table_.size(); ++probe) {
            const Bucket& b = table_[idx];
            if (b.state == BucketState::Empty) return table_.size();
            if (b.state == BucketState::Occupied && b.hash == h && eq_(slots_[b.slot].key, key)) {
                return idx;
            }
            idx = (idx + 1u) & mask;
        }
        return table_.size();
    }

    template <class K> [[nodiscard]] u32 lookup_slot(const K& key) const {
        const usize bi = find_bucket(key);
        return bi == table_.size() ? kInvalid : table_[bi].slot;
    }

    void insert_bucket(u32 slot_idx, u64 h) {
        const usize mask = table_.size() - 1u;
        usize idx = static_cast<usize>(h) & mask;
        usize first_tombstone = table_.size();
        for (usize probe = 0; probe < table_.size(); ++probe) {
            Bucket& b = table_[idx];
            if (b.state == BucketState::Empty) {
                const usize target = first_tombstone != table_.size() ? first_tombstone : idx;
                if (target == first_tombstone) --tombstones_;
                table_[target] = Bucket{h, slot_idx, BucketState::Occupied};
                return;
            }
            if (b.state == BucketState::Tombstone && first_tombstone == table_.size()) {
                first_tombstone = idx;
            }
            idx = (idx + 1u) & mask;
        }
        if (first_tombstone != table_.size()) {
            --tombstones_;
            table_[first_tombstone] = Bucket{h, slot_idx, BucketState::Occupied};
        }
    }

    void rehash(usize new_cap) {
        const usize cap = std::bit_ceil(std::max<usize>(16u, new_cap));
        table_.assign(cap, Bucket{});
        tombstones_ = 0u;
        for (u32 i = 0; i < static_cast<u32>(slots_.size()); ++i) {
            if (slots_[i].occupied) {
                insert_bucket(i, compute_hash(slots_[i].key));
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

    void push_front(u32 idx) noexcept {
        slots_[idx].prev = kInvalid;
        slots_[idx].next = head_;
        if (head_ != kInvalid) {
            slots_[head_].prev = idx;
        } else {
            tail_ = idx;
        }
        head_ = idx;
    }

    void unlink(u32 idx) noexcept {
        const u32 p = slots_[idx].prev;
        const u32 n = slots_[idx].next;
        if (p != kInvalid) {
            slots_[p].next = n;
        } else {
            head_ = n;
        }
        if (n != kInvalid) {
            slots_[n].prev = p;
        } else {
            tail_ = p;
        }
        slots_[idx].prev = kInvalid;
        slots_[idx].next = kInvalid;
    }

    void move_to_front(u32 idx) noexcept {
        if (head_ == idx) return;
        unlink(idx);
        push_front(idx);
    }

    void evict_tail() {
        if (tail_ == kInvalid) return;
        const u32 victim = tail_;
        const usize bi = find_bucket(slots_[victim].key);
        if (bi != table_.size()) {
            table_[bi].state = BucketState::Tombstone;
            table_[bi].slot = kInvalid;
            ++tombstones_;
        }
        unlink(victim);
        bytes_used_ -= slots_[victim].byte_cost;
        slots_[victim].occupied = false;
        slots_[victim].key = Key{};
        slots_[victim].value = Value{};
        slots_[victim].byte_cost = 0u;
        free_list_.push_back(victim);
        --count_;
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
    usize tombstones_ = 0u;
    usize bytes_used_ = 0u;
    u32 head_ = kInvalid;
    u32 tail_ = kInvalid;
    u64 hits_ = 0u;
    u64 misses_ = 0u;
    u64 evictions_ = 0u;

    std::vector<Slot> slots_;
    std::vector<u32> free_list_;
    std::vector<Bucket> table_;
    Hash hasher_{};
    KeyEqual eq_{};
};

} // namespace engine::core
