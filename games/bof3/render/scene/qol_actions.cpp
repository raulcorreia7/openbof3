#include "qol_actions.hpp"

#include <bof3/systems/party/post_battle_recovery.hpp>

#include <algorithm>

namespace bof3::extras {
namespace {

[[nodiscard]] bool ContainsMember(::core::Span<const CharacterId> list, CharacterId id) noexcept {
    return std::ranges::find(list, id) != list.end();
}

} // namespace

void SortInventory(party::Inventory& inventory) {
    std::ranges::stable_sort(inventory.stacks, [](const party::ItemStack& a, const party::ItemStack& b) noexcept {
        return a.item_id.hash < b.item_id.hash;
    });
    std::ranges::stable_sort(inventory.carried_unique_items, [&](UniqueItemId a, UniqueItemId b) noexcept {
        const auto* ua = inventory.FindUnique(a);
        const auto* ub = inventory.FindUnique(b);
        if (ua == nullptr || ub == nullptr) return ua != nullptr;
        if (ua->display_name != ub->display_name) return ua->display_name < ub->display_name;
        return ua->prototype_id.hash < ub->prototype_id.hash;
    });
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
