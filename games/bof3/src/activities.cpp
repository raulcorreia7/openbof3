#include "activities.hpp"

#include "draw.hpp"
#include "party_catalog.hpp"
#include "session.hpp"
#include "sprite.hpp"
#include "ui_assets.hpp"

#include <algorithm>
#include <array>
#include <cctype>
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

constexpr auto formation_names =
    std::to_array<StrView>({"Default", "Attack", "Defense", "Chain", "Refuge", "Magic", "Custom"});

constexpr auto item_tab_names = std::to_array<StrView>({"All", "Consumables", "Gear", "Vital Items"});

constexpr auto shop_category_names =
    std::to_array<StrView>({"Consumable", "Weapon", "Armor", "Accessory", "Vital Item"});

constexpr auto resistance_labels = std::to_array<StrView>({"Wk!", "Wk", "--", "25%", "50%", "75%", "Nul", "Abs"});

StrView formation_label(FormationKind kind) noexcept {
    const auto idx = static_cast<usize>(kind);
    return idx < formation_names.size() ? formation_names[idx] : "Default";
}

StrView shop_category_label(ItemCategory category) noexcept {
    const auto idx = static_cast<usize>(category);
    return idx < shop_category_names.size() ? shop_category_names[idx] : "Item";
}

bool item_tab_matches(u8 tab, const ItemDef* def) noexcept {
    switch (tab) {
    case 1u:
        return def && def->category == ItemCategory::Consumable;
    case 2u:
        return def && (def->category == ItemCategory::Weapon || def->category == ItemCategory::Armor ||
                       def->category == ItemCategory::Accessory);
    case 3u:
        return def && def->category == ItemCategory::KeyItem;
    default:
        return true;
    }
}

u32 cycle_shop_qty(u32 current, bool forward) noexcept {
    if (forward) {
        if (current == 1u) return 5u;
        if (current == 5u) return 10u;
        return 1u;
    }
    if (current == 1u) return 10u;
    if (current == 10u) return 5u;
    return 1u;
}

bool has_any_status(const CharacterProgression* state) noexcept {
    return state &&
           (state->poisoned || state->confused || state->blind || state->asleep || state->egg || state->berserk);
}

Str status_badges(const CharacterProgression* state) {
    if (!state) return {};
    Str out;
    const auto add = [&](bool active, StrView tag) {
        if (!active) return;
        if (!out.empty()) out += ' ';
        out += tag;
    };
    add(state->poisoned, "PSN");
    add(state->blind, "BLD");
    add(state->confused, "CNF");
    add(state->asleep, "SLP");
    add(state->egg, "EGG");
    add(state->berserk, "BSK");
    return out;
}

bool is_named_status_cure(const Item* record) noexcept {
    if (!record) return false;
    const StrView name = record->name;
    return name == "Panacea" || name == "Eye Drops" || name == "Smelling Salts" || name == "Remedy";
}

bool recover(i64& value, i64 maximum, i64 amount) {
    if (value < 0 || value >= maximum) return false;
    value += std::min(amount, maximum - value);
    return true;
}

