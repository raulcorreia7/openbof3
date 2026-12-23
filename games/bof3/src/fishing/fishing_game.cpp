#include "fishing/fishing_game.hpp"

#include "scripting/formula_bridge.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <string>

namespace bof3::fishing {

namespace {

constexpr f32 kMinCastPower = 0.05f;
constexpr f32 kMaxCastPower = 1.0f;
constexpr f32 kCastOscSpeed = 1.15f;
constexpr f32 kMaxRodRangeMeters = 40.0f;
constexpr f32 kSnapTension = 1.0f;
constexpr f32 kTensionOvershoot = 0.05f;
constexpr f32 kSlackEscapeSeconds = 3.5f;
constexpr f32 kStrikeDistance = 0.14f;
constexpr f32 kStrikeInterest = 0.85f;
constexpr f32 kTechWindowSeconds = 0.9f;
constexpr u32 kTechCount = 4u;
constexpr usize kFishLureSlots = 6u;
constexpr usize kSpotTradeSlots = 10u;
constexpr u32 kRankThresholdAmateur = 50u;
constexpr u32 kRankThresholdSkilled = 180u;
constexpr u32 kRankThresholdExpert = 450u;
constexpr u32 kRankThresholdMaster = 900u;
constexpr u32 kRankThresholdLegend = 1600u;
constexpr usize kFishKeyPrefixLen = 5u;
constexpr u32 kQuadLastVertexOffset = 3u;
constexpr u32 kMinFishMaxCm = 10u;
constexpr u32 kMinFishAvgCm = 5u;
constexpr u32 kAvgCmNumerator = 6u;
constexpr u32 kAvgCmDenominator = 10u;
constexpr f32 kDefaultRodScaleDivisor = 24.0f;
constexpr f32 kMaxCastAimDeg = 45.0f;
constexpr f32 kCastLureDepthScale = 0.45f;
constexpr u32 kMaxTechStreak = 8u;
constexpr f32 kMaxTechRhythmBonus = 0.65f;
constexpr f32 kRhythmHitBonus = 0.14f;
constexpr f32 kRhythmBaseBonus = 0.07f;
constexpr f32 kTechTugPerLevel = 0.025f;
constexpr f32 kMinLureX = 0.08f;
constexpr f32 kTechDepthEvenDelta = 0.06f;
constexpr f32 kTechDepthOddDelta = -0.05f;
constexpr f32 kMinLureDepth = 0.1f;
constexpr f32 kMaxLureDepth = 0.95f;
constexpr f32 kFallbackRodStrength = 12.0f;
constexpr f32 kMinEffectiveRodStrength = 6.0f;
constexpr f32 kStaminaFactorBase = 0.35f;
constexpr f32 kStaminaFactorScale = 0.65f;
constexpr f32 kSlackTensionDecay = 0.95f;
constexpr f32 kSlackStaminaRecover = 0.06f;
constexpr f32 kFastReelRate = 1.05f;
constexpr f32 kSlowReelRate = 0.45f;
constexpr f32 kReelLoadNumerator = 18.0f;
constexpr f32 kFastStaminaDrain = 0.28f;
constexpr f32 kSlowStaminaDrain = 0.14f;
constexpr f32 kFastPullMeters = 6.8f;
constexpr f32 kSlowPullMeters = 3.2f;
constexpr f32 kPullStaminaBase = 1.25f;
constexpr f32 kPullStaminaScale = 0.55f;
constexpr f32 kMinTensionForSlack = 0.05f;
constexpr f32 kAimSpeedDegPerSec = 40.0f;
constexpr f32 kTechBonusDecay = 0.12f;
constexpr f32 kFallbackLureMatch = 0.4f;
constexpr f32 kMinHookedDistance = 4.0f;
constexpr f32 kHookInitialTension = 0.28f;
constexpr f32 kMinLureRecallX = 0.05f;
constexpr f32 kInterestAcquireDist = 0.7f;
constexpr f32 kInterestGainScale = 0.65f;
constexpr f32 kInterestDecayRate = 0.1f;
constexpr f32 kApproachInterest = 0.45f;
constexpr f32 kApproachSpeedBase = 0.28f;
constexpr f32 kApproachSpeedScale = 0.35f;
constexpr f32 kCuriousInterest = 0.15f;
constexpr f32 kCuriousSpeed = 0.08f;
constexpr f32 kCruiseSpeed = 0.06f;
constexpr f32 kTargetArriveEpsilon = 0.05f;
constexpr f32 kNoLureMatch = 0.25f;
constexpr f32 kLureMatchBase = 0.35f;
constexpr f32 kLureMatchPerLevel = 0.12f;
constexpr f32 kLureMatchMax = 0.8f;
constexpr u32 kMaxSpawnPerSpecies = 4u;
constexpr f64 kSpawnXBase = 0.25;
constexpr f64 kSpawnXSpan = 0.65;
constexpr f64 kSpawnDepthBase = 0.2;
constexpr f64 kSpawnDepthSpan = 0.65;
constexpr f64 kSpawnTargetBase = 0.15;
constexpr f64 kSpawnTargetSpan = 0.75;
constexpr u32 kRankAmateur = 1u;
constexpr u32 kRankSkilled = 2u;
constexpr u32 kRankExpert = 3u;
constexpr u32 kRankMaster = 4u;
constexpr u32 kRankLegend = 5u;
constexpr f32 kWaterHalfW = 10.0f;
constexpr f32 kWaterHalfD = 6.0f;
constexpr f32 kArcMinPower = 0.15f;
constexpr f32 kArcReachScale = 8.0f;
constexpr f32 kDegToRadDivisor = 180.0f;
constexpr f32 kArcPeakHeight = 2.5f;
constexpr f32 kArcThickness = 0.08f;
constexpr f32 kSpriteXBase = 0.15f;
constexpr f32 kSpriteXSpan = 0.72f;
constexpr f32 kSpriteYBase = 0.25f;
constexpr f32 kSpriteYSpan = 0.55f;
constexpr f32 kFishBaseSize = 0.03f;
constexpr f32 kFishSizePerCm = 0.0005f;
constexpr f32 kFishMaxSize = 0.09f;
constexpr f32 kFishWidthScale = 1.4f;
constexpr f32 kFishHeightScale = 0.7f;
constexpr f32 kGaugeDangerThreshold = 0.78f;
constexpr f32 kGaugeY = 0.90f;
constexpr f32 kGaugeMinW = 0.02f;
constexpr f32 kGaugeMaxW = 0.40f;
constexpr f32 kGaugeH = 0.035f;
constexpr u32 kLayerFish = 3u;
constexpr u32 kLayerRod = 4u;
constexpr u32 kLayerLure = 5u;
constexpr u32 kLayerGauge = 6u;
constexpr openbof::ColorRGBA kRodColor{0.80f, 0.62f, 0.35f, 1.0f};
constexpr openbof::ColorRGBA kLureColor{1.0f, 0.85f, 0.25f, 1.0f};
constexpr openbof::ColorRGBA kStrikeFishColor{1.0f, 0.35f, 0.25f, 1.0f};
constexpr openbof::ColorRGBA kCruiseFishColor{0.20f, 0.55f, 0.75f, 0.90f};
constexpr openbof::ColorRGBA kGaugeDangerColor{0.95f, 0.25f, 0.20f, 1.0f};
constexpr openbof::ColorRGBA kGaugeSafeColor{0.25f, 0.88f, 0.45f, 1.0f};
constexpr Vec3 kRodSpritePos{0.12f, 0.62f, 0.0f};
constexpr Vec2 kRodSpriteSize{0.16f, 0.04f};
constexpr Vec2 kLureSpriteSize{0.03f, 0.03f};

[[nodiscard]] u32 ParseId(StrView text, u32 fallback) noexcept {
    u32 value = fallback;
    const char* begin = text.data();
    const char* end = begin + text.size();
    const auto res = std::from_chars(begin, end, value);
    return res.ec == std::errc{} ? value : fallback;
}

[[nodiscard]] u32 NumberOr(const sim::PrototypeRecord& rec, StrView key, u32 fallback = 0u) noexcept {
    const auto it = rec.numbers.find(Str{key});
    if (it == rec.numbers.end() || it->second < 0.0) return fallback;
    return static_cast<u32>(std::llround(it->second));
}

[[nodiscard]] u32 ParseFishKeyId(StrView key) noexcept {
    if (!key.starts_with("fish_")) return 0u;
    return ParseId(key.substr(kFishKeyPrefixLen), 0u);
}

void PushQuad(FishingRenderBatch& out, Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3, openbof::ColorRGBA col) {
    const u32 base = static_cast<u32>(out.vertices.size());
    constexpr openbof::Float3 kNormal{0.0f, 1.0f, 0.0f};
    out.vertices.push_back({{p0.x, p0.y, p0.z}, {0.0f, 0.0f}, col, kNormal});
    out.vertices.push_back({{p1.x, p1.y, p1.z}, {1.0f, 0.0f}, col, kNormal});
    out.vertices.push_back({{p2.x, p2.y, p2.z}, {1.0f, 1.0f}, col, kNormal});
    out.vertices.push_back({{p3.x, p3.y, p3.z}, {0.0f, 1.0f}, col, kNormal});
    out.indices.push_back(base + 0u);
    out.indices.push_back(base + 1u);
    out.indices.push_back(base + 2u);
    out.indices.push_back(base + 0u);
    out.indices.push_back(base + 2u);
    out.indices.push_back(base + kQuadLastVertexOffset);
}

[[nodiscard]] f32 ClampUnit(f32 v) noexcept {
    return std::clamp(v, 0.0f, 1.0f);
}

} // namespace

void FishingGame::Reset(u64 seed) {
    m_rng.Reseed(seed);
    m_state = FishingState::SpotSelect;
    m_active_spot = 0u;
    if (!m_rods.empty()) m_selected_rod_id = m_rods.front().id;
    if (!m_lures.empty()) m_selected_lure_id = m_lures.front().id;
    m_shop_cursor = 0u;
    m_cast_power = 0.5f;
    m_cast_dir = 1.0f;
    m_cast_aim_deg = 0.0f;
    m_cast_distance = 0.0f;
    m_lure_x = 0.0f;
    m_lure_depth = kDefaultLureDepth;
    m_tech_timer = 0.0f;
    m_tech_rhythm_bonus = 0.0f;
    m_last_tech = 0u;
    m_tech_streak = 0u;
    m_hooked_fish_id = 0u;
    m_hooked_size_cm = 0u;
    m_hooked_distance = 0.0f;
    m_hooked_stamina = 1.0f;
    m_tension = 0.0f;
    m_slack_timer = 0.0f;
    m_total_points = 0u;
    m_snaps_count = 0u;
    m_escapes_count = 0u;
    m_trades_completed = 0u;
    m_last_catch = {};
    m_active_fish.clear();
    m_record_cm.clear();
    m_fish_bag.clear();
}

void FishingGame::LoadFromContent(const GameContent& content) {
    LoadFromCatalog(content.catalog);
}

void FishingGame::LoadFromCatalog(const sim::PrototypeDb& catalog) {
    if (catalog.Count("fish") > 0u) LoadSpecies(catalog);
    if (catalog.Count("rod") > 0u) LoadRods(catalog);
    if (catalog.Count("lure") > 0u) LoadLures(catalog);
    if (catalog.Count("manillo") > 0u) LoadTrades(catalog);
    if (catalog.Count("fishing_spot") > 0u) LoadSpots(catalog);
    if (!m_rods.empty() && FindRod(m_selected_rod_id) == nullptr) m_selected_rod_id = m_rods.front().id;
    if (!m_lures.empty() && FindLure(m_selected_lure_id) == nullptr) m_selected_lure_id = m_lures.front().id;
}

void FishingGame::LoadSpecies(const sim::PrototypeDb& catalog) {
    m_species.clear();
    const auto ids = catalog.Ids("fish");
    m_species.reserve(ids.size());
    for (const auto& id_str : ids) {
        const auto* rec = catalog.find("fish", id_str);
        if (rec == nullptr) continue;
        FishSpecies spec{};
        spec.id = ParseId(id_str, kFirstFishId);
        spec.max_cm = std::max<u32>(kMinFishMaxCm, NumberOr(*rec, "max_cm", kDefaultFishMaxCm));
        spec.avg_cm =
            std::max<u32>(kMinFishAvgCm, NumberOr(*rec, "avg_cm", spec.max_cm * kAvgCmNumerator / kAvgCmDenominator));
        spec.points = NumberOr(*rec, "points", kDefaultFishPoints);
        for (usize slot = 0u; slot < kFishLureSlots; ++slot) {
            const Str key = "lure_" + std::to_string(slot);
            if (rec->numbers.contains(key)) {
                spec.preferred_lures.push_back(NumberOr(*rec, key, 0u));
            }
        }
        m_species.push_back(std::move(spec));
    }
    std::ranges::sort(m_species, [](const FishSpecies& a, const FishSpecies& b) { return a.id < b.id; });
}

void FishingGame::LoadRods(const sim::PrototypeDb& catalog) {
    m_rods.clear();
    const auto ids = catalog.Ids("rod");
    m_rods.reserve(ids.size());
    for (const auto& id_str : ids) {
        const auto* rec = catalog.find("rod", id_str);
        if (rec == nullptr) continue;
        m_rods.push_back(RodSpec{
            .id = ParseId(id_str, kFirstRodId),
            .range = std::max<u32>(1u, NumberOr(*rec, "range", kDefaultRodRange)),
            .strength = std::max<u32>(1u, NumberOr(*rec, "strength", kDefaultRodStrength)),
        });
    }
    std::ranges::sort(m_rods, [](const RodSpec& a, const RodSpec& b) { return a.id < b.id; });
}

void FishingGame::LoadLures(const sim::PrototypeDb& catalog) {
    m_lures.clear();
    const auto ids = catalog.Ids("lure");
    m_lures.reserve(ids.size());
    for (const auto& id_str : ids) {
        const auto* rec = catalog.find("lure", id_str);
        if (rec == nullptr) continue;
        m_lures.push_back(LureSpec{
            .id = ParseId(id_str, kFirstLureId),
            .family = NumberOr(*rec, "family", 0u),
            .level = std::max<u32>(1u, NumberOr(*rec, "level", 1u)),
        });
    }
    std::ranges::sort(m_lures, [](const LureSpec& a, const LureSpec& b) { return a.id < b.id; });
}

void FishingGame::LoadTrades(const sim::PrototypeDb& catalog) {
    m_trades.clear();
    const auto ids = catalog.Ids("manillo");
    m_trades.reserve(ids.size());
    for (const auto& id_str : ids) {
        const auto* rec = catalog.find("manillo", id_str);
        if (rec == nullptr) continue;
        ManilloTrade trade{};
        trade.id = ParseId(id_str, 0u);
        trade.item_id = NumberOr(*rec, "item", 0u);
        trade.category = NumberOr(*rec, "category", 0u);
        for (const auto& [key, val] : rec->numbers) {
            const u32 fish_id = ParseFishKeyId(key);
            if (fish_id != 0u && val > 0.0) {
                trade.cost.push_back(
                    ManilloIngredient{.fish_id = fish_id, .quantity = static_cast<u32>(std::llround(val))});
            }
        }
        std::ranges::sort(trade.cost,
                          [](const ManilloIngredient& a, const ManilloIngredient& b) { return a.fish_id < b.fish_id; });
        m_trades.push_back(std::move(trade));
    }
    std::ranges::sort(m_trades, [](const ManilloTrade& a, const ManilloTrade& b) { return a.id < b.id; });
}

void FishingGame::LoadSpots(const sim::PrototypeDb& catalog) {
    m_spots.clear();
    const auto ids = catalog.Ids("fishing_spot");
    m_spots.reserve(ids.size());
    for (const auto& id_str : ids) {
        const auto* rec = catalog.find("fishing_spot", id_str);
        if (rec == nullptr) continue;
        FishingSpot spot{};
        spot.index = ParseId(id_str, 0u);
        for (const auto& [key, val] : rec->numbers) {
            const u32 fish_id = ParseFishKeyId(key);
            if (fish_id != 0u && val > 0.0) {
                spot.stock.push_back(
                    SpotFishEntry{.fish_id = fish_id, .population = static_cast<u32>(std::llround(val))});
            }
        }
        for (usize slot = 0u; slot < kSpotTradeSlots; ++slot) {
            const Str key = "trade_" + std::to_string(slot);
            if (rec->numbers.contains(key)) {
                spot.trade_ids.push_back(NumberOr(*rec, key, 0u));
            }
        }
        std::ranges::sort(spot.stock,
                          [](const SpotFishEntry& a, const SpotFishEntry& b) { return a.fish_id < b.fish_id; });
        m_spots.push_back(std::move(spot));
    }
    std::ranges::sort(m_spots, [](const FishingSpot& a, const FishingSpot& b) { return a.index < b.index; });
}

bool FishingGame::EnterSpot(u32 spot_index) {
    if (FindSpot(spot_index) == nullptr) return false;
    m_active_spot = spot_index;
    SpawnSpotFish(spot_index);
    m_state = FishingState::TackleSelect;
    m_tension = 0.0f;
    m_slack_timer = 0.0f;
    return true;
}

bool FishingGame::SelectTackle(u32 rod_id, u32 lure_id) {
    if (FindRod(rod_id) == nullptr || FindLure(lure_id) == nullptr) return false;
    m_selected_rod_id = rod_id;
    m_selected_lure_id = lure_id;
    m_state = FishingState::CastRadar;
    m_cast_power = 0.5f;
    m_cast_dir = 1.0f;
    return true;
}

bool FishingGame::BeginCast(f32 power_norm, f32 aim_deg) {
    if (m_state != FishingState::CastRadar && m_state != FishingState::TackleSelect) return false;
    const RodSpec* rod = FindRod(m_selected_rod_id);
    const f32 rod_scale = rod != nullptr ? (static_cast<f32>(rod->range) / kDefaultRodScaleDivisor) : 1.0f;
    m_cast_power = std::clamp(power_norm, kMinCastPower, kMaxCastPower);
    m_cast_aim_deg = std::clamp(aim_deg, -kMaxCastAimDeg, kMaxCastAimDeg);
    m_cast_distance = std::clamp(m_cast_power * kMaxRodRangeMeters * rod_scale, 2.0f, kMaxRodRangeMeters);
    m_lure_x = m_cast_distance / kMaxRodRangeMeters;
    m_lure_depth = kDefaultLureDepth + kCastLureDepthScale * m_cast_power;
    m_tech_timer = 0.0f;
    m_tech_rhythm_bonus = 0.0f;
    m_last_tech = 0u;
    m_tech_streak = 0u;
    if (m_active_fish.empty()) SpawnSpotFish(m_active_spot);
    m_state = FishingState::UnderwaterWait;
    return true;
}

void FishingGame::TriggerTech(u8 tech) {
    if (m_state != FishingState::UnderwaterWait || tech < 1u || tech > kTechCount) return;
    const bool rhythm_hit = m_tech_timer > 0.0f && m_tech_timer < kTechWindowSeconds && tech != m_last_tech;
    if (rhythm_hit) {
        m_tech_streak = static_cast<u8>(std::min<u32>(m_tech_streak + 1u, kMaxTechStreak));
        m_tech_rhythm_bonus = std::min(kMaxTechRhythmBonus, m_tech_rhythm_bonus + kRhythmHitBonus);
    } else {
        m_tech_streak = 1u;
        m_tech_rhythm_bonus = std::min(kMaxTechRhythmBonus, m_tech_rhythm_bonus + kRhythmBaseBonus);
    }
    m_last_tech = tech;
    m_tech_timer = kTechWindowSeconds;
    const f32 tug = kTechTugPerLevel * static_cast<f32>(tech);
    m_lure_x = std::max(kMinLureX, m_lure_x - tug);
    m_lure_depth = std::clamp(m_lure_depth + (tech % 2u == 0u ? kTechDepthEvenDelta : kTechDepthOddDelta),
                              kMinLureDepth, kMaxLureDepth);
}

bool FishingGame::ReelStep(f32 dt, bool fast_reel, bool slack_release, sim::EventBus* events, AudioCueRing* cues,
                           const sim::RulePipelineRegistry* rules) {
    if (m_state != FishingState::HookedReel) return false;
    const f32 step = std::max(dt, 0.0f);
    const RodSpec* rod = FindRod(m_selected_rod_id);
    const f32 rod_strength = rod != nullptr ? static_cast<f32>(rod->strength) : kFallbackRodStrength;
    const f32 stamina_factor = kStaminaFactorBase + kStaminaFactorScale * m_hooked_stamina;

    if (slack_release) {
        m_tension = std::max(0.0f, m_tension - kSlackTensionDecay * step);
        m_hooked_stamina = std::min(1.0f, m_hooked_stamina + kSlackStaminaRecover * step);
        m_slack_timer += step;
    } else {
        const f32 reel_rate = fast_reel ? kFastReelRate : kSlowReelRate;
        const f32 base_load =
            (reel_rate * stamina_factor) * (kReelLoadNumerator / std::max(rod_strength, kMinEffectiveRodStrength));
        const f32 load = static_cast<f32>(scripting::EvaluateFishingTension(
            rules, static_cast<f64>(base_load), m_hooked_fish_id, static_cast<f64>(m_tension), fast_reel));
        m_tension = std::clamp(m_tension + load * step, 0.0f, kSnapTension + kTensionOvershoot);
        m_hooked_stamina =
            std::max(0.0f, m_hooked_stamina - (fast_reel ? kFastStaminaDrain : kSlowStaminaDrain) * step);
        const f32 pull_meters =
            (fast_reel ? kFastPullMeters : kSlowPullMeters) * (kPullStaminaBase - kPullStaminaScale * m_hooked_stamina);
        m_hooked_distance = std::max(0.0f, m_hooked_distance - pull_meters * step);
        m_slack_timer = m_tension < kMinTensionForSlack ? (m_slack_timer + step) : 0.0f;
    }

    if (m_tension >= kSnapTension) {
        FailCatch(true, cues);
        return false;
    }
    if (m_slack_timer >= kSlackEscapeSeconds) {
        FailCatch(false, cues);
        return false;
    }
    if (m_hooked_distance <= 0.0f) {
        CompleteCatch(events, cues);
        return true;
    }
    return true;
}

void FishingGame::OpenManilloShop() noexcept {
    m_state = FishingState::ManilloShop;
    m_shop_cursor = 0u;
}

void FishingGame::CloseManilloShop() noexcept {
    if (m_state == FishingState::ManilloShop) m_state = FishingState::TackleSelect;
}

void FishingGame::DismissCatchCard() noexcept {
    if (m_state == FishingState::CatchCard) m_state = FishingState::CastRadar;
}

bool FishingGame::ExchangeTrade(u32 trade_id, systems::Inventory* inventory, AudioCueRing* cues) {
    const ManilloTrade* trade = FindTrade(trade_id);
    if (trade == nullptr) return false;
    for (const auto& ing : trade->cost) {
        if (BagCount(ing.fish_id) < ing.quantity) {
            EmitAudioCue(nullptr, cues, AudioCueKind::ShopInsufficient, trade_id);
            return false;
        }
    }
    for (const auto& ing : trade->cost) {
        m_fish_bag[ing.fish_id] -= ing.quantity;
    }
    if (inventory != nullptr) {
        const Str item_key = "item_" + std::to_string(trade->item_id);
        (void)systems::AddStack(*inventory, core::StrID{item_key}, 1);
    }
    ++m_trades_completed;
    EmitAudioCue(nullptr, cues, AudioCueKind::ShopBuy, trade_id);
    return true;
}

void FishingGame::Step(const FishingInput& input, f32 dt, sim::EventBus* events, AudioCueRing* cues,
                       const sim::RulePipelineRegistry* rules) {
    if (input.open_shop && m_state != FishingState::HookedReel) {
        OpenManilloShop();
        return;
    }
    switch (m_state) {
    case FishingState::SpotSelect:
        StepSpotSelect(input);
        break;
    case FishingState::TackleSelect:
        StepTackleSelect(input);
        break;
    case FishingState::CastRadar:
        StepCastRadar(input, dt);
        break;
    case FishingState::UnderwaterWait:
        StepUnderwater(input, dt, events, cues);
        break;
    case FishingState::HookedReel:
        StepHooked(input, dt, events, cues, rules);
        break;
    case FishingState::CatchCard:
        StepCatchCard(input);
        break;
    case FishingState::ManilloShop:
        StepManilloShop(input, cues);
        break;
    }
}

void FishingGame::StepSpotSelect(const FishingInput& input) {
    if (m_spots.empty()) return;
    if ((input.pressed_mask & openbof::kInputRight) != 0u) {
        m_active_spot = m_spots[(m_active_spot + 1u) % m_spots.size()].index;
    } else if ((input.pressed_mask & openbof::kInputLeft) != 0u) {
        m_active_spot = (m_active_spot == 0u ? m_spots.back().index : m_active_spot - 1u);
    }
    if ((input.pressed_mask & openbof::kInputConfirm) != 0u) {
        (void)EnterSpot(m_active_spot);
    }
}

void FishingGame::StepTackleSelect(const FishingInput& input) {
    if (input.exit_requested || (input.pressed_mask & openbof::kInputCancel) != 0u) {
        m_state = FishingState::SpotSelect;
        return;
    }
    if ((input.pressed_mask & openbof::kInputConfirm) != 0u) {
        (void)SelectTackle(m_selected_rod_id, m_selected_lure_id);
    }
}

void FishingGame::StepCastRadar(const FishingInput& input, f32 dt) {
    if ((input.pressed_mask & openbof::kInputCancel) != 0u) {
        m_state = FishingState::TackleSelect;
        return;
    }
    m_cast_power += m_cast_dir * kCastOscSpeed * std::max(dt, 0.0f);
    if (m_cast_power >= kMaxCastPower) {
        m_cast_power = kMaxCastPower;
        m_cast_dir = -1.0f;
    } else if (m_cast_power <= kMinCastPower) {
        m_cast_power = kMinCastPower;
        m_cast_dir = 1.0f;
    }
    m_cast_aim_deg =
        std::clamp(m_cast_aim_deg + input.axis_x * kAimSpeedDegPerSec * dt, -kMaxCastAimDeg, kMaxCastAimDeg);
    if ((input.pressed_mask & openbof::kInputConfirm) != 0u) {
        (void)BeginCast(m_cast_power, m_cast_aim_deg);
    }
}

void FishingGame::StepUnderwater(const FishingInput& input, f32 dt, sim::EventBus* events, AudioCueRing* cues) {
    if ((input.pressed_mask & openbof::kInputCancel) != 0u) {
        m_state = FishingState::CastRadar;
        return;
    }
    if (input.tech >= 1u && input.tech <= kTechCount) TriggerTech(input.tech);
    if (m_tech_timer > 0.0f) {
        m_tech_timer = std::max(0.0f, m_tech_timer - dt);
    } else {
        m_tech_rhythm_bonus = std::max(0.0f, m_tech_rhythm_bonus - kTechBonusDecay * dt);
    }
    for (auto& fish : m_active_fish) {
        const FishSpecies* spec = FindSpecies(fish.fish_id);
        const f32 lure_match = spec != nullptr ? ComputeLureMatch(*spec) : kFallbackLureMatch;
        AdvanceFishAI(fish, std::max(dt, 0.0f), lure_match, m_tech_rhythm_bonus);
        if (fish.mood == FishMood::Strike) {
            m_hooked_fish_id = fish.fish_id;
            m_hooked_size_cm = fish.size_cm;
            m_hooked_distance = std::max(kMinHookedDistance, m_lure_x * kMaxRodRangeMeters);
            m_hooked_stamina = 1.0f;
            m_tension = kHookInitialTension;
            m_slack_timer = 0.0f;
            m_state = FishingState::HookedReel;
            EmitAudioCue(events, cues, AudioCueKind::CritHit, fish.fish_id);
            if (events != nullptr) events->Emit<FishHooked>(fish.fish_id, m_active_spot);
            return;
        }
    }
    if (m_lure_x <= kMinLureRecallX) m_state = FishingState::CastRadar;
}

void FishingGame::StepHooked(const FishingInput& input, f32 dt, sim::EventBus* events, AudioCueRing* cues,
                             const sim::RulePipelineRegistry* rules) {
    const bool fast = (input.held_mask & openbof::kInputConfirm) != 0u;
    const bool slack = (input.held_mask & openbof::kInputCancel) != 0u;
    (void)ReelStep(dt, fast, slack, events, cues, rules);
}

void FishingGame::StepCatchCard(const FishingInput& input) {
    if ((input.pressed_mask & (openbof::kInputConfirm | openbof::kInputCancel)) != 0u) {
        DismissCatchCard();
    }
}

void FishingGame::StepManilloShop(const FishingInput& input, AudioCueRing* cues) {
    if ((input.pressed_mask & openbof::kInputCancel) != 0u || input.exit_requested) {
        CloseManilloShop();
        return;
    }
    if (m_trades.empty()) return;
    if ((input.pressed_mask & openbof::kInputDown) != 0u) m_shop_cursor = (m_shop_cursor + 1u) % m_trades.size();
    if ((input.pressed_mask & openbof::kInputUp) != 0u) {
        m_shop_cursor = (m_shop_cursor == 0u ? m_trades.size() - 1u : m_shop_cursor - 1u);
    }
    if ((input.pressed_mask & openbof::kInputConfirm) != 0u) {
        (void)ExchangeTrade(m_trades[m_shop_cursor].id, nullptr, cues);
    }
}

void FishingGame::AdvanceFishAI(ActiveFish& fish, f32 dt, f32 lure_match, f32 tech_bonus) {
    const f32 dist = std::abs(fish.x - m_lure_x) + std::abs(fish.depth - m_lure_depth) * 0.5f;
    const f32 attraction = (kStaminaFactorBase + lure_match * kStaminaFactorScale) + tech_bonus;
    if (dist < kInterestAcquireDist) {
        fish.interest = std::min(1.0f, fish.interest + attraction * kInterestGainScale * dt);
    } else {
        fish.interest = std::max(0.0f, fish.interest - kInterestDecayRate * dt);
    }

    if (fish.interest >= kStrikeInterest && dist <= kStrikeDistance) {
        fish.mood = FishMood::Strike;
        return;
    }
    if (fish.interest >= kApproachInterest) {
        fish.mood = FishMood::Approach;
        const f32 move = (kApproachSpeedBase + kApproachSpeedScale * attraction) * dt;
        fish.x += (fish.x < m_lure_x ? move : -move);
        fish.depth += (fish.depth < m_lure_depth ? move * 0.5f : -move * 0.5f);
    } else if (fish.interest >= kCuriousInterest) {
        fish.mood = FishMood::Curious;
        fish.x += (fish.x < m_lure_x ? kCuriousSpeed : -kCuriousSpeed) * dt;
    } else {
        fish.mood = FishMood::Cruise;
        fish.x = ClampUnit(fish.x + (fish.target_x > fish.x ? kCruiseSpeed : -kCruiseSpeed) * dt);
        if (std::abs(fish.x - fish.target_x) < kTargetArriveEpsilon) {
            fish.target_x = static_cast<f32>(m_rng.NextUnit());
        }
    }
}

void FishingGame::CompleteCatch(sim::EventBus* events, AudioCueRing* cues) {
    const FishSpecies* spec = FindSpecies(m_hooked_fish_id);
    const u32 points = spec != nullptr ? spec->points : kDefaultFishPoints;
    const u32 prev_record = RecordCm(m_hooked_fish_id);
    const bool new_record = m_hooked_size_cm > prev_record;
    if (new_record) m_record_cm[m_hooked_fish_id] = m_hooked_size_cm;
    m_fish_bag[m_hooked_fish_id] += 1u;
    m_total_points += points;
    m_last_catch = FishingCatch{
        .fish_id = m_hooked_fish_id,
        .size_cm = m_hooked_size_cm,
        .points = points,
        .new_record = new_record,
        .valid = true,
    };
    m_tension = 0.0f;
    m_slack_timer = 0.0f;
    m_state = FishingState::CatchCard;
    EmitAudioCue(events, cues, AudioCueKind::BattleVictory, m_hooked_fish_id);
    if (events != nullptr) events->Emit<FishCaught>(m_hooked_fish_id, m_hooked_size_cm);
}

void FishingGame::FailCatch(bool snapped, AudioCueRing* cues) {
    if (snapped) {
        ++m_snaps_count;
    } else {
        ++m_escapes_count;
    }
    m_tension = 0.0f;
    m_slack_timer = 0.0f;
    m_hooked_fish_id = 0u;
    m_state = FishingState::CastRadar;
    EmitAudioCue(nullptr, cues, AudioCueKind::SaveLoadFailed, snapped ? 1u : 0u);
}

f32 FishingGame::ComputeLureMatch(const FishSpecies& spec) const noexcept {
    for (const u32 pref : spec.preferred_lures) {
        if (pref == m_selected_lure_id) return 1.0f;
    }
    const LureSpec* lure = FindLure(m_selected_lure_id);
    if (lure == nullptr) return kNoLureMatch;
    return std::clamp(kLureMatchBase + kLureMatchPerLevel * static_cast<f32>(lure->level), kNoLureMatch, kLureMatchMax);
}

void FishingGame::SpawnSpotFish(u32 spot_index) {
    m_active_fish.clear();
    const FishingSpot* spot = FindSpot(spot_index);
    if (spot == nullptr) return;
    for (const auto& entry : spot->stock) {
        const FishSpecies* spec = FindSpecies(entry.fish_id);
        const u32 avg = spec != nullptr ? spec->avg_cm : kDefaultFishAvgCm;
        const u32 max_cm = spec != nullptr ? std::max(avg, spec->max_cm) : kDefaultFishMaxCm;
        const u32 count = std::min<u32>(entry.population, kMaxSpawnPerSpecies);
        for (u32 i = 0u; i < count; ++i) {
            const u32 rolled = avg + static_cast<u32>(m_rng.Range(0u, max_cm - avg));
            const f32 x = static_cast<f32>(kSpawnXBase + kSpawnXSpan * m_rng.NextUnit());
            const f32 depth = static_cast<f32>(kSpawnDepthBase + kSpawnDepthSpan * m_rng.NextUnit());
            m_active_fish.push_back(ActiveFish{
                .fish_id = entry.fish_id,
                .x = x,
                .depth = depth,
                .target_x = static_cast<f32>(kSpawnTargetBase + kSpawnTargetSpan * m_rng.NextUnit()),
                .interest = 0.0f,
                .stamina = 1.0f,
                .max_stamina = 1.0f,
                .size_cm = rolled,
                .mood = FishMood::Cruise,
            });
        }
    }
}

u32 FishingGame::FisherRank() const noexcept {
    if (m_total_points >= kRankThresholdLegend) return kRankLegend;
    if (m_total_points >= kRankThresholdMaster) return kRankMaster;
    if (m_total_points >= kRankThresholdExpert) return kRankExpert;
    if (m_total_points >= kRankThresholdSkilled) return kRankSkilled;
    if (m_total_points >= kRankThresholdAmateur) return kRankAmateur;
    return 0u;
}

u32 FishingGame::RecordCm(u32 fish_id) const noexcept {
    const auto it = m_record_cm.find(fish_id);
    return it != m_record_cm.end() ? it->second : 0u;
}

u32 FishingGame::BagCount(u32 fish_id) const noexcept {
    const auto it = m_fish_bag.find(fish_id);
    return it != m_fish_bag.end() ? it->second : 0u;
}

void FishingGame::GrantFish(u32 fish_id, u32 quantity) noexcept {
    m_fish_bag[fish_id] += quantity;
}

const FishSpecies* FishingGame::FindSpecies(u32 fish_id) const noexcept {
    for (const auto& s : m_species) {
        if (s.id == fish_id) return &s;
    }
    return nullptr;
}

const RodSpec* FishingGame::FindRod(u32 rod_id) const noexcept {
    for (const auto& r : m_rods) {
        if (r.id == rod_id) return &r;
    }
    return nullptr;
}

const LureSpec* FishingGame::FindLure(u32 lure_id) const noexcept {
    for (const auto& l : m_lures) {
        if (l.id == lure_id) return &l;
    }
    return nullptr;
}

const ManilloTrade* FishingGame::FindTrade(u32 trade_id) const noexcept {
    for (const auto& t : m_trades) {
        if (t.id == trade_id) return &t;
    }
    return nullptr;
}

const FishingSpot* FishingGame::FindSpot(u32 spot_index) const noexcept {
    for (const auto& s : m_spots) {
        if (s.index == spot_index) return &s;
    }
    return nullptr;
}

void FishingGame::AppendWaterMesh(FishingRenderBatch& out) {
    const u32 index_start = static_cast<u32>(out.indices.size());
    constexpr openbof::ColorRGBA kWaterCol{0.08f, 0.36f, 0.62f, 0.88f};
    PushQuad(out, {-kWaterHalfW, 0.0f, -kWaterHalfD}, {kWaterHalfW, 0.0f, -kWaterHalfD},
             {kWaterHalfW, 0.0f, kWaterHalfD}, {-kWaterHalfW, 0.0f, kWaterHalfD}, kWaterCol);
    out.meshes.push_back(openbof::MeshDraw{
        out.vertices.data(),
        out.vertices.size(),
        out.indices.data() + index_start,
        out.indices.size() - index_start,
        kWaterTextureId,
        0u,
        1u,
        openbof::kBlendAlpha,
        true,
        false,
        false,
        false,
    });
}

void FishingGame::AppendCastArcMesh(FishingRenderBatch& out) const {
    const u32 index_start = static_cast<u32>(out.indices.size());
    constexpr openbof::ColorRGBA kArcCol{0.95f, 0.92f, 0.60f, 0.95f};
    constexpr usize kSegments = 8u;
    const f32 reach = std::max(kArcMinPower, m_cast_power) * kArcReachScale;
    const f32 aim_rad = m_cast_aim_deg * (math::kPi / kDegToRadDivisor);
    const f32 dir_x = std::cos(aim_rad);
    const f32 dir_z = std::sin(aim_rad);
    for (usize i = 0u; i < kSegments; ++i) {
        const f32 t0 = static_cast<f32>(i) / static_cast<f32>(kSegments);
        const f32 t1 = static_cast<f32>(i + 1u) / static_cast<f32>(kSegments);
        const f32 y0 = std::sin(t0 * math::kPi) * kArcPeakHeight;
        const f32 y1 = std::sin(t1 * math::kPi) * kArcPeakHeight;
        PushQuad(out, {t0 * reach * dir_x, y0, t0 * reach * dir_z}, {t1 * reach * dir_x, y1, t1 * reach * dir_z},
                 {t1 * reach * dir_x, y1 + kArcThickness, t1 * reach * dir_z},
                 {t0 * reach * dir_x, y0 + kArcThickness, t0 * reach * dir_z}, kArcCol);
    }
    out.meshes.push_back(openbof::MeshDraw{
        out.vertices.data(),
        out.vertices.size(),
        out.indices.data() + index_start,
        out.indices.size() - index_start,
        kArcTextureId,
        0u,
        2u,
        openbof::kBlendAdditive,
        true,
        false,
        false,
        false,
    });
}

void FishingGame::AppendSprites(FishingRenderBatch& out, f32) const {
    const auto push_sprite = [&](Vec3 pos, Vec2 size, openbof::ColorRGBA color, u64 tex, u32 layer, bool world_space) {
        out.sprites.push_back(openbof::SpriteDraw{
            {pos.x, pos.y, pos.z},
            {size.x, size.y},
            {0.5f, 0.5f},
            {0.0f, 0.0f},
            {1.0f, 1.0f},
            color,
            tex,
            0u,
            layer,
            openbof::kBlendAlpha,
            world_space,
            false,
            world_space,
            false,
            false,
        });
    };

    // Rod, lure, active fish silhouettes, and normalized tension gauge bar.
    push_sprite(kRodSpritePos, kRodSpriteSize, kRodColor, kRodTextureId, kLayerRod, false);
    push_sprite({kSpriteXBase + m_lure_x * kSpriteXSpan, kSpriteYBase + m_lure_depth * kSpriteYSpan, 0.0f},
                kLureSpriteSize, kLureColor, kLureTextureId, kLayerLure, false);

    for (const auto& fish : m_active_fish) {
        const f32 sx = kSpriteXBase + fish.x * kSpriteXSpan;
        const f32 sy = kSpriteYBase + fish.depth * kSpriteYSpan;
        const f32 size =
            std::clamp(kFishBaseSize + static_cast<f32>(fish.size_cm) * kFishSizePerCm, kFishBaseSize, kFishMaxSize);
        const openbof::ColorRGBA tint = fish.mood == FishMood::Strike ? kStrikeFishColor : kCruiseFishColor;
        push_sprite({sx, sy, 0.0f}, {size * kFishWidthScale, size * kFishHeightScale}, tint, kFishTextureId, kLayerFish,
                    false);
    }

    const f32 gauge_fill = m_state == FishingState::CastRadar ? m_cast_power : m_tension;
    const openbof::ColorRGBA gauge_col = gauge_fill > kGaugeDangerThreshold ? kGaugeDangerColor : kGaugeSafeColor;
    push_sprite({0.5f, kGaugeY, 0.0f}, {std::max(kGaugeMinW, kGaugeMaxW * gauge_fill), kGaugeH}, gauge_col,
                kGaugeTextureId, kLayerGauge, false);
}

void FishingGame::BuildRender(FishingRenderBatch& out, f32 viewport_aspect) const {
    out.Clear();
    AppendWaterMesh(out);
    AppendCastArcMesh(out);
    AppendSprites(out, viewport_aspect);
}

void FishingGame::SubmitRender(const openbof::HostServiceTable* services, FishingRenderBatch& scratch,
                               f32 viewport_aspect) const {
    if (!openbof::SupportsRender(services)) return;
    BuildRender(scratch, viewport_aspect);
    if (!scratch.meshes.empty()) {
        (void)services->render->draw_meshes(services->host, scratch.meshes.data(), scratch.meshes.size());
    }
    if (!scratch.sprites.empty()) {
        (void)services->render->draw_sprites(services->host, scratch.sprites.data(), scratch.sprites.size());
    }
}

} // namespace bof3::fishing
