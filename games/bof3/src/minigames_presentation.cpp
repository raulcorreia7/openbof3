#include <bof3/minigames_presentation.hpp>

#include <algorithm>
#include <cmath>
#include <numeric>

namespace bof3 {

// --- RW-45: Fishing ---

void FishingSession::enter_spot(StrView spot, u64 seed) {
    spot_id = Str(spot);
    rng.reseed(seed);
    cast_distance = 0.0f;
    line_tension = 0.0f;
    hooked = false;
}

void FishingSession::cast(f32 power_ratio) noexcept {
    cast_distance = std::clamp(power_ratio, 0.1f, 1.0f) * tackle.max_cast_distance;
    line_tension = 10.0f;
    hooked = true;
}

Opt<FishingCatch> FishingSession::step_reel(f32 reel_input, f32 dt) {
    if (!hooked || dt <= 0.0f) return std::nullopt;
    const f32 pull = std::clamp(reel_input, 0.0f, 1.0f);
    cast_distance = std::max(0.0f, cast_distance - pull * 12.0f * dt);
    line_tension = std::clamp(line_tension + (pull * 20.0f - 8.0f) * dt, 0.0f, tackle.line_strength);
    if (line_tension >= tackle.line_strength) {
        hooked = false;
        return std::nullopt;
    }
    if (cast_distance <= 0.05f) {
        hooked = false;
        const u32 sz = 25u + (rng.minigame().next_u32() % 95u);
        FishingCatch c{"fish.man_o_war", static_cast<f32>(sz), sz * 12u};
        catches.push_back(c);
        return c;
    }
    return std::nullopt;
}

FishingJigResult step_fishing_jig(f32& aim, u32& tech_count, i32 lateral_input, f32 dt) noexcept {
    FishingJigResult result{};
    const f32 step = std::clamp(dt, 0.0f, 0.25f);
    if (lateral_input != 0) {
        const f32 dir = lateral_input < 0 ? -1.0f : 1.0f;
        aim = std::clamp(aim + dir * std::max(0.08f, 0.75f * step), 0.05f, 0.95f);
        ++tech_count;
        result.tech_triggered = true;
        result.tension_delta = -3.0f;
    } else if (step > 0.0f) {
        // Drift aim gently back toward center when the angler holds neutral rod position.
        const f32 delta = 0.5f - aim;
        aim = std::clamp(aim + delta * std::min(1.0f, step * 1.5f), 0.05f, 0.95f);
    }
    result.aim = aim;
    result.bite_bonus = std::min(0.75f, static_cast<f32>(tech_count) * 0.12f);
    return result;
}

StrView fishing_rank_label(u32 points) noexcept {
    // AREA030 g_FishingRankThresholds: 12 score thresholds selecting 13 angler ranks.
    static constexpr std::array<u32, 12> kThresholds{100u,  300u,  500u,  1000u, 1500u, 2000u,
                                                     3000u, 4000u, 5000u, 7000u, 9000u, 9500u};
    static constexpr std::array<StrView, 13> kRanks{
        "Beginner", "Beginner+", "Beginner++",       "Rod", "Rod+", "Rod++", "Rod2", "Rod2+", "Rod2++", "Master",
        "Master+",  "Master++",  "Master of Fishing"};
    const auto index = static_cast<usize>(std::ranges::upper_bound(kThresholds, points) - kThresholds.begin());
    return kRanks[std::min(index, kRanks.size() - 1u)];
}

// --- RW-46: Fairy Village (commu00..05) ---

void FairyVillageState::init_default_commu_scenes() {
    rooms.clear();
    const std::vector<std::pair<StrView, FairyJob>> kCommu{
        {"commu00", FairyJob::Clearing}, {"commu01", FairyJob::Shop},  {"commu02", FairyJob::Inn},
        {"commu03", FairyJob::CopyShop}, {"commu04", FairyJob::Music}, {"commu05", FairyJob::Casino},
    };
    rooms.reserve(kCommu.size());
    for (const auto& [scene, job] : kCommu) {
        rooms.push_back(FairyRoom{Str(scene), job, 0u, 100u, false});
    }
}

void FairyVillageState::add_fairy(StrView name, FairyJob job) {
    const auto id = static_cast<u32>(fairies.size() + 1u);
    fairies.push_back(FairyEntity{id, Str(name), job, 60u, 55u});
}

void FairyVillageState::step_village_tick() {
    ++generation_ticks;
    for (const FairyEntity& f : fairies) {
        if (f.job == FairyJob::Hunting) {
            food_stock += 3 + static_cast<i64>(f.aptitude[0]);
        } else if (f.job == FairyJob::Scholar) {
            culture += 1 + f.aptitude[3];
        } else if (f.job == FairyJob::Building || f.job == FairyJob::Clearing) {
            for (FairyRoom& r : rooms) {
                if (!r.built) {
                    r.progress = std::min(r.build_threshold, r.progress + 25u + 5u * f.aptitude[1]);
                    if (r.progress >= r.build_threshold) r.built = true;
                    break;
                }
            }
        }
    }
}

usize FairyVillageState::built_room_count() const noexcept {
    return static_cast<usize>(std::ranges::count_if(rooms, [](const FairyRoom& r) { return r.built; }));
}

u32 fairy_construction_threshold(u32 room_index) noexcept {
    if (room_index >= kFairyConstructionThresholds.size()) return 0u;
    return kFairyConstructionThresholds[room_index];
}

u32 fairy_village_stage(const FairyVillageState& village) noexcept {
    const u32 rooms = static_cast<u32>(village.built_room_count());
    const u32 pop = static_cast<u32>(village.fairies.size());
    const u32 pop_stage = pop >= 3u ? (pop - 2u) / 3u : 0u;
    return std::min<u32>(5u, std::max(rooms, pop_stage));
}

StrView fairy_village_stage_id(u32 stage) noexcept {
    static constexpr auto kStages =
        std::to_array<StrView>({"commu00", "commu01", "commu02", "commu03", "commu04", "commu05"});
    return kStages[std::min<usize>(stage, kStages.size() - 1u)];
}

bool fairy_room_unlocked(const FairyVillageState& village, FairyJob specialty) noexcept {
    const u32 stage = fairy_village_stage(village);
    for (const FairyRoom& room : village.rooms) {
        if (room.specialty == specialty && room.built) return true;
    }
    switch (specialty) {
    case FairyJob::Shop:
    case FairyJob::Gift:
        return stage >= 1u;
    case FairyJob::Inn:
    case FairyJob::Expedition:
        return stage >= 2u;
    case FairyJob::CopyShop:
    case FairyJob::Antiques:
        return stage >= 3u;
    case FairyJob::Music:
    case FairyJob::Fortune:
        return stage >= 4u;
    case FairyJob::Casino:
        return stage >= 5u;
    default:
        return true;
    }
}

// --- RW-47: Desert of Death & Shisu ---

void DesertNavigation::steer_toward_north_star(f32 step_distance) noexcept {
    heading_deg = 0.0f;
    position.y += std::max(step_distance, 0.0f);
    ++nights_elapsed;
    if (position.y >= 100.0f) {
        reached_oasis = true;
    }
}

void DesertNavigation::walk_night(u32 direction) noexcept {
    if (reached_oasis || !water) return;
    if (direction == 0) position.y += 1;
    if (direction == 1) position.x -= 1;
    if (direction == 2) position.x += 1;
    if (direction == 3) position.y -= 1;
    ++nights_elapsed;
    --water;
    reached_oasis = position == Vec2(-2, 5);
}

bool ShisuRecipe::knead() noexcept {
    if (!portions[0] || !portions[1] || kneads >= 8) return false;
    ++kneads;
    return true;
}

i64 ShisuRecipe::score() const noexcept {
    // Shisu_ScoreDish uses the original seed count for vinegar, but subtracts kneads for texture.
    if (!kneads || kneads > 8 || !portions[0] || !portions[1]) return 0;
    const auto ratio = [](i64 amount, i64 ideal) {
        const auto percent = amount * 100 / ideal;
        return std::max<i64>(0, amount < ideal ? percent : 200 - percent);
    };
    const i64 fish = portions[0];
    const i64 seeds = portions[1];
    const i64 vinegar = portions[2];
    const i64 root = portions[3];
    const auto base = ratio((seeds - kneads) * 5, fish * 4);
    const auto acidity = ratio(vinegar * 4, seeds);
    const auto texture = std::max<i64>(0, 100 - 25 * std::abs(static_cast<i64>(kneads) - 2));
    const auto balance = ratio(seeds - kneads + root, fish + vinegar);
    return (fish * 10 * base + seeds * (acidity * texture / 100) + balance * 16) / 100;
}

bool ShisuRecipe::balanced() const noexcept {
    return score() >= 51;
}

StrView shisu_grade_label(const ShisuRecipe& recipe) noexcept {
    if (!recipe.portions[0] || !recipe.portions[1]) return "Prep";
    if (!recipe.kneads) return "Unkneaded";
    const i64 points = recipe.score();
    if (points >= 85) return "Masterwork";
    if (points >= 68) return "Savory";
    if (points >= 51) return "Passable";
    if (points >= 30) return "Unbalanced";
    return "Ruined";
}

void VillageCasino::shuffle() {
    std::ranges::iota(deck, 1u);
    for (usize i = deck.size() - 1; i; --i) std::swap(deck[i], deck[rng.minigame().range(0, i)]);
    attempts = 0;
    turned = 0;
    history.clear();
}

std::pair<u32, u32> VillageCasino::compare_digits() const noexcept {
    u32 hits = 0;
    u32 blows = 0;
    const auto answer = std::span{deck}.first(digits.size());
    for (usize i = 0; i < digits.size(); ++i) {
        if (digits[i] == answer[i])
            ++hits;
        else if (std::ranges::contains(answer, digits[i]))
            ++blows;
    }
    return {hits, blows};
}

void ShisuSession::start_order(std::vector<StrId> order) {
    requested_order = std::move(order);
    plated_order.clear();
    score = 0u;
}

void ShisuSession::plate_item(StrId topping) {
    plated_order.push_back(topping);
}

u32 ShisuSession::evaluate_score() noexcept {
    u32 matches = 0u;
    const usize n = std::min(requested_order.size(), plated_order.size());
    for (usize i = 0; i < n; ++i) {
        if (requested_order[i] == plated_order[i]) ++matches;
    }
    score = matches * 100u;
    return score;
}

// --- RW-48: HD-2D Battle/Field Effects ---

void BattleFxBatch::emit_damage(Vec3 pos, i64 dmg, bool crit) {
    popups.push_back(DamagePopup{pos, dmg, crit, 0.8f});
}

void BattleFxBatch::trigger_flash(f32 r, f32 g, f32 b, f32 intensity) noexcept {
    flash = ScreenFlashPass{r, g, b, std::clamp(intensity, 0.0f, 1.0f)};
}

void BattleFxBatch::step(f32 dt) {
    if (dt <= 0.0f) return;
    for (ClutPaletteAnim& anim : palette_anims) {
        anim.phase = std::fmod(anim.phase + anim.speed * dt, 1.0f);
    }
    for (DamagePopup& p : popups) {
        p.world_pos.y += 1.5f * dt;
        p.lifetime -= dt;
    }
    std::erase_if(popups, [](const DamagePopup& p) { return p.lifetime <= 0.0f; });
    flash.intensity = std::max(0.0f, flash.intensity - 2.5f * dt);
}

// --- RW-49: Proximity SE ---

f32 compute_proximity_gain(Vec3 listener_pos, const ProximitySeEmitter& emitter) noexcept {
    if (emitter.max_distance <= 0.0f) return 0.0f;
    const f32 dist = glm::distance(emitter.position, listener_pos);
    if (dist >= emitter.max_distance) return 0.0f;
    return std::clamp(emitter.base_gain * (1.0f - dist / emitter.max_distance), 0.0f, 1.0f);
}

} // namespace bof3
