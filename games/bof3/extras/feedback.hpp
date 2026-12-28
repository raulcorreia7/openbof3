#pragma once

// Zero-heap-alloc combat/field/minigame/UI feedback event vocabulary and fixed-capacity ring queue
// matching bof3-enhanced Wave 2 (feedback_queue.h ABI v2) without Bof3* prefixes.

#include <engine/core/scalars.hpp>
#include <engine/core/types.hpp>

#include <array>
#include <optional>

namespace bof3::extras {

using ::core::f32;
using ::core::i16;
using ::core::Opt;
using ::core::u16;
using ::core::u32;
using ::core::u64;
using ::core::u8;
using ::core::usize;

inline constexpr u16 kFeedbackEventAbiVersion = 2u;
inline constexpr i16 kFeedbackCoordUnset = -32768;
inline constexpr u8 kFeedbackNoActorSlot = 0xFFu;
inline constexpr u32 kFeedbackCategoryAllMask = 0x1Fu;

inline constexpr u8 kFeedbackStyleFlavorMask = 0x0Fu;
inline constexpr u8 kFeedbackFlagBoss = 0x10u;
inline constexpr u8 kFeedbackFlagSevere = 0x20u;

enum class FeedbackCategory : u8 {
    Combat = 0,
    Field = 1,
    Minigame = 2,
    MenuUi = 3,
    Mod = 4,
};

[[nodiscard]] constexpr u32 FeedbackCategoryBit(FeedbackCategory category) noexcept {
    return u32{1u} << static_cast<u32>(category);
}

enum class FeedbackCue : u16 {
    // Core battle/field cues.
    SpellCast = 0,
    DragonShift,
    BossRoar,
    FishingBite,
    ChestOpen,
    Heartbeat,

    // Battle.
    OutgoingHit,
    OutgoingCrit,
    IncomingHit,
    IncomingCrit,
    PartyKo,
    Heal,
    Revive,
    StatusInflict,
    StatusRecover,
    PoisonTick,
    Preemptive,
    EnemyDefeat,
    Victory,
    Defeat,
    EscapeSuccess,
    EscapeFail,
    LevelUp,
    BattleStart,

    // Field & world.
    Encounter,
    FloorDamage,
    DesertWaterLow,
    Interact,
    PartyRest,
    KeyItem,
    AreaTransition,

    // Minigames.
    FishingCast,
    FishingSplash,
    FishingReelSlow,
    FishingReelFast,
    FishingTensionWarn,
    FishingTensionTight,
    FishingTensionSlack,
    FishingLineSnap,
    FishingCatch,
    FishingRecordCatch,
    FishingTrade,
    DishScore,
    WoodchopPass,
    WoodchopFail,
    CasinoPayout,
    FairyNews,

    // Menu / UI / common SE.
    UiCursorMove,
    UiCursorTab,
    UiPanelOpen,
    UiConfirm,
    UiPrimaryConfirm,
    UiTitleConfirm,
    UiCancel,
    UiError,
    UiEquip,
    UiSave,
    UiLoad,
    UiItemUse,
    UiSkillLearn,
    UiMasterEnroll,
    UiMasterQuit,
    UiSort,

    // Rich combat, field, and minigame cues (ABI v2).
    ParryBlock,
    Miss,
    SpellImpact,
    DragonRevert,
    SuperComboStep,
    FieldFootstep,
    FieldDash,
    DoorWarp,
    CampInn,
    FishingNibble,

    Count,
};

enum class FeedbackAbilityCategory : u8 {
    Unknown = 0,
    Physical = 1,
    Offensive = 2,
    Support = 3,
    Status = 4,
    Heal = 5,
    Breath = 6,
    Dragon = 7,
};

enum class FeedbackSurfaceType : u8 {
    Unknown = 0,
    Stone = 1,
    Grass = 2,
    Wood = 3,
    Water = 4,
    Sand = 5,
    Metal = 6,
    Snow = 7,
};

enum class FeedbackFlavor : u8 {
    Default = 0,
    Fire = 1,
    Frost = 2,
    Electric = 3,
    Earth = 4,
    Wind = 5,
    Holy = 6,
    Psionic = 7,
    Breath = 8,
    HeavyVisual = 9,
};

struct FeedbackEvent {
    FeedbackCue cue = FeedbackCue::SpellCast;
    FeedbackCategory category = FeedbackCategory::Combat;
    u8 style = 0u;
    f32 intensity = 0.0f;
    u16 abi_version = kFeedbackEventAbiVersion;
    u16 spell_id = 0u;
    u16 element_mask = 0u;
    FeedbackAbilityCategory ability_category = FeedbackAbilityCategory::Unknown;
    u8 power = 0u;
    u8 combo_step = 0u;
    u8 actor_slot = kFeedbackNoActorSlot;
    FeedbackSurfaceType surface_type = FeedbackSurfaceType::Unknown;
    bool aoe = false;
    bool boss_flag = false;
    f32 damage_ratio = 0.0f;
    i16 screen_x = kFeedbackCoordUnset;
    i16 screen_y = kFeedbackCoordUnset;
    i16 origin_x = kFeedbackCoordUnset;
    i16 origin_y = kFeedbackCoordUnset;
    u16 status_mask = 0u;
    u32 form_genes = 0u;

