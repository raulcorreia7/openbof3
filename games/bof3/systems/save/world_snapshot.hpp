#pragma once

// [bof3:save-game] Abstracted BOF3 SaveGame domain model, OBWS binary snapshot,
// JSON serializer, zstd-compressed OBSV ArchiveFormat, and isolated MemoryCardFormat boundary.

#include <bof3/systems/core/play_clock.hpp>
#include <bof3/systems/core/types.hpp>
#include <engine/core/memory/dynamic_bitset.hpp>
#include <engine/core/random/rng.hpp>
#include <engine/core/save/archive.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/vfs/mount.hpp>

#include <array>
#include <memory>
#include <utility>
#include <vector>

namespace bof3 {
struct GameContent;
struct ScenarioState;
namespace core {
class Flags;
} // namespace core
namespace field {
struct FairyVillagePersistentState;
struct FishingPersistentState;
} // namespace field
namespace party {
struct Character;
struct Inventory;
struct PartyRoster;
} // namespace party
} // namespace bof3

namespace bof3::save {

using ::core::byte;
using ::core::ByteSpan;
using ::core::DynamicBitset;
using ::core::Expected;
using ::core::f32;
using ::core::f64;
using ::core::i32;
using ::core::i64;
using ::core::i8;
using ::core::Str;
using ::core::StrView;
using ::core::u16;
using ::core::u32;
using ::core::u64;
using ::core::u8;
using ::core::usize;

inline constexpr u32 kWorldSnapshotMagic = 0x5357424Fu; // "OBWS"
inline constexpr u32 kWorldSnapshotVersion = 2u;
inline constexpr usize kMaxWorldSnapshotBytes = usize{16} * 1024u * 1024u;
inline constexpr usize kMaxSaveDecodeBudgetBytes = usize{32} * 1024u * 1024u;
inline constexpr usize kMaxExtendedFlagBits = 1'048'576u; // 128 KiB bitmap max
inline constexpr usize kMaxSaveJsonDepth = 32u;

enum class Format : u8 {
    Binary = 0,
    Archive,
    Json,
    MemoryCard,
    RawPs1Block,
};

enum class SaveError : u8 {
    None = 0,
    InvalidMagic,
    UnsupportedVersion,
    Truncated,
    ChecksumMismatch,
    Malformed,
    CompressionError,
    SlotNotFound,
    FileError,
};

struct PlayClock {
    u64 hours = 0u;
    u8 minutes = 0u;
    u8 seconds = 0u;
    u8 thirtieths = 0u;
    bool operator==(const PlayClock&) const noexcept = default;
};

struct GameRand {
    u32 retail_seed = 1u;   // Canonical PS1 LCG: seed = seed * 0x41C64E6D + 0x3039
    u64 sideband_seed = 0u; // Widescreen/visual sideband stream
    u8 rng_mode = 0u;       // 0 = Retail/Classic
    u8 battle_mode = 0u;
    ::core::Xoshiro256PlusPlus::State world_state{};
    ::core::Xoshiro256PlusPlus::State battle_state{};
    bool operator==(const GameRand&) const noexcept = default;
};

struct FlagBank {
    std::array<std::array<u8, 8>, 20> scenario_rows{};
    std::array<u8, 40> event_flags{};
    std::array<u8, 32> chest_flags{};
    std::array<u8, 32> search_spot_flags{};
    std::array<u32, 8> encountered_enemies{};
    std::array<u32, 8> identified_enemies{};
    std::array<u32, 8> learned_abilities{};
    u32 found_genes = 0u;
    std::vector<u8> masters_met{};
    std::vector<u8> masters_apprenticed{};
    DynamicBitset extended_flags{};

    void SetExtendedFlag(usize bit, bool value = true) {
        if (bit >= extended_flags.size()) {
            extended_flags.resize(bit + 1u, false);
        }
        extended_flags.Set(bit, value);
    }

    [[nodiscard]] bool TestExtendedFlag(usize bit) const noexcept { return extended_flags.Test(bit); }

