#include <bof3/menu/shop_controller.hpp>
#include <bof3/minigames/fishing_controller.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <numbers>
#include <string>

namespace bof3::minigames {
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
constexpr usize kFishLureSlots = 6u;
constexpr usize kSpotTradeSlots = 10u;
constexpr usize kFishPrefixLen = 5u;
constexpr u32 kMaxSpawnPerSpecies = 4u;
constexpr u32 kMinFishMaxCm = 10u;
constexpr u32 kDefaultFishMaxCm = 40u;
constexpr u32 kMinFishAvgCm = 5u;
constexpr u32 kDefaultFishAvgCm = 20u;
constexpr u32 kAvgCmNum = 6u;
constexpr u32 kAvgCmDen = 10u;
constexpr u32 kDefaultFishPoints = 10u;
constexpr u32 kMinRodStat = 5u;
constexpr u32 kDefaultRodStat = 12u;
constexpr u32 kLureFamilyCount = 4u;
constexpr f32 kLureSinkBase = 0.15f;
constexpr f32 kLureSinkStep = 0.05f;
constexpr u32 kDefaultCoinBase = 10u;
constexpr u32 kDefaultCoinPerTrade = 5u;
constexpr f32 kFishStaminaBase = 0.8f;
constexpr f32 kFishStaminaDiv = 60.0f;
constexpr f32 kSpawnXBase = 0.25f;
constexpr f32 kSpawnXSpan = 0.65f;
constexpr f32 kSpawnDepthBase = 0.20f;
constexpr f32 kSpawnDepthSpan = 0.65f;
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
constexpr u32 kRankAmateur = 50u;
constexpr u32 kRankSkilled = 180u;
constexpr u32 kRankExpert = 450u;
constexpr u32 kRankMaster = 900u;
constexpr u32 kRankLegend = 1600u;
constexpr u32 kRankLevelAmateur = 1u;
constexpr u32 kRankLevelSkilled = 2u;
constexpr u32 kRankLevelExpert = 3u;
constexpr u32 kRankLevelMaster = 4u;
constexpr u32 kRankLevelLegend = 5u;

constexpr f32 kWaterHalfW = 10.0f;
constexpr f32 kWaterHalfD = 6.0f;
constexpr i32 kWaterOtZ = 220;
constexpr i32 kArcOtZ = 180;
constexpr i32 kFishOtZ = 140;
constexpr i32 kRodOtZ = 120;
constexpr i32 kLureOtZ = 115;
constexpr i32 kTensionOtZ = 100;
constexpr i32 kTechOtZ = 98;
constexpr u32 kLayerWater = 1u;
constexpr u32 kLayerArc = 2u;
constexpr u32 kLayerFish = 3u;
constexpr u32 kLayerRod = 4u;
constexpr u32 kLayerLure = 5u;
constexpr u32 kLayerGauge = 6u;
constexpr usize kArcSegments = 8u;
constexpr f32 kArcMinPower = 0.15f;
constexpr f32 kArcReachScale = 8.0f;
constexpr f32 kDegToRadDiv = 180.0f;
constexpr f32 kArcPeakHeight = 2.5f;
constexpr f32 kArcParabolaScale = 4.0f;
constexpr f32 kArcThickness = 0.08f;
constexpr f32 kFishSizeBase = 0.03f;
constexpr f32 kFishSizePerCm = 0.0005f;
constexpr f32 kFishSizeMax = 0.09f;
constexpr f32 kFishSpriteWScale = 14.0f;
constexpr f32 kFishSpriteHScale = 7.0f;
constexpr f32 kWorldSpanX = 10.0f;
constexpr f32 kWorldOffsetX = 5.0f;
constexpr f32 kWorldDepthScale = 3.0f;
constexpr f32 kRodPosX = -4.0f;
constexpr f32 kRodPosY = 1.5f;
constexpr f32 kRodSizeW = 1.6f;
constexpr f32 kRodSizeH = 0.4f;
constexpr f32 kLureSize = 0.3f;
constexpr f32 kGaugeBaseW = 0.2f;
constexpr f32 kGaugeSpanW = 4.0f;
constexpr f32 kTensionGaugeY = -3.5f;
constexpr f32 kTensionGaugeH = 0.35f;
constexpr f32 kTechGaugeY = -4.0f;
constexpr f32 kTechGaugeH = 0.30f;
constexpr f32 kDangerTension = 0.78f;
constexpr usize kFixedHudSprites = 4u;
constexpr u8 kWaterTopR = 0x20u;
constexpr u8 kWaterTopG = 0x58u;
constexpr u8 kWaterTopB = 0xB8u;
constexpr u8 kWaterBotR = 0x16u;
constexpr u8 kWaterBotG = 0x40u;
constexpr u8 kWaterBotB = 0x98u;
constexpr u8 kStrikeR = 0xFFu;
constexpr u8 kStrikeG = 0x55u;
constexpr u8 kStrikeB = 0x40u;
constexpr u8 kCruiseR = 0x35u;
constexpr u8 kCruiseG = 0x90u;
constexpr u8 kCruiseB = 0xC0u;
constexpr u8 kLureR = 0xFFu;
constexpr u8 kLureG = 0xD8u;
constexpr u8 kLureB = 0x40u;
constexpr u8 kDangerR = 0xF0u;
constexpr u8 kSafeR = 0x40u;
constexpr u8 kDangerG = 0x40u;
constexpr u8 kSafeG = 0xE0u;
constexpr u8 kGaugeB = 0x45u;
constexpr u8 kTechR = 0x40u;
constexpr u8 kTechG = 0xC8u;
constexpr u8 kTechB = 0xFFu;

[[nodiscard]] u32 ParseU32(StrView text, u32 fallback) noexcept {
    u32 out = fallback;
    const auto res = std::from_chars(text.data(), text.data() + text.size(), out);
    return res.ec == std::errc{} ? out : fallback;
}

[[nodiscard]] f32 NextUnitFloat(bof3::core::GameRand& rng) noexcept {
    return static_cast<f32>(rng.NextUnit());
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

namespace {

void HydrateManilloAndSpots(const bof3::core::CatalogView& catalog, std::vector<ManilloTradeDef>& trades,
                            std::vector<FishingSpotDef>& spots) {
    const auto* db = catalog.Prototypes();
    if (db == nullptr) return;
    for (const auto& id : db->Ids("manillo")) {
        const auto* rec = db->find("manillo", id);
        if (rec == nullptr) continue;
        ManilloTradeDef trade{};
        trade.id = ParseU32(rec->id, 0u);
        trade.item_id = bof3::core::CatalogView::ReadU32(*rec, "item", 0u);
        trade.category = bof3::core::CatalogView::ReadU32(*rec, "category", 0u);
        trade.coin_cost =
            bof3::core::CatalogView::ReadU32(*rec, "coins", kDefaultCoinBase + trade.id * kDefaultCoinPerTrade);
        for (const auto& [k, v] : rec->numbers) {
            if (k.starts_with("fish_") && v > 0.0) {
                const u32 fish_id = ParseU32(StrView{k}.substr(kFishPrefixLen), 0u);
                if (fish_id >= kFirstFishId) {
                    trade.fish_cost.push_back({fish_id, static_cast<u32>(std::llround(v))});
                }
            }
        }
        std::ranges::sort(trade.fish_cost, {}, &ManilloCostEntry::fish_id);
        trades.push_back(std::move(trade));
    }
    for (const auto& id : db->Ids("fishing_spot")) {
        const auto* rec = db->find("fishing_spot", id);
        if (rec == nullptr) continue;
        FishingSpotDef spot{};
        spot.index = ParseU32(rec->id, 0u);
        for (const auto& [k, v] : rec->numbers) {
            if (k.starts_with("fish_") && v > 0.0) {
                const u32 fish_id = ParseU32(StrView{k}.substr(kFishPrefixLen), 0u);
                if (fish_id >= kFirstFishId) {
                    spot.stock.emplace_back(fish_id, static_cast<u32>(std::llround(v)));
                }
            }
        }
        std::ranges::sort(spot.stock, {}, [](const auto& p) { return p.first; });
        for (usize i = 0u; i < kSpotTradeSlots; ++i) {
            const Str key = "trade_" + std::to_string(i);
            if (rec->numbers.contains(key)) {
                spot.trade_ids.push_back(bof3::core::CatalogView::ReadU32(*rec, key, 0u));
            }
        }
        spots.push_back(std::move(spot));
    }
}

} // namespace

void FishingController::HydrateFromCatalog(const bof3::core::CatalogView& catalog) {
    m_species.clear();
    m_rods.clear();
    m_lures.clear();
    m_trades.clear();
    m_spots.clear();

    const auto* db = catalog.Prototypes();
    if (db == nullptr) return;

    for (const auto& id : db->Ids("fish")) {
        const auto* rec = db->find("fish", id);
        if (rec == nullptr) continue;
        FishSpeciesDef spec{};
        spec.id = ParseU32(rec->id, kFirstFishId);
        spec.max_cm = std::max(kMinFishMaxCm, bof3::core::CatalogView::ReadU32(*rec, "max_cm", kDefaultFishMaxCm));
        spec.avg_cm = std::max(kMinFishAvgCm, (spec.max_cm * kAvgCmNum) / kAvgCmDen);
        spec.points = std::max(1u, bof3::core::CatalogView::ReadU32(*rec, "points", kDefaultFishPoints));
        for (usize i = 0u; i < kFishLureSlots; ++i) {
            const u32 lure = bof3::core::CatalogView::ReadU32(*rec, "lure_" + std::to_string(i), 0u);
            if (lure > 0u) spec.preferred_lures.push_back(lure);
        }
        m_species.push_back(std::move(spec));
    }
    for (const auto& id : db->Ids("rod")) {
        const auto* rec = db->find("rod", id);
        if (rec == nullptr) continue;
        RodDef rod{};
        rod.id = ParseU32(rec->id, kFirstRodId);
        rod.range = std::max(kMinRodStat, bof3::core::CatalogView::ReadU32(*rec, "range", kDefaultRodStat));
        rod.strength = std::max(kMinRodStat, bof3::core::CatalogView::ReadU32(*rec, "strength", kDefaultRodStat));
        m_rods.push_back(rod);
    }
    for (const auto& id : db->Ids("lure")) {
        const auto* rec = db->find("lure", id);
        if (rec == nullptr) continue;
        LureDef lure{};
        lure.id = ParseU32(rec->id, kFirstLureId);
        lure.family = bof3::core::CatalogView::ReadU32(*rec, "family", 0u);
        lure.level = std::max(1u, bof3::core::CatalogView::ReadU32(*rec, "level", 1u));
        lure.sink_rate = kLureSinkBase + kLureSinkStep * static_cast<f32>(lure.family % kLureFamilyCount);
        m_lures.push_back(lure);
    }
    HydrateManilloAndSpots(catalog, m_trades, m_spots);

    std::ranges::sort(m_species, {}, &FishSpeciesDef::id);
    std::ranges::sort(m_rods, {}, &RodDef::id);
    std::ranges::sort(m_lures, {}, &LureDef::id);
    std::ranges::sort(m_trades, {}, &ManilloTradeDef::id);
    std::ranges::sort(m_spots, {}, &FishingSpotDef::index);

    if (!m_rods.empty()) m_selected_rod_id = m_rods.front().id;
    if (!m_lures.empty()) m_selected_lure_id = m_lures.front().id;
}

const FishSpeciesDef* FishingController::FindSpecies(u32 fish_id) const noexcept {
    for (const auto& s : m_species) {
        if (s.id == fish_id) return &s;
    }
    return nullptr;
}

const RodDef* FishingController::FindRod(u32 rod_id) const noexcept {
    for (const auto& r : m_rods) {
        if (r.id == rod_id) return &r;
    }
    return nullptr;
}

const LureDef* FishingController::FindLure(u32 lure_id) const noexcept {
    for (const auto& l : m_lures) {
        if (l.id == lure_id) return &l;
    }
    return nullptr;
}

const ManilloTradeDef* FishingController::FindTrade(u32 trade_id) const noexcept {
    for (const auto& t : m_trades) {
        if (t.id == trade_id) return &t;
    }
    return nullptr;
}

const FishingSpotDef* FishingController::FindSpot(u32 spot_index) const noexcept {
    for (const auto& s : m_spots) {
        if (s.index == spot_index) return &s;
    }
    return nullptr;
}

void FishingController::SpawnFishForSpot(u32 spot_index) {
    m_active_fish.clear();
    const auto* spot = FindSpot(spot_index);
    if (spot == nullptr) return;

    for (const auto& [fish_id, pop] : spot->stock) {
        const auto* spec = FindSpecies(fish_id);
        const u32 count = std::min(pop, kMaxSpawnPerSpecies);
        for (u32 i = 0u; i < count; ++i) {
            const u32 avg = spec != nullptr ? spec->avg_cm : kDefaultFishAvgCm;
            const u32 max_cm = spec != nullptr ? spec->max_cm : kDefaultFishMaxCm;
            const u32 span = max_cm > avg ? (max_cm - avg) : 1u;
            const u32 size = avg + m_rng.Range(0u, span);
            const f32 stamina = kFishStaminaBase + static_cast<f32>(size) / kFishStaminaDiv;
            m_active_fish.push_back(ActiveFishActor{
                .fish_id = fish_id,
                .x = kSpawnXBase + kSpawnXSpan * NextUnitFloat(m_rng),
                .depth = kSpawnDepthBase + kSpawnDepthSpan * NextUnitFloat(m_rng),
                .target_x = kSpawnTargetBase + kSpawnTargetSpan * NextUnitFloat(m_rng),
                .interest = 0.0f,
                .stamina = stamina,
                .max_stamina = stamina,
                .size_cm = size,
                .mood = FishMood::Cruise,
            });
        }
    }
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
    const bool rhythm_hit = (m_tech_timer > kTechMinWindowSec && m_tech_timer <= kTechWindowSec);
    if (rhythm_hit) {
        m_tech_streak = std::min<u8>(kMaxTechStreak, static_cast<u8>(m_tech_streak + 1u));
        m_tech_meter = std::min(1.0f, m_tech_meter + kTechHitGain);
    } else {
        m_tech_streak = 1u;
        m_tech_meter = std::min(1.0f, m_tech_meter + kTechBaseGain);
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

    if (input.tech_button > 0u) {
        (void)TriggerTech(input.tech_button);
    }
    const auto* lure = FindLure(m_selected_lure_id);
    const f32 sink = lure != nullptr ? lure->sink_rate : kDefaultSinkRate;
    m_lure_depth = std::clamp(m_lure_depth + (sink * kSinkScale + input.axis_y * kDepthAxisScale) * dt, kMinLureDepth,
                              kMaxLureDepth);
    if ((input.held_mask & openbof::kInputConfirm) != 0u) {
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
            if (events != nullptr) {
                events->Emit<FishHooked>(fish.fish_id, m_active_spot);
            }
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
    if (is_new) m_record_cm[fish.fish_id] = fish.size_cm;

    m_fish_bag[fish.fish_id] += 1u;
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

    if (events != nullptr) {
        events->Emit<FishCaught>(fish.fish_id, fish.size_cm);
    }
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
    switch (m_phase) {
    case FishingPhase::SpotSelect:
        if ((input.pressed_mask & openbof::kInputConfirm) != 0u) {
            (void)EnterSpot(m_active_spot);
        }
        break;
    case FishingPhase::TackleSelect:
        if ((input.pressed_mask & openbof::kInputConfirm) != 0u) {
            (void)SelectTackle(m_selected_rod_id, m_selected_lure_id);
        }
        break;
    case FishingPhase::CastRadar:
        m_cast_aim_deg = std::clamp(m_cast_aim_deg + input.axis_x * kAimSpeedDeg * dt, -kMaxAimDeg, kMaxAimDeg);
        m_cast_power += m_cast_dir * kCastOscSpeed * dt;
        if (m_cast_power >= 1.0f) {
            m_cast_power = 1.0f;
            m_cast_dir = -1.0f;
        } else if (m_cast_power <= kMinCastPower) {
            m_cast_power = kMinCastPower;
            m_cast_dir = 1.0f;
        }
        if ((input.pressed_mask & openbof::kInputConfirm) != 0u) {
            (void)Cast(m_cast_power, m_cast_aim_deg);
        }
        break;
    case FishingPhase::UnderwaterWait:
        StepUnderwater(input, dt, events);
        break;
    case FishingPhase::HookedReel: {
        const bool fast = (input.held_mask & openbof::kInputConfirm) != 0u;
        const bool slack = (input.held_mask & openbof::kInputCancel) != 0u;
        (void)ReelStep(dt, fast, slack, events);
        break;
    }
    case FishingPhase::CatchCard:
        if ((input.pressed_mask & (openbof::kInputConfirm | openbof::kInputCancel)) != 0u) {
            DismissCatchCard();
        }
        break;
    case FishingPhase::ManilloShop:
        if ((input.pressed_mask & openbof::kInputCancel) != 0u) {
            CloseManilloShop();
        }
        break;
    }
}

void FishingController::CloseManilloShop() noexcept {
    if (m_phase == FishingPhase::ManilloShop) {
        m_phase = FishingPhase::CastRadar;
    }
}

void FishingController::DismissCatchCard() noexcept {
    if (m_phase == FishingPhase::CatchCard) {
        m_phase = FishingPhase::CastRadar;
    }
}

bool FishingController::PurchaseManilloTrade(u32 trade_id, systems::Inventory* inventory, bool use_coins) {
    const auto* trade = FindTrade(trade_id);
    if (trade == nullptr) return false;

    if (use_coins) {
        if (m_coins < trade->coin_cost) return false;
        m_coins -= trade->coin_cost;
    } else {
        for (const auto& ing : trade->fish_cost) {
            if (BagCount(ing.fish_id) < ing.quantity) return false;
        }
        for (const auto& ing : trade->fish_cost) {
            m_fish_bag[ing.fish_id] -= ing.quantity;
        }
    }

    if (inventory != nullptr) {
        (void)systems::AddStack(*inventory, menu::ShopController::ItemStackId(trade->category, trade->item_id), 1);
    }
    ++m_trades_completed;
    return true;
}

u32 FishingController::FisherRank() const noexcept {
    if (m_total_points >= kRankLegend) return kRankLevelLegend;
    if (m_total_points >= kRankMaster) return kRankLevelMaster;
    if (m_total_points >= kRankExpert) return kRankLevelExpert;
    if (m_total_points >= kRankSkilled) return kRankLevelSkilled;
    if (m_total_points >= kRankAmateur) return kRankLevelAmateur;
    return 0u;
}

u32 FishingController::RecordCm(u32 fish_id) const noexcept {
    const auto it = m_record_cm.find(fish_id);
    return it != m_record_cm.end() ? it->second : 0u;
}

u32 FishingController::BagCount(u32 fish_id) const noexcept {
    const auto it = m_fish_bag.find(fish_id);
    return it != m_fish_bag.end() ? it->second : 0u;
}

FishingRenderStats FishingController::Render(overlays::PsxPrimEmitter& emitter, u64 atlas_texture_id) const {
    FishingRenderStats stats{};
    emitter.BeginFrame();

    const std::array<overlays::PsxVertex, 4> water{{
        {.position = {-kWaterHalfW, 0.0f, -kWaterHalfD},
         .uv = {0.0f, 0.0f},
         .r = kWaterTopR,
         .g = kWaterTopG,
         .b = kWaterTopB},
        {.position = {kWaterHalfW, 0.0f, -kWaterHalfD},
         .uv = {1.0f, 0.0f},
         .r = kWaterTopR,
         .g = kWaterTopG,
         .b = kWaterTopB},
        {.position = {-kWaterHalfW, 0.0f, kWaterHalfD},
         .uv = {0.0f, 1.0f},
         .r = kWaterBotR,
         .g = kWaterBotG,
         .b = kWaterBotB},
        {.position = {kWaterHalfW, 0.0f, kWaterHalfD},
         .uv = {1.0f, 1.0f},
         .r = kWaterBotR,
         .g = kWaterBotG,
         .b = kWaterBotB},
    }};
    emitter.EmitPolyFt4(water, atlas_texture_id, kWaterOtZ, kLayerWater);
    stats.water_quads = 1u;

    if (m_phase == FishingPhase::CastRadar) {
        const f32 reach = std::max(kArcMinPower, m_cast_power) * kArcReachScale;
        const f32 rad = m_cast_aim_deg * std::numbers::pi_v<f32> / kDegToRadDiv;
        for (usize s = 0u; s < kArcSegments; ++s) {
            const f32 t0 = static_cast<f32>(s) / static_cast<f32>(kArcSegments);
            const f32 t1 = static_cast<f32>(s + 1u) / static_cast<f32>(kArcSegments);
            const f32 y0 = kArcPeakHeight * kArcParabolaScale * t0 * (1.0f - t0);
            const f32 y1 = kArcPeakHeight * kArcParabolaScale * t1 * (1.0f - t1);
            const std::array<overlays::PsxVertex, 4> seg{{
                {.position = {t0 * reach * std::cos(rad), y0, t0 * reach * std::sin(rad)}, .uv = {0.0f, 0.0f}},
                {.position = {t1 * reach * std::cos(rad), y1, t1 * reach * std::sin(rad)}, .uv = {1.0f, 0.0f}},
                {.position = {t0 * reach * std::cos(rad), y0 + kArcThickness, t0 * reach * std::sin(rad)},
                 .uv = {0.0f, 1.0f}},
                {.position = {t1 * reach * std::cos(rad), y1 + kArcThickness, t1 * reach * std::sin(rad)},
                 .uv = {1.0f, 1.0f}},
            }};
            emitter.EmitPolyFt4(seg, atlas_texture_id, kArcOtZ, kLayerArc);
            ++stats.arc_quads;
        }
    }

    for (const auto& fish : m_active_fish) {
        const f32 sz =
            std::clamp(kFishSizeBase + static_cast<f32>(fish.size_cm) * kFishSizePerCm, kFishSizeBase, kFishSizeMax);
        const bool striking = fish.mood == FishMood::Strike;
        emitter.EmitSprt({fish.x * kWorldSpanX - kWorldOffsetX, -fish.depth * kWorldDepthScale, 0.0f},
                         {sz * kFishSpriteWScale, sz * kFishSpriteHScale}, {0.0f, 0.0f}, {1.0f, 1.0f}, atlas_texture_id,
                         kFishOtZ, kLayerFish, striking ? kStrikeR : kCruiseR, striking ? kStrikeG : kCruiseG,
                         striking ? kStrikeB : kCruiseB);
        ++stats.sprites_emitted;
    }

    emitter.EmitSprt({kRodPosX, kRodPosY, 0.0f}, {kRodSizeW, kRodSizeH}, {0.0f, 0.0f}, {1.0f, 1.0f}, atlas_texture_id,
                     kRodOtZ, kLayerRod);
    emitter.EmitSprt({m_lure_x * kWorldSpanX - kWorldOffsetX, -m_lure_depth * kWorldDepthScale, 0.0f},
                     {kLureSize, kLureSize}, {0.0f, 0.0f}, {1.0f, 1.0f}, atlas_texture_id, kLureOtZ, kLayerLure, kLureR,
                     kLureG, kLureB);
    emitter.EmitSprt({0.0f, kTensionGaugeY, 0.0f}, {kGaugeBaseW + m_tension * kGaugeSpanW, kTensionGaugeH},
                     {0.0f, 0.0f}, {1.0f, 1.0f}, atlas_texture_id, kTensionOtZ, kLayerGauge,
                     m_tension > kDangerTension ? kDangerR : kSafeR, m_tension > kDangerTension ? kDangerG : kSafeG,
                     kGaugeB);
    emitter.EmitSprt({0.0f, kTechGaugeY, 0.0f}, {kGaugeBaseW + m_tech_meter * kGaugeSpanW, kTechGaugeH}, {0.0f, 0.0f},
                     {1.0f, 1.0f}, atlas_texture_id, kTechOtZ, kLayerGauge, kTechR, kTechG, kTechB);
    stats.sprites_emitted += kFixedHudSprites;

    return stats;
}

} // namespace bof3::minigames