bool use_medicine(Session& game, entt::entity actor, usize slot, u32 effect, const Item* record) {
    auto& registry = game.world.registry();
    auto* st = registry.try_get<ActorStats>(actor);
    if (!st) return false;
    const ActorStats eff = compute_effective_stats(game.world, actor, game.items, game.roster.formation, slot);
    const i64 max_hp = std::max<i64>(1, eff.max_hp);
    const i64 max_ap = std::max<i64>(0, eff.max_ap);
    if (effect == 13 && st->hp == 0) return recover(st->hp, max_hp, 1);
    if (st->hp <= 0) return false;
    auto* state = registry.try_get<CharacterProgression>(actor);
    const auto purge = [&] {
        if (!has_any_status(state)) return false;
        char_clear_status(state, true);
        return true;
    };
    // These are FIRST.EMI help references. Only apply the field effects described by the item.
    switch (effect) {
    case 416:
    case 426:
        return recover(st->hp, max_hp, 1);
    case 369:
        return recover(st->hp, max_hp, 5);
    case 1:
    case 417:
    case 427:
        return recover(st->hp, max_hp, 20);
    case 2:
    case 419:
        return recover(st->hp, max_hp, 40);
    case 422:
    case 424:
    case 430:
        return recover(st->hp, max_hp, 80);
    case 3:
    case 5:
        return recover(st->hp, max_hp, 100);
    case 425:
    case 435:
        return recover(st->hp, max_hp, 240);
    case 4:
        return recover(st->hp, max_hp, max_hp);
    case 420:
    case 429:
        return recover(st->ap, max_ap, 5);
    case 6:
    case 431:
        return recover(st->ap, max_ap, 20);
    case 7:
        return recover(st->ap, max_ap, 100);
    case 9:
    case 428:
        if (!state || !state->poisoned) return false;
        char_clear_status(state, true);
        return true;
    case 10:
    case 11:
    case 12:
        return purge();
    case 14:
    case 436: {
        const bool changed = purge();
        return recover(st->hp, max_hp, max_hp) || changed;
    }
    default:
        if (record && record->name == "Antidote") {
            if (!state || !state->poisoned) return false;
            char_clear_status(state, true);
            return true;
        }
        if (is_named_status_cure(record)) return purge();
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
    shop_qty_ = 1u;
    item_tab_ = 0u;
    status_detail_ = false;
    sell_only_shop_ = false;
    message_.clear();
    switch (activity_) {
    case Activity::Shop:
        store_ = service.value_or(game.stores.size() > 1 ? 1u : 0u);
        store_ = std::min(store_, game.stores.size());
        sell_only_shop_ = !game.stores.empty() && store_ == game.stores.size();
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
    const i64 batch = static_cast<i64>(std::max(1u, shop_qty_));
    const bool sell_only = sell_only_shop_ || (!game.stores.empty() && store_ == game.stores.size());
    const auto offer = [&](const ShopEntry& entry) {
        const auto id = entry.proto_id;
        const auto* item = game.items.find(id);
        if (item && (item->category == ItemCategory::KeyItem || item->price == 0)) return;
        const i64 unit_cost = quote(entry, false);
        const Str label_text = batch > 1
                                   ? std::format("Buy {} x{}  {} Z", item_name(game, id), batch, unit_cost * batch)
                                   : std::format("Buy {}  {} Z", item_name(game, id), unit_cost);
        row(Command::Buy, label_text, id);
    };
    if (!sell_only) {
        if (store_ < game.stores.size()) {
            for (const auto& [category, index] : game.stores[store_].slots) {
                const auto it = std::ranges::find(game.shop.entries, item_id(category, index), &ShopEntry::proto_id);
                if (it != game.shop.entries.end()) offer(*it);
            }
        } else if (game.stores.empty() || store_ > game.stores.size()) {
            for (const auto& entry : game.shop.entries) offer(entry);
        }
    }
    for (const auto& entry : game.shop.entries) {
        const auto id = entry.proto_id;
        const auto qty = quantity(game, id);
        const auto* item = game.items.find(id);
        if (qty <= 0 || (item && (item->category == ItemCategory::KeyItem || item->price == 0))) continue;
        const i64 sell_count = std::min(batch, qty);
        const i64 unit_val = quote(entry, true);
        const Str label_text =
            batch > 1 ? std::format("Sell {} x{}  {} Z", item_name(game, id), sell_count, unit_val * sell_count)
                      : std::format("Sell {}  {} Z", item_name(game, id), unit_val);
        row(Command::Sell, label_text, id);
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
            if (!item_tab_matches(item_tab_, def)) continue;
            row(Command::Use, std::format("{}    x{}", item_name(game, id), quantity(game, id)), id);
        } else if (def && gear_slot(game, *def)) {
            if (!can_equip(game, actor, id)) {
                row(Command::Equip, std::format("{}  (locked)", def->id), id);
                continue;
            }
            row(Command::Equip, std::format("Equip {}", def->id), id);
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
        if (ok) char_rebuild_stats(world, actor, game.items, game.roster.formation, member_);
        message_ = ok ? "Equipped " + def->id : "Cannot equip that item.";
        break;
    }
    case Command::Remove: {
        const bool ok = unequip_item(world, actor, StrId{id}, inventory);
        if (ok) char_rebuild_stats(world, actor, game.items, game.roster.formation, member_);
        message_ = ok ? "Returned to inventory." : "Slot is empty.";
        break;
    }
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
        for (usize slot = 0; slot < game.roster.active.size(); ++slot) {
            const auto target = game.roster.active[slot];
            if (all || target == actor) used |= use_medicine(game, target, slot, effect, record);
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
        sell_only_shop_ = !game.stores.empty() && store_ == game.stores.size();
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
        if (sell_only_shop_) {
            message_ = "This merchant only buys items.";
            break;
        }
        const auto it = std::ranges::find(game.shop.entries, id, &ShopEntry::proto_id);
        const auto rate = shop_rate(game, store_);
        const i64 requested = static_cast<i64>(std::max(1u, shop_qty_));
        i64 buy_qty = requested;
        if (it != game.shop.entries.end()) {
            const i64 unit_cost = shop_price(world, *it, false, rate);
            if (unit_cost > 0 && inv.zenny >= unit_cost) {
                buy_qty = std::min(buy_qty, inv.zenny / unit_cost);
            } else if (unit_cost > 0) {
                buy_qty = 1;
            }
            if (store_ >= game.stores.size() && it->stock > 0) {
                buy_qty = std::min(buy_qty, it->stock);
            }
            buy_qty = std::max<i64>(1, buy_qty);
        }
        const bool ok = shop_buy_item(world, inv, game.shop, id, buy_qty, rate);
        // GAME records are permanent offers. Only native finite stock tracks depletion.
        if (ok && store_ < game.stores.size()) {
            std::ranges::find(game.shop.entries, id, &ShopEntry::proto_id)->stock += buy_qty;
        }
        if (!ok) {
            message_ = "Out of stock or short of Zenny.";
        } else if (buy_qty > 1) {
            message_ =
                std::format("Bought {} x{}    Now carrying {}", item_name(game, id), buy_qty, quantity(game, id));
        } else {
            message_ = std::format("Bought {}    Now carrying {}", item_name(game, id), quantity(game, id));
        }
        break;
    }
    case Command::Sell: {
        const auto it = std::ranges::find(game.shop.entries, id, &ShopEntry::proto_id);
        const auto rate = page_ == Page::Antiques ? ShopRate::Antiques : ShopRate::Standard;
        const i64 owned = quantity(game, id);
        const i64 sell_qty = std::clamp<i64>(static_cast<i64>(std::max(1u, shop_qty_)), 1, std::max<i64>(1, owned));
        const bool ok = it != game.shop.entries.end() && shop_sell_item(world, inv, id, sell_qty, it->base_price, rate);
        if (!ok) {
            message_ = "No stock to sell.";
        } else if (sell_qty > 1) {
            message_ = std::format("Sold {} x{}", item_name(game, id), sell_qty);
        } else {
            message_ = "Sold " + item_name(game, id);
        }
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
    const bool in_shop = activity_ == Activity::Shop || page_ == Page::Store;
    const bool next_pressed = (pressed & HostInputNext) != 0;
    const bool prev_pressed = (pressed & HostInputPrevious) != 0;
    if (!editing() && (next_pressed || prev_pressed)) {
        if (activity_ == Activity::Party) {
            status_detail_ = !status_detail_;
            return false;
        }
        if (activity_ == Activity::Items) {
            item_tab_ = static_cast<u8>((item_tab_ + (next_pressed ? 1u : 3u)) % item_tab_names.size());
            menu_.cursor = 0;
            message_.clear();
            refresh(game);
            return false;
        }
        if (in_shop) {
            shop_qty_ = cycle_shop_qty(shop_qty_, next_pressed);
            refresh(game);
            return false;
        }
    }
    if (entries_.empty()) return false;
    if (activity_ == Activity::Items && !editing() && (pressed & HostInputAuxWest) != 0) {
        const auto& selected = entries_[menu_.cursor];
        if (selected.command == Command::Use) {
            const auto* def = game.items.find(selected.id);
            if (def && def->category == ItemCategory::KeyItem) {
                message_ = "Cannot drop a vital item.";
            } else {
                const auto it = game.inventory.items.find(selected.id);
                if (it != game.inventory.items.end() && it->second > 0) {
                    const Str dropped = item_name(game, selected.id);
                    if (--it->second == 0) game.inventory.items.erase(it);
                    message_ = "Dropped " + dropped;
                    refresh(game);
                }
            }
        }
        return false;
    }
    const usize previous = menu_.cursor;
    if (prev_pressed) menu_.move_vertical(-static_cast<i32>(page_size()));
    if (next_pressed) menu_.move_vertical(static_cast<i32>(page_size()));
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
constexpr Vec4 teal{0.45f, 0.92f, 0.82f, 1.0f};
constexpr Vec4 gold{1.0f, 0.79f, 0.42f, 1.0f};
constexpr Vec4 paper{1.0f, 0.96f, 0.84f, 1.0f};
constexpr Vec4 good_green{0.35f, 0.95f, 0.50f, 1.0f};
constexpr Vec4 bad_red{1.0f, 0.36f, 0.32f, 1.0f};
constexpr Vec4 muted{0.62f, 0.68f, 0.78f, 1.0f};
constexpr Vec4 panel_border{0.35f, 0.52f, 0.72f, 0.85f};
constexpr Vec4 hp_green{0.30f, 0.88f, 0.46f, 1.0f};
constexpr Vec4 hp_amber{0.96f, 0.76f, 0.24f, 1.0f};
constexpr Vec4 ap_cyan{0.34f, 0.76f, 0.98f, 1.0f};
constexpr Vec4 row_bg{0.05f, 0.10f, 0.20f, 0.44f};
constexpr Vec4 row_sel{0.22f, 0.42f, 0.72f, 0.48f};
constexpr Vec4 row_edit{0.16f, 0.46f, 0.62f, 0.54f};

Vec4 activity_hp_color(f32 ratio) noexcept {
    if (ratio < 0.25f) return bad_red;
    if (ratio < 0.50f) return hp_amber;
    return hp_green;
}

void draw_fishing(RenderFrameOutput& frame, const FishingSession& fishing, f32 elapsed, f32 scale) {
    const f32 power = .65f + .35f * std::sin(elapsed * 3.0f);
    const f32 tension = fishing.line_tension / fishing.tackle.line_strength;
    label(frame, .092f, .63f, .033f * scale, fishing.hooked ? "Line tension" : "Cast power", paper);
    const bool warn = fishing.hooked && tension > .76f;
    draw_gauge(frame, .33f, .641f, .56f, .020f, std::clamp(fishing.hooked ? tension : power, 0.0f, 1.0f),
               warn ? Vec4{1, .32f, .22f, 1} : teal, 14u);
}

void draw_panel_box(RenderFrameOutput& frame, Span<const engine::sim::RenderImage> art, f32 aspect, f32 x, f32 y, f32 w,
                    f32 h) {
    draw_window_art(frame, art, aspect, x, y, w, h, 12u, false);
}

f32 fit_height(f32 desired, f32 aspect, f32 width_budget, usize chars) {
    const f32 limit = aspect * width_budget / static_cast<f32>(std::max<usize>(1u, chars));
    return std::min(desired, limit);
}

i64 equipment_weight(const Session& game, const ActorStats& stats) {
    i64 total = 0;
    for (const auto& slot : stats.equipment) {
        if (const auto* def = game.items.find(slot.item_proto_id); def && def->agl_bonus < 0) {
            total += -def->agl_bonus;
        }
    }
    return total;
}

Str lowercase_id(StrView text) {
    Str out;
    out.reserve(text.size());
    for (const char ch : text) out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    return out;
}

std::array<u8, 9> actor_resistances(const Session& game, entt::entity actor) {
    std::array<u8, 9> ranks{2u, 2u, 2u, 2u, 2u, 5u, 2u, 2u, 2u};
    const auto& registry = game.world.registry();
    if (const auto* who = registry.try_get<MemberName>(actor); who && game.prototypes) {
        if (const auto* def = game.prototypes->find("character", lowercase_id(who->name))) {
            for (usize i = 0; i < ranks.size(); ++i) {
                const auto it = def->numbers.find("resistance_" + std::to_string(i));
                if (it != def->numbers.end() && it->second >= 0.0 && it->second <= 7.0) {
                    ranks[i] = static_cast<u8>(it->second);
                }
            }
        }
    }
    if (const auto* stats = registry.try_get<ActorStats>(actor)) {
        for (const auto& slot : stats->equipment) {
            const auto* rec = catalog_item(game, slot.item_proto_id);
            if (!rec || rec->category == static_cast<u32>(ItemCategory::Weapon) || rec->elements == 0u) continue;
            for (usize i = 0; i < ranks.size(); ++i) {
                if ((rec->elements & (1u << i)) != 0u && ranks[i] < 6u) ++ranks[i];
            }
        }
    }
    return ranks;
}

StrView slot_tag(StrId slot_id) noexcept {
    if (slot_id == "weapon"_id) return "WPN";
    if (slot_id == "shield"_id) return "SHD";
    if (slot_id == "head"_id) return "HD ";
    if (slot_id == "armor"_id) return "ARM";
    return "ACC";
}

Str item_bonus_tag(const ItemDef& def) {
    Str out;
    const auto add = [&](i64 val, StrView suffix) {
        if (val == 0) return;
        if (!out.empty()) out += ' ';
        out += std::format("{:+}{}", val, suffix);
    };
    add(def.pwr_bonus, "P");
    add(def.def_bonus, "D");
    add(def.intel_bonus, "I");
    add(def.agl_bonus, "A");
    return out;
}

void draw_stat_cell(RenderFrameOutput& frame, f32 x, f32 y, f32 h, StrView name, i64 value, i64 delta) {
    label(frame, x, y, h, std::format("{} {}", name, value), paper, 20u);
    if (delta != 0) {
        label(frame, x + 0.095f, y, h, std::format("{:+}", delta), delta > 0 ? good_green : bad_red, 20u);
    }
}

void draw_status_panel(Session& game, RenderFrameOutput& frame, Span<const engine::sim::RenderImage> art,
                       usize active_idx, Activity activity, bool detail_page, const Opt<EquipStatDiff>& equip_diff,
                       f32 scale, f32 aspect) {
    if (active_idx >= game.roster.active.size()) return;
    const auto actor = game.roster.active[active_idx];
    const auto& registry = game.world.registry();
    const auto* base = registry.try_get<ActorStats>(actor);
    if (!base) return;

    draw_panel_box(frame, art, aspect, 0.558f, 0.195f, 0.357f, 0.488f);
    const ActorStats eff = compute_effective_stats(game.world, actor, game.items, game.roster.formation, active_idx);
    const ExpProgress exp = char_get_exp_progress(game.world, actor, game.prototypes);
    const auto* prog = registry.try_get<CharacterProgression>(actor);
    const Str badges = status_badges(prog);

    const Str header = std::format("{}  Lv {}", member_name(game, actor), base->level);
    label(frame, 0.574f, 0.203f, fit_height(0.028f * scale, aspect, 0.36f, header.size()), header, gold, 20u);
    label(frame, 0.790f, 0.205f, 0.024f * scale, badges.empty() ? "OK" : StrView{badges},
          badges.empty() ? teal : bad_red, 20u);

    const i64 max_hp = std::max<i64>(1, eff.max_hp);
    const i64 max_ap = std::max<i64>(0, eff.max_ap);
    const f32 hp_ratio = std::clamp(static_cast<f32>(base->hp) / static_cast<f32>(max_hp), 0.0f, 1.0f);
    const f32 ap_ratio =
        max_ap > 0 ? std::clamp(static_cast<f32>(base->ap) / static_cast<f32>(max_ap), 0.0f, 1.0f) : 0.0f;
    label(frame, 0.574f, 0.233f, 0.024f * scale, std::format("HP {}/{}", base->hp, eff.max_hp), paper, 20u);
    label(frame, 0.745f, 0.233f, 0.024f * scale, std::format("AP {}/{}", base->ap, eff.max_ap), paper, 20u);
    draw_gauge(frame, 0.574f, 0.258f, 0.155f, 0.011f, hp_ratio, activity_hp_color(hp_ratio), 14u);
    draw_gauge(frame, 0.745f, 0.258f, 0.155f, 0.011f, ap_ratio, ap_cyan, 14u);

    // Retail Menu_DrawExperienceWindow readout and progress bar.
    label(frame, 0.574f, 0.276f, 0.023f * scale, std::format("EXP {} / {}", exp.current_exp, exp.next_level_exp), teal,
          20u);
    draw_gauge(frame, 0.574f, 0.302f, 0.326f, 0.012f, std::clamp(exp.ratio, 0.0f, 1.0f), gold, 14u);

    const f32 stat_h = 0.025f * scale;
    draw_stat_cell(frame, 0.574f, 0.323f, stat_h, "PWR", eff.pwr, equip_diff ? equip_diff->delta_pwr : 0);
    draw_stat_cell(frame, 0.742f, 0.323f, stat_h, "DEF", eff.def, equip_diff ? equip_diff->delta_def : 0);
    draw_stat_cell(frame, 0.574f, 0.353f, stat_h, "AGL", eff.agl, equip_diff ? equip_diff->delta_agl : 0);
    draw_stat_cell(frame, 0.742f, 0.353f, stat_h, "INT", eff.intel, equip_diff ? equip_diff->delta_intel : 0);
    label(frame, 0.574f, 0.384f, 0.023f * scale,
          std::format("WT {}   Form {}", equipment_weight(game, *base), formation_label(game.roster.formation)), muted,
          20u);

    rect(frame, 0.574f, 0.415f, 0.326f, 0.002f, panel_border, 15u);

    const usize known_skills = available_abilities(game, actor).size();
    const auto* pupil = registry.try_get<Apprenticeship>(actor);
    Str master_line = "Master: Independent";
    if (pupil && !pupil->master_id.empty()) {
        Str display = master_text(game, pupil->master_id, "name");
        if (display.empty()) display = pupil->master_id;
        master_line = std::format("Master: {} (+{} Lv)", display, pupil->levels_gained);
    }

    if (activity == Activity::Party && detail_page) {
        const auto ranks = actor_resistances(game, actor);
        const auto r = [&](usize idx) { return resistance_labels[std::min<usize>(ranks[idx], 7u)]; };
        label(frame, 0.574f, 0.425f, 0.024f * scale, "ELEMENTAL AFFINITIES", gold, 20u);
        label(frame, 0.574f, 0.455f, 0.023f * scale, std::format("Fire {}  Ice {}  Elec {}", r(0), r(1), r(2)), paper,
              20u);
        label(frame, 0.574f, 0.485f, 0.023f * scale, std::format("Erth {}  Wind {}  Holy {}", r(3), r(4), r(5)), paper,
              20u);
        label(frame, 0.574f, 0.515f, 0.023f * scale, std::format("Psi  {}  Stat {}  Dth  {}", r(6), r(7), r(8)), paper,
              20u);
        label(frame, 0.574f, 0.551f, 0.024f * scale, std::format("Known Skills: {}", known_skills), teal, 20u);
        label(frame, 0.574f, 0.583f, fit_height(0.024f * scale, aspect, 0.54f, master_line.size()), master_line, paper,
              20u);
        label(frame, 0.574f, 0.616f, 0.023f * scale,
              std::format("Skill Notes Bank: {}", game.notes.stored_skills.size()), muted, 20u);
        label(frame, 0.574f, 0.648f, 0.022f * scale, "Next / Prev: Equipment view", gold, 20u);
        return;
    }

    label(frame, 0.574f, 0.425f, 0.024f * scale, "EQUIPPED", gold, 20u);
    if (base->equipment.empty()) {
        label(frame, 0.574f, 0.456f, 0.024f * scale, "No gear equipped", muted, 20u);
    } else {
        const usize shown = std::min<usize>(base->equipment.size(), 4u);
        for (usize i = 0; i < shown; ++i) {
            const auto& slot = base->equipment[i];
            const auto* def = game.items.find(slot.item_proto_id);
            const Str bonus = def ? item_bonus_tag(*def) : Str{};
            const Str line =
                bonus.empty()
                    ? std::format("{} {}", slot_tag(slot.slot_id), item_name(game, slot.item_proto_id))
                    : std::format("{} {} {}", slot_tag(slot.slot_id), item_name(game, slot.item_proto_id), bonus);
            label(frame, 0.574f, 0.454f + 0.030f * static_cast<f32>(i),
                  fit_height(0.023f * scale, aspect, 0.54f, line.size()), line, paper, 20u);
        }
    }

    label(frame, 0.574f, 0.584f, fit_height(0.024f * scale, aspect, 0.54f, master_line.size()), master_line,
          pupil && !pupil->master_id.empty() ? teal : paper, 20u);
    label(frame, 0.574f, 0.616f, 0.024f * scale, std::format("Known Skills: {}", known_skills), paper, 20u);
    if (activity == Activity::Party) {
        label(frame, 0.574f, 0.648f, 0.022f * scale, "Next / Prev: Affinities & skills", gold, 20u);
    } else if (activity == Activity::Equipment) {
        label(frame, 0.574f, 0.648f, 0.022f * scale, "Confirm: Equip / Remove", gold, 20u);
    } else if (activity == Activity::Skills) {
        label(frame, 0.574f, 0.648f, 0.022f * scale,
              std::format("Ink x{}   Notes: {}", quantity(game, kSkillInk), game.notes.stored_skills.size()), gold,
              20u);
    } else if (activity == Activity::Master) {
        label(frame, 0.574f, 0.648f, 0.022f * scale, "Confirm: Change Master", gold, 20u);
    }
}

void draw_shop_panel(Session& game, RenderFrameOutput& frame, Span<const engine::sim::RenderImage> art, bool has_item,
                     bool is_sell, u64 item_proto_id, u32 shop_qty, usize store, bool sell_only, bool antiques,
                     f32 scale, f32 aspect) {
    draw_panel_box(frame, art, aspect, 0.558f, 0.195f, 0.357f, 0.488f);
    const auto* def = has_item ? game.items.find(item_proto_id) : nullptr;
    StrView category = sell_only ? "Sell Only" : "Merchant";
    if (def) category = shop_category_label(def->category);
    label(frame, 0.574f, 0.205f, 0.027f * scale, category, gold, 20u);
    label(frame, 0.775f, 0.205f, 0.026f * scale, std::format("Qty x{}", std::max(1u, shop_qty)), teal, 20u);
    if (sell_only) {
        label(frame, 0.574f, 0.238f, 0.022f * scale, "SELL ONLY MODE", bad_red, 20u);
    }
    if (!has_item || !def) {
        label(frame, 0.574f, 0.278f, 0.024f * scale, "Select an item to inspect.", paper, 20u);
        label(frame, 0.574f, 0.314f, 0.022f * scale, "Next / Prev: Cycle Qty x1/x5/x10", muted, 20u);
        return;
    }

    const f32 title_y = sell_only ? 0.266f : 0.242f;
    label(frame, 0.574f, title_y, fit_height(0.026f * scale, aspect, 0.54f, def->id.size()), def->id, paper, 20u);

    const i64 owned = quantity(game, item_proto_id);
    const auto it = std::ranges::find(game.shop.entries, item_proto_id, &ShopEntry::proto_id);
    ShopRate rate = shop_rate(game, store);
    if (is_sell) rate = antiques ? ShopRate::Antiques : ShopRate::Standard;
    const i64 unit_price = it != game.shop.entries.end() ? shop_price(game.world, *it, is_sell, rate) : def->price;
    const i64 batch = is_sell ? std::clamp<i64>(static_cast<i64>(shop_qty), 1, std::max<i64>(1, owned))
                              : static_cast<i64>(std::max(1u, shop_qty));

    label(frame, 0.574f, title_y + 0.034f, 0.025f * scale, std::format("Owned: {}", owned), teal, 20u);
    label(frame, 0.725f, title_y + 0.034f, 0.024f * scale,
          batch > 1 ? std::format("x{}: {} Z", batch, unit_price * batch) : std::format("{} Z", unit_price), gold, 20u);

    const StrId slot = gear_slot(game, *def);
    if (slot) {
        const Str stats_line = item_bonus_tag(*def);
        if (!stats_line.empty()) {
            label(frame, 0.574f, title_y + 0.068f, 0.023f * scale, "Gear: " + stats_line, muted, 20u);
        }
        rect(frame, 0.574f, title_y + 0.098f, 0.326f, 0.002f, panel_border, 15u);
        label(frame, 0.574f, title_y + 0.108f, 0.024f * scale, "EQUIP PREVIEW", gold, 20u);

        std::vector<entt::entity> members;
        members.reserve(game.roster.active.size() + game.roster.reserve.size());
        for (const auto a : game.roster.active) members.push_back(a);
        for (const auto r : game.roster.reserve) members.push_back(r);
        const usize shown = std::min<usize>(members.size(), 7u);
        for (usize i = 0; i < shown; ++i) {
            const auto actor = members[i];
            const f32 row_y = title_y + 0.140f + 0.036f * static_cast<f32>(i);
            const Str name = member_name(game, actor);
            if (!can_equip(game, actor, item_proto_id)) {
                label(frame, 0.574f, row_y, 0.023f * scale, name, muted, 20u);
                label(frame, 0.675f, row_y, 0.023f * scale, "---", muted, 20u);
                continue;
            }
            const auto diff = preview_equip_stats(game.world, actor, slot, item_proto_id, game.items);
            label(frame, 0.574f, row_y, 0.023f * scale, name, paper, 20u);
            f32 dx = 0.670f;
            bool any_delta = false;
            const auto emit = [&](StrView tag, i64 val) {
                if (val == 0 || dx > 0.875f) return;
                any_delta = true;
                const Str tok = std::format("{}{:+}", tag, val);
                label(frame, dx, row_y, 0.022f * scale, tok, val > 0 ? good_green : bad_red, 20u);
                dx += 0.068f;
            };
            emit("P", diff.delta_pwr);
            emit("D", diff.delta_def);
            emit("A", diff.delta_agl);
            emit("I", diff.delta_intel);
            if (!any_delta) label(frame, 0.670f, row_y, 0.022f * scale, "Same", teal, 20u);
        }
        return;
    }

    rect(frame, 0.574f, title_y + 0.072f, 0.326f, 0.002f, panel_border, 15u);
    label(frame, 0.574f, title_y + 0.084f, 0.024f * scale, "PARTY CONDITION", gold, 20u);
    const usize shown = std::min<usize>(game.roster.active.size(), 4u);
    for (usize i = 0; i < shown; ++i) {
        const auto actor = game.roster.active[i];
        const auto* st = game.world.registry().try_get<ActorStats>(actor);
        if (!st) continue;
        const auto eff = compute_effective_stats(game.world, actor, game.items, game.roster.formation, i);
        const f32 row_y = title_y + 0.118f + 0.058f * static_cast<f32>(i);
        label(frame, 0.574f, row_y, 0.023f * scale,
              std::format("{}  HP {}/{}  AP {}/{}", member_name(game, actor), st->hp, eff.max_hp, st->ap, eff.max_ap),
              paper, 20u);
        const f32 hp_ratio =
            eff.max_hp > 0 ? std::clamp(static_cast<f32>(st->hp) / static_cast<f32>(eff.max_hp), 0.0f, 1.0f) : 0.0f;
        const f32 ap_ratio =
            eff.max_ap > 0 ? std::clamp(static_cast<f32>(st->ap) / static_cast<f32>(eff.max_ap), 0.0f, 1.0f) : 0.0f;
        draw_gauge(frame, 0.574f, row_y + 0.030f, 0.156f, 0.009f, hp_ratio, activity_hp_color(hp_ratio), 14u);
        draw_gauge(frame, 0.744f, row_y + 0.030f, 0.156f, 0.009f, ap_ratio, ap_cyan, 14u);
    }
}

void draw_camp_panel(Session& game, const CampSession& camp, RenderFrameOutput& frame,
                     Span<const engine::sim::RenderImage> art, f32 scale, f32 aspect) {
    draw_panel_box(frame, art, aspect, 0.558f, 0.195f, 0.357f, 0.488f);
    label(frame, 0.574f, 0.205f, 0.027f * scale, "CAMP STATUS", gold, 20u);
    const StrView area_label =
        (game.grid && !game.grid->display_name.empty()) ? StrView{game.grid->display_name} : StrView{game.area.area_id};
    const Str area_line = std::format("Area: {}", area_label);
    label(frame, 0.574f, 0.240f, fit_height(0.024f * scale, aspect, 0.54f, area_line.size()), area_line, teal, 20u);

    StrView ret_area = game.area.area_id;
    if (!game.dispatch.return_stack.empty()) {
        ret_area = game.dispatch.return_stack.back().area_id;
    } else if (!camp.return_area_id.empty()) {
        ret_area = camp.return_area_id;
    }
    const Str ret_line = std::format("Return: {}", ret_area);
    label(frame, 0.574f, 0.271f, fit_height(0.023f * scale, aspect, 0.54f, ret_line.size()), ret_line, paper, 20u);
    label(frame, 0.574f, 0.302f, 0.022f * scale,
          std::format("Form: {}   Reserve: {}", formation_label(game.roster.formation), game.roster.reserve.size()),
          muted, 20u);

    rect(frame, 0.574f, 0.335f, 0.326f, 0.002f, panel_border, 15u);
    label(frame, 0.574f, 0.347f, 0.024f * scale, "ACTIVE PARTY", gold, 20u);
    const usize shown = std::min<usize>(game.roster.active.size(), 4u);
    for (usize i = 0; i < shown; ++i) {
        const auto actor = game.roster.active[i];
        const auto* st = game.world.registry().try_get<ActorStats>(actor);
        if (!st) continue;
        const auto eff = compute_effective_stats(game.world, actor, game.items, game.roster.formation, i);
        const auto* prog = game.world.registry().try_get<CharacterProgression>(actor);
        const Str badges = status_badges(prog);
        const f32 y = 0.380f + 0.074f * static_cast<f32>(i);
        label(frame, 0.574f, y, 0.024f * scale, std::format("{}  Lv {}", member_name(game, actor), st->level), paper,
              20u);
        label(frame, 0.790f, y, 0.023f * scale, badges.empty() ? "OK" : StrView{badges},
              badges.empty() ? teal : bad_red, 20u);
        label(frame, 0.574f, y + 0.028f, 0.023f * scale,
              std::format("HP {}/{}   AP {}/{}", st->hp, eff.max_hp, st->ap, eff.max_ap), muted, 20u);
        const f32 hp_ratio =
            eff.max_hp > 0 ? std::clamp(static_cast<f32>(st->hp) / static_cast<f32>(eff.max_hp), 0.0f, 1.0f) : 0.0f;
        const f32 ap_ratio =
            eff.max_ap > 0 ? std::clamp(static_cast<f32>(st->ap) / static_cast<f32>(eff.max_ap), 0.0f, 1.0f) : 0.0f;
        draw_gauge(frame, 0.574f, y + 0.055f, 0.156f, 0.010f, hp_ratio, activity_hp_color(hp_ratio), 14u);
        draw_gauge(frame, 0.744f, y + 0.055f, 0.156f, 0.010f, ap_ratio, ap_cyan, 14u);
    }
}

void draw_item_tabs(RenderFrameOutput& frame, u8 active_tab, f32 scale) {
    for (usize i = 0; i < item_tab_names.size(); ++i) {
        const f32 x = 0.087f + 0.168f * static_cast<f32>(i);
        const bool selected = i == active_tab;
        rect(frame, x, 0.160f, 0.160f, 0.036f, selected ? row_sel : row_bg, 12u);
        if (selected) {
            rect(frame, x, 0.160f, 0.160f, 0.003f, gold, 13u);
            rect(frame, x, 0.193f, 0.160f, 0.003f, gold, 13u);
        }
        label(frame, x + 0.012f, 0.167f, 0.022f * scale, item_tab_names[i], selected ? gold : paper, 20u);
    }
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

    const bool has_status_panel = activity_ == Activity::Party || activity_ == Activity::Equipment ||
                                  activity_ == Activity::Master || activity_ == Activity::Skills;
    const bool has_shop_panel = activity_ == Activity::Shop || page_ == Page::Store;
    const bool has_camp_panel = activity_ == Activity::Camp;
    const bool split_pane = has_status_panel || has_shop_panel || has_camp_panel;

    usize viewed_member = member_;
    if (has_status_panel && !entries_.empty() && menu_.cursor < entries_.size()) {
        const auto& cur = entries_[menu_.cursor];
        const auto& opt = menu_.rows[menu_.cursor];
        if ((cur.command == Command::Member || cur.command == Command::Leader) && editing()) {
            const auto draft_idx = static_cast<usize>(std::max(0, opt.draft_value));
            if (draft_idx < game.roster.active.size()) viewed_member = draft_idx;
        }
    }
    if (!game.roster.active.empty()) viewed_member = std::min(viewed_member, game.roster.active.size() - 1u);

    const Span<const engine::sim::RenderImage> ui_art =
        host ? Span<const engine::sim::RenderImage>{game_content(*host).art} : Span<const engine::sim::RenderImage>{};
    if (host) {
        draw_menu_backdrop(*host, 9u);
        draw_window(*host, .05f, .06f, .90f, .88f);
        if (viewed_member < game.roster.active.size()) {
            const auto actor = game.roster.active[viewed_member];
            const auto* who = game.world.registry().try_get<MemberName>(actor);
            if (who) draw_portrait(*host, actor_index(who->name, 0), .526f, .09f, .098f * scale);
        }
    }
    label(frame, .09f, .10f, .054f * scale, titles[static_cast<usize>(activity_)], paper);
    label(frame, .66f, .11f, .033f * scale, std::format("{} Zenny", game.inventory.zenny), gold);
    if (activity_ == Activity::Items) draw_item_tabs(frame, item_tab_, scale);
    if (host && !ui_art.empty()) draw_game(*host, std::min(1.0f, aspect));

    const f32 row_w = split_pane ? 0.455f : 0.826f;
    const f32 cur_h = .034f * scale;
    const f32 label_x = .090f + (2.0f * cur_h) / aspect + .008f;
    const f32 choice_x = split_pane ? 0.340f : 0.56f;
    const usize rows = page_size();
    const usize first = menu_.cursor / rows * rows;
    for (usize i = first; i < std::min(entries_.size(), first + rows); ++i) {
        const auto& option = menu_.rows[i];
        const f32 y = .21f + .076f * static_cast<f32>(i - first);
        const bool selected = i == menu_.cursor;
        Vec4 ink = paper;
        if (selected) ink = editing() ? teal : gold;
        const Vec4 highlight = editing() ? row_edit : row_sel;
        rect(frame, .087f, y, row_w, .066f, selected ? highlight : row_bg, 12u);
        if (selected && host) draw_cursor(*host, .090f, y + (.066f - cur_h) * 0.5f, cur_h, 16u);
        const bool reeling = entries_[i].command == Command::Cast && fishing_.hooked;
        const StrView row_text = reeling ? "Reel in" : StrView{option.label};
        const f32 label_h = split_pane
                                ? fit_height(.028f * scale, aspect, option.editable ? 0.31f : 0.62f, row_text.size())
                                : .034f * scale;
        label(frame, label_x, y + .013f, label_h, row_text, ink);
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
        const Str shown_choice = draft ? "< " + choice + " >" : choice;
        const f32 choice_h = split_pane ? fit_height(.027f * scale, aspect, 0.31f, shown_choice.size()) : .034f * scale;
        label(frame, choice_x, y + .013f, choice_h, shown_choice, ink);
    }
    if (entries_.size() > rows) {
        label(frame, split_pane ? .44f : .80f, .17f, .024f * scale,
              std::format("{} / {}", menu_.cursor + 1, entries_.size()), teal);
    }

    if (has_status_panel && viewed_member < game.roster.active.size()) {
        Opt<EquipStatDiff> equip_diff;
        if (activity_ == Activity::Equipment && !entries_.empty() && menu_.cursor < entries_.size()) {
            const auto actor = game.roster.active[viewed_member];
            const auto& cur = entries_[menu_.cursor];
            if (cur.command == Command::Equip) {
                const auto* def = game.items.find(cur.id);
                if (def && can_equip(game, actor, cur.id)) {
                    equip_diff = preview_equip_stats(game.world, actor, gear_slot(game, *def), cur.id, game.items);
                }
            } else if (cur.command == Command::Remove) {
                if (const auto* st = game.world.registry().try_get<ActorStats>(actor)) {
                    const auto it = std::ranges::find(st->equipment, StrId{cur.id}, &EquipmentSlot::slot_id);
                    if (it != st->equipment.end()) {
                        if (const auto* cur_def = game.items.find(it->item_proto_id)) {
                            equip_diff = EquipStatDiff{-cur_def->hp_bonus, -cur_def->pwr_bonus, -cur_def->def_bonus,
                                                       -cur_def->agl_bonus, -cur_def->intel_bonus};
                        }
                    }
                }
            }
        }
        draw_status_panel(game, frame, ui_art, viewed_member, activity_, status_detail_, equip_diff, scale, aspect);
    } else if (has_shop_panel) {
        const bool has_cur = !entries_.empty() && menu_.cursor < entries_.size();
        const bool is_buy = has_cur && entries_[menu_.cursor].command == Command::Buy;
        const bool is_sell = has_cur && entries_[menu_.cursor].command == Command::Sell;
        const bool sell_only = sell_only_shop_ || (!game.stores.empty() && store_ == game.stores.size());
        draw_shop_panel(game, frame, ui_art, is_buy || is_sell, is_sell, has_cur ? entries_[menu_.cursor].id : 0u,
                        shop_qty_, store_, sell_only, page_ == Page::Antiques, scale, aspect);
    } else if (has_camp_panel) {
        draw_camp_panel(game, camp_, frame, ui_art, scale, aspect);
    }

    Str detail;
    if (activity_ == Activity::Shop && !game.stores.empty()) {
        const bool has_store_row =
            !entries_.empty() && entries_.back().command == Command::Store && store_ < entries_.back().choices.size();
        detail = service_ ? std::format("Merchant {:02}   Qty x{}", *service_, shop_qty_)
                          : std::format("{}   Qty x{}   /   Up from first row for merchant",
                                        has_store_row ? entries_.back().choices[store_] : Str{"Shop"}, shop_qty_);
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
                const Str lesson = std::format("First lesson: {} (+{} Lv)", skill_name(game, skill), levels);
                label(frame, .105f, .407f, fit_height(.026f * scale, aspect, 0.64f, lesson.size()), lesson, paper);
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
            const f32 ratio =
                room.build_threshold > 0
                    ? std::clamp(static_cast<f32>(room.progress) / static_cast<f32>(room.build_threshold), 0.0f, 1.0f)
                    : 0.0f;
            draw_gauge(frame, x, .63f, .115f, .015f, ratio, teal, 14u);
            label(frame, x, .58f, .023f * scale, jobs[static_cast<usize>(room.specialty)], room.built ? teal : paper);
        }
    } else if (activity_ == Activity::Minigame || activity_ == Activity::FairyVillage) {
        detail = game_detail();
    } else if (activity_ == Activity::Skills) {
        detail = std::format("Skill Ink    x{}     /     {} recorded", quantity(game, kSkillInk),
                             game.notes.stored_skills.size());
    } else if (activity_ == Activity::Items) {
        detail = std::format("Tab: {}   /   Next/Prev: Category   AuxW: Drop",
                             item_tab_names[std::min<usize>(item_tab_, item_tab_names.size() - 1u)]);
    } else if (viewed_member < game.roster.active.size()) {
        const auto actor = game.roster.active[viewed_member];
        const auto* stats = game.world.registry().try_get<ActorStats>(actor);
        if (stats) {
            const auto eff =
                compute_effective_stats(game.world, actor, game.items, game.roster.formation, viewed_member);
            detail = std::format("{}    Lv {}    HP {} / {}    AP {} / {}", member_name(game, actor), stats->level,
                                 stats->hp, eff.max_hp, stats->ap, eff.max_ap);
        }
    }
    label(frame, .09f, .702f, fit_height(.030f * scale, aspect, 1.35f, detail.size()), detail, teal);
    const Str help = message_.empty() ? selected_help(game) : message_;
    const f32 help_scale = std::min(.030f * scale, aspect * 1.35f / static_cast<f32>(std::max<usize>(1, help.size())));
    label(frame, .09f, .765f, help_scale, help, gold);
    rect(frame, .09f, .84f, .82f, .003f, panel_border, 14u);
    StrView footer = "Up / Down    Browse     Confirm    Select     Cancel    Back";
    if (editing()) {
        footer = "Left / Right    Adjust     Confirm    Apply     Cancel    Revert";
    } else if (activity_ == Activity::Party) {
        footer = "Up / Down   Browse    Confirm   Select    Next / Prev   Affinities    Cancel   Back";
    } else if (activity_ == Activity::Items) {
        footer = "Up / Down   Browse    Confirm   Use    Next / Prev   Tab    AuxW   Drop    Cancel   Back";
    } else if (has_shop_panel) {
        footer = "Up / Down   Browse    Confirm   Buy/Sell    Next / Prev   Qty    Cancel   Back";
    }
    label(frame, .09f, .865f, fit_height(.027f * scale, aspect, 1.40f, footer.size()), footer, paper);
}
} // namespace bof3
