#include <bof3/systems/party/growth_table.hpp>

#include "builtin_scenes.hpp"
#include "host_internal.hpp"
#include "render_scratch.hpp"
#include "story_audio_subhost.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <format>
#include <limits>
#include <utility>

namespace bof3::scene {
namespace {

constexpr u32 kByteMask = 0xFFu;
constexpr u32 kBitsPerWord = 64u;
constexpr f32 kCameraShakeOffset = 0.25f;
constexpr i32 kInvulnerableEventActorHp = 65535;
constexpr usize kRetailEnemyNameCap = 8u;
constexpr u16 kNoHomeArea = 0xFFFFu;
constexpr StrView kShisuSceneId = "bof3.shisu";

struct RetailEncounterRoute {
    u16 home_area_id = kNoHomeArea;
    u8 enemy_group = 7u;
    u16 enemy_id_hint = 0u;
    StrView name_hint_a{};
    StrView name_hint_b{};
    i32 fallback_hp = 240;
    i32 fallback_pwr = 20;
    i32 fallback_def = 10;
    i32 fallback_agl = 12;
};

// Authentic retail scripted encounter routing table (s_BattleEncounters[0..55] home areas & enemy_group slots).
constexpr std::array<RetailEncounterRoute, 56u> kRetailScriptedEncounters{{
    {},                                                       // 0: random encounter
    {24u, 4u, 0u, "Gary", "Mogu", 220, 14, 6, 10},            // 1: Gary & Mogu (Dauna Mine)
    {23u, 7u, 0u, "Nue", "", 400, 24, 12, 14},                // 2: Nue (Mt. Glaus)
    {22u, 7u, 0u, "Nue", "", 360, 22, 10, 14},                // 3: Nue (Cave)
    {24u, 7u, 0u, "Miner", "Engineer", 120, 12, 6, 8},        // 4: Miner & Engineer
    {24u, 6u, 0u, "Engineer", "Foreman", 150, 14, 7, 9},      // 5: Engineer & Foreman
    {24u, 5u, 0u, "Miner", "Foreman", 150, 14, 7, 9},         // 6: Miner & Foreman
    {2u, 7u, 0u, "Worker", "Operator", 260, 20, 10, 11},      // 7: Worker & Operator
    {26u, 7u, 0u, "Torast", "", 320, 24, 12, 12},             // 8: Torast
    {26u, 6u, 0u, "Kassen", "", 320, 24, 12, 12},             // 9: Kassen
    {26u, 5u, 0u, "Galtel", "", 320, 24, 12, 12},             // 10: Galtel
    {26u, 4u, 0u, "Doksen", "", 320, 24, 12, 12},             // 11: Doksen
    {27u, 7u, 0u, "Amalgam", "", 600, 32, 16, 15},            // 12: Amalgam
    {11u, 7u, 0u, "Balio", "Sunder", 900, 42, 22, 20},        // 13: Balio & Sunder (Capture)
    {26u, 7u, 0u, "Rocky", "", 280, 22, 12, 11},              // 14: Rocky
    {27u, 6u, 0u, "Pooch", "", 280, 22, 12, 11},              // 15: Pooch
    {99u, 7u, 0u, "Balio", "Sunder", 900, 42, 22, 20},        // 16: Balio & Sunder (Rescue)
    {52u, 7u, 0u, "Mutant", "", 950, 38, 18, 16},             // 17: Mutant
    {79u, 7u, 0u, "Claw", "", 500, 30, 14, 16},               // 18: Contest Claw
    {79u, 6u, 0u, "Cawer", "", 500, 30, 14, 16},              // 19: Contest Cawer
    {79u, 5u, 0u, "Patrio", "", 550, 34, 16, 16},             // 20: Contest Patrio
    {81u, 7u, 0u, "Emitai", "", 720, 36, 18, 18},             // 21: Contest Emitai
    {80u, 7u, 0u, "Garr", "", 1200, 44, 24, 18},              // 22: Contest Garr
    {67u, 7u, 0u, "Bully", "", 420, 28, 14, 15},              // 23: Bully
    {67u, 6u, 0u, "Stallion", "", 2400, 56, 26, 22},          // 24: Stallion
    {92u, 7u, 0u, "Beyd", "", 450, 28, 14, 16},               // 25: Beyd Training 1
    {92u, 7u, 0u, "Beyd", "", 550, 32, 16, 18},               // 26: Beyd Training 2
    {92u, 6u, 0u, "Zig", "", 700, 38, 18, 20},                // 27: Beyd / Zig Duel
    {77u, 7u, 0u, "Gazer", "", 1400, 48, 24, 20},             // 28: Gazer (Lighthouse)
    {106u, 7u, 0u, "Dolphin", "", 1800, 52, 26, 22},          // 29: Dolphin (Tidal Caves)
    {103u, 7u, 0u, "Gisshan", "", 1600, 48, 24, 20},          // 30: Gisshan (Mt. Zublo)
    {85u, 7u, 0u, "Garr", "", 2000, 58, 28, 22},              // 31: Garr (Angel Tower)
    {108u, 7u, 0u, "Dragon", "Zombie", 2600, 66, 30, 22},     // 32: Dragon Zombie
    {35u, 7u, 0u, "Guardian", "Weretigr", 3200, 76, 34, 32},  // 33: Guardian / Weretiger
    {43u, 7u, 0u, "Mikba", "", 4000, 86, 38, 34},             // 34: Mikba
    {120u, 7u, 0u, "Gaist", "", 4200, 88, 40, 34},            // 35: Gaist
    {75u, 7u, 0u, "Angler", "", 4500, 90, 42, 32},            // 36: Angler (Steel Beach)
    {144u, 7u, 0u, "Elder", "", 6000, 96, 44, 34},            // 37: Elder (Dragnier)
    {134u, 7u, 0u, "Ammonite", "", 5400, 92, 44, 32},         // 38: Ammonite (Black Ship)
    {158u, 7u, 0u, "Sample", "", 4000, 84, 38, 32},           // 39: Sample 1
    {159u, 7u, 0u, "Sample", "Slug", 4200, 86, 38, 32},       // 40: Sample 2 (or Huge Slug alias)
    {160u, 7u, 0u, "Sample", "", 4400, 88, 40, 32},           // 41: Sample 3
    {161u, 7u, 0u, "Sample", "", 4600, 90, 42, 32},           // 42: Sample 4
    {162u, 7u, 0u, "Sample", "", 4800, 92, 42, 34},           // 43: Sample 5
    {162u, 6u, 0u, "Sample", "", 5000, 94, 44, 34},           // 44: Sample 6
    {163u, 7u, 0u, "Sample", "", 5200, 96, 44, 34},           // 45: Sample 7
    {164u, 7u, 0u, "Sample", "", 5400, 98, 46, 36},           // 46: Sample 8
    {165u, 7u, 0u, "Sample", "", 5600, 100, 46, 36},          // 47: Sample 9
    {166u, 7u, 0u, "Sample", "", 5800, 102, 48, 36},          // 48: Sample 10
    {196u, 7u, 0u, "Manmo", "", 6400, 106, 48, 34},           // 49: Manmo (Desert)
    {197u, 7u, 0u, "Chimera", "Archmage", 7200, 112, 50, 38}, // 50: Chimera / Archmage
    {172u, 7u, 0u, "Arwan", "Chimera", 7600, 116, 52, 40},    // 51: Arwan
    {172u, 7u, 425u, "Dragon", "Teepo", 9500, 126, 58, 44},   // 52: Dragon Lord / Teepo
    {119u, 7u, 0u, "Slug", "", 5200, 92, 42, 30},             // 53: Huge Slug (Hidden Factory)
    {44u, 6u, 425u, "Shroom", "Dragon", 6800, 108, 48, 38},   // 54: Shroom / Dragon Lord alias
    {198u, 7u, 181u, "Myria", "", 20000, 148, 68, 46},        // 55: Myria (Myria Station)
}};

[[nodiscard]] char AsciiLower(char ch) noexcept {
    return (ch >= 'A' && ch <= 'Z') ? static_cast<char>(ch - 'A' + 'a') : ch;
}

[[nodiscard]] bool NameMatchesHint(StrView candidate, StrView hint) noexcept {
    if (candidate.empty() || hint.empty()) return false;
    const usize cmp_len = std::min({candidate.size(), hint.size(), kRetailEnemyNameCap});
    if (cmp_len >= 3u) {
        bool prefix_eq = true;
        for (usize i = 0u; i < cmp_len; ++i) {
            if (AsciiLower(candidate[i]) != AsciiLower(hint[i])) {
                prefix_eq = false;
                break;
            }
        }
        if (prefix_eq && (candidate.size() == hint.size() || candidate.size() >= cmp_len || hint.size() >= cmp_len)) {
            return true;
        }
    }
    if (hint.size() >= 3u && candidate.size() >= hint.size()) {
        for (usize pos = 0u; pos + hint.size() <= candidate.size(); ++pos) {
            bool sub_eq = true;
            for (usize j = 0u; j < hint.size(); ++j) {
                if (AsciiLower(candidate[pos + j]) != AsciiLower(hint[j])) {
                    sub_eq = false;
                    break;
                }
            }
            if (sub_eq) return true;
        }
    }
    return false;
}

[[nodiscard]] StrView LeadingWord(StrView text) noexcept {
    while (!text.empty() && text.front() == ' ') text.remove_prefix(1u);
    const usize sp = text.find(' ');
    return sp == StrView::npos ? text : text.substr(0u, sp);
}

[[nodiscard]] bool HasValidEnemyArt(const GameContent* content, u32 sprite_id) noexcept {
    if (content == nullptr) return false;
    if (sprite_id < content->enemy_animations.size() && !content->enemy_animations[sprite_id].idle.frames.empty()) {
        const auto& f = content->enemy_animations[sprite_id].idle.frames.front();
        if (f.width > 0u && f.height > 0u) return true;
    }
    if (sprite_id < content->enemies.size()) {
        const auto& img = content->enemies[sprite_id];
        if (img.width > 0u && img.height > 0u) return true;
    }
    return false;
}

[[nodiscard]] u32 FindFirstValidEnemySpriteId(const GameContent* content) noexcept {
    if (content == nullptr) return 0u;
    for (usize i = 0u; i < content->enemy_animations.size(); ++i) {
        if (!content->enemy_animations[i].idle.frames.empty()) {
            const auto& f = content->enemy_animations[i].idle.frames.front();
            if (f.width > 0u && f.height > 0u) return static_cast<u32>(i);
        }
    }
    for (usize i = 0u; i < content->enemies.size(); ++i) {
        if (content->enemies[i].width > 0u && content->enemies[i].height > 0u) return static_cast<u32>(i);
    }
    return 0u;
}

void EnsureValidEnemySprite(Enemy& foe, const GameContent* content) noexcept {
    if (foe.sprite_id == 0u && foe.id != 0u) foe.sprite_id = foe.id;
    if (content == nullptr) return;
    if (HasValidEnemyArt(content, foe.sprite_id)) return;
    if (foe.id != 0u && HasValidEnemyArt(content, foe.id)) {
        foe.sprite_id = foe.id;
        return;
    }
    const StrView lead = LeadingWord(foe.name);
    for (const auto& cat : content->enemy_catalog) {
        if (cat.hp <= 0) continue;
        if ((NameMatchesHint(cat.name, foe.name) || NameMatchesHint(cat.name, lead)) &&
            HasValidEnemyArt(content, cat.sprite_id)) {
            foe.sprite_id = cat.sprite_id;
            return;
        }
    }
    if (const u32 fallback_sid = FindFirstValidEnemySpriteId(content); fallback_sid != 0u) {
        foe.sprite_id = fallback_sid;
    }
}

[[nodiscard]] const Enemy* MatchCatalogEnemy(const GameContent* content, u32 encounter_id, u16 id_hint, StrView hint_a,
                                             StrView hint_b) noexcept {
    if (content == nullptr) return nullptr;
    if (id_hint != 0u) {
        const Enemy* event_match = nullptr;
        for (const auto& e : content->enemy_catalog) {
            if (e.id != id_hint || e.hp <= 0) continue;
            if (e.hp < kInvulnerableEventActorHp) return &e;
            if (event_match == nullptr) event_match = &e;
        }
        if (event_match != nullptr) return event_match;
    }
    const auto find_by_hint = [&](StrView hint, bool boss_only, bool allow_event_actors) -> const Enemy* {
        if (hint.empty()) return nullptr;
        const StrView lead = LeadingWord(hint);
        const Enemy* art_fallback = nullptr;
        for (const auto& e : content->enemy_catalog) {
            if (e.hp <= 0) continue;
            if (!allow_event_actors && e.hp >= kInvulnerableEventActorHp) continue;
            if (boss_only && !e.boss) continue;
            if (NameMatchesHint(e.name, hint) || NameMatchesHint(e.name, lead)) {
                if (HasValidEnemyArt(content, e.sprite_id)) return &e;
                if (art_fallback == nullptr) art_fallback = &e;
            }
        }
        return art_fallback;
    };
    if (const Enemy* hit = find_by_hint(hint_a, true, false); hit != nullptr) return hit;
    if (const Enemy* hit = find_by_hint(hint_b, true, false); hit != nullptr) return hit;
    if (const Enemy* hit = find_by_hint(hint_a, false, false); hit != nullptr) return hit;
    if (const Enemy* hit = find_by_hint(hint_b, false, false); hit != nullptr) return hit;
    if (const Enemy* hit = find_by_hint(hint_a, false, true); hit != nullptr) return hit;
    if (const Enemy* hit = find_by_hint(hint_b, false, true); hit != nullptr) return hit;
    // Only fall back to special_id when no name hints exist; retail special_id is an AI handler index, not encounter
    // ID.
    if (encounter_id != 0u && hint_a.empty() && hint_b.empty()) {
        for (const auto& e : content->enemy_catalog) {
            if (e.special_id == encounter_id && e.boss && e.hp > 0 && e.hp < kInvulnerableEventActorHp) return &e;
        }
    }
    return nullptr;
}

void ScaleEventActorHp(std::vector<Enemy>& foes, usize start_idx, i32 fallback_hp) noexcept {
    if (start_idx >= foes.size()) return;
    const i32 count = static_cast<i32>(foes.size() - start_idx);
    const i32 per_foe_hp = std::max(1, fallback_hp / std::max(1, count));
    for (usize i = start_idx; i < foes.size(); ++i) {
        if (foes[i].hp >= kInvulnerableEventActorHp) {
            foes[i].hp = per_foe_hp;
        }
    }
}

[[nodiscard]] bool TryExtractFormationFromArea(const FieldMap* area, u8 expected_group, u16 id_hint, StrView hint_a,
                                               StrView hint_b, i32 fallback_hp, bool allow_single_fallback,
                                               std::vector<Enemy>& foes) {
    if (area == nullptr || area->units.empty()) return false;
    const auto append_formation = [&](const std::vector<u32>& form) -> bool {
        const usize start_sz = foes.size();
        // First collect standard targetable foes (excludes invulnerable hostage actors like Nina alongside
        // Balio/Sunder).
        for (const u32 unit_idx : form) {
            if (unit_idx >= area->units.size()) continue;
            const Enemy& unit = area->units[unit_idx];
            if (unit.hp <= 0 || unit.hp >= kInvulnerableEventActorHp) continue;
            foes.push_back(unit);
        }
        if (foes.size() > start_sz) return true;
        // Pure scripted-event formations (e.g. Dauna Mine Gary & Mogu / Mine Crew, Contest Garr) use retail hp=65535;
        // keep their authentic disc identities and sprites with playable HP scaled from the encounter route.
        for (const u32 unit_idx : form) {
            if (unit_idx >= area->units.size()) continue;
            const Enemy& unit = area->units[unit_idx];
            if (unit.hp <= 0) continue;
            foes.push_back(unit);
        }
        if (foes.size() > start_sz) {
            ScaleEventActorHp(foes, start_sz, fallback_hp);
            return true;
        }
        return false;
    };

    if (!area->scripted_formations.empty()) {
        // 1. Exact retail enemy_group slot match (4..7).
        for (usize i = 0u; i < area->scripted_slots.size() && i < area->scripted_formations.size(); ++i) {
            if (area->scripted_slots[i] == expected_group && append_formation(area->scripted_formations[i])) {
                return true;
            }
        }
        // 2. Match formation containing enemy matching id_hint or name hints.
        for (const auto& form : area->scripted_formations) {
            bool matched = false;
            for (const u32 unit_idx : form) {
                if (unit_idx >= area->units.size()) continue;
                const Enemy& u = area->units[unit_idx];
                if (u.hp <= 0) continue;
                if ((id_hint != 0u && u.id == id_hint) || NameMatchesHint(u.name, hint_a) ||
                    NameMatchesHint(u.name, hint_b)) {
                    matched = true;
                    break;
                }
            }
            if (matched && append_formation(form)) return true;
        }
        // 3. When this is the encounter's verified home area and only one scripted formation exists, use it.
        if (allow_single_fallback && area->scripted_formations.size() == 1u &&
            append_formation(area->scripted_formations.front())) {
            return true;
        }
    }

    // 4. Direct unit scan on the verified home area (e.g. Dragon Lord id=425 or boss unit not in rate-0 group).
    if (allow_single_fallback) {
        const usize start_sz = foes.size();
        for (const auto& u : area->units) {
            if (u.hp <= 0 || u.hp >= kInvulnerableEventActorHp) continue;
            if ((id_hint != 0u && u.id == id_hint) || NameMatchesHint(u.name, hint_a) ||
                NameMatchesHint(u.name, hint_b)) {
                foes.push_back(u);
            }
        }
        if (foes.size() > start_sz) return true;
        for (const auto& u : area->units) {
            if (u.hp <= 0) continue;
            if ((id_hint != 0u && u.id == id_hint) || NameMatchesHint(u.name, hint_a) ||
                NameMatchesHint(u.name, hint_b)) {
                foes.push_back(u);
            }
        }
        if (foes.size() > start_sz) {
            ScaleEventActorHp(foes, start_sz, fallback_hp);
            return true;
        }
    }
    return false;
}

[[nodiscard]] Enemy MakeScaledHeadlessBoss(u32 encounter_id, StrView name, const RetailEncounterRoute& route,
                                           const GameContent* content) {
    Enemy boss{};
    boss.id = route.enemy_id_hint != 0u ? u32{route.enemy_id_hint} : std::max<u32>(1u, encounter_id);
    boss.sprite_id = boss.id;
    boss.name = name.empty() ? Str{"Guardian"} : Str{name};
    boss.hp = route.fallback_hp;
    boss.pwr = route.fallback_pwr;
    boss.def = route.fallback_def;
    boss.agl = route.fallback_agl;
    boss.boss = true;
    boss.special_id = encounter_id;
    EnsureValidEnemySprite(boss, content);
    return boss;
}

[[nodiscard]] StrView ChapterStoryFallbackLine(u32 scenario_id, u8 step, u32 area_id) noexcept {
    using story::Chapter;
    switch (static_cast<Chapter>(scenario_id)) {
    case Chapter::DaunaMine:
        if (step <= 1u) return "The chrysm crystal fractures! A golden whelp awakens inside the mine!";
        if (step == 2u) return "Mine workers block the tunnels ahead. Press forward to escape Dauna Mine!";
        if (step == 3u) return "The ore train thunders down the track toward Cedar Woods...";
        return "The chrysm veins hum deep beneath Dauna Mine.";
    case Chapter::CedarWoods:
        if (step <= 1u) return "Rei and Teepo found you in Cedar Woods and brought you back to their cabin.";
        if (step == 2u) return "Bunyan asks for help dealing with the monster prowling Mt. Glaus.";
        if (step == 3u) return "The Nue retreats deeper into its cave. Follow its trail!";
        return "Trouble brews at McNeil Manor as night falls over Cedar Woods.";
    case Chapter::McNeilManor:
        if (step <= 1u) return "Slip past the manor guards and confront Lord McNeil inside.";
        if (step == 2u) return "Balio and Sunder ambush the cabin! Protect the others!";
        return "Separated from Rei and Teepo, press onward toward Wyndia.";
    case Chapter::Wyndia:
        if (step <= 1u) return "Escape the royal guards and find a way out of Wyndia Castle.";
        if (step == 2u) return "Cross the catacombs beneath Wyndia to reach Mt. Boumore.";
        return "Nina joins the journey beyond the walls of Wyndia.";
    case Chapter::MomoTower:
        if (step <= 1u) return "Momo's chrysm research tower hums with strange machinery.";
        if (step == 2u) return "Clear the Mutant lurking in the Dump to help the Plant recover.";
        return "A tiny sprout awakens at the Plant, and Peco joins the party!";
    case Chapter::Contest:
        if (step <= 1u) return "Step into the Contest of Champions arena in Genmel!";
        if (step == 2u) return "Garr awaits in the final round of the tournament.";
        return "Garr agrees to guide Ryu toward the truth of the Brood.";
    case Chapter::Rhapala:
        if (step <= 1u) return "Help Beyd find his courage along the Rhapala docks.";
        if (step == 2u) return "Relight the Lighthouse chrysm beacon above Rhapala Bay.";
        return "The trail leads across Mt. Zublo toward Urkan Tapa.";
    case Chapter::AngelTower:
        if (step <= 1u) return "The ancient doors of Angel Tower await beyond Urkan Tapa.";
        if (step == 2u) return "Garr reveals the truth of the Brood inside the summit chamber.";
        return "Light floods the summit of Angel Tower as the years slip away...";
    case Chapter::AdultTimeskip:
        if (step <= 1u) return "Years later, Garr returns to Dauna Mine seeking Ryu.";
        if (step == 2u) return "Rei stands against Mikba's syndicate along Ogre Road.";
        return "The reunited party sets out to uncover the fate of the world.";
    case Chapter::HiddenFactory:
        if (step <= 1u) return "Ancient machines still churn inside the Hidden Factory.";
        return "Commune with Yggdrasil to learn the way across the outer sea.";
    case Chapter::SeaAndGuild:
        if (step <= 1u) return "Recover the ship parts scattered across the Steel Grave.";
        if (step == 2u) return "Deis waits in her sealed chamber with answers about Myria.";
        return "With the Black Ship parts ready, report back to the Machine Guild dock.";
    case Chapter::ShisuVoyage:
        if (step <= 1u) return "Gather the ingredients and prepare Shisu for the Mayor of Parch.";
        return "Set sail aboard Zig's boat toward the outer sea!";
    case Chapter::BlackShip:
        if (step <= 1u) return "Synchronize the Black Ship engine boost to cross the outer sea.";
        return "The colossal Ammonite rises from the depths against the hull!";
    case Chapter::Dragnier:
        if (step <= 1u) return "Beyond the Container Yard lies Dragnier, last refuge of the Brood.";
        return "Face the Elder's trial to learn the path across the Desert of Death.";
    case Chapter::DesertCaerXhan:
        if (step <= 1u) return "Follow the North Star across the Desert of Death toward Caer Xhan.";
        if (step == 2u) return "Ride the Caer Xhan lift to the teleporter bound for Myria Station.";
        return "Ancient guardians block the threshold of Myria Station.";
    case Chapter::MyriaStation:
        if (step == 3u)
            return "Myria offers eternal peace within Eden if you cast away your power. What is your answer?";
        if (step == 4u) return "Myria Station is collapsing! Escape back to the surface!";
        return "The cold halls of Myria Station stretch toward the central sanctum.";
    case Chapter::EndingCredits:
        return "The journey across the world reaches its conclusion.";
    case Chapter::PostGameRematch:
    case Chapter::NewGamePlus:
        return "Your cleared record opens the path for a new journey.";
    case Chapter::TitleAttract:
    case Chapter::None:
        break;
    }
    if (area_id == story::Id(story::Area::DaunaMineWhelp)) {
        return "The chrysm crystal fractures! A golden whelp awakens inside Dauna Mine!";
    }
    return "The air grows quiet as the next chapter begins.";
}

[[nodiscard]] StrView ResolveScenarioMessage(const FieldMap* current_area, u32 current_area_index,
                                             bof3::core::AreaCache& area_cache, const GameContent* content,
                                             u32 scenario_id, u8 step, u32 action_area_id, u32 msg_idx) {
    const auto lookup_in_area = [&](const FieldMap* map) -> StrView {
        if (map == nullptr || map->messages.empty()) return {};
        if (msg_idx < map->messages.size() && !map->messages[msg_idx].empty()) {
            return map->messages[msg_idx];
        }
        if (msg_idx > 0u && (msg_idx - 1u) < map->messages.size() && !map->messages[msg_idx - 1u].empty()) {
            return map->messages[msg_idx - 1u];
        }
        return {};
    };

    if (current_area != nullptr && (action_area_id == 0u || action_area_id == current_area_index)) {
        if (const StrView msg = lookup_in_area(current_area); !msg.empty()) return msg;
    }
    if (content != nullptr && action_area_id != 0u && action_area_id != current_area_index &&
        action_area_id < content->AreaCount()) {
        if (const FieldMap* target = area_cache.GetOrLoad(*content, action_area_id); target != nullptr) {
            if (const StrView msg = lookup_in_area(target); !msg.empty()) return msg;
        }
    }
    if (const StrView msg = lookup_in_area(current_area); !msg.empty()) return msg;
    return ChapterStoryFallbackLine(scenario_id, step, action_area_id != 0u ? action_area_id : current_area_index);
}

struct CompanionJoinSpec {
    u32 char_id = 0u;
    StrView name{};
    StrView slug{};
    i64 level = 1;
    usize max_active_party = 0u;
};

[[nodiscard]] bool TryPromoteReserveMember(party::PartyRoster& roster, u32 char_id, usize max_active_party) {
    for (usize i = 0u; i < roster.reserve_members.size(); ++i) {
        const CharacterId cid = roster.reserve_members[i];
        const auto* ch = roster.Find(cid);
        if (ch == nullptr || ch->identity.character_id != char_id) continue;
        if (max_active_party == 0u || roster.ActiveCount() < max_active_party) {
            roster.reserve_members.erase(roster.reserve_members.begin() + static_cast<::core::isize>(i));
            roster.active_members.push_back(cid);
        }
        return true;
    }
    return false;
}

void SidelineFollowersToReserve(party::PartyRoster& roster) {
    if (roster.active_members.size() <= 1u) return;
    while (roster.active_members.size() > 1u) {
        const CharacterId moved = roster.active_members.back();
        roster.active_members.pop_back();
        roster.reserve_members.push_back(moved);
    }
    roster.leader = roster.active_members.front();
}

void AppendPartyMemberCharacter(party::PartyRoster& roster, const bof3::core::CatalogView& catalog,
                                const CompanionJoinSpec& spec) {
    for (const CharacterId cid : roster.active_members) {
        if (const auto* ch = roster.Find(cid); ch != nullptr && ch->identity.character_id == spec.char_id) return;
    }
    if (TryPromoteReserveMember(roster, spec.char_id, spec.max_active_party)) return;
    party::Character ch{};
    ch.identity.character_id = spec.char_id;
    ch.identity.joined = true;
    ch.identity.name.fill('\0');
    const usize n = std::min<usize>(spec.name.size(), CharacterIdentity::kNameCapacity - 1u);
    std::memcpy(ch.identity.name.data(), spec.name.data(), n);
    ch.combatant.slot = static_cast<u32>(roster.ActiveCount());
    ch.combatant.is_ally = true;
    constexpr i64 kDefaultMemberHp = 45;
    constexpr i64 kDefaultMemberAp = 12;
    constexpr i64 kDefaultMemberPwr = 12;
    constexpr i64 kDefaultMemberDef = 9;
    constexpr i64 kDefaultMemberAgl = 10;
    constexpr i64 kDefaultMemberInt = 9;
    constexpr f64 kDefaultMemberAccuracy = 100.0;

    const auto step = party::GrowthService::QueryStep(catalog, spec.slug, std::max<i64>(1, spec.level));
    ch.base.max_hp = step.hp > 0 ? step.hp : kDefaultMemberHp;
    ch.base.max_ap = step.ap > 0 ? step.ap : kDefaultMemberAp;
    ch.base.power = step.power > 0 ? step.power : kDefaultMemberPwr;
    ch.base.defense = step.defense > 0 ? step.defense : kDefaultMemberDef;
    ch.base.agility = step.agility > 0 ? step.agility : kDefaultMemberAgl;
    ch.base.intelligence = step.intelligence > 0 ? step.intelligence : kDefaultMemberInt;
    ch.base.level = std::max<i64>(1, spec.level);
    ch.base.accuracy = kDefaultMemberAccuracy;

    ch.stats.max_hp = ch.base.max_hp;
    ch.stats.max_ap = ch.base.max_ap;
    ch.stats.power = ch.base.power;
    ch.stats.defense = ch.base.defense;
    ch.stats.agility = ch.base.agility;
    ch.stats.intelligence = ch.base.intelligence;
    ch.stats.level = ch.base.level;
    ch.stats.accuracy = kDefaultMemberAccuracy;
    ch.vitals = party::Vitals{.hp = ch.stats.max_hp, .ap = ch.stats.max_ap};
    ch.progression.level = ch.base.level;
    ch.condition.joined = true;
    ch.dirty_stats = false;

    const CharacterId cid = roster.CreateCharacter(std::move(ch));
    const bool join_active = (spec.max_active_party == 0u) || (roster.ActiveCount() < spec.max_active_party);
    (void)roster.AddMember(cid, join_active);
}

[[nodiscard]] u64 ResolveScoreTrackId(const GameContent* content, u32 score_idx) noexcept {
    if (content != nullptr && score_idx < content->score_media_ids.size()) {
        return content->score_media_ids[score_idx];
    }
    return score_idx;
}

void PlayAudioScoreTrack(const sdk::HostServiceTable* services, const GameContent* content, u32 score_idx, bool loop,
                         u64& active_track) noexcept {
    if (!sdk::SupportsAudio(services) || services->audio->play_music == nullptr) return;
    if (const u64 tid = ResolveScoreTrackId(content, score_idx); tid != 0u) {
        (void)services->audio->play_music(services->host, tid, 1.0f, loop);
        active_track = tid;
    }
}

void ConfigureAreaCameraZones(field::FieldCamera& camera, const story::AreaProgram& area_prog, const FieldMap* area,
                              u32 area_id) {
    const auto custom_zones = story::AreaCameraZones(area_id);
    const bool has_default_rail = story::HasAreaFeature(area_prog.features, story::AreaFeatureFlags::HasCameraRails);
    if (custom_zones.empty() && !has_default_rail) return;

    std::vector<field::CameraZone> zones{};
    if (!custom_zones.empty()) {
        zones.reserve(custom_zones.size() + 1u);
        for (const auto& z : custom_zones) {
            zones.push_back(field::CameraZone{
                .min_xz = Vec2{static_cast<f32>(z.min_x), static_cast<f32>(z.min_y)},
                .max_xz = Vec2{static_cast<f32>(z.max_x), static_cast<f32>(z.max_y)},
                .target_pitch = z.target_pitch,
                .target_yaw = z.target_yaw,
                .target_distance = z.target_distance,
                .lock_orbit = z.lock_orbit,
            });
        }
    } else if (area != nullptr && area->music_zones.size() > 1u) {
        zones.reserve(area->music_zones.size() + 1u);
        const bool interior = story::HasAreaFeature(area_prog.features, story::AreaFeatureFlags::Interior);
        const auto& rail = area_prog.default_rail;
        for (usize i = 0u; i < area->music_zones.size(); ++i) {
            const auto& mz = area->music_zones[i];
            if (mz.end.x <= mz.start.x || mz.end.y <= mz.start.y) continue;
            const i16 pitch_delta = static_cast<i16>((i & 1u) == 0u ? 0 : (interior ? 16 : -16));
            zones.push_back(field::CameraZone{
                .min_xz = mz.start,
                .max_xz = mz.end,
                .target_pitch = static_cast<i16>(rail.target_pitch + pitch_delta),
                .target_yaw = rail.target_yaw,
            });
        }
    }

    if (has_default_rail) {
        const auto& rail = area_prog.default_rail;
        const bool global = rail.max_x == 0 && rail.max_y == 0;
        const f32 edge = std::numeric_limits<f32>::max();
        zones.push_back(field::CameraZone{
            .min_xz = global ? Vec2{-edge} : Vec2{static_cast<f32>(rail.min_x), static_cast<f32>(rail.min_y)},
            .max_xz = global ? Vec2{edge} : Vec2{static_cast<f32>(rail.max_x), static_cast<f32>(rail.max_y)},
            .target_pitch = rail.target_pitch,
            .target_yaw = rail.target_yaw,
        });
    }
    if (!zones.empty()) camera.SetZones(std::move(zones));
}

} // namespace

[[nodiscard]] std::vector<Enemy>
ResolveScenarioEncounterFoes(const FieldMap* current_area, u32 current_area_index, bof3::core::AreaCache& area_cache,
                             const GameContent* content,
                             const story::ProgramRegistry<story::boss::BossEncounter>& bosses,
                             const bof3::core::CatalogView& catalog, u32 encounter_id) {
    std::vector<Enemy> foes{};
    const bool has_route = encounter_id > 0u && encounter_id < kRetailScriptedEncounters.size();
    const RetailEncounterRoute route = has_route ? kRetailScriptedEncounters[encounter_id] : RetailEncounterRoute{};

    // 1. Primary authentic path: resolve the exact scripted formation from the encounter's retail home area.
    if (has_route && route.home_area_id != kNoHomeArea) {
        const FieldMap* home_area = nullptr;
        if (current_area != nullptr && current_area_index == route.home_area_id) {
            home_area = current_area;
        } else if (content != nullptr && route.home_area_id < content->AreaCount()) {
            home_area = area_cache.GetOrLoad(*content, route.home_area_id);
        }
        if (home_area != nullptr) {
            (void)TryExtractFormationFromArea(home_area, route.enemy_group, route.enemy_id_hint, route.name_hint_a,
                                              route.name_hint_b, route.fallback_hp, true, foes);
        }
    } else if (encounter_id > 0u && current_area != nullptr) {
        // Custom/modded encounter IDs outside 1..55 check the active area's scripted slot table directly.
        (void)TryExtractFormationFromArea(current_area, static_cast<u8>(encounter_id & kByteMask), 0u, {}, {},
                                          route.fallback_hp, false, foes);
    }

    // 2. Imported disc enemy catalog resolution (for exact enemy IDs, <=8-char PS1 names, and boss part names).
    if (foes.empty() && content != nullptr) {
        if (has_route) {
            if (!route.name_hint_a.empty() && !route.name_hint_b.empty() && route.enemy_id_hint == 0u) {
                const Enemy* a = MatchCatalogEnemy(content, 0u, 0u, route.name_hint_a, {});
                const Enemy* b = MatchCatalogEnemy(content, 0u, 0u, route.name_hint_b, {});
                if (a != nullptr) foes.push_back(*a);
                if (b != nullptr && (a == nullptr || b->id != a->id)) foes.push_back(*b);
            }
            if (foes.empty()) {
                if (const Enemy* hit = MatchCatalogEnemy(content, encounter_id, route.enemy_id_hint, route.name_hint_a,
                                                         route.name_hint_b);
                    hit != nullptr) {
                    foes.push_back(*hit);
                }
            }
        }
        if (foes.empty()) {
            if (const auto* bprog = bosses.Find(encounter_id); bprog != nullptr && bprog->part_count > 0u) {
                const usize parts = std::min<usize>(bprog->part_count, story::boss::kMaxBossParts);
                for (usize i = 0u; i < parts; ++i) {
                    if (bprog->parts[i].overlay_layer || !bprog->parts[i].targetable) continue;
                    if (const Enemy* hit = MatchCatalogEnemy(content, encounter_id, route.enemy_id_hint,
                                                             bprog->parts[i].name, bprog->display_name);
                        hit != nullptr) {
                        const bool dup = std::ranges::any_of(foes, [&](const Enemy& f) { return f.id == hit->id; });
                        if (!dup) foes.push_back(*hit);
                    }
                }
            }
        }
    }

    // 3. Prototype catalog lookup (for modded/data-driven enemies when full GameContent is not mounted).
    if (foes.empty() && catalog.HasCatalog() && route.enemy_id_hint != 0u) {
        if (auto resolved = catalog.ResolveEnemy(route.enemy_id_hint); resolved.has_value()) {
            foes.push_back(std::move(*resolved));
        }
    }

    // 4. Headless / no-disc fallback: build scaled targetable boss parts (never visual overlay layers, never HP-90).
    if (foes.empty()) {
        if (const auto* bprog = bosses.Find(encounter_id); bprog != nullptr && bprog->part_count > 0u) {
            const usize parts = std::min<usize>(bprog->part_count, story::boss::kMaxBossParts);
            for (usize i = 0u; i < parts; ++i) {
                if (bprog->parts[i].overlay_layer || !bprog->parts[i].targetable) continue;
                const StrView pname =
                    bprog->parts[i].name.empty() ? bprog->display_name : StrView{bprog->parts[i].name};
                foes.push_back(MakeScaledHeadlessBoss(encounter_id, pname, route, content));
            }
            if (foes.empty()) {
                foes.push_back(MakeScaledHeadlessBoss(encounter_id, bprog->display_name, route, content));
            }
        } else if (has_route) {
            foes.push_back(MakeScaledHeadlessBoss(encounter_id, route.name_hint_a, route, content));
            if (!route.name_hint_b.empty()) {
                foes.push_back(MakeScaledHeadlessBoss(encounter_id, route.name_hint_b, route, content));
            }
        } else if (current_area != nullptr && !current_area->units.empty()) {
            foes.push_back(current_area->units.front());
        } else {
            foes.push_back(MakeScaledHeadlessBoss(encounter_id, "Guardian", route, content));
        }
    }

    // Overlay data mods, scale invulnerable retail event-actor HP (65535) to playable HP, and guarantee valid sprites.
    const bool is_registered_boss = encounter_id != 0u && bosses.Find(encounter_id) != nullptr;
    for (Enemy& foe : foes) {
        if (catalog.HasCatalog()) foe = catalog.OverlayEnemy(foe);
        if (is_registered_boss) {
            foe.boss = true;
            if (foe.special_id == 0u) foe.special_id = encounter_id;
        }
        EnsureValidEnemySprite(foe, content);
    }
    ScaleEventActorHp(foes, 0u, route.fallback_hp);
    return foes;
}

void SceneHost::SyncScenarioFlagsFromBank() {
    auto& dst = m_story_audio->scenario_host.flags;
    dst.clear();
    const Span<const u64> words = m_flags.Words();
    for (usize word_idx = 0u; word_idx < words.size(); ++word_idx) {
        u64 bits = words[word_idx];
        while (bits != 0u) {
            const u32 bit = static_cast<u32>(std::countr_zero(bits));
            const u32 flag_id = static_cast<u32>(word_idx * kBitsPerWord + bit);
            dst.emplace_back(flag_id, true);
            bits &= (bits - 1u);
        }
    }
}

void SceneHost::SyncScenarioHostFromShell(const FieldScene* field, u32 pressed_mask) {
    auto& st = m_scenario_state;
    st.scenario_id = static_cast<u8>(m_active_scenario_id & kByteMask);
    st.step = static_cast<u8>(m_scene_step & kByteMask);
    st.area_id = field != nullptr ? field->area_id : m_current_area_index;
    st.party_size = static_cast<u32>(m_roster.ActiveCount());
    st.pressed_mask = pressed_mask;
    st.fade_busy = m_fade.active;
    st.message_busy = field != nullptr && field->dialogue_box.Active();
    st.battle_busy = ActiveSceneKind() == SceneKind::Battle;
    st.minigame_busy = (ActiveSceneId() == kShisuSceneId);

    auto& host = m_story_audio->scenario_host;
    host.state = st;
    host.prim_emitter = &m_render_subhost->scratch.emitter;
    host.actions.clear();
    host.leader_facing = field != nullptr ? static_cast<u8>(field->controller.Leader().facing & 7u) : 0u;
    host.interact_pressed = (pressed_mask & sdk::kInputConfirm) != 0u;
    host.party_setup_failed = false;
    host.interactive_minigames = true;
    host.party_char_ids.clear();
    host.leader_char_id = 0u;
    for (usize i = 0u; i < m_roster.active_members.size(); ++i) {
        if (const auto* ch = m_roster.Find(m_roster.active_members[i]); ch != nullptr) {
            if (i == 0u) host.leader_char_id = ch->identity.character_id;
            host.party_char_ids.push_back(ch->identity.character_id);
        }
    }
    struct TrackedStoryItem {
        u16 cat;
        u16 item_id;
        ::core::StrID key;
    };
    static const auto kStoryTrackedItems = []() {
        constexpr std::array<std::pair<u16, u16>, 15u> kPairs{{
            {story::kStoryItem.cat_item, story::kStoryItem.plate},
            {story::kStoryItem.cat_item, story::kStoryItem.shaly_seed},
            {story::kStoryItem.cat_item, story::kStoryItem.vinegar},
            {story::kStoryItem.cat_item, story::kStoryItem.mackerel},
            {story::kStoryItem.cat_item, story::kStoryItem.horseradish},
            {story::kStoryItem.cat_item, story::kStoryItem.part_a},
            {story::kStoryItem.cat_item, story::kStoryItem.part_b},
            {story::kStoryItem.cat_item, story::kStoryItem.part_c},
            {story::kStoryItem.cat_item, story::kStoryItem.part_d},
            {story::kStoryItem.cat_item, story::kStoryItem.part_e},
            {story::kStoryItem.cat_item, story::kStoryItem.part_f},
            {story::kStoryItem.cat_item, story::kStoryItem.part_g},
            {story::kStoryItem.cat_item, story::kStoryItem.part_h},
            {story::kStoryItem.cat_vital, story::kStoryItem.vital_memo},
            {story::kStoryItem.cat_vital, story::kStoryItem.vital_card_key_a},
        }};
        std::array<TrackedStoryItem, kPairs.size()> out{};
        for (usize i = 0u; i < kPairs.size(); ++i) {
            out[i] = {kPairs[i].first, kPairs[i].second,
                      ::core::StrID(std::format("item.{}.{}", kPairs[i].first, kPairs[i].second))};
        }
        return out;
    }();
    host.items.clear();
    for (const auto& entry : kStoryTrackedItems) {
        const i64 qty = party::StackCount(m_inventory, entry.key);
        if (qty > 0) host.SetItemCount(entry.cat, entry.item_id, static_cast<u32>(qty));
    }
    SyncScenarioFlagsFromBank();
}

void SceneHost::ApplyStoryPartySetup(u32 preset_id) {
    EnsureDefaultParty();
    struct CompanionPreset {
        u32 char_id;
        StrView name;
        StrView slug;
    };
    constexpr std::array<CompanionPreset, kPartySpriteSlotCount> kCompanionPresets{{
        {0u, "Ryu", "ryu"},
        {2u, "Rei", "rei"},
        {1u, "Nina", "nina"},
        {4u, "Momo", "momo"},
        {5u, "Peco", "peco"},
        {6u, "Garr", "garr"},
        {3u, "Teepo", "teepo"},
    }};
    constexpr u32 kCharIdNina = 1u;
    constexpr u32 kCharIdGarr = 6u;
    const bool wyndia_unreleased_solo = (m_active_scenario_id == story::Id(story::Chapter::Wyndia) &&
                                         !m_flags.Test(story::Id(story::StoryFlag::CastleEscaped)) &&
                                         preset_id == story::Id(story::PartyPreset::RyuSolo));
    const bool solo_split = (preset_id == 0u) || (preset_id == story::Id(story::PartyPreset::WhelpSolo)) ||
                            wyndia_unreleased_solo ||
                            (preset_id == story::Id(story::PartyPreset::RyuSolo) &&
                             (m_active_scenario_id == story::Id(story::Chapter::McNeilManor) ||
                              m_active_scenario_id == story::Id(story::Chapter::AngelTower)));
    const i64 era_level = (m_active_scenario_id >= story::Id(story::Chapter::AdultTimeskip)) ? 18 : 1;
    if (solo_split) {
        SidelineFollowersToReserve(m_roster);
    } else if (preset_id == story::Id(story::PartyPreset::YoungRyuTeepoRei)) {
        AppendPartyMemberCharacter(m_roster, m_catalog_view,
                                   CompanionJoinSpec{2u, "Rei", "rei", era_level, m_enhanced.party_limit});
        AppendPartyMemberCharacter(m_roster, m_catalog_view,
                                   CompanionJoinSpec{3u, "Teepo", "teepo", era_level, m_enhanced.party_limit});
    } else if (preset_id == story::Id(story::PartyPreset::RyuNinaMomo)) {
        AppendPartyMemberCharacter(m_roster, m_catalog_view,
                                   CompanionJoinSpec{kCharIdNina, "Nina", "nina", era_level, m_enhanced.party_limit});
        AppendPartyMemberCharacter(m_roster, m_catalog_view,
                                   CompanionJoinSpec{4u, "Momo", "momo", era_level, m_enhanced.party_limit});
    } else if (preset_id == story::Id(story::PartyPreset::WithPeco)) {
        AppendPartyMemberCharacter(m_roster, m_catalog_view,
                                   CompanionJoinSpec{5u, "Peco", "peco", era_level, m_enhanced.party_limit});
    } else if (preset_id == story::Id(story::PartyPreset::WithGarr) ||
               preset_id == story::Id(story::PartyPreset::GarrFlashback)) {
        AppendPartyMemberCharacter(m_roster, m_catalog_view,
                                   CompanionJoinSpec{kCharIdGarr, "Garr", "garr", era_level, m_enhanced.party_limit});
    } else if (preset_id >= 1u && preset_id < kCompanionPresets.size()) {
        const auto& p = kCompanionPresets[preset_id];
        AppendPartyMemberCharacter(m_roster, m_catalog_view,
                                   CompanionJoinSpec{p.char_id, p.name, p.slug, era_level, m_enhanced.party_limit});
    } else if (preset_id >= kCompanionPresets.size()) {
        AppendPartyMemberCharacter(m_roster, m_catalog_view,
                                   CompanionJoinSpec{kCharIdNina, "Nina", "nina", era_level, m_enhanced.party_limit});
        AppendPartyMemberCharacter(m_roster, m_catalog_view,
                                   CompanionJoinSpec{kCharIdGarr, "Garr", "garr", era_level, m_enhanced.party_limit});
    }
    if (auto* field = std::get_if<FieldScene>(&m_scene)) {
        SyncFieldPartyForms(*field);
    }
    m_story_audio->scenario_host.party_setup_failed = (m_roster.ActiveCount() == 0u);
}

bool SceneHost::ExecuteSingleScenarioAction(const story::ScenarioAction& act, FieldScene* field) {
    switch (act.kind) {
    case story::ScenarioAction::Kind::WarpArea: {
        const u16 dst = static_cast<u16>(act.area_id);
        const Opt<Vec3> pos = (act.param_a != 0u || act.param_b != 0u)
                                  ? Opt<Vec3>{Vec3{static_cast<f32>(act.param_a), 0.0f, static_cast<f32>(act.param_b)}}
                                  : Opt<Vec3>{};
        BeginFieldWarpFade(dst, std::format("area{:03d}", dst), pos, false);
        return true;
    }
    case story::ScenarioAction::Kind::StartBattle: {
        const auto foes = ResolveScenarioEncounterFoes(m_current_area, m_current_area_index, m_area_cache, m_content,
                                                       m_story_audio->bosses, m_catalog_view, act.param_a);
        EnterBattle(static_cast<u16>(act.param_a), foes, true);
        return true;
    }
    case story::ScenarioAction::Kind::RequestMessage:
        if (field != nullptr) {
            const StrView msg =
                ResolveScenarioMessage(m_current_area, m_current_area_index, m_area_cache, m_content,
                                       m_active_scenario_id, m_scenario_state.step, act.area_id, act.param_a);
            OpenSimpleDialogue(*field, m_hero_name, msg);
        }
        return false;
    case story::ScenarioAction::Kind::RequestChoice:
        if (field != nullptr) {
            dialogue::RetailMessageRequest req{};
            req.area_index = field->area_id;
            req.message_index = act.param_a;
            req.speaker = act.param_b == 1u ? "Myria" : "";
            req.portrait_id = -1;
            req.raw_text =
                ResolveScenarioMessage(m_current_area, m_current_area_index, m_area_cache, m_content,
                                       m_active_scenario_id, m_scenario_state.step, act.area_id, act.param_a);
            if (act.param_b == 1u) {
                req.choices = {"Refuse and fight", "Accept Myria's offer"};
            } else {
                req.choices = {"Yes", "No"};
            }
            field->pending_dialogue_action = FieldDialogueAction::StoryChoice;
            field->last_dialogue_choice = -1;
            field->dialogue_box.Open(req, {.hero_name = m_hero_name, .leader_name = m_hero_name});
        }
        return false;
    case story::ScenarioAction::Kind::StartShisu:
        if (PushScene(kShisuSceneId)) return true;
        // Fallback when Shisu scene is unavailable in minimal headless harnesses: prevent progression softlock.
        m_flags.Set(story::Id(story::StoryFlag::ShisuDishServed));
        return false;
    case story::ScenarioAction::Kind::FadeOut:
    case story::ScenarioAction::Kind::FadeIn: {
        const bool out = act.kind == story::ScenarioAction::Kind::FadeOut;
        m_fade.active = true;
        m_fade.fading_out = out;
        m_fade.fade_only = true;
        m_fade.alpha = out ? 0.0f : 1.0f;
        m_game_clock.SetMode(bof3::core::TickMode::MovieOrFade60Hz);
        return false;
    }
    case story::ScenarioAction::Kind::PlayBgm:
        PlayAudioScoreTrack(m_services, m_content, act.param_a, true, m_active_music_track);
        return false;
    case story::ScenarioAction::Kind::PlaySe:
        PlaySfxCue(static_cast<u16>(act.param_a & 0xFFFFu));
        return false;
    case story::ScenarioAction::Kind::StartXa:
        if (m_content != nullptr && act.param_a < m_content->xa_media_ids.size() &&
            m_content->xa_media_ids[act.param_a] != 0u && sdk::SupportsAudio(m_services) &&
            m_services->audio->play_music != nullptr) {
            const u64 xa_id = m_content->xa_media_ids[act.param_a];
            (void)m_services->audio->play_music(m_services->host, xa_id, 1.0f, false);
            m_active_music_track = xa_id;
        } else {
            PlayAudioScoreTrack(m_services, m_content, act.param_a, false, m_active_music_track);
        }
        PlaySfxCue(static_cast<u16>(act.param_a & 0xFFFFu));
        return false;
    case story::ScenarioAction::Kind::SetFlag:
        if (act.param_b != 0u)
            m_flags.Set(act.param_a);
        else
            m_flags.Clear(act.param_a);
        return false;
    case story::ScenarioAction::Kind::SetupParty:
        ApplyStoryPartySetup(act.param_a);
        return false;
    case story::ScenarioAction::Kind::SetCellPalette:
        m_render_subhost->scratch.emitter.CellSetPalette(static_cast<u16>(act.param_a), static_cast<u16>(act.param_b),
                                                         static_cast<u16>(act.param_c));
        return false;
    case story::ScenarioAction::Kind::ShakeCamera:
        if (field != nullptr && !m_enhanced.reduced_motion) {
            const f32 amp = std::max<f32>(1.0f, static_cast<f32>(act.param_a)) * kCameraShakeOffset;
            const f32 sign = (m_tick_count & 1u) == 0u ? 1.0f : -1.0f;
            const Vec3 cur = field->controller.Camera().Target();
            field->controller.Camera().SnapCut(Vec3{cur.x + sign * amp, cur.y, cur.z - sign * amp});
        }
        return false;
    case story::ScenarioAction::Kind::AdvanceScenario:
        RunScenarioInit(act.param_a > 0u ? act.param_a : (m_active_scenario_id + 1u));
        return true;
    case story::ScenarioAction::Kind::GiveItem: {
        const auto cat = static_cast<u16>(act.param_c & 0xFFFFu);
        const auto item_id = static_cast<u16>(act.param_a & 0xFFFFu);
        const i64 count = static_cast<i64>(std::max<u32>(1u, act.param_b));
        (void)party::AddStack(m_inventory, ::core::StrID(std::format("item.{}.{}", cat, item_id)), count);
        return false;
    }
    case story::ScenarioAction::Kind::StartEffect:
        story::StartPersistentSceneEffect(m_story_audio->scenario_host.effects,
                                          static_cast<story::SceneEffectKind>(act.param_a & kByteMask),
                                          static_cast<f32>(act.param_b), static_cast<f32>(act.param_c));
        return false;
    case story::ScenarioAction::Kind::StopEffects:
        m_story_audio->scenario_host.effects.Clear();
        return false;
    default:
        return false;
    }
}

void SceneHost::ExecuteScenarioActions(FieldScene* field) {
    m_scenario_state = m_story_audio->scenario_host.state;
    m_scene_step = m_scenario_state.step;
    m_story.scene = m_scene_number;
    m_story.step = m_scene_step;
    // #4100 guard: if Wyndia Castle case 22 entry state is stuck with no active dialogue or fade, release cleanly.
    constexpr u8 kWyndiaStuckEntrySubStep = 22u;
    constexpr u8 kWyndiaReleasedSubStep = 23u;
    constexpr u8 kWyndiaReleaseScriptVar = 0x51u;
    const bool dialogue_busy = field != nullptr && field->dialogue_box.Active();
    if (m_active_scenario_id == story::Id(story::Chapter::Wyndia) &&
        m_scenario_state.sub_step == kWyndiaStuckEntrySubStep && !dialogue_busy && !m_fade.active) {
        m_scenario_state.script_vars[0] = kWyndiaReleaseScriptVar;
        m_scenario_state.sub_step = kWyndiaReleasedSubStep;
        m_scenario_state.script_active = false;
        m_story_audio->scenario_host.state = m_scenario_state;
        m_fade.active = true;
        m_fade.fading_out = false;
        m_fade.fade_only = true;
        m_fade.alpha = 1.0f;
        m_game_clock.SetMode(bof3::core::TickMode::MovieOrFade60Hz);
    }
    if (m_story_audio->scenario_host.actions.empty()) return;

    static thread_local std::vector<story::ScenarioAction> actions{};
    actions.assign(m_story_audio->scenario_host.actions.begin(), m_story_audio->scenario_host.actions.end());
    m_story_audio->scenario_host.actions.clear();
    for (const auto& act : actions) {
        if (ExecuteSingleScenarioAction(act, field)) return;
    }
}

void SceneHost::RunScenarioInit(u32 scenario_id) {
    m_active_scenario_id = scenario_id;
    m_scene_number = scenario_id;
    m_scene_step = 0u;
    m_story.scene = m_scene_number;
    m_story.step = 0u;
    m_scenario_state.scenario_id = static_cast<u8>(scenario_id & kByteMask);
    m_scenario_state.step = 0u;
    m_scenario_state.sub_step = 0u;
    if (scenario_id == story::Id(story::Chapter::EndingCredits)) {
        EnterEndingCredits(*this, m_services);
        return;
    } else if (scenario_id == story::Id(story::Chapter::NewGamePlus)) {
        m_ending_credits_active = false;
        m_flags.Set(story::Id(story::Chapter::NewGamePlus));
    }
    auto* field = std::get_if<FieldScene>(&m_scene);
    if (field != nullptr) {
        field->last_probe_tile_x = field->last_probe_tile_z = std::numeric_limits<u16>::max();
        SyncFieldPartyForms(*field);
    }
    SyncScenarioHostFromShell(field, 0u);
    if (const auto* scen = m_story_audio->scenarios.Find(scenario_id); scen != nullptr) {
        scen->Init(m_story_audio->scenario_host);
        ExecuteScenarioActions(field);
    }
}

void SceneHost::StepFieldScenarioAndArea(FieldScene& field, u32 pressed) {
    const Vec3 lp = field.controller.Leader().position;
    const auto tx = static_cast<u16>(std::max(0.0f, std::floor(lp.x)));
    const auto tz = static_cast<u16>(std::max(0.0f, std::floor(lp.z)));
    const bool first_probe = field.last_probe_tile_x == std::numeric_limits<u16>::max();
    const bool moved = tx != field.last_probe_tile_x || tz != field.last_probe_tile_z;
    field.last_probe_tile_x = tx;
    field.last_probe_tile_z = tz;
    if (const auto* scen = m_story_audio->scenarios.Find(m_active_scenario_id); scen != nullptr) {
        constexpr u8 kMyriaChoiceStep = 3u;
        constexpr u8 kMyriaChoicePendingSubStep = 2u;
        if (m_active_scenario_id == story::Id(story::Chapter::MyriaStation) &&
            m_scenario_state.step == kMyriaChoiceStep && m_scenario_state.sub_step == kMyriaChoicePendingSubStep &&
            !field.dialogue_box.Active() && field.last_dialogue_choice >= 0) {
            const auto picked =
                field.last_dialogue_choice == 0 ? story::MyriaEndingChoice::Refuse : story::MyriaEndingChoice::Accept;
            m_scenario_state.script_vars[0] = static_cast<u8>(std::to_underlying(picked));
            m_scenario_state.sub_step = 0u;
            field.last_dialogue_choice = -1;
        }
        SyncScenarioHostFromShell(&field, pressed);
        auto& host = m_story_audio->scenario_host;
        const bool interact_now = (pressed & sdk::kInputConfirm) != 0u;
        if (moved || interact_now) {
            const i32 probed = scen->Probe(host, tx, tz);
            if (probed < 0 && host.state.step == 0u) {
                if (const auto* packed = story::FindRetailPackedTriggers(m_active_scenario_id);
                    packed != nullptr && !packed->bindings.empty()) {
                    const i32 hit = host.ProbeRetailPackedTriggers(packed->bytes, packed->bindings.size(),
                                                                   story::Cell{tx, tz}, host.leader_facing);
                    if (hit >= 0 && static_cast<usize>(hit) < packed->bindings.size()) {
                        const auto& binding = packed->bindings[static_cast<usize>(hit)];
                        const bool req_ok =
                            binding.required_flag == story::StoryFlag::None || host.HasFlag(binding.required_flag);
                        const bool unless_ok =
                            binding.unless_flag == story::StoryFlag::None || !host.HasFlag(binding.unless_flag);
                        const bool interact_ok = !binding.require_interact || host.interact_pressed;
                        if (req_ok && unless_ok && interact_ok) {
                            host.EnterStep(binding.step, binding.sub_step);
                        }
                    }
                }
            }
        }
        scen->Tick(host);
        ExecuteScenarioActions(&field);
        // Step persistent scene effect state machines and emit 2D orthographic FX layer data
        // (passing nullptr avoids pushing screen-space coordinates into the 3D world mesh emitter).
        auto& fx = m_story_audio->scenario_host.effects;
        if (fx.AnyActive()) {
            story::StepPersistentSceneEffects(fx, m_scenario_state.script_vars[0], nullptr);
            for (const u32 sfx_id : fx.pending_sfx) {
                PlaySfxCue(static_cast<u8>(sfx_id & kByteMask));
            }
        }
        if (!std::holds_alternative<FieldScene>(m_scene) || field.dialogue_box.Active() || m_fade.active) return;
    }
    if (const auto* area_prog = m_story_audio->areas.Find(field.area_id); area_prog != nullptr) {
        auto& camera = field.controller.Camera();
        if (first_probe) {
            ConfigureAreaCameraZones(camera, *area_prog, m_current_area, field.area_id);
        }
        auto& actx = m_story_audio->area_ctx;
        if (actx.area_id != field.area_id || actx.triggered_events.capacity() == 0u) {
            constexpr usize kInitialTriggeredEventsReserve = 16u;
            actx.puzzle = {};
            actx.area_id = field.area_id;
            actx.triggered_events.reserve(kInitialTriggeredEventsReserve);
        }
        actx.triggered_events.clear();
        actx.actions.clear();
        actx.frame_count = static_cast<u32>(m_tick_count);
        actx.player_cell_x = static_cast<i32>(std::floor(lp.x));
        actx.player_cell_y = static_cast<i32>(std::floor(lp.z));
        actx.prim_emitter = &m_render_subhost->scratch.emitter;
        actx.puzzle.input_held = m_prev_buttons != 0u;
        actx.camera_yaw = camera.YawPsx();
        actx.camera_pitch = camera.PitchPsx();
        area_prog->Tick(actx);
        if (actx.camera_locked && (camera.YawPsx() != actx.camera_yaw || camera.PitchPsx() != actx.camera_pitch)) {
            camera.Reset(lp, actx.camera_yaw, actx.camera_pitch);
        }
    }
}

} // namespace bof3::scene
