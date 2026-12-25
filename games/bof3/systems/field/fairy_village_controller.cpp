#include <bof3/systems/field/fairy_village_controller.hpp>
#include <bof3/systems/field/shop_controller.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <format>
#include <string>

namespace bof3::field {
namespace {

constexpr u32 kInitialRoomSlots = 12u;
constexpr usize kExpeditionLootSlots = 16u;
constexpr u8 kSlotSymbolCount = 6u;
constexpr u32 kInitialFoodStock = 10u;
constexpr u32 kInitialUnclearedLots = 20u;
constexpr u32 kInitialCasinoCoins = 100u;
constexpr u32 kMaxFairyRollStat = 4u;
constexpr u32 kDefaultExpStatBonus = 10u;
constexpr u32 kExpStatWeight = 4u;
constexpr u32 kExpBaseDaytrip = 65u;
constexpr u32 kExpBaseNearby = 55u;
constexpr u32 kExpBaseDistant = 20u;
constexpr u32 kExpMaxChance = 95u;
constexpr f32 kMinEnergy = 0.1f;
constexpr f32 kHuntDrain = 0.02f;
constexpr f32 kWorkDrain = 0.03f;
constexpr f32 kIdleRecover = 0.04f;
constexpr u32 kBuildCultureStep = 25u;
constexpr u32 kRoomWorkDiv = 4u;
constexpr u32 kInnBaseFee = 20u;
constexpr u32 kInnPerLevelFee = 10u;
constexpr u32 kMaxShopTier = 6u;
constexpr u32 kMaxAntiqueTier = 5u;
constexpr u32 kCulturePerTier = 10u;
constexpr u32 kWeaponBaseId = 100u;
constexpr u32 kAntiqueBaseId = 200u;
constexpr u32 kAntiqueCategory = 3u;
constexpr u32 kCopyDoublePriceLimit = 500u;
constexpr u32 kNumbersMaxTarget = 99u;
constexpr usize kNumbersDifficultyStride = 24u;
constexpr u32 kSlotJackpotMult = 20u;
constexpr u32 kSlotTripleMult = 5u;
constexpr u32 kSlotPairMult = 2u;
constexpr u32 kRoomGridCols = 4u;
constexpr f32 kRoomStep = 3.0f;
constexpr f32 kRoomQuadSize = 2.4f;
constexpr usize kMaxFairySprites = 64u;
constexpr f32 kFairyPosOffsetX = 0.5f;
constexpr f32 kFairyPosStepX = 0.35f;
constexpr f32 kFairyPosOffsetZ = 1.2f;
constexpr f32 kFairySpriteY = 0.4f;
constexpr f32 kFairySpriteW = 0.6f;
constexpr f32 kFairySpriteH = 0.8f;
constexpr i32 kRoomOtZ = 200;
constexpr i32 kFairyOtZ = 130;
constexpr u32 kRoomLayer = 1u;
constexpr u32 kFairyLayer = 3u;
constexpr u8 kBuiltR = 0xB8u;
constexpr u8 kBuiltG = 0xC8u;
constexpr u8 kBuiltB = 0xE8u;
constexpr u8 kEmptyR = 0x35u;
constexpr u8 kEmptyG = 0x45u;
constexpr u8 kEmptyB = 0x30u;
constexpr u8 kFairyR = 0xF0u;
constexpr u8 kFairyG = 0xE4u;
constexpr u8 kFairyB = 0xA8u;

[[nodiscard]] u32 ParseU32(StrView text, u32 fallback) noexcept {
    u32 out = fallback;
    const auto res = std::from_chars(text.data(), text.data() + text.size(), out);
    return res.ec == std::errc{} ? out : fallback;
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

namespace {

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

void StepFairyJobTick(FairyRecord& f, u32& food_stock, u32& uncleared_lots, u32& build_progress,
                      u32& culture) noexcept {
    switch (f.job) {
    case FairyJob::Hunt:
        food_stock += std::max<u32>(1u, f.hunting);
        f.energy = std::max(kMinEnergy, f.energy - kHuntDrain);
        break;
    case FairyJob::Clear:
        if (uncleared_lots > 0u) {
            uncleared_lots -= std::min<u32>(uncleared_lots, std::max<u32>(1u, f.strength));
        }
        f.energy = std::max(kMinEnergy, f.energy - kWorkDrain);
        break;
    case FairyJob::Build:
        build_progress += std::max<u32>(1u, f.strength);
        if (build_progress >= kBuildCultureStep) {
            build_progress -= kBuildCultureStep;
            ++culture;
        }
        f.energy = std::max(kMinEnergy, f.energy - kWorkDrain);
        break;
    case FairyJob::RoomWork:
        culture += (f.business + f.intelligence) / kRoomWorkDiv;
        f.energy = std::max(kMinEnergy, f.energy - kHuntDrain);
        break;
    case FairyJob::Idle:
        f.energy = std::min(1.0f, f.energy + kIdleRecover);
        break;
    }
}

} // namespace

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
    for (const auto& f : m_roster) next_id = std::max(next_id, f.id + 1u);

    for (u32 i = 0u; i < count; ++i) {
        if (m_vanilla_cap && m_roster.size() >= kRetailFairyCap) break;
        FairyRecord rec{};
        rec.id = next_id++;
        rec.name = std::format("{}{}", prefix, rec.id);
        rec.hunting = static_cast<u8>(m_rng.Range(1u, kMaxFairyRollStat));
        rec.strength = static_cast<u8>(m_rng.Range(1u, kMaxFairyRollStat));
        rec.business = static_cast<u8>(m_rng.Range(1u, kMaxFairyRollStat));
        rec.intelligence = static_cast<u8>(m_rng.Range(1u, kMaxFairyRollStat));
        m_roster.push_back(std::move(rec));
        ++added;
    }
    return added;
}

bool FairyVillageController::AssignJob(u32 fairy_id, FairyJob job, u32 room_index, sim::EventBus* events) {
    for (auto& f : m_roster) {
        if (f.id != fairy_id) continue;
        f.job = job;
        f.assigned_room = room_index;
        if (events != nullptr) {
            events->Emit<FairyAssigned>(fairy_id, static_cast<u32>(job));
        }
        return true;
    }
    return false;
}

bool FairyVillageController::BuildRoom(u32 room_index, VillageRoomKind kind) {
    if (room_index >= m_rooms.size()) return false;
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
            exp.reward = table[m_rng.Range(0u, static_cast<u32>(table.size() - 1u))];
        } else {
            exp.reward = {1u + static_cast<u32>(exp.tier), 0u};
        }
        if (inventory != nullptr && exp.reward.item_id > 0u) {
            (void)party::AddStack(*inventory,
                                  menu::ShopController::ItemStackId(exp.reward.category, exp.reward.item_id), 1);
        }
    }
}

