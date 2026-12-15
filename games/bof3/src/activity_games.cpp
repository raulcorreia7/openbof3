#include "activities.hpp"
#include "draw.hpp"
#include "session.hpp"
#include "ui_assets.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <limits>
#include <sstream>

namespace bof3 {
namespace {
constexpr auto ingredients = std::to_array<u32>({77, 35, 36, 86});
constexpr auto names = std::to_array<StrView>({"Mackerel", "Shaly Seed", "Vinegar", "Horseradish"});
constexpr StrView kVillageKey = "bof3.village";
constexpr usize kFairyJobCount = 14u;

constexpr Vec4 kPanelBg{0.05f, 0.08f, 0.16f, 0.90f};
constexpr Vec4 kBarBg{0.10f, 0.16f, 0.27f, 0.95f};
constexpr Vec4 kTeal{0.45f, 0.92f, 0.82f, 1.0f};
constexpr Vec4 kGold{1.0f, 0.79f, 0.42f, 1.0f};
constexpr Vec4 kPaper{1.0f, 0.96f, 0.84f, 1.0f};
constexpr Vec4 kDim{0.58f, 0.66f, 0.78f, 1.0f};
constexpr Vec4 kAlert{1.0f, 0.34f, 0.24f, 1.0f};
constexpr Vec4 kWasabi{0.48f, 0.88f, 0.36f, 1.0f};
constexpr Vec4 kNightSky{0.03f, 0.05f, 0.14f, 0.95f};
constexpr Vec4 kDawnSky{0.26f, 0.22f, 0.16f, 0.95f};
constexpr Vec4 kWoodPlate{0.34f, 0.23f, 0.13f, 1.0f};

struct JukeboxTrack {
    u8 bgm_id;
    StrView title;
};

// Retail commu03 g_FairyMusicTrackIds (commu03/06/fairy_scene.c) paired with BOF3 track titles.
constexpr auto kJukeboxTracks = std::to_array<JukeboxTrack>({
    {0x00u, "Eden"},
    {0x07u, "Cedar Woods"},
    {0x0Bu, "Country Living"},
    {0x0Eu, "To a Distant Place"},
    {0x42u, "Fighting Man"},
    {0x28u, "Donden"},
    {0x47u, "Casually"},
    {0x09u, "The Value of Life"},
    {0x1Fu, "Do Your Best!"},
    {0x25u, "Technology"},
    {0x30u, "Pure Again"},
    {0x20u, "Falling Green"},
    {0x5Bu, "Steam Locomotion"},
    {0x39u, "My Favorite Trick"},
    {0x3Fu, "Big City"},
    {0x55u, "Island"},
    {0x66u, "Question"},
    {0x83u, "Half-Hearted"},
    {0x41u, "A Little Adventurer"},
    {0x7Du, "The Desert of Death"},
    {0x11u, "Wyndia"},
    {0x1Bu, "Life's a Beach"},
    {0x08u, "Dauna Mine"},
    {0x23u, "Momo's Tower"},
    {0x2Du, "Lighthouse"},
    {0x17u, "Rhapala"},
    {0x33u, "Fairy Village"},
    {0x8Bu, "Caer Xhan"},
    {0x74u, "Dragnier"},
    {0x86u, "Container Yard"},
    {0x18u, "Guild of Thieves"},
    {0x1Au, "Contest of Champions"},
    {0x0Fu, "McNeil Manor"},
    {0x38u, "Angel Tower"},
    {0x50u, "Black Ship"},
    {0x52u, "Factory"},
    {0x3Cu, "Castle Wyndia"},
    {0x6Bu, "Peco's Theme"},
    {0x6Fu, "Myria Station"},
    {0x8Eu, "Last Battle"},
});

Str text(const Session& game, StrView category, u32 id, Str fallback, StrView key = "text") {
    const auto* rec = game.prototypes ? game.prototypes->find(category, std::to_string(id)) : nullptr;
    if (!rec) return fallback;
    const auto it = rec->strings.find(Str{key});
    return it == rec->strings.end() ? fallback : it->second;
}

i64 owned(const Inventory& inv, u64 id) {
    const auto it = inv.items.find(id);
    return it == inv.items.end() ? 0 : it->second;
}

Str receive(Session& game, u64 id) {
    const auto* item = game.items.find(id);
    if (!item || owned(game.inventory, id) == std::numeric_limits<i64>::max()) return "No room for this item.";
    ++game.inventory.items[id];
    apply_caps_to_inventory(game.world, game.inventory);
    return "Received " + item->id;
}

u32 proto_number(const engine::sim::PrototypeRecord* record, const Str& key, u32 fallback = 0u) {
    if (!record) return fallback;
    const auto it = record->numbers.find(key);
    if (it == record->numbers.end() || !std::isfinite(it->second) || it->second < 0.0 ||
        it->second > static_cast<f64>(std::numeric_limits<u32>::max()))
        return fallback;
    return static_cast<u32>(it->second);
}

u64 reward(const engine::sim::PrototypeRecord* pool, const Str& suffix = {}) {
    if (!pool) return 0;
    const auto category = pool->numbers.find("category" + suffix);
    const auto id = pool->numbers.find("item" + suffix);
    if (category == pool->numbers.end() || id == pool->numbers.end() || !std::isfinite(category->second) ||
        !std::isfinite(id->second) || category->second < 0 || category->second > 4 || id->second <= 0 ||
        id->second > 255)
        return 0;
    return item_id(static_cast<u32>(category->second), static_cast<u32>(id->second));
}

std::vector<Str> choices(u32 n) {
    std::vector<Str> result;
    result.reserve(n);
    for (u32 i = 1; i <= n; ++i) result.push_back(std::to_string(i));
    return result;
}

void add_village_worker(FairyVillageState& village, const Session& game, FairyJob job) {
    constexpr auto grades = std::to_array<cstr>({"hunting", "strength", "business", "intelligence"});
    const auto index = static_cast<u32>(village.fairies.size());
    const auto* rec = game.prototypes ? game.prototypes->find("fairy", std::to_string(index)) : nullptr;
    const auto name =
        rec && rec->strings.contains("name") ? rec->strings.at("name") : std::format("Fairy {}", index + 1);
    village.add_fairy(name, job);
    for (usize j = 0; j < grades.size(); ++j) village.fairies.back().aptitude[j] = proto_number(rec, grades[j]);
}

// Mirrors activities.cpp bof3.village persistence so battle-driven ticks interoperate with the menu.
FairyVillageState hydrate_village(const Session& game) {
    FairyVillageState village;
    village.init_default_commu_scenes();
    constexpr auto initial = std::to_array({FairyJob::Hunting, FairyJob::Building, FairyJob::Clearing});
    for (const auto job : initial) add_village_worker(village, game, job);
    const auto bytes = game.world.mod_saves().get(kVillageKey);
    if (!bytes || bytes->empty()) return village;

    auto saved = village;
    std::istringstream data(Str(reinterpret_cast<const char*>(bytes->data()), bytes->size()));
    if (!(data >> saved.generation_ticks >> saved.food_stock) || saved.food_stock < 0 ||
        saved.food_stock > std::numeric_limits<i64>::max() / 2)
        return village;
    for (auto& fairy : saved.fairies) {
        u32 job = 0;
        if (!(data >> job) || job >= kFairyJobCount) return village;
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
        if (extra >= kFairyJobCount || !game.prototypes || saved.fairies.size() >= game.prototypes->count("fairy"))
            return village;
        add_village_worker(saved, game, static_cast<FairyJob>(extra));
    }
    return saved;
}

void persist_village(Session& game, const FairyVillageState& village) {
    if (village.fairies.size() < 3u) return;
    std::ostringstream data;
    data << village.generation_ticks << ' ' << village.food_stock;
    for (const auto& fairy : std::span{village.fairies}.first(3)) data << ' ' << static_cast<u32>(fairy.job);
    for (const auto& room : village.rooms) data << ' ' << room.progress;
    data << ' ' << village.culture << ' ' << village.copy_item << ' ' << village.delivery_day << ' '
         << village.expedition_item << ' ' << village.return_day << ' ' << village.gift;
    for (const auto& fairy : std::span{village.fairies}.subspan(3)) data << ' ' << static_cast<u32>(fairy.job);
    game.world.mod_saves().set(kVillageKey, std::as_bytes(std::span{data.view()}));
    game.flags.set("activity.village.days"_id, static_cast<i32>(village.generation_ticks));
    game.flags.set("activity.village.rooms"_id, static_cast<i32>(village.built_room_count()));
}

u32 resolve_media_index(const engine::sim::HostBridge& host, StrView name) {
    for (usize i = 0; i < host.media_names.size(); ++i) {
        if (host.media_names[i] == name) return static_cast<u32>(i) + 1u;
    }
    return 0u;
}

Str catalog_item_name(const GameContent& content, u32 category, u32 id) {
    const auto it = std::ranges::find_if(
        content.items, [category, id](const bof3::Item& item) { return item.category == category && item.id == id; });
    return it != content.items.end() ? it->name : std::format("Item {}", id);
}

Str desert_step_clue(const DesertNavigation& desert) {
    if (desert.reached_oasis) return "Oasis reached! Dawn breaks.";
    if (!desert.water) return "Out of water - return to camp.";
    if (desert.position.y < 2.0f) return "Walk North 2 nights toward North Star.";
    if (desert.position.x > -2.0f) return "Follow Evening Star West 2 nights.";
    return "Evening Star set - head North to Oasis.";
}
} // namespace

// Retail COMMU00 advances the Fairy Village simulation once every five battle victories.
void Activities::on_battle_victory(Session& game) {
    ++village_battle_wins_;
    if ((village_battle_wins_ % 5u) != 0u) return;
    village_ = hydrate_village(game);
    village_art_ = game.prototypes && game.prototypes->count("fairy");
    village_tick(game);
    persist_village(game, village_);
}

void Activities::game_rows(Session& game) {
    switch (page_) {
    case Page::Home:
        if (activity_ == Activity::FairyVillage) {
            village_rows(game);
            row(Command::Visit, "Music / Jukebox", std::to_underlying(Page::Jukebox));
        } else {
            row(Command::Visit, "Shisu", std::to_underlying(Page::Shisu));
            row(Command::Visit, "Desert of Death", std::to_underlying(Page::Desert));
            row(Command::Visit, "Ingredient hunt", std::to_underlying(Page::Ingredients));
            row(Command::Visit, "Vinegar well", std::to_underlying(Page::Well));
        }
        row(Command::Visit, "High & Low", std::to_underlying(Page::HighLow));
        row(Command::Visit, "Numbers", std::to_underlying(Page::Numbers));
        break;
    case Page::Album:
        break;
    case Page::Jukebox:
        for (usize i = 0; i < kJukeboxTracks.size(); ++i) {
            const bool playing = jukebox_track_ == i + 1u;
            row(Command::Play,
                std::format("{:02}    {}{}", i + 1u, kJukeboxTracks[i].title, playing ? "    [PLAYING]" : ""), i);
        }
        break;
    case Page::Well:
        row(Command::View, "Confirm     Lower the bucket");
        row(Command::View, "Left / Right     Rock the bucket");
        row(Command::View, "Up     Pull the rope");
        break;
    case Page::Shisu:
    case Page::Ingredients:
        for (usize i = 0; i < ingredients.size(); ++i) {
            const auto count = owned(game.inventory, item_id(0, ingredients[i]));
            row(Command::Play, std::format("{}    x{}", names[i], count), i);
        }
        if (page_ == Page::Shisu) {
            row(Command::Play, text(game, "shisu_text", 43, "Knead"), 4);
            row(Command::Play, "Serve the mayor", 5);
            row(Command::Play, "Start over", 6);
        }
        break;
    case Page::Desert:
        row(Command::Play, "North Star    /    North");
        row(Command::Play, "Evening Star    /    West", 1);
        row(Command::Play, "False North Star    /    East", 2);
        row(Command::Play, "South", 3);
        row(Command::Play, "Return to camp with the rakda", 4);
        break;
    case Page::HighLow:
        if (!casino_.pot) {
            row(Command::Select, "Zenny to bet", 0, choices(100), static_cast<i32>(casino_.stake - 1));
            row(Command::Play, "Deal");
        } else {
            row(Command::Play, "Higher", 1);
            row(Command::Play, "Lower", 2);
            row(Command::Play, "Collect winnings", 3);
        }
        break;
    case Page::Numbers:
        if (!casino_.attempts) {
            row(Command::Play, "Start    /    500 Z");
        } else {
            for (usize i = 0; i < 3; ++i)
                row(Command::Select, std::format("Digit {}", i + 1), i, choices(9),
                    static_cast<i32>(casino_.digits[i] - 1));
            row(Command::Play, "Guess", 1);
        }
        break;
    case Page::Merchants:
        for (u32 i = 0; i < 6; ++i) {
            const auto type = text(game, "village_menu", 10 + i / 2, "Goods", "name");
            const auto course = text(game, "village_menu", 13 + i % 2, "", "name");
            row(Command::Branch, std::format("{}    /    {}", type, course), 17 + i);
        }
        break;
    case Page::Store:
        shop_rows(game);
        break;
    case Page::Antiques:
    case Page::Copy:
        for (const auto& entry : game.shop.entries) {
            if (owned(game.inventory, entry.proto_id) <= 0) continue;
            const auto* item = game.items.find(entry.proto_id);
            if (!item || item->category == ItemCategory::KeyItem) continue;
            if (page_ == Page::Copy)
                row(Command::Copy, "Copy " + item->id, entry.proto_id);
            else if (entry.proto_id >= item_id(0, 43) && entry.proto_id <= item_id(0, 54))
                row(Command::Sell,
                    std::format("Sell {}    {} Z", item->id, shop_price(game.world, entry, true, ShopRate::Antiques)),
                    entry.proto_id);
        }
        break;
    case Page::Expedition:
        for (u32 i = 0; i < 3; ++i) row(Command::Explore, text(game, "village_menu", 17 + i, "Explore", "name"), i);
        break;
    }
}

void Activities::game_action(Session& game, const Entry& entry, usize value) {
    switch (entry.command) {
    case Command::Visit:
        parent_cursor_ = menu_.cursor;
        menu_.cursor = 0;
        page_ = static_cast<Page>(entry.id);
        if (page_ == Page::Well) well_ = {};
        if (page_ == Page::Desert) {
            desert_water_ = desert_.water * 100u / 16u;
            desert_night_ = !desert_.reached_oasis;
        }
        break;
    case Command::Select:
        if (page_ == Page::HighLow)
            casino_.stake = static_cast<i64>(value) + 1;
        else
            casino_.digits[entry.id] = static_cast<u32>(value) + 1;
        break;
    case Command::Play:
        play(game, entry.id);
        break;
    case Command::Branch:
        page_ = Page::Store;
        store_ = entry.id;
        menu_.cursor = 0;
        break;
    case Command::Copy:
        if (village_.copy_item) {
            message_ = "Your copy is still in progress.";
        } else {
            village_.copy_item = entry.id;
            village_.delivery_day = village_.generation_ticks + 1;
            message_ = "Come back tomorrow for the copy.";
        }
        break;
    case Command::Explore: {
        if (village_.expedition_item) {
            message_ = "The expedition is still away.";
            break;
        }
        const auto* pool = game.prototypes ? game.prototypes->find("expedition", std::to_string(entry.id)) : nullptr;
        if (!pool) break;
        const auto slot = std::to_string(casino_.rng.minigame().range(0, 15));
        village_.expedition_item = reward(pool, "_" + slot);
        if (!village_.expedition_item) break;
        village_.return_day = village_.generation_ticks + static_cast<u32>(entry.id) + 1;
        message_ = std::format("Expedition returns on day {}.", village_.return_day);
        break;
    }
    case Command::Gift: {
        const auto* pool =
            game.prototypes ? game.prototypes->find("village_gift", std::to_string(village_.gift)) : nullptr;
        if (!pool || !pool->numbers.contains("threshold") ||
            village_.generation_ticks < pool->numbers.at("threshold")) {
            message_ = "Come back another day.";
            break;
        }
        message_ = receive(game, reward(pool));
        ++village_.gift;
        break;
    }
    case Command::Fortune: {
        constexpr auto slots = std::to_array<u32>({155, 156, 157, 162, 164, 166, 167, 168, 169, 172, 173, 174, 179});
        message_ = text(game, "village_text", slots[casino_.rng.minigame().range(0, slots.size() - 1)], "");
        break;
    }
    case Command::RestFree:
        if (inn_rest_for_total(game.world, game.roster, game.inventory, 0)) message_ = "HP and AP restored.";
        break;
    default:
        break;
    }
}

void Activities::village_tick(Session& game) {
    village_.step_village_tick();
    if (village_art_) {
        // COMMU00 Fairy_UpdateFoodStock takes two per active fairy per five-battle interval.
        const auto demand = 2 * static_cast<i64>(village_.fairies.size());
        village_.food_stock =
            std::max<i64>(0, evaluate_cap_rule(game.world, "bof3.village_food_limit"_id, village_.food_stock - demand));
        if (!village_.food_stock) message_ = "Food shortage. Assign more hunters.";
        recruit(game);
    }
    if (village_.copy_item && village_.generation_ticks >= village_.delivery_day)
        message_ = receive(game, std::exchange(village_.copy_item, 0));
    if (village_.expedition_item && village_.generation_ticks >= village_.return_day) {
        if (!message_.empty()) message_ += "    ";
        message_ += receive(game, std::exchange(village_.expedition_item, 0));
    }
}

void Activities::play(Session& game, u64 action) {
    auto& inv = game.inventory;
    if (page_ == Page::Jukebox) {
        const auto idx = static_cast<usize>(action);
        if (idx >= kJukeboxTracks.size()) return;
        if (jukebox_track_ == idx + 1u) {
            jukebox_track_ = 0u;
            message_ = "Stopped Music Room playback.";
        } else {
            jukebox_track_ = idx + 1u;
            message_ = std::format("Now playing {:02}: {}", jukebox_track_, kJukeboxTracks[idx].title);
        }
        return;
    }
    if (page_ == Page::Ingredients) {
        constexpr auto clues =
            std::to_array<StrView>({"Maekyss River    /    Fish at spot 15", "Shake a shaly tree in Maekyss",
                                    "Visit the coffee house east of Maekyss", "Search the forest near Dauna Mine"});
        const bool seed = action == 1 && game.area.area_id == "area067";
        const bool root = action == 3 && game.area.area_id == "area035";
        if (seed || root)
            message_ = receive(game, item_id(0, ingredients[action]));
        else
            message_ = clues[action];
        return;
    }
    if (page_ == Page::Shisu) {
        if (action < ingredients.size()) {
            auto& current = shisu_.portions[action];
            if (action == 0 && owned(inv, item_id(0, 77))) {
                const auto length = best_length(game, 77);
                // Shisu_GetToppingSize maps the saved mackerel record to sizes 9 through 16.
                constexpr auto thresholds = std::to_array<u32>({38, 40, 45, 50, 60, 65, 68});
                current = 9u + static_cast<u32>(std::ranges::upper_bound(thresholds, length) - thresholds.begin());
                return;
            }
            if (current >= owned(inv, item_id(0, ingredients[action])))
                message_ = text(game, "shisu_text", 46, "No ingredients!");
            else if (current >= 20)
                message_ = text(game, "shisu_text", 45, "No more can be added.");
            else if (action == 2 && !shisu_.portions[1])
                message_ = text(game, "shisu_text", 47, "Add seeds first.");
            else if (action == 3 && !shisu_.portions[0])
                message_ = text(game, "shisu_text", 48, "Add fish first.");
            else
                ++current;
        } else if (action == 4) {
            if (shisu_.kneads >= 8) return;
            if (!shisu_.knead()) message_ = text(game, "shisu_text", 49, "Add fish and seeds first.");
        } else if (action == 5) {
            if (!shisu_.kneads) {
                message_ = text(game, "shisu_text", 57, "Try again.");
                return;
            }
            auto required = shisu_.portions;
            required[0] = 1;
            for (usize i = 0; i < ingredients.size(); ++i) {
                const auto qty = required[i];
                if (owned(inv, item_id(0, ingredients[i])) < qty) {
                    message_ = "Not enough ingredients.";
                    return;
                }
            }
            for (usize i = 0; i < ingredients.size(); ++i) {
                if (!required[i]) continue;
                const auto id = item_id(0, ingredients[i]);
                inv.items.at(id) -= required[i];
                if (!inv.items.at(id)) inv.items.erase(id);
            }
            // Shisu_End consumes every kneaded dish, even if its score falls below 51.
            if (!shisu_.balanced()) {
                message_ = text(game, "shisu_text", 57, "Try again.");
                shisu_ = {};
                return;
            }
            message_ = text(game, "shisu_text", 60, "The mayor enjoys it!");
            const auto charts = item_id(4, 10);
            if (game.items.find(charts) && !owned(inv, charts)) message_ += "    " + receive(game, charts);
            game.flags.set("activity.shisu.cleared"_id, 1);
            shisu_ = {};
        } else {
            shisu_ = {};
        }
        return;
    }
    if (page_ == Page::Desert) {
        if (action == 4) {
            desert_ = {};
            desert_night_ = true;
            desert_water_ = 100u;
        } else {
            desert_.walk_night(static_cast<u32>(action));
            desert_water_ = desert_.water * 100u / 16u;
            desert_night_ = !desert_.reached_oasis;
        }
        if (desert_.reached_oasis) {
            message_ = "Reached the oasis!";
            game.flags.set("activity.desert.oasis"_id, 1);
        } else if (!desert_.water)
            message_ = text(game, "desert_text", 0, "No water left.");
        else if (desert_.position.x <= -2)
            message_ = "The Evening Star has disappeared.";
        else if (desert_.position.y == 2)
            message_ = "The Evening Star is due west.";
        else
            message_ = text(game, "desert_text", 6, "Follow the stars.");
        return;
    }
    if (page_ == Page::HighLow) {
        const auto collect = [&] {
            inv.zenny += std::min(casino_.pot, std::numeric_limits<i64>::max() - inv.zenny);
            message_ = std::format("Collected {} Z.", casino_.pot);
            casino_.pot = 0;
            apply_caps_to_inventory(game.world, inv);
        };
        if (!action) {
            if (inv.zenny < casino_.stake) {
                message_ = "Not enough Zenny.";
                return;
            }
            inv.zenny -= casino_.stake;
            casino_.pot = casino_.stake;
            casino_.shuffle();
        } else if (action == 3) {
            collect();
        } else {
            const auto previous = casino_.deck[casino_.turned];
            const auto card = casino_.deck[++casino_.turned];
            const bool correct = (card > previous) == (action == 1);
            casino_.pot = correct ? casino_.pot * 2 : 0;
            message_ = std::format("{} then {}    {}", previous, card, correct ? "Correct!" : "Missed!");
            if (casino_.pot && casino_.turned + 1 == casino_.deck.size()) collect();
        }
        menu_.cursor = 0;
        return;
    }
    if (page_ == Page::Numbers) {
        if (!action) {
            if (inv.zenny < 500) {
                message_ = "Not enough Zenny.";
                return;
            }
            inv.zenny -= 500;
            casino_.pot = 0;
            casino_.shuffle();
            casino_.attempts = 1;
            return;
        }
        const auto [a, b, c] = casino_.digits;
        if (a == b || b == c || c == a) {
            message_ = "Choose three different digits.";
            return;
        }
        const auto [hits, blows] = casino_.compare_digits();
        casino_.history.push_back({casino_.digits, hits, blows});
        message_ = std::format("Hits {}    Blows {}", hits, blows);
        if (hits == 3) {
            const auto idx = (casino_.attempts - 1) * 3 + casino_.rng.minigame().range(0, 2);
            const auto* pool = game.prototypes ? game.prototypes->find("numbers_prize", std::to_string(idx)) : nullptr;
            message_ = "Correct!";
            if (pool) message_ += " " + receive(game, reward(pool));
            casino_.attempts = 0;
        } else if (++casino_.attempts > 8) {
            message_ = std::format("The answer was {}{}{}.", casino_.deck[0], casino_.deck[1], casino_.deck[2]);
            casino_.attempts = 0;
        }
    }
}

void Activities::well_action(Session& game, u32 pressed, f32 dt) {
    using namespace engine::sim;
    well_.timeout -= dt;
    if (well_.depth && well_.timeout <= 0.0f) {
        message_ = "Too slow. Lower the bucket again.";
        well_ = {};
        menu_.cursor = 0;
        return;
    }
    if (!pressed) return;
    const auto fail = [&] {
        message_ = "The bucket slipped. Try again.";
        well_ = {};
        menu_.cursor = 0;
    };
    well_.timeout = 3.0f;
    if (pressed & HostInputConfirm) {
        if (!well_.depth) well_.depth = static_cast<u32>(casino_.rng.minigame().range(3, 8));
        if (++well_.lowered > well_.depth) {
            fail();
            return;
        }
        message_ = "Lowering the bucket...";
        if (well_.lowered == well_.depth) {
            menu_.cursor = 1;
            message_ = "Splash! Rock the bucket left and right.";
        }
        return;
    }
    if (!well_.depth || well_.lowered != well_.depth) {
        fail();
        return;
    }
    if (well_.turns < 4) {
        const auto direction = pressed & (HostInputLeft | HostInputRight);
        if (!direction || direction == well_.previous) {
            fail();
            return;
        }
        well_.previous = direction;
        if (++well_.turns == 4) {
            menu_.cursor = 2;
            message_ = "Full! Pull up as many times as you lowered.";
        }
        return;
    }
    if (!(pressed & HostInputUp)) {
        fail();
        return;
    }
    --well_.depth;
    --well_.lowered;
    if (!well_.depth) {
        message_ = receive(game, item_id(0, 36));
        menu_.cursor = 0;
        well_ = {};
    }
}

usize Activities::page_size() const {
    if (activity_ == Activity::Fishing && offers_.empty()) return 3;
    if (activity_ == Activity::FairyVillage && village_art_ && page_ == Page::Home) return 3;
    if (page_ == Page::Well || page_ == Page::Desert || page_ == Page::Shisu || page_ == Page::Ingredients ||
        page_ == Page::Jukebox)
        return 3;
    return 6;
}

Str Activities::game_detail() const {
    if (page_ == Page::Jukebox) {
        const usize active = jukebox_track_ > 0u ? (jukebox_track_ - 1u) : menu_.cursor;
        const usize clamped = std::min(active, kJukeboxTracks.size() - 1u);
        return std::format("Music Room (commu03)    Track {:02}/{}    {}    {}", clamped + 1u, kJukeboxTracks.size(),
                           kJukeboxTracks[clamped].title, jukebox_track_ > 0u ? "[Playing]" : "[Stopped]");
    }
    if (page_ == Page::Shisu) {
        const auto [fish, seeds, vinegar, root] = shisu_.portions;
        return std::format("Fish {}  Shaly {}  Vinegar {}  Root {}  Knead {}  {} ({})", fish, seeds, vinegar, root,
                           shisu_.kneads, shisu_grade_label(shisu_), shisu_.score());
    }
    if (page_ == Page::Desert)
        return std::format("Night {}    {}    Water {}% ({}/16)    North {:.0f}    West {:.0f}", desert_.nights_elapsed,
                           desert_night_ ? "Night" : "Dawn", desert_water_, desert_.water, desert_.position.y,
                           -desert_.position.x);
    if (page_ == Page::HighLow && casino_.pot)
        return std::format("Card {}    Pot {} Z    {} cards left", casino_.deck[casino_.turned], casino_.pot,
                           8 - casino_.turned);
    if (page_ == Page::Numbers && casino_.attempts) {
        if (!casino_.history.empty()) {
            const auto& last = casino_.history.back();
            return std::format("Guess {} of 8    Last {}{}{}: {}H {}B", casino_.attempts, last.digits[0],
                               last.digits[1], last.digits[2], last.hits, last.blows);
        }
        return std::format("Guess {} of 8", casino_.attempts);
    }
    if (activity_ == Activity::FairyVillage) {
        const u32 stage = fairy_village_stage(village_);
        const u32 built = static_cast<u32>(village_.built_room_count());
        return std::format("Day {}    Food {}    Pop {}    {} ({}/5)    Next {}    Culture {}",
                           village_.generation_ticks, village_.food_stock, village_.fairies.size(),
                           fairy_village_stage_id(stage), stage, fairy_construction_threshold(built), village_.culture);
    }
    return {};
}

Str Activities::game_help(const Session&, const Entry& entry) const {
    if (entry.command == Command::Job) {
        const auto [hunt, strength, business, mind] = village_.fairies[entry.id].aptitude;
        return std::format("Hunting {}    Strength {}    Business {}    Intelligence {}", hunt, strength, business,
                           mind);
    }
    if (page_ == Page::Jukebox) return "Browse retail disc BGM tracks. Press Confirm to toggle live playback.";
    if (page_ == Page::Well) return "Count each press. Stop lowering at the splash.";
    if (page_ == Page::Shisu) return "Match the seeds to the fish size. Knead twice for the best texture.";
    if (page_ == Page::Desert) return "Follow the North Star, then the Evening Star west, then north again.";
    if (page_ == Page::HighLow) return "Guess higher or lower. Cards 1 to 9 appear once each.";
    if (page_ == Page::Numbers) return "Eight tries. A hit matches the place, a blow matches the digit.";
    if (entries_.empty()) return "No items available.";
    return {};
}

void Activities::draw_game(engine::sim::HostBridge& host, f32 scale) const {
    using namespace engine::sim;
    auto& frame = host.frame;
    const auto& content = game_content(host);
    const u32 tick = static_cast<u32>(std::fmod(elapsed_ * 8.0f, 1024.0f));

    if (page_ == Page::Album && !entries_.empty()) {
        const auto id = static_cast<u32>(entries_[menu_.cursor].id);
        draw_catch(host, id, 0, .14f, .455f, .19f * scale);
        draw_catch(host, id, tick + 1, .38f, .50f, .10f * scale);

        rect(frame, .51f, .450f, .39f, .225f, kPanelBg, 16);
        const auto fish_it = std::ranges::find_if(fish_, [id](const bof3::Item* item) { return item->id == id; });
        const auto* fish_proto = content.catalog.find("fish", std::to_string(id));
        const Str species = fish_it != fish_.end() ? (*fish_it)->name : std::format("Fish {}", id);
        const u32 avg_cm = fish_it != fish_.end() ? (*fish_it)->magnitude : 0u;
        const u32 max_cm = proto_number(fish_proto, "max_cm", avg_cm);
        const u32 base_pts = proto_number(fish_proto, "points");
        const i32 sell_z = fish_it != fish_.end() ? std::max(0, (*fish_it)->price / 2) : 0;

        label(frame, .525f, .462f, .027f * scale, std::format("Record Book    {}", species), kGold, 20);
        label(frame, .525f, .498f, .022f * scale,
              std::format("Avg {} cm    Max {} cm    {} pts", avg_cm, max_cm, base_pts), kPaper, 20);
        label(frame, .525f, .528f, .022f * scale,
              std::format("Sell value: {} Z    Rank: {}", sell_z, fishing_rank_label(base_pts)), kTeal, 20);

        u32 trade_count = 0u;
        Str first_trade;
        const Str fish_key = "fish_" + std::to_string(id);
        for (const Str& recipe_id : content.catalog.ids("manillo")) {
            const auto* recipe = content.catalog.find("manillo", recipe_id);
            const u32 qty = proto_number(recipe, fish_key);
            if (!qty) continue;
            ++trade_count;
            if (first_trade.empty()) {
                const Str reward_name =
                    catalog_item_name(content, proto_number(recipe, "category"), proto_number(recipe, "item"));
                first_trade = std::format("x{} -> {}", qty, reward_name);
            }
        }
        const Str manillo_line = trade_count > 0u ? std::format("Manillo ({} trades): {}", trade_count, first_trade)
                                                  : "Manillo: Not used in trades";
        label(frame, .525f, .562f, .021f * scale, manillo_line, kPaper, 20);
        label(frame, .525f, .600f, .020f * scale, "Use Coin lure at Manillo spots to barter fish.", kDim, 20);
    } else if (activity_ == Activity::Fishing && offers_.empty()) {
        const auto pose = fishing_.hooked ? static_cast<u32>(std::min(5.0f, (elapsed_ - cast_time_) * 12.0f)) : 6u;
        draw_activity_background(host, "fishing", pose, .09f, .445f, .82f, .16f);
        if (fishing_.hooked && !lures_.empty()) {
            const auto ratio = fishing_.cast_distance / std::max(1.0f, fishing_.tackle.max_cast_distance);
            draw_lure(host, lures_[lure_]->id, tick, .27f + .56f * ratio, .52f, .048f * scale);
        } else if (caught_) {
            draw_catch(host, caught_, 0, .38f, .455f, .135f * scale);
        }

        // Bate tackle readout, cast aim bar, live tension meter, and Left/Right jig Tech indicator.
        const i32 lateral =
            ((host.input.held_mask & HostInputRight) ? 1 : 0) - ((host.input.held_mask & HostInputLeft) ? 1 : 0);
        f32 aim = std::clamp(fishing_aim_ + 0.38f * std::sin(elapsed_ * 2.6f), 0.05f, 0.95f);
        u32 tech = fishing_tech_;
        const auto jig = step_fishing_jig(aim, tech, lateral, 1.0f / 60.0f);
        const f32 tension_ratio =
            fishing_.hooked
                ? std::clamp(fishing_.line_tension / std::max(1.0f, fishing_.tackle.line_strength), 0.0f, 1.0f)
                : std::clamp(fishing_tension_, 0.0f, 1.0f);
        u32 session_pts = 0u;
        for (const auto& c : fishing_.catches) session_pts += c.points;

        const Str rod_name = !rods_.empty() ? rods_[rod_]->name : Str{"Bamboo"};
        const Str lure_name = !lures_.empty() ? lures_[lure_]->name : Str{"Worm"};

        rect(frame, .49f, .447f, .415f, .156f, kPanelBg, 16);
        label(frame, .502f, .454f, .020f * scale, std::format("Bate  {} / {}", rod_name, lure_name), kGold, 20);
        label(frame, .502f, .480f, .019f * scale,
              std::format("Depth {:.1f}/{:.1f}m   Rank: {}", fishing_.cast_distance, fishing_.tackle.max_cast_distance,
                          fishing_rank_label(session_pts)),
              kPaper, 20);

        // Cast aim bar with moving pointer and sweet-spot band.
        label(frame, .502f, .506f, .018f * scale, "Aim", kDim, 20);
        rect(frame, .570f, .511f, .24f, .013f, kBarBg, 17);
        rect(frame, .660f, .511f, .06f, .013f, Vec4{0.25f, 0.55f, 0.45f, 0.9f}, 17);
        rect(frame, .570f + .228f * jig.aim, .507f, .012f, .021f, kGold, 18);

        // Live line tension readout during reel.
        label(frame, .502f, .534f, .018f * scale, "Tension", kDim, 20);
        rect(frame, .570f, .539f, .24f, .013f, kBarBg, 17);
        Vec4 tension_col = kTeal;
        if (tension_ratio > 0.76f)
            tension_col = kAlert;
        else if (tension_ratio > 0.50f)
            tension_col = kGold;
        rect(frame, .570f, .539f, .24f * tension_ratio, .013f, tension_col, 18);
        label(frame, .818f, .534f, .018f * scale, std::format("{:3.0f}%", tension_ratio * 100.0f), tension_col, 20);

        // Tech counter & active jig flash.
        const bool tech_lit = jig.tech_triggered || tech > 0u;
        label(frame, .502f, .568f, .019f * scale,
              std::format("Tech +{}   Bite +{:.0f}%", tech, jig.bite_bonus * 100.0f), tech_lit ? kTeal : kDim, 20);
        if (jig.tech_triggered) {
            rect(frame, .805f, .562f, .090f, .028f, kGold, 18);
            label(frame, .816f, .568f, .020f * scale, "Tech!", Vec4{0.05f, 0.08f, 0.16f, 1.0f}, 20);
        }
    } else if (activity_ == Activity::Fishing) {
        draw_catch(host, 22, tick + 1, .46f, .09f, .08f);
    } else if (activity_ == Activity::FairyVillage && page_ == Page::Home) {
        draw_activity_background(host, "village", tick, .09f, .445f, .82f, .215f);
        for (usize i = 0; i < std::min<usize>(village_.fairies.size(), 7); ++i)
            draw_fairy(host, static_cast<u32>(i), tick, .19f + static_cast<f32>(i) * .10f, .505f, .075f * scale);

        const u32 stage = fairy_village_stage(village_);
        const u32 built = static_cast<u32>(village_.built_room_count());
        const u32 next_threshold = fairy_construction_threshold(built);
        rect(frame, .09f, .445f, .82f, .034f, kPanelBg, 16);
        label(frame, .102f, .452f, .020f * scale,
              std::format("Stage {} ({}/5)   Pop {}   Food {}   Next {}   Battles {}/5", fairy_village_stage_id(stage),
                          stage, village_.fairies.size(), village_.food_stock, next_threshold,
                          village_battle_wins_ % 5u),
              kGold, 20);

        // Retail gated facility unlock grid (9 Fairy Village rooms).
        struct RoomBadge {
            StrView name;
            FairyJob job;
            u32 req_stage;
        };
        constexpr auto kRooms = std::to_array<RoomBadge>({
            {"Merchants", FairyJob::Shop, 1u},
            {"Gift", FairyJob::Gift, 1u},
            {"Inn", FairyJob::Inn, 2u},
            {"Explorer", FairyJob::Expedition, 2u},
            {"Copy Shop", FairyJob::CopyShop, 3u},
            {"Antiques", FairyJob::Antiques, 3u},
            {"Music / Jukebox", FairyJob::Music, 4u},
            {"Fortune", FairyJob::Fortune, 4u},
            {"Casino", FairyJob::Casino, 5u},
        });
        rect(frame, .09f, .592f, .82f, .090f, kPanelBg, 16);
        for (usize i = 0; i < kRooms.size(); ++i) {
            const usize col = i % 3u;
            const usize r = i / 3u;
            const f32 x = .102f + static_cast<f32>(col) * .272f;
            const f32 y = .598f + static_cast<f32>(r) * .027f;
            const bool open = fairy_room_unlocked(village_, kRooms[i].job);
            label(frame, x, y, .018f * scale,
                  std::format("{} [{}]", kRooms[i].name, open ? "OPEN" : std::format("S{}", kRooms[i].req_stage)),
                  open ? kTeal : kDim, 20);
        }
    } else if (page_ == Page::Jukebox) {
        const usize preview_idx =
            std::min(jukebox_track_ > 0u ? (jukebox_track_ - 1u) : menu_.cursor, kJukeboxTracks.size() - 1u);
        const auto& track = kJukeboxTracks[preview_idx];
        Str disc_score = std::format("BGM 0x{:02X}", track.bgm_id);
        if (track.bgm_id < content.scores.size()) {
            disc_score = content.scores[track.bgm_id];
            if (jukebox_track_ > 0u) {
                const u32 media_idx = resolve_media_index(host, disc_score);
                if (media_idx > 0u) frame.background_music = media_idx;
            }
        }

        rect(frame, .09f, .448f, .82f, .232f, kPanelBg, 16);
        label(frame, .11f, .462f, .028f * scale,
              std::format("Fairy Music Room (commu03)    {}", jukebox_track_ > 0u ? "[PLAYING]" : "[PREVIEW]"),
              jukebox_track_ > 0u ? kTeal : kGold, 20);
        label(frame, .11f, .504f, .026f * scale,
              std::format("Track {:02}/{}: {}", preview_idx + 1u, kJukeboxTracks.size(), track.title), kPaper, 20);
        label(frame, .11f, .540f, .021f * scale,
              std::format("Disc Cue: {} (0x{:02X})    Output: {}", disc_score, track.bgm_id,
                          frame.audio_mix.mono ? "MONO" : "STEREO"),
              kDim, 20);

        // Animated L/R volume bars mirroring commu03 Fairy_DrawMusicRoom.
        const f32 level_l = jukebox_track_ > 0u ? (0.35f + 0.55f * std::abs(std::sin(elapsed_ * 5.3f))) : 0.04f;
        const f32 level_r = jukebox_track_ > 0u ? (0.35f + 0.55f * std::abs(std::cos(elapsed_ * 4.7f))) : 0.04f;
        label(frame, .11f, .584f, .020f * scale, "VOL L", kPaper, 20);
        rect(frame, .21f, .590f, .64f, .016f, kBarBg, 17);
        rect(frame, .21f, .590f, .64f * level_l, .016f, kTeal, 18);
        label(frame, .11f, .618f, .020f * scale, "VOL R", kPaper, 20);
        rect(frame, .21f, .624f, .64f, .016f, kBarBg, 17);
        rect(frame, .21f, .624f, .64f * level_r, .016f, kGold, 18);
    } else if (page_ == Page::Well) {
        draw_activity_background(host, "well", well_.turns, .09f, .445f, .82f, .215f);
    } else if (page_ == Page::Desert) {
        draw_activity_background(host, "desert", tick, .09f, .445f, .82f, .215f);

        // Live night-sky starfield compass, Day/Night indicator, and Water Canteen bar.
        rect(frame, .53f, .445f, .380f, .215f, desert_night_ ? kNightSky : kDawnSky, 16);
        constexpr auto kStarCoords = std::to_array<Vec2>({
            {.55f, .47f},
            {.60f, .50f},
            {.65f, .46f},
            {.78f, .48f},
            {.85f, .50f},
            {.58f, .55f},
            {.83f, .55f},
        });
        for (usize i = 0; i < kStarCoords.size(); ++i) {
            const f32 twinkle = 0.45f + 0.55f * std::abs(std::sin(elapsed_ * 2.5f + static_cast<f32>(i)));
            rect(frame, kStarCoords[i].x, kStarCoords[i].y, .005f, .007f, Vec4{twinkle, twinkle, 1.0f, 1.0f}, 17);
        }

        // North Star (N), Evening Star (W), and False North Star (E).
        const bool evening_visible = desert_.position.x > -2.0f;
        rect(frame, .715f, .456f, .010f, .014f, kTeal, 18);
        label(frame, .660f, .472f, .017f * scale, "N  North Star", kTeal, 20);
        rect(frame, .548f, .512f, .009f, .012f, evening_visible ? kGold : kDim, 18);
        label(frame, .540f, .528f, .016f * scale, evening_visible ? "W  Evening" : "W  (Set)",
              evening_visible ? kGold : kDim, 20);
        rect(frame, .882f, .510f, .009f, .012f, kAlert, 18);
        label(frame, .795f, .528f, .016f * scale, "E  False Star", kAlert, 20);

        // Heading compass pointer previewing the highlighted direction.
        const Vec2 center{.720f, .522f};
        Vec2 tip = center + Vec2{0.0f, -0.022f};
        Vec2 wing_a = center + Vec2{-0.009f, 0.008f};
        Vec2 wing_b = center + Vec2{0.009f, 0.008f};
        if (menu_.cursor == 1u) {
            tip = center + Vec2{-0.022f, 0.0f};
            wing_a = center + Vec2{0.008f, -0.009f};
            wing_b = center + Vec2{0.008f, 0.009f};
        } else if (menu_.cursor == 2u) {
            tip = center + Vec2{0.022f, 0.0f};
            wing_a = center + Vec2{-0.008f, -0.009f};
            wing_b = center + Vec2{-0.008f, 0.009f};
        } else if (menu_.cursor == 3u) {
            tip = center + Vec2{0.0f, 0.022f};
            wing_a = center + Vec2{-0.009f, -0.008f};
            wing_b = center + Vec2{0.009f, -0.008f};
        }
        triangle(frame, tip, wing_a, wing_b, kGold, 18);

        label(frame, .540f, .453f, .017f * scale, desert_night_ ? "[NIGHT]" : "[DAWN]", desert_night_ ? kTeal : kGold,
              20);
        label(frame, .795f, .453f, .017f * scale,
              std::format("({:.0f}, {:.0f})", desert_.position.x, desert_.position.y), kPaper, 20);

        // Water Canteen bar and contextual navigation clue.
        const f32 water_ratio = std::clamp(static_cast<f32>(desert_water_) / 100.0f, 0.0f, 1.0f);
        Vec4 water_col = kTeal;
        if (water_ratio <= 0.25f)
            water_col = kAlert;
        else if (water_ratio <= 0.50f)
            water_col = kGold;
        label(frame, .540f, .580f, .017f * scale, std::format("Water {}%", desert_water_), water_col, 20);
        rect(frame, .648f, .585f, .248f, .014f, kBarBg, 17);
        rect(frame, .648f, .585f, .248f * water_ratio, .014f, water_col, 18);
        label(frame, .540f, .616f, .016f * scale, desert_step_clue(desert_), kPaper, 20);
    } else if (page_ == Page::HighLow) {
        for (usize i = 0; i < casino_.deck.size(); ++i) {
            const auto card = casino_.pot && i <= casino_.turned ? casino_.deck[i] : 0u;
            draw_card(host, card, .09f + static_cast<f32>(i) * .09f, .46f, .17f);
        }
    } else if (page_ == Page::Numbers) {
        // 3-digit Guess/Hit/Blow history (left) and retail Numbers payout table (right).
        rect(frame, .09f, .514f, .43f, .174f, kPanelBg, 16);
        label(frame, .105f, .522f, .021f * scale,
              std::format("Guess History    Code: {}-{}-{}", casino_.digits[0], casino_.digits[1], casino_.digits[2]),
              kGold, 20);
        for (usize i = 0; i < 8u; ++i) {
            const usize col = i / 4u;
            const usize r = i % 4u;
            const f32 x = .105f + static_cast<f32>(col) * .208f;
            const f32 y = .554f + static_cast<f32>(r) * .031f;
            if (i < casino_.history.size()) {
                const auto& g = casino_.history[i];
                label(
                    frame, x, y, .019f * scale,
                    std::format("#{}: {}{}{}  {}H {}B", i + 1u, g.digits[0], g.digits[1], g.digits[2], g.hits, g.blows),
                    g.hits == 3u ? kGold : kTeal, 20);
            } else {
                label(frame, x, y, .019f * scale, std::format("#{}: ---  -H -B", i + 1u), kDim, 20);
            }
        }

        rect(frame, .53f, .514f, .38f, .174f, kPanelBg, 16);
        label(frame, .545f, .522f, .021f * scale, "Payout Table (500 Z Entry)", kGold, 20);
        constexpr auto kTiers = std::to_array<std::pair<u32, StrView>>({
            {0u, "1 try"},
            {3u, "2 tries"},
            {9u, "4 tries"},
            {18u, "7-8 tries"},
        });
        for (usize i = 0; i < kTiers.size(); ++i) {
            const auto* prize = content.catalog.find("numbers_prize", std::to_string(kTiers[i].first));
            const Str reward_name =
                prize ? catalog_item_name(content, proto_number(prize, "category"), proto_number(prize, "item"))
                      : Str{"Mystery Prize"};
            const bool active_tier =
                casino_.attempts > 0u &&
                ((i == 0u && casino_.attempts == 1u) || (i == 1u && casino_.attempts == 2u) ||
                 (i == 2u && casino_.attempts >= 3u && casino_.attempts <= 6u) || (i == 3u && casino_.attempts >= 7u));
            label(frame, .545f, .554f + static_cast<f32>(i) * .031f, .019f * scale,
                  std::format("{}: {}", kTiers[i].second, reward_name), active_tier ? kTeal : kPaper, 20);
        }
    } else if (page_ == Page::Shisu || page_ == Page::Ingredients) {
        draw_activity_background(host, "shisu", shisu_.balanced() ? 2u : static_cast<u32>(shisu_.kneads > 0), .09f,
                                 .445f, .82f, .215f);
        if (page_ == Page::Shisu) {
            const auto [fish, seeds, vinegar, root] = shisu_.portions;
            const i64 pts = shisu_.score();
            const StrView grade = shisu_grade_label(shisu_);
            Vec4 grade_col = kGold;
            if (shisu_.balanced())
                grade_col = kTeal;
            else if (shisu_.kneads > 0u)
                grade_col = kAlert;

            // Visual sushi plate with layered toppings and shisu_toppings.c horseradish green tint.
            rect(frame, .50f, .445f, .410f, .215f, kPanelBg, 16);
            label(frame, .512f, .455f, .021f * scale, std::format("Shisu Plate   {} ({})", grade, pts), grade_col, 20);

            rect(frame, .520f, .534f, .165f, .018f, kWoodPlate, 17);
            if (seeds > 0u) {
                const f32 w = std::clamp(static_cast<f32>(seeds) / 16.0f, 0.15f, 1.0f) * .135f;
                const f32 h = std::max(0.012f, 0.024f - 0.002f * static_cast<f32>(std::min(shisu_.kneads, 4u)));
                rect(frame, .602f - w * 0.5f, .534f - h, w, h, kPaper, 17);
            }
            if (vinegar > 0u) {
                const f32 w = std::clamp(static_cast<f32>(vinegar) / 6.0f, 0.20f, 1.0f) * .115f;
                rect(frame, .602f - w * 0.5f, .515f, w, .006f, kGold, 18);
            }
            if (fish > 0u) {
                const f32 w = std::clamp(static_cast<f32>(fish) / 16.0f, 0.35f, 1.0f) * .145f;
                const f32 green_shift = std::clamp(static_cast<f32>(root) * 0.04f, 0.0f, 0.45f);
                const Vec4 fish_col{std::max(0.20f, 0.62f - green_shift), std::min(1.0f, 0.72f + green_shift),
                                    std::max(0.25f, 0.85f - green_shift), 1.0f};
                rect(frame, .602f - w * 0.5f, .498f, w, .016f, fish_col, 18);
            }
            if (root > 0u) {
                const f32 w = std::clamp(static_cast<f32>(root) / 8.0f, 0.20f, 1.0f) * .045f;
                rect(frame, .602f - w * 0.5f, .488f, w, .010f, kWasabi, 19);
            }

            // Layered topping counters.
            struct LayerInfo {
                StrView name;
                u32 count;
                u32 cap;
                Vec4 color;
            };
            const auto layers = std::to_array<LayerInfo>({
                {"Mackerel", fish, 16u, kTeal},
                {"Shaly Seed", seeds, 16u, kPaper},
                {"Vinegar", vinegar, 6u, kGold},
                {"Horseradish", root, 8u, kWasabi},
            });
            for (usize i = 0; i < layers.size(); ++i) {
                const f32 y = .486f + static_cast<f32>(i) * .030f;
                const f32 fill =
                    std::clamp(static_cast<f32>(layers[i].count) / static_cast<f32>(layers[i].cap), 0.0f, 1.0f);
                label(frame, .700f, y, .016f * scale, std::format("{} {}", layers[i].name, layers[i].count), kPaper,
                      20);
                rect(frame, .812f, y + .004f, .082f, .011f, kBarBg, 17);
                rect(frame, .812f, y + .004f, .082f * fill, .011f, layers[i].color, 18);
            }

            // Knead meter (0..8) with ideal 2-knead target notch.
            Vec4 knead_col = kGold;
            if (shisu_.kneads == 2u)
                knead_col = kTeal;
            else if (shisu_.kneads > 2u)
                knead_col = kAlert;
            label(frame, .512f, .616f, .018f * scale, std::format("Knead {}/8 (ideal 2)", shisu_.kneads),
                  shisu_.kneads == 2u ? kTeal : kPaper, 20);
            rect(frame, .688f, .621f, .206f, .014f, kBarBg, 17);
            rect(frame, .688f + .206f * (2.0f / 8.0f), .617f, .006f, .022f, kGold, 19);
            rect(frame, .688f, .621f, .206f * (static_cast<f32>(std::min(shisu_.kneads, 8u)) / 8.0f), .014f, knead_col,
                 18);
        }
    }
}
} // namespace bof3
