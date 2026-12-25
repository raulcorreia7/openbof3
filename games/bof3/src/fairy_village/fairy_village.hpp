#pragma once

// Fairy Village simulation (commu00..05 layout) loaded from GameContent::catalog
// (fairy, expedition, village_gift, numbers_prize, village_menu).
// Strictly engine::client-free; emits FairyAssigned and supports 720+ cap-free expansion.

#include <bof3/audio_cues.hpp>
#include <bof3/events.hpp>
#include <bof3/schema/content.hpp>
#include <bof3/systems/inventory.hpp>
#include <bof3/types.hpp>
#include <engine/sim/event_bus.hpp>
#include <engine/sim/rng_modes.hpp>
#include <openbof/contract.hpp>

#include <vector>

namespace sim {
class RulePipelineRegistry;
}

namespace bof3::fairy_village {

using namespace core;

inline constexpr u32 kRetailVillageRosterCap = 60u;
inline constexpr u32 kExpandedRosterTarget = 720u;
inline constexpr u32 kVillageZoneCount = 6u; // commu00..commu05
inline constexpr u32 kRoomTypeCount = 10u;
inline constexpr u32 kDaytripSuccessThreshold = 65u;
inline constexpr u32 kNearbySuccessThreshold = 55u;
inline constexpr u32 kDistantSuccessThreshold = 15u;
inline constexpr f32 kDefaultFairyMood = 0.75f;
inline constexpr f32 kDefaultFairyHunger = 0.25f;
inline constexpr u32 kDefaultCopyDurationTicks = 4u;
inline constexpr u32 kDefaultExpeditionDurationTicks = 3u;
inline constexpr u32 kInitialFoodStock = 10u;
inline constexpr u32 kInitialUnclearedLots = 20u;

inline constexpr u8 kRetailRoomScholar = 4u;
inline constexpr u8 kRetailRoomShop = 5u;
inline constexpr u8 kRetailRoomInn = 6u;
inline constexpr u8 kRetailRoomFortuneGift = 7u;
inline constexpr u8 kRetailRoomExpeditions = 9u;
inline constexpr u8 kRetailRoomAntiqueShop = 10u;
inline constexpr u8 kRetailRoomJukebox = 11u;
inline constexpr u8 kRetailRoomCasino = 12u;
inline constexpr u8 kRetailRoomCopyShop = 13u;

// Matches decomp FairyJobType enum in include/game/fairy.h.
enum class FairyJob : u8 {
    Idle = 0,
    RoomWork = 1,
    Hunt = 9,
    Clear = 10,
    Build = 11,
};

enum class RoomKind : u8 {
    Empty = 0,
    Inn = 1,
    WeaponShop = 2,
    ItemShop = 3,
    AntiqueShop = 4,
    CopyShop = 5,
    Casino = 6,
    Jukebox = 7,
    Expeditions = 8,
    Scholar = 9,
    FortuneGift = 10,
};

enum class ExpeditionTier : u8 {
    Daytrip = 0,
    Nearby = 1,
    Distant = 2,
};

[[nodiscard]] constexpr u8 RetailRoomCode(RoomKind kind) noexcept {
    switch (kind) {
    case RoomKind::Empty:
        return 0u;
    case RoomKind::Scholar:
        return kRetailRoomScholar;
    case RoomKind::WeaponShop:
    case RoomKind::ItemShop:
        return kRetailRoomShop;
    case RoomKind::Inn:
        return kRetailRoomInn;
    case RoomKind::FortuneGift:
        return kRetailRoomFortuneGift;
    case RoomKind::Expeditions:
        return kRetailRoomExpeditions;
    case RoomKind::AntiqueShop:
        return kRetailRoomAntiqueShop;
    case RoomKind::Jukebox:
        return kRetailRoomJukebox;
    case RoomKind::Casino:
        return kRetailRoomCasino;
    case RoomKind::CopyShop:
        return kRetailRoomCopyShop;
    }
    return 0u;
}

struct FairyMember {
    u32 id = 0u;
    Str name{};
    u8 hunting = 1u;
    u8 strength = 1u;
    u8 business = 1u;
    u8 intelligence = 1u;
    f32 mood = kDefaultFairyMood;
    f32 hunger = kDefaultFairyHunger;
    f32 energy = 1.0f;
    FairyJob job = FairyJob::Idle;
    u32 assigned_room = 0u;
    bool recruited = true;
};

struct RewardItem {
    u32 item_id = 0u;
    u32 category = 0u;
};

struct ExpeditionTable {
    u8 tier = 0u;
    std::vector<RewardItem> loot{};
};

struct ActiveExpedition {
    u32 fairy_id = 0u;
    ExpeditionTier tier = ExpeditionTier::Daytrip;
    u32 ticks_remaining = 0u;
    bool completed = false;
    bool succeeded = false;
    RewardItem reward{};
};

struct VillageGift {
    u32 id = 0u;
    u32 threshold_battles = 0u;
    RewardItem reward{};
    bool claimed = false;
};

struct CopyOrder {
    u32 room_index = 0u;
    u32 item_id = 0u;
    u32 item_price = 0u;
    u32 ticks_remaining = 0u;
    u32 copies = 1u;
    bool ready = false;
};

struct VillageRoom {
    u32 index = 0u;
    u8 zone = 0u; // 0..5 -> commu00..commu05
    RoomKind kind = RoomKind::Empty;
    u32 level = 1u;
    u32 style = 0u;
    bool built = false;
};

struct NumbersResult {
    bool won = false;
    u32 guess = 0u;
    u32 target = 0u;
    RewardItem prize{};
};

struct FairyRenderBatch {
    std::vector<openbof::MeshVertex> vertices{};
    std::vector<u32> indices{};
    std::vector<openbof::MeshDraw> meshes{};
    std::vector<openbof::SpriteDraw> sprites{};

