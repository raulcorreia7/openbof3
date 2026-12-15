#include "activities.hpp"

#include "draw.hpp"
#include "party_catalog.hpp"
#include "session.hpp"
#include "sprite.hpp"
#include "ui_assets.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <format>
#include <limits>
#include <sstream>

namespace bof3 {
namespace {
constexpr auto titles = std::to_array<StrView>({"Fishing", "Fairy Village", "Shisu & Desert", "Shop", "Inn", "Masters",
                                                "Equipment", "Skills", "Party", "Items", "Camp"});

constexpr auto jobs =
    std::to_array<StrView>({"Idle", "Hunting", "Clearing", "Building", "Shop", "Inn", "Copy shop", "Expedition",
                            "Music", "Casino", "Scholar", "Antiques", "Fortune", "Gift"});
// SHOP.EMI displays and deducts ten times the Inn operand once for the whole party.
i64 inn_price(const Session& game, Opt<u32> service) {
    if (service) return 10 * static_cast<i64>(*service);
    return 12 * static_cast<i64>(game.roster.active.size() + game.roster.reserve.size());
}

constexpr StrView village_key = "bof3.village";

i64 quantity(const Session& game, u64 id) {
    const auto it = game.inventory.items.find(id);
    return it != game.inventory.items.end() ? it->second : 0;
}

// Shop_PickPricePercent scans equipped accessories in field order.
// The Flier wins over Coupons only in stores 6 and 7.
ShopRate shop_rate(const Session& game, usize store) {
    if ((store == 6 || store == 7) && quantity(game, item_id(4, 1)) > 0) return ShopRate::Flier;
    for (const auto actor : game.roster.active) {
        const auto* stats = game.world.registry().try_get<ActorStats>(actor);
        if (stats && std::ranges::contains(stats->equipment, item_id(3, 27), &EquipmentSlot::item_proto_id))
            return ShopRate::Coupons;
    }
    return ShopRate::Standard;
}

Str item_name(const Session& game, u64 id) {
    const auto* def = game.items.find(id);
    return def ? def->id : std::format("Item {}", id);
}

Str member_name(const Session& game, entt::entity actor) {
    const auto* name = game.world.registry().try_get<MemberName>(actor);
    return name ? name->display() : "Ally";
}

const bof3::Item* catalog_item(const Session& game, u64 id) {
    const auto it =
        std::ranges::find_if(game.catalog, [id](const auto& item) { return item_id(item.category, item.id) == id; });
    return it == game.catalog.end() ? nullptr : &*it;
}

Str skill_name(const Session& game, u64 id) {
    const auto it = std::ranges::find(game.abilities, id, &bof3::Ability::id);
    if (it != game.abilities.end() && !it->name.empty()) return it->name;
    if (id == "bmagic001"_id.hash) return "Flare";
    if (id == "bmagic011"_id.hash) return "Venom";
    return std::format("Skill {}", id);
}

StrId gear_slot(const Session& game, const ItemDef& item) {
    if (const auto* record = catalog_item(game, item.proto_id)) {
        switch (record->slot) {
        case 2:
            return "shield"_id;
        case 3:
            return "head"_id;
        case 10:
        case 11:
            return {}; // Tackle is selected in the Bate menu.
        default:
            break;
        }
    }
    switch (item.category) {
    case ItemCategory::Weapon:
        return "weapon"_id;
    case ItemCategory::Armor:
        return "armor"_id;
    case ItemCategory::Accessory:
        return StrId{item.id};
    default:
        return {};
    }
}

bool can_equip(const Session& game, entt::entity actor, u64 item) {
    const auto* record = catalog_item(game, item);
    if (!record) return true;
    const auto* who = game.world.registry().try_get<MemberName>(actor);
    if (!who) return true;
    const auto member = character_record(who->name);
    if (!member) return true; // Custom party members use the native equipment rules.
    return (record->eligible & (1u << *member)) != 0;
}

bool recover(i64& value, i64 maximum, i64 amount) {
    if (value < 0 || value >= maximum) return false;
    value += std::min(amount, maximum - value);
    return true;
}

bool use_medicine(Session& game, entt::entity actor, u32 effect) {
    auto& registry = game.world.registry();
    auto* st = registry.try_get<ActorStats>(actor);
    if (!st) return false;
    if (effect == 13 && st->hp == 0) return recover(st->hp, st->max_hp, 1);
    if (st->hp <= 0) return false;
    auto* state = registry.try_get<CharacterProgression>(actor);
    const auto purge = [&] {
        if (!state || (!state->confused && !state->poisoned)) return false;
        state->poisoned = state->confused = false;
        return true;
    };
    // These are FIRST.EMI help references. Only apply the field effects described by the item.
    switch (effect) {
    case 416:
    case 426:
        return recover(st->hp, st->max_hp, 1);
    case 369:
        return recover(st->hp, st->max_hp, 5);
    case 1:
    case 417:
    case 427:
        return recover(st->hp, st->max_hp, 20);
    case 2:
    case 419:
        return recover(st->hp, st->max_hp, 40);
    case 422:
    case 424:
    case 430:
        return recover(st->hp, st->max_hp, 80);
    case 3:
    case 5:
        return recover(st->hp, st->max_hp, 100);
    case 425:
    case 435:
        return recover(st->hp, st->max_hp, 240);
    case 4:
        return recover(st->hp, st->max_hp, st->max_hp);
    case 420:
    case 429:
        return recover(st->ap, st->max_ap, 5);
    case 6:
    case 431:
        return recover(st->ap, st->max_ap, 20);
    case 7:
        return recover(st->ap, st->max_ap, 100);
    case 9:
    case 428:
        return state && std::exchange(state->poisoned, false);
    case 12:
        return purge();
    case 14:
    case 436: {
        const bool changed = purge();
        return recover(st->hp, st->max_hp, st->max_hp) || changed;
    }
    default:
        return false;
    }
}

u32 number(const engine::sim::PrototypeRecord* record, const Str& key, u32 fallback = 0) {
    if (!record) return fallback;
    const auto it = record->numbers.find(key);
    if (it == record->numbers.end() || !std::isfinite(it->second) || it->second < 0 ||
        it->second > std::numeric_limits<u32>::max())
        return fallback;
    return static_cast<u32>(it->second);
}

const engine::sim::PrototypeRecord* prototype(const Session& game, StrView kind, u32 id) {
    return game.prototypes ? game.prototypes->find(kind, std::to_string(id)) : nullptr;
}

// AREA030 Fishing_CatchScore truncates the length ratio to tenths before multiplying.
u32 catch_score(const Session& game, const Item& fish, u32 length) {
    const auto* stats = prototype(game, "fish", fish.id);
    const auto limit = number(stats, "max_cm", fish.magnitude);
    const auto points = number(stats, "points");
    if (length >= limit) return points;
    const auto tenths = 10ull * length / limit;
    return static_cast<u32>(points * tenths / 10u);
}

Str master_text(const Session& game, StrView id, StrView key) {
    const auto* def = game.prototypes ? game.prototypes->find("master", id) : nullptr;
    if (!def) return {};
    const auto it = def->strings.find(Str{key});
    return it == def->strings.end() ? Str{} : it->second;
}

void save_village(Session& game, const FairyVillageState& village) {
    std::ostringstream data;
    data << village.generation_ticks << ' ' << village.food_stock;
    for (const auto& fairy : std::span{village.fairies}.first(3)) data << ' ' << static_cast<u32>(fairy.job);
    for (const auto& room : village.rooms) data << ' ' << room.progress;
    data << ' ' << village.culture << ' ' << village.copy_item << ' ' << village.delivery_day << ' '
         << village.expedition_item << ' ' << village.return_day << ' ' << village.gift;
    for (const auto& fairy : std::span{village.fairies}.subspan(3)) data << ' ' << static_cast<u32>(fairy.job);
    game.world.mod_saves().set(village_key, std::as_bytes(std::span{data.view()}));
    game.flags.set("activity.village.days"_id, static_cast<i32>(village.generation_ticks));
    game.flags.set("activity.village.rooms"_id, static_cast<i32>(village.built_room_count()));
}

void add_worker(FairyVillageState& village, const Session& game, FairyJob job) {
    constexpr auto grades = std::to_array<cstr>({"hunting", "strength", "business", "intelligence"});
    const auto index = static_cast<u32>(village.fairies.size());
    const auto* rec = prototype(game, "fairy", index);
    const auto name =
        rec && rec->strings.contains("name") ? rec->strings.at("name") : std::format("Fairy {}", index + 1);
    village.add_fairy(name, job);
    for (usize j = 0; j < grades.size(); ++j) village.fairies.back().aptitude[j] = number(rec, grades[j]);
}

FairyVillageState load_village(const Session& game) {
    FairyVillageState village;
    village.init_default_commu_scenes();
    const auto initial = std::to_array({FairyJob::Hunting, FairyJob::Building, FairyJob::Clearing});
    for (auto job : initial) add_worker(village, game, job);
    const auto bytes = game.world.mod_saves().get(village_key);
    if (!bytes || bytes->empty()) return village;

    auto saved = village;
    std::istringstream data(Str(reinterpret_cast<const char*>(bytes->data()), bytes->size()));
    if (!(data >> saved.generation_ticks >> saved.food_stock) || saved.food_stock < 0 ||
        saved.food_stock > std::numeric_limits<i64>::max() / 2)
        return village;
    for (auto& fairy : saved.fairies) {
        u32 job = 0;
        if (!(data >> job) || job >= jobs.size()) return village;
        fairy.job = static_cast<FairyJob>(job);
    }
    for (auto& room : saved.rooms) {
        if (!(data >> room.progress) || room.progress > room.build_threshold) return village;
        room.built = room.progress == room.build_threshold;
    }
    data >> saved.culture >> saved.copy_item >> saved.delivery_day >> saved.expedition_item >> saved.return_day >>
        saved.gift;
    u32 extra = 0;
    while (data >> extra) {
        if (extra >= jobs.size() || !game.prototypes || saved.fairies.size() >= game.prototypes->count("fairy"))
            return village;
        add_worker(saved, game, static_cast<FairyJob>(extra));
    }
    return saved;
}
} // namespace

void Activities::open(Session& game, Activity activity, Opt<u32> service) {
    activity_ = activity;
    service_ = service;
    menu_.cursor = 0;
    member_ = 0;
    page_ = Page::Home;
    caught_ = 0;
    elapsed_ = 0;
    message_.clear();
    switch (activity_) {
    case Activity::Shop:
        store_ = service.value_or(game.stores.size() > 1 ? 1u : 0u);
        store_ = std::min(store_, game.stores.size());
        break;
    case Activity::Camp:
        camp_ = {};
        enter_camp(camp_, game.area);
        break;
    case Activity::FairyVillage:
        village_ = load_village(game);
        village_art_ = game.prototypes && game.prototypes->count("fairy");
        break;
    case Activity::Fishing:
        fishing_.enter_spot(game.area.area_id, StrId{game.area.area_id}.hash ^ static_cast<u64>(game.inventory.zenny));
        fishing_.catches.clear();
        fishing_.tackle = {};
        fishing_.tackle.line_strength = 27.0f;
        rods_.clear();
        lures_.clear();
        fish_.clear();
        offers_.clear();
        spots_.clear();
        if (game.prototypes) {
            spots_ = game.prototypes->ids("fishing_spot");
            std::ranges::sort(
                spots_, [](const Str& a, const Str& b) { return a.size() == b.size() ? a < b : a.size() < b.size(); });
        }
        spot_ = 0;
        if (service) {
            const auto found = std::ranges::find(spots_, std::to_string(*service));
            if (found != spots_.end()) spot_ = static_cast<usize>(found - spots_.begin());
        }
        rod_ = 0;
        lure_ = 0;
        for (const auto& item : game.catalog) {
            if (item.magnitude != 0) fish_.push_back(&item);
            if (quantity(game, item_id(item.category, item.id)) <= 0) continue;
            if (item.slot == 10) lures_.push_back(&item);
            if (item.slot == 11) rods_.push_back(&item);
        }
        break;
    case Activity::Minigame:
        shisu_ = {};
        desert_ = {};
        if (service) {
            switch (*service) {
            case 1u:
                page_ = Page::Shisu;
                break;
            case 2u:
                page_ = Page::Desert;
                break;
            case 3u:
                page_ = Page::HighLow;
                break;
            case 4u:
                page_ = Page::Numbers;
                break;
            case 5u:
                page_ = Page::Well;
                well_ = {};
                break;
            default:
                break;
            }
        }
        break;
    default:
        break;
    }
    refresh(game);
}

void Activities::row(Command command, Str label, u64 id, std::vector<Str> choices, i32 value) {
    const bool editable = !choices.empty();
    const i32 maximum = editable ? static_cast<i32>(choices.size() - 1) : 0;
    value = std::clamp(value, 0, maximum);
    menu_.rows.push_back(
        {StrId{static_cast<u64>(command)}, std::move(label), value, 0, maximum, 1, value, true, editable});
    entries_.push_back({command, id, std::move(choices)});
}

void Activities::refresh(Session& game) {
    const usize cursor = menu_.cursor;
    menu_ = {};
    entries_.clear();
    switch (activity_) {
    case Activity::Shop:
        shop_rows(game);
        break;
    case Activity::Inn:
        row(Command::Rest, std::format("Stay the night    {} Z", inn_price(game, service_)));
        row(Command::SaveDiary, "Save diary");
        row(Command::OpenParty, "Party swap");
        break;
    case Activity::Camp:
        row(Command::Rest, "Rest by the fire");
        for (const auto actor : game.roster.active) {
            row(Command::Talk, "Talk to " + member_name(game, actor), entt::to_integral(actor));
        }
        row(Command::SaveDiary, "Save diary");
        row(Command::OpenParty, "Party swap");
        row(Command::OpenSkills, "Skill notes");
        break;
    case Activity::FairyVillage:
    case Activity::Minigame:
        game_rows(game);
        break;
    case Activity::Fishing:
        fishing_rows(game);
        break;
    default:
        if (!game.roster.active.empty()) roster_rows(game);
        break;
    }
    if (!entries_.empty()) menu_.cursor = std::min(cursor, entries_.size() - 1);
}

void Activities::recruit(const Session& game) {
    if (!game.prototypes || village_.fairies.size() >= game.prototypes->count("fairy")) return;
    if (village_.generation_ticks % 4 || !village_.food_stock ||
        3 + village_.built_room_count() * 3 <= village_.fairies.size())
        return;
    add_worker(village_, game, FairyJob::Hunting);
    message_ = village_.fairies.back().name + " joined the village.";
}

void Activities::village_rows(Session& game) {
    row(Command::AdvanceDay, "Advance one day");
    for (usize i = 0; i < village_.fairies.size(); ++i) {
        const auto& fairy = village_.fairies[i];
        row(Command::Job, fairy.name, i, {jobs.begin(), jobs.end()}, static_cast<i32>(fairy.job));
    }
    if (!game.prototypes) return;
    row(Command::Visit, "Merchant", std::to_underlying(Page::Merchants));
    row(Command::RestFree, "Inn");
    row(Command::Visit, "Explorer", std::to_underlying(Page::Expedition));
    row(Command::Visit, "Copy shop", std::to_underlying(Page::Copy));
    row(Command::Visit, "Antiques", std::to_underlying(Page::Antiques));
    row(Command::Fortune, "Fortune");
    row(Command::Gift, "Gift shop");
}

void Activities::shop_rows(Session& game) {
    const auto rate = shop_rate(game, store_);
    const auto quote = [&](const ShopEntry& entry, bool sell) { return shop_price(game.world, entry, sell, rate); };
    const auto offer = [&](const ShopEntry& entry) {
        const auto id = entry.proto_id;
        const auto* item = game.items.find(id);
        if (item && (item->category == ItemCategory::KeyItem || item->price == 0)) return;
        row(Command::Buy,
            std::format("Buy {}    {} Z    ({} owned)", item_name(game, id), quote(entry, false), quantity(game, id)),
            id);
    };
    if (store_ < game.stores.size()) {
        for (const auto& [category, index] : game.stores[store_].slots) {
            const auto it = std::ranges::find(game.shop.entries, item_id(category, index), &ShopEntry::proto_id);
            if (it != game.shop.entries.end()) offer(*it);
        }
    } else if (game.stores.empty() || store_ > game.stores.size()) {
        for (const auto& entry : game.shop.entries) offer(entry);
    }
    for (const auto& entry : game.shop.entries) {
        const auto id = entry.proto_id;
        const auto qty = quantity(game, id);
        const auto* item = game.items.find(id);
        if (qty <= 0 || (item && (item->category == ItemCategory::KeyItem || item->price == 0))) continue;
        row(Command::Sell, std::format("Sell {}    {} Z    ({} owned)", item_name(game, id), quote(entry, true), qty),
            id);
    }
    if (game.stores.empty() || service_ || page_ == Page::Store) return;
    std::vector<Str> merchants;
    merchants.reserve(game.stores.size() + 2);
    for (usize i = 0; i < game.stores.size(); ++i) merchants.push_back(std::format("Shop {:02}", i));
    merchants.emplace_back("Sell only");
    if (game.area.area_id == "dev_gym" || (game.grid && game.grid->all_items_shop)) merchants.emplace_back("All items");
    row(Command::Store, "Merchant", 0, std::move(merchants), static_cast<i32>(store_));
}

u32 Activities::best_length(const Session& game, u32 fish) {
    const auto bytes = game.world.mod_saves().get(std::format("bof3.fishing.{}", fish));
    if (!bytes || bytes->empty()) return 0;
    const auto* start = reinterpret_cast<const char*>(bytes->data());
    u32 value = 0;
    const auto parsed = std::from_chars(start, start + bytes->size(), value);
    if (parsed.ec != std::errc{} || parsed.ptr != start + bytes->size()) return 0;
    return value;
}

void Activities::fishing_rows(const Session& game) {
    if (page_ == Page::Album) {
        for (const auto* fish : fish_) {
            const auto best = best_length(game, fish->id);
            row(Command::View,
                std::format("{}    Best {} cm    Average {} cm    {} pts", fish->name, best, fish->magnitude,
                            catch_score(game, *fish, best)),
                fish->id);
        }
        return;
    }
    if (!offers_.empty()) {
        row(Command::Cast, "Leave Manillo");
        for (usize i = 0; i < offers_.size(); ++i)
            row(Command::Trade, "Trade for " + item_name(game, offers_[i].reward), i);
        return;
    }
    const bool ready = game.catalog.empty() || (!rods_.empty() && !lures_.empty() && !fish_.empty());
    row(Command::Cast, ready ? "Cast the line" : "Buy a rod and lure first");
    const auto list = [&](Command command, Str name, const auto& tackle, usize selected) {
        if (tackle.empty()) return;
        std::vector<Str> labels;
        labels.reserve(tackle.size());
        for (const auto* item : tackle) labels.push_back(item->name);
        row(command, std::move(name), 0, std::move(labels), static_cast<i32>(selected));
    };
    list(Command::Rod, "Rod", rods_, rod_);
    list(Command::Lure, "Lure", lures_, lure_);
    if (!fish_.empty()) row(Command::Visit, "Fish records", std::to_underlying(Page::Album));
    if (!spots_.empty()) row(Command::Spot, "Fishing spot", 0, spots_, static_cast<i32>(spot_));
}

void Activities::roster_rows(Session& game) {
    auto& roster = game.roster;
    auto& registry = game.world.registry();
    std::vector<Str> names;
    names.reserve(roster.active.size());
    for (const auto entity : roster.active) names.push_back(member_name(game, entity));
    if (activity_ == Activity::Party) {
        member_ = std::min(member_, roster.active.size() - 1);
        row(Command::Formation, "Formation", 0, {"Default", "Attack", "Defense", "Chain", "Refuge", "Magic", "Custom"},
            static_cast<i32>(roster.formation));
        row(Command::Leader, "Leader", 0, names);
        const Str target_name = member_name(game, roster.active[member_]);
        for (usize i = 0; i < roster.reserve.size(); ++i) {
            row(Command::Swap,
                std::format("Swap {} <-> Slot {} ({})", member_name(game, roster.reserve[i]), member_ + 1, target_name),
                i);
        }
        if (roster.active.size() > 1) {
            std::vector<Str> slot_labels;
            slot_labels.reserve(roster.active.size());
            for (usize i = 0; i < roster.active.size(); ++i) {
                slot_labels.push_back(std::format("Slot {}: {}", i + 1, names[i]));
            }
            row(Command::Member, "Swap active slot", 0, std::move(slot_labels), static_cast<i32>(member_));
            row(Command::Leader, "Reorder slot with", 1, std::move(names), static_cast<i32>(member_));
        }
        return;
    }

    member_ = std::min(member_, names.size() - 1);
    row(Command::Member, "Member", 0, std::move(names), static_cast<i32>(member_));
    const auto actor = roster.active[member_];
    if (activity_ == Activity::Master) {
        std::vector<Str> masters{"Independent"};
        for (const auto& [id, def] : game.masters.masters) masters.push_back(id);
        std::ranges::sort(masters.begin() + 1, masters.end());
        const auto* pupil = registry.try_get<Apprenticeship>(actor);
        const auto it = pupil ? std::ranges::find(masters, pupil->master_id) : masters.end();
        const auto current = it == masters.end() ? 0 : static_cast<i32>(it - masters.begin());
        row(Command::Apprentice, "Master", 0, std::move(masters), current);
        return;
    }
    if (activity_ == Activity::Skills) {
        for (const u64 id : available_abilities(game, actor)) {
            if (!game.notes.stored_skills.contains(id)) row(Command::Record, "Record " + skill_name(game, id), id);
        }
        std::vector<u64> skills(game.notes.stored_skills.begin(), game.notes.stored_skills.end());
        std::ranges::sort(skills);
        for (const auto id : skills) row(Command::Teach, "Learn " + skill_name(game, id), id);
        return;
    }

    std::vector<u64> ids;
    for (const auto& [id, count] : game.inventory.items)
        if (count > 0) ids.push_back(id);
    std::ranges::sort(ids);
    for (const auto id : ids) {
        const auto* def = game.items.find(id);
        if (activity_ == Activity::Items) {
            row(Command::Use, std::format("{}    x{}", item_name(game, id), quantity(game, id)), id);
        } else if (def && gear_slot(game, *def)) {
            if (!can_equip(game, actor, id)) {
                row(Command::Equip, std::format("{}    (not eligible)", def->id), id);
                continue;
            }
            const auto diff = preview_equip_stats(game.world, actor, gear_slot(game, *def), id, game.items);
            row(Command::Equip,
                std::format("Equip {}    PWR {:+}   DEF {:+}   AGL {:+}", def->id, diff.delta_pwr, diff.delta_def,
                            diff.delta_agl),
                id);
        }
    }
    const auto* stats = registry.try_get<ActorStats>(actor);
    if (activity_ == Activity::Equipment && stats) {
        for (const auto& slot : stats->equipment)
            row(Command::Remove, "Remove " + item_name(game, slot.item_proto_id), slot.slot_id.hash);
    }
}

void Activities::use_item(Session& game, const Entry& entry) {
    auto& inventory = game.inventory;
    auto& world = game.world;
    const auto actor = game.roster.active[member_];
    const auto id = entry.id;
    switch (entry.command) {
    case Command::Equip: {
        const auto* def = game.items.find(id);
        const bool ok = def && can_equip(game, actor, id) &&
                        equip_item(world, actor, gear_slot(game, *def), id, inventory, game.items);
        message_ = ok ? "Equipped " + def->id : "Cannot equip that item.";
        break;
    }
    case Command::Remove:
        message_ = unequip_item(world, actor, StrId{id}, inventory) ? "Returned to inventory." : "Slot is empty.";
        break;
    case Command::Record: {
        const AbilityBook book{available_abilities(game, actor)};
        const bool ok = record_skill_with_ink(book, game.notes, inventory, id, kSkillInk);
        message_ = ok ? "Recorded " + skill_name(game, id) : "You need Skill Ink.";
        break;
    }
    case Command::Teach: {
        auto& book = world.registry().get_or_emplace<AbilityBook>(actor);
        message_ = inoculate_skill(book, game.notes, id) ? "Learned " + skill_name(game, id) : "Already learned.";
        break;
    }
    default: {
        if (quantity(game, id) <= 0) return;
        const auto* record = catalog_item(game, id);
        if (record && record->category != static_cast<u32>(ItemCategory::Consumable)) {
            message_ = "No effect here.";
            return;
        }
        const u32 fallback = id == kHerb ? 2 : 0;
        const u32 effect = record ? record->effect : fallback;
        const bool all = effect == 5 || effect == 14 || effect == 424 || effect == 425 || effect == 428 ||
                         effect == 435 || effect == 436;
        bool used = false;
        for (const auto target : game.roster.active) {
            if (all || target == actor) used |= use_medicine(game, target, effect);
        }
        if (!used) {
            message_ = id == kSkillInk ? "Record a skill in Skills." : "No effect here.";
            return;
        }
        if (--inventory.items.at(id) == 0) inventory.items.erase(id);
        message_ = std::format("Used {}.", item_name(game, id));
    }
    }
}

void Activities::apply(Session& game, const Entry& entry, usize value) {
    auto& world = game.world;
    auto& roster = game.roster;
    auto& inv = game.inventory;
    const auto id = entry.id;
    switch (entry.command) {
    case Command::View:
        break;
    case Command::Cast:
        if (!offers_.empty())
            offers_.clear();
        else
            cast(game);
        break;
    case Command::Spot:
        spot_ = value;
        break;
    case Command::Trade:
        trade(game, id);
        break;
    case Command::Rod:
        rod_ = value;
        break;
    case Command::Lure:
        lure_ = value;
        break;
    case Command::Store:
        store_ = value;
        menu_.cursor = 0;
        break;
    case Command::AdvanceDay:
        village_tick(game);
        save_village(game, village_);
        break;
    case Command::Job:
        village_.fairies[id].job = static_cast<FairyJob>(value);
        save_village(game, village_);
        break;
    case Command::Visit:
    case Command::Select:
    case Command::Play:
    case Command::Branch:
    case Command::Copy:
    case Command::Explore:
    case Command::Fortune:
    case Command::Gift:
    case Command::RestFree:
        game_action(game, entry, value);
        if (activity_ == Activity::FairyVillage) save_village(game, village_);
        break;
    case Command::Buy: {
        const bool ok = shop_buy_item(world, inv, game.shop, id, 1, shop_rate(game, store_));
        // GAME records are permanent offers. Only native finite stock tracks depletion.
        if (ok && store_ < game.stores.size()) ++std::ranges::find(game.shop.entries, id, &ShopEntry::proto_id)->stock;
        message_ = ok ? std::format("Bought {}    Now carrying {}", item_name(game, id), quantity(game, id))
                      : "Out of stock or short of Zenny.";
        break;
    }
    case Command::Sell: {
        const auto it = std::ranges::find(game.shop.entries, id, &ShopEntry::proto_id);
        const auto rate = page_ == Page::Antiques ? ShopRate::Antiques : ShopRate::Standard;
        const bool ok = it != game.shop.entries.end() && shop_sell_item(world, inv, id, 1, it->base_price, rate);
        message_ = ok ? "Sold " + item_name(game, id) : "No stock to sell.";
        break;
    }
    case Command::Rest:
        if (activity_ == Activity::Camp) {
            camp_rest_and_talk(world, camp_, roster, "camp.rest"_id);
        } else if (!inn_rest_for_total(world, roster, inv, inn_price(game, service_))) {
            message_ = "Not enough Zenny.";
            return;
        } else {
            ++game.dispatch.inn_rests;
            inn_rested_ = true;
        }
        message_ = "Everyone is rested. HP and AP restored.";
        break;
    case Command::Talk: {
        const auto name = member_name(game, static_cast<entt::entity>(id));
        camp_rest_and_talk(world, camp_, roster, StrId{name});
        message_ = name + (id % 2 == 0 ? "   Try Examine to learn an enemy skill."
                                       : "   Skill Ink lets us share what we learn.");
        break;
    }
    case Command::Member:
        member_ = value;
        break;
    case Command::Apprentice: {
        const auto actor = roster.active[member_];
        auto mentor = world.relations().get_exclusive(actor, kRelApprenticeOf);
        if (value == 0) {
            world.registry().remove<Apprenticeship>(actor);
            world.relations().clear_exclusive(actor, kRelApprenticeOf);
            if (world.registry().valid(mentor) &&
                world.relations().sources_for_exclusive(mentor, kRelApprenticeOf).empty())
                world.registry().destroy(mentor);
            message_ = "Left the apprenticeship.";
            break;
        }
        if (!world.registry().valid(mentor)) mentor = world.registry().create();
        apprentice_to_master(world, actor, mentor, entry.choices[value]);
        message_ = "Apprenticed to " + entry.choices[value];
        break;
    }
    case Command::Formation:
        roster.formation = static_cast<FormationKind>(value);
        break;
    case Command::Leader:
        if (id == 1u) {
            if (party_reorder_active(roster, member_, value)) {
                member_ = value;
                message_ = "Reordered active party.";
            }
        } else {
            (void)switch_party_leader(roster, value);
        }
        break;
    case Command::Swap:
        if (party_swap_members(roster, member_, id)) {
            message_ = std::format("Swapped into slot {}.", member_ + 1);
        }
        break;
    case Command::SaveDiary:
        pending_action_ = ActivityAction::SaveDiary;
        break;
    case Command::OpenParty:
        pending_action_ = ActivityAction::OpenParty;
        break;
    case Command::OpenSkills:
        pending_action_ = ActivityAction::OpenSkills;
        break;
    default:
        use_item(game, entry);
    }
}

void Activities::cast(const Session& game) {
    auto& tackle = fishing_.tackle;
    if (!game.catalog.empty()) {
        if (rods_.empty() || lures_.empty() || fish_.empty()) {
            message_ = "Get tackle from the shop.";
            return;
        }
        const auto& rod = *rods_[rod_];
        const auto& lure = *lures_[lure_];
        tackle.rod_id = StrId{item_id(rod.category, rod.id)};
        tackle.lure_id = StrId{item_id(lure.category, lure.id)};
        const auto* stats = prototype(game, "rod", rod.id);
        // Scale the rod's range and strength grades to FishingSession's tension and travel units.
        tackle.max_cast_distance = .36f * static_cast<f32>(number(stats, "range", 50));
        tackle.line_strength = 27.0f + 7.0f * static_cast<f32>(number(stats, "strength"));
    }
    cast_time_ = elapsed_;
    fishing_.cast(0.65f + 0.35f * std::sin(elapsed_ * 3.0f));
    reel_time_ = 0;
    message_ = "Tap Confirm to reel. Ease off when the line goes red.";
}

void Activities::trade(Session& game, usize index) {
    const auto& offer = offers_[index];
    for (const auto& [id, count] : offer.costs) {
        if (quantity(game, id) < count) {
            message_ = "Not enough " + item_name(game, id);
            return;
        }
    }
    auto& items = game.inventory.items;
    if (quantity(game, offer.reward) == std::numeric_limits<i64>::max()) return;
    for (const auto& [id, count] : offer.costs) {
        items.at(id) -= count;
        if (items.at(id) == 0) items.erase(id);
    }
    ++items[offer.reward];
    apply_caps_to_inventory(game.world, game.inventory);
    message_ = "Received " + item_name(game, offer.reward);
}

void Activities::catch_fish(Session& game, FishingCatch& fish) {
    const auto* spot = spots_.empty() ? nullptr : game.prototypes->find("fishing_spot", spots_[spot_]);
    const auto* lure = prototype(game, "lure", lures_[lure_]->id);
    const auto family = number(lure, "family");
    if (family == 4 && spot) {
        fishing_.catches.pop_back();
        for (usize i = 0; i < spot->numbers.size(); ++i) {
            const auto idx = number(spot, "trade_" + std::to_string(i), std::numeric_limits<u32>::max());
            const auto* recipe = prototype(game, "manillo", idx);
            if (!recipe) break;
            Offer offer{item_id(number(recipe, "category"), number(recipe, "item")), {}};
            for (const auto* item : fish_) {
                const auto qty = number(recipe, "fish_" + std::to_string(item->id));
                if (qty) offer.costs.emplace_back(item_id(item->category, item->id), qty);
            }
            if (!offer.costs.empty() && game.items.find(offer.reward)) offers_.push_back(std::move(offer));
        }
        message_ = offers_.empty() ? "No Manillo at this spot." : "Manillo will trade for fish.";
        refresh(game);
        return;
    }
    // Draw from the population at this spot. A rating of nine excludes this lure family.
    auto& rng = fishing_.rng.minigame();
    const auto* chosen = fish_.front();
    u64 total = 0;
    for (const auto* item : fish_) {
        const auto population = spot ? number(spot, "fish_" + std::to_string(item->id)) : 1u;
        if (!population) continue;
        const auto* stats = prototype(game, "fish", item->id);
        const auto rating = number(stats, "lure_" + std::to_string(family));
        if (rating >= 9) continue;
        const u64 weight = static_cast<u64>(population) * (rating <= number(lure, "level") ? 3u : 1u);
        total += weight;
        if (rng.range(1, total) <= weight) chosen = item;
    }
    if (!total) {
        fishing_.catches.pop_back();
        message_ = "Try another lure at this spot.";
        return;
    }
    const auto& record = *chosen;
    const auto* stats = prototype(game, "fish", record.id);
    const f32 average = static_cast<f32>(record.magnitude);
    const f32 maximum = static_cast<f32>(number(stats, "max_cm", record.magnitude));
    caught_ = record.id;
    fish.fish_id = record.name;
    fish.length_cm = std::round(std::min(maximum, average * (.7f + .6f * rng.next_f32())));
    const auto length = static_cast<u32>(fish.length_cm);
    fish.points = catch_score(game, record, length);
    if (length > best_length(game, record.id)) {
        const auto data = std::to_string(length);
        game.world.mod_saves().set(std::format("bof3.fishing.{}", record.id), std::as_bytes(std::span{data}));
    }
    auto& count = game.inventory.items[item_id(record.category, record.id)];
    if (count < std::numeric_limits<i64>::max()) ++count;
    apply_caps_to_inventory(game.world, game.inventory);
    game.flags.set("activity.fishing.catches"_id, game.flags.get("activity.fishing.catches"_id, 0) + 1);
    message_ = std::format("{}    {:.0f} cm    {} points", fish.fish_id, fish.length_cm, fish.points);
}

// AREA030 g_FishingLineBrokeHandlers[0] enters Fishing_LureConsume.
// Item_Remove clears the accessory slot when the last unit is lost.
void Activities::consume_lure(Session& game) {
    if (keep_lures_ || lures_.empty()) return;
    const auto& lure = *lures_[lure_];
    const auto id = item_id(lure.category, lure.id);
    auto& stock = game.inventory.items;
    const auto held = stock.find(id);
    if (held != stock.end()) {
        if (held->second > 1) {
            --held->second;
            return;
        }
        stock.erase(held);
    }
    lures_.erase(lures_.begin() + static_cast<isize>(lure_));
    if (lure_ == lures_.size()) lure_ = 0;
    fishing_.tackle.lure_id = {};
    refresh(game);
}

void Activities::reel(Session& game, u32 pressed, f32 dt) {
    if ((pressed & engine::sim::HostInputConfirm) != 0) reel_time_ = 0.28f;
    const auto fish = fishing_.step_reel(reel_time_ > 0.0f ? 1.0f : 0.0f, dt);
    reel_time_ = std::max(0.0f, reel_time_ - dt);
    if (fish && !fish_.empty()) {
        catch_fish(game, fishing_.catches.back());
    } else if (fish) {
        const auto award = std::min<i64>(fish->points / 10u, std::numeric_limits<i64>::max() - game.inventory.zenny);
        game.inventory.zenny += award;
        apply_caps_to_inventory(game.world, game.inventory);
        message_ = std::format("Man o' War    {:.0f} cm    {} points    +{} Z", fish->length_cm, fish->points, award);
    } else if (!fishing_.hooked) {
        consume_lure(game);
        message_ = "The line snapped!";
    }
}

bool Activities::update(Session& game, u32 pressed, f32 dt) {
    using namespace engine::sim;
    elapsed_ += dt;
    if ((pressed & HostInputCancel) != 0) {
        if (menu_.cancel()) return false;
        if (page_ != Page::Home) {
            menu_.cursor = parent_cursor_;
            page_ = Page::Home;
            message_.clear();
            refresh(game);
            return false;
        }
        if (activity_ == Activity::Camp) exit_camp(camp_, game.area);
        return true;
    }
    if (page_ == Page::Well) {
        well_action(game, pressed, dt);
        return false;
    }
    if (activity_ == Activity::Fishing && fishing_.hooked) {
        reel(game, pressed, dt);
        return false;
    }
    if (entries_.empty()) return false;
    const usize previous = menu_.cursor;
    if ((pressed & HostInputPrevious) != 0) menu_.move_vertical(-static_cast<i32>(page_size()));
    if ((pressed & HostInputNext) != 0) menu_.move_vertical(static_cast<i32>(page_size()));
    if ((pressed & HostInputUp) != 0) menu_.move_vertical(-1);
    if ((pressed & HostInputDown) != 0) menu_.move_vertical(1);
    if (menu_.cursor != previous) message_.clear();
    if ((pressed & HostInputLeft) != 0) menu_.adjust_horizontal(-1);
    if ((pressed & HostInputRight) != 0) menu_.adjust_horizontal(1);
    if ((pressed & HostInputConfirm) == 0) return false;

    const auto& entry = entries_[menu_.cursor];
    message_.clear();
    if (entry.choices.empty()) {
        apply(game, entry, 0);
    } else {
        const auto commit = menu_.confirm();
        if (!commit || commit->old_value == commit->new_value) return false;
        apply(game, entry, static_cast<usize>(commit->new_value));
    }
    refresh(game);
    return false;
}

namespace {
constexpr Vec4 navy{0.04f, 0.07f, 0.15f, 1.0f};
constexpr Vec4 slate{0.09f, 0.16f, 0.26f, 1.0f};
constexpr Vec4 teal{0.45f, 0.92f, 0.82f, 1.0f};
constexpr Vec4 gold{1.0f, 0.79f, 0.42f, 1.0f};
constexpr Vec4 paper{1.0f, 0.96f, 0.84f, 1.0f};

void draw_fishing(RenderFrameOutput& frame, const FishingSession& fishing, f32 elapsed, f32 scale) {
    const f32 power = .65f + .35f * std::sin(elapsed * 3.0f);
    const f32 tension = fishing.line_tension / fishing.tackle.line_strength;
    label(frame, .092f, .63f, .033f * scale, fishing.hooked ? "Line tension" : "Cast power", paper);
    rect(frame, .33f, .643f, .56f, .018f, slate);
    const bool warn = fishing.hooked && tension > .76f;
    rect(frame, .33f, .643f, .56f * (fishing.hooked ? tension : power), .018f, warn ? Vec4{1, .32f, .22f, 1} : teal);
}
} // namespace

Str Activities::selected_help(const Session& game) const {
    if (entries_.empty()) return {};
    const auto& entry = entries_[menu_.cursor];
    const auto& option = menu_.rows[menu_.cursor];
    const auto selection = static_cast<usize>(editing() ? option.draft_value : option.value);
    switch (entry.command) {
    case Command::Trade: {
        Str help;
        for (const auto& [id, qty] : offers_[entry.id].costs) {
            if (!help.empty()) help += "   ";
            help += std::format("{} {}/{}", item_name(game, id), quantity(game, id), qty);
        }
        return help;
    }
    case Command::Spot: {
        const auto* spot = game.prototypes->find("fishing_spot", spots_[selection]);
        Str names = spot && spot->numbers.contains("trade_0") ? "Manillo" : "";
        for (const auto* item : fish_) {
            if (!number(spot, "fish_" + std::to_string(item->id))) continue;
            if (!names.empty()) names += ", ";
            names += item->name;
        }
        return names;
    }
    case Command::Rod:
        return rods_[selection]->description;
    case Command::Lure:
        return lures_[selection]->description;
    case Command::Store:
        return "Choose a merchant or sell from inventory.";
    case Command::View: {
        const auto* fish = catalog_item(game, item_id(0, static_cast<u32>(entry.id)));
        return fish ? fish->description : Str{};
    }
    case Command::Buy:
    case Command::Sell:
    case Command::Equip:
    case Command::Use: {
        if (const auto* record = catalog_item(game, entry.id)) return record->description;
        break;
    }
    case Command::Teach:
    case Command::Record: {
        const auto ability = std::ranges::find(game.abilities, entry.id, &bof3::Ability::id);
        if (ability != game.abilities.end()) return ability->description;
        break;
    }
    case Command::Apprentice:
        return master_text(game, entry.choices[selection], "description");
    default:
        break;
    }
    return game_help(game, entry);
}

void Activities::draw(Session& game, RenderFrameOutput& frame, f32 aspect, engine::sim::HostBridge* host) const {
    const f32 scale = std::clamp(aspect * .75f, .26f, 1.0f);
    frame.status_banner = message_;
    frame.menu_editing = editing();
    if (host) {
        draw_window(*host, .05f, .06f, .90f, .88f);
        if (member_ < game.roster.active.size()) {
            const auto actor = game.roster.active[member_];
            const auto* who = game.world.registry().try_get<MemberName>(actor);
            if (who) draw_portrait(*host, actor_index(who->name, 0), .526f, .09f, .098f * scale);
        }
    }
    label(frame, .09f, .10f, .054f * scale, titles[static_cast<usize>(activity_)], paper);
    label(frame, .66f, .11f, .033f * scale, std::format("{} Zenny", game.inventory.zenny), gold);
    if (host && !game_content(*host).art.empty()) draw_game(*host, std::min(1.0f, aspect));
    const usize rows = page_size();
    const usize first = menu_.cursor / rows * rows;
    for (usize i = first; i < std::min(entries_.size(), first + rows); ++i) {
        const auto& option = menu_.rows[i];
        const f32 y = .21f + .076f * static_cast<f32>(i - first);
        const bool selected = i == menu_.cursor;
        const Vec4 ink = selected ? navy : paper;
        const Vec4 highlight = editing() ? teal : gold;
        rect(frame, .087f, y, .826f, .066f, selected ? highlight : slate);
        if (selected && host) draw_cursor(*host, .067f, y + .02f, .025f * scale);
        const bool reeling = entries_[i].command == Command::Cast && fishing_.hooked;
        label(frame, .11f, y + .011f, .034f * scale, reeling ? "Reel in" : StrView{option.label}, ink);
        if (!option.editable) continue;
        const bool draft = menu_.is_editing_row(i);
        auto choice = entries_[i].choices[static_cast<usize>(draft ? option.draft_value : option.value)];
        if (entries_[i].command == Command::Job && host) {
            draw_job(*host, static_cast<FairyJob>(draft ? option.draft_value : option.value), .79f, y + .014f,
                     .037f * scale);
        }
        if (entries_[i].command == Command::Apprentice) {
            auto display = master_text(game, choice, "name");
            if (!display.empty()) choice = std::move(display);
        }
        label(frame, .56f, y + .011f, .034f * scale, draft ? "<  " + choice + "  >" : choice, ink);
    }
    if (entries_.size() > rows) {
        label(frame, .80f, .17f, .024f * scale, std::format("{} / {}", menu_.cursor + 1, entries_.size()), teal);
    }

    Str detail;
    if (activity_ == Activity::Shop && !game.stores.empty()) {
        detail = service_ ? std::format("Merchant {:02}", *service_)
                          : std::format("{}    /    Up from the first row to change merchant",
                                        entries_.back().choices[store_]);
    } else if (activity_ == Activity::Inn) {
        detail = "Restore the HP and AP of the entire party, including reserves.";
    } else if (activity_ == Activity::Master && entries_.size() > 1) {
        const auto& option = menu_.rows[1];
        const i32 chosen = menu_.is_editing_row(1) ? option.draft_value : option.value;
        const auto* master = game.masters.find(entries_[1].choices[static_cast<usize>(chosen)]);
        if (master) {
            detail = std::format("Growth    HP {:+}    AP {:+}    PWR {:+}    DEF {:+}    AGL {:+}    INT {:+}",
                                 master->hp_mod, master->ap_mod, master->pwr_mod, master->def_mod, master->agl_mod,
                                 master->intel_mod);
            if (!master->milestone_skills.empty()) {
                const auto& [levels, skill] = master->milestone_skills.front();
                label(frame, .11f, .407f, .030f * scale,
                      std::format("First lesson    {} after {} levels", skill_name(game, skill), levels), paper);
            }
        } else {
            detail = "Choose a Master to change your growth on level up.";
        }
    } else if (activity_ == Activity::Fishing) {
        if (page_ == Page::Album) {
            // AREA030 Fishing_TotalScore wraps to 16 bits before Fishing_DrawRank compares thresholds.
            constexpr std::array<u16, 12> thresholds{100,  300,  500,  1000, 1500, 2000,
                                                     3000, 4000, 5000, 7000, 9000, 9500};
            u16 total = 0;
            for (const auto* fish : fish_) {
                const auto best = best_length(game, fish->id);
                if (best) total = static_cast<u16>(total + catch_score(game, *fish, best));
            }
            const auto rank = std::ranges::upper_bound(thresholds, total) - thresholds.begin();
            detail = std::format("Fish records    {} points    Rank {}", total, rank);
        } else if (offers_.empty()) {
            draw_fishing(frame, fishing_, elapsed_, scale);
            detail = std::format("{}    /    {} caught", fishing_.spot_id, fishing_.catches.size());
        } else {
            detail = "Manillo    /    Fish owned and required";
        }
    } else if (activity_ == Activity::FairyVillage && !village_art_) {
        detail = std::format("Day {}    Food {}    Rooms {} / {}", village_.generation_ticks, village_.food_stock,
                             village_.built_room_count(), village_.rooms.size());
        for (usize i = 0; i < village_.rooms.size(); ++i) {
            const auto& room = village_.rooms[i];
            const f32 x = .09f + .137f * static_cast<f32>(i);
            rect(frame, x, .63f, .115f, .014f, slate);
            rect(frame, x, .63f, .115f * static_cast<f32>(room.progress) / static_cast<f32>(room.build_threshold),
                 .014f, teal);
            label(frame, x, .58f, .023f * scale, jobs[static_cast<usize>(room.specialty)], room.built ? teal : paper);
        }
    } else if (activity_ == Activity::Minigame || activity_ == Activity::FairyVillage) {
        detail = game_detail();
    } else if (activity_ == Activity::Skills) {
        detail = std::format("Skill Ink    x{}     /     {} recorded", quantity(game, kSkillInk),
                             game.notes.stored_skills.size());
    } else if (member_ < game.roster.active.size()) {
        const auto actor = game.roster.active[member_];
        const auto* stats = game.world.registry().try_get<ActorStats>(actor);
        if (stats)
            detail = std::format("{}    Lv {}    HP {} / {}    AP {} / {}", member_name(game, actor), stats->level,
                                 stats->hp, stats->max_hp, stats->ap, stats->max_ap);
    }
    label(frame, .09f, .702f, .030f * scale, detail, teal);
    const Str help = message_.empty() ? selected_help(game) : message_;
    const f32 help_scale = std::min(.030f * scale, aspect * 1.35f / static_cast<f32>(std::max<usize>(1, help.size())));
    label(frame, .09f, .765f, help_scale, help, gold);
    rect(frame, .09f, .84f, .82f, .003f, slate);
    label(frame, .09f, .865f, .027f * scale,
          editing() ? "Left / Right    Adjust     Confirm    Apply     Cancel    Revert"
                    : "Up / Down    Browse     Confirm    Select     Cancel    Back",
          paper);
}
} // namespace bof3
