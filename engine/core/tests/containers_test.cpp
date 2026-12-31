#include <engine/core/memory/arena.hpp>
#include <engine/core/memory/dynamic_bitset.hpp>
#include <engine/core/memory/gameplay_tags.hpp>
#include <engine/core/memory/lru_cache.hpp>
#include <engine/core/memory/mod_bag.hpp>
#include <engine/core/memory/slot_map.hpp>
#include <engine/core/memory/small_vector.hpp>
#include <engine/core/memory/spsc_ring.hpp>
#include <engine/core/memory/string_map.hpp>
#include <engine/core/rules/attribute_set.hpp>

#include <array>
#include <atomic>
#include <doctest/doctest.h>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

namespace {

using namespace core;

struct TrackedObj {
    static inline int live = 0;
    static inline int fail_after = -1;
    int val = 0;
    static void Tick() {
        if (fail_after == 0) throw std::runtime_error("boom");
        if (fail_after > 0) --fail_after;
    }
    explicit TrackedObj(int v = 0) : val(v) {
        Tick();
        ++live;
    }
    TrackedObj(const TrackedObj& o) : val(o.val) {
        Tick();
        ++live;
    }
    TrackedObj(TrackedObj&& o) noexcept(false) : val(o.val) {
        Tick();
        ++live;
    } // NOLINT
    TrackedObj& operator=(const TrackedObj&) = default;
    TrackedObj& operator=(TrackedObj&&) = default;
    ~TrackedObj() noexcept { --live; }
};

TEST_CASE("containers: SmallVector inline, heap spill, exception leak safety, and self-append") {
    SmallVector<std::string, 3> vec;
    CHECK((vec.empty() && vec.IsInline() && vec.capacity() == 3u));
    vec.push_back("one");
    vec.emplace_back("two");
    vec.push_back("three");
    CHECK((vec.IsInline() && vec.size() == 3u));
    vec.push_back("four");
    CHECK((!vec.IsInline() && vec.size() == 4u && vec.front() == "one" && vec.back() == "four"));
    vec.emplace(vec.begin() + 1, "inserted");
    CHECK((vec.size() == 5u && vec[1] == "inserted"));
    vec.erase(vec.begin() + 1);
    CHECK((vec.size() == 4u && vec[1] == "two"));
    auto copy = vec;
    CHECK(copy == vec);
    auto moved = std::move(copy);
    CHECK(moved == vec);
    moved.clear();
    CHECK((moved.empty() && moved.MaxSize() > 1000u));

    SmallVector<u64, 2> caps;
    CHECK_THROWS_AS(caps.reserve(caps.MaxSize() + 1u), std::length_error);

    // Exception leak safety.
    TrackedObj::live = 0;
    TrackedObj::fail_after = -1;
    {
        TrackedObj seed{7};
        TrackedObj::fail_after = 2;
        CHECK_THROWS_AS((SmallVector<TrackedObj, 2>(5u, seed)), std::runtime_error);
        CHECK(TrackedObj::live == 1);
        TrackedObj::fail_after = -1;
        SmallVector<TrackedObj, 2> tv;
        tv.emplace_back(1);
        tv.emplace_back(2);
        CHECK(TrackedObj::live == 3);
        TrackedObj::fail_after = 1;
        CHECK_THROWS_AS(tv.reserve(8u), std::runtime_error);
        CHECK((tv.size() == 2u && tv[0].val == 1 && tv[1].val == 2 && TrackedObj::live == 3));
        TrackedObj::fail_after = 1;
        CHECK_THROWS_AS((SmallVector<TrackedObj, 2>(tv)), std::runtime_error);
        CHECK(TrackedObj::live == 3);
        TrackedObj::fail_after = 1;
        CHECK_THROWS_AS(tv.append(std::span<const TrackedObj>{tv.data(), tv.size()}), std::runtime_error);
        CHECK((tv.size() == 2u && TrackedObj::live == 3));
    }
    TrackedObj::fail_after = -1;
    CHECK(TrackedObj::live == 0);

    // Self-aliasing push/emplace/append/resize.
    const std::string la(64u, 'A');
    const std::string lb(64u, 'B');
    SmallVector<std::string, 2> self;
    self.push_back(la);
    self.push_back(lb);
    REQUIRE(self.IsInline());
    self.push_back(self[0]);
    CHECK((!self.IsInline() && self.size() == 3u && self[0] == la && self[1] == lb && self[2] == la));
    while (self.size() < self.capacity()) self.push_back(self[0]);
    const usize prev = self.size();
    self.emplace_back(self[1]);
    CHECK((self.size() == prev + 1u && self.back() == lb));
    const std::vector<std::string> snap(self.begin(), self.end());
    self.append(std::span<const std::string>{self.data(), self.size()});
    REQUIRE(self.size() == snap.size() * 2u);
    for (usize i = 0u; i < snap.size(); ++i) CHECK((self[i] == snap[i] && self[i + snap.size()] == snap[i]));
    const usize target = self.capacity() + 5u;
    self.resize(target, self[0]);
    CHECK((self.size() == target && self.back() == la));
}

TEST_CASE("containers: BitSet, LRU, StringMap, Arena, SlotMap, TagSet, ModBag") {
    // BitSet.
    BitSet bits(130u, false);
    CHECK((bits.size() == 130u && bits.None() && !bits.Any()));
    for (const usize idx : {usize{0}, usize{63}, usize{64}, usize{129}}) bits.Set(idx);
    CHECK((bits.contains(64u) && !bits.contains(65u) && !bits.contains(999u) && bits.Count() == 4u));
    std::vector<usize> set_idx;
    for (const usize idx : bits) set_idx.push_back(idx);
    CHECK(set_idx == std::vector<usize>{0u, 63u, 64u, 129u});
    bits.Flip(63u);
    bits.Reset(0u);
    CHECK((!bits.Test(63u) && bits.Count() == 2u));
    DynamicBitSet other(130u, true);
    CHECK(other.All());
    other &= bits;
    CHECK(other == bits);
    other.Reset();
    CHECK(other.None());
    bits.Set();
    CHECK(bits.All());

    // BoundedLRUCache, StringMap/Set, buffer Arena.
    BoundedLRUCache<i32, i32> lru{4u};
    CHECK((lru.emplace(1, 100) && lru.emplace(2, 200) && lru.size() == 2u && lru.capacity() == 4u &&
           lru.begin()->first == 2));
    StringMap<i32> smap;
    smap.emplace("hp", 99);
    CHECK((smap.contains(StrView{"hp"}) && smap.find(StrView{"hp"})->second == 99));
    StringSet sset;
    sset.emplace("fire");
    CHECK(sset.contains(StrView{"fire"}));
    alignas(16) std::array<byte, 256> backing{};
    memory::Arena arena{MutByteSpan{backing}};
    CHECK((arena.empty() && arena.Push<i32>(4) != nullptr && !arena.empty()));
    arena.clear();
    CHECK(arena.empty());

    // SlotMap generational safety.
    struct ActorTag {};
    memory::SlotMap<i64, ActorTag> slot_map;
    slot_map.Reserve(4u);
    const auto a = slot_map.Insert(10);
    const auto b = slot_map.Insert(20);
    const auto c = slot_map.Insert(30);
    CHECK((slot_map.Size() == 3u && slot_map.Contains(a) && *slot_map.Find(b) == 20));
    CHECK((slot_map.Erase(b) && !slot_map.Contains(b) && slot_map.Find(b) == nullptr && slot_map.Size() == 2u &&
           *slot_map.Find(a) == 10 && *slot_map.Find(c) == 30));
    const auto d = slot_map.Insert(40);
    CHECK((d.index == b.index && d.generation != b.generation && !slot_map.Contains(b) && *slot_map.Find(d) == 40));
    CHECK(memory::SlotHandle<ActorTag>::FromRaw(d.Raw()) == d);
    slot_map.Clear();
    CHECK((slot_map.Empty() && !slot_map.Contains(a) && !slot_map.Contains(c) && !slot_map.Contains(d)));

    // GameplayTag / TagSet.
    memory::TagSet tags;
    tags.Add("State.Debuff.Stun");
    tags.Add("State.Debuff.Poison");
    tags.Add("Ability.Spell.Fire");
    CHECK((tags.Size() == 3u && tags.HasExact("State.Debuff.Stun") && !tags.HasExact("State.Debuff") &&
           tags.HasPrefix("State") && tags.HasPrefix("State.Debuff") && tags.HasPrefix("State.Debuff.Stun")));
    CHECK((tags.Remove("State.Debuff.Stun") && !tags.HasExact("State.Debuff.Stun") && tags.HasPrefix("State.Debuff")));
    CHECK((tags.Remove("State.Debuff.Poison") && !tags.HasPrefix("State.Debuff") && !tags.HasPrefix("State") &&
           tags.HasPrefix("Ability")));
    const std::array<StrID, 2> need{StrID{"Ability.Spell"}, StrID{"Ability"}};
    CHECK((tags.HasAll(need) && tags.HasAny(need)));

    // ModBag isolation, sorted saves, 53-bit clamp.
    memory::ModBag bag;
    bag.Set("mod_b", "flag", true);
    bag.Set("mod_a", "note", Str{"hello"});
    bag.SetScriptInt("mod_a", "huge", memory::kScriptSafeIntMax + 999);
    bag.SetScriptInt("mod_a", "tiny", memory::kScriptSafeIntMin - 999);
    REQUIRE(bag.Find("mod_a", "huge") != nullptr);
    CHECK((std::get<i64>(*bag.Find("mod_a", "huge")) == memory::kScriptSafeIntMax &&
           std::get<i64>(*bag.Find("mod_a", "tiny")) == memory::kScriptSafeIntMin &&
           bag.Find("mod_b", "huge") == nullptr));
    const auto sorted = bag.SortedEntries();
    REQUIRE(sorted.size() == 4u);
    CHECK((sorted[0].mod_id == "mod_a" && sorted[0].key == "huge" && sorted[3].mod_id == "mod_b" &&
           sorted[3].key == "flag"));
    CHECK((bag.ClearMod("mod_a") && bag.ModCount() == 1u));
    bag.Clear();
    CHECK(bag.Empty());
}

TEST_CASE("rules: AttributeSet modifier stacking, duration expiry, override, and saturation") {
    using namespace core::rules;
    const StrID pwr{"stat.pwr"};
    const StrID sword{"equip.sword"};
    const StrID buff{"buff.might"};
    const StrID curse{"curse.fixed"};
    AttributeSet attrs;
    attrs.AddModifier({sword, pwr, ModifierOp::FlatAdd, DurationPolicy::Permanent, 20});
    attrs.AddModifier({buff, pwr, ModifierOp::PercentAdd, DurationPolicy::Turns, 5000, 2u});
    attrs.AddModifier({buff, pwr, ModifierOp::Multiply, DurationPolicy::Encounter, 12000});
    CHECK(attrs.Resolve(pwr, 100) == 216);
    CHECK(attrs.Resolve(pwr, 100, AttributeBounds{true, 0, 150}) == 150);
    attrs.AddModifier({curse, pwr, ModifierOp::Override, DurationPolicy::Turns, 77, 1u, 10});
    CHECK(attrs.Resolve(pwr, 100) == 77);
    CHECK((attrs.AdvanceTurn() == 1u && attrs.Resolve(pwr, 100) == 216));
    CHECK((attrs.ClearEncounterModifiers() == 2u && attrs.Resolve(pwr, 100) == 120));
    CHECK((attrs.RemoveBySource(sword) == 1u && attrs.Resolve(pwr, 100) == 100));

    constexpr i64 kMax = std::numeric_limits<i64>::max();
    constexpr i64 kMin = std::numeric_limits<i64>::min();
    attrs.Clear();
    attrs.AddModifier({sword, pwr, ModifierOp::FlatAdd, DurationPolicy::Permanent, kMax});
    CHECK(attrs.Resolve(pwr, 10) == kMax);
    attrs.Clear();
    attrs.AddModifier({sword, pwr, ModifierOp::FlatAdd, DurationPolicy::Permanent, kMin});
    CHECK(attrs.Resolve(pwr, -10) == kMin);
    attrs.Clear();
    attrs.AddModifier({sword, pwr, ModifierOp::PercentAdd, DurationPolicy::Permanent, kMax});
    attrs.AddModifier({buff, pwr, ModifierOp::PercentAdd, DurationPolicy::Permanent, kMax});
    CHECK(attrs.Resolve(pwr, 100) > 0);
    attrs.Clear();
    attrs.AddModifier({sword, pwr, ModifierOp::Multiply, DurationPolicy::Permanent, kModifierScaleUnit});
    CHECK(attrs.Resolve(pwr, kMax) == kMax);
    attrs.Clear();
    attrs.AddModifier({sword, pwr, ModifierOp::Multiply, DurationPolicy::Permanent, kMin});
    attrs.AddModifier({buff, pwr, ModifierOp::Multiply, DurationPolicy::Permanent, -1});
    CHECK(attrs.Resolve(pwr, kMax) >= 0);
}

TEST_CASE("spsc_ring: boundaries, wrap-around FIFO, and two-thread ordering") {
    static_assert(
        !std::is_copy_constructible_v<SPSCRingBuffer<u32, 4>> && !std::is_copy_assignable_v<SPSCRingBuffer<u32, 4>> &&
        !std::is_move_constructible_v<SPSCRingBuffer<u32, 4>> && !std::is_move_assignable_v<SPSCRingBuffer<u32, 4>>);
    SPSCRingBuffer<u32, 4> small;
    CHECK((small.capacity() == 3u && small.empty() && small.FreeSpace() == 3u));
    CHECK((small.emplace(42u) && !small.empty()));
    small.clear();
    CHECK(small.empty());
    u32 out = 0xDEADBEEFu;
    CHECK((!small.Pop(out) && out == 0xDEADBEEFu));
    CHECK((small.Push(10u) && small.Push(20u) && small.Push(30u) && !small.Push(40u)));
    CHECK((small.size() == 3u && small.FreeSpace() == 0u));
    for (const u32 exp : {10u, 20u, 30u}) {
        REQUIRE(small.Pop(out));
        CHECK(out == exp);
    }
    CHECK((!small.Pop(out) && out == 30u && small.empty() && small.FreeSpace() == 3u));

    SPSCRingBuffer<u32, 8> wrap;
    u32 npush = 0u;
    u32 npop = 0u;
    for (u32 step = 0u; step < 1000u; ++step) {
        if (wrap.Push(npush))
            ++npush;
        else
            CHECK(wrap.FreeSpace() == 0u);
        CHECK((wrap.size() == npush - npop && wrap.FreeSpace() == 7u - (npush - npop)));
        if (step % 2u == 1u) {
            if (wrap.Pop(out))
                CHECK(out == npop++);
            else
                CHECK(wrap.size() == 0u);
        }
    }
    while (wrap.Pop(out)) CHECK(out == npop++);
    CHECK((npop == npush && npush > 7u && wrap.empty()));

    struct Payload {
        u32 seq = 0u, chk = 0u;
    };
    constexpr u32 kTotal = 200000u;
    SPSCRingBuffer<Payload, 64> ring;
    std::atomic<bool> done{false};
    std::thread prod([&] {
        for (u32 s = 0u; s < kTotal; ++s) {
            while (!ring.Push({s, s ^ 0xA5A5A5A5u})) std::this_thread::yield();
        }
        done.store(true, std::memory_order_release);
    });
    u32 exp = 0u;
    bool ok = true;
    Payload p{};
    while (exp < kTotal) {
        if (!ring.Pop(p)) {
            if (done.load(std::memory_order_acquire)) {
                if (!ring.Pop(p)) break;
            } else {
                std::this_thread::yield();
                continue;
            }
        }
        if (p.seq != exp || p.chk != (exp ^ 0xA5A5A5A5u)) {
            ok = false;
            break;
        }
        ++exp;
    }
    prod.join();
    CHECK((ok && exp == kTotal && ring.empty()));
}

} // namespace
