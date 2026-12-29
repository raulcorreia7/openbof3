#pragma once

// Interactive commu00..05 Fairy Village & Casino controller hydrated from CatalogView
// (fairy, expedition, village_gift, numbers_prize, village_menu, village_text).
// Covers fairy population/job assignment, hunting, clearing, building/shops, copy shop,
// music jukebox, art gallery, casino slots & numbers game, and explorer expeditions.

#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/core/catalog_view.hpp>
#include <bof3/systems/core/events.hpp>
#include <bof3/systems/core/game_rand.hpp>
#include <bof3/systems/core/psx_prim_emitter.hpp>
#include <bof3/systems/party/inventory.hpp>
#include <bof3/systems/party/party.hpp>
#include <engine/sim/event_bus.hpp>

#include <array>
#include <sdk/contract.hpp>
#include <vector>

namespace bof3::field {

using ::core::f32;
using ::core::i64;
using ::core::Opt;
using ::core::Span;
using ::core::Str;
using ::core::StrView;
using ::core::u32;
using ::core::u64;
using ::core::u8;
using ::core::usize;
inline constexpr usize kCommuOverlayCount = 6u; // commu00..commu05
inline constexpr u32 kRetailFairyCap = 60u;

enum class CommuZone : u8 {
    VillageHub = 0,     // commu00: population, jobs, hunting, clearing, building
    VillageMenus = 1,   // commu01: job menu, weapon/item/antique shops, inn
    CasinoAndArts = 2,  // commu02: casino numbers game, slots, jukebox, art gallery
    CopyAndExplore = 3, // commu03: copy shop & explorer expeditions
    ScholarAndGift = 4, // commu04: scholar counsel & fortune battle-milestone gifts
    ExpansionPlaza = 5, // commu05: village expansion & plaza events
};

enum class FairyJob : u8 {
    Idle = 0,
    RoomWork = 1,
    Hunt = 9,
    Clear = 10,
    Build = 11,
};

enum class VillageRoomKind : u8 {
    Empty = 0,
    Inn = 1,
    WeaponShop = 2,
    ItemShop = 3,
    AntiqueShop = 4,
    CopyShop = 5,
    Casino = 6,
    Jukebox = 7,
    ArtGallery = 8,
    Expeditions = 9,
    Scholar = 10,
    FortuneGift = 11,
    FortuneTeller = 12,
};

struct FortuneReading {
    u8 luck_tier = 0u; // 0..3 (poor, fair, good, great)
    Str message{};
};

enum class ExpeditionTier : u8 {
    Daytrip = 0,
    Nearby = 1,
    Distant = 2,
};

struct FairyRecord {
    u32 id = 0u;
    Str name{};
    u8 hunting = 1u;
    u8 strength = 1u;
    u8 business = 1u;
    u8 intelligence = 1u;
    f32 energy = 1.0f;
    FairyJob job = FairyJob::Idle;
    u32 assigned_room = 0u;
};

struct VillageReward {
    u32 item_id = 0u;
    u32 category = 0u;
};

struct VillageRoomSlot {
    u32 index = 0u;
    CommuZone zone = CommuZone::VillageHub;
    VillageRoomKind kind = VillageRoomKind::Empty;
    u32 level = 1u;
    bool built = false;
};

struct VillageCopyOrder {
    u32 room_index = 0u;
    u32 item_id = 0u;
    u32 item_price = 0u;
    u32 ticks_remaining = 0u;
    u32 copies = 1u;
    bool ready = false;
};

struct VillageExpedition {
    u32 fairy_id = 0u;
    ExpeditionTier tier = ExpeditionTier::Daytrip;
    u32 ticks_remaining = 0u;
    bool completed = false;
    bool succeeded = false;
    bool reward_claimed = false;
    VillageReward reward{};
};

struct VillageMilestoneGift {
    u32 id = 0u;
    u32 threshold_battles = 0u;
    VillageReward reward{};
    bool claimed = false;
};

struct FairyVillagePersistentState {
    std::vector<FairyRecord> roster{};
    std::vector<VillageRoomSlot> rooms{};
    std::vector<VillageExpedition> active_expeditions{};
    std::vector<VillageCopyOrder> copy_orders{};
    std::vector<VillageMilestoneGift> gifts{};
    std::vector<u32> unlocked_artworks{};
    u32 food_stock = 10u;
    u32 uncleared_lots = 20u;
    u32 build_progress = 0u;
    u32 culture = 1u;
    u32 total_battles = 0u;
    u32 casino_coins = 100u;
    u32 jukebox_track = 0u;
    bool vanilla_cap = false;
};

struct CasinoNumbersOutcome {
    bool won = false;
    u32 guess = 0u;
    u32 target = 0u;
    VillageReward prize{};
};

struct CasinoSlotsOutcome {
    static constexpr usize kReelCount = 3u;
    std::array<u8, kReelCount> reels{0u, 0u, 0u};
    u32 bet = 0u;
    u32 payout = 0u;
    bool jackpot = false;
};

struct FairyVillageRenderStats {
    usize room_quads = 0u;
    usize fairy_sprites = 0u;
};

class FairyVillageController {
public:
    static constexpr u32 kDefaultSeed = 0xC000'FA17u;

