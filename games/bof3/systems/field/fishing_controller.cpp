#include <bof3/systems/core/dispatch_table.hpp>
#include <bof3/systems/field/fishing_controller.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace bof3::field {
namespace {

constexpr f32 kCastOscSpeed = 1.15f;
constexpr f32 kMaxRodRangeMeters = 40.0f;
constexpr f32 kMinCastPower = 0.05f;
constexpr f32 kMinCastMeters = 4.0f;
constexpr f32 kMaxAimDeg = 45.0f;
constexpr f32 kAimSpeedDeg = 40.0f;
constexpr f32 kTechWindowSec = 0.9f;
constexpr f32 kTechMinWindowSec = 0.05f;
constexpr f32 kTechHitGain = 0.18f;
constexpr f32 kTechBaseGain = 0.09f;
constexpr f32 kTechLureLevelBonus = 0.02f;
constexpr f32 kTechDecayRate = 0.10f;
constexpr f32 kTechTugStep = 0.025f;
constexpr f32 kTechDepthEven = 0.06f;
constexpr f32 kTechDepthOdd = -0.05f;
constexpr u8 kMaxTechLevel = 4u;
constexpr u8 kTechStreakThreshold = 3u;
constexpr u8 kMaxTechStreak = 8u;
constexpr f32 kStrikeDistance = 0.14f;
constexpr f32 kStrikeInterest = 0.85f;
constexpr f32 kSnapTension = 1.0f;
constexpr f32 kSnapMargin = 0.05f;
constexpr f32 kSlackEscapeSec = 3.5f;
constexpr u32 kDefaultFishPoints = 10u;
constexpr f32 kSpawnTargetBase = 0.15f;
constexpr f32 kSpawnTargetSpan = 0.75f;
constexpr f32 kRodRangeDivisor = 24.0f;
constexpr f32 kDefaultRodScale = 0.65f;
constexpr f32 kMinLureX = 0.08f;
constexpr f32 kMinLureClampX = 0.10f;
constexpr f32 kMaxLureClampX = 0.95f;
constexpr f32 kMinLureDepth = 0.10f;
constexpr f32 kMaxLureDepth = 0.95f;
constexpr f32 kCastDepthBase = 0.15f;
constexpr f32 kCastDepthScale = 0.35f;
constexpr f32 kDefaultLureMatch = 0.45f;
constexpr f32 kFallbackLureMatch = 0.35f;
constexpr f32 kLowLureMatch = 0.25f;
constexpr f32 kPreferredLureBase = 0.55f;
constexpr f32 kPreferredLurePerLevel = 0.12f;
constexpr f32 kInterestRadius = 0.70f;
constexpr f32 kInterestTechWeight = 0.60f;
constexpr f32 kInterestGainRate = 0.70f;
constexpr f32 kInterestDecayRate = 0.10f;
constexpr f32 kApproachInterest = 0.45f;
constexpr f32 kApproachBaseSpeed = 0.28f;
constexpr f32 kApproachMatchSpeed = 0.35f;
constexpr f32 kCuriousInterest = 0.15f;
constexpr f32 kCuriousSpeed = 0.08f;
constexpr f32 kCruiseSpeed = 0.06f;
constexpr f32 kTargetEpsilon = 0.05f;
constexpr f32 kDistEpsilon = 0.001f;
constexpr f32 kFishMinX = 0.05f;
constexpr f32 kFishMaxX = 0.98f;
constexpr f32 kDefaultSinkRate = 0.20f;
constexpr f32 kSinkScale = 0.25f;
constexpr f32 kDepthAxisScale = 0.30f;
constexpr f32 kReelRetrieveRate = 0.16f;
constexpr f32 kMinRecallX = 0.04f;
constexpr f32 kRecallThresholdX = 0.05f;
constexpr f32 kHookInitialTension = 0.28f;
constexpr u32 kPointsPerCoin = 5u;
constexpr f32 kMinRodStrength = 6.0f;
constexpr f32 kFallbackRodStrength = 12.0f;
constexpr f32 kMinStaminaDiv = 0.1f;
constexpr f32 kFightBase = 0.35f;
constexpr f32 kFightScale = 0.65f;
constexpr f32 kSlackDecay = 0.95f;
constexpr f32 kSlackRecover = 0.06f;
constexpr f32 kSlackTensionFloor = 0.05f;
constexpr f32 kFastReelRate = 1.05f;
constexpr f32 kSlowReelRate = 0.45f;
constexpr f32 kReelLoadNum = 18.0f;
constexpr f32 kTensionRelaxRate = 0.32f;
constexpr f32 kFastStaminaDrain = 0.28f;
constexpr f32 kSlowStaminaDrain = 0.14f;
constexpr f32 kFastPullMeters = 6.8f;
constexpr f32 kSlowPullMeters = 3.2f;
constexpr f32 kPullBase = 1.25f;
constexpr f32 kPullStaminaScale = 0.55f;
constexpr f32 kLandDistanceMeters = 0.25f;
constexpr u32 kCastSweepModeMod = 3u;
constexpr f32 kCastAccelFactor = 1.25f;
constexpr usize kFishingPhaseCount = 7u;

[[nodiscard]] f32 NextUnitFloat(bof3::core::GameRand& rng) noexcept {
    return static_cast<f32>(rng.NextUnit());
}

// Retail Fishing_CastGaugeSweep modes: 0=bounce, 1=wrap, 2=accelerating bounce.
void UpdateCastPowerOscillation(f32& power, f32& dir, f32 dt, u32 sweep_mode) noexcept {
    if (sweep_mode == 1u) {
        power += kCastOscSpeed * dt;
        if (power >= 1.0f) power = kMinCastPower;
        return;
    }
    const f32 speed = sweep_mode == 2u ? (kCastOscSpeed * kCastAccelFactor) : kCastOscSpeed;
    power += dir * speed * dt;
    if (power >= 1.0f) {
        power = 1.0f;
        dir = -1.0f;
    } else if (power <= kMinCastPower) {
        power = kMinCastPower;
        dir = 1.0f;
    }
}

} // namespace

