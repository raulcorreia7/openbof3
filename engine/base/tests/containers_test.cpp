#include <engine/base/containers/arena.hpp>
#include <engine/base/containers/dynamic_bitset.hpp>
#include <engine/base/containers/fixed_vector.hpp>
#include <engine/base/containers/lru_cache.hpp>
#include <engine/base/containers/ring_buffer.hpp>
#include <engine/base/containers/slot_pool.hpp>
#include <engine/base/containers/small_vector.hpp>
#include <engine/base/containers/spsc_ring.hpp>
#include <engine/base/containers/state_machine.hpp>
#include <engine/base/containers/string_map.hpp>
#include <engine/base/containers/tlsf_pool.hpp>

#include <doctest/doctest.h>
#include <string>
#include <vector>

namespace {

enum class DoorState : u8 { Closed, Opening, Open, Closing };

struct DoorValidator {
    constexpr bool operator()(DoorState from, DoorState to) const noexcept {
        return (from == DoorState::Closed && to == DoorState::Opening) ||
               (from == DoorState::Opening && to == DoorState::Open) ||
               (from == DoorState::Open && to == DoorState::Closing) ||
               (from == DoorState::Closing && to == DoorState::Closed);
    }
};

TEST_CASE("containers: SmallVector inline, heap spill, erase, and non-trivial types") {
    core::SmallVector<std::string, 3> vec;
    CHECK(vec.empty());
    CHECK(vec.IsInline());
    CHECK(vec.capacity() == 3u);
    vec.push_back("one");
    vec.emplace_back("two");
    vec.push_back("three");
    CHECK(vec.IsInline());
    CHECK(vec.size() == 3u);

    // Spill onto heap.
    vec.push_back("four");
    CHECK_FALSE(vec.IsInline());
    CHECK(vec.size() == 4u);
    CHECK(vec.front() == "one");
    CHECK(vec.back() == "four");

    // Insert in middle and erase.
    vec.emplace(vec.begin() + 1, "inserted");
    CHECK(vec.size() == 5u);
    CHECK(vec[1] == "inserted");
    vec.erase(vec.begin() + 1);
    CHECK(vec.size() == 4u);
    CHECK(vec[1] == "two");

    core::SmallVector<std::string, 3> copy = vec;
    CHECK(copy == vec);
    core::SmallVector<std::string, 3> moved = std::move(copy);
    CHECK(moved == vec);
    // Re-assign moved-from vector to verify it remains reusable.
    moved.clear();
    CHECK(moved.empty());
    CHECK(moved.MaxSize() > 1000u);
}

TEST_CASE("containers: FixedVector zero-heap contract") {
    core::FixedVector<std::string, 3> vec;
    CHECK(vec.empty());
    CHECK(vec.capacity() == 3u);
    CHECK(vec.MaxSize() == 3u);
    CHECK(vec.TryPushBack("a"));
    CHECK(vec.TryEmplaceBack("b") != nullptr);
    CHECK(vec.TryPushBack("c"));
    CHECK(vec.Full());
    CHECK_FALSE(vec.TryPushBack("d"));
    CHECK(vec.size() == 3u);

    vec.erase(vec.begin() + 1);
    CHECK(vec.size() == 2u);
    CHECK(vec[0] == "a");
    CHECK(vec[1] == "c");
    vec.pop_back();
    CHECK(vec.back() == "a");
    vec.clear();
    CHECK(vec.empty());
}

TEST_CASE("containers: RingBuffer wraparound, overwrite, and iteration") {
    core::RingBuffer<i32, 3> rb;
    CHECK(rb.empty());
    CHECK(rb.capacity() == 3u);
    CHECK(rb.TryPushBack(1));
    CHECK(rb.TryPushBack(2));
    CHECK(rb.TryPushBack(3));
    CHECK(rb.Full());
    CHECK_FALSE(rb.TryPushBack(4));

    rb.PushOverwrite(4);
    CHECK(rb.size() == 3u);
    CHECK(rb.front() == 2);
    CHECK(rb.back() == 4);

    std::vector<i32> collected;
    for (const i32 v : rb) collected.push_back(v);
    CHECK(collected == std::vector<i32>{2, 3, 4});

    rb.PopFront();
    CHECK(rb.front() == 3);
    rb.clear();
    CHECK(rb.empty());
}

TEST_CASE("containers: BitSet ops, popcount, and bit iteration") {
    core::BitSet bits(130u, false);
    CHECK(bits.size() == 130u);
    CHECK(bits.None());
    CHECK_FALSE(bits.Any());

    bits.Set(0u);
    bits.Set(63u);
    bits.Set(64u);
    bits.Set(129u);
    CHECK(bits.contains(64u));
    CHECK_FALSE(bits.contains(65u));
    CHECK_FALSE(bits.contains(999u));
    CHECK(bits.Count() == 4u);

    std::vector<usize> set_indices;
    for (const usize idx : bits) set_indices.push_back(idx);
    CHECK(set_indices == std::vector<usize>{0u, 63u, 64u, 129u});

    bits.Flip(63u);
    CHECK_FALSE(bits.Test(63u));
    bits.Reset(0u);
    CHECK(bits.Count() == 2u);

    core::DynamicBitSet other(130u, true);
    CHECK(other.All());
    other &= bits;
    CHECK(other == bits);
    other.Reset();
    CHECK(other.None());
}

TEST_CASE("containers: StateMachine validated explicit transitions") {
    core::StateMachine<DoorState, DoorValidator> fsm{DoorState::Closed};
    CHECK(fsm.State() == DoorState::Closed);
    CHECK(fsm.TransitionCount() == 0u);
    CHECK_FALSE(fsm.CanTransition(DoorState::Open));
    CHECK_FALSE(fsm.TransitionTo(DoorState::Open));
    CHECK(fsm.State() == DoorState::Closed);

    REQUIRE(fsm.TransitionTo(DoorState::Opening));
    CHECK(fsm.Previous() == DoorState::Closed);
    CHECK(fsm.State() == DoorState::Opening);
    CHECK(fsm.TransitionCount() == 1u);

    fsm.Reset(DoorState::Closed);
    CHECK(fsm.State() == DoorState::Closed);
    CHECK(fsm.TransitionCount() == 0u);
}

TEST_CASE("containers: promoted SlotPool, SPSCRingBuffer, BoundedLRUCache, StringMap, Arena, TLSFPool") {
    core::SlotPool<i32> pool;
    const auto h1 = pool.emplace(10);
    const auto h2 = pool.emplace(20);
    CHECK(pool.size() == 2u);
    CHECK(pool.contains(h1));
    REQUIRE(pool.find(h2) != nullptr);
    CHECK(*pool.find(h2) == 20);
    i32 sum = 0;
    for (const i32 v : pool) sum += v;
    CHECK(sum == 30);
    CHECK(pool.erase(h1));
    CHECK(pool.size() == 1u);
    CHECK_FALSE(pool.contains(h1));

    core::SPSCRingBuffer<i32, 4> spsc;
    CHECK(spsc.empty());
    CHECK(spsc.emplace(42));
    CHECK_FALSE(spsc.empty());
    spsc.clear();
    CHECK(spsc.empty());

    core::BoundedLRUCache<i32, i32> lru{4u};
    CHECK(lru.emplace(1, 100));
    CHECK(lru.emplace(2, 200));
    CHECK(lru.size() == 2u);
    CHECK(lru.capacity() == 4u);
    CHECK(lru.begin()->first == 2);

    StringMap<i32> map;
    map.emplace("hp", 99);
    const StrView key = "hp";
    CHECK(map.contains(key));
    CHECK(map.find(key)->second == 99);

    StringSet set;
    set.emplace("fire");
    CHECK(set.contains(StrView{"fire"}));

    core::InlineArena<256> arena;
    CHECK(arena.empty());
    CHECK(arena.Alloc<i32>(4) != nullptr);
    CHECK(arena.size() > 0u);
    arena.clear();
    CHECK(arena.empty());

    core::TLSFPool tlsf{4096u};
    CHECK(tlsf.empty());
    void* p = tlsf.Alloc(128u);
    REQUIRE(p != nullptr);
    CHECK(tlsf.size() == 1u);
    tlsf.Free(p);
    CHECK(tlsf.empty());
}

} // namespace