    FairyVillageController();

    void Reset(u32 seed = kDefaultSeed);
    void HydrateFromCatalog(const bof3::core::CatalogView& catalog);
    [[nodiscard]] FairyVillagePersistentState ExportState() const;
    void ImportState(const FairyVillagePersistentState& state);

    void SetVanillaCap(bool enabled) noexcept { m_vanilla_cap = enabled; }
    [[nodiscard]] bool VanillaCap() const noexcept { return m_vanilla_cap; }
    void SetActiveZone(CommuZone zone) noexcept { m_active_zone = zone; }
    [[nodiscard]] CommuZone ActiveZone() const noexcept { return m_active_zone; }

    // Population, jobs, hunting, clearing, building (commu00 / commu01 / commu05)
    bool RecruitFairy(FairyRecord fairy);
    u32 GrowPopulation(u32 count, StrView prefix = "Fairy");
    bool AssignJob(u32 fairy_id, FairyJob job, u32 room_index = 0u, sim::EventBus* events = nullptr);
    bool BuildRoom(u32 room_index, VillageRoomKind kind);
    void StepTicks(u32 ticks, party::Inventory* inventory = nullptr);
    void RecordBattles(u32 count) noexcept { m_total_battles += count; }
    // Retail battle-tick advancement (commu00/00/fairy_events.c): advances village jobs,
    // copy orders, expeditions, food upkeep, and natural growth per completed battle.
    void AdvanceBattles(u32 battles_completed, party::Inventory* inventory = nullptr);

    // Shops & Inn (commu01)
    bool RestAtInn(u32 room_index, i64* out_fee = nullptr) const;
    bool RestAtInn(u32 room_index, party::PartyRoster& roster, party::Inventory& inventory,
                   i64* out_fee = nullptr) const;
    [[nodiscard]] std::vector<VillageReward> ShopStock(u32 room_index) const;
    bool BuyFromVillageShop(u32 room_index, usize listing_index, party::Inventory& inventory,
                            i64 unit_price = 100) const;

    // Copy Shop & Expeditions (commu03)
    bool SubmitCopyOrder(u32 room_index, u32 item_id, u32 item_price, u32 duration_ticks = 4u);
    Opt<VillageCopyOrder> CollectCopyOrder(u32 room_index, party::Inventory* inventory = nullptr);
    bool LaunchExpedition(u32 fairy_id, ExpeditionTier tier, u32 duration_ticks = 3u);
    u32 CollectCompletedExpeditions(party::Inventory* inventory = nullptr);

    // Casino Numbers, Casino Slots, Music Jukebox, Art Gallery (commu02)
    CasinoNumbersOutcome PlayNumbersGame(u32 room_index, u32 guess, u32 difficulty = 0u,
                                         party::Inventory* inventory = nullptr, Opt<u32> target_override = {});
    CasinoSlotsOutcome SpinSlots(u32 room_index, u32 bet_coins);
    bool BuyCasinoCoins(u32 room_index, u32 coin_count, party::Inventory& inventory);
    bool SelectJukeboxTrack(u32 room_index, u32 track_id);
    bool UnlockArtwork(u32 room_index, u32 art_id);
    void AddCasinoCoins(u32 coins) noexcept { m_casino_coins += coins; }