    bool operator==(const FlagBank&) const noexcept = default;
};

struct ModBagEntry {
    Str mod_id{};
    Str key{};
    u8 value_kind = 0u; // 0 = bool, 1 = i64, 2 = f64, 3 = Str
    bool bool_val = false;
    i64 int_val = 0;
    f64 float_val = 0.0;
    Str str_val{};
    bool operator==(const ModBagEntry&) const noexcept = default;
};

struct PartyMember {
    u32 character_id = 0u;
    Str name{};
    u8 age_stage = 0u;
    bool joined = false;
    bool active = false;
    bool is_leader = false;
    u32 level = 1u;
    u64 exp = 0u;
    i64 hp = 0;
    i64 max_hp = 1;
    i64 ap = 0;
    i64 max_ap = 1;
    i64 power = 0;
    i64 defense = 0;
    i64 agility = 0;
    i64 intelligence = 0;
    i64 willpower = 0;
    u32 status_mask = 0u;
    i32 fatigue = 0;
    u32 master_id = 0u;
    u32 master_level = 0u;
    bool master_special_reward_claimed = false;
    std::vector<u32> equip_slots{}; // Weapon, Shield, Helm, Armor, Acc1, Acc2 (+ modded slots)
    std::vector<u32> learned_abilities{};
    std::vector<u32> learned_enemy_skills{};
    std::vector<u32> spliced_genes{};
    bool dragon_transformed = false;
    u32 dragon_form_id = 0u;
    std::array<u8, 9u> elemental_resistances{2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u, 2u};
    std::vector<ModBagEntry> mod_entries{};
    bool operator==(const PartyMember&) const noexcept = default;
};

struct ItemStack {
    u32 item_id = 0u;
    u32 category = 0u;
    i64 quantity = 0;
    u64 prototype_hash = 0u;
    bool operator==(const ItemStack&) const noexcept = default;
};

struct Inventory {
    i64 zenny = 0;
    std::vector<ItemStack> stacks{};
    std::vector<u32> vital_items{};
    std::vector<u32> ability_stock{};
    bool operator==(const Inventory&) const noexcept = default;
};

struct FieldActor {
    u32 actor_id = 0u;
    i32 x_fixed = 0; // 16.16 fixed-point
    i32 y_fixed = 0;
    i32 z_fixed = 0;
    u8 facing = 0u;
    u8 anim_id = 0u;
    u8 state = 0u;
    bool visible = true;
    bool operator==(const FieldActor&) const noexcept = default;
};

struct FieldState {
    u32 area_id = 0u;
    Str area_slug{};
    i32 player_x_fixed = 0;
    i32 player_y_fixed = 0;
    i32 player_z_fixed = 0;
    u8 player_facing = 0u;
    f32 camera_yaw_deg = 0.0f;
    u16 camera_angle_12bit = 0u;
    u32 encounter_gauge = 0u;
    u32 step_counter = 0u;
    u32 return_area_id = 0u;
    i32 return_x_fixed = 0;
    i32 return_y_fixed = 0;
    u8 return_pending = 0u;
    std::vector<FieldActor> actors{};
    bool operator==(const FieldState&) const noexcept = default;
};

struct BattleEnemy {
    u32 enemy_id = 0u;
    Str name{};
    i64 hp = 0;
    i64 max_hp = 1;
    i64 ap = 0;
    i64 max_ap = 0;
    u32 status_mask = 0u;
    u8 ai_phase = 0u;
    bool alive = true;
    bool operator==(const BattleEnemy&) const noexcept = default;
};

struct BattleState {
    bool in_battle = false;
    u32 encounter_id = 0u;
    u32 turn_number = 0u;
    u8 phase = 0u;
    u8 active_actor_index = 0u;
    u8 command_cursor = 0u;
    u8 target_cursor = 0u;
    u64 pending_exp = 0u;
    u64 pending_zenny = 0u;
    std::vector<u32> pending_drops{};
    std::vector<u8> turn_queue{};
    std::vector<BattleEnemy> enemies{};
    bool operator==(const BattleState&) const noexcept = default;
};

struct ScriptVmState {
    u32 scenario_id = 0u;
    u8 scene_step = 0u;
    u8 scene_substep = 0u;
    u16 scene_event_timer = 0u;
    std::array<i32, 4> script_vars{};
    u32 vm_pc = 0u;
    u32 vm_wait_ticks = 0u;
    std::vector<u32> vm_call_stack{};
    u32 active_dialogue_id = 0u;
    u32 active_dialogue_cursor = 0u;
    bool operator==(const ScriptVmState&) const noexcept = default;
};

struct DesertCrossing {
    u16 clock = 0u;
    u8 days = 0u;
    u8 reserve = 0u;
    bool operator==(const DesertCrossing&) const noexcept = default;
};

struct Progression {
    u32 chapter = 0u;
    u32 battle_count = 0u;
    u32 total_zenny_earned = 0u;
    u32 chests_opened = 0u;
    u32 search_spots_found = 0u;
    u32 fishing_sessions = 0u;
    u8 fishing_rank = 0u;
    u8 master_battle_streak = 0u;
    i8 fairy_count = 0;
    u8 fairy_culture = 0u;
    u8 fairy_job_progress = 0u;
    DesertCrossing desert{};
    bool operator==(const Progression&) const noexcept = default;
};

struct Config {
    i8 message_speed = 1;
    u8 window_style = 0u;
    u8 window_clut = 0u;
    bool mono_sound = false;
    bool autorun = false;
    u8 controller_preset = 0u;
    bool widescreen = false;
    u8 ui_backend = 0u; // 0 = retail, 1 = document
    bool operator==(const Config&) const noexcept = default;
};

struct SavedIdCount {
    u32 id = 0u;
    u32 value = 0u;
    bool operator==(const SavedIdCount&) const noexcept = default;
};

struct SavedFishingState {
    bool initialized = false;
    std::vector<SavedIdCount> record_cm{};
    std::vector<SavedIdCount> fish_bag{};
    u32 total_points = 0u;
    u32 coins = 0u;
    u32 snaps = 0u;
    u32 escapes = 0u;
    u32 trades_completed = 0u;
    u32 selected_rod_id = 46u;
    u32 selected_lure_id = 28u;
    bool operator==(const SavedFishingState&) const noexcept = default;
};

struct SavedFairyRecord {
    u32 id = 0u;
    Str name{};
    u8 hunting = 1u;
    u8 strength = 1u;
    u8 business = 1u;
    u8 intelligence = 1u;
    f32 energy = 1.0f;
    u8 job = 0u;
    u32 assigned_room = 0u;
    bool operator==(const SavedFairyRecord&) const noexcept = default;
};

struct SavedVillageRoom {
    u32 index = 0u;
    u8 zone = 0u;
    u8 kind = 0u;
    u32 level = 1u;
    bool built = false;
    bool operator==(const SavedVillageRoom&) const noexcept = default;
};

struct SavedVillageExpedition {
    u32 fairy_id = 0u;
    u8 tier = 0u;
    u32 ticks_remaining = 0u;
    bool completed = false;
    bool succeeded = false;
    bool reward_claimed = false;
    u32 reward_item_id = 0u;
    u32 reward_category = 0u;
    bool operator==(const SavedVillageExpedition&) const noexcept = default;
};

struct SavedVillageCopyOrder {
    u32 room_index = 0u;
    u32 item_id = 0u;
    u32 item_price = 0u;
    u32 ticks_remaining = 0u;
    u32 copies = 1u;
    bool ready = false;
    bool operator==(const SavedVillageCopyOrder&) const noexcept = default;
};

struct SavedVillageGift {
    u32 id = 0u;
    u32 threshold_battles = 0u;
    u32 reward_item_id = 0u;
    u32 reward_category = 0u;
    bool claimed = false;
    bool operator==(const SavedVillageGift&) const noexcept = default;
};

struct SavedFairyVillageState {
    bool initialized = false;
    std::vector<SavedFairyRecord> roster{};
    std::vector<SavedVillageRoom> rooms{};
    std::vector<SavedVillageExpedition> active_expeditions{};
    std::vector<SavedVillageCopyOrder> copy_orders{};
    std::vector<SavedVillageGift> gifts{};
    std::vector<u32> unlocked_artworks{};
    u32 food_stock = 10u;
    u32 uncleared_lots = 20u;
    u32 build_progress = 0u;
    u32 culture = 1u;
    u32 total_battles = 0u;
    u32 casino_coins = 100u;
    u32 jukebox_track = 0u;
    bool vanilla_cap = false;
    bool operator==(const SavedFairyVillageState&) const noexcept = default;
};

inline constexpr u8 kInitialUnlockedFormationsMask = 0x15u; // Normal(0) | Defense(2) | Magic(4)

struct PersistentMinigameState {
    SavedFishingState fishing{};
    SavedFairyVillageState fairy_village{};
    std::vector<u32> skill_notes{};
    u8 unlocked_formations_mask = kInitialUnlockedFormationsMask;
    u32 battles_without_rest = 0u;
    u8 hachio_food_mask = 0u;
    u8 selected_build_room_kind = 1u;
    u32 selected_copy_item_index = 0u;
    u32 casino_numbers_guess = 0u;
    bool operator==(const PersistentMinigameState&) const noexcept = default;
};

// Complete engine-agnostic SaveGame domain model (zero PS1 wire-struct dependencies).
struct SaveGame {
    u8 game_mode = 0u;
    u8 return_mode = 0u;
    Str hero_name{"Ryu"};
    u64 tick_count = 0u;
    u64 save_count = 0u;
    PlayClock play_clock{};
    GameRand rng{};
    Config config{};
    FlagBank flags{};
    Progression progression{};
    std::vector<PartyMember> party{};
    Inventory inventory{};
    FieldState field{};
    BattleState battle{};
    ScriptVmState vm{};
    PlayClock celerity_timer{};
    PlayClock bonebreak_timer{};
    std::vector<i32> flag_variables{};
    // Preserve unmodeled bytes and sparse records from an imported card across native saves.
    std::vector<u8> retail_payload{};
    u8 return_facing = 0u;
    std::vector<u8> mod_state_bytes{};
    PersistentMinigameState minigames{};
    bool operator==(const SaveGame&) const noexcept = default;
};

// Fast binary hot-reload serialization ("OBWS" format).
[[nodiscard]] std::vector<byte> SerializeSaveGame(const SaveGame& game);
[[nodiscard]] Expected<SaveGame, SaveError> DeserializeSaveGame(ByteSpan bytes);

// Human-readable JSON round-trip.
[[nodiscard]] Str ToJSON(const SaveGame& game);
[[nodiscard]] Expected<SaveGame, SaveError> FromJSON(StrView json_text);

// Portable zstd-compressed OBSV archive format dogfooding io::ISaveSlotStore + io::SaveArchive.
struct ArchiveFormat {
    static constexpr StrView kDefaultSlotId = "slot01";
    static constexpr StrView kDefaultTitle = "Breath of Fire III";

