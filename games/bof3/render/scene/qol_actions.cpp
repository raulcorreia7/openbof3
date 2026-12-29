#include "qol_actions.hpp"

#include <bof3/assets/schema/content.hpp>
#include <bof3/extras/scaling_runtime.hpp>
#include <bof3/systems/battle/battle_roster.hpp>
#include <bof3/systems/party/inventory.hpp>
#include <bof3/systems/party/post_battle_recovery.hpp>
#include <bof3/systems/party/stats.hpp>
#include <engine/core/vfs/vfs.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <format>

namespace bof3::extras {
namespace {

[[nodiscard]] bool ContainsMember(::core::Span<const CharacterId> list, CharacterId id) noexcept {
    return std::ranges::find(list, id) != list.end();
}

struct SortKey {
    bool known = false;
    ::core::u32 category = 0u;
    ::core::StrView display_name{};
    ::core::u32 item_id = 0u;
    ::core::u64 hash = 0u;
};

[[nodiscard]] bool SortKeyLess(const SortKey& a, const SortKey& b) noexcept {
    if (a.known != b.known) return a.known;
    if (a.category != b.category) return a.category < b.category;
    if (a.display_name != b.display_name) return a.display_name < b.display_name;
    if (a.item_id != b.item_id) return a.item_id < b.item_id;
    return a.hash < b.hash;
}

} // namespace

void SortInventory(party::Inventory& inventory, const GameContent* content) {
    ankerl::unordered_dense::map<::core::u64, const Item*> lookup{};
    if (content != nullptr) {
        lookup.reserve(content->items.size() * 2u);
        for (const Item& item : content->items) {
            const ::core::StrID stack_key(std::format("item.{}.{}", item.category, item.id));
            lookup.try_emplace(stack_key.hash, &item);
            lookup.try_emplace(::core::StrID(item.name).hash, &item);
        }
    }
    const auto resolve_stack = [&](const party::ItemStack& s) noexcept -> SortKey {
        if (const auto it = lookup.find(s.item_id.hash); it != lookup.end()) {
            return SortKey{true, it->second->category, it->second->name, it->second->id, s.item_id.hash};
        }
        return SortKey{false, 0u, {}, 0u, s.item_id.hash};
    };
    std::ranges::stable_sort(inventory.stacks, [&](const party::ItemStack& a, const party::ItemStack& b) noexcept {
        return SortKeyLess(resolve_stack(a), resolve_stack(b));
    });
    const auto resolve_unique = [&](UniqueItemId id) noexcept -> SortKey {
        const auto* u = inventory.FindUnique(id);
        if (u == nullptr) return SortKey{false, ~0u, {}, ~0u, ~0ULL};
        if (const auto it = lookup.find(u->prototype_id.hash); it != lookup.end()) {
            return SortKey{true, it->second->category, u->display_name, it->second->id, u->prototype_id.hash};
        }
        return SortKey{true, ~0u, u->display_name, 0u, u->prototype_id.hash};
    };
    std::ranges::stable_sort(inventory.carried_unique_items, [&](UniqueItemId a, UniqueItemId b) noexcept {
        return SortKeyLess(resolve_unique(a), resolve_unique(b));
    });
}

void SortInventory(party::Inventory& inventory) {
    SortInventory(inventory, nullptr);
}

bool CanSwapPartyMember(const party::PartyRoster& roster, CharacterId candidate, party::PartyChangeMode mode) noexcept {
    if (mode == party::PartyChangeMode::Off || !candidate.Valid()) return false;
    const auto* ch = roster.Find(candidate);
    if (ch == nullptr) return false;
    if (!ContainsMember(roster.reserve_members, candidate)) return false;
    if (mode == party::PartyChangeMode::AnywhereAll) return true;
    return ch->condition.joined;
}

bool SwapPartyMemberAnywhere(party::PartyRoster& roster, CharacterId active_member, CharacterId candidate_member,
                             party::PartyChangeMode mode, party::PartySwapSpriteReload* out_reload,
                             const io::Vfs* vfs) {
    if (!CanSwapPartyMember(roster, candidate_member, mode)) return false;
    if (!party::SwapActiveReserve(roster, active_member, candidate_member)) return false;
    if (mode == party::PartyChangeMode::AnywhereAll) {
        if (auto* ch = roster.Find(candidate_member)) ch->condition.joined = true;
    }
    if (out_reload != nullptr) {
        out_reload->member = candidate_member;
        out_reload->sprite_loaded = vfs != nullptr && !out_reload->sprite_vfs_path.empty() &&
                                    vfs->Stat(out_reload->sprite_vfs_path).has_value();
        out_reload->palette_loaded = vfs != nullptr && !out_reload->palette_vfs_path.empty() &&
                                     vfs->Stat(out_reload->palette_vfs_path).has_value();
    }
    return true;
}

::core::i32 ComputePartyAverageLevel(const party::PartyRoster& roster) noexcept {
    ::core::i64 sum = 0;
    ::core::i64 count = 0;
    for (const CharacterId id : roster.active_members) {
        const auto* ch = roster.Find(id);
        if (ch == nullptr) continue;
        const ::core::i64 lvl = std::max<::core::i64>(1, ch->base.level > 0 ? ch->base.level : ch->stats.level);
        sum += lvl;
        ++count;
    }
    if (count <= 0) return 1;
    const ::core::i64 avg = std::max<::core::i64>(1, sum / count);
    return static_cast<::core::i32>(std::min<::core::i64>(avg, sim::scaling::kMaxLevelUnlocked));
}

::core::i32 ComputePartyAverageLevel(const battle::BattleRoster& roster,
                                     ::core::Span<const BattlerId> allies) noexcept {
    ::core::i64 sum = 0;
    ::core::i64 count = 0;
    for (const BattlerId id : allies) {
        const auto* actor = roster.Find(id);
        if (actor == nullptr) continue;
        const ::core::i64 lvl =
            std::max<::core::i64>(1, actor->base.level > 0 ? actor->base.level : actor->stats.level);
        sum += lvl;
        ++count;
    }
    if (count <= 0) return 1;
    const ::core::i64 avg = std::max<::core::i64>(1, sum / count);
    return static_cast<::core::i32>(std::min<::core::i64>(avg, sim::scaling::kMaxLevelUnlocked));
}

void ScaleEnemyAttributes(const ScalingRuntimeState& state, const Enemy& def, ::core::i32 party_avg_level, bool is_boss,
                          party::ComputedStats& attrs) noexcept {
    if (!state.IsActive()) return;
    ScaledEnemyStats stats{
        .level = attrs.level,
        .max_hp = attrs.max_hp,
        .max_ap = attrs.max_ap,
        .power = attrs.power,
        .defense = attrs.defense,
        .agility = attrs.agility,
        .intelligence = attrs.intelligence,
    };
    ScaleEnemyStatBlock(state, def, party_avg_level, is_boss, stats);
    attrs.level = stats.level;
    attrs.max_hp = stats.max_hp;
    attrs.max_ap = stats.max_ap;
    attrs.power = stats.power;
    attrs.defense = stats.defense;
    attrs.agility = stats.agility;
    attrs.intelligence = stats.intelligence;
}

} // namespace bof3::extras
