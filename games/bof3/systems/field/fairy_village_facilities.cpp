#include <bof3/systems/field/fairy_village_controller.hpp>
#include <bof3/systems/field/shop_controller.hpp>

#include <algorithm>
#include <array>
#include <format>

namespace bof3::field {
namespace {

constexpr u8 kSlotSymbolCount = 6u;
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

} // namespace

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
