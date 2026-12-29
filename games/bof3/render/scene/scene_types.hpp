#pragma once

// Lightweight shared scene value types, typed PS1 angle helper, SFX cue IDs, and stable namespaced scene IDs.

#include <engine/core/math/vector.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <numbers>
#include <sdk/contract.hpp>
#include <vector>

namespace bof3::scene {

using ::core::byte;
using ::core::ByteSpan;
using ::core::DVec3;
using ::core::f32;
using ::core::f64;
using ::core::i16;
using ::core::i32;
using ::core::i64;
using ::core::isize;
using ::core::Opt;
using ::core::Span;
using ::core::Str;
using ::core::StrView;
using ::core::u16;
using ::core::u32;
using ::core::u64;
using ::core::u8;
using ::core::usize;
using ::core::Vec2;
using ::core::Vec3;

using PackId = ::core::StrID;

inline constexpr PackId kBuiltinPackId{"bof3.core"};
inline constexpr u32 kShellStateSchemaVersion = 2u;
inline constexpr u16 kDaunaMineAreaId = 24u;
inline constexpr u32 kDefaultViewportW = 640u;
inline constexpr u32 kDefaultViewportH = 480u;
inline constexpr usize kFieldSpriteStride = 9u;
inline constexpr usize kBattleSpriteBase = 27u;
inline constexpr usize kPartySpriteSlotCount = 7u;
inline constexpr usize kBackFieldSpriteBase = 64u;
inline constexpr u64 kAtlasTexBaseId = 0x100000ULL;
inline constexpr u64 kSpriteTexBaseId = 0x300000ULL;

// Stable namespaced string identifiers for built-in scenes (and snapshot frame persistence).
inline constexpr StrView kSceneIdTitle = "bof3.title";
inline constexpr StrView kSceneIdField = "bof3.field";
inline constexpr StrView kSceneIdBattle = "bof3.battle";
inline constexpr StrView kSceneIdCamp = "bof3.camp";
inline constexpr StrView kSceneIdMenu = "bof3.menu";
inline constexpr StrView kSceneIdShop = "bof3.shop";
inline constexpr StrView kSceneIdInn = "bof3.inn";
inline constexpr StrView kSceneIdWorldMap = "bof3.world_map";
inline constexpr StrView kSceneIdFishing = "bof3.fishing";
inline constexpr StrView kSceneIdFairyVillage = "bof3.fairy_village";
inline constexpr StrView kSceneIdDevRoom = "bof3.dev_room";
inline constexpr StrView kSceneIdGameOver = "bof3.game_over";
inline constexpr StrView kSceneIdBattleVictory = "bof3.battle_victory";

namespace sfx {
inline constexpr u8 kCursor = 1u;
inline constexpr u8 kConfirm = 2u;
inline constexpr u8 kPortal = 3u;
inline constexpr u8 kRingSwitch = 4u;
inline constexpr u8 kLeaderAction = 4u;
inline constexpr u8 kTitleStart = 5u;
inline constexpr u8 kVictory = 5u;
inline constexpr u8 kChest = 5u;
inline constexpr u8 kCancel = 6u;
inline constexpr u8 kError = 7u;
inline constexpr u8 kHit = 8u;
inline constexpr u8 kSpell = 9u;
} // namespace sfx

// Typed signed PS1 12-bit GTE angle (4096 units = 2*pi radians; preserves negative pitch such as -682).
struct PsxAngle12 {
    static constexpr f64 kUnitsPerCircle = 4096.0;
    static constexpr f64 kRadPerUnit = (2.0 * std::numbers::pi_v<f64>) / kUnitsPerCircle;

    i16 raw = 0;