    [[nodiscard]] constexpr FeedbackFlavor Flavor() const noexcept {
        return static_cast<FeedbackFlavor>(style & kFeedbackStyleFlavorMask);
    }

    [[nodiscard]] constexpr bool HasScreenCoords() const noexcept {
        return screen_x != kFeedbackCoordUnset && screen_y != kFeedbackCoordUnset;
    }

    [[nodiscard]] constexpr bool HasOriginCoords() const noexcept {
        return origin_x != kFeedbackCoordUnset && origin_y != kFeedbackCoordUnset;
    }
};

class FeedbackQueue {
public:
    static constexpr usize kCapacity = 64u;

    constexpr void SetEnabledMask(u32 mask) noexcept {
        m_enabled_mask = mask;
        if (mask == 0u) Reset();
    }

    [[nodiscard]] constexpr u32 EnabledMask() const noexcept { return m_enabled_mask; }

    [[nodiscard]] constexpr bool IsCategoryEnabled(FeedbackCategory category) const noexcept {
        if (static_cast<u8>(category) > static_cast<u8>(FeedbackCategory::Mod)) return false;
        return (m_enabled_mask & FeedbackCategoryBit(category)) != 0u;
    }

    constexpr bool Push(FeedbackCue cue, FeedbackCategory category, f32 intensity, u8 style = 0u) noexcept {
        FeedbackEvent ev{};
        ev.cue = cue;
        ev.category = category;
        ev.style = style;
        ev.intensity = intensity;
        ev.boss_flag = (style & kFeedbackFlagBoss) != 0u;
        return PushRich(ev);
    }

    constexpr bool PushRich(FeedbackEvent ev) noexcept {
        if (!IsCategoryEnabled(ev.category)) return false;
        ev.abi_version = kFeedbackEventAbiVersion;
        ev.intensity = ClampUnit(ev.intensity);
        ev.damage_ratio = ClampUnit(ev.damage_ratio);
        if ((ev.style & kFeedbackFlagBoss) != 0u) ev.boss_flag = true;

        if (m_count == kCapacity) {
            if (ev.category == FeedbackCategory::MenuUi) {
                ++m_dropped_count;
                return false;
            }
            m_head = (m_head + 1u) % kCapacity;
            --m_count;
            ++m_dropped_count;
        }

        m_slots[m_tail] = ev;
        m_tail = (m_tail + 1u) % kCapacity;
        ++m_count;
        return true;
    }

    [[nodiscard]] constexpr bool Poll(FeedbackEvent& out) noexcept {
        if (m_count == 0u) return false;
        out = m_slots[m_head];
        m_head = (m_head + 1u) % kCapacity;
        --m_count;
        return true;
    }

    [[nodiscard]] constexpr Opt<FeedbackEvent> Poll() noexcept {
        FeedbackEvent ev{};
        if (!Poll(ev)) return std::nullopt;
        return ev;
    }

    constexpr void Reset() noexcept {
        m_head = 0u;
        m_tail = 0u;
        m_count = 0u;
    }

    [[nodiscard]] constexpr usize Size() const noexcept { return m_count; }
    [[nodiscard]] constexpr bool Empty() const noexcept { return m_count == 0u; }
    [[nodiscard]] constexpr bool Full() const noexcept { return m_count == kCapacity; }
    [[nodiscard]] constexpr u64 DroppedCount() const noexcept { return m_dropped_count; }

private:
    [[nodiscard]] static constexpr f32 ClampUnit(f32 value) noexcept {
        if (!(value >= 0.0f)) return 0.0f;
        return value > 1.0f ? 1.0f : value;
    }

    std::array<FeedbackEvent, kCapacity> m_slots{};
    usize m_head = 0u;
    usize m_tail = 0u;
    usize m_count = 0u;
    u32 m_enabled_mask = kFeedbackCategoryAllMask;
    u64 m_dropped_count = 0u;
};

} // namespace bof3::extras