    // Scholar, Fortune Teller & Fortune Gift (commu04)
    [[nodiscard]] Str ConsultScholar(u32 room_index) const;
    [[nodiscard]] Opt<FortuneReading> ConsultFortuneTeller(u32 room_index);
    Opt<VillageReward> ClaimFortuneGift(u32 room_index, party::Inventory* inventory = nullptr);

    FairyVillageRenderStats Render(story::PsxPrimEmitter& emitter, u64 atlas_texture_id = 0xFA170001ULL) const;

    [[nodiscard]] usize FairyCount() const noexcept { return m_roster.size(); }
    [[nodiscard]] Span<const FairyRecord> Fairies() const noexcept { return m_roster; }
    [[nodiscard]] usize RoomCount() const noexcept { return m_rooms.size(); }
    [[nodiscard]] Span<const VillageRoomSlot> Rooms() const noexcept { return m_rooms; }
    [[nodiscard]] usize ExpeditionTableCount() const noexcept { return m_expedition_tables.size(); }
    [[nodiscard]] usize GiftCount() const noexcept { return m_gifts.size(); }
    [[nodiscard]] Span<const VillageMilestoneGift> Gifts() const noexcept { return m_gifts; }
    [[nodiscard]] Span<const VillageCopyOrder> ActiveCopyOrders() const noexcept { return m_copy_orders; }
    [[nodiscard]] usize NumbersPrizeCount() const noexcept { return m_numbers_prizes.size(); }
    [[nodiscard]] usize MenuLabelCount() const noexcept { return m_menu_labels.size(); }
    [[nodiscard]] u32 FoodStock() const noexcept { return m_food_stock; }
    [[nodiscard]] u32 UnclearedLots() const noexcept { return m_uncleared_lots; }
    [[nodiscard]] u32 BuildProgress() const noexcept { return m_build_progress; }
    [[nodiscard]] u32 Culture() const noexcept { return m_culture; }
    [[nodiscard]] u32 TotalBattles() const noexcept { return m_total_battles; }
    [[nodiscard]] u32 CasinoCoins() const noexcept { return m_casino_coins; }
    [[nodiscard]] u32 SelectedJukeboxTrack() const noexcept { return m_jukebox_track; }
    [[nodiscard]] Span<const u32> UnlockedArtworks() const noexcept { return m_unlocked_artworks; }
    [[nodiscard]] Span<const VillageExpedition> ActiveExpeditions() const noexcept { return m_active_expeditions; }
    [[nodiscard]] const FairyRecord* FindFairy(u32 fairy_id) const noexcept;
    [[nodiscard]] const VillageRoomSlot* FindRoom(u32 room_index) const noexcept;

private:
    void InitDefaultRooms();
    void ResolveExpedition(VillageExpedition& exp, party::Inventory* inventory);

    bof3::core::GameRand m_rng{kDefaultSeed};
    CommuZone m_active_zone = CommuZone::VillageHub;
    bool m_vanilla_cap = false;

    std::vector<FairyRecord> m_roster{};
    std::vector<VillageRoomSlot> m_rooms{};
    std::vector<std::vector<VillageReward>> m_expedition_tables{};
    std::vector<VillageExpedition> m_active_expeditions{};
    std::vector<VillageMilestoneGift> m_gifts{};
    std::vector<VillageReward> m_numbers_prizes{};
    std::vector<VillageCopyOrder> m_copy_orders{};
    std::vector<Str> m_menu_labels{};
    std::vector<Str> m_village_texts{};
    std::vector<u32> m_unlocked_artworks{};

    u32 m_food_stock = 10u;
    u32 m_uncleared_lots = 20u;
    u32 m_build_progress = 0u;
    u32 m_culture = 1u;
    u32 m_total_battles = 0u;
    u32 m_casino_coins = 100u;
    u32 m_jukebox_track = 0u;
};

} // namespace bof3::field