    [[nodiscard]] constexpr f64 ToRadians() const noexcept { return static_cast<f64>(raw) * kRadPerUnit; }
    [[nodiscard]] constexpr f32 ToRadiansF32() const noexcept { return static_cast<f32>(ToRadians()); }
    [[nodiscard]] constexpr bool operator==(const PsxAngle12&) const noexcept = default;
};

enum class SceneKind : u8 {
    Title = 0,
    Field = 1,
    Battle = 2,
    Camp = 3,
    Menu = 4,
    Inn = 5,
    Shop = 6,
    WorldMap = 7,
    Fishing = 8,
    FairyVillage = 9,
    Custom = 10,
};

[[nodiscard]] constexpr StrView SceneIdForKind(SceneKind kind) noexcept {
    switch (kind) {
    case SceneKind::Title:
        return kSceneIdTitle;
    case SceneKind::Field:
        return kSceneIdField;
    case SceneKind::Battle:
        return kSceneIdBattle;
    case SceneKind::Camp:
        return kSceneIdCamp;
    case SceneKind::Menu:
        return kSceneIdMenu;
    case SceneKind::Inn:
        return kSceneIdInn;
    case SceneKind::Shop:
        return kSceneIdShop;
    case SceneKind::WorldMap:
        return kSceneIdWorldMap;
    case SceneKind::Fishing:
        return kSceneIdFishing;
    case SceneKind::FairyVillage:
        return kSceneIdFairyVillage;
    case SceneKind::Custom:
        return {};
    }
    return kSceneIdTitle;
}

[[nodiscard]] constexpr Opt<SceneKind> SceneKindFromId(StrView id) noexcept {
    if (id == kSceneIdTitle) return SceneKind::Title;
    if (id == kSceneIdField || id == kSceneIdDevRoom) return SceneKind::Field;
    if (id == kSceneIdBattle || id == kSceneIdBattleVictory) return SceneKind::Battle;
    if (id == kSceneIdCamp) return SceneKind::Camp;
    if (id == kSceneIdMenu) return SceneKind::Menu;
    if (id == kSceneIdInn) return SceneKind::Inn;
    if (id == kSceneIdShop) return SceneKind::Shop;
    if (id == kSceneIdWorldMap) return SceneKind::WorldMap;
    if (id == kSceneIdFishing) return SceneKind::Fishing;
    if (id == kSceneIdFairyVillage) return SceneKind::FairyVillage;
    return std::nullopt;
}

struct SceneTickInput {
    u32 held = 0u;
    u32 pressed = 0u;
    u32 repeated = 0u;
    f32 move_x = 0.0f;
    f32 move_y = 0.0f;
    f32 look_x = 0.0f;
    f32 look_y = 0.0f;
    f64 fixed_dt = 1.0 / 30.0;
};

struct ReturnLocation {
    u16 area_id = kDaunaMineAreaId;
    Str area_slug{"area024"};
    Vec3 position{12.0f, 0.0f, 12.0f};
    u8 facing = 0u;
    bool valid = false;
};

struct ScreenFade {
    bool active = false;
    bool fading_out = false;
    bool fade_only = false;
    f32 alpha = 0.0f;
    u16 target_area = kDaunaMineAreaId;
    Str target_slug{};
    Opt<Vec3> target_pos{};
    bool to_world_map = false;
};

struct InputRepeater {
    static constexpr f64 kInitialDelaySec = 15.0 / 60.0;
    static constexpr f64 kRepeatIntervalSec = 4.0 / 60.0;

    u32 last_held = 0u;
    f64 hold_timer = 0.0;
    bool repeating = false;

    [[nodiscard]] u32 Step(u32 held, u32 pressed, f64 dt) noexcept {
        constexpr u32 kDirMask = sdk::kInputUp | sdk::kInputDown | sdk::kInputLeft | sdk::kInputRight;
        const u32 dir_held = held & kDirMask;
        u32 out = pressed;
        if (dir_held == 0u) {
            last_held = 0u;
            hold_timer = 0.0;
            repeating = false;
            return out;
        }
        if (dir_held != last_held) {
            last_held = dir_held;
            hold_timer = 0.0;
            repeating = false;
            return out;
        }
        hold_timer += dt;
        const f64 threshold = repeating ? kRepeatIntervalSec : kInitialDelaySec;
        if (hold_timer >= threshold) {
            hold_timer -= threshold;
            repeating = true;
            out |= dir_held;
        }
        return out;
    }
};

enum class FieldDialogueAction : u8 {
    None = 0,
    SaveStatue,
    InnConfirm,
    StoryChoice,
    DevRoomExitConfirm,
};

enum class BattlePhase : u8 {
    Command = 0,
    Execute = 1,
    Victory = 2,
    Escaped = 3,
    Defeat = 4,
    ExCommand = 5,
};

[[nodiscard]] constexpr bool IsBattleCommandPhase(BattlePhase phase) noexcept {
    return phase == BattlePhase::Command || phase == BattlePhase::ExCommand;
}

enum class BattleSubmenuKind : u8 {
    None = 0,
    Ability = 1,
    Item = 2,
    DragonGene = 3,
    Formation = 4,
    Equip = 5,
};

struct BattleLevelUpEntry {
    Str name{};
    i64 previous_level = 1;
    i64 new_level = 1;
    i64 hp_gain = 0;
    i64 ap_gain = 0;
    i64 pwr_gain = 0;
    i64 def_gain = 0;
    i64 agl_gain = 0;
    i64 int_gain = 0;
    std::vector<u32> unlocked_skills{};
};

} // namespace bof3::scene
