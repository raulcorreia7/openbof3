#pragma once

// All 17 BOF3 Masters hydrated from GameContent::catalog via CatalogView,
// including secondary stat/resistance modifiers, enrollment prerequisites,
// Bais/Lang/Lee/Wynn 3-level special rewards, and battle formations.

#include <bof3/systems/battle/contracts.hpp>
#include <bof3/systems/core/catalog_view.hpp>
#include <bof3/systems/core/rule_pipelines.hpp>
#include <bof3/systems/core/types.hpp>
#include <bof3/systems/party/progression.hpp>
#include <engine/core/memory/small_vector.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <array>

namespace bof3::party {

struct Character;
struct Inventory;
struct PartyRoster;

using ::core::i32;
using ::core::i64;
using ::core::Opt;
using ::core::Span;
using ::core::Str;
using ::core::StrID;
using ::core::StrView;
using ::core::u16;
using ::core::u32;
using ::core::u8;
using ::core::usize;

inline constexpr usize kMasterCount = 17u;
inline constexpr usize kMaxMasterMilestones = 6u;
inline constexpr usize kMaxMasterSecondaryMods = 4u;
inline constexpr u32 kSkillInkItemId = 88u;
inline constexpr u32 kSpecialMasterRewardLevels = 3u;
inline constexpr u32 kCupidsLyreAccessoryId = 15u;
inline constexpr u16 kMasterEmitaiEncounterId = 21u;
inline constexpr u32 kMasterEmitaiEnemyId = 0x4Bu;
inline constexpr u8 kDefaultUnlockedFormationMask = static_cast<u8>(
    (1u << static_cast<u8>(battle::FormationId::Normal)) | (1u << static_cast<u8>(battle::FormationId::Defense)) |
    (1u << static_cast<u8>(battle::FormationId::Magic)));

enum class MasterId : u8 {
    Bunyan = 0,
    Mygas = 1,
    Yggdrasil = 2,
    Dlonzo = 3,
    Fahl = 4,
    Durandal = 5,
    Giotto = 6,
    Hondara = 7,
    Emitai = 8,
    Deis = 9,
    Hachio = 10,
    Bais = 11,
    Lang = 12,
    Lee = 13,
    Wynn = 14,
    Ladon = 15,
    Meryleep = 16,
};

enum class MasterModKind : u8 {
    None = 0,
    FireResist,
    FrostResist,
    ElectricResist,
    EarthResist,
    WindResist,
    HolyResist,
    PsionicResist,
    StatusResist,
    DeathResist,
    SurpriseChance,
    ReprisalChance,
    CriticalChance,
    Evasion,
    Accuracy,
};

enum class MasterPrereqKind : u8 {
    None = 0,
    DonateAllZenny,        // Mygas
    GiveWisdomFruit,       // Yggdrasil (item 15)
    DistinctWeaponsCount,  // D'lonzo (15+ distinct weapons)
    BattlesWithoutRest,    // Fahl (30+ battles without resting)
    FishingPoints,         // Giotto (2000+ fishing points)
    PayZenny,              // Emitai (10000 Zenny)
    AwakenDeis,            // Deis (story flag)
    DeliverFourFoods,      // Hachio (4 specific foods mask 0x0F)
    WinHideAndSeek,        // Bais, Lang, Lee, Wynn
    CollectAllDragonGenes, // Ladon (18 dragon genes)
    GiveFlowerJewel,       // Meryleep (Flower Jewel)
};

// Bais, Lang, Lee, and Wynn grant special 3-level rewards instead of skill lessons.
enum class MasterSpecialRewardKind : u8 {
    None = 0,
    UnlockAttackFormation, // Bais (menu_flags |= 1 << CHAR_INDEX_TEEPO)
    GrantCupidsLyre,       // Lang (ACCESSORY_CUPIDS_LYRE)
    UnlockChainFormation,  // Lee  (menu_flags |= 1 << CHAR_INDEX_REI)
    UnlockRefugeFormation, // Wynn (menu_flags |= 1 << CHAR_INDEX_MOMO)
};

struct MasterPrerequisite {
    MasterPrereqKind kind = MasterPrereqKind::None;
    u32 threshold = 0u;
    u32 item_id = 0u;
    StrView description{};
};

struct MasterEnrollContext {
    i64 zenny = 0;
    u32 distinct_weapons = 0u;
    u32 battles_without_rest = 0u;
    u32 fishing_points = 0u;
    u32 unlocked_genes = 0u;
    u8 hachio_food_mask = 0u;
    bool has_wisdom_fruit = false;
    bool has_flower_jewel = false;
    bool deis_awakened = false;
    bool hide_and_seek_won = false;
    bool emitai_defeated = false;
    Inventory* inventory = nullptr;
};

struct MasterPrereqResult {
    bool satisfied = false;
    StrView reason{};
};

struct MasterSecondarySummary {
    std::array<i32, ElementalAffinity::kElementCount> resist_deltas{};
    i32 surprise_chance = 0;
    i32 reprisal_chance = 0;
    i32 critical_chance = 0;
    i32 evasion = 0;
    i32 accuracy = 0;
};

struct MasterStatDeltas {
    i32 hp = 0;
    i32 ap = 0;
    i32 power = 0;
    i32 defense = 0;
    i32 agility = 0;
    i32 intelligence = 0;