    [[nodiscard]] static Expected<void, SaveError> SaveToSlot(io::ISaveSlotStore& store, StrView slot_id,
                                                              const SaveGame& game, StrView title = kDefaultTitle);
    [[nodiscard]] static Expected<SaveGame, SaveError> LoadFromSlot(const io::ISaveSlotStore& store, StrView slot_id);
    [[nodiscard]] static Expected<std::vector<byte>, SaveError>
    Encode(const SaveGame& game, StrView slot_id = kDefaultSlotId, StrView title = kDefaultTitle);
    [[nodiscard]] static Expected<SaveGame, SaveError> Decode(ByteSpan archive_bytes, StrView slot_id = {});
};

// A host profile supplies the writable mount. Preview and headless sessions
// without a profile keep their own isolated set of slots in memory.
class SlotStorage {
public:
    // Retain data whose owner is the save itself, such as fairy records
    // and bestiary bits, while the playable state lives in the scene host.
    void Resume(const SaveGame& game);
    void CaptureRetainedData(SaveGame& game) const;
    void Bind(std::shared_ptr<const io::WritableMount> mount) { m_mount = std::move(mount); }
    [[nodiscard]] Expected<void, SaveError> WriteFile(StrView path, const SaveGame& game);
    [[nodiscard]] Expected<SaveGame, SaveError> ReadFile(StrView path) const;

private:
    std::shared_ptr<const io::WritableMount> m_mount;
    io::MemorySaveSlotStore m_memory{"bof3"};
    FlagBank m_flags;
    Progression m_progression;
    std::vector<u8> m_retail_payload;
    std::vector<u32> m_ability_stock;
};

// Isolated PS1 Memory Card / 0x10B0 compatibility boundary (implemented exclusively in memory_card.cpp).
struct MemoryCardFormat {
    [[nodiscard]] static Expected<SaveGame, SaveError> ImportMemoryCard(ByteSpan mcr_bytes, u32 slot_1_based = 0u);
    [[nodiscard]] static Expected<std::vector<byte>, SaveError>
    ExportMemoryCard(const SaveGame& game, u32 slot_1_based = 1u, StrView title = "BREATH OF FIRE III");
    [[nodiscard]] static Expected<SaveGame, SaveError> ImportPs1Block(ByteSpan block_bytes);
    [[nodiscard]] static Expected<std::vector<byte>, SaveError> ExportRawPs1Block(const SaveGame& game);
};

// Abstracted save/load entry points with magic-sniffing (OBSV / OBWS / JSON '{' / .mcr 'MC' / PS1 'SC' / raw 0x10B0).
[[nodiscard]] Expected<std::vector<byte>, SaveError> Save(const SaveGame& game, Format format = Format::Archive);
[[nodiscard]] Expected<SaveGame, SaveError> Load(ByteSpan bytes);

// Direct non-ECS capture/restore bridges between live PartyRoster/Inventory/Flags/PlayClock/ScenarioState
// and SaveGame (OBWS binary, OBSV zstd archive, JSON, and PS1 .mcr round-trip).
[[nodiscard]] PartyMember CapturePartyMember(const party::Character& ch, bool is_leader, bool is_active);
CharacterId RestorePartyMember(const PartyMember& pm, party::PartyRoster& roster, party::Inventory& inventory,
                               const GameContent* content, usize slot);

void CapturePartyRoster(const party::PartyRoster& roster, SaveGame& out_game);
void RestorePartyRoster(const SaveGame& game, party::PartyRoster& out_roster, party::Inventory& out_inventory,
                        const GameContent* content = nullptr);

void CaptureInventory(const party::Inventory& inventory, const GameContent* content, SaveGame& out_game);
void RestoreInventory(const SaveGame& game, party::Inventory& out_inventory);

void CaptureFlagsAndClock(const bof3::core::Flags& flags, const bof3::core::PlayClock::State& clock,
                          const ScenarioState* scenario, SaveGame& out_game);
void RestoreFlagsAndClock(const SaveGame& game, bof3::core::Flags& out_flags, bof3::core::PlayClock::State& out_clock,
                          ScenarioState* out_scenario = nullptr);

[[nodiscard]] SavedFishingState CaptureFishingState(const field::FishingPersistentState& state);
[[nodiscard]] field::FishingPersistentState RestoreFishingState(const SavedFishingState& saved);
[[nodiscard]] SavedFairyVillageState CaptureFairyVillageState(const field::FairyVillagePersistentState& state);
[[nodiscard]] field::FairyVillagePersistentState RestoreFairyVillageState(const SavedFairyVillageState& saved);

// Deprecated aliases retained during Wave 9.5 scene transition.
using SnapshotError = SaveError;
using WorldSnapshot = SaveGame;
using SnapshotPlayClock = PlayClock;
using SnapshotGameRand = GameRand;
using SnapshotFlagBank = FlagBank;
using SnapshotPartyMember = PartyMember;
using SnapshotItemStack = ItemStack;
using SnapshotInventory = Inventory;
using SnapshotFieldActor = FieldActor;
using SnapshotFieldState = FieldState;
using SnapshotBattleEnemy = BattleEnemy;
using SnapshotBattleState = BattleState;
using SnapshotScriptVmState = ScriptVmState;
using SnapshotProgression = Progression;
using SnapshotConfig = Config;

[[nodiscard]] inline std::vector<byte> SerializeWorldSnapshot(const SaveGame& snap) {
    return SerializeSaveGame(snap);
}
[[nodiscard]] inline Expected<SaveGame, SaveError> DeserializeWorldSnapshot(ByteSpan bytes) {
    return DeserializeSaveGame(bytes);
}

} // namespace bof3::save
