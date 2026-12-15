#include "activities.hpp"
#include "session.hpp"
#include "ui_assets.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <limits>

namespace bof3 {
namespace {
constexpr auto ingredients = std::to_array<u32>({77, 35, 36, 86});
constexpr auto names = std::to_array<StrView>({"Mackerel", "Shaly Seed", "Vinegar", "Horseradish"});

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
} // namespace

void Activities::game_rows(Session& game) {
    switch (page_) {
    case Page::Home:
        if (activity_ == Activity::FairyVillage) {
            village_rows(game);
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
        village_.food_stock = std::clamp<i64>(village_.food_stock - demand, 0, 99);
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
        if (action == 4)
            desert_ = {};
        else
            desert_.walk_night(static_cast<u32>(action));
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
    if (page_ == Page::Well || page_ == Page::Desert || page_ == Page::Shisu || page_ == Page::Ingredients) return 3;
    return 6;
}

Str Activities::game_detail() const {
    if (page_ == Page::Shisu) {
        const auto [fish, seeds, vinegar, root] = shisu_.portions;
        return std::format("Fish {}    Shaly {}    Vinegar {}    Horseradish {}    Kneaded {}", fish, seeds, vinegar,
                           root, shisu_.kneads);
    }
    if (page_ == Page::Desert)
        return std::format("Night {}    Water {}    North {:.0f}    West {:.0f}", desert_.nights_elapsed, desert_.water,
                           desert_.position.y, -desert_.position.x);
    if (page_ == Page::HighLow && casino_.pot)
        return std::format("Card {}    Pot {} Z    {} cards left", casino_.deck[casino_.turned], casino_.pot,
                           8 - casino_.turned);
    if (page_ == Page::Numbers && casino_.attempts) return std::format("Guess {} of 8", casino_.attempts);
    if (activity_ == Activity::FairyVillage)
        return std::format("Day {}    Food {}    Rooms {}    Culture {}", village_.generation_ticks,
                           village_.food_stock, village_.built_room_count(), village_.culture);
    return {};
}

Str Activities::game_help(const Session&, const Entry& entry) const {
    if (entry.command == Command::Job) {
        const auto [hunt, strength, business, mind] = village_.fairies[entry.id].aptitude;
        return std::format("Hunting {}    Strength {}    Business {}    Intelligence {}", hunt, strength, business,
                           mind);
    }
    if (page_ == Page::Well) return "Count each press. Stop lowering at the splash.";
    if (page_ == Page::Shisu) return "Match the seeds to the fish size. Knead twice for the best texture.";
    if (page_ == Page::Desert) return "Follow the North Star, then the Evening Star west, then north again.";
    if (page_ == Page::HighLow) return "Guess higher or lower. Cards 1 to 9 appear once each.";
    if (page_ == Page::Numbers) return "Eight tries. A hit matches the place, a blow matches the digit.";
    if (entries_.empty()) return "No items available.";
    return {};
}

void Activities::draw_game(engine::sim::HostBridge& host, f32 scale) const {
    const u32 tick = static_cast<u32>(std::fmod(elapsed_ * 8.0f, 1024.0f));
    if (page_ == Page::Album && !entries_.empty()) {
        const auto id = static_cast<u32>(entries_[menu_.cursor].id);
        draw_catch(host, id, 0, .24f, .45f, .20f * scale);
        draw_catch(host, id, tick + 1, .63f, .50f, .10f * scale);
    } else if (activity_ == Activity::Fishing && offers_.empty()) {
        const auto pose = fishing_.hooked ? static_cast<u32>(std::min(5.0f, (elapsed_ - cast_time_) * 12.0f)) : 6u;
        draw_activity_background(host, "fishing", pose, .09f, .445f, .82f, .16f);
        if (fishing_.hooked && !lures_.empty()) {
            const auto ratio = fishing_.cast_distance / std::max(1.0f, fishing_.tackle.max_cast_distance);
            draw_lure(host, lures_[lure_]->id, tick, .27f + .56f * ratio, .52f, .048f * scale);
        } else if (caught_) {
            draw_catch(host, caught_, 0, .64f, .45f, .144f * scale);
        }
    } else if (activity_ == Activity::Fishing) {
        draw_catch(host, 22, tick + 1, .46f, .09f, .08f);
    } else if (activity_ == Activity::FairyVillage && page_ == Page::Home) {
        draw_activity_background(host, "village", tick, .09f, .445f, .82f, .215f);
        for (usize i = 0; i < std::min<usize>(village_.fairies.size(), 7); ++i)
            draw_fairy(host, static_cast<u32>(i), tick, .19f + static_cast<f32>(i) * .10f, .54f, .08f * scale);
    } else if (page_ == Page::Well) {
        draw_activity_background(host, "well", well_.turns, .09f, .445f, .82f, .215f);
    } else if (page_ == Page::Desert) {
        draw_activity_background(host, "desert", tick, .09f, .445f, .82f, .215f);
    } else if (page_ == Page::HighLow) {
        for (usize i = 0; i < casino_.deck.size(); ++i) {
            const auto card = casino_.pot && i <= casino_.turned ? casino_.deck[i] : 0u;
            draw_card(host, card, .09f + static_cast<f32>(i) * .09f, .46f, .17f);
        }
    } else if (page_ == Page::Shisu || page_ == Page::Ingredients) {
        draw_activity_background(host, "shisu", shisu_.balanced() ? 2u : static_cast<u32>(shisu_.kneads > 0), .09f,
                                 .445f, .82f, .215f);
    }
}
} // namespace bof3
