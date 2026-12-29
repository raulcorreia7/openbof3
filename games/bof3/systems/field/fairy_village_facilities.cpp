#include <bof3/systems/core/dispatch_table.hpp>
#include <bof3/systems/field/fairy_village_controller.hpp>
#include <bof3/systems/field/inn_controller.hpp>
#include <bof3/systems/field/shop_controller.hpp>

#include <algorithm>
#include <array>
#include <format>

namespace bof3::field {
namespace {

constexpr u8 kSlotSymbolCount = 6u;
constexpr u32 kInnBaseFee = 20u;
constexpr u32 kInnPerLevelFee = 10u;
constexpr u32 kMaxShopTier = 11u; // Fairy_ProgressType5Rooms retail cap (1..11)
constexpr u32 kShopCultureOffset = 4u;
constexpr u32 kMaxAntiqueTier = 5u;
constexpr u32 kCulturePerTier = 10u;
constexpr u32 kWeaponBaseId = 100u;
constexpr u32 kAntiqueBaseId = 200u;
constexpr u32 kAntiqueCategory = 3u;
constexpr u32 kCopyDoubleTierMax = 2u; // Tiers 0..2 (price <= 500 Z) grant 2 copies
constexpr usize kCopyClassCount = 8u;
constexpr usize kMusicCapCount = 8u;
constexpr u32 kNumbersMaxTarget = 99u;
constexpr usize kNumbersRowVariants = 3u;
constexpr u32 kSlotJackpotMult = 20u;
constexpr u32 kSlotTripleMult = 5u;
constexpr u32 kSlotPairMult = 2u;
constexpr u32 kScholarBucketMid = 20u;
constexpr u32 kScholarBucketHigh = 40u;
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

struct CopyClassTier {
    u32 max_price = 0u;
    u32 battle_wait = 0u;
    u32 base_success_pct = 0u;
};

// Retail g_FairyVillage.copy_class (commu00/00/fairy_events.c).
constexpr std::array<CopyClassTier, kCopyClassCount> kCopyClassTiers{{
    {.max_price = 100u, .battle_wait = 10u, .base_success_pct = 60u},
    {.max_price = 300u, .battle_wait = 12u, .base_success_pct = 50u},
    {.max_price = 500u, .battle_wait = 14u, .base_success_pct = 40u},
    {.max_price = 1000u, .battle_wait = 16u, .base_success_pct = 35u},
    {.max_price = 3000u, .battle_wait = 18u, .base_success_pct = 30u},
    {.max_price = 10000u, .battle_wait = 20u, .base_success_pct = 25u},
    {.max_price = 30000u, .battle_wait = 22u, .base_success_pct = 20u},
    {.max_price = 65535u, .battle_wait = 24u, .base_success_pct = 10u},
}};

// Retail g_FairyVillage.music_level_cap per culture 0..7 (commu00/00/fairy_events.c).
constexpr std::array<u32, kMusicCapCount> kMusicLevelCaps{{8u, 13u, 17u, 21u, 25u, 29u, 33u, 39u}};

[[nodiscard]] u32 ClassifyCopyPriceTier(u32 item_price) noexcept {
    for (u32 i = 0u; i < kCopyClassCount; ++i) {
        if (item_price <= kCopyClassTiers[i].max_price) {
            return i;
        }
    }
    return static_cast<u32>(kCopyClassCount - 1u);
}

struct ShopStockQuery {
    u32 tier = 0u;
    std::vector<VillageReward>* out = nullptr;
};

using ShopStockBuilder = void (*)(ShopStockQuery&);

void BuildWeaponStock(ShopStockQuery& q) {
    for (u32 i = 0u; i < q.tier; ++i) q.out->push_back({kWeaponBaseId + i, 1u});
}

void BuildItemStock(ShopStockQuery& q) {
    for (u32 i = 0u; i < q.tier; ++i) q.out->push_back({1u + i, 0u});
}

void BuildAntiqueStock(ShopStockQuery& q) {
    const u32 cap = std::min(kMaxAntiqueTier, q.tier);
    for (u32 i = 0u; i < cap; ++i) q.out->push_back({kAntiqueBaseId + i, kAntiqueCategory});
}

} // namespace

bool FairyVillageController::RestAtInn(u32 room_index, i64* out_fee) const {
    const auto* room = FindRoom(room_index);
    if (room == nullptr || !room->built || room->kind != VillageRoomKind::Inn) return false;
    if (out_fee != nullptr) *out_fee = static_cast<i64>(kInnBaseFee) + static_cast<i64>(room->level) * kInnPerLevelFee;
    return true;
}

bool FairyVillageController::RestAtInn(u32 room_index, party::PartyRoster& roster, party::Inventory& inventory,
                                       i64* out_fee) const {
    i64 fee = 0;
    if (!RestAtInn(room_index, &fee)) return false;
    if (out_fee != nullptr) *out_fee = fee;
    if (inventory.currency < fee) return false;
    inventory.currency -= fee;
    menu::InnController::RestoreAllMembers(roster);
    return true;
}

std::vector<VillageReward> FairyVillageController::ShopStock(u32 room_index) const {
    const auto* room = FindRoom(room_index);
    if (room == nullptr || !room->built) return {};
    std::vector<VillageReward> stock;
    const u32 culture_limit = std::min(kMaxShopTier, m_culture + kShopCultureOffset);
    const u32 tier = std::min(culture_limit, room->level + m_culture / kCulturePerTier);
    constexpr usize kShopKindSlots = 5u;
    constexpr std::array<ShopStockBuilder, kShopKindSlots> kBuilders{{
        nullptr,           // 0: Empty
        nullptr,           // 1: Inn
        BuildWeaponStock,  // 2: WeaponShop
        BuildItemStock,    // 3: ItemShop
        BuildAntiqueStock, // 4: AntiqueShop
    }};
    ShopStockQuery query{.tier = tier, .out = &stock};
    (void)DispatchByteFrom(kBuilders, 0u, static_cast<usize>(room->kind), query);
    return stock;
}

bool FairyVillageController::BuyFromVillageShop(u32 room_index, usize listing_index, party::Inventory& inventory,
                                                i64 unit_price) const {
    const auto stock = ShopStock(room_index);
    if (listing_index >= stock.size() || unit_price < 0 || inventory.currency < unit_price) return false;
    inventory.currency -= unit_price;
    const auto& entry = stock[listing_index];
    return party::AddStack(inventory, menu::ShopController::ItemStackId(entry.category, entry.item_id), 1) > 0;
}

bool FairyVillageController::SubmitCopyOrder(u32 room_index, u32 item_id, u32 item_price, u32 duration_ticks) {
    const auto* room = FindRoom(room_index);
    if (room == nullptr || !room->built || room->kind != VillageRoomKind::CopyShop) return false;
    const u32 price_tier = ClassifyCopyPriceTier(item_price);
    const u32 copies = price_tier <= kCopyDoubleTierMax ? 2u : 1u;
    const u32 wait_ticks = duration_ticks > 0u ? duration_ticks : kCopyClassTiers[price_tier].battle_wait;
    m_copy_orders.push_back(VillageCopyOrder{
        .room_index = room_index,
        .item_id = item_id,
        .item_price = item_price,
        .ticks_remaining = std::max(1u, wait_ticks),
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

CasinoNumbersOutcome FairyVillageController::PlayNumbersGame(u32 room_index, u32 guess, u32 difficulty,
                                                             party::Inventory* inventory, Opt<u32> target_override) {
    const auto* room = FindRoom(room_index);
    if (room == nullptr || !room->built || room->kind != VillageRoomKind::Casino) return {};
    const u32 target = target_override.value_or(m_rng.Range(0u, kNumbersMaxTarget));
    const bool won = (guess == target);
    VillageReward prize{};
    if (won && !m_numbers_prizes.empty()) {
        // Retail FairyCasino_NumbersScoreGuess: 3 prize variants per attempt/difficulty tier.
        const auto variant = static_cast<usize>(m_rng.Range(0u, static_cast<u32>(kNumbersRowVariants - 1u)));
        const usize idx = std::min<usize>(static_cast<usize>(difficulty) * kNumbersRowVariants + variant,
                                          m_numbers_prizes.size() - 1u);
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

bool FairyVillageController::BuyCasinoCoins(u32 room_index, u32 coin_count, party::Inventory& inventory) {
    constexpr i64 kZennyPerCoin = 10;
    const auto* room = FindRoom(room_index);
    if (room == nullptr || !room->built || room->kind != VillageRoomKind::Casino || coin_count == 0u) return false;
    const i64 cost = static_cast<i64>(coin_count) * kZennyPerCoin;
    if (inventory.currency < cost) return false;
    inventory.currency -= cost;
    m_casino_coins += coin_count;
    return true;
}

bool FairyVillageController::SelectJukeboxTrack(u32 room_index, u32 track_id) {
    const auto* room = FindRoom(room_index);
    if (room == nullptr || !room->built || room->kind != VillageRoomKind::Jukebox) return false;
    if (m_vanilla_cap) {
        const usize cap_idx = std::min<usize>(m_culture, kMusicCapCount - 1u);
        if (track_id >= kMusicLevelCaps[cap_idx]) return false;
    }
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
    // Retail Fairy_SetLabelRoomType8: 3 battle-elapsed buckets (<20, <40, >=40).
    u32 bucket = 0u;
    if (m_total_battles >= kScholarBucketHigh) {
        bucket = 2u;
    } else if (m_total_battles >= kScholarBucketMid) {
        bucket = 1u;
    }
    if (!m_village_texts.empty()) {
        return m_village_texts[(room->level + bucket) % m_village_texts.size()];
    }
    return std::format("Culture {} / Population {} / Battles {}", m_culture, m_roster.size(), m_total_battles);
}

Opt<FortuneReading> FairyVillageController::ConsultFortuneTeller(u32 room_index) {
    const auto* room = FindRoom(room_index);
    if (room == nullptr || !room->built || room->kind != VillageRoomKind::FortuneTeller) return std::nullopt;
    constexpr std::array<StrView, 4u> kProphecies{{
        "A shadow lingers. Tread carefully in battle.",
        "Steady winds favor a cautious journey.",
        "Good fortune approaches! Rare treasures await.",
        "Radiant luck! Critical strikes and drops shine bright!",
    }};
    const u32 roll = m_rng.Range(0u, 3u);
    const u8 tier = static_cast<u8>(std::min<u32>(3u, roll + (room->level > 2u ? 1u : 0u)));
    return FortuneReading{.luck_tier = tier, .message = Str{kProphecies[tier]}};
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