    void Clear() noexcept {
        vertices.clear();
        indices.clear();
        meshes.clear();
        sprites.clear();
    }
};

class FairyVillage {
public:
    static constexpr u64 kDefaultSeed = 0xFA17'2026'0001ULL;
    static constexpr u64 kRoomTextureId = 0xFA17'0001ULL;
    static constexpr u64 kFairyTextureId = 0xFA17'0002ULL;

    FairyVillage();

    void Reset(u64 seed = kDefaultSeed);
    void LoadFromContent(const GameContent& content);
    void LoadFromCatalog(const sim::PrototypeDb& catalog);
    void SetVanillaCaps(bool enabled) noexcept { m_vanilla_caps = enabled; }
    [[nodiscard]] bool VanillaCaps() const noexcept { return m_vanilla_caps; }
    void SetRngMode(sim::RngMode mode) noexcept { m_rng.SetMode(mode); }

    bool RecruitFairy(FairyMember member);
    u32 GrowPopulation(u32 count, StrView name_prefix = {});
    bool AssignJob(u32 fairy_id, FairyJob job, u32 room_index = 0u, sim::EventBus* events = nullptr,
                   AudioCueRing* cues = nullptr);
    bool BuildRoom(u32 room_index, RoomKind kind, u32 style = 0u);

    void StepTicks(u32 ticks, sim::EventBus* events = nullptr, AudioCueRing* cues = nullptr,
                   const sim::RulePipelineRegistry* rules = nullptr);
    void AdvanceBattles(u32 count);

    // All 10 room services.
    bool RestAtInn(u32 room_index, i64* out_fee = nullptr);
    [[nodiscard]] std::vector<RewardItem> WeaponShopStock(u32 room_index) const;
    [[nodiscard]] std::vector<RewardItem> ItemShopStock(u32 room_index) const;
    [[nodiscard]] std::vector<RewardItem> AntiqueShopStock(u32 room_index) const;
    bool SubmitCopyOrder(u32 room_index, u32 item_id, u32 item_price, u32 duration_ticks = kDefaultCopyDurationTicks);
    Opt<CopyOrder> CollectCopyOrder(u32 room_index, systems::Inventory* inventory = nullptr);
    NumbersResult PlayNumbersGame(u32 room_index, u32 guess, u32 difficulty = 0u, bool use_override = false,
                                  u32 target_override = 0u);
    bool SelectJukeboxTrack(u32 room_index, u32 track_id);
    bool LaunchExpedition(u32 fairy_id, ExpeditionTier tier, u32 duration_ticks = kDefaultExpeditionDurationTicks);
    [[nodiscard]] Str ConsultScholar(u32 room_index) const;
    Opt<RewardItem> ClaimFortuneGift(u32 room_index, systems::Inventory* inventory = nullptr);

