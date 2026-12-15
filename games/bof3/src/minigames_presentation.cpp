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

bool ShisuRecipe::balanced() const noexcept {
    // Shisu_ScoreDish uses the original seed count for vinegar, but subtracts kneads for texture.
    if (!kneads || kneads > 8 || !portions[0] || !portions[1]) return false;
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
    const auto score = (fish * 10 * base + seeds * (acidity * texture / 100) + balance * 16) / 100;
    return score >= 51;
}

void VillageCasino::shuffle() {
    std::ranges::iota(deck, 1u);
    for (usize i = deck.size() - 1; i; --i) std::swap(deck[i], deck[rng.minigame().range(0, i)]);
    attempts = 0;
    turned = 0;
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
    const f32 dx = emitter.position.x - listener_pos.x;
    const f32 dy = emitter.position.y - listener_pos.y;
    const f32 dz = emitter.position.z - listener_pos.z;
    const f32 dist = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (dist >= emitter.max_distance || emitter.max_distance <= 0.0f) return 0.0f;
    return std::clamp(emitter.base_gain * (1.0f - dist / emitter.max_distance), 0.0f, 1.0f);
}

} // namespace bof3