void FairyVillageController::StepTicks(u32 ticks, party::Inventory* inventory) {
    for (u32 t = 0u; t < ticks; ++t) {
        for (auto& f : m_roster) {
            StepFairyJobTick(f, m_food_stock, m_uncleared_lots, m_build_progress, m_culture);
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

bool FairyVillageController::RestAtInn(u32 room_index, i64* out_fee) const {
    const auto* room = FindRoom(room_index);
    if (room == nullptr || !room->built || room->kind != VillageRoomKind::Inn) return false;
    if (out_fee != nullptr) *out_fee = static_cast<i64>(kInnBaseFee) + static_cast<i64>(room->level) * kInnPerLevelFee;
    return true;
}

std::vector<VillageReward> FairyVillageController::ShopStock(u32 room_index) const {
    const auto* room = FindRoom(room_index);
    if (room == nullptr || !room->built) return {};
    std::vector<VillageReward> stock;
    const u32 tier = std::min(kMaxShopTier, room->level + m_culture / kCulturePerTier);
    if (room->kind == VillageRoomKind::WeaponShop) {
        for (u32 i = 0u; i < tier; ++i) stock.push_back({kWeaponBaseId + i, 1u});
    } else if (room->kind == VillageRoomKind::ItemShop) {
        for (u32 i = 0u; i < tier; ++i) stock.push_back({1u + i, 0u});
    } else if (room->kind == VillageRoomKind::AntiqueShop) {
        for (u32 i = 0u; i < std::min(kMaxAntiqueTier, tier); ++i)
            stock.push_back({kAntiqueBaseId + i, kAntiqueCategory});
    }
    return stock;
}

bool FairyVillageController::SubmitCopyOrder(u32 room_index, u32 item_id, u32 item_price, u32 duration_ticks) {
    const auto* room = FindRoom(room_index);
    if (room == nullptr || !room->built || room->kind != VillageRoomKind::CopyShop) return false;
    const u32 copies = item_price <= kCopyDoublePriceLimit ? 2u : 1u;
    m_copy_orders.push_back(VillageCopyOrder{
        .room_index = room_index,
        .item_id = item_id,
        .item_price = item_price,
        .ticks_remaining = std::max(1u, duration_ticks),
        .copies = copies,
        .ready = false,
    });
    return true;
}

Opt<VillageCopyOrder> FairyVillageController::CollectCopyOrder(u32 room_index, party::Inventory* inventory) {
    for (auto it = m_copy_orders.begin(); it != m_copy_orders.end(); ++it) {
        if (it->room_index == room_index && it->ready) {
            const VillageCopyOrder order = *it;
            m_copy_orders.erase(it);
            if (inventory != nullptr) {
                (void)party::AddStack(*inventory, menu::ShopController::ItemStackId(0u, order.item_id),
                                      static_cast<i64>(order.copies));
            }
            return order;
        }
    }
    return std::nullopt;
}

bool FairyVillageController::LaunchExpedition(u32 fairy_id, ExpeditionTier tier, u32 duration_ticks) {
    if (FindFairy(fairy_id) == nullptr) return false;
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

CasinoNumbersOutcome FairyVillageController::PlayNumbersGame(u32 room_index, u32 guess, u32 difficulty,
                                                             party::Inventory* inventory, Opt<u32> target_override) {
    const auto* room = FindRoom(room_index);
    if (room == nullptr || !room->built || room->kind != VillageRoomKind::Casino) return {};
    const u32 target = target_override.value_or(m_rng.Range(0u, kNumbersMaxTarget));
    const bool won = (guess == target);
    VillageReward prize{};
    if (won && !m_numbers_prizes.empty()) {
        const usize idx = std::min<usize>(difficulty * kNumbersDifficultyStride, m_numbers_prizes.size() - 1u);
        prize = m_numbers_prizes[idx];
        if (inventory != nullptr && prize.item_id > 0u) {
            (void)party::AddStack(*inventory, menu::ShopController::ItemStackId(prize.category, prize.item_id), 1);
        }
    }
    return {.won = won, .guess = guess, .target = target, .prize = prize};
}

CasinoSlotsOutcome FairyVillageController::SpinSlots(u32 room_index, u32 bet_coins) {
    const auto* room = FindRoom(room_index);
    if (room == nullptr || !room->built || room->kind != VillageRoomKind::Casino) return {};
    if (bet_coins == 0u || m_casino_coins < bet_coins) return {};
    m_casino_coins -= bet_coins;

    constexpr usize kSlotReelCount = 3u;
    const std::array<u8, kSlotReelCount> reels{
        static_cast<u8>(m_rng.Range(0u, kSlotSymbolCount - 1u)),
        static_cast<u8>(m_rng.Range(0u, kSlotSymbolCount - 1u)),
        static_cast<u8>(m_rng.Range(0u, kSlotSymbolCount - 1u)),
    };
    u32 payout = 0u;
    bool jackpot = false;
    if (reels[0] == reels[1] && reels[1] == reels[2]) {
        jackpot = (reels[0] == kSlotSymbolCount - 1u);
        payout = bet_coins * (jackpot ? kSlotJackpotMult : kSlotTripleMult);
    } else if (reels[0] == reels[1] || reels[1] == reels[2] || reels[0] == reels[2]) {
        payout = bet_coins * kSlotPairMult;
    }
    m_casino_coins += payout;
    return {.reels = reels, .bet = bet_coins, .payout = payout, .jackpot = jackpot};
}

bool FairyVillageController::SelectJukeboxTrack(u32 room_index, u32 track_id) {
    const auto* room = FindRoom(room_index);
    if (room == nullptr || !room->built || room->kind != VillageRoomKind::Jukebox) return false;
    m_jukebox_track = track_id;
    return true;
}

bool FairyVillageController::UnlockArtwork(u32 room_index, u32 art_id) {
    const auto* room = FindRoom(room_index);
    if (room == nullptr || !room->built || room->kind != VillageRoomKind::ArtGallery) return false;
    if (std::ranges::find(m_unlocked_artworks, art_id) != m_unlocked_artworks.end()) return false;
    m_unlocked_artworks.push_back(art_id);
    return true;
}

Str FairyVillageController::ConsultScholar(u32 room_index) const {
    const auto* room = FindRoom(room_index);
    if (room == nullptr || !room->built || room->kind != VillageRoomKind::Scholar) return {};
    if (!m_village_texts.empty()) {
        return m_village_texts[room->level % m_village_texts.size()];
    }
    return std::format("Culture {} / Population {} / Battles {}", m_culture, m_roster.size(), m_total_battles);
}

Opt<VillageReward> FairyVillageController::ClaimFortuneGift(u32 room_index, party::Inventory* inventory) {
    const auto* room = FindRoom(room_index);
    if (room == nullptr || !room->built || room->kind != VillageRoomKind::FortuneGift) return std::nullopt;
    for (auto& g : m_gifts) {
        if (!g.claimed && m_total_battles >= g.threshold_battles) {
            g.claimed = true;
            if (inventory != nullptr && g.reward.item_id > 0u) {
                (void)party::AddStack(*inventory,
                                      menu::ShopController::ItemStackId(g.reward.category, g.reward.item_id), 1);
            }
            return g.reward;
        }
    }
    return std::nullopt;
}

FairyVillageRenderStats FairyVillageController::Render(story::PsxPrimEmitter& emitter, u64 atlas_texture_id) const {
    FairyVillageRenderStats stats{};
    emitter.BeginFrame();

    for (const auto& room : m_rooms) {
        const u32 col = room.index % kRoomGridCols;
        const u32 row = room.index / kRoomGridCols;
        const f32 x = static_cast<f32>(col) * kRoomStep;
        const f32 z = static_cast<f32>(row) * kRoomStep;
        const u8 r = room.built ? kBuiltR : kEmptyR;
        const u8 g = room.built ? kBuiltG : kEmptyG;
        const u8 b = room.built ? kBuiltB : kEmptyB;
        const std::array<story::PsxVertex, 4> quad{{
            {.position = {x, 0.0f, z}, .uv = {0.0f, 0.0f}, .r = r, .g = g, .b = b},
            {.position = {x + kRoomQuadSize, 0.0f, z}, .uv = {1.0f, 0.0f}, .r = r, .g = g, .b = b},
            {.position = {x, 0.0f, z + kRoomQuadSize}, .uv = {0.0f, 1.0f}, .r = r, .g = g, .b = b},
            {.position = {x + kRoomQuadSize, 0.0f, z + kRoomQuadSize}, .uv = {1.0f, 1.0f}, .r = r, .g = g, .b = b},
        }};
        emitter.EmitPolyFt4(quad, atlas_texture_id, kRoomOtZ, kRoomLayer);
        ++stats.room_quads;
    }

    const usize sprite_cap = std::min<usize>(m_roster.size(), kMaxFairySprites);
    for (usize i = 0u; i < sprite_cap; ++i) {
        const auto& f = m_roster[i];
        const u32 room_col = f.assigned_room % kRoomGridCols;
        const u32 room_row = f.assigned_room / kRoomGridCols;
        const f32 fx = static_cast<f32>(room_col) * kRoomStep + kFairyPosOffsetX +
                       static_cast<f32>(i % kRoomGridCols) * kFairyPosStepX;
        const f32 fz = static_cast<f32>(room_row) * kRoomStep + kFairyPosOffsetZ;
        emitter.EmitSprt({fx, kFairySpriteY, fz}, {kFairySpriteW, kFairySpriteH}, {0.0f, 0.0f}, {1.0f, 1.0f},
                         atlas_texture_id, kFairyOtZ, kFairyLayer, kFairyR, kFairyG, kFairyB);
        ++stats.fairy_sprites;
    }

    return stats;
}

} // namespace bof3::field