void FishingController::Reset(u32 seed) {
    m_rng.Reseed(seed);
    m_phase = FishingPhase::SpotSelect;
    m_active_spot = 0u;
    m_cast_power = 0.0f;
    m_cast_dir = 1.0f;
    m_cast_aim_deg = 0.0f;
    m_cast_distance_m = 0.0f;
    m_lure_x = 0.5f;
    m_lure_depth = kSinkScale;
    m_tech_meter = 0.0f;
    m_tech_timer = 0.0f;
    m_last_tech = 0u;
    m_tech_streak = 0u;
    m_tension = 0.0f;
    m_slack_timer = 0.0f;
    m_hooked_distance_m = 0.0f;
    m_hooked_stamina = 0.0f;
    m_has_hooked = false;
    m_last_catch = {};
    m_active_fish.clear();
}

bool FishingController::EnterSpot(u32 spot_index) {
    if (!m_spots.empty() && FindSpot(spot_index) == nullptr) return false;
    m_active_spot = spot_index;
    m_phase = FishingPhase::TackleSelect;
    m_has_hooked = false;
    SpawnFishForSpot(spot_index);
    return true;
}

bool FishingController::SelectTackle(u32 rod_id, u32 lure_id) {
    if (!m_rods.empty() && FindRod(rod_id) == nullptr) return false;
    if (!m_lures.empty() && FindLure(lure_id) == nullptr) return false;
    m_selected_rod_id = rod_id;
    m_selected_lure_id = lure_id;
    m_phase = FishingPhase::CastRadar;
    m_cast_power = 0.0f;
    m_cast_dir = 1.0f;
    return true;
}

bool FishingController::Cast(f32 power_norm, f32 aim_deg) {
    if (m_phase != FishingPhase::CastRadar && m_phase != FishingPhase::TackleSelect) return false;
    m_cast_power = std::clamp(power_norm, kMinCastPower, 1.0f);
    m_cast_aim_deg = std::clamp(aim_deg, -kMaxAimDeg, kMaxAimDeg);
    const auto* rod = FindRod(m_selected_rod_id);
    const f32 rod_scale = rod != nullptr ? static_cast<f32>(rod->range) / kRodRangeDivisor : kDefaultRodScale;
    m_cast_distance_m = std::clamp(m_cast_power * rod_scale * kMaxRodRangeMeters, kMinCastMeters, kMaxRodRangeMeters);
    m_lure_x = std::clamp(m_cast_distance_m / kMaxRodRangeMeters, kMinLureClampX, kMaxLureClampX);
    m_lure_depth = kCastDepthBase + kCastDepthScale * m_cast_power;
    m_tech_meter = 0.0f;
    m_tech_timer = 0.0f;
    m_tech_streak = 0u;
    m_tension = 0.0f;
    m_has_hooked = false;
    m_phase = FishingPhase::UnderwaterWait;
    return true;
}

