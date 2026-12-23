#pragma once

// All 17 retail Masters, level-up stat deltas, milestone lessons, secondary modifiers, and SkillInk transfer.

#include <bof3/systems/party.hpp>
#include <bof3/systems/stats.hpp>
#include <bof3/types.hpp>
#include <engine/base/containers/small_vector.hpp>
#include <engine/base/strings.hpp>
#include <engine/sim/luau_host.hpp>

#include <array>
#include <entt/entity/registry.hpp>
#include <span>
#include <vector>

namespace bof3 {

inline constexpr usize kMasterCount = 17u;
inline constexpr usize kMaxMasterMilestones = 6u;
inline constexpr usize kMaxMasterMods = 4u;
inline constexpr u32 kSkillInkItemId = 88u;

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
    HolyResist,
    StatusResist,
    DeathResist,
    SurpriseChance,
    Evasion,
    Accuracy,
    CriticalChance,
};

struct MasterStatDeltas {
    i32 hp = 0;
    i32 ap = 0;
    i32 power = 0;
    i32 defense = 0;
    i32 agility = 0;
    i32 intelligence = 0;
};

struct MasterMilestone {
    u32 levels_required = 0u;
    u32 skill_id = 0u;
};

struct MasterStatMod {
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
    std::array<MasterStatMod, kMaxMasterMods> secondary_mods{};
    u8 secondary_mod_count = 0u;
};

struct SkillTransferResult {
    bool transferred = false;
    u32 skill_id = 0u;
    u32 remaining_ink = 0u;
};

struct SkillBook {
    std::vector<u32> learned_skills{};

    [[nodiscard]] bool HasSkill(u32 skill_id) const noexcept;
    bool AddSkill(u32 skill_id);
    bool RemoveSkill(u32 skill_id) noexcept;
};

class MasterRoster {
public:
    MasterRoster();

    void HydrateFromCatalog(const sim::PrototypeDb& catalog);

    [[nodiscard]] const MasterRecord& Get(MasterId id) const noexcept;
    [[nodiscard]] const MasterRecord* FindBySlug(StrView slug) const noexcept;
    [[nodiscard]] Span<const MasterRecord> All() const noexcept { return m_records; }
    [[nodiscard]] systems::MasterSpec ToSystemSpec(MasterId id) const;

    void Enroll(entt::registry& reg, entt::entity actor, MasterId id) const;
    static void Quit(entt::registry& reg, entt::entity actor);
    [[nodiscard]] Opt<MasterId> CurrentMaster(const entt::registry& reg, entt::entity actor) const noexcept;

    // Applies per-level stat deltas (including negative deltas) and returns unlocked milestone skill IDs.
    core::SmallVector<u32, kMaxMasterMilestones> ApplyLevelUp(entt::registry& reg, entt::entity actor,
                                                              bool vanilla_caps) const;

    // Transfers a skill between party members using one SkillInk from the supplied count.
    static SkillTransferResult TransferSkillWithInk(entt::registry& reg, entt::entity from_actor, entt::entity to_actor,
                                                    u32 skill_id, u32& skill_ink_count);

private:
    static core::StrID MakeSkillStrID(u32 skill_id);
    static void ApplyDeltas(systems::BaseAttributes& base, const MasterStatDeltas& deltas, bool vanilla_caps) noexcept;

    std::array<MasterRecord, kMasterCount> m_records{};
};

} // namespace bof3
