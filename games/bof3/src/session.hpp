#pragma once

#include <bof3/content.hpp>
#include <bof3/events.hpp>
#include <bof3/rpg_systems.hpp>
#include <bof3/scenario_dialogue_menus.hpp>
#include <engine/core/rng.hpp>
#include <openbof3/sdk/host_bridge.hpp>

#include <algorithm>
#include <array>

namespace bof3 {
inline constexpr u64 kHerb = 1;
inline constexpr u64 kSkillInk = 2;

// Keep existing diary identifiers for the five starter items.
inline constexpr u64 item_id(u32 category, u32 id) {
    if (category == 0 && id == 3) return kHerb;
    if (category == 0 && id == 88) return kSkillInk;
    if (category == 1 && id == 4) return 3;
    if (category == 2 && id == 2) return 4;
    if (category == 3 && id == 3) return 5;
    return ((static_cast<u64>(category) + 1) << 32u) | id;
}

// An alternate PL character shares its normal stats, name and equipment.
struct FieldAppearance {
    static constexpr u32 ryu_pajamas = 9;
    u32 character;
};

// STATUS.EMI records follow character IDs 0..6. The portrait sheet uses a different order.
inline Opt<u32> character_record(StrView name) {
    constexpr std::array<StrView, 8> members{"Ryu", "Nina", "Garr", "Teepo", "Rei", "Momo", "Peco", "Whelp"};
    const auto* const found = std::ranges::find(members, name);
    if (found == members.end()) return {};
    return static_cast<u32>(found - members.begin());
}

struct MemberName {
    // Keep the catalog name stable for equipment, actions, growth, portraits and sprites.
    Str name;
    Str alias{};
    [[nodiscard]] const Str& display() const { return alias.empty() ? name : alias; }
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
    FlagStore flags;
    ScenarioProgress progress;
    PlayClock clock;
    FadeState fade;
    SceneDispatch dispatch;
    FieldStory story;
    engine::core::RngHub rng{0xB0F3'0002ULL};
    u32 scene_lock_ticks = 0u;
    Span<const bof3::Ability> abilities{};
    Span<const bof3::Shop> stores{};
    Span<const bof3::Item> catalog{};
    const engine::sim::PrototypeDb* prototypes = nullptr;
    const bof3::FieldMap* grid = nullptr;

    Session() { bind_registry_context(); }

    // Expose domain resources through entt::registry::ctx() so stateless EnTT systems can
    // operate directly on entt::registry& without mutable globals or parameter sprawl.
    void bind_registry_context() {
        auto& ctx = world.registry().ctx();
        ctx.insert_or_assign(&area);
        ctx.insert_or_assign(&roster);
        ctx.insert_or_assign(&inventory);
        ctx.insert_or_assign(&genes);
        ctx.insert_or_assign(&notes);
        ctx.insert_or_assign(&masters);
        ctx.insert_or_assign(&items);
        ctx.insert_or_assign(&shop);
        ctx.insert_or_assign(&flags);
        ctx.insert_or_assign(&progress);
        ctx.insert_or_assign(&clock);
        ctx.insert_or_assign(&fade);
        ctx.insert_or_assign(&dispatch);
        ctx.insert_or_assign(&story);
        ctx.insert_or_assign(&rng);
    }

    void reset_campaign() {
        flags = {};
        progress = {};
        clock = {};
        fade = {};
        dispatch = {};
        story = {};
        rng.reseed(0xB0F3'0002ULL);
        scene_lock_ticks = 0u;
    }

    void set_chapter(u32 chapter) {
        const u32 previous = progress.chapter_index;
        progress.chapter_index = chapter;
        story.chapter = chapter;
        if (previous != chapter) {
            world.dispatcher().trigger(ChapterChangedEvent{previous, chapter});
        }
    }
};
} // namespace bof3
