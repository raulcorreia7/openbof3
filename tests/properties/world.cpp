#include <engine/core/memory/gameplay_tags.hpp>
#include <engine/core/memory/mod_bag.hpp>
#include <engine/core/memory/slot_map.hpp>
#include <engine/sim/rewind.hpp>

#include "trial.hpp"

#include <array>
#include <cstring>
#include <vector>

namespace {

using namespace core;
using namespace core::literals;

struct PropActor {
    i64 hp = 0;
    u32 tag = 0u;
};

struct PropActorTag {};

} // namespace

namespace properties {

void CheckWorld(Random& rng) {
    core::memory::SlotMap<PropActor, PropActorTag> actors;
    std::vector<core::memory::SlotHandle<PropActorTag>> live;
    std::vector<core::memory::SlotHandle<PropActorTag>> stale;
    core::memory::ModBag bag;
    sim::RewindBuffer rewind{sim::RewindConfig{.capacity = 16u}};

    constexpr u64 kSteps = 64u;
    for (u64 i = 0u; i < kSteps; ++i) {
        const u32 action = static_cast<u32>(rng.NextU64() % 4u);
        if (action <= 1u || live.empty()) {
            const i64 hp = static_cast<i64>(rng.NextU64() % 100000u);
            const auto h = actors.Emplace(PropActor{hp, static_cast<u32>(i)});
            Check(actors.Contains(h), "inserted handle must be live");
            Check(actors.Find(h) != nullptr && actors.Find(h)->hp == hp, "inserted payload must match");
            live.push_back(h);
        } else if (action == 2u) {
            const auto idx = static_cast<usize>(rng.NextU64() % live.size());
            const auto h = live[idx];
            Check(actors.Erase(h), "live handle erase must succeed");
            Check(!actors.Contains(h), "erased handle must not be live");
            stale.push_back(h);
            live[idx] = live.back();
            live.pop_back();
        } else {
            const i64 v = static_cast<i64>(rng.NextU64() & 0xFFFFu);
            bag.SetInt("prop.mod", "counter", v);
            const auto* got = bag.Find("prop.mod", "counter");
            Check(got != nullptr && std::holds_alternative<i64>(*got) && std::get<i64>(*got) == v,
                  "ModBag int round-trip");
        }

        if (!stale.empty()) {
            const auto old_h = stale[static_cast<usize>(rng.NextU64() % stale.size())];
            Check(!actors.Contains(old_h), "stale handle must remain invalid");
            Check(actors.Find(old_h) == nullptr, "stale handle lookup must return null");
        }

        if ((i & 7u) == 0u) {
            std::array<byte, sizeof(u64)> payload{};
            std::memcpy(payload.data(), &i, sizeof(u64));
            Check(rewind.PushBytes(i + 1u, 1u, payload), "RewindBuffer push must succeed");
        }
    }
    Check(actors.Size() == live.size(), "SlotMap size must match live set");
}

} // namespace properties