    [[nodiscard]] constexpr bool operator==(const MasterStatDeltas&) const noexcept = default;
};

struct MasterMilestone {
    u32 levels_required = 0u;
    u32 skill_id = 0u;
};

struct MasterSecondaryMod {
    MasterModKind kind = MasterModKind::None;
    i32 delta = 0;
};

struct MasterRecord {
    MasterId id = MasterId::Bunyan;
    StrView slug{};
    Str name{};
    MasterStatDeltas deltas{};
    std::array<MasterMilestone, kMaxMasterMilestones> milestones{};
    u8 milestone_count = 0u;
    MasterSpecialRewardKind special_reward = MasterSpecialRewardKind::None;
    u32 special_reward_levels = 0u;
    std::array<MasterSecondaryMod, kMaxMasterSecondaryMods> secondary_mods{};
    u8 secondary_mod_count = 0u;
    MasterPrerequisite prerequisite{};
    u16 battle_encounter_id = 0u;
    Opt<battle::FormationId> unlocked_formation{};
};

struct MasterApprenticeship {
    Opt<MasterId> current_master{};
    u32 levels_under_master = 0u;
    bool special_reward_claimed = false;
};

struct MasterLevelUpOutcome {
    MasterStatDeltas applied_deltas{};
    ::core::SmallVector<u32, kMaxMasterMilestones> unlocked_skills{};
    MasterSpecialRewardKind unlocked_special_reward = MasterSpecialRewardKind::None;
};

class MasterRoster {
public:
    MasterRoster();
    explicit MasterRoster(const core::CatalogView& catalog);

    void HydrateFromCatalog(const core::CatalogView& catalog);

    [[nodiscard]] const MasterRecord& Get(MasterId id) const noexcept;
    [[nodiscard]] const MasterRecord* FindBySlug(StrView slug) const noexcept;
    [[nodiscard]] Span<const MasterRecord> All() const noexcept { return m_records; }

    [[nodiscard]] MasterPrereqResult CheckPrerequisite(MasterId id, const MasterEnrollContext& ctx) const noexcept;
    [[nodiscard]] MasterPrereqResult TryEnrollWithPrerequisite(PartyRoster& roster, CharacterId member, MasterId id,
                                                               MasterEnrollContext& ctx) const;

    // Applies/removes a character's active Master's secondary_mods onto StatModifierList & ElementalAffinity.
    void ApplySecondaryMods(Character& member) const;
    static void RemoveSecondaryMods(Character& member) noexcept;
    [[nodiscard]] MasterSecondarySummary ComputeSecondaryModifiers(MasterId id) const noexcept;
    [[nodiscard]] MasterSecondarySummary ComputeSecondaryModifiers(const Character& member) const noexcept;

    // Applies Bais/Lang/Lee/Wynn 3-level special rewards (formation unlock bit or Cupid's Lyre item).
    static bool ClaimSpecialReward(MasterSpecialRewardKind reward, Inventory* inventory = nullptr,
                                   u8* unlocked_formations_mask = nullptr);
    [[nodiscard]] static constexpr bool IsFormationUnlocked(u8 unlocked_formations_mask,
                                                            battle::FormationId formation) noexcept {
        const auto bit = static_cast<u8>(formation);
        return bit < battle::kFormationCount && ((unlocked_formations_mask & static_cast<u8>(1u << bit)) != 0u);
    }

    static void Enroll(MasterApprenticeship& app, MasterId id) noexcept;
    static void Enroll(Character& member, MasterId id) noexcept;
    static void Enroll(PartyRoster& roster, CharacterId member, MasterId id) noexcept;

    static void Quit(MasterApprenticeship& app) noexcept;
    static void Quit(Character& member) noexcept;
    static void Quit(PartyRoster& roster, CharacterId member) noexcept;

    [[nodiscard]] static Opt<MasterId> CurrentMaster(const MasterApprenticeship& app) noexcept;
    [[nodiscard]] static Opt<MasterId> CurrentMaster(const Character& member) noexcept;
    [[nodiscard]] static Opt<MasterId> CurrentMaster(const PartyRoster& roster, CharacterId member) noexcept;

    // Advances apprenticeship by 1 level, updates unified CharacterProgression with any
    // newly unlocked milestone skills, and reports special rewards (Bais/Lang/Lee/Wynn).
    [[nodiscard]] MasterLevelUpOutcome ApplyLevelUp(MasterApprenticeship& app, CharacterProgression& prog,
                                                    CharacterId member_id = kInvalidCharacterId,
                                                    sim::RulePipelineRegistry* rules = nullptr,
                                                    ::core::FrameArena* arena = nullptr) const;
    [[nodiscard]] MasterLevelUpOutcome ApplyLevelUp(Character& member, CharacterId member_id = kInvalidCharacterId,
                                                    sim::RulePipelineRegistry* rules = nullptr,
                                                    ::core::FrameArena* arena = nullptr) const;
    [[nodiscard]] MasterLevelUpOutcome ApplyLevelUp(PartyRoster& roster, CharacterId member,
                                                    sim::RulePipelineRegistry* rules = nullptr,
                                                    ::core::FrameArena* arena = nullptr) const;

private:
    std::array<MasterRecord, kMasterCount> m_records{};
};

} // namespace bof3::party