TechRating FishingController::TriggerTech(u8 tech_level) {
    if (m_phase != FishingPhase::UnderwaterWait) return TechRating::None;
    const u8 clamped = std::clamp<u8>(tech_level, 1u, kMaxTechLevel);
    const auto* lure = FindLure(m_selected_lure_id);
    const f32 lure_bonus = lure != nullptr ? (static_cast<f32>(lure->level) * kTechLureLevelBonus) : 0.0f;
    const bool rhythm_hit = (m_tech_timer > kTechMinWindowSec && m_tech_timer <= kTechWindowSec);
    if (rhythm_hit) {
        m_tech_streak = std::min<u8>(kMaxTechStreak, static_cast<u8>(m_tech_streak + 1u));
        m_tech_meter = std::min(1.0f, m_tech_meter + kTechHitGain + lure_bonus);
    } else {
        m_tech_streak = 1u;
        m_tech_meter = std::min(1.0f, m_tech_meter + kTechBaseGain + lure_bonus);
    }
    m_last_tech = clamped;
    m_tech_timer = kTechWindowSec;
    m_lure_x = std::max(kMinLureX, m_lure_x - kTechTugStep * static_cast<f32>(clamped));
    m_lure_depth = std::clamp(m_lure_depth + ((clamped % 2u == 0u) ? kTechDepthEven : kTechDepthOdd), kMinLureDepth,
                              kMaxLureDepth);
    if (m_tech_streak >= kTechStreakThreshold) return TechRating::Tech;
    return rhythm_hit ? TechRating::Great : TechRating::Good;
}

f32 FishingController::ComputeLureMatch(const FishSpeciesDef& spec) const noexcept {
    if (spec.preferred_lures.empty()) return kDefaultLureMatch;
    const auto* lure = FindLure(m_selected_lure_id);
    if (lure == nullptr) return kFallbackLureMatch;
    for (const u32 pref : spec.preferred_lures) {
        if (pref == lure->id || pref == lure->family) {
            return std::min(1.0f, kPreferredLureBase + kPreferredLurePerLevel * static_cast<f32>(lure->level));
        }
    }
    return kLowLureMatch;
}

void FishingController::AdvanceFishAI(ActiveFishActor& fish, f32 dt, f32 lure_match) {
    const f32 dx = m_lure_x - fish.x;
    const f32 dy = m_lure_depth - fish.depth;
    const f32 dist = std::sqrt(dx * dx + dy * dy);

    if (dist < kInterestRadius) {
        const f32 gain = (lure_match + m_tech_meter * kInterestTechWeight) * kInterestGainRate * dt;
        fish.interest = std::min(1.0f, fish.interest + gain);
    } else {
        fish.interest = std::max(0.0f, fish.interest - kInterestDecayRate * dt);
    }

    if (fish.interest >= kStrikeInterest && dist <= kStrikeDistance) {
        fish.mood = FishMood::Strike;
        return;
    }
    if (fish.interest >= kApproachInterest) {
        fish.mood = FishMood::Approach;
        const f32 step = (kApproachBaseSpeed + kApproachMatchSpeed * lure_match) * dt;
        const f32 inv = dist > kDistEpsilon ? (1.0f / dist) : 0.0f;
        fish.x += dx * inv * step;
        fish.depth += dy * inv * step;
    } else if (fish.interest >= kCuriousInterest) {
        fish.mood = FishMood::Curious;
        fish.x += (dx >= 0.0f ? 1.0f : -1.0f) * kCuriousSpeed * dt;
    } else {
        fish.mood = FishMood::Cruise;
        const f32 tdx = fish.target_x - fish.x;
        if (std::abs(tdx) < kTargetEpsilon) {
            fish.target_x = kSpawnTargetBase + kSpawnTargetSpan * NextUnitFloat(m_rng);
        } else {
            fish.x += (tdx >= 0.0f ? 1.0f : -1.0f) * kCruiseSpeed * dt;
        }
    }
    fish.x = std::clamp(fish.x, kFishMinX, kFishMaxX);
    fish.depth = std::clamp(fish.depth, kMinLureDepth, kMaxLureDepth);
}

