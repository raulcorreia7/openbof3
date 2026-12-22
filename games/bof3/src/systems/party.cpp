#include <bof3/systems/party.hpp>

#include <algorithm>

namespace bof3::systems {

namespace {

constexpr core::StrID kDragonSpliceSource{"bof3.dragon_splice"};

[[nodiscard]] bool vector_contains_entity(const core::SmallVector<entt::entity, kInlineRosterCapacity>& list,
                                          entt::entity target) noexcept {
    return std::ranges::find(list, target) != list.end();
}

[[nodiscard]] bool vector_contains_id(const core::SmallVector<core::StrID, kInlineGeneCapacity>& list,
                                      core::StrID id) noexcept {
    return std::ranges::find(list, id) != list.end();
}

bool erase_entity(core::SmallVector<entt::entity, kInlineRosterCapacity>& list, entt::entity target) noexcept {
    for (usize i = 0u; i < list.size(); ++i) {
        if (list[i] == target) {
            list.erase(list.begin() + static_cast<isize>(i));
            return true;
        }
    }
    return false;
}

} // namespace

bool PartyRoster::contains(entt::entity member) const noexcept {
    return vector_contains_entity(active_members, member) || vector_contains_entity(reserve_members, member);
}

bool add_party_member(PartyRoster& roster, entt::entity member, bool active) {
    if (member == entt::null || roster.contains(member)) return false;
    if (active) {
        roster.active_members.push_back(member);
        if (roster.leader == entt::null) {
            roster.leader = member;
        }
    } else {
        roster.reserve_members.push_back(member);
    }
    return true;
}

bool remove_party_member(PartyRoster& roster, entt::entity member) {
    const bool removed_active = erase_entity(roster.active_members, member);
    const bool removed_reserve = removed_active ? false : erase_entity(roster.reserve_members, member);
    if (!removed_active && !removed_reserve) return false;
    if (roster.leader == member) {
        roster.leader = roster.active_members.empty() ? entt::null : roster.active_members.front();
    }
    return true;
}

bool swap_active_reserve(PartyRoster& roster, entt::entity active_member, entt::entity reserve_member) {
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

bool set_party_leader(PartyRoster& roster, entt::entity member) {
    if (!vector_contains_entity(roster.active_members, member)) return false;
    roster.leader = member;
    return true;
}

bool unlock_gene(entt::registry& reg, entt::entity actor, core::StrID gene_id) {
    if (actor == entt::null || !reg.valid(actor) || gene_id.empty()) return false;
    auto& genes = reg.get_or_emplace<DragonGenes>(actor);
    if (vector_contains_id(genes.unlocked_genes, gene_id)) return false;
    genes.unlocked_genes.push_back(gene_id);
    const usize bit_index = genes.unlocked_genes.size() - 1u;
    if (genes.gene_flags.size() <= bit_index) {
        genes.gene_flags.resize(bit_index + 1u, false);
    }
    genes.gene_flags.set(bit_index, true);
    return true;
}

bool splice_genes(entt::registry& reg, entt::entity actor, Span<const core::StrID> gene_ids,
                  const StringMap<GeneEntry>& catalog, core::StrID form_id) {
    if (actor == entt::null || !reg.valid(actor) || gene_ids.empty()) return false;
    auto& genes = reg.get_or_emplace<DragonGenes>(actor);
    for (const core::StrID gene_id : gene_ids) {
        if (!vector_contains_id(genes.unlocked_genes, gene_id)) {
            return false;
        }
    }

    revert_dragon_form(reg, actor);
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
    mark_stats_dirty(reg, actor);
    return true;
}

void revert_dragon_form(entt::registry& reg, entt::entity actor) {
    if (actor == entt::null || !reg.valid(actor)) return;
    detach_modifiers_by_source(reg, actor, kDragonSpliceSource);
    if (auto* genes = reg.try_get<DragonGenes>(actor)) {
        genes->spliced_genes.clear();
        genes->transformed = false;
        genes->active_form = core::StrID{};
    }
}

void enroll_master(entt::registry& reg, entt::entity actor, core::StrID master_id) {
    if (actor == entt::null || !reg.valid(actor)) return;
    auto& apprenticeship = reg.get_or_emplace<MasterApprenticeship>(actor);
    apprenticeship.current_master = master_id;
    apprenticeship.levels_under_master = 0;
}

core::SmallVector<core::StrID, kInlineLessonGrantCapacity> advance_master_level(entt::registry& reg, entt::entity actor,
                                                                                const MasterSpec& master) {
    core::SmallVector<core::StrID, kInlineLessonGrantCapacity> unlocked_now;
    if (actor == entt::null || !reg.valid(actor) || !reg.all_of<BaseAttributes>(actor)) {
        return unlocked_now;
    }

    auto& apprenticeship = reg.get_or_emplace<MasterApprenticeship>(actor);
    if (apprenticeship.current_master != master.master_id) {
        return unlocked_now;
    }

    ++apprenticeship.levels_under_master;
    reg.patch<BaseAttributes>(actor, [&master](BaseAttributes& base) {
        ++base.level;
        for (const StatModifier& bonus : master.level_up_bonuses) {
            if (bonus.op == ModifierOp::Flat) {
                base.set(bonus.stat, base.get(bonus.stat) + bonus.value);
            }
        }
    });

    for (usize i = 0u; i < master.lessons.size(); ++i) {
        const MasterLesson& lesson = master.lessons[i];
        if (apprenticeship.levels_under_master >= lesson.levels_required &&
            !vector_contains_id(apprenticeship.learned_skills, lesson.skill_id)) {
            apprenticeship.learned_skills.push_back(lesson.skill_id);
            unlocked_now.push_back(lesson.skill_id);
            if (apprenticeship.mastered_flags.size() <= i) {
                apprenticeship.mastered_flags.resize(i + 1u, false);
            }
            apprenticeship.mastered_flags.set(i, true);
        }
    }
    return unlocked_now;
}

} // namespace bof3::systems
