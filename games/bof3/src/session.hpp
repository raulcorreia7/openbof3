#pragma once

#include <bof3/rpg_systems.hpp>
#include <openbof3/sdk/host_bridge.hpp>

namespace bof3 {
inline constexpr u64 kHerb = 1;
inline constexpr u64 kSkillInk = 2;

struct MemberName {
    Str name;
};

// Retire all module-owned pools, relations and callbacks before unloading the module.
struct Session {
    engine::sim::SimWorld world;
    FieldArea area;
    PartyRoster roster;
    Inventory inventory;
    DragonGeneBank genes;
    SkillInkBank notes;
    MasterCatalog masters;
    ItemCatalog items;
    ShopStock shop;
    const engine::sim::PrototypeDb* prototypes = nullptr;
    const engine::sim::AreaGridPayload* grid = nullptr;
};
} // namespace bof3
