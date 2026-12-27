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
#include <engine/core/rules/pipeline.hpp>

#include <array>
#include <doctest/doctest.h>
#include <string>
#include <vector>

namespace {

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
    moved.clear();
    CHECK(moved.empty());
    CHECK(moved.MaxSize() > 1000u);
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

TEST_CASE("containers: SPSCRingBuffer, BoundedLRUCache, StringMap, and buffer Arena") {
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

    alignas(16) std::array<byte, 256> backing{};
    core::memory::Arena arena{MutByteSpan{backing}};
    CHECK(arena.empty());
    CHECK(arena.Push<i32>(4) != nullptr);
    CHECK(arena.size() > 0u);
    arena.clear();
    CHECK(arena.empty());
}

TEST_CASE("containers: SlotMap generational safety and swap-and-pop stability") {
    struct ActorTag {};
    core::memory::SlotMap<i64, ActorTag> map;
    map.Reserve(4u);

    const auto a = map.Insert(10);
    const auto b = map.Insert(20);
    const auto c = map.Insert(30);
    CHECK(map.Size() == 3u);
    CHECK(map.Contains(a));
    CHECK(*map.Find(b) == 20);

    // Erase middle element; last element moves into its dense slot, preserving handle validity.
    CHECK(map.Erase(b));
    CHECK_FALSE(map.Contains(b));
    CHECK(map.Find(b) == nullptr);
    CHECK(map.Size() == 2u);
    CHECK(*map.Find(a) == 10);
    CHECK(*map.Find(c) == 30);

    // Reusing freed slot increments generation so stale handle b stays invalid (ABA safe).
    const auto d = map.Insert(40);
    CHECK(d.index == b.index);
    CHECK(d.generation != b.generation);
    CHECK_FALSE(map.Contains(b));
    CHECK(*map.Find(d) == 40);

    const auto roundtrip = core::memory::SlotHandle<ActorTag>::FromRaw(d.Raw());
    CHECK(roundtrip == d);

    map.Clear();
    CHECK(map.Empty());
    CHECK_FALSE(map.Contains(a));
    CHECK_FALSE(map.Contains(c));
    CHECK_FALSE(map.Contains(d));
}

TEST_CASE("containers: GameplayTag and TagSet hierarchical prefix queries") {
    core::memory::TagSet tags;
    tags.Add("State.Debuff.Stun");
    tags.Add("State.Debuff.Poison");
    tags.Add("Ability.Spell.Fire");

    CHECK(tags.Size() == 3u);
    CHECK(tags.HasExact("State.Debuff.Stun"));
    CHECK_FALSE(tags.HasExact("State.Debuff"));
    CHECK(tags.HasPrefix("State"));
    CHECK(tags.HasPrefix("State.Debuff"));
    CHECK(tags.HasPrefix("State.Debuff.Stun"));

    // Removing one sibling leaves parent prefix intact; removing both clears it.
    CHECK(tags.Remove("State.Debuff.Stun"));
    CHECK_FALSE(tags.HasExact("State.Debuff.Stun"));
    CHECK(tags.HasPrefix("State.Debuff"));
    CHECK(tags.Remove("State.Debuff.Poison"));
    CHECK_FALSE(tags.HasPrefix("State.Debuff"));
    CHECK_FALSE(tags.HasPrefix("State"));
    CHECK(tags.HasPrefix("Ability"));

    const std::array<core::StrID, 2> need{core::StrID{"Ability.Spell"}, core::StrID{"Ability"}};
    CHECK(tags.HasAll(need));
    CHECK(tags.HasAny(need));
}

TEST_CASE("containers: ModBag namespace isolation, sorted saves, and 53-bit script clamp") {
    core::memory::ModBag bag;
    bag.Set("mod_b", "flag", true);
    bag.Set("mod_a", "note", Str{"hello"});
    bag.SetScriptInt("mod_a", "huge", core::memory::kScriptSafeIntMax + 999);
    bag.SetScriptInt("mod_a", "tiny", core::memory::kScriptSafeIntMin - 999);

    REQUIRE(bag.Find("mod_a", "huge") != nullptr);
    CHECK(std::get<i64>(*bag.Find("mod_a", "huge")) == core::memory::kScriptSafeIntMax);
    CHECK(std::get<i64>(*bag.Find("mod_a", "tiny")) == core::memory::kScriptSafeIntMin);
    CHECK(bag.Find("mod_b", "huge") == nullptr);

    const auto sorted = bag.SortedEntries();
    REQUIRE(sorted.size() == 4u);
    CHECK(sorted[0].mod_id == "mod_a");
    CHECK(sorted[0].key == "huge");
    CHECK(sorted[3].mod_id == "mod_b");
    CHECK(sorted[3].key == "flag");

    CHECK(bag.ClearMod("mod_a"));
    CHECK(bag.ModCount() == 1u);
    bag.Clear();
    CHECK(bag.Empty());
}

TEST_CASE("rules: AttributeSet modifier stacking, duration expiry, override, and bounds") {
    using core::rules::AttributeBounds;
    using core::rules::AttributeModifier;
    using core::rules::AttributeSet;
    using core::rules::DurationPolicy;
    using core::rules::kModifierScaleUnit;
    using core::rules::ModifierOp;

    const core::StrID stat_pwr{"stat.pwr"};
    const core::StrID src_sword{"equip.sword"};
    const core::StrID src_buff{"buff.might"};

    AttributeSet attrs;
    attrs.AddModifier({src_sword, stat_pwr, ModifierOp::FlatAdd, DurationPolicy::Permanent, 20});
    attrs.AddModifier({src_buff, stat_pwr, ModifierOp::PercentAdd, DurationPolicy::Turns, 5000, 2u}); // +50%
    attrs.AddModifier({src_buff, stat_pwr, ModifierOp::Multiply, DurationPolicy::Encounter, 12000});  // x1.2

    // (100 + 20) * 1.5 * 1.2 = 216
    CHECK(attrs.Resolve(stat_pwr, 100) == 216);
    CHECK(attrs.Resolve(stat_pwr, 100, AttributeBounds{true, 0, 150}) == 150);

    // Override beats Base+Flat+Pct+Mult until removed.
    const core::StrID src_curse{"curse.fixed"};
    attrs.AddModifier({src_curse, stat_pwr, ModifierOp::Override, DurationPolicy::Turns, 77, 1u, 10});
    CHECK(attrs.Resolve(stat_pwr, 100) == 77);
    CHECK(attrs.AdvanceTurn() == 1u); // curse expires; might drops to 1 turn left
    CHECK(attrs.Resolve(stat_pwr, 100) == 216);
    CHECK(attrs.ClearEncounterModifiers() == 2u);
    CHECK(attrs.Resolve(stat_pwr, 100) == 120);
    CHECK(attrs.RemoveBySource(src_sword) == 1u);
    CHECK(attrs.Resolve(stat_pwr, 100) == 100);
}

TEST_CASE("rules: RulePipeline Before cancel, Override replace, Modify, and After ordering") {
    struct EvalCtx {
        i64 damage = 0;
        std::vector<StrView> log{};
    };
    core::rules::RulePipeline<EvalCtx> pipe;
    pipe.AddHook(core::StrID{"mod.a"}, core::rules::HookPhase::After, 0, [](EvalCtx& c) {
        c.log.emplace_back("after");
        return true;
    });
    pipe.AddHook(core::StrID{"mod.a"}, core::rules::HookPhase::Modify, 20, [](EvalCtx& c) {
        c.damage += 15;
        c.log.emplace_back("modify_late");
        return true;
    });
    pipe.AddHook(core::StrID{"mod.b"}, core::rules::HookPhase::Modify, 10, [](EvalCtx& c) {
        c.damage *= 2;
        c.log.emplace_back("modify_early");
        return true;
    });

    EvalCtx ctx{};
    const auto out = pipe.Execute(ctx, [](EvalCtx& c) {
        c.damage = 50;
        c.log.emplace_back("default");
    });
    CHECK(out == core::rules::PipelineOutcome::Completed);
    CHECK(ctx.damage == 115);
    CHECK(ctx.log == std::vector<StrView>{"default", "modify_early", "modify_late", "after"});

    pipe.AddHook(core::StrID{"mod.ovr"}, core::rules::HookPhase::Override, 0, [](EvalCtx& c) {
        c.damage = 10;
        c.log.emplace_back("override");
        return true;
    });
    EvalCtx ctx2{};
    CHECK(pipe.Execute(ctx2, [](EvalCtx& c) { c.damage = 50; }) == core::rules::PipelineOutcome::Overridden);
    CHECK(ctx2.damage == 35);

    pipe.AddHook(core::StrID{"mod.cancel"}, core::rules::HookPhase::Before, 0, [](EvalCtx&) { return false; });
    EvalCtx ctx3{};
    CHECK(pipe.Execute(ctx3, [](EvalCtx& c) { c.damage = 50; }) == core::rules::PipelineOutcome::Cancelled);
    CHECK(ctx3.damage == 0);
}

} // namespace
