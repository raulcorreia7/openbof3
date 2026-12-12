#include "game/game.hpp"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <locale>
#include <sstream>
#include <stdexcept>

namespace reborn::game {
namespace {

constexpr int shop_tile = 3;
constexpr int encounter_tile = 9;
constexpr int last_tile = 10;
constexpr int starting_coins = 20;
constexpr int victory_coins = 12;
constexpr int ability_charge = 2;
constexpr std::size_t max_chapters = 12;
constexpr std::size_t max_message_bytes = 512;
constexpr std::size_t max_save_bytes = 1024;
constexpr int campaign_version = 1;
constexpr int save_version = 1;

void enter_chapter(const content::data::Campaign& campaign, State& state, int charge) {
    state.phase = Phase::Field;
    state.x = 0;
    state.hp = campaign.max_hp;
    state.enemy_hp = 0;
    state.charge = charge;
    state.turn = 0;
    state.message = campaign.chapters[state.chapter].intro;
}

void field(const content::data::Campaign& campaign, const content::data::Chapter& chapter, State& state,
           Action action) {
    if (action == Action::Left) {
        state.x = std::max(0, state.x - 1);
    } else if (action == Action::Right) {
        state.x = std::min(last_tile, state.x + 1);
    } else if (action == Action::Interact && state.x == shop_tile) {
        state.phase = Phase::Shop;
        state.message = campaign.item + " costs " + std::to_string(chapter.price) + " coins.";
    } else if (action == Action::Interact && state.x == encounter_tile) {
        state.phase = Phase::Battle;
        state.enemy_hp = chapter.hp;
        state.message = chapter.foe + " approaches.";
    }
}

void shop(const content::data::Campaign& campaign, const content::data::Chapter& chapter, State& state,
          Action action) {
    if (action == Action::Secondary) {
        state.phase = Phase::Field;
        state.message = "You leave the shop.";
    } else if (action == Action::Primary && state.coins >= chapter.price) {
        state.coins -= chapter.price;
        ++state.tonics;
        state.message = "Bought " + campaign.item + ".";
    } else if (action == Action::Primary) {
        state.message = "You need " + std::to_string(chapter.price) + " coins for " +
                        campaign.item + ".";
    }
}

void battle(const content::data::Campaign& campaign, const content::data::Chapter& chapter, State& state,
            Action action) {
    int damage = 0;
    int counterattack = chapter.power;
    if (action == Action::Primary) {
        damage = campaign.attack;
        state.charge = std::min(ability_charge, state.charge + 1);
        state.message = campaign.hero + " strikes for " + std::to_string(damage) + ".";
    } else if (action == Action::Secondary && state.charge == ability_charge) {
        damage = 3 * campaign.attack;
        state.charge -= ability_charge;
        state.message = campaign.ability + " hits for " + std::to_string(damage) + ".";
    } else if (action == Action::Secondary) {
        counterattack /= 4;
        ++state.charge;
        state.message = campaign.hero + " braces and gains charge.";
    } else if (action == Action::Tonic) {
        if (state.tonics == 0) {
            state.message = "No " + campaign.item + " left.";
            return;
        }
        const int healing = std::min(campaign.heal, campaign.max_hp - state.hp);
        if (healing == 0) {
            state.message = campaign.hero + " is already at full HP.";
            return;
        }
        --state.tonics;
        state.hp += healing;
        state.message = campaign.item + " restores " + std::to_string(healing) + " HP.";
    } else {
        return;
    }

    ++state.turn;
    state.enemy_hp = std::max(0, state.enemy_hp - damage);
    if (state.enemy_hp == 0) {
        state.phase = Phase::Choice;
        state.coins += victory_coins;
        state.message += " Victory earns " + std::to_string(victory_coins) + " coins.";
        return;
    }

    state.hp = std::max(0, state.hp - counterattack);
    state.message += " " + chapter.foe + " hits for " + std::to_string(counterattack) + ".";
    if (state.hp == 0) {
        state.phase = Phase::Defeat;
    }
}

void choose(const content::data::Campaign& campaign, const content::data::Chapter& chapter, State& state,
            Action action) {
    if (action != Action::Primary && action != Action::Secondary) {
        return;
    }

    state.phase = Phase::Result;
    state.message = chapter.outro;
    const bool final_choice = static_cast<std::size_t>(state.chapter + 1) == campaign.chapters.size();
    if (action == Action::Primary) {
        state.decisions |= 1U << state.chapter;
        ++state.score;
        if (!final_choice) {
            state.message += " Start the next chapter with 1 charge.";
        }
    } else {
        --state.score;
        if (!final_choice) {
            ++state.tonics;
            state.message += " Received " + campaign.item + ".";
        }
    }
}

class Checksum {
public:
    void add(std::uint64_t number) {
        for (int byte = 0; byte < 8; ++byte) {
            add_byte(static_cast<unsigned char>(number));
            number >>= 8;
        }
    }

