#include <engine/core/memory/gameplay_tags.hpp>
#include <engine/core/memory/mod_bag.hpp>
#include <engine/core/memory/slot_map.hpp>
#include <engine/core/rules/attribute_set.hpp>
#include <engine/core/scalars.hpp>
#include <engine/sim/runtime.hpp>

#include <iostream>
#include <nanobench.h>
#include <vector>

namespace {

using namespace core;
using namespace core::literals;

struct BenchActor {
    Vec3 position{0.0f};
    Vec3 velocity{1.0f, 0.0f, 0.5f};
    i64 hp = 1000;
    u32 flags = 1u;
};

struct BenchActorTag {};

} // namespace

void BenchSlotMap(ankerl::nanobench::Bench& bench) {
    constexpr usize kCount = 4096u;
    core::memory::SlotMap<BenchActor, BenchActorTag> actors;
    std::vector<core::memory::SlotHandle<BenchActorTag>> handles;
    handles.reserve(kCount);
    for (usize i = 0; i < kCount; ++i) {
        handles.push_back(actors.Emplace(BenchActor{Vec3{static_cast<f32>(i), 0.0f, 0.0f}}));
    }

    bench.title("SlotMap + ModBag + GameplayTag").unit("op").warmup(50).minEpochIterations(500);

    bench.run("SlotMap<Actor> dense iterate 4096", [&] {
        f32 acc = 0.0f;
        for (BenchActor& a : actors.Values()) {
            a.position += a.velocity * 0.016f;
            acc += a.position.x;
        }
        ankerl::nanobench::doNotOptimizeAway(acc);
    });

    bench.run("SlotMap<Actor> handle lookup 4096", [&] {
        i64 sum = 0;
        for (const auto h : handles) {
            if (const BenchActor* a = actors.Find(h)) sum += a->hp;
        }
        ankerl::nanobench::doNotOptimizeAway(sum);
    });

    core::memory::ModBag bag;
    bag.SetInt("bof3.mod", "score", 42);
    bag.Set("bof3.mod", "scale", core::memory::ModValue{1.5});
    bench.run("ModBag Find lookup", [&] {
        const auto* v = bag.Find("bof3.mod", "score");
        ankerl::nanobench::doNotOptimizeAway(v);
    });

    core::memory::TagSet tags;
    tags.Add("State.Debuff.Stun");
    tags.Add("Element.Fire");
    const core::StrID prefix{"State.Debuff"};
    bench.run("TagSet MatchesPrefix", [&] {
        const bool hit = tags.HasPrefix(prefix);
        ankerl::nanobench::doNotOptimizeAway(hit);
    });
}