    void BuildRender(FairyRenderBatch& out) const;
    void SubmitRender(const openbof::HostServiceTable* services, FairyRenderBatch& scratch) const;

    [[nodiscard]] usize FairyCount() const noexcept { return m_roster.size(); }
    [[nodiscard]] usize RoomCount() const noexcept { return m_rooms.size(); }
    [[nodiscard]] usize ExpeditionTableCount() const noexcept { return m_expedition_tables.size(); }
    [[nodiscard]] usize ActiveExpeditionCount() const noexcept { return m_active_expeditions.size(); }
    [[nodiscard]] usize GiftCount() const noexcept { return m_gifts.size(); }
    [[nodiscard]] usize NumbersPrizeCount() const noexcept { return m_numbers_prizes.size(); }
    [[nodiscard]] usize MenuLabelCount() const noexcept { return m_menu_labels.size(); }
    [[nodiscard]] StrView MenuLabel(usize index) const noexcept {
        return index < m_menu_labels.size() ? StrView{m_menu_labels[index]} : StrView{};
    }
    [[nodiscard]] u32 FoodStock() const noexcept { return m_food_stock; }
    [[nodiscard]] u32 UnclearedLots() const noexcept { return m_uncleared_lots; }
    [[nodiscard]] u32 BuildProgress() const noexcept { return m_build_progress; }
    [[nodiscard]] u32 Culture() const noexcept { return m_culture; }
    [[nodiscard]] u32 TotalBattles() const noexcept { return m_total_battles; }
    [[nodiscard]] u32 SelectedJukeboxTrack() const noexcept { return m_jukebox_track; }
    [[nodiscard]] Span<const ActiveExpedition> ActiveExpeditions() const noexcept { return m_active_expeditions; }
    [[nodiscard]] const FairyMember* FindFairy(u32 fairy_id) const noexcept;
    [[nodiscard]] const VillageRoom* FindRoom(u32 room_index) const noexcept;

private:
    void LoadFairies(const sim::PrototypeDb& catalog);
    void LoadExpeditions(const sim::PrototypeDb& catalog);
    void LoadGifts(const sim::PrototypeDb& catalog);
    void LoadNumbersPrizes(const sim::PrototypeDb& catalog);
    void InitZones();
    void StepWorkPower(u32 ticks, const sim::RulePipelineRegistry* rules);
    void StepExpeditions(u32 ticks, AudioCueRing* cues);
    void StepCopyOrders(u32 ticks);
    [[nodiscard]] FairyMember* FindFairyMut(u32 fairy_id) noexcept;
    [[nodiscard]] VillageRoom* FindRoomMut(u32 room_index) noexcept;
    [[nodiscard]] const ExpeditionTable* FindExpeditionTable(ExpeditionTier tier) const noexcept;
    [[nodiscard]] static u32 ExpeditionThreshold(ExpeditionTier tier) noexcept;

    std::vector<FairyMember> m_roster{};
    std::vector<VillageRoom> m_rooms{};
    std::vector<ExpeditionTable> m_expedition_tables{};
    std::vector<ActiveExpedition> m_active_expeditions{};
    std::vector<VillageGift> m_gifts{};
    std::vector<RewardItem> m_numbers_prizes{};
    std::vector<CopyOrder> m_copy_orders{};
    std::vector<Str> m_menu_labels{};

    sim::DeterministicRng m_rng{kDefaultSeed, sim::RngMode::Modern};
    bool m_vanilla_caps = false;
    u32 m_food_stock = kInitialFoodStock;
    u32 m_uncleared_lots = kInitialUnclearedLots;
    u32 m_build_progress = 0u;
    u32 m_culture = 1u;
    u32 m_total_battles = 0u;
    u32 m_jukebox_track = 0u;
    u32 m_next_fairy_id = 0u;
};

} // namespace bof3::fairy_village
