#include "activities.hpp"

#include "draw.hpp"
#include "session.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <limits>
#include <sstream>

namespace bof3 {
namespace {
constexpr auto titles = std::to_array<StrView>({"Fishing", "Fairy Village", "Shisu & Desert", "Shop", "Inn", "Masters",
                                                "Equipment", "Skills", "Party", "Items", "Camp"});
constexpr auto toppings = std::to_array<StrView>({"Rice", "Mackerel", "Horseradish", "Vinegar"});
constexpr auto jobs = std::to_array<StrView>(
    {"Idle", "Hunting", "Clearing", "Building", "Shop", "Inn", "Copy shop", "Expedition", "Music", "Casino"});
constexpr i64 inn_rate = 12;
constexpr StrView village_key = "bof3.village";

i64 quantity(const Session& game, u64 id) {
    const auto it = game.inventory.items.find(id);
    return it != game.inventory.items.end() ? it->second : 0;
}

Str item_name(const Session& game, u64 id) {
    const auto* def = game.items.find(id);
    return def ? def->id : std::format("Item {}", id);
}

Str member_name(const Session& game, entt::entity actor) {
    const auto* name = game.world.registry().try_get<MemberName>(actor);
    return name ? name->name : "Ally";
}

Str skill_name(u64 id) {
    if (id == "bmagic001"_id.hash) return "Flare";
    if (id == "bmagic011"_id.hash) return "Venom";
    return std::format("Skill {}", id);
}

StrId gear_slot(const ItemDef& item) {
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

void save_village(Session& game, const FairyVillageState& village) {
    std::ostringstream data;
    data << village.generation_ticks << ' ' << village.food_stock;
    for (const auto& fairy : village.fairies) data << ' ' << static_cast<u32>(fairy.job);
    for (const auto& room : village.rooms) data << ' ' << room.progress;
    game.world.mod_saves().set(village_key, std::as_bytes(std::span{data.view()}));
}

FairyVillageState load_village(const Session& game) {
    FairyVillageState village;
    village.init_default_commu_scenes();
    village.add_fairy("Fern", FairyJob::Hunting);
    village.add_fairy("Lily", FairyJob::Building);
    village.add_fairy("Iris", FairyJob::Clearing);
    const auto bytes = game.world.mod_saves().get(village_key);
    if (!bytes || bytes->empty()) return village;

    auto saved = village;
    std::istringstream data(Str(reinterpret_cast<const char*>(bytes->data()), bytes->size()));
    if (!(data >> saved.generation_ticks >> saved.food_stock) || saved.food_stock < 0 ||
        saved.food_stock > 10 + static_cast<i64>(saved.generation_ticks) * 9)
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
    return saved;
}
} // namespace

void Activities::open(Session& game, Activity activity) {
    activity_ = activity;
    menu_.cursor = 0;
    member_ = 0;
    elapsed_ = 0;
    message_.clear();
    switch (activity_) {
    case Activity::Camp:
        camp_ = {};
        enter_camp(camp_, game.area);
        break;
    case Activity::FairyVillage:
        village_ = load_village(game);
        break;
    case Activity::Fishing:
        fishing_.enter_spot(game.area.area_id, StrId{game.area.area_id}.hash ^ static_cast<u64>(game.inventory.zenny));
        fishing_.catches.clear();
        fishing_.tackle.line_strength = 27.0f;
        break;
    case Activity::Minigame:
        shisu_.start_order({"Rice"_id, "Vinegar"_id, "Mackerel"_id, "Horseradish"_id});
        desert_ = {};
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
        for (const auto& entry : game.shop.entries) {
            row(Command::Buy,
                std::format("Buy {}    {} Z    ({} left)", item_name(game, entry.proto_id), entry.base_price,
                            entry.stock),
                entry.proto_id);
        }
        for (const auto& entry : game.shop.entries) {
            if (const auto qty = quantity(game, entry.proto_id); qty > 0) {
                row(Command::Sell,
                    std::format("Sell {}    {} Z    ({} owned)", item_name(game, entry.proto_id),
                                std::max<i64>(1, entry.base_price / 2), qty),
                    entry.proto_id);
            }
        }
        break;
    case Activity::Inn:
        row(Command::Rest,
            std::format("Stay the night    {} Z", (game.roster.active.size() + game.roster.reserve.size()) * inn_rate));
        break;
    case Activity::Camp:
        row(Command::Rest, "Rest by the fire");
        for (const auto actor : game.roster.active) {
            row(Command::Talk, "Talk to " + member_name(game, actor), entt::to_integral(actor));
        }
        break;
    case Activity::FairyVillage:
        row(Command::AdvanceDay, "Advance one day");
        for (usize i = 0; i < village_.fairies.size(); ++i) {
            const auto& fairy = village_.fairies[i];
            row(Command::Job, fairy.name, i, {jobs.begin(), jobs.end()}, static_cast<i32>(fairy.job));
        }
        break;
    case Activity::Minigame:
        for (usize i = 0; i < toppings.size(); ++i) row(Command::Plate, std::format("Plate {}", toppings[i]), i);
        row(Command::Travel, "Desert   /   Follow the North Star");
        break;
    case Activity::Fishing:
        row(Command::Cast, "Cast the line");
        break;
    default:
        if (!game.roster.active.empty()) roster_rows(game);
        break;
    }
    if (!entries_.empty()) menu_.cursor = std::min(cursor, entries_.size() - 1);
}

void Activities::roster_rows(Session& game) {
    auto& roster = game.roster;
    auto& registry = game.world.registry();
    std::vector<Str> names;
    names.reserve(roster.active.size());
    for (const auto entity : roster.active) names.push_back(member_name(game, entity));
    if (activity_ == Activity::Party) {
        row(Command::Formation, "Formation", 0, {"Default", "Attack", "Defense", "Chain", "Refuge", "Magic", "Custom"},
            static_cast<i32>(roster.formation));
        row(Command::Leader, "Leader", 0, std::move(names));
        for (usize i = 0; i < roster.reserve.size(); ++i) {
            row(Command::Swap, "Swap with " + member_name(game, roster.reserve[i]), i);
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
        const auto* book = registry.try_get<AbilityBook>(actor);
        if (book) {
            for (const u64 id : book->learned_ids) {
                if (!game.notes.stored_skills.contains(id)) row(Command::Record, "Record " + skill_name(id), id);
            }
        }
        std::vector<u64> skills(game.notes.stored_skills.begin(), game.notes.stored_skills.end());
        std::ranges::sort(skills);
        for (const auto id : skills) row(Command::Teach, "Learn " + skill_name(id), id);
        return;
    }

    const auto* stats = registry.try_get<ActorStats>(actor);
    if (activity_ == Activity::Equipment && stats) {
        for (const auto& slot : stats->equipment)
            row(Command::Remove, "Remove " + item_name(game, slot.item_proto_id), slot.slot_id.hash);
    }
    std::vector<u64> ids;
    for (const auto& [id, count] : game.inventory.items)
        if (count > 0) ids.push_back(id);
    std::ranges::sort(ids);
    for (const auto id : ids) {
        const auto* def = game.items.find(id);
        if (activity_ == Activity::Items) {
            row(Command::Use, std::format("{}    x{}", item_name(game, id), quantity(game, id)), id);
        } else if (def && gear_slot(*def)) {
            const auto diff = preview_equip_stats(game.world, actor, gear_slot(*def), id, game.items);
            row(Command::Equip, std::format("Equip {}    PWR {:+}   DEF {:+}", def->id, diff.delta_pwr, diff.delta_def),
                id);
        }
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
        const bool ok = def && equip_item(world, actor, gear_slot(*def), id, inventory, game.items);
        message_ = ok ? "Equipped " + def->id : "Cannot equip that item.";
        break;
    }
    case Command::Remove:
        message_ = unequip_item(world, actor, StrId{id}, inventory) ? "Returned to inventory." : "Slot is empty.";
        break;
    case Command::Record: {
        const auto* book = world.registry().try_get<AbilityBook>(actor);
        const bool ok = book && record_skill_with_ink(*book, game.notes, inventory, id, kSkillInk);
        message_ = ok ? "Recorded " + skill_name(id) : "You need Skill Ink.";
        break;
    }
    case Command::Teach: {
        auto& book = world.registry().get_or_emplace<AbilityBook>(actor);
        message_ = inoculate_skill(book, game.notes, id) ? "Learned " + skill_name(id) : "Already learned.";
        break;
    }
    default: {
        auto* stats = world.registry().try_get<ActorStats>(actor);
        if (id != kHerb || quantity(game, id) <= 0 || !stats) {
            message_ = id == kSkillInk ? "Record a skill in Skills." : "Cannot use this here.";
            return;
        }
        if (stats->hp >= stats->max_hp || stats->hp <= 0) {
            message_ = "No effect.";
            return;
        }
        const auto recovered = std::min<i64>(stats->max_hp - stats->hp, 40);
        stats->hp += recovered;
        if (--inventory.items.at(id) == 0) inventory.items.erase(id);
        message_ = std::format("Restored {} HP.", recovered);
    }
    }
}

void Activities::apply(Session& game, const Entry& entry, usize value) {
    auto& world = game.world;
    auto& roster = game.roster;
    auto& inv = game.inventory;
    const auto id = entry.id;
    switch (entry.command) {
    case Command::Cast:
        fishing_.cast(0.65f + 0.35f * std::sin(elapsed_ * 3.0f));
        reel_time_ = 0;
        message_ = "Tap Confirm to reel. Ease off when the line goes red.";
        break;
    case Command::AdvanceDay:
        village_.step_village_tick();
        save_village(game, village_);
        break;
    case Command::Job:
        village_.fairies[id].job = static_cast<FairyJob>(value);
        save_village(game, village_);
        break;
    case Command::Plate:
        plate(id);
        break;
    case Command::Travel:
        if (!desert_.reached_oasis) desert_.steer_toward_north_star(20.0f);
        message_ = desert_.reached_oasis ? "Reached the oasis!"
                                         : std::format("North Star    Night {}    {:.0f}% crossed",
                                                       desert_.nights_elapsed, desert_.position.y);
        break;
    case Command::Buy: {
        const bool ok = shop_buy_item_checked(world, inv, game.shop, ShopMode::BuyAndSell, id, 1);
        message_ = ok ? std::format("Bought {}    Now carrying {}", item_name(game, id), quantity(game, id))
                      : "Out of stock or short of Zenny.";
        break;
    }
    case Command::Sell: {
        const auto it = std::ranges::find(game.shop.entries, id, &ShopEntry::proto_id);
        const bool ok = it != game.shop.entries.end() && shop_sell_item(world, inv, id, 1, it->base_price);
        message_ = ok ? "Sold " + item_name(game, id) : "No stock to sell.";
        break;
    }
    case Command::Rest:
        if (activity_ == Activity::Camp) {
            camp_rest_and_talk(world, camp_, roster, "camp.rest"_id);
        } else if (!inn_rest(world, roster, inv, inn_rate)) {
            message_ = "Not enough Zenny.";
            return;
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
        (void)switch_party_leader(roster, value);
        break;
    case Command::Swap:
        (void)party_swap_members(roster, 0, id);
        break;
    default:
        use_item(game, entry);
    }
}

void Activities::plate(usize index) {
    if (shisu_.plated_order.size() == shisu_.requested_order.size()) shisu_.plated_order.clear();
    shisu_.plate_item(StrId{toppings[index]});
    const auto count = shisu_.plated_order.size();
    message_ = std::format("Plated {}    {} of {}", toppings[index], count, shisu_.requested_order.size());
    if (count == shisu_.requested_order.size())
        message_ = std::format("Shisu score    {} / 400", shisu_.evaluate_score());
}

void Activities::reel(Session& game, u32 pressed, f32 dt) {
    if ((pressed & engine::sim::HostInputConfirm) != 0) reel_time_ = 0.28f;
    const auto fish = fishing_.step_reel(reel_time_ > 0.0f ? 1.0f : 0.0f, dt);
    reel_time_ = std::max(0.0f, reel_time_ - dt);
    if (fish) {
        const auto award = std::min<i64>(fish->points / 10u, std::numeric_limits<i64>::max() - game.inventory.zenny);
        game.inventory.zenny += award;
        apply_caps_to_inventory(game.world, game.inventory);
        message_ = std::format("Man o' War    {:.0f} cm    {} points    +{} Z", fish->length_cm, fish->points, award);
    } else if (!fishing_.hooked) {
        message_ = "The line snapped!";
    }
}

bool Activities::update(Session& game, u32 pressed, f32 dt) {
    using namespace engine::sim;
    elapsed_ += dt;
    if ((pressed & HostInputCancel) != 0) {
        if (menu_.cancel()) return false;
        if (activity_ == Activity::Camp) exit_camp(camp_, game.area);
        return true;
    }
    if (activity_ == Activity::Fishing && fishing_.hooked) {
        reel(game, pressed, dt);
        return false;
    }
    if (entries_.empty()) return false;
    if ((pressed & HostInputUp) != 0) menu_.move_vertical(-1);
    if ((pressed & HostInputDown) != 0) menu_.move_vertical(1);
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
    rect(frame, .09f, .35f, .82f, .24f, {0.09f, .31f, .42f, 1.0f});
    for (u32 i = 0; i < 26; ++i) {
        const f32 t = static_cast<f32>(i);
        const f32 x = .10f + std::fmod(t * .17f + elapsed * .02f, .75f);
        const f32 y = .37f + std::fmod(t * .063f, .20f);
        rect(frame, x, y, .04f, .003f, {.4f, .8f, .86f, .45f});
    }
    const f32 power = .65f + .35f * std::sin(elapsed * 3.0f);
    const f32 tension = fishing.line_tension / fishing.tackle.line_strength;
    const f32 progress = fishing.hooked ? fishing.cast_distance / fishing.tackle.max_cast_distance : power;
    const f32 x = .11f + .78f * progress;
    const f32 y = .48f + .008f * std::sin(elapsed * 5.0f);
    rect(frame, x - .009f, y - .025f, .018f, .035f, paper);
    rect(frame, x - .009f, y - .025f, .018f, .017f, {1.0f, .35f, .26f, 1.0f});
    label(frame, .092f, .63f, .033f * scale, fishing.hooked ? "Line tension" : "Cast power", paper);
    rect(frame, .33f, .643f, .56f, .018f, slate);
    const bool warn = fishing.hooked && tension > .76f;
    rect(frame, .33f, .643f, .56f * (fishing.hooked ? tension : power), .018f, warn ? Vec4{1, .32f, .22f, 1} : teal);
}
} // namespace

void Activities::draw(Session& game, RenderFrameOutput& frame, f32 aspect) const {
    const f32 scale = std::clamp(aspect * .75f, .26f, 1.0f);
    frame.status_banner = message_;
    frame.menu_editing = editing();
    rect(frame, .05f, .06f, .90f, .88f, navy);
    rect(frame, .05f, .06f, .90f, .006f, gold);
    label(frame, .09f, .10f, .054f * scale, titles[static_cast<usize>(activity_)], paper);
    label(frame, .66f, .11f, .033f * scale, std::format("{} Zenny", game.inventory.zenny), gold);
    const usize first = menu_.cursor / 6 * 6;
    for (usize i = first; i < std::min(entries_.size(), first + 6); ++i) {
        const auto& option = menu_.rows[i];
        const f32 y = .21f + .076f * static_cast<f32>(i - first);
        const bool selected = i == menu_.cursor;
        const Vec4 ink = selected ? navy : paper;
        const Vec4 highlight = editing() ? teal : gold;
        rect(frame, .087f, y, .826f, .066f, selected ? highlight : slate);
        const bool reeling = activity_ == Activity::Fishing && fishing_.hooked;
        label(frame, .11f, y + .011f, .034f * scale, reeling ? "Reel in" : StrView{option.label}, ink);
        if (!option.editable) continue;
        const bool draft = menu_.is_editing_row(i);
        const auto& choice = entries_[i].choices[static_cast<usize>(draft ? option.draft_value : option.value)];
        label(frame, .56f, y + .011f, .034f * scale, draft ? "<  " + choice + "  >" : choice, ink);
    }
    if (entries_.size() > 6) {
        label(frame, .80f, .17f, .024f * scale, std::format("{} / {}", menu_.cursor + 1, entries_.size()), teal);
    }

    Str detail;
    if (activity_ == Activity::Master && entries_.size() > 1) {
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
                      std::format("First lesson    {} after {} levels", skill_name(skill), levels), paper);
            }
        } else {
            detail = "Choose a Master to change your growth on level up.";
        }
    } else if (activity_ == Activity::Fishing) {
        draw_fishing(frame, fishing_, elapsed_, scale);
        detail = std::format("Bamboo rod    /    Worm    /    {} caught", fishing_.catches.size());
    } else if (activity_ == Activity::FairyVillage) {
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
    } else if (activity_ == Activity::Minigame) {
        detail = "Order    Rice  /  Vinegar  /  Mackerel  /  Horseradish";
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
    label(frame, .09f, .765f, .030f * scale, message_, gold);
    rect(frame, .09f, .84f, .82f, .003f, slate);
    label(frame, .09f, .865f, .027f * scale,
          editing() ? "Left / Right    Adjust     Confirm    Apply     Cancel    Revert"
                    : "Up / Down    Browse     Confirm    Select     Cancel    Back",
          paper);
}
} // namespace bof3