void FishingController::StepUnderwater(const FishingInput& input, f32 dt, sim::EventBus* events) {
    if (m_tech_timer > 0.0f) {
        m_tech_timer = std::max(0.0f, m_tech_timer - dt);
        if (m_tech_timer <= 0.0f) m_tech_streak = 0u;
    }
    m_tech_meter = std::max(0.0f, m_tech_meter - kTechDecayRate * dt);

    if (input.tech_button > 0u) (void)TriggerTech(input.tech_button);
    const auto* lure = FindLure(m_selected_lure_id);
    const f32 sink = lure != nullptr ? lure->sink_rate : kDefaultSinkRate;
    m_lure_depth = std::clamp(m_lure_depth + (sink * kSinkScale + input.axis_y * kDepthAxisScale) * dt, kMinLureDepth,
                              kMaxLureDepth);
    if ((input.held_mask & sdk::kInputConfirm) != 0u) {
        m_lure_x = std::max(kMinRecallX, m_lure_x - kReelRetrieveRate * dt);
    }
    if (m_lure_x <= kRecallThresholdX) {
        m_phase = FishingPhase::CastRadar;
        return;
    }

    for (usize i = 0u; i < m_active_fish.size(); ++i) {
        auto& fish = m_active_fish[i];
        const auto* spec = FindSpecies(fish.fish_id);
        const f32 match = spec != nullptr ? ComputeLureMatch(*spec) : kDefaultLureMatch;
        AdvanceFishAI(fish, dt, match);
        if (fish.mood == FishMood::Strike) {
            m_has_hooked = true;
            m_hooked_index = i;
            m_hooked_distance_m = std::max(kMinCastMeters, m_lure_x * kMaxRodRangeMeters);
            m_hooked_stamina = fish.stamina;
            m_tension = kHookInitialTension;
            m_slack_timer = 0.0f;
            m_phase = FishingPhase::HookedReel;
            if (events != nullptr) events->Emit<FishHooked>(fish.fish_id, m_active_spot);
            return;
        }
    }
}

void FishingController::CompleteCatch(sim::EventBus* events) {
    if (!m_has_hooked || m_hooked_index >= m_active_fish.size()) {
        m_phase = FishingPhase::CastRadar;
        return;
    }
    const auto fish = m_active_fish[m_hooked_index];
    const auto* spec = FindSpecies(fish.fish_id);
    const u32 pts = spec != nullptr ? spec->points : kDefaultFishPoints;
    const u32 prev_rec = RecordCm(fish.fish_id);
    const bool is_new = fish.size_cm > prev_rec;
    if (is_new) {
        auto it = std::ranges::find_if(m_record_cm, [id = fish.fish_id](const auto& e) { return e.first == id; });
        if (it != m_record_cm.end()) {
            it->second = fish.size_cm;
        } else {
            m_record_cm.emplace_back(fish.fish_id, fish.size_cm);
        }
    }

    GrantFish(fish.fish_id, 1u);
    m_total_points += pts;
    m_coins += std::max(1u, pts / kPointsPerCoin);
    m_last_catch = CatchRecord{
        .fish_id = fish.fish_id,
        .size_cm = fish.size_cm,
        .points = pts,
        .new_record = is_new,
        .valid = true,
    };
    m_active_fish.erase(m_active_fish.begin() + static_cast<isize>(m_hooked_index));
    m_has_hooked = false;
    m_phase = FishingPhase::CatchCard;

    if (events != nullptr) events->Emit<FishCaught>(fish.fish_id, fish.size_cm);
}

void FishingController::FailCatch(bool snapped) {
    if (snapped) {
        ++m_snaps;
    } else {
        ++m_escapes;
    }
    m_has_hooked = false;
    m_tension = 0.0f;
    m_phase = FishingPhase::CastRadar;
}

