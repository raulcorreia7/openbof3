#include <bof3/systems/field/fishing_controller.hpp>
#include <bof3/systems/field/shop_controller.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <numbers>
#include <string>

namespace bof3::field {
namespace {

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

void HydrateManilloTrades(const sim::PrototypeDb& db, std::vector<ManilloTradeDef>& trades) {
    for (const auto& id : db.Ids("manillo")) {
        const auto* rec = db.find("manillo", id);
        if (rec == nullptr) continue;
        ManilloTradeDef trade{};
        trade.id = ParseU32(rec->id, 0u);
        trade.item_id = bof3::core::CatalogView::ReadU32(*rec, "item", 0u);
        trade.category = bof3::core::CatalogView::ReadU32(*rec, "category", 0u);
        trade.coin_cost =
            bof3::core::CatalogView::ReadU32(*rec, "coins", kDefaultCoinBase + trade.id * kDefaultCoinPerTrade);
        for (const auto& [k, v] : rec->numbers) {
            if (!k.starts_with("fish_") || v <= 0.0) continue;
            const u32 fish_id = ParseU32(StrView{k}.substr(kFishPrefixLen), 0u);
            if (fish_id >= kFirstFishId) trade.fish_cost.push_back({fish_id, static_cast<u32>(std::llround(v))});
        }
        std::ranges::sort(trade.fish_cost, {}, &ManilloCostEntry::fish_id);
        trades.push_back(std::move(trade));
    }
}

void HydrateFishingSpots(const sim::PrototypeDb& db, std::vector<FishingSpotDef>& spots) {
    for (const auto& id : db.Ids("fishing_spot")) {
        const auto* rec = db.find("fishing_spot", id);
        if (rec == nullptr) continue;
        FishingSpotDef spot{};
        spot.index = ParseU32(rec->id, 0u);
        for (const auto& [k, v] : rec->numbers) {
            if (!k.starts_with("fish_") || v <= 0.0) continue;
            const u32 fish_id = ParseU32(StrView{k}.substr(kFishPrefixLen), 0u);
            if (fish_id >= kFirstFishId) spot.stock.emplace_back(fish_id, static_cast<u32>(std::llround(v)));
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
    HydrateManilloTrades(*db, m_trades);
    HydrateFishingSpots(*db, m_spots);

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

FishingPersistentState FishingController::ExportState() const {
    return FishingPersistentState{
        .record_cm = m_record_cm,
        .fish_bag = m_fish_bag,
        .total_points = m_total_points,
        .coins = m_coins,
        .snaps = m_snaps,
        .escapes = m_escapes,
        .trades_completed = m_trades_completed,
        .selected_rod_id = m_selected_rod_id,
        .selected_lure_id = m_selected_lure_id,
    };
}

void FishingController::ImportState(const FishingPersistentState& state) {
    m_record_cm = state.record_cm;
    m_fish_bag = state.fish_bag;
    m_total_points = state.total_points;
    m_coins = state.coins;
    m_snaps = state.snaps;
    m_escapes = state.escapes;
    m_trades_completed = state.trades_completed;
    if (state.selected_rod_id >= kFirstRodId) m_selected_rod_id = state.selected_rod_id;
    if (state.selected_lure_id >= kFirstLureId) m_selected_lure_id = state.selected_lure_id;
}

void FishingController::SyncFromInventory(const party::Inventory& inventory) {
    constexpr u32 kLastFishId = 86u;
    for (u32 fid = kFirstFishId; fid <= kLastFishId; ++fid) {
        const i64 inv_count = party::StackCount(inventory, menu::ShopController::ItemStackId(0u, fid));
        if (inv_count <= 0) continue;
        const auto inv_u32 = static_cast<u32>(inv_count);
        auto it = std::ranges::find_if(m_fish_bag, [fid](const auto& e) { return e.first == fid; });
        if (it != m_fish_bag.end()) {
            it->second = std::max(it->second, inv_u32);
        } else {
            m_fish_bag.emplace_back(fid, inv_u32);
        }
    }
    const i64 inv_coins = party::StackCount(inventory, menu::ShopController::ItemStackId(0u, kManilloCoinItemId));
    if (inv_coins > 0) m_coins = std::max(m_coins, static_cast<u32>(inv_coins));
}

std::vector<u32> FishingController::ActiveSpotTradeIds() const {
    if (const auto* spot = FindSpot(m_active_spot); spot != nullptr && !spot->trade_ids.empty()) {
        return spot->trade_ids;
    }
    std::vector<u32> out{};
    out.reserve(m_trades.size());
    for (const auto& t : m_trades) out.push_back(t.id);
    return out;
}

bool FishingController::PurchaseManilloTrade(u32 trade_id, party::Inventory* inventory, bool use_coins) {
    const auto* trade = FindTrade(trade_id);
    if (trade == nullptr) return false;

    if (use_coins) {
        if (m_coins < trade->coin_cost) return false;
        m_coins -= trade->coin_cost;
        if (inventory != nullptr) {
            (void)party::RemoveStack(*inventory, menu::ShopController::ItemStackId(0u, kManilloCoinItemId),
                                     static_cast<i64>(trade->coin_cost));
        }
    } else {
        for (const auto& ing : trade->fish_cost) {
            const u32 bag_have = BagCount(ing.fish_id);
            const i64 inv_have = inventory != nullptr
                                     ? party::StackCount(*inventory, menu::ShopController::ItemStackId(0u, ing.fish_id))
                                     : 0;
            if (std::max<i64>(static_cast<i64>(bag_have), inv_have) < static_cast<i64>(ing.quantity)) return false;
        }
        for (const auto& ing : trade->fish_cost) {
            auto it = std::ranges::find_if(m_fish_bag, [id = ing.fish_id](const auto& e) { return e.first == id; });
            if (it != m_fish_bag.end()) {
                it->second = it->second > ing.quantity ? (it->second - ing.quantity) : 0u;
            }
            if (inventory != nullptr) {
                (void)party::RemoveStack(*inventory, menu::ShopController::ItemStackId(0u, ing.fish_id),
                                         static_cast<i64>(ing.quantity));
            }
        }
    }

    if (inventory != nullptr) {
        (void)party::AddStack(*inventory, menu::ShopController::ItemStackId(trade->category, trade->item_id), 1);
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

void FishingController::GrantFish(u32 fish_id, u32 quantity) {
    auto it = std::ranges::find_if(m_fish_bag, [fish_id](const auto& e) { return e.first == fish_id; });
    if (it != m_fish_bag.end()) {
        it->second += quantity;
    } else {
        m_fish_bag.emplace_back(fish_id, quantity);
    }
}

u32 FishingController::RecordCm(u32 fish_id) const noexcept {
    const auto it = std::ranges::find_if(m_record_cm, [fish_id](const auto& e) { return e.first == fish_id; });
    return it != m_record_cm.end() ? it->second : 0u;
}

u32 FishingController::BagCount(u32 fish_id) const noexcept {
    const auto it = std::ranges::find_if(m_fish_bag, [fish_id](const auto& e) { return e.first == fish_id; });
    return it != m_fish_bag.end() ? it->second : 0u;
}

FishingRenderStats FishingController::Render(story::PsxPrimEmitter& emitter, u64 atlas_texture_id) const {
    FishingRenderStats stats{};
    emitter.BeginFrame();

    const std::array<story::PsxVertex, 4> water{{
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
            const std::array<story::PsxVertex, 4> seg{{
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

} // namespace bof3::field
