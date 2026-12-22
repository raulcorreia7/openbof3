#pragma once

#include <engine/base/math.hpp>

#include <algorithm>
#include <bit>
#include <limits>
#include <vector>

namespace core {

struct LRUCacheStats {
    usize entries = 0;
    usize max_entries = 0;
    usize bytes_used = 0;
    usize max_bytes = 0;
    u64 hits = 0;
    u64 misses = 0;
    u64 evictions = 0;
};

namespace detail {

inline constexpr u32 kLRUInvalid = std::numeric_limits<u32>::max();

enum class LRUBucketState : u8 { Empty = 0, Occupied = 1, Tombstone = 2 };

struct LRUBucket {
    u64 hash = 0u;
    u32 slot = kLRUInvalid;
    LRUBucketState state = LRUBucketState::Empty;
};

class LRUHashTable {
public:
    explicit LRUHashTable(usize min_cap = 16u) { reset(min_cap); }

    void reset(usize new_cap) {
        const usize cap = std::bit_ceil(std::max<usize>(16u, new_cap));
        buckets_.assign(cap, LRUBucket{});
        tombstones_ = 0u;
    }

    void clear() noexcept {
        std::fill(buckets_.begin(), buckets_.end(), LRUBucket{});
        tombstones_ = 0u;
    }

    [[nodiscard]] usize capacity() const noexcept { return buckets_.size(); }
    [[nodiscard]] bool needs_rehash(usize live_count) const noexcept {
        return (live_count + tombstones_ + 1u) * 10u >= buckets_.size() * 7u;
    }

    template <class KeyMatch> [[nodiscard]] usize find_bucket(u64 h, usize live_count, KeyMatch&& match) const {
        if (buckets_.empty() || live_count == 0u) return buckets_.size();
        const usize mask = buckets_.size() - 1u;
        usize idx = static_cast<usize>(h) & mask;
        for (usize probe = 0; probe < buckets_.size(); ++probe) {
            const LRUBucket& b = buckets_[idx];
            if (b.state == LRUBucketState::Empty) return buckets_.size();
            if (b.state == LRUBucketState::Occupied && b.hash == h && match(b.slot)) {
                return idx;
            }
            idx = (idx + 1u) & mask;
        }
        return buckets_.size();
    }

    [[nodiscard]] u32 slot_at(usize bucket_idx) const noexcept {
        return bucket_idx == buckets_.size() ? kLRUInvalid : buckets_[bucket_idx].slot;
    }

    void insert_bucket(u32 slot_idx, u64 h) noexcept {
        const usize mask = buckets_.size() - 1u;
        usize idx = static_cast<usize>(h) & mask;
        usize first_tombstone = buckets_.size();
        for (usize probe = 0; probe < buckets_.size(); ++probe) {
            LRUBucket& b = buckets_[idx];
            if (b.state == LRUBucketState::Empty) {
                const usize target = first_tombstone != buckets_.size() ? first_tombstone : idx;
                if (target == first_tombstone) --tombstones_;
                buckets_[target] = LRUBucket{h, slot_idx, LRUBucketState::Occupied};
                return;
            }
            if (b.state == LRUBucketState::Tombstone && first_tombstone == buckets_.size()) {
                first_tombstone = idx;
            }
            idx = (idx + 1u) & mask;
        }
        if (first_tombstone != buckets_.size()) {
            --tombstones_;
            buckets_[first_tombstone] = LRUBucket{h, slot_idx, LRUBucketState::Occupied};
        }
    }

    void mark_tombstone(usize bucket_idx) noexcept {
        if (bucket_idx == buckets_.size()) return;
        buckets_[bucket_idx].state = LRUBucketState::Tombstone;
        buckets_[bucket_idx].slot = kLRUInvalid;
        ++tombstones_;
    }

private:
    std::vector<LRUBucket> buckets_;
    usize tombstones_ = 0u;
};

template <class Slot> void lru_push_front(std::vector<Slot>& slots, u32& head, u32& tail, u32 idx) noexcept {
    slots[idx].prev = kLRUInvalid;
    slots[idx].next = head;
    if (head != kLRUInvalid) {
        slots[head].prev = idx;
    } else {
        tail = idx;
    }
    head = idx;
}

template <class Slot> void lru_unlink(std::vector<Slot>& slots, u32& head, u32& tail, u32 idx) noexcept {
    const u32 p = slots[idx].prev;
    const u32 n = slots[idx].next;
    if (p != kLRUInvalid) {
        slots[p].next = n;
    } else {
        head = n;
    }
    if (n != kLRUInvalid) {
        slots[n].prev = p;
    } else {
        tail = p;
    }
    slots[idx].prev = kLRUInvalid;
    slots[idx].next = kLRUInvalid;
}

} // namespace detail

} // namespace core