bool FishingController::ReelStep(f32 dt, bool fast_reel, bool release_slack, sim::EventBus* events) {
    if (m_phase != FishingPhase::HookedReel || !m_has_hooked || m_hooked_index >= m_active_fish.size()) return false;

    const auto& fish = m_active_fish[m_hooked_index];
    const auto* rod = FindRod(m_selected_rod_id);
    const f32 rod_strength =
        rod != nullptr ? std::max(kMinRodStrength, static_cast<f32>(rod->strength)) : kFallbackRodStrength;
    const f32 stamina_ratio = std::clamp(m_hooked_stamina / std::max(kMinStaminaDiv, fish.max_stamina), 0.0f, 1.0f);
    const f32 fight_load = kFightBase + kFightScale * stamina_ratio;

    if (release_slack) {
        m_tension = std::max(0.0f, m_tension - kSlackDecay * dt);
        m_hooked_stamina = std::min(fish.max_stamina, m_hooked_stamina + kSlackRecover * dt);
        if (m_tension <= kSlackTensionFloor) {
            m_slack_timer += dt;
            if (m_slack_timer >= kSlackEscapeSec) {
                FailCatch(false);
                return false;
            }
        }
        return true;
    }

    m_slack_timer = 0.0f;
    const f32 reel_rate = fast_reel ? kFastReelRate : kSlowReelRate;
    const f32 tension_delta = (reel_rate * fight_load * (kReelLoadNum / rod_strength) - kTensionRelaxRate) * dt;
    m_tension = std::max(0.0f, m_tension + tension_delta);
    if (m_tension >= kSnapTension + kSnapMargin) {
        FailCatch(true);
        return false;
    }

    const f32 stamina_drain = (fast_reel ? kFastStaminaDrain : kSlowStaminaDrain) * dt;
    m_hooked_stamina = std::max(0.0f, m_hooked_stamina - stamina_drain);
    const f32 pull_meters =
        (fast_reel ? kFastPullMeters : kSlowPullMeters) * (kPullBase - kPullStaminaScale * stamina_ratio) * dt;
    m_hooked_distance_m = std::max(0.0f, m_hooked_distance_m - pull_meters);
    m_lure_x = std::clamp(m_hooked_distance_m / kMaxRodRangeMeters, 0.0f, kMaxLureClampX);

    if (m_hooked_distance_m <= kLandDistanceMeters) {
        CompleteCatch(events);
        return true;
    }
    return true;
}

void FishingController::Step(const FishingInput& input, f32 dt, sim::EventBus* events) {
    if (input.open_manillo_shop) {
        OpenManilloShop();
        return;
    }
    struct PhaseStepCtx {
        FishingController* self = nullptr;
        const FishingInput* input = nullptr;
        f32 dt = 0.0f;
        sim::EventBus* events = nullptr;
        bool confirmed = false;
        bool canceled = false;
    };
    using PhaseHandler = void (*)(PhaseStepCtx&);
    constexpr std::array<PhaseHandler, kFishingPhaseCount> kPhaseHandlers{{
        [](PhaseStepCtx& c) {
            if (c.confirmed) (void)c.self->EnterSpot(c.self->m_active_spot);
        },
        [](PhaseStepCtx& c) {
            if (c.confirmed) (void)c.self->SelectTackle(c.self->m_selected_rod_id, c.self->m_selected_lure_id);
        },
        [](PhaseStepCtx& c) {
            c.self->m_cast_aim_deg =
                std::clamp(c.self->m_cast_aim_deg + c.input->axis_x * kAimSpeedDeg * c.dt, -kMaxAimDeg, kMaxAimDeg);
            const u32 sweep_mode =
                (c.self->m_selected_rod_id >= kFirstRodId ? (c.self->m_selected_rod_id - kFirstRodId) : 0u) %
                kCastSweepModeMod;
            UpdateCastPowerOscillation(c.self->m_cast_power, c.self->m_cast_dir, c.dt, sweep_mode);
            if (c.confirmed) (void)c.self->Cast(c.self->m_cast_power, c.self->m_cast_aim_deg);
        },
        [](PhaseStepCtx& c) { c.self->StepUnderwater(*c.input, c.dt, c.events); },
        [](PhaseStepCtx& c) {
            (void)c.self->ReelStep(c.dt, (c.input->held_mask & sdk::kInputConfirm) != 0u,
                                   (c.input->held_mask & sdk::kInputCancel) != 0u, c.events);
        },
        [](PhaseStepCtx& c) {
            if (c.confirmed || c.canceled) c.self->DismissCatchCard();
        },
        [](PhaseStepCtx& c) {
            if (c.canceled) c.self->CloseManilloShop();
        },
    }};
    PhaseStepCtx ctx{
        .self = this,
        .input = &input,
        .dt = dt,
        .events = events,
        .confirmed = (input.pressed_mask & sdk::kInputConfirm) != 0u,
        .canceled = (input.pressed_mask & sdk::kInputCancel) != 0u,
    };
    (void)DispatchByteFrom(kPhaseHandlers, 0u, static_cast<usize>(m_phase), ctx);
}

void FishingController::CloseManilloShop() noexcept {
    if (m_phase == FishingPhase::ManilloShop) m_phase = FishingPhase::CastRadar;
}

void FishingController::DismissCatchCard() noexcept {
    if (m_phase == FishingPhase::CatchCard) m_phase = FishingPhase::CastRadar;
}

} // namespace bof3::field
