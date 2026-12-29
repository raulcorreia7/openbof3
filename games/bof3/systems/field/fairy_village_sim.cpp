#include <bof3/systems/core/dispatch_table.hpp>
#include <bof3/systems/field/fairy_village_controller.hpp>
#include <bof3/systems/field/shop_controller.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <format>
#include <limits>
#include <string>

namespace bof3::field {
namespace {

constexpr u32 kInitialRoomSlots = 12u;
constexpr usize kExpeditionLootSlots = 16u;
constexpr u32 kInitialFoodStock = 10u;
constexpr u32 kInitialUnclearedLots = 20u;
constexpr u32 kInitialCasinoCoins = 100u;
constexpr u32 kMaxFairyRollStat = 4u;
constexpr u32 kDefaultExpStatBonus = 10u;
constexpr u32 kExpStatWeight = 4u;
constexpr u32 kExpBaseDaytrip = 65u; // FAIRY_EXPLORE_SUCCESS_NEAR (commu00_00.h)
constexpr u32 kExpBaseNearby = 55u;  // FAIRY_EXPLORE_SUCCESS_MIDDLE (commu00_00.h)
constexpr u32 kExpBaseDistant = 15u; // FAIRY_EXPLORE_SUCCESS_FAR (commu00_00.h)
constexpr u32 kExpMaxChance = 95u;
constexpr u32 kRetailHuntBaseBonus = 3u; // Fairy_UpdateFoodStock: stat + 3
constexpr u32 kRetailFoodStockCap = 99u;
constexpr f32 kMinEnergy = 0.1f;
constexpr f32 kHuntDrain = 0.02f;
constexpr f32 kWorkDrain = 0.03f;
constexpr f32 kIdleRecover = 0.04f;
constexpr u32 kRoomWorkDiv = 4u;
constexpr u32 kMaxRejectionRetries = 64u;
constexpr u32 kMaxGrowBatch = 256u;
constexpr u32 kMaxStepTicks = 4096u;
constexpr usize kMaxActiveExpeditions = 64u;
constexpr usize kCultureThresholdCount = 7u;
constexpr usize kFairyJobDispatchSlots = 12u;

// Retail g_FairyVillage.culture_threshold (commu00/00/fairy_events.c).
constexpr std::array<u32, kCultureThresholdCount> kCultureThresholds{{15u, 18u, 21u, 24u, 27u, 30u, 40u}};

[[nodiscard]] u32 CultureThresholdFor(u32 culture) noexcept {
    const usize idx = std::min<usize>(culture, kCultureThresholdCount - 1u);
    return kCultureThresholds[idx];
}

struct FairyTickState {
    FairyRecord* fairy = nullptr;
    u32* food_stock = nullptr;
    u32* uncleared_lots = nullptr;
    u32* build_progress = nullptr;
    u32* culture = nullptr;
    bool vanilla_cap = false;
};

using FairyJobHandler = void (*)(FairyTickState&) noexcept;

void StepJobIdle(FairyTickState& s) noexcept {
    s.fairy->energy = std::min(1.0f, s.fairy->energy + kIdleRecover);
}

void StepJobRoomWork(FairyTickState& s) noexcept {
    *s.culture += (static_cast<u32>(s.fairy->business) + static_cast<u32>(s.fairy->intelligence)) / kRoomWorkDiv;
    s.fairy->energy = std::max(kMinEnergy, s.fairy->energy - kHuntDrain);
}

void StepJobHunt(FairyTickState& s) noexcept {
    const u32 yield = static_cast<u32>(s.fairy->hunting) + kRetailHuntBaseBonus;
    *s.food_stock += yield;
    if (s.vanilla_cap && *s.food_stock > kRetailFoodStockCap) {
        *s.food_stock = kRetailFoodStockCap;
    }
    s.fairy->energy = std::max(kMinEnergy, s.fairy->energy - kHuntDrain);
}

void StepJobClear(FairyTickState& s) noexcept {
    if (*s.uncleared_lots > 0u) {
        const u32 power = std::max<u32>(1u, s.fairy->strength);
        *s.uncleared_lots -= std::min<u32>(*s.uncleared_lots, power);
    }
    s.fairy->energy = std::max(kMinEnergy, s.fairy->energy - kWorkDrain);
}

void StepJobBuild(FairyTickState& s) noexcept {
    *s.build_progress += std::max<u32>(1u, s.fairy->strength);
    const u32 threshold = CultureThresholdFor(*s.culture);
    if (*s.build_progress >= threshold) {
        *s.culture += *s.build_progress / threshold;
        *s.build_progress %= threshold;
    }
    s.fairy->energy = std::max(kMinEnergy, s.fairy->energy - kWorkDrain);
}

void StepFairyJobTick(FairyRecord& f, u32& food_stock, u32& uncleared_lots, u32& build_progress, u32& culture,
                      bool vanilla_cap) noexcept {
    constexpr std::array<FairyJobHandler, kFairyJobDispatchSlots> kJobHandlers{{
        StepJobIdle,     // 0: Idle
        StepJobRoomWork, // 1: RoomWork
        StepJobRoomWork, // 2..8: room slots 2..8
        StepJobRoomWork,
        StepJobRoomWork,
        StepJobRoomWork,
        StepJobRoomWork,
        StepJobRoomWork,
        StepJobRoomWork,
        StepJobHunt,  // 9: Hunt
        StepJobClear, // 10: Clear
        StepJobBuild, // 11: Build
    }};
    FairyTickState state{
        .fairy = &f,
        .food_stock = &food_stock,
        .uncleared_lots = &uncleared_lots,
        .build_progress = &build_progress,
        .culture = &culture,
        .vanilla_cap = vanilla_cap,
    };
    (void)DispatchByteFrom(kJobHandlers, 0u, static_cast<usize>(f.job), state);
}

[[nodiscard]] u32 ParseU32(StrView text, u32 fallback) noexcept {
    u32 out = fallback;
    const auto res = std::from_chars(text.data(), text.data() + text.size(), out);
    return res.ec == std::errc{} ? out : fallback;
}

void HydrateFairiesAndExpeditions(const sim::PrototypeDb& db, std::vector<FairyRecord>& roster,
                                  std::vector<std::vector<VillageReward>>& expedition_tables) {
    std::vector<std::pair<u32, std::vector<VillageReward>>> exp_rows;
    for (const auto& id : db.Ids("fairy")) {
        const auto* rec = db.find("fairy", id);
        if (rec == nullptr) continue;
        FairyRecord f{};
        f.id = ParseU32(rec->id, static_cast<u32>(roster.size()));
        f.name = Str{bof3::core::CatalogView::ReadStr(*rec, "name", "Fairy")};
        f.hunting = static_cast<u8>(std::max(1u, bof3::core::CatalogView::ReadU32(*rec, "hunting", 1u)));
        f.strength = static_cast<u8>(std::max(1u, bof3::core::CatalogView::ReadU32(*rec, "strength", 1u)));
        f.business = static_cast<u8>(std::max(1u, bof3::core::CatalogView::ReadU32(*rec, "business", 1u)));
        f.intelligence = static_cast<u8>(std::max(1u, bof3::core::CatalogView::ReadU32(*rec, "intelligence", 1u)));
        roster.push_back(std::move(f));
    }
    for (const auto& id : db.Ids("expedition")) {
        const auto* rec = db.find("expedition", id);
        if (rec == nullptr) continue;
        const u32 tier = ParseU32(rec->id, 0u);
        std::vector<VillageReward> loot;
        for (usize s = 0u; s < kExpeditionLootSlots; ++s) {
            const u32 item = bof3::core::CatalogView::ReadU32(*rec, "item_" + std::to_string(s), 0u);
            const u32 cat = bof3::core::CatalogView::ReadU32(*rec, "category_" + std::to_string(s), 0u);
            if (item > 0u) loot.push_back({item, cat});
        }
        exp_rows.emplace_back(tier, std::move(loot));
    }
    std::ranges::sort(roster, {}, &FairyRecord::id);
    std::ranges::sort(exp_rows, {}, [](const auto& p) { return p.first; });
    for (auto& [tier, loot] : exp_rows) expedition_tables.push_back(std::move(loot));
}

} // namespace

FairyVillageController::FairyVillageController() {
    InitDefaultRooms();
}

void FairyVillageController::InitDefaultRooms() {
    m_rooms.clear();
    m_rooms.reserve(kInitialRoomSlots);
    for (u32 i = 0u; i < kInitialRoomSlots; ++i) {
        m_rooms.push_back(VillageRoomSlot{
            .index = i,
            .zone = static_cast<CommuZone>(i % kCommuOverlayCount),
            .kind = VillageRoomKind::Empty,
            .level = 1u,
            .built = false,
        });
    }
}

void FairyVillageController::Reset(u32 seed) {
    m_rng.Reseed(seed);
    m_active_zone = CommuZone::VillageHub;
    m_food_stock = kInitialFoodStock;
    m_uncleared_lots = kInitialUnclearedLots;
    m_build_progress = 0u;
    m_culture = 1u;
    m_total_battles = 0u;
    m_casino_coins = kInitialCasinoCoins;
    m_jukebox_track = 0u;
    m_active_expeditions.clear();
    m_copy_orders.clear();
    m_unlocked_artworks.clear();
    for (auto& g : m_gifts) g.claimed = false;
    for (auto& f : m_roster) {
        f.job = FairyJob::Idle;
        f.assigned_room = 0u;
        f.energy = 1.0f;
    }
    InitDefaultRooms();
}

void FairyVillageController::HydrateFromCatalog(const bof3::core::CatalogView& catalog) {
    m_roster.clear();
    m_expedition_tables.clear();
    m_gifts.clear();
    m_numbers_prizes.clear();
    m_menu_labels.clear();
    m_village_texts.clear();

    const auto* db = catalog.Prototypes();
    if (db == nullptr) return;

    HydrateFairiesAndExpeditions(*db, m_roster, m_expedition_tables);

    std::vector<std::pair<u32, VillageReward>> prize_rows;
    std::vector<std::pair<u32, Str>> menu_rows;
    for (const auto& id : db->Ids("village_gift")) {
        const auto* rec = db->find("village_gift", id);
        if (rec == nullptr) continue;
        VillageMilestoneGift gift{};
        gift.id = ParseU32(rec->id, static_cast<u32>(m_gifts.size()));
        gift.threshold_battles = bof3::core::CatalogView::ReadU32(*rec, "threshold", 0u);
        gift.reward.item_id = bof3::core::CatalogView::ReadU32(*rec, "item", 0u);
        gift.reward.category = bof3::core::CatalogView::ReadU32(*rec, "category", 0u);
        m_gifts.push_back(gift);
    }
    for (const auto& id : db->Ids("numbers_prize")) {
        const auto* rec = db->find("numbers_prize", id);
        if (rec == nullptr) continue;
        const u32 idx = ParseU32(rec->id, static_cast<u32>(prize_rows.size()));
        prize_rows.emplace_back(idx, VillageReward{
                                         bof3::core::CatalogView::ReadU32(*rec, "item", 0u),
                                         bof3::core::CatalogView::ReadU32(*rec, "category", 0u),
                                     });
    }
    for (const auto& id : db->Ids("village_menu")) {
        const auto* rec = db->find("village_menu", id);
        if (rec == nullptr) continue;
        const u32 idx = ParseU32(rec->id, static_cast<u32>(menu_rows.size()));
        menu_rows.emplace_back(idx, Str{bof3::core::CatalogView::ReadStr(*rec, "name", "")});
    }
    for (const auto& id : db->Ids("village_text")) {
        const auto* rec = db->find("village_text", id);
        if (rec == nullptr) continue;
        m_village_texts.emplace_back(bof3::core::CatalogView::ReadStr(*rec, "text", ""));
    }

    std::ranges::sort(m_gifts, {}, &VillageMilestoneGift::id);
    std::ranges::sort(prize_rows, {}, [](const auto& p) { return p.first; });
    for (auto& [idx, prize] : prize_rows) m_numbers_prizes.push_back(prize);
    std::ranges::sort(menu_rows, {}, [](const auto& p) { return p.first; });
    for (auto& [idx, label] : menu_rows) m_menu_labels.push_back(std::move(label));
}

const FairyRecord* FairyVillageController::FindFairy(u32 fairy_id) const noexcept {
    for (const auto& f : m_roster) {
        if (f.id == fairy_id) return &f;
    }
    return nullptr;
}

const VillageRoomSlot* FairyVillageController::FindRoom(u32 room_index) const noexcept {
    for (const auto& r : m_rooms) {
        if (r.index == room_index) return &r;
    }
    return nullptr;
}

bool FairyVillageController::RecruitFairy(FairyRecord fairy) {
    if (m_vanilla_cap && m_roster.size() >= kRetailFairyCap) return false;
    if (FindFairy(fairy.id) != nullptr) return false;
    m_roster.push_back(std::move(fairy));
    return true;
}

u32 FairyVillageController::GrowPopulation(u32 count, StrView prefix) {
    u32 added = 0u;
    u32 next_id = 0u;
    for (const auto& f : m_roster) {
        if (f.id < std::numeric_limits<u32>::max()) {
            next_id = std::max(next_id, f.id + 1u);
        }
    }

    const u32 capped_count = std::min(count, kMaxGrowBatch);
    for (u32 i = 0u; i < capped_count; ++i) {
        if (m_vanilla_cap && m_roster.size() >= kRetailFairyCap) break;
        u32 candidate_id = next_id;
        u32 retries = 0u;
        while (FindFairy(candidate_id) != nullptr && retries < kMaxRejectionRetries) {
            ++candidate_id;
            ++retries;
        }
        if (FindFairy(candidate_id) != nullptr) break;
        next_id = candidate_id + 1u;

        FairyRecord rec{};
        rec.id = candidate_id;
        rec.name = std::format("{}{}", prefix, rec.id);
        rec.hunting = static_cast<u8>(std::clamp(m_rng.Range(1u, kMaxFairyRollStat), 1u, kMaxFairyRollStat));
        rec.strength = static_cast<u8>(std::clamp(m_rng.Range(1u, kMaxFairyRollStat), 1u, kMaxFairyRollStat));
        rec.business = static_cast<u8>(std::clamp(m_rng.Range(1u, kMaxFairyRollStat), 1u, kMaxFairyRollStat));
        rec.intelligence = static_cast<u8>(std::clamp(m_rng.Range(1u, kMaxFairyRollStat), 1u, kMaxFairyRollStat));
        m_roster.push_back(std::move(rec));
        ++added;
    }
    return added;
}

bool FairyVillageController::AssignJob(u32 fairy_id, FairyJob job, u32 room_index, sim::EventBus* events) {
    if (job == FairyJob::RoomWork && room_index >= m_rooms.size()) return false;
    for (auto& f : m_roster) {
        if (f.id != fairy_id) continue;
        f.job = job;
        f.assigned_room = room_index < m_rooms.size() ? room_index : 0u;
        if (events != nullptr) {
            events->Emit<FairyAssigned>(fairy_id, static_cast<u32>(job));
        }
        return true;
    }
    return false;
}

FairyVillagePersistentState FairyVillageController::ExportState() const {
    return FairyVillagePersistentState{
        .roster = m_roster,
        .rooms = m_rooms,
        .active_expeditions = m_active_expeditions,
        .copy_orders = m_copy_orders,
        .gifts = m_gifts,
        .unlocked_artworks = m_unlocked_artworks,
        .food_stock = m_food_stock,
        .uncleared_lots = m_uncleared_lots,
        .build_progress = m_build_progress,
        .culture = m_culture,
        .total_battles = m_total_battles,
        .casino_coins = m_casino_coins,
        .jukebox_track = m_jukebox_track,
        .vanilla_cap = m_vanilla_cap,
    };
}

void FairyVillageController::ImportState(const FairyVillagePersistentState& state) {
    if (!state.roster.empty()) m_roster = state.roster;
    if (!state.rooms.empty()) m_rooms = state.rooms;
    m_active_expeditions = state.active_expeditions;
    m_copy_orders = state.copy_orders;
    if (!state.gifts.empty()) m_gifts = state.gifts;
    m_unlocked_artworks = state.unlocked_artworks;
    m_food_stock = state.food_stock;
    m_uncleared_lots = state.uncleared_lots;
    m_build_progress = state.build_progress;
    m_culture = state.culture;
    m_total_battles = state.total_battles;
    m_casino_coins = state.casino_coins;
    m_jukebox_track = state.jukebox_track;
    m_vanilla_cap = state.vanilla_cap;
}

bool FairyVillageController::BuildRoom(u32 room_index, VillageRoomKind kind) {
    if (room_index >= m_rooms.size()) return false;
    if (static_cast<u8>(kind) > static_cast<u8>(VillageRoomKind::FortuneTeller)) return false;
    auto& room = m_rooms[room_index];
    if (room.built && room.kind == kind) {
        ++room.level;
    } else {
        room.kind = kind;
        room.built = (kind != VillageRoomKind::Empty);
        room.level = 1u;
    }
    if (room.built) ++m_culture;
    return true;
}

u32 FairyVillageController::CollectCompletedExpeditions(party::Inventory* inventory) {
    u32 collected = 0u;
    auto it = m_active_expeditions.begin();
    while (it != m_active_expeditions.end()) {
        if (it->completed) {
            if (it->succeeded && !it->reward_claimed && inventory != nullptr && it->reward.item_id > 0u) {
                (void)party::AddStack(*inventory,
                                      menu::ShopController::ItemStackId(it->reward.category, it->reward.item_id), 1);
                it->reward_claimed = true;
            }
            it = m_active_expeditions.erase(it);
            ++collected;
        } else {
            ++it;
        }
    }
    return collected;
}

void FairyVillageController::AdvanceBattles(u32 battles_completed, party::Inventory* inventory) {
    if (battles_completed == 0u) return;
    const u32 bounded = std::min(battles_completed, kMaxStepTicks);
    m_total_battles += bounded;
    StepTicks(bounded, inventory);
    // Natural village growth when food reserves comfortably exceed population.
    constexpr u32 kBattlesPerGrowthCheck = 5u;
    const u32 growth_checks = bounded / kBattlesPerGrowthCheck;
    for (u32 g = 0u; g < growth_checks; ++g) {
        const u32 upkeep = static_cast<u32>(m_roster.size());
        if (m_food_stock > upkeep * 2u + 4u) {
            m_food_stock -= std::min(m_food_stock, upkeep);
            (void)GrowPopulation(1u, "Fairy");
        }
    }
}

bool FairyVillageController::LaunchExpedition(u32 fairy_id, ExpeditionTier tier, u32 duration_ticks) {
    if (FindFairy(fairy_id) == nullptr) return false;
    if (static_cast<u8>(tier) > static_cast<u8>(ExpeditionTier::Distant)) return false;
    if (m_active_expeditions.size() >= kMaxActiveExpeditions) return false;
    m_active_expeditions.push_back(VillageExpedition{
        .fairy_id = fairy_id,
        .tier = tier,
        .ticks_remaining = std::max(1u, duration_ticks),
        .completed = false,
        .succeeded = false,
        .reward = {},
    });
    return true;
}

void FairyVillageController::ResolveExpedition(VillageExpedition& exp, party::Inventory* inventory) {
    exp.completed = true;
    const auto* fairy = FindFairy(exp.fairy_id);
    const u32 stat_bonus = fairy != nullptr ? (static_cast<u32>(fairy->strength) + fairy->intelligence) * kExpStatWeight
                                            : kDefaultExpStatBonus;
    u32 base_pct = kExpBaseDaytrip;
    if (exp.tier == ExpeditionTier::Nearby) base_pct = kExpBaseNearby;
    if (exp.tier == ExpeditionTier::Distant) base_pct = kExpBaseDistant;
    const u32 chance = std::min(kExpMaxChance, base_pct + stat_bonus);
    exp.succeeded = m_rng.RollPercent(static_cast<i32>(chance));

    if (exp.succeeded) {
        const auto tier_idx = static_cast<usize>(exp.tier);
        if (tier_idx < m_expedition_tables.size() && !m_expedition_tables[tier_idx].empty()) {
            const auto& table = m_expedition_tables[tier_idx];
            const auto rolled = static_cast<usize>(m_rng.Range(0u, static_cast<u32>(table.size() - 1u)));
            exp.reward = table[std::min(rolled, table.size() - 1u)];
        } else {
            exp.reward = {1u + static_cast<u32>(exp.tier), 0u};
        }
        if (inventory != nullptr && exp.reward.item_id > 0u) {
            (void)party::AddStack(*inventory,
                                  menu::ShopController::ItemStackId(exp.reward.category, exp.reward.item_id), 1);
            exp.reward_claimed = true;
        }
    }
}

void FairyVillageController::StepTicks(u32 ticks, party::Inventory* inventory) {
    const u32 bounded_ticks = std::min(ticks, kMaxStepTicks);
    for (u32 t = 0u; t < bounded_ticks; ++t) {
        for (auto& f : m_roster) {
            StepFairyJobTick(f, m_food_stock, m_uncleared_lots, m_build_progress, m_culture, m_vanilla_cap);
        }
        for (auto& order : m_copy_orders) {
            if (!order.ready && order.ticks_remaining > 0u) {
                --order.ticks_remaining;
                if (order.ticks_remaining == 0u) order.ready = true;
            }
        }
        for (auto& exp : m_active_expeditions) {
            if (!exp.completed && exp.ticks_remaining > 0u) {
                --exp.ticks_remaining;
                if (exp.ticks_remaining == 0u) ResolveExpedition(exp, inventory);
            }
        }
    }
}

} // namespace bof3::field