    void add(std::string_view bytes) {
        add(bytes.size());
        for (const unsigned char byte : bytes) {
            add_byte(byte);
        }
    }

    std::uint64_t value() const { return value_; }

private:
    void add_byte(unsigned char byte) {
        value_ ^= byte;
        value_ *= 1099511628211ULL;
    }

    std::uint64_t value_ = 14695981039346656037ULL;
};

std::uint64_t campaign_checksum(const content::data::Campaign& campaign) {
    Checksum digest;
    digest.add(campaign_version);
    for (const std::string* field : {&campaign.id, &campaign.title, &campaign.tagline, &campaign.hero,
                                    &campaign.ability, &campaign.item, &campaign.ending_a,
                                    &campaign.ending_b}) {
        digest.add(*field);
    }
    for (const unsigned color : campaign.palette) {
        digest.add(color);
    }
    digest.add(campaign.max_hp);
    digest.add(campaign.attack);
    digest.add(campaign.heal);
    digest.add(campaign.chapters.size());
    for (const auto& chapter : campaign.chapters) {
        for (const std::string* field : {&chapter.place, &chapter.intro, &chapter.foe, &chapter.choice_a,
                                        &chapter.choice_b, &chapter.outro}) {
            digest.add(*field);
        }
        digest.add(chapter.hp);
        digest.add(chapter.power);
        digest.add(chapter.price);
    }
    return digest.value();
}

std::uint64_t payload_checksum(std::string_view payload) {
    Checksum digest;
    digest.add(payload);
    return digest.value();
}

int chapter_charge(const State& state) {
    return state.chapter > 0 && (state.decisions & (1U << (state.chapter - 1))) != 0 ? 1 : 0;
}

bool valid_state(const content::data::Campaign& campaign, const State& state) {
    if (campaign.chapters.size() > max_chapters || state.chapter < 0 ||
        static_cast<std::size_t>(state.chapter) >= campaign.chapters.size()) {
        return false;
    }
    const auto& chapter = campaign.chapters[state.chapter];
    const bool chose = state.phase == Phase::Result || state.phase == Phase::Ending;
    const int choices = state.chapter + chose;
    const int victories = state.chapter + (chose || state.phase == Phase::Choice);
    const int earned = starting_coins + victories * victory_coins;
    const int choice_a_count = std::popcount(state.decisions);
    const int choice_b_count = choices - choice_a_count;
    const int turn_limit = 3 * chapter.hp + earned + choices;

    if (state.x < 0 || state.x > last_tile || state.hp < 0 || state.hp > campaign.max_hp ||
        state.enemy_hp < 0 || state.enemy_hp > chapter.hp || state.coins < 0 || state.coins > earned ||
        state.tonics < 0 || state.tonics > earned - state.coins + choice_b_count ||
        state.charge < 0 || state.charge > ability_charge || state.turn > static_cast<unsigned>(turn_limit) ||
        state.decisions >= (1U << choices) || state.score != choice_a_count - choice_b_count ||
        state.message.size() > max_message_bytes || !std::ranges::all_of(state.message, [](unsigned char ch) {
            return ch >= 32 && ch <= 126;
        })) {
        return false;
    }

    switch (state.phase) {
    case Phase::Shop:
        if (state.x != shop_tile) {
            return false;
        }
        [[fallthrough]];
    case Phase::Field:
        return state.hp == campaign.max_hp && state.enemy_hp == 0 && state.turn == 0 &&
               state.charge == chapter_charge(state);
    case Phase::Battle:
        return state.x == encounter_tile && state.hp > 0 && state.enemy_hp > 0 &&
               (state.turn > 0 || (state.hp == campaign.max_hp && state.enemy_hp == chapter.hp &&
                                  state.charge == chapter_charge(state)));
    case Phase::Ending:
        if (static_cast<std::size_t>(state.chapter + 1) != campaign.chapters.size()) {
            return false;
        }
        [[fallthrough]];
    case Phase::Choice:
    case Phase::Result:
        return state.x == encounter_tile && state.hp > 0 && state.enemy_hp == 0 && state.turn > 0;
    case Phase::Defeat:
        return state.x == encounter_tile && state.hp == 0 && state.enemy_hp > 0 && state.turn > 0;
    }
    return false;
}

std::istringstream read_line(std::string_view bytes, std::string_view& remainder) {
    const auto newline = bytes.find('\n');
    if (newline == std::string_view::npos) {
        throw std::runtime_error("Incomplete save.");
    }
    remainder = bytes.substr(newline + 1);
    std::istringstream line{std::string(bytes.substr(0, newline))};
    line.imbue(std::locale::classic());
    return line;
}

} // namespace

State start(const content::data::Campaign& campaign) {
    if (campaign.chapters.empty()) {
        throw std::runtime_error("Campaign has no chapters.");
    }
    State state;
    state.coins = starting_coins;
    enter_chapter(campaign, state, 0);
    return state;
}

void step(const content::data::Campaign& campaign, State& state, Action action) {
    if (state.chapter < 0 || static_cast<std::size_t>(state.chapter) >= campaign.chapters.size()) {
        return;
    }
    const auto& chapter = campaign.chapters[state.chapter];
    switch (state.phase) {
    case Phase::Field:
        field(campaign, chapter, state, action);
        break;
    case Phase::Shop:
        shop(campaign, chapter, state, action);
        break;
    case Phase::Battle:
        battle(campaign, chapter, state, action);
        break;
    case Phase::Choice:
        choose(campaign, chapter, state, action);
        break;
    case Phase::Result:
        if (action != Action::Interact) {
            break;
        }
        if (static_cast<std::size_t>(state.chapter + 1) == campaign.chapters.size()) {
            state.phase = Phase::Ending;
            state.message = state.score >= 0 ? campaign.ending_a : campaign.ending_b;
        } else {
            ++state.chapter;
            enter_chapter(campaign, state, chapter_charge(state));
        }
        break;
    case Phase::Ending:
    case Phase::Defeat:
        if (action == Action::Interact) {
            state = start(campaign);
        }
        break;
    }
}

std::string save(const content::data::Campaign& campaign, const State& state) {
    if (!valid_state(campaign, state)) {
        throw std::runtime_error("Invalid game state.");
    }

    std::ostringstream data;
    data.imbue(std::locale::classic());
    data << static_cast<int>(state.phase) << ' ' << state.chapter << ' ' << state.x << ' ' << state.hp
         << ' ' << state.enemy_hp << ' ' << state.coins << ' ' << state.tonics << ' ' << state.charge
         << ' ' << state.score << ' ' << state.decisions << ' ' << state.turn << '\n' << state.message;
    const std::string payload = data.str();

    std::ostringstream output;
    output.imbue(std::locale::classic());
    output << "REBORN " << save_version << ' ' << campaign_checksum(campaign) << ' '
           << payload_checksum(payload) << '\n' << payload;
    return output.str();
}

State load(const content::data::Campaign& campaign, std::string_view bytes) {
    if (bytes.size() > max_save_bytes) {
        throw std::runtime_error("Save is too large.");
    }

    std::string_view payload;
    auto header = read_line(bytes, payload);
    std::string magic;
    int version;
    std::uint64_t identity, checksum;
    if (!(header >> magic >> version >> identity >> checksum) || magic != "REBORN" ||
        version != save_version || header.peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Invalid save header.");
    }
    if (identity != campaign_checksum(campaign)) {
        throw std::runtime_error("Save belongs to different campaign content.");
    }
    if (checksum != payload_checksum(payload)) {
        throw std::runtime_error("Damaged save data.");
    }

    State state;
    std::string_view message;
    auto data = read_line(payload, message);
    int phase;
    if (!(data >> phase >> state.chapter >> state.x >> state.hp >> state.enemy_hp >> state.coins >>
          state.tonics >> state.charge >> state.score >> state.decisions >> state.turn) ||
        phase < static_cast<int>(Phase::Field) || phase > static_cast<int>(Phase::Defeat) ||
        data.peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Invalid save data.");
    }
    state.phase = static_cast<Phase>(phase);
    state.message = message;
    if (!valid_state(campaign, state)) {
        throw std::runtime_error("Invalid game state in save.");
    }
    return state;
}

} // namespace reborn::game
