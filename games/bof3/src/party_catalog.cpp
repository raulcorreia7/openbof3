#include "party_catalog.hpp"

#include "mod_menu.hpp"
#include "session.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <limits>

namespace bof3 {
namespace {
using engine::sim::PrototypeRecord;
constexpr auto all_skills_key = "bof3.developer.all_skills";

u32 number(const PrototypeRecord& rec, StrView key, u32 fallback = 0) {
    const auto it = rec.numbers.find(Str(key));
    if (it == rec.numbers.end()) return fallback;
    const auto value = it->second;
    if (!std::isfinite(value) || value < 0 || value > std::numeric_limits<u32>::max()) return fallback;
    return static_cast<u32>(value);
}

void initial_gear(Session& game, const PrototypeRecord& rec, entt::entity actor) {
    struct Slot {
        StrView name;
        ItemCategory category;
    };
    constexpr auto slots = std::to_array<Slot>({
        {"weapon", ItemCategory::Weapon},
        {"shield", ItemCategory::Armor},
        {"head", ItemCategory::Armor},
        {"armor", ItemCategory::Armor},
        {"accessory", ItemCategory::Accessory},
        {"accessory2", ItemCategory::Accessory},
    });
    const auto character = number(rec, "index");
    const auto actor_bit = character < 32 ? 1u << character : 1u;
    Inventory loadout;
    for (const auto& slot : slots) {
        const auto index = number(rec, slot.name);
        if (!index) continue;
        const auto id = item_id(std::to_underlying(slot.category), index);
        const auto* item = game.items.find(id);
        if (!item) continue;
        const auto gear_slot = slot.category == ItemCategory::Accessory ? StrId{item->id} : StrId{slot.name};
        loadout.items[id] = 1;
        (void)equip_item(game.world, actor, gear_slot, id, loadout, game.items, actor_bit);
    }
}

const Str& member_name(const PrototypeRecord& rec) {
    const auto name = rec.strings.find("name");
    return name == rec.strings.end() ? rec.id : name->second;
}

void join(Session& game, const PrototypeRecord& rec, bool active) {
    auto& registry = game.world.registry();
    const auto actor = registry.create();
    registry.emplace<MemberName>(actor, member_name(rec));
    auto& stats = registry.emplace<ActorStats>(actor);
    // The Whelp row uses zero for level. Playable actors and SaveDiary use one-based levels.
    stats.level = std::max(1u, number(rec, "level", 1));
    stats.hp = stats.max_hp = number(rec, "hp", 1);
    stats.ap = stats.max_ap = number(rec, "ap");
    stats.pwr = number(rec, "pwr");
    stats.def = number(rec, "def");
    stats.agl = number(rec, "agl");
    stats.intel = number(rec, "intel");
    registry.emplace<CharacterProgression>(actor).exp = number(rec, "exp");
    auto& book = registry.emplace<AbilityBook>(actor);
    for (usize i = 0;; ++i) {
        const auto ability = number(rec, "skill_" + std::to_string(i));
        if (!ability) break;
        learn_ability(book, ability);
    }
    initial_gear(game, rec, actor);
    party_add_member(game.world, game.roster, actor, active);
}

void unlock_genes(Session& game, bool training) {
    const auto& catalog = *game.prototypes;
    for (const StrView id : {"flame", "frost", "thunder", "force"}) {
        if (!catalog.count("character") || catalog.find("dragon_gene", id)) game.genes.unlock(id);
    }
    if (!training) return;
    auto genes = catalog.ids("dragon_gene");
    std::ranges::sort(genes, {}, [&](const Str& id) {
        return number(*catalog.find("dragon_gene", id), "index", std::numeric_limits<u32>::max());
    });
    for (const auto& id : genes) game.genes.unlock(id);
}

} // namespace

void sync_gene_flags(Session& game) {
    if (!game.prototypes) return;
    auto& flags = game.story.conditions;
    std::erase_if(flags, [](u16 flag) { return (flag >> 8u) == 16; });
    for (const auto& id : game.genes.unlocked_genes) {
        const auto* gene = game.prototypes->find("dragon_gene", id);
        if (!gene) continue;
        const auto index = number(*gene, "index", 256);
        if (index < 256) flags.push_back(static_cast<u16>(0x1000u | index));
    }
}

Opt<Str> discover_gene(Session& game, u32 index) {
    if (!game.prototypes) return {};
    for (const auto& id : game.prototypes->ids("dragon_gene")) {
        const auto& gene = *game.prototypes->find("dragon_gene", id);
        if (number(gene, "index", 256) != index || game.genes.has(id)) continue;
        game.genes.unlock(id);
        game.dispatch.trigger_gene_found(id);
        sync_gene_flags(game);
        return member_name(gene);
    }
    return {};
}

bool all_skills(const Session& game) {
    return game.world.mod_saves().get(all_skills_key).has_value();
}

void set_all_skills(Session& game, bool enabled) {
    auto& store = game.world.mod_saves();
    if (enabled)
        store.set(all_skills_key, {});
    else
        store.blobs.erase(all_skills_key);
}

std::vector<u64> available_abilities(const Session& game, entt::entity actor) {
    AbilityBook book;
    if (const auto* learned = game.world.registry().try_get<AbilityBook>(actor)) book = *learned;
    if (all_skills(game)) {
        for (const auto& ability : game.abilities) {
            if (ability.id && !ability.name.empty()) learn_ability(book, ability.id);
        }
    }
    return std::move(book.learned_ids);
}

bool is_whelp(const Session& game) {
    if (game.roster.active.size() != 1) return false;
    const auto* actor = game.world.registry().try_get<MemberName>(game.roster.active.front());
    const auto* form = game.prototypes ? game.prototypes->find("dragon_form", "whelp") : nullptr;
    return actor && (actor->name == "Whelp" || (form && actor->name == member_name(*form)));
}

bool start_whelp(Session& game) {
    if (!game.prototypes || !game.roster.active.empty()) return false;
    const auto* whelp = game.prototypes->find("dragon_form", "whelp");
    if (!whelp) return false;
    join(game, *whelp, true);
    return true;
}

bool start_child(Session& game) {
    if (!game.prototypes || !is_whelp(game)) return false;
    const auto* ryu = game.prototypes->find("character", "ryu");
    if (!ryu) return false;

    auto& registry = game.world.registry();
    const auto whelp = game.roster.active.front();
    auto alias = std::move(registry.get<MemberName>(whelp).alias);
    registry.destroy(whelp);
    game.roster.active.clear();
    join(game, *ryu, true);
    const auto child = game.roster.active.front();
    registry.get<MemberName>(child).alias = std::move(alias);
    registry.emplace<FieldAppearance>(child, FieldAppearance::ryu_pajamas);
    registry.emplace<engine::sim::Transform>(child, game.area.player_pos);
    registry.emplace<engine::sim::PrevTransform>(child, game.area.player_pos);
    return true;
}

// Scene_SetPartyRyuTeepoRei (0x801fe1b0): switch Ryu out of pajamas and form
// the opening Cedar Woods trio [Ryu, Teepo, Rei] from their catalog records.
bool join_woods_party(Session& game) {
    if (!game.prototypes || game.roster.active.empty()) return false;
    auto& registry = game.world.registry();
    const auto has_member = [&](StrView name) {
        const auto match = [&](entt::entity e) {
            const auto* member = registry.try_get<MemberName>(e);
            return member && member->name == name;
        };
        return std::ranges::any_of(game.roster.active, match) || std::ranges::any_of(game.roster.reserve, match);
    };
    for (const auto actor : game.roster.active) {
        const auto* member = registry.try_get<MemberName>(actor);
        if (member && member->name == "Ryu") registry.remove<FieldAppearance>(actor);
    }
    for (const StrView id : {"teepo", "rei"}) {
        const auto* rec = game.prototypes->find("character", id);
        if (!rec || has_member(member_name(*rec))) continue;
        join(game, *rec, true);
    }
    for (const auto actor : game.roster.active) {
        (void)registry.get_or_emplace<engine::sim::Transform>(actor, game.area.player_pos);
        (void)registry.get_or_emplace<engine::sim::PrevTransform>(actor, game.area.player_pos);
    }
    return true;
}

// Scene_RemoveRei (0x801fe244): remove Rei from the active party while
// retaining his stats/gear in reserve for Party_JoinRei at Mt. Glaus.
bool remove_woods_rei(Session& game) {
    auto& registry = game.world.registry();
    auto& active = game.roster.active;
    const auto is_rei = [&](entt::entity e) {
        const auto* member = registry.try_get<MemberName>(e);
        return member && member->name == "Rei";
    };
    const auto it = std::ranges::find_if(active, is_rei);
    if (it == active.end()) return false;
    const entt::entity rei = *it;
    active.erase(it);
    if (!std::ranges::contains(game.roster.reserve, rei)) game.roster.reserve.push_back(rei);
    // Keep Ryu leading for Bunyan's firewood trial (Scene_RunBunyanRaid cases 18..21).
    const auto ryu = std::ranges::find_if(active, [&](entt::entity e) {
        const auto* member = registry.try_get<MemberName>(e);
        return member && member->name == "Ryu";
    });
    if (ryu != active.end() && ryu != active.begin()) std::ranges::rotate(active, ryu);
    return true;
}

// Party_JoinRei (0x801fe224): restore Rei from reserve (or catalog) to active party.
bool rejoin_woods_rei(Session& game) {
    auto& registry = game.world.registry();
    const auto is_rei = [&](entt::entity e) {
        const auto* member = registry.try_get<MemberName>(e);
        return member && member->name == "Rei";
    };
    if (std::ranges::any_of(game.roster.active, is_rei)) return true;
    const auto it = std::ranges::find_if(game.roster.reserve, is_rei);
    if (it != game.roster.reserve.end()) {
        const entt::entity rei = *it;
        game.roster.reserve.erase(it);
        game.roster.active.push_back(rei);
    } else if (game.prototypes) {
        const auto* rec = game.prototypes->find("character", "rei");
        if (!rec) return false;
        join(game, *rec, true);
    } else {
        return false;
    }
    for (const auto actor : game.roster.active) {
        (void)registry.get_or_emplace<engine::sim::Transform>(actor, game.area.player_pos);
        (void)registry.get_or_emplace<engine::sim::PrevTransform>(actor, game.area.player_pos);
    }
    return true;
}

// Full rest recovery across active and reserve party members for story sleeps.
void heal_party(Session& game) {
    auto& registry = game.world.registry();
    const auto restore = [&](const std::vector<entt::entity>& members) {
        for (const auto actor : members) {
            if (!registry.valid(actor)) continue;
            if (auto* stats = registry.try_get<ActorStats>(actor)) {
                full_restore_actor(*stats, registry.try_get<CharacterProgression>(actor));
            } else {
                char_clear_status(registry.try_get<CharacterProgression>(actor), true);
            }
        }
    };
    restore(game.roster.active);
    restore(game.roster.reserve);
}

bool join_story_member(Session& game, StrView id) {
    if (!game.prototypes) return false;
    const auto* rec = game.prototypes->find("character", id);
    if (!rec) return false;
    const Str& target_name = member_name(*rec);
    auto& registry = game.world.registry();
    const auto matches = [&](entt::entity e) {
        const auto* member = registry.try_get<MemberName>(e);
        return member && member->name == target_name;
    };
    if (!std::ranges::any_of(game.roster.active, matches)) {
        if (const auto it = std::ranges::find_if(game.roster.reserve, matches); it != game.roster.reserve.end()) {
            const entt::entity member = *it;
            game.roster.reserve.erase(it);
            game.roster.active.push_back(member);
        } else {
            join(game, *rec, true);
        }
    }
    for (const auto actor : game.roster.active) {
        (void)registry.get_or_emplace<engine::sim::Transform>(actor, game.area.player_pos);
        (void)registry.get_or_emplace<engine::sim::PrevTransform>(actor, game.area.player_pos);
    }
    return true;
}

bool remove_story_member(Session& game, StrView name, bool keep_reserve) {
    auto& registry = game.world.registry();
    auto& active = game.roster.active;
    const auto it = std::ranges::find_if(active, [&](entt::entity e) {
        const auto* member = registry.try_get<MemberName>(e);
        return member && member->name == name;
    });
    if (it == active.end()) return false;
    const entt::entity member = *it;
    active.erase(it);
    if (keep_reserve && !std::ranges::contains(game.roster.reserve, member)) game.roster.reserve.push_back(member);
    const auto ryu = std::ranges::find_if(active, [&](entt::entity e) {
        const auto* m = registry.try_get<MemberName>(e);
        return m && m->name == "Ryu";
    });
    if (ryu != active.end() && ryu != active.begin()) std::ranges::rotate(active, ryu);
    return true;
}

bool set_story_party(Session& game, std::initializer_list<StrView> ids) {
    if (!game.prototypes || ids.size() == 0) return false;
    auto& registry = game.world.registry();
    std::vector<Str> wanted_names;
    wanted_names.reserve(ids.size());
    for (const StrView id : ids) {
        if (!join_story_member(game, id)) continue;
        if (const auto* rec = game.prototypes->find("character", id)) wanted_names.push_back(member_name(*rec));
    }
    if (wanted_names.empty()) return false;
    std::vector<entt::entity> next_active;
    next_active.reserve(wanted_names.size());
    for (const auto& name : wanted_names) {
        const auto it = std::ranges::find_if(game.roster.active, [&](entt::entity e) {
            const auto* m = registry.try_get<MemberName>(e);
            return m && m->name == name;
        });
        if (it != game.roster.active.end()) next_active.push_back(*it);
    }
    for (const entt::entity e : game.roster.active) {
        if (!std::ranges::contains(next_active, e) && !std::ranges::contains(game.roster.reserve, e))
            game.roster.reserve.push_back(e);
    }
    game.roster.active = std::move(next_active);
    for (const auto actor : game.roster.active) {
        const auto* m = registry.try_get<MemberName>(actor);
        if (m && m->name == "Ryu") registry.remove<FieldAppearance>(actor);
        (void)registry.get_or_emplace<engine::sim::Transform>(actor, game.area.player_pos);
        (void)registry.get_or_emplace<engine::sim::PrevTransform>(actor, game.area.player_pos);
    }
    return true;
}

void unlock_party(Session& game) {
    if (!game.prototypes) return;
    unlock_genes(game, true);
    set_all_skills(game, true);
    // Keep the story actor until the cage scene replaces it with Ryu.
    if (is_whelp(game)) return;
    auto& registry = game.world.registry();
    auto ids = game.prototypes->ids("character");
    std::ranges::sort(ids, {}, [&](const Str& id) { return number(*game.prototypes->find("character", id), "index"); });
    for (const auto& id : ids) {
        const auto& character = *game.prototypes->find("character", id);
        const auto matches = [&](entt::entity e) {
            const auto* name = registry.try_get<MemberName>(e);
            return name && name->name == member_name(character);
        };
        if (std::ranges::any_of(game.roster.active, matches) || std::ranges::any_of(game.roster.reserve, matches))
            continue;
        join(game, character, true);
    }
    for (const auto actor : game.roster.active) {
        (void)registry.get_or_emplace<engine::sim::Transform>(actor, game.area.player_pos);
        (void)registry.get_or_emplace<engine::sim::PrevTransform>(actor, game.area.player_pos);
    }
}

void start_party(Session& game, ModMenu& mods, bool training) {
    const auto& catalog = mods.host().prototypes();
    game.prototypes = &catalog;
    unlock_genes(game, training);
    if (training) set_all_skills(game, true);
    const auto start = std::to_array<StrView>({"ryu", "nina", "rei"});
    auto& registry = game.world.registry();
    Str alias;
    if (is_whelp(game)) {
        alias = std::move(registry.get<MemberName>(game.roster.active.front()).alias);
        registry.destroy(game.roster.active.front());
        game.roster.active.clear();
    }
    if (catalog.count("character")) {
        auto characters = catalog.ids("character");
        std::ranges::stable_sort(characters, {},
                                 [&](const Str& id) { return std::ranges::find(start, id) - start.begin(); });
        const auto slots = catalog.count("party_member");
        const auto wanted = training && !slots ? characters.size() : std::max(start.size(), slots);
        for (usize i = 0; i < characters.size() && (i < wanted || training); ++i) {
            join(game, *catalog.find("character", characters[i]), i < wanted);
        }
    } else {
        // The standalone developer area can run without a disc.
        for (const StrView name : {"Ryu", "Nina", "Rei"}) {
            const auto actor = registry.create();
            registry.emplace<MemberName>(actor, Str{name});
            registry.emplace<ActorStats>(actor);
            registry.emplace<CharacterProgression>(actor);
            registry.emplace<AbilityBook>(actor);
            party_add_member(game.world, game.roster, actor);
        }
    }
    mods.apply_party(game.roster, game.masters, game.genes);
    usize index = 0;
    for (auto actor : game.roster.active) {
        ++index;
        registry.emplace_or_replace<engine::sim::Transform>(actor, engine::sim::Transform{game.area.player_pos});
        registry.emplace_or_replace<engine::sim::PrevTransform>(actor,
                                                                engine::sim::PrevTransform{game.area.player_pos});
        if (!registry.all_of<MemberName>(actor)) registry.emplace<MemberName>(actor, std::format("Ally {}", index));
        auto& member = registry.get<MemberName>(actor);
        if (member.name == "Ryu" && !alias.empty()) member.alias = alias;
    }
}

} // namespace bof3
