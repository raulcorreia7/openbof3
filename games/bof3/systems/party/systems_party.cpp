#include <bof3/systems/party/party.hpp>
#include <bof3/systems/party/post_battle_recovery.hpp>

#include <algorithm>

namespace bof3::party {

namespace {

using namespace core::literals;

constexpr core::StrID kDragonSpliceSource = "bof3.dragon_splice"_id;

[[nodiscard]] bool VectorContainsEntity(const core::SmallVector<sim::Entity, kInlineRosterCapacity>& list,
                                        sim::Entity target) noexcept {
    return std::ranges::find(list, target) != list.end();
}

[[nodiscard]] bool VectorContainsId(const core::SmallVector<core::StrID, kInlineGeneCapacity>& list,
                                    core::StrID id) noexcept {
    return std::ranges::find(list, id) != list.end();
}

bool EraseEntity(core::SmallVector<sim::Entity, kInlineRosterCapacity>& list, sim::Entity target) noexcept {
    for (usize i = 0u; i < list.size(); ++i) {
        if (list[i] == target) {
            list.erase(list.begin() + static_cast<isize>(i));
            return true;
        }
    }
    return false;
}

} // namespace

bool PartyRoster::contains(sim::Entity member) const noexcept {
    return VectorContainsEntity(active_members, member) || VectorContainsEntity(reserve_members, member);
}

bool AddPartyMember(PartyRoster& roster, sim::Entity member, bool active) {
    if (member == sim::kNullEntity || roster.contains(member)) return false;
    if (active) {
        roster.active_members.push_back(member);
        if (roster.leader == sim::kNullEntity) {
            roster.leader = member;
        }
    } else {
        roster.reserve_members.push_back(member);
    }
    return true;
}

bool RemovePartyMember(PartyRoster& roster, sim::Entity member) {
    const bool removed_active = EraseEntity(roster.active_members, member);
    const bool removed_reserve = removed_active ? false : EraseEntity(roster.reserve_members, member);
    if (!removed_active && !removed_reserve) return false;
    if (roster.leader == member) {
        roster.leader = roster.active_members.empty() ? sim::kNullEntity : roster.active_members.front();
    }
    return true;
}

bool SwapActiveReserve(PartyRoster& roster, sim::Entity active_member, sim::Entity reserve_member) {
    auto* active_it = std::ranges::find(roster.active_members, active_member);
    auto* reserve_it = std::ranges::find(roster.reserve_members, reserve_member);
    if (active_it == roster.active_members.end() || reserve_it == roster.reserve_members.end()) {
        return false;
    }
    std::swap(*active_it, *reserve_it);
    if (roster.leader == active_member) {
        roster.leader = reserve_member;
    }
    return true;
}

bool SetPartyLeader(PartyRoster& roster, sim::Entity member) {
    if (!VectorContainsEntity(roster.active_members, member)) return false;
    roster.leader = member;
    return true;
}

bool CanSwapPartyMember(const sim::EntityStore& reg, const PartyRoster& roster, sim::Entity candidate,
                        PartyChangeMode mode) noexcept {
    if (mode == PartyChangeMode::Off || candidate == sim::kNullEntity || !reg.valid(candidate)) return false;
    if (!VectorContainsEntity(roster.reserve_members, candidate)) return false;
    if (mode == PartyChangeMode::AnywhereAll) return true;
    const auto* cond = reg.try_get<PartyCondition>(candidate);
    return cond != nullptr && cond->joined;
}

bool SwapPartyMemberAnywhere(sim::EntityStore& reg, PartyRoster& roster, sim::Entity active_member,
                             sim::Entity candidate_member, PartyChangeMode mode, PartySwapSpriteReload* out_reload,
                             const io::Vfs* vfs) {
    if (!CanSwapPartyMember(reg, roster, candidate_member, mode)) return false;
    if (!SwapActiveReserve(roster, active_member, candidate_member)) return false;
    if (mode == PartyChangeMode::AnywhereAll) {
        if (auto* cond = reg.try_get<PartyCondition>(candidate_member)) cond->joined = true;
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

bool UnlockGene(sim::EntityStore& reg, sim::Entity actor, core::StrID gene_id) {
    if (actor == sim::kNullEntity || !reg.valid(actor) || gene_id.empty()) return false;
    auto& genes = reg.get_or_emplace<DragonGenes>(actor);
    if (VectorContainsId(genes.unlocked_genes, gene_id)) return false;
    genes.unlocked_genes.push_back(gene_id);
    const usize bit_index = genes.unlocked_genes.size() - 1u;
    if (genes.gene_flags.size() <= bit_index) {
        genes.gene_flags.resize(bit_index + 1u, false);
    }
    genes.gene_flags.Set(bit_index, true);
    return true;
}

bool SpliceGenes(sim::EntityStore& reg, sim::Entity actor, Span<const core::StrID> gene_ids,
                 const StringMap<GeneEntry>& catalog, core::StrID form_id) {
    if (actor == sim::kNullEntity || !reg.valid(actor) || gene_ids.empty()) return false;
    auto& genes = reg.get_or_emplace<DragonGenes>(actor);
    for (const core::StrID gene_id : gene_ids) {
        if (!VectorContainsId(genes.unlocked_genes, gene_id)) {
            return false;
        }
    }

    RevertDragonForm(reg, actor);
    genes.spliced_genes.clear();

    auto& mod_list = reg.get_or_emplace<StatModifierList>(actor);
    reg.patch<StatModifierList>(actor, [&](StatModifierList& target) {
        for (const core::StrID gene_id : gene_ids) {
            genes.spliced_genes.push_back(gene_id);
            for (const auto& [key, entry] : catalog) {
                (void)key;
                if (entry.gene_id != gene_id) continue;
                for (const StatModifier& base_mod : entry.modifiers) {
                    StatModifier mod = base_mod;
                    mod.source_id = kDragonSpliceSource;
                    mod.owner = actor;
                    target.items.push_back(mod);
                }
            }
        }
    });
    (void)mod_list;

    genes.transformed = true;
    genes.active_form = form_id;
    MarkStatsDirty(reg, actor);
    return true;
}

void RevertDragonForm(sim::EntityStore& reg, sim::Entity actor) {
    if (actor == sim::kNullEntity || !reg.valid(actor)) return;
    DetachModifiersBySource(reg, actor, kDragonSpliceSource);
    if (auto* genes = reg.try_get<DragonGenes>(actor)) {
        genes->spliced_genes.clear();
        genes->transformed = false;
        genes->active_form = {};
    }
}

void EnrollMaster(sim::EntityStore& reg, sim::Entity actor, core::StrID master_id) {
    if (actor == sim::kNullEntity || !reg.valid(actor)) return;
    auto& apprenticeship = reg.get_or_emplace<MasterStatLink>(actor);
    apprenticeship.current_master = master_id;
    apprenticeship.levels_under_master = 0;
}

core::SmallVector<core::StrID, kInlineLessonGrantCapacity> AdvanceMasterLevel(sim::EntityStore& reg, sim::Entity actor,
                                                                              const MasterSpec& master) {
    core::SmallVector<core::StrID, kInlineLessonGrantCapacity> unlocked_now;
    if (actor == sim::kNullEntity || !reg.valid(actor) || !reg.all_of<BaseAttributes>(actor)) {
        return unlocked_now;
    }

    auto& apprenticeship = reg.get_or_emplace<MasterStatLink>(actor);
    if (apprenticeship.current_master != master.master_id) {
        return unlocked_now;
    }

    ++apprenticeship.levels_under_master;
    reg.patch<BaseAttributes>(actor, [&master](BaseAttributes& base) {
        ++base.level;
        for (const StatModifier& bonus : master.level_up_bonuses) {
            if (bonus.op == ModifierOp::Flat) {
                base.Set(bonus.stat, base.get(bonus.stat) + bonus.value);
            }
        }
    });

    for (usize i = 0u; i < master.lessons.size(); ++i) {
        const MasterLesson& lesson = master.lessons[i];
        if (apprenticeship.levels_under_master >= lesson.levels_required &&
            !VectorContainsId(apprenticeship.learned_skills, lesson.skill_id)) {
            apprenticeship.learned_skills.push_back(lesson.skill_id);
            unlocked_now.push_back(lesson.skill_id);
            if (apprenticeship.mastered_flags.size() <= i) {
                apprenticeship.mastered_flags.resize(i + 1u, false);
            }
            apprenticeship.mastered_flags.Set(i, true);
        }
    }
    return unlocked_now;
}

} // namespace bof3::party
