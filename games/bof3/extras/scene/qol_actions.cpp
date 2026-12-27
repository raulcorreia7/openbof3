#include <bof3/extras/scene/qol_actions.hpp>
#include <bof3/systems/party/post_battle_recovery.hpp>

#include <algorithm>

namespace bof3::extras {
namespace {

bool VectorContainsEntity(::core::Span<const sim::Entity> list, sim::Entity e) noexcept {
    return std::ranges::find(list, e) != list.end();
}

} // namespace

void SortInventory(party::Inventory& inventory, const sim::EntityStore* reg) {
    std::ranges::stable_sort(inventory.stacks, [](const party::ItemStack& a, const party::ItemStack& b) noexcept {
        return a.item_id.hash < b.item_id.hash;
    });
    if (reg != nullptr) {
        std::ranges::stable_sort(inventory.unique_items, [&](sim::Entity a, sim::Entity b) noexcept {
            const auto* ua = reg->try_get<party::UniqueItem>(a);
            const auto* ub = reg->try_get<party::UniqueItem>(b);
            if (ua == nullptr || ub == nullptr) return ua != nullptr;
            if (ua->display_name != ub->display_name) return ua->display_name < ub->display_name;
            return ua->prototype_id.hash < ub->prototype_id.hash;
        });
    }
}

bool CanSwapPartyMember(const sim::EntityStore& reg, const party::PartyRoster& roster, sim::Entity candidate,
                        party::PartyChangeMode mode) noexcept {
    if (mode == party::PartyChangeMode::Off || candidate == sim::kNullEntity || !reg.valid(candidate)) return false;
    if (!VectorContainsEntity(roster.reserve_members, candidate)) return false;
    if (mode == party::PartyChangeMode::AnywhereAll) return true;
    const auto* cond = reg.try_get<party::PartyCondition>(candidate);
    return cond != nullptr && cond->joined;
}

bool SwapPartyMemberAnywhere(sim::EntityStore& reg, party::PartyRoster& roster, sim::Entity active_member,
                             sim::Entity candidate_member, party::PartyChangeMode mode,
                             party::PartySwapSpriteReload* out_reload, const io::Vfs* vfs) {
    if (!CanSwapPartyMember(reg, roster, candidate_member, mode)) return false;
    if (!party::SwapActiveReserve(roster, active_member, candidate_member)) return false;
    if (mode == party::PartyChangeMode::AnywhereAll) {
        if (auto* cond = reg.try_get<party::PartyCondition>(candidate_member)) cond->joined = true;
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

::core::i32 ComputePartyAverageLevel(const sim::EntityStore& reg, ::core::Span<const sim::Entity> party) noexcept {
    ::core::i64 sum = 0;
    ::core::i64 count = 0;
    for (const sim::Entity member : party) {
        if (member == sim::kNullEntity || !reg.valid(member)) continue;
        ::core::i64 lvl = 1;
        if (const auto* base = reg.try_get<party::BaseAttributes>(member)) {
            lvl = std::max<::core::i64>(1, base->level);
        } else if (const auto* res = reg.try_get<party::ResolvedAttributes>(member)) {
            lvl = std::max<::core::i64>(1, res->level);
        }
        sum += lvl;
        ++count;
    }
    if (count <= 0) return 1;
    const ::core::i64 avg = std::max<::core::i64>(1, sum / count);
    return static_cast<::core::i32>(std::min<::core::i64>(avg, sim::scaling::kMaxLevelUnlocked));
}

void ScaleEnemyAttributes(const ScalingRuntimeState& state, const Enemy& def, ::core::i32 party_avg_level, bool is_boss,
                          party::ResolvedAttributes& attrs) noexcept {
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
