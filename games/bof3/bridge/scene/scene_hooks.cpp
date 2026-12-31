#include "games/bof3/bridge/scene/scene_hooks.hpp"

#include "compat/bus/arena.h"
#include "games/bof3/bridge/ext/hook_bridge.hpp"
#include "games/bof3/bridge/host/port.h"
#include "games/bof3/bridge/scene/scene_classifier.hpp"
#include "gpu/scene.h"
#include "gpu/video.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <span>

extern "C" {
#include "area/area.h"
#include "area/map.h"
#include "battle/functions.h"
#include "battle/records.h"
#include "engine/area/map/map.h"
#include "engine/slus/slus.h"
#include "engine/state/mode/mode.h"
#include "game/ability.h"
#include "game/character.h"
#include "game/enemy.h"
#include "game/game.h"
#include "game/item.h"
#include "game/state.h"
#include "gfx/prim.h"
#include "match/bss_aliases.h"
#include "scenario/state.h"
#include "slus/data.h"
#include "slus/exports.h"
#include "slus/system.h"
#include "sys/actor.h"
#include "sys/math.h"
#include "sys/sched.h"

#include <libgpu.h>
#include <libgte.h>

extern BattleEffect g_BattleEffects__emi_battle_battle_03[BATTLE_EFFECT_COUNT];
}

namespace bof3::bridge {
namespace {

using ::core::f32;
using ::core::f64;
using ::core::i16;
using ::core::i32;
using ::core::i8;
using ::core::u16;
using ::core::u64;
using ::core::u8;
using ::core::uptr;
using ::core::usize;

constexpr usize kFieldOwnerCapacity = 2048u;
constexpr u32 kFieldOwnerNameShift = 32u;
constexpr u32 kFieldSurfaceRoleBits = 2u;
constexpr u16 kBattleUpdateStep = 5u;
constexpr u32 kMaxWeatherFrameDelta = 8u;
constexpr f64 kFullTurn = 6.283185307179586;
constexpr f64 kYawWrapLimit = kFullTurn * 512.0;
constexpr f64 kPitchScreenScale = 180.0;
constexpr u16 kBattleModeTurns = 3u;

enum : u16 {
    kFieldSurfaceTop = 1u,
    kFieldSurfaceEastWall = 2u,
    kFieldSurfaceSouthWall = 3u,
};

struct FieldViewState {
    u32 last_frame = 0u;
    u32 clock_tick = 0u;
    u16 last_area = 0u;
    u8 had_camera = 0u;
    u8 valid = 0u;
    i32 scroll_x = 0;
    i32 scroll_y = 0;
    i32 cam_x = 0;
    u32 cam_y = 0u;
    i32 cam_height = 0;
    i16 off_x = 0;
    i16 off_y = 0;
    i16 yaw = 0;
    i16 pitch = 0;
    f64 accum_x = 0.0;
    f64 accum_y = 0.0;
    f64 accum_yaw = 0.0;
};

struct FieldOwner {
    const u8* begin = nullptr;
    const u8* end = nullptr;
    u32 address = 0u;
    i16 anchor[2]{};
    f32 sub_x = 0.0f;
    f32 sub_y = 0.0f;
    f32 world_x = 0.0f;
    f32 world_y = 0.0f;
    f32 world_z = 0.0f;
    f32 clearance = 0.0f;
    u64 shadow_root = 0u;
    u8 has_world_pos = 0u;
    u8 anchored = 0u;
    u8 buffer = 0u;
    u16 pose = 0u;
    psx::SpriteState sprite{};
    PaintedShadow shadow{};
    bool shadow_known = false;
};

FieldViewState s_field_view{};
std::array<FieldOwner, kFieldOwnerCapacity> s_field_owners{};
usize s_field_owner_count = 0u;
u32 s_field_owners_frame = 0u;
bool s_field_owner_open = false;
const Actor* s_scaled_actor = nullptr;

std::array<u32, DECOMP_CELL_STORAGE> s_field_surfaces{};
u32 s_field_surfaces_frame = 0xFFFFFFFFu;

const void* s_panel_tail = nullptr;
const void* s_panel_start = nullptr;
u32 s_panel_frame = 0u;
u8 s_panel_buffer = 0u;

u32 s_battle_role_frame = 0xFFFFFFFFu;
i32 s_battle_role_buffer = -1;
bool s_battle_role_blocked = false;
u32 s_battle_party_begin = 0u;
u32 s_battle_party_end = 0u;
u32 s_battle_enemy_begin = 0u;
u32 s_battle_enemy_end = 0u;

std::array<BattleAuraAnchor, kSceneMaxBattleCombatants> s_battle_aura_anchors{};
usize s_battle_aura_count = 0u;
constexpr u16 kNoAuraEncounter = 0xFFFFu;
u16 s_aura_last_encounter = kNoAuraEncounter;
u16 s_aura_encounter_gen = 0u;
std::array<u16, BATTLE_ENEMY_SLOT_COUNT> s_enemy_spawn_gen{};
std::array<u16, BATTLE_ENEMY_SLOT_COUNT> s_enemy_last_type{};
std::array<u8, BATTLE_ENEMY_SLOT_COUNT> s_enemy_was_active{};

constexpr u32 kOwnerAddrMask28 = 0x0FFF'FFFFu;

[[nodiscard]] u32 ResolveTransformRgb24(u8 form_hint) noexcept {
    constexpr std::array<u32, 26u> kPalette = {{
        0xDCEEFFu, 0xFFD488u, 0xE0F2FFu, 0xE8C884u, 0xFFF4C8u, 0xFFD474u, 0xFFE07Au, 0xFFAE70u, 0xFF8450u,
        0xFFDCA0u, 0x9EF2E0u, 0xA68CE8u, 0xBEE8FFu, 0xEAD294u, 0xB8F6B4u, 0xB8F0FFu, 0xC4E8FFu, 0xFFD088u,
        0xFFE098u, 0xB8ECFFu, 0xE2C4FFu, 0xC8FFE0u, 0xD8FFBAu, 0xD8F4FFu, 0xE0EEFFu, 0xFF9A40u,
    }};
    return form_hint < kPalette.size() ? kPalette[form_hint] : kPalette[0];
}

constexpr std::array<u32, 4u> kStatBuffAuraRgb24{{0xFFB068u, 0xEAD288u, 0x9EF6C8u, 0x96DCFFu}};

struct ControlStatus {
    u16 mask;
    Bof3AuraState state;
    u32 legacy_rgb;
};

[[nodiscard]] ControlStatus ResolveControlStatus(u16 status_flags) noexcept {
    using S = Bof3AuraState;
    constexpr std::array<ControlStatus, 6u> kControls{{
        {STATUS_SLEEPING, S::Sleep, 0x8FA8E8u},
        {STATUS_PETRIFIED, S::Petrified, 0xA8A498u},
        {STATUS_CONFUSED, S::Confusion, 0xE078C0u},
        {STATUS_EGG, S::Egg, 0xE8D8A8u},
        {STATUS_SILENCED, S::Silence, 0x8070B8u},
        {STATUS_BLIND, S::Blind, 0x788296u},
    }};
    for (const auto& entry : kControls) {
        if ((status_flags & entry.mask) != 0u) return entry;
    }
    return {};
}

[[nodiscard]] u8 ResolveDebuffAura(u16 status_flags, u16 aura_flags, u32& out_rgb24, f32& out_intensity,
                                   f32& out_secondary) noexcept {
    if ((status_flags & STATUS_POISONED) != 0u) {
        out_rgb24 = 0x68D858u;
        out_intensity = 0.84f;
        out_secondary = 0.75f;
        return 5u;
    }
    if ((aura_flags & SceneAuraVulnCurse) != 0u) {
        out_rgb24 = 0xB46CFFu;
        out_intensity = 0.82f;
        out_secondary = 0.70f;
        return 5u;
    }
    if ((aura_flags & SceneAuraVulnFire) != 0u) {
        out_rgb24 = 0xFF783Cu;
        out_intensity = 0.80f;
        out_secondary = 0.65f;
        return 5u;
    }
    if ((aura_flags & SceneAuraStatDebuff) != 0u) {
        out_rgb24 = 0xA070D8u;
        out_intensity = 0.74f;
        out_secondary = 0.55f;
        return 5u;
    }
    if (const u32 ctrl_rgb = ResolveControlStatus(status_flags).legacy_rgb; ctrl_rgb != 0u) {
        out_rgb24 = ctrl_rgb;
        out_intensity = 0.72f;
        out_secondary = 0.45f;
        return 7u;
    }
    return 0u;
}

// Maps BOF3 status/battler flags to semantic organic aura kinds 1..7 (0 = no status aura).
[[nodiscard]] u8 ResolveBof3StatusAura(u16 status_flags, u16 aura_flags, u8 hint, u32& out_rgb24, f32& out_intensity,
                                       f32& out_secondary) noexcept {
    if ((aura_flags & (SceneAuraDragonForm | SceneAuraWeretiger)) != 0u) {
        out_rgb24 = ResolveTransformRgb24(hint);
        out_intensity = 1.0f;
        out_secondary = 1.0f;
        return 3u;
    }
    if ((aura_flags & SceneAuraWardBarrier) != 0u) {
        out_rgb24 = 0x8CE4FFu;
        out_intensity = 0.92f;
        out_secondary = 1.0f;
        return 2u;
    }
    if ((aura_flags & SceneAuraStanceFocus) != 0u) {
        out_rgb24 = (hint >= 10u) ? 0x7CEBFFu : 0xFFE694u;
        out_intensity = 0.90f;
        out_secondary = 0.92f;
        return 1u;
    }
    if ((aura_flags & SceneAuraStatBuff) != 0u) {
        out_rgb24 = kStatBuffAuraRgb24[hint < kStatBuffAuraRgb24.size() ? hint : 0u];
        out_intensity = 0.85f;
        out_secondary = 0.72f;
        return 1u;
    }
    if ((status_flags & STATUS_REGEN_HALF) != 0u) {
        out_rgb24 = 0xB8FFE0u;
        out_intensity = 0.82f;
        out_secondary = 0.85f;
        return 6u;
    }
    if ((status_flags & STATUS_PARALYZED) != 0u) {
        out_rgb24 = 0xFFD04Au;
        out_intensity = 0.88f;
        out_secondary = 0.90f;
        return 4u;
    }
    return ResolveDebuffAura(status_flags, aura_flags, out_rgb24, out_intensity, out_secondary);
}

[[nodiscard]] Bof3AuraState ResolveBof3AuraState(u16 status_flags, u16 aura_flags, u8 hint) noexcept {
    // Incapacitation and dangerous ailments remain readable over buffs and passive forms.
    if ((status_flags & STATUS_PARALYZED) != 0u) return Bof3AuraState::Paralysis;
    const auto control = ResolveControlStatus(status_flags).state;
    if (control != Bof3AuraState::None) return control;
    if ((status_flags & STATUS_POISONED) != 0u) return Bof3AuraState::Poison;
    constexpr std::array<std::pair<u16, Bof3AuraState>, 4u> kRanked{{
        {SceneAuraVulnCurse, Bof3AuraState::HolyVuln},
        {SceneAuraVulnFire, Bof3AuraState::FireVuln},
        {SceneAuraStatDebuff, Bof3AuraState::StatDown},
        {SceneAuraWardBarrier, Bof3AuraState::Barrier},
    }};
    for (const auto& [mask, state] : kRanked) {
        if ((aura_flags & mask) != 0u) return state;
    }
    if ((aura_flags & SceneAuraStanceFocus) != 0u) {
        constexpr std::array kStances{Bof3AuraState::Examine, Bof3AuraState::Learn};
        constexpr usize kExamineHint = 10u;
        const auto index = static_cast<usize>(hint) - kExamineHint;
        return index < kStances.size() ? kStances[index] : Bof3AuraState::Focus;
    }
    if ((aura_flags & SceneAuraStatBuff) != 0u) {
        constexpr std::array<Bof3AuraState, 4u> kBuffs{Bof3AuraState::OffenseUp, Bof3AuraState::DefenseUp,
                                                       Bof3AuraState::SpeedUp, Bof3AuraState::MindUp};
        return kBuffs[hint < kBuffs.size() ? hint : 0u];
    }
    if ((status_flags & STATUS_REGEN_HALF) != 0u) return Bof3AuraState::Regen;
    if ((aura_flags & (SceneAuraDragonForm | SceneAuraWeretiger)) != 0u) return Bof3AuraState::Transform;
    return Bof3AuraState::None;
}

[[nodiscard]] Bof3AuraArchetype ResolveEnemyArchetype(u8 type) noexcept {
    using Arch = Bof3AuraArchetype;
    constexpr std::array<std::pair<u8, Arch>, 8u> kEnemies{{
        {ENEMY_ID_NUE_MOUNT_GLAUS, Arch::BossNue},
        {ENEMY_ID_NUE_CAVE, Arch::BossNue},
        {ENEMY_ID_GAZER, Arch::BossGazer},
        {ENEMY_ID_ANGLER, Arch::BossAngler},
        {ENEMY_ID_ELDER, Arch::BossElder},
        {ENEMY_ID_MYRIA, Arch::BossMyria},
        {ENEMY_ID_GAIST & 0xFFu, Arch::BossGaist},
        {ENEMY_ID_ZOMBIE_DRAGON, Arch::DragonZombie},
    }};
    for (const auto& [id, arch] : kEnemies) {
        if (type == id) return arch;
    }
    return Arch::Generic;
}

[[nodiscard]] Bof3GeneModifier ResolveGeneModifier() noexcept {
    for (u8 i = 0u; i < DRAGON_GENE_SLOTS && i < g_Battle.gene_count; ++i) {
        switch (g_Battle.genes[i]) {
        case GENE_SHADOW:
            return Bof3GeneModifier::Shadow;
        case GENE_RADIANCE:
            return Bof3GeneModifier::Radiance;
        case GENE_FORCE:
            return Bof3GeneModifier::Force;
        default:
            break;
        }
    }
    return Bof3GeneModifier::None;
}

void ResolveActionPose(TailoredAuraBuildInput& pose, u8 slot, u32 damage) noexcept {
    using Phase = Bof3AuraAnimPhase;
    constexpr u8 kTurnEffectStep = 2u;
    if (g_Battle.phase.mode != kBattleModeTurns || g_Battle.phase.step != kTurnEffectStep) return;
    if ((damage & BATTLER_DAMAGE_REACT_BLOCKED) != 0u) {
        pose.phase = Phase::GuardParryBlock;
        pose.action = AuraAction::Guard;
    } else if ((damage & BATTLER_DAMAGE_HURT_REACTION) != 0u) {
        pose.phase = Phase::HitReaction;
        pose.action = AuraAction::Recoil;
    } else if (g_Battle.active_battler == slot) {
        if (g_Battle.action_type == BATTLE_ACTION_ABILITY && (g_Battle.flags & BATTLE_STATE_EFFECT_LOADING) != 0u) {
            pose.action = ResolveAuraAction(g_Battle.action_id);
            pose.phase = (g_Battle.flags & BATTLE_STATE_AP_PAID) != 0u ? Phase::ReleaseTransform : Phase::Anticipation;
        } else if (g_Battle.action_type == BATTLE_ACTION_ATTACK &&
                   (g_Battle.flags & BATTLE_STATE_DAMAGE_APPLIED) != 0u) {
            pose.action = AuraAction::Strike;
            pose.phase = Phase::AttackAbility;
        }
    }
    if (pose.action != AuraAction::None) {
        constexpr u32 kRoundShift = 16u;
        constexpr u32 kCursorShift = 8u;
        pose.action_serial = (static_cast<u32>(g_Battle.round) << kRoundShift) |
                             (static_cast<u32>(g_Battle.turn_cursor) << kCursorShift) | static_cast<u32>(pose.action);
    }
}

void PushBattleAuraAnchor(BattleAuraAnchor anchor, u16 status, u16 flags, u8 hint) noexcept {
    if (anchor.owner_key == 0u || s_battle_aura_count >= s_battle_aura_anchors.size()) return;
    auto& pose = anchor.pose;
    pose.state = ResolveBof3AuraState(status, flags, hint);
    if (pose.state == Bof3AuraState::None && pose.action == AuraAction::None) return;
    pose.owner = anchor.owner_key;
    pose.scene_generation = s_aura_encounter_gen;
    constexpr u32 kGenerationShift = 32u;
    pose.instance = (static_cast<u64>(s_aura_encounter_gen) << kGenerationShift) | anchor.stable_identity;
    anchor.kind = ResolveBof3StatusAura(status, flags, hint, anchor.rgb24, anchor.intensity, anchor.secondary_strength);
    s_battle_aura_anchors[s_battle_aura_count++] = anchor;
}

f64 WrapYaw(f64 yaw) noexcept {
    constexpr f64 kStep = kFullTurn * 256.0;
    while (yaw > kYawWrapLimit) yaw -= kStep;
    while (yaw < -kYawWrapLimit) yaw += kStep;
    return yaw;
}

void AccumulateWeatherCameraMotion() noexcept {
    constexpr f64 kFocal = 1000.0;
    constexpr f64 kDefaultDepth = 4500.0;
    constexpr f64 kMinDepth = 512.0;
    constexpr f64 kFixedScale = 1.0 / 4096.0;
    constexpr f64 kScrollToGte = 1.0 / 512.0;
    constexpr f64 kMaxWorldStep = 4096.0;

    const f64 dc_x = (static_cast<f64>(g_AreaCamera.x) - s_field_view.cam_x) * 0.5;
    const f64 dc_y = static_cast<f64>(static_cast<i32>(g_AreaCamera.y - s_field_view.cam_y)) * 0.5;
    const f64 ds_x = -(static_cast<f64>(g_AreaCamera.scroll_x.fixed) - s_field_view.scroll_x) * kScrollToGte;
    const f64 ds_y = -(static_cast<f64>(g_AreaCamera.scroll_y.fixed) - s_field_view.scroll_y) * kScrollToGte;
    const bool use_scroll = g_GameArea.area_id == AREA_ID_DESERT_OF_DEATH_MAP;
    const f64 dx_w = use_scroll ? ds_x : dc_x;
    const f64 dy_w = use_scroll ? ds_y : dc_y;
    const f64 dz_w = (static_cast<f64>(g_AreaCamera.height) - s_field_view.cam_height) * 0.5;
    if (std::fabs(dx_w) > kMaxWorldStep || std::fabs(dy_w) > kMaxWorldStep || std::fabs(dz_w) > kMaxWorldStep) {
        return;
    }

    const f64 m00 = static_cast<f64>(g_AreaCamera.matrix.m[0][0]) * kFixedScale;
    const f64 m01 = static_cast<f64>(g_AreaCamera.matrix.m[0][1]) * kFixedScale;
    const f64 m02 = static_cast<f64>(g_AreaCamera.matrix.m[0][2]) * kFixedScale;
    const f64 m10 = static_cast<f64>(g_AreaCamera.matrix.m[1][0]) * kFixedScale;
    const f64 m11 = static_cast<f64>(g_AreaCamera.matrix.m[1][1]) * kFixedScale;
    const f64 m12 = static_cast<f64>(g_AreaCamera.matrix.m[1][2]) * kFixedScale;
    const f64 dcam_x =
        (m00 * dx_w) + (m01 * dy_w) + (m02 * dz_w) + static_cast<f64>(g_AreaCameraOffsetX - s_field_view.off_x);
    const f64 dcam_y =
        (m10 * dx_w) + (m11 * dy_w) + (m12 * dz_w) + static_cast<f64>(g_AreaCameraOffsetY - s_field_view.off_y);
    const f64 z = std::max(kDefaultDepth + static_cast<f64>(g_AreaCameraOffsetZ), kMinDepth);
    const f64 proj = kFocal / z;
    const i32 dyaw_u = ((g_AreaCamera.angle.vz - s_field_view.yaw + ANGLE_180) & ANGLE_MASK) - ANGLE_180;
    const i32 dpitch_u = ((g_AreaCamera.angle.vx - s_field_view.pitch + ANGLE_180) & ANGLE_MASK) - ANGLE_180;
    s_field_view.accum_x += dcam_x * proj;
    s_field_view.accum_y +=
        (dcam_y * proj) + (static_cast<f64>(dpitch_u) * (kFullTurn * kFixedScale) * kPitchScreenScale);
    s_field_view.accum_yaw = WrapYaw(s_field_view.accum_yaw + (static_cast<f64>(dyaw_u) * kFullTurn * kFixedScale));
}

void UpdateWeatherAndClock(FieldEnvironment* env, bool paused, bool has_camera) noexcept {
    constexpr f64 kFixedScale = 1.0 / 4096.0;
    const u32 frame = g_FrameCount;
    const bool same_area = s_field_view.valid != 0u && s_field_view.last_area == g_GameArea.area_id;
    const bool monotonic = s_field_view.valid != 0u && frame >= s_field_view.last_frame;
    const u32 dt = monotonic ? (frame - s_field_view.last_frame) : 0u;

    if (!same_area || !monotonic) {
        s_field_view.accum_x = 0.0;
        s_field_view.accum_y = 0.0;
        s_field_view.accum_yaw = static_cast<f64>(g_AreaCamera.angle.vz & ANGLE_MASK) * (kFullTurn * kFixedScale);
    }
    if (dt > 0u && dt <= kMaxWeatherFrameDelta) {
        if (psx::ReceivesSunlight(env->region) && !paused) {
            s_field_view.clock_tick += dt;
        }
        if (has_camera && same_area && s_field_view.had_camera != 0u) {
            AccumulateWeatherCameraMotion();
        }
    }

    s_field_view.last_frame = frame;
    s_field_view.last_area = g_GameArea.area_id;
    s_field_view.had_camera = has_camera ? 1u : 0u;
    s_field_view.scroll_x = g_AreaCamera.scroll_x.fixed;
    s_field_view.scroll_y = g_AreaCamera.scroll_y.fixed;
    s_field_view.cam_x = g_AreaCamera.x;
    s_field_view.cam_y = g_AreaCamera.y;
    s_field_view.cam_height = g_AreaCamera.height;
    s_field_view.off_x = g_AreaCameraOffsetX;
    s_field_view.off_y = g_AreaCameraOffsetY;
    s_field_view.yaw = g_AreaCamera.angle.vz;
    s_field_view.pitch = g_AreaCamera.angle.vx;
    s_field_view.valid = 1u;

    env->cam_x = static_cast<f32>(s_field_view.accum_x);
    env->cam_y = static_cast<f32>(s_field_view.accum_y);
    env->cam_yaw = static_cast<f32>(s_field_view.accum_yaw);
    env->clock_tick = s_field_view.clock_tick;
    env->area_id = static_cast<u16>(g_GameArea.area_id);
    env->light_atlas = FieldLightAtlas(g_GameArea.area_id, env->region);
    env->flags = FieldEnvironmentFlags(paused);
}

bool ValidBattleScreenPos(i16 x, i16 y) noexcept {
    constexpr i16 kMinX = static_cast<i16>(-(psx::kMaxWidescreenExtraCols + 64));
    constexpr i16 kMaxX = static_cast<i16>(320 + psx::kMaxWidescreenExtraCols + 64);
    constexpr i16 kMaxY = 260;
    return (x != 0 || y != 0) && x > kMinX && x < kMaxX && y > 0 && y < kMaxY;
}

MATRIX CopyVolatileMatrix(const volatile MATRIX& src) noexcept {
    MATRIX dst{};
    for (i32 r = 0; r < 3; ++r) {
        for (i32 c = 0; c < 3; ++c) dst.m[r][c] = src.m[r][c];
        dst.t[r] = src.t[r];
    }
    return dst;
}

f32 ComputeWorldPosViewZ(i32 x_fixed, i32 y_fixed, i32 z_fixed) noexcept {
    const f64 focal = static_cast<f64>(ReadGeomScreen());
    if (focal <= 0.0) return 0.0f;
    const MATRIX m = CopyVolatileMatrix(g_CameraMatrix);
    constexpr f64 kXyScale = 1.0 / 512.0;
    constexpr f64 kZScale = -1.0 / 131072.0;
    const f64 inv_one = 1.0 / static_cast<f64>(ONE);
    const f64 vx = (static_cast<f64>(x_fixed) * kXyScale) - static_cast<f64>(AREA_CELL_ORIGIN);
    const f64 vy = (static_cast<f64>(y_fixed) * kXyScale) - static_cast<f64>(AREA_CELL_ORIGIN);
    const f64 vz = static_cast<f64>(z_fixed) * kZScale;
    const f64 view_z =
        static_cast<f64>(m.t[2]) + (((static_cast<f64>(m.m[2][0]) * vx) + (static_cast<f64>(m.m[2][1]) * vy) +
                                     (static_cast<f64>(m.m[2][2]) * vz)) *
                                    inv_one);
    return (std::isfinite(view_z) && view_z > focal * 0.5) ? static_cast<f32>(view_z) : 0.0f;
}

f32 FallbackDepthViewZ(i16 depth) noexcept {
    return depth > 0 ? static_cast<f32>(depth) * 4.0f : 0.0f;
}

bool IsFieldEnvironmentPaused() noexcept {
    return g_GameMode != GAME_MODE_FIELD || ((g_Game.flags & (GAME_FLAG_MENU_LOCK | GAME_FLAG_SCRIPT_ACTIVE)) != 0u) ||
           ((g_Game.walk_flags & (AREA_WALK_MENU_ACTIVE | AREA_WALK_TRANSITION | AREA_WALK_MAP_LOADING)) != 0u);
}

bool IsAnyPartyMemberPoisoned() noexcept {
    return std::ranges::any_of(g_Game.members, [](const PartyMember& pm) {
        return (pm.header.flags & PARTY_MEMBER_FLAG_OCCUPIED) != 0u && (pm.chr.status & STATUS_KO) == 0u &&
               (pm.chr.status & STATUS_POISONED) != 0u;
    });
}

bool IsActivePartyCombatant(const PartyMember& pm) noexcept {
    return (pm.header.flags & PARTY_MEMBER_FLAG_OCCUPIED) != 0u && (pm.chr.status & STATUS_KO) == 0u &&
           ValidBattleScreenPos(pm.screen_x.signed_value, pm.screen_y.signed_value);
}

bool IsActiveEnemyCombatant(const EnemyBattler& eb) noexcept {
    return (eb.header.flags & ACTOR_FLAG_IN_USE) != 0u && eb.type != GAME_NONE && (eb.status & STATUS_KO) == 0u &&
           ValidBattleScreenPos(eb.screen_x, eb.screen_y);
}

u16 ComputeBattlerAuraFlags(u8 slot, u32 action_flags, u32 damage_flags, u8 focus_cnt, u8 med_cnt, const i8* stat_mults,
                            u8& out_hint) noexcept {
    constexpr u8 kMaxDragonFormHint = 24u;
    constexpr u8 kWeretigerHint = 25u;
    constexpr u8 kExamineHint = 10u;
    constexpr u8 kLearningHint = 11u;
    constexpr u8 kStatMultiplierCount = 7u;
    out_hint = 0u;
    u16 aura = SceneAuraActive;
    const u8 char_id = slot < BATTLE_PARTY_CHARACTERS_COUNT ? g_Game.members[slot].chr.character_id : 0u;
    if ((action_flags & BATTLER_ACTION_DRAGON_FORM) != 0u) {
        out_hint = static_cast<u8>(std::min<u32>(g_Battle.dragon_form, kMaxDragonFormHint));
        aura |= SceneAuraDragonForm;
    } else if (slot < BATTLE_PARTY_CHARACTERS_COUNT && char_id == CHAR_ID_REI &&
               (action_flags & (BATTLER_ACTION_CHARGING | BATTLER_ACTION_DRAGON_FORM_BERSERK)) != 0u) {
        out_hint = kWeretigerHint;
        aura |= SceneAuraWeretiger;
    }
    if ((damage_flags & (BATTLER_DAMAGE_IMMUNE | BATTLER_DAMAGE_DEFENDING)) != 0u ||
        (action_flags & BATTLER_ACTION_DAMAGE_HALVED) != 0u) {
        aura |= SceneAuraWardBarrier;
    }
    const bool has_stance =
        focus_cnt > 0u || med_cnt > 0u ||
        (action_flags & (BATTLER_ACTION_POWER_BOOST | BATTLER_ACTION_MEDITATION | BATTLER_ACTION_CHARGING |
                         BATTLER_ACTION_ALWAYS_HITS)) != 0u ||
        (damage_flags & (BATTLER_DAMAGE_REPRISAL | BATTLER_DAMAGE_EXAMINING | BATTLER_DAMAGE_LEARNING)) != 0u;
    if (has_stance) {
        aura |= SceneAuraStanceFocus;
        if (out_hint == 0u && (damage_flags & (BATTLER_DAMAGE_EXAMINING | BATTLER_DAMAGE_LEARNING)) != 0u) {
            out_hint = (damage_flags & BATTLER_DAMAGE_LEARNING) != 0u ? kLearningHint : kExamineHint;
        }
    }
    if ((action_flags & BATTLER_ACTION_FIRE_RESIST_ZERO) != 0u) aura |= SceneAuraVulnFire;
    if ((action_flags & BATTLER_ACTION_HOLY_RESIST_ZERO) != 0u) aura |= SceneAuraVulnCurse;

    i8 best_buff = 0;
    u8 best_stat = 0u;
    for (u8 k = 0u; k < kStatMultiplierCount; ++k) {
        if (stat_mults[k] > best_buff) {
            best_buff = stat_mults[k];
            best_stat = k;
            aura |= SceneAuraStatBuff;
        } else if (stat_mults[k] < 0) {
            aura |= SceneAuraStatDebuff;
        }
    }
    if (out_hint == 0u && best_buff > 0) out_hint = best_stat;
    return aura;
}

f32 ResolveNearestCombatantViewZ(const FieldEnvironment& env, i16 sx, i16 sy) noexcept {
    f32 best_z = 0.0f;
    i32 best_dist = 1000000;
    for (u8 i = 0u; i < env.combatant_count; ++i) {
        const BattleCombatantVisual& c = env.combatants[i];
        if (c.view_z <= 0.0f || !std::isfinite(c.view_z)) continue;
        const i32 dx = static_cast<i32>(c.screen_x) - static_cast<i32>(sx);
        const i32 dy = static_cast<i32>(c.screen_y) - static_cast<i32>(sy);
        const i32 dist = (dx * dx) + (dy * dy);
        if (dist < best_dist) {
            best_dist = dist;
            best_z = c.view_z;
        }
    }
    return best_z;
}

void PopulateFieldLeaderAura(FieldEnvironment* env) noexcept {
    constexpr u8 kPoisonHint = 3u;
    s_battle_aura_count = 0u;
    if (!IsAnyPartyMemberPoisoned()) return;
    env->combatants[0] = {
        .screen_x = env->foot_x,
        .screen_y = env->foot_y,
        .status_flags = static_cast<u16>(STATUS_POISONED),
        .aura_flags = static_cast<u16>(SceneAuraActive),
        .form_or_stat_hint = kPoisonHint,
        .surface = {},
        .view_z = env->foot_view_z,
    };
    env->combatant_count = 1u;
    const u32 owner_key = PSX_GUEST_ADDR(&g_Game.members[0]) & kOwnerAddrMask28;
    constexpr u32 kLeaderIdentity = 0x01000001u;
    PushBattleAuraAnchor({.owner_key = owner_key,
                          .stable_identity = kLeaderIdentity,
                          .screen_x = env->foot_x,
                          .screen_y = env->foot_y,
                          .view_z = env->foot_view_z,
                          .pose = {.archetype = ArchetypeFromPartyChar(g_Game.members[0].chr.character_id)}},
                         STATUS_POISONED, SceneAuraActive, kPoisonHint);
}

const void* PopulateFieldEnvironment(FieldEnvironment* env, bool world_menu_fade) noexcept {
    const PartyMember* leader = &g_Game.members[0];
    const bool paused = IsFieldEnvironmentPaused();
    s_battle_aura_count = 0u;
    env->region = FieldRegion();
    env->frame = g_FrameCount;
    env->active_bmagic_id = 0u;
    UpdateWeatherAndClock(env, paused, env->region != SceneMap && !world_menu_fade);
    if (env->region == SceneMap) {
        env->foot_view_z = 0.0f;
        return &g_GfxCurrentBuffer->ot[GFX_LAYER_SCENE_BACK];
    }
    env->foot_x = leader->screen_x.signed_value;
    env->foot_y = leader->screen_y.signed_value;
    env->foot_view_z = ValidBattleScreenPos(env->foot_x, env->foot_y)
                           ? ComputeWorldPosViewZ(leader->pos.x.fixed, leader->pos.y.fixed, leader->pos.z.fixed)
                           : 0.0f;
    env->combatant_count = 0u;
    if (ValidBattleScreenPos(env->foot_x, env->foot_y)) {
        env->walking = (!paused && leader->header.mode == 1 && leader->header.step == 2 &&
                        leader->u.field.mode.unsigned_value == 1)
                           ? 1
                           : 0;
        if (!paused) PopulateFieldLeaderAura(env);
    } else {
        env->walking = 0;
    }
    return &g_GfxCurrentBuffer->ot[GFX_LAYER_UI];
}

void PopulateBattlePartyCombatants(FieldEnvironment* env, u8& out_count) noexcept {
    constexpr usize kPartyStatSlots = 8u;
    for (u8 i = 0u; i < BATTLE_PARTY_CHARACTERS_COUNT; ++i) {
        const PartyMember& pm = g_Game.members[i];
        if (!IsActivePartyCombatant(pm)) continue;
        std::array<i8, kPartyStatSlots> mults{};
        for (usize k = 0u; k < kPartyStatSlots; ++k) {
            mults[k] = static_cast<i8>(pm.status.stat_multipliers[k]);
        }
        u8 hint = 0u;
        const u16 aura = ComputeBattlerAuraFlags(i, pm.u.turn.action_flags.value, pm.u.turn.damage_flags.value,
                                                 pm.focus_counter, pm.meditation_counter, mults.data(), hint);
        const f32 vz = ComputeWorldPosViewZ(pm.pos.x.fixed, pm.pos.y.fixed, pm.pos.z.fixed);
        const f32 eff_vz = vz > 0.0f ? vz : FallbackDepthViewZ(static_cast<i16>(pm.depth));
        const u8 masked_hint = static_cast<u8>(hint & SceneCombatantHintMask);
        env->combatants[out_count++] = {
            .screen_x = pm.screen_x.signed_value,
            .screen_y = pm.screen_y.signed_value,
            .status_flags = pm.chr.status,
            .aura_flags = aura,
            .form_or_stat_hint = masked_hint,
            .surface = {},
            .view_z = eff_vz,
        };
        const u32 owner_key = PSX_GUEST_ADDR(&pm) & kOwnerAddrMask28;
        const u32 stable_id = (1u << 24u) | (static_cast<u32>(i) << 16u) | static_cast<u32>(s_aura_encounter_gen);
        BattleAuraAnchor anchor{.owner_key = owner_key,
                                .stable_identity = stable_id,
                                .screen_x = pm.screen_x.signed_value,
                                .screen_y = pm.screen_y.signed_value,
                                .view_z = eff_vz,
                                .slot = i};
        auto& pose = anchor.pose;
        pose.archetype = ArchetypeFromPartyChar(pm.chr.character_id);
        if ((aura & SceneAuraDragonForm) != 0u) {
            pose.archetype = ArchetypeFromDragonForm(g_Battle.dragon_form);
            pose.gene_mod = ResolveGeneModifier();
        } else if ((aura & SceneAuraWeretiger) != 0u) {
            pose.archetype = Bof3AuraArchetype::Weretiger;
        }
        pose.facing = (pm.facing & 1u) != 0u ? 1.0f : -1.0f;
        ResolveActionPose(pose, i, pm.u.turn.damage_flags.value);
        PushBattleAuraAnchor(anchor, pm.chr.status, aura, masked_hint);
    }
}

void PopulateBattleEnemyCombatants(FieldEnvironment* env, u8& out_count) noexcept {
    for (u8 i = 0u; i < BATTLE_ENEMY_SLOT_COUNT && out_count < kSceneMaxBattleCombatants; ++i) {
        const EnemyBattler& eb = g_BattleEnemyBattlers[i];
        if (!IsActiveEnemyCombatant(eb)) {
            s_enemy_was_active[i] = 0u;
            continue;
        }
        if (s_enemy_was_active[i] == 0u || s_enemy_last_type[i] != eb.type) {
            s_enemy_was_active[i] = 1u;
            s_enemy_last_type[i] = eb.type;
            ++s_enemy_spawn_gen[i];
        }
        u8 hint = 0u;
        const u16 aura = ComputeBattlerAuraFlags(static_cast<u8>(i + BATTLE_PARTY_CHARACTERS_COUNT),
                                                 eb.turn.action_flags.value, eb.turn.damage_flags.value,
                                                 eb.focus_counter, eb.meditation_counter, eb.stat_multipliers, hint);
        const f32 vz = ComputeWorldPosViewZ(eb.pos.x.fixed, eb.pos.y.fixed, eb.pos.z.fixed);
        const f32 eff_vz = vz > 0.0f ? vz : FallbackDepthViewZ(static_cast<i16>(eb.depth));
        const u8 masked_hint = static_cast<u8>(hint & SceneCombatantHintMask);
        env->combatants[out_count++] = {
            .screen_x = eb.screen_x,
            .screen_y = eb.screen_y,
            .status_flags = eb.status,
            .aura_flags = aura,
            .form_or_stat_hint = static_cast<u8>(masked_hint | SceneCombatantEnemyFlag),
            .surface = {},
            .view_z = eff_vz,
        };
        const u32 owner_key = PSX_GUEST_ADDR(&eb) & kOwnerAddrMask28;
        const u32 stable_id = (2u << 24u) | (static_cast<u32>(i) << 16u) | static_cast<u32>(s_enemy_spawn_gen[i]);
        BattleAuraAnchor anchor{.owner_key = owner_key,
                                .stable_identity = stable_id,
                                .screen_x = eb.screen_x,
                                .screen_y = eb.screen_y,
                                .view_z = eff_vz,
                                .is_enemy = 1u,
                                .slot = static_cast<u8>(i + BATTLE_PARTY_CHARACTERS_COUNT)};
        anchor.pose.archetype = ResolveEnemyArchetype(eb.enemy_id.byte.type);
        anchor.pose.facing = (eb.facing & 1u) != 0u ? 1.0f : -1.0f;
        ResolveActionPose(anchor.pose, anchor.slot, eb.turn.damage_flags.value);
        PushBattleAuraAnchor(anchor, eb.status, aura, masked_hint);
    }
}

void PopulateBattleCombatants(FieldEnvironment* env) noexcept {
    s_battle_aura_count = 0u;
    if (s_aura_last_encounter != g_Battle.encounter) {
        s_aura_last_encounter = g_Battle.encounter;
        ++s_aura_encounter_gen;
        s_enemy_was_active.fill(0u);
    }
    u8 out_count = 0u;
    PopulateBattlePartyCombatants(env, out_count);
    PopulateBattleEnemyCombatants(env, out_count);
    env->combatant_count = out_count;
}

bool ResolveBattleTargetCenter(u8 selector, i16& out_x, i16& out_y) noexcept {
    i32 sum_x = 0;
    i32 sum_y = 0;
    i32 count = 0;
    if ((selector & BATTLE_TARGET_ENEMY_SIDE) != 0u) {
        for (const EnemyBattler& eb : g_BattleEnemyBattlers) {
            if (IsActiveEnemyCombatant(eb)) {
                sum_x += eb.screen_x;
                sum_y += eb.screen_y;
                ++count;
            }
        }
    }
    if ((selector & BATTLE_TARGET_PARTY_SIDE) != 0u) {
        for (const PartyMember& pm : g_Game.members) {
            if (IsActivePartyCombatant(pm)) {
                sum_x += pm.screen_x.signed_value;
                sum_y += pm.screen_y.signed_value;
                ++count;
            }
        }
    }
    if (count == 0) return false;
    out_x = static_cast<i16>(sum_x / count);
    out_y = static_cast<i16>(sum_y / count);
    return true;
}

bool ResolveBattleSlotScreenPos(i32 slot, i16& out_x, i16& out_y) noexcept {
    if (slot == BATTLE_TARGET_PARTY_SIDE || slot == BATTLE_TARGET_ENEMY_SIDE || slot == BATTLE_TARGET_BOTH_SIDES) {
        return ResolveBattleTargetCenter(static_cast<u8>(slot), out_x, out_y);
    }
    if (slot >= 0 && slot < BATTLE_PARTY_CHARACTERS_COUNT) {
        const PartyMember& pm = g_Game.members[slot];
        if (!IsActivePartyCombatant(pm)) return false;
        out_x = pm.screen_x.signed_value;
        out_y = pm.screen_y.signed_value;
        return true;
    }
    const i32 enemy_idx = slot - BATTLE_PARTY_CHARACTERS_COUNT;
    if (enemy_idx >= 0 && enemy_idx < BATTLE_ENEMY_SLOT_COUNT) {
        const EnemyBattler& eb = g_BattleEnemyBattlers[enemy_idx];
        if (!IsActiveEnemyCombatant(eb)) return false;
        out_x = eb.screen_x;
        out_y = eb.screen_y;
        return true;
    }
    return false;
}

u16 ResolveActiveElementMask(u16 active_ability_id) noexcept {
    if (active_ability_id != 0u && active_ability_id < ABILITY_COUNT) {
        const volatile Ability& ab = g_Abilities[active_ability_id];
        const u32 death_bit = (ab.ability_flags & ABILITY_ELEMENT_DEATH) != 0u ? static_cast<u32>(ELEM_DEATH) : 0u;
        return static_cast<u16>(static_cast<u32>(ab.element) | death_bit);
    }
    if (g_Battle.action_type == BATTLE_ACTION_ATTACK && g_Battle.active_battler < BATTLE_PARTY_CHARACTERS_COUNT) {
        const u8 wid = g_Game.members[g_Battle.active_battler].chr.equip.weapon;
        if (wid < WEAPON_COUNT) return static_cast<u16>(g_Weapons[wid].element);
    }
    return 0u;
}

void ResolveBattleFocusAnchors(FieldEnvironment* env) noexcept {
    env->active_actor_view_z = 0.0f;
    env->target_actor_view_z = 0.0f;
    if (!ValidBattleScreenPos(env->active_actor_x, env->active_actor_y)) {
        for (u8 i = 0u; i < env->combatant_count; ++i) {
            const BattleCombatantVisual& c = env->combatants[i];
            if ((c.form_or_stat_hint & SceneCombatantEnemyFlag) == 0u && ValidBattleScreenPos(c.screen_x, c.screen_y)) {
                env->active_actor_x = c.screen_x;
                env->active_actor_y = c.screen_y;
                break;
            }
        }
    }
    if (ValidBattleScreenPos(env->active_actor_x, env->active_actor_y)) {
        env->battle_visual_flags |= SceneBattleVisActiveActor;
        const f32 vz = ResolveNearestCombatantViewZ(*env, env->active_actor_x, env->active_actor_y);
        env->active_actor_view_z = vz > 0.0f ? vz : FallbackDepthViewZ(static_cast<i16>(g_Battle.active_screen_depth));
    }
    if (ValidBattleScreenPos(env->target_actor_x, env->target_actor_y)) {
        env->battle_visual_flags |= SceneBattleVisTargetActor;
        const f32 vz = ResolveNearestCombatantViewZ(*env, env->target_actor_x, env->target_actor_y);
        env->target_actor_view_z = vz > 0.0f ? vz : FallbackDepthViewZ(g_Battle.target_screen_depth);
    }
}

bool HasActiveBattleMagicEffect() noexcept {
    return std::ranges::any_of(g_BattleEffects__emi_battle_battle_03, [](const BattleEffect& effect) noexcept {
        return effect.header.flags != 0u && effect.slot_mode == BATTLE_EFFECT_MODE_MAGIC;
    });
}

bool HasActiveBattleSpellVisualEffect() noexcept {
    return std::ranges::any_of(g_BattleEffects__emi_battle_battle_03, [](const BattleEffect& effect) noexcept {
        return effect.header.flags != 0u &&
               (effect.slot_mode == BATTLE_EFFECT_MODE_MAGIC || effect.slot_mode == BATTLE_EFFECT_MODE_ACTION);
    });
}

const void* PopulateBattleEnvironment(FieldEnvironment* env) noexcept {
    constexpr u16 kActiveSpell = BATTLE_STATE_EFFECT_LOADING | BATTLE_STATE_AP_PAID;
    constexpr u8 kTurnEffectStep = 2u;
    env->frame = g_FrameCount;
    env->region = psx::ReceivesSunlight(FieldRegion()) ? SceneOutdoorBattle : SceneBattle;
    UpdateWeatherAndClock(env, false, true);
    s_battle_aura_count = 0u;
    if (g_GameEntrySubstate != kBattleUpdateStep) {
        return &g_GfxCurrentBuffer->ot[GFX_LAYER_UI];
    }

    const bool spell_fx =
        g_Battle.phase.mode == kBattleModeTurns && g_Battle.phase.step == kTurnEffectStep &&
        (g_Battle.action_type == BATTLE_ACTION_ABILITY || g_Battle.action_type == BATTLE_ACTION_ITEM) &&
        (g_Battle.flags & (kActiveSpell | BATTLE_STATE_EFFECT_PLAYING)) == kActiveSpell &&
        HasActiveBattleSpellVisualEffect();
    if (!ResolveBattleSlotScreenPos(g_Battle.active_battler, env->active_actor_x, env->active_actor_y)) {
        env->active_actor_x = g_Battle.active_screen_x;
        env->active_actor_y = g_Battle.active_screen_y;
    }
    const u8 target = spell_fx ? g_Battle.target_selector : g_Battle.target;
    if (!ResolveBattleSlotScreenPos(target, env->target_actor_x, env->target_actor_y)) {
        env->target_actor_x = g_Battle.target_screen_x;
        env->target_actor_y = g_Battle.target_screen_y;
    }
    env->active_ability_id =
        (spell_fx && g_Battle.action_type == BATTLE_ACTION_ABILITY && g_Battle.action_id < ABILITY_COUNT)
            ? g_Battle.action_id
            : u16{0u};
    env->active_element_mask = ResolveActiveElementMask(env->active_ability_id);
    u8 vis_flags = (g_Battle.boss_flags != 0u || g_Battle.boss_event_hook != nullptr) ? SceneBattleVisBoss : 0u;
    if (spell_fx) vis_flags |= SceneBattleVisSpellActive;
    env->battle_visual_flags = vis_flags;
    PopulateBattleCombatants(env);
    ResolveBattleFocusAnchors(env);
    return &g_GfxCurrentBuffer->ot[GFX_LAYER_UI];
}

const void* PopulateFishingEnvironment(FieldEnvironment* env) noexcept {
    s_battle_aura_count = 0u;
    env->region = SceneWater;
    env->frame = g_FrameCount;
    env->active_bmagic_id = 0u;
    UpdateWeatherAndClock(env, false, false);
    return &g_GfxCurrentBuffer->ot[GFX_LAYER_BATTLE_SCENE];
}

bool HasFieldPackets() noexcept {
    const i32 layer =
        (g_GameArea.request_flags & AREA_LOAD_FLAG_WORLD_MAP) != 0u ? GFX_LAYER_BACKDROP : GFX_LAYER_FIELD_SCENE;
    return g_GfxBufferIndex < GFX_BUFFER_COUNT && g_GfxOTHeads[layer] != nullptr &&
           g_GfxOTHeads[layer] != &g_GfxLayerLinks[g_GfxBufferIndex][layer];
}

bool QueryOrderingTableBuckets(const void* root, psx::OrderingTableBuckets* out) noexcept {
    if (out == nullptr || g_GfxCurrentBuffer == nullptr || root != &g_GfxCurrentBuffer->ot[GFX_LAYER_BACKDROP]) {
        return false;
    }
    for (usize i = 0u; i < psx::kDrawBucketCount; ++i) {
        out->heads[i] = &g_GfxCurrentBuffer->ot[i];
    }
    out->valid = true;
    return true;
}

void QueryOrderingTableClip(const void* root, const void** begin, const void** end) noexcept {
    if (g_GfxCurrentBuffer == nullptr || root != &g_GfxCurrentBuffer->ot[GFX_LAYER_BACKDROP]) return;
    if (g_GameMode == GAME_MODE_SHOP) {
        *begin = &g_GfxCurrentBuffer->ot[GFX_LAYER_UI];
    } else if (g_GameMode == GAME_MODE_MENU && s_panel_start != nullptr && (g_FrameCount - s_panel_frame) <= 1u &&
               s_panel_buffer == g_GfxBufferIndex) {
        *begin = s_panel_start;
    } else {
        return;
    }
    *end = &g_GfxCurrentBuffer->ot[GFX_LAYER_TOP];
}

const void* QueryOrderingTableWorldEnd(const void* root, FieldEnvironment* env) noexcept {
    if (env == nullptr || g_GfxCurrentBuffer == nullptr || root != &g_GfxCurrentBuffer->ot[GFX_LAYER_BACKDROP]) {
        return nullptr;
    }
    const auto entry = g_SysThreads[0].entry;
    if (g_GameMode != GAME_MODE_BATTLE) s_aura_last_encounter = kNoAuraEncounter;
    if (entry == SYS_StartFrontend || entry == Game_UpdateCampMenu) {
        if (s_field_view.valid != 0u) s_field_view = {};
        s_battle_aura_count = 0u;
        env->flags = SceneEnvFlagStandard4x3Scene;
        return nullptr;
    }
    if (entry != Game_UpdateMain || g_GameMode >= GAME_MODE_COUNT) return nullptr;

    const void* result = nullptr;
    if (g_GameMode == GAME_MODE_BATTLE) {
        result = PopulateBattleEnvironment(env);
    } else if (g_GameMode == GAME_MODE_FISHING) {
        result = PopulateFishingEnvironment(env);
    } else if (g_GameMode != GAME_MODE_NEW_GAME && HasFieldPackets()) {
        const bool menu =
            g_GameMode == GAME_MODE_MENU || g_GameMode == GAME_MODE_ABILITY_MENU || g_GameMode == GAME_MODE_SHISU;
        result = PopulateFieldEnvironment(env, menu);
    }
    env->flags |= SceneEnvFlagWidescreenScene;
    return result;
}

void NameFieldSurface(u32 slot, const AreaCell* cell, u32 role) noexcept {
    if (slot == 0u || slot >= DECOMP_CELL_STORAGE) return;
    const u32 tile = (static_cast<u32>(cell->tile_x) << 8u) | cell->tile_y;
    if (tile != 0u) s_field_surfaces[slot] = (tile << kFieldSurfaceRoleBits) | role;
}

void RefreshFieldSurfaces() noexcept {
    if (s_field_surfaces_frame == g_FrameCount) return;
    s_field_surfaces_frame = g_FrameCount;
    s_field_surfaces.fill(0u);
    for (const auto& row_cells : g_AreaCells) {
        for (const AreaCell& cell : row_cells) {
            const u32 slot = cell.prim_slot & AREA_CELL_PRIM_MASK;
            if (slot != 0u && slot < DECOMP_CELL_STORAGE) {
                NameFieldSurface(slot, &cell, kFieldSurfaceTop);
                NameFieldSurface(g_AreaCellPrims[slot][1].pad1, &cell, kFieldSurfaceEastWall);
                NameFieldSurface(g_AreaCellPrims[slot][1].pad2, &cell, kFieldSurfaceSouthWall);
            }
        }
    }
}

u32 FieldSurface(const void* packet) noexcept {
    const auto offset = static_cast<usize>(reinterpret_cast<uptr>(packet) - reinterpret_cast<uptr>(g_AreaCellPrims));
    if (offset >= sizeof(g_AreaCellPrims)) return 0u;
    RefreshFieldSurfaces();
    return s_field_surfaces[offset / sizeof(g_AreaCellPrims[0])];
}

const FieldOwner* FindFieldOwner(const u8* packet) noexcept {
    const bool frame_ok = s_field_owners_frame == g_FrameCount || (s_field_owners_frame + 1u) == g_FrameCount;
    usize first = 0u;
    usize count = frame_ok ? s_field_owner_count : 0u;
    while (count != 0u) {
        const usize half = count / 2u;
        const FieldOwner* entry = &s_field_owners[first + half];
        if (packet < entry->begin) {
            count = half;
        } else if (packet >= entry->end) {
            first += half + 1u;
            count -= half + 1u;
        } else {
            return entry->buffer == g_GfxBufferIndex ? entry : nullptr;
        }
    }
    return nullptr;
}

PaintedShadow AreaSpriteShadow(const Actor& actor) noexcept {
    if (g_SceneActorDefs == nullptr) return {};
    constexpr usize kMaxSceneRecords = 255u;
    const usize count = std::min<usize>(static_cast<usize>(g_AreaSceneRecordCount), kMaxSceneRecords);
    const AreaActorDef* found = nullptr;
    for (usize i = 0u; i < count; ++i) {
        const AreaActorDef& def = g_SceneActorDefs[i];
        if (def.texture_page != actor.sheet_page || def.texture_v != actor.sheet_row ||
            def.texture_mode != actor.palette_8bit || def.script_section != actor.script_section) {
            continue;
        }
        if (static_cast<u8>(def.clut_select) == actor.clut_select) return PaintedShadowFor(def.id);
        if (found == nullptr) found = &def;
    }
    return found != nullptr ? PaintedShadowFor(found->id) : PaintedShadow{};
}

PaintedShadow ActorShadow(const Actor& actor) noexcept {
    constexpr u32 kPartyBank = 1u;
    constexpr u32 kOffscreen = 8u;
    if ((actor.active_flags & kOffscreen) != 0u) return {};
    PaintedShadow shadow = (actor.active_flags & kPartyBank) != 0u ? kDefaultPaintedShadow : AreaSpriteShadow(actor);
    if (shadow.min_y != PaintedShadow::kAnyRow && actor.scale_flag != 0u) {
        const auto scaled = (static_cast<::core::i64>(shadow.min_y) * actor.scale.y) >> 16;
        shadow.min_y = static_cast<i16>(std::clamp<::core::i64>(scaled, -32767, 32767));
    }
    return shadow;
}

psx::HiddenSlots CellShadow(const FieldOwner& owner, const void* packet) noexcept {
    if (!owner.shadow_known && owner.address == 0u) return {};
    const PaintedShadow shadow = owner.shadow_known ? owner.shadow : ActorShadow(*MEM_PTR(const Actor, owner.address));
    if (shadow.min_y != PaintedShadow::kAnyRow && packet != nullptr) {
        i16 top = 0;
        std::memcpy(&top, static_cast<const u8*>(packet) + offsetof(SPRT, y0) - offsetof(SPRT, r0), sizeof(top));
        if ((top - owner.anchor[1]) < shadow.min_y) return {};
    }
    return shadow.slots;
}

void ActorWorldPosition(const Actor* sprite, f64& out_vx, f64& out_vy, f64& out_vz) noexcept {
    constexpr f64 kXyScale = 1.0 / 512.0;
    constexpr f64 kZScale = -1.0 / 131072.0;
    out_vx = (static_cast<f64>(sprite->pos.x.fixed) * kXyScale) - static_cast<f64>(AREA_CELL_ORIGIN);
    out_vy = (static_cast<f64>(sprite->pos.y.fixed) * kXyScale) - static_cast<f64>(AREA_CELL_ORIGIN);
    out_vz = static_cast<f64>(sprite->pos.z.fixed) * kZScale;
}

psx::SpriteState CaptureSpriteState(const Actor& actor) noexcept {
    const auto table = reinterpret_cast<uptr>(actor.range_54.table);
    const auto script = reinterpret_cast<uptr>(actor.script);
    constexpr std::array<psx::ArenaID, 3> kBanks = {
        psx::ArenaID::AreaScripts,
        psx::ArenaID::BattleScripts,
        psx::ArenaID::PartySprites,
    };
    for (const psx::ArenaID bank : kBanks) {
        const auto& arena = psx::kArenaTable[static_cast<usize>(bank)];
        const auto* base = MEM_PTR(u8, arena.ps1_base);
        const auto start = reinterpret_cast<uptr>(base);
        if ((table - start) >= arena.size) continue;
        const usize at = static_cast<usize>(table - start) + actor.frame_cells;
        if (at >= arena.size) return {};
        const usize length = static_cast<usize>(base[at]) * sizeof(SpriteCell);
        if (length > (arena.size - at - 1u)) return {};
        u8 tick = 0u;
        if (actor.script_pc >= 2u && actor.script_pc <= (2u * actor.script_step_count) &&
            (script - start) < arena.size && ((script - start) + actor.script_pc) <= arena.size) {
            const u8 duration = actor.script[actor.script_pc - 2u];
            if (duration < 128u && duration >= actor.anim_delay) {
                tick = static_cast<u8>(duration - actor.anim_delay);
            }
        }
        return psx::SpriteState{
            .tick = g_FrameCount,
            .area = g_GameArea.area_id,
            .section = actor.script_section,
            .pose = actor.frame_cells,
            .encounter = static_cast<u16>(g_GameMode == GAME_MODE_BATTLE ? g_Battle.encounter : 0u),
            .action = actor.script_record,
            .actor_state = actor.header.mode,
            .step_tick = tick,
            .active = true,
            .cells = {base + at + 1u, length},
        };
    }
    return {};
}

void BeginFieldOwner(const void* owner, bool anchored, i32 x, i32 y) noexcept {
    if (s_field_owners_frame != g_FrameCount) {
        s_field_owners_frame = g_FrameCount;
        s_field_owner_count = 0u;
    }
    const u32 address = owner != nullptr ? PSX_GUEST_ADDR(owner) : 0u;
    s_scaled_actor = nullptr;
    const bool anonymous_model = owner == nullptr && !anchored;
    s_field_owner_open = (address != 0u || anonymous_model) && s_field_owner_count < kFieldOwnerCapacity;
    if (!s_field_owner_open) return;

    FieldOwner& entry = s_field_owners[s_field_owner_count];
    entry = FieldOwner{
        .begin = g_GfxPrimCursor,
        .address = address,
        .anchor = {static_cast<i16>(x), static_cast<i16>(y)},
        .anchored = anchored ? u8{1u} : u8{0u},
        .buffer = g_GfxBufferIndex,
        .shadow_known = true,
    };
}

bool IsRaisedSurface(u64 name) noexcept {
    const u32 role = static_cast<u32>(name & ((1u << kFieldSurfaceRoleBits) - 1u));
    return (name >> kFieldOwnerNameShift) != 0u || role == kFieldSurfaceEastWall || role == kFieldSurfaceSouthWall;
}

bool AnyBattleFormEffectPlaying() noexcept {
    if (HasActiveBattleMagicEffect()) return true;
    return std::ranges::any_of(std::span(g_Game.members).first(BATTLE_PARTY_CHARACTERS_COUNT),
                               [](const PartyMember& member) noexcept {
                                   return (member.u.turn.damage_flags.value & BATTLER_DAMAGE_FORM_EFFECT_PLAYING) != 0u;
                               });
}

u8 QueryBattleCombatantRole(u64 name) noexcept {
    if (g_GameMode != GAME_MODE_BATTLE || name == 0u) return 0u;
    if (s_battle_role_frame != g_FrameCount || s_battle_role_buffer != static_cast<i32>(g_GfxBufferIndex)) {
        s_battle_role_frame = g_FrameCount;
        s_battle_role_buffer = static_cast<i32>(g_GfxBufferIndex);
        s_battle_role_blocked = AnyBattleFormEffectPlaying();
        s_battle_party_begin = PSX_GUEST_ADDR(&g_Game.members[0]);
        s_battle_party_end =
            s_battle_party_begin + static_cast<u32>(sizeof(g_Game.members[0]) * BATTLE_PARTY_CHARACTERS_COUNT);
        s_battle_enemy_begin = PSX_GUEST_ADDR(&g_BattleEnemyBattlers[0]);
        s_battle_enemy_end =
            s_battle_enemy_begin + static_cast<u32>(sizeof(g_BattleEnemyBattlers[0]) * BATTLE_ENEMY_SLOT_COUNT);
    }
    if (s_battle_role_blocked) return 0u;
    const auto addr = static_cast<u32>(name >> kFieldOwnerNameShift);
    if (addr >= s_battle_party_begin && addr < s_battle_party_end) return 1u;
    if (addr >= s_battle_enemy_begin && addr < s_battle_enemy_end) return 2u;
    return 0u;
}

u64 LookupPrimitiveOwner(const void* packet, const i16** anchor) noexcept {
    const FieldOwner* owner = FindFieldOwner(static_cast<const u8*>(packet));
    if (owner == nullptr) return FieldSurface(packet);
    if (owner->address == 0u) return 0u;
    const u64 name = static_cast<u64>(owner->address) << kFieldOwnerNameShift;
    if (owner->anchored != 0u) {
        *anchor = owner->anchor;
        return name;
    }
    return name | static_cast<u32>(static_cast<const u8*>(packet) - owner->begin);
}

void FillSpritePlacement(const void* packet, psx::PrimitiveOwner* placement) noexcept {
    const FieldOwner* owner = FindFieldOwner(static_cast<const u8*>(packet));
    if (owner == nullptr || owner->anchored == 0u || placement == nullptr) return;
    placement->sub_x = owner->sub_x;
    placement->sub_y = owner->sub_y;
    placement->world_x = owner->world_x;
    placement->world_y = owner->world_y;
    placement->world_z = owner->world_z;
    placement->clearance = owner->clearance;
    placement->shadow_root = owner->shadow_root;
    placement->has_world_pos = owner->has_world_pos != 0u;
    placement->pose = owner->pose;
    placement->sprite = owner->sprite;
    placement->painted_shadow = CellShadow(*owner, packet);
}

bool ShouldWrapBattleGauges() noexcept {
    if (!HookSystem::Policy().widescreen || !psx::WideBossFraming() || psx::WidescreenVisibleExtraCols() <= 0) {
        return false;
    }
    return g_GameArea.area_id == AREA_ID_CLIFF_GAIST || g_GameArea.area_id == AREA_ID_BOSS_LOOKALIKE_SAMPLE_9;
}

void SetActorSupport(FieldOwner& entry, const Actor* sprite, f64 wz) {
    // Screen-space actors do not have a terrain sample. For field actors, use the same height
    // convention as the grid projection and avoid sampling outside the loaded map.
    const auto x = sprite->pos.x.fixed;
    const auto y = sprite->pos.y.fixed;
    constexpr u32 kCellFractionBits = 16u;
    if (x >= 0 && y >= 0 && (x >> kCellFractionBits) + 1 < g_AreaMapBundle.width &&
        (y >> kCellFractionBits) + 1 < g_AreaMapBundle.height) {
        const f64 floor_z = -0.5 * static_cast<f64>(Area_HeightSample(x, y));
        const f64 rise = floor_z - wz;
        const f64 depth = ComputeWorldPosViewZ(x, y, sprite->pos.z.fixed);
        if (rise > 0.0 && depth > 0.0) {
            const f64 focal = static_cast<f64>(ReadGeomScreen());
            const auto matrix = CopyVolatileMatrix(g_CameraMatrix);
            const f64 slope = static_cast<f64>(matrix.m[1][2]) / static_cast<f64>(ONE);
            entry.clearance = static_cast<f32>(std::abs(slope) * rise * focal / depth);
        }
    }
    // Multipart combatants can have separate screen offsets and a shared world attachment.
    // Match only exact fixed-point positions. Keep the original owner for palette, animation and targeting.
    if (g_GameMode == GAME_MODE_BATTLE) {
        for (const EnemyBattler& enemy : g_BattleEnemyBattlers) {
            if (enemy.pos.x.fixed == x && enemy.pos.y.fixed == y && enemy.pos.z.fixed == sprite->pos.z.fixed &&
                IsActiveEnemyCombatant(enemy)) {
                entry.shadow_root = static_cast<u64>(PSX_GUEST_ADDR(&enemy)) << kFieldOwnerNameShift;
                break;
            }
        }
    }
}

} // namespace

i32 FieldSceneViewportLeft() noexcept {
    return HookSystem::Policy().widescreen ? -psx::WidescreenHostExtraCols() : 0;
}

i32 FieldSceneViewportRight() noexcept {
    return HookSystem::Policy().widescreen ? (psx::kRetailViewportWidth + psx::WidescreenHostExtraCols())
                                           : psx::kRetailViewportWidth;
}

i32 FieldSceneRingInset(i32 inset) noexcept {
    if (!HookSystem::Policy().widescreen) return inset;
    const i32 margin = psx::WidescreenHostExtraCols();
    if (margin <= 0) {
        if (HookSystem::Policy().IsVanilla()) return inset;
        // Expand the 4:3 terrain ring slightly so diagonal camera rotations do not clip corner cells.
        constexpr i32 kRotationRingGuardCells = 2;
        return inset > kRotationRingGuardCells ? inset - kRotationRingGuardCells : 0;
    }
    constexpr i32 kRingOverdrawMarginPx = 128;
    constexpr i32 kPixelsPerCell = 20;
    const i32 cells = (margin + kRingOverdrawMarginPx + (kPixelsPerCell - 1)) / kPixelsPerCell;
    return inset > cells ? inset - cells : 0;
}

i32 FieldSceneWorldMapCloudDepth(i32 otz, i32 cue) noexcept {
    // Vanilla classified clouds by their fog cue, including a zero cue in clear air.
    return (!HookSystem::Policy().IsVanilla() && psx::WorldMapDepthCulling()) ? otz : cue;
}

void FieldSceneFixedEnemyCard(i32* x, i32* y) noexcept {
    if (x == nullptr || y == nullptr || !ShouldWrapBattleGauges()) return;
    constexpr i32 kPartyLeft = -50;
    constexpr i32 kEnemyTop = 160;
    *x = kPartyLeft;
    *y = kEnemyTop;
}

i32 FieldSceneWrapPartyPanel(i16* x, i16* y, i16* last_x, i16* last_y) noexcept {
    if (x == nullptr || y == nullptr || last_x == nullptr || last_y == nullptr || !ShouldWrapBattleGauges()) {
        return 0;
    }
    // Stack the enemy card and third gauge below the wide-boss left wing, clear of command lists.
    constexpr i32 kPartyLeft = -50;
    constexpr i32 kEnemyTop = 160;
    constexpr i32 kRowGap = 2;
    constexpr i32 kEnemyHeight = 21;
    constexpr i32 kGaugeHeight = 26;
    constexpr i32 kPartyTop = kEnemyTop + kEnemyHeight + kRowGap;
    constexpr i32 kRowPitch = kGaugeHeight + kRowGap;
    constexpr i32 kRestY = 200;
    constexpr i32 kSlideStep = 4;
    constexpr i32 kExtraStep = 3;
    const i32 slide = static_cast<i32>(*y) - kRestY;
    *last_x = static_cast<i16>(kPartyLeft);
    *last_y = static_cast<i16>(kPartyTop + slide + (slide * kExtraStep / kSlideStep));
    *x = static_cast<i16>(kPartyLeft);
    *y = static_cast<i16>(*last_y + kRowPitch);
    return 1;
}

::core::Span<const BattleAuraAnchor> CurrentBattleAuraAnchors() noexcept {
    return {s_battle_aura_anchors.data(), s_battle_aura_count};
}

bool HasRecentFieldOwners() noexcept {
    return s_field_owner_count != 0u &&
           (s_field_owners_frame == g_FrameCount || (s_field_owners_frame + 1u) == g_FrameCount);
}

void InstallFieldSceneHooks() noexcept {
    ResetFieldSceneCaches();
    psx::SetOrderingTableBuckets(&QueryOrderingTableBuckets);
    psx::SetOrderingTableWorldEnd(&QueryOrderingTableWorldEnd);
    psx::SetOrderingTableClip(&QueryOrderingTableClip);
    psx::SetPrimitiveOwner(&LookupPrimitiveOwner, psx::SceneOwnerHooks{
                                                      .raised = &IsRaisedSurface,
                                                      .battle_role = &QueryBattleCombatantRole,
                                                      .sprite_placement = &FillSpritePlacement,
                                                  });
}

void ResetFieldSceneCaches() noexcept {
    s_field_view = {};
    s_field_owner_count = 0u;
    s_field_owners_frame = 0u;
    s_field_owner_open = false;
    s_scaled_actor = nullptr;
    s_field_surfaces.fill(0u);
    s_field_surfaces_frame = 0xFFFFFFFFu;
    s_panel_tail = nullptr;
    s_panel_start = nullptr;
    s_panel_frame = 0u;
    s_panel_buffer = 0u;
    s_battle_role_frame = 0xFFFFFFFFu;
    s_battle_role_buffer = -1;
    s_battle_role_blocked = false;
    s_battle_aura_count = 0u;
    s_aura_last_encounter = kNoAuraEncounter;
    s_enemy_was_active.fill(0u);
    s_enemy_last_type.fill(0u);
    Port_ClearFieldCameraFrame();
}

void FieldSceneBeginDecal(const void* /*cell*/, u32 /*scroll*/, u32 /*drift*/) {
    BeginFieldOwner(nullptr, false, 0, 0);
}

void FieldSceneBeginModel(const void* owner) {
    BeginFieldOwner(owner, false, 0, 0);
}

void FieldSceneBeginSprite(const void* actor) {
    if (actor == nullptr) return;
    const auto* sprite = static_cast<const Actor*>(actor);
    BeginFieldOwner(actor, true, static_cast<i16>(sprite->screen_x), sprite->screen_y);
    if (!s_field_owner_open) return;

    FieldOwner& entry = s_field_owners[s_field_owner_count];
    entry.shadow = ActorShadow(*sprite);
    constexpr u32 kOffscreenActorFlag = 8u;
    if ((sprite->active_flags & kOffscreenActorFlag) == 0u) {
        entry.sprite = CaptureSpriteState(*sprite);
        s_scaled_actor = sprite->scale_flag != 0u ? sprite : nullptr;
        f64 wx = 0.0;
        f64 wy = 0.0;
        f64 wz = 0.0;
        ActorWorldPosition(sprite, wx, wy, wz);
        entry.world_x = static_cast<f32>(wx);
        entry.world_y = static_cast<f32>(wy);
        entry.world_z = static_cast<f32>(wz);
        SetActorSupport(entry, sprite, wz);
        entry.has_world_pos = 1u;
    }
}

void FieldSceneEndDraw() {
    if (!s_field_owner_open) return;
    FieldOwner& owner = s_field_owners[s_field_owner_count];
    if (owner.begin != g_GfxPrimCursor) {
        owner.end = g_GfxPrimCursor;
        if (s_scaled_actor != nullptr) owner.shadow = ActorShadow(*s_scaled_actor);
        ++s_field_owner_count;
    }
    s_field_owner_open = false;
    s_scaled_actor = nullptr;
}

void FieldSceneUIPanelBegin() {
    s_panel_tail = g_GfxOTHeads[GFX_LAYER_UI];
}

f32 CurrentFieldCameraPitchRad() noexcept {
    constexpr f32 kDefaultIsoPitchRad = 0.48f;
    constexpr f32 kMinPitchRad = 0.30f;
    constexpr f32 kMaxPitchRad = 0.78f;
    if (s_field_view.valid == 0u) return kDefaultIsoPitchRad;
    // PS1 camera pitch angle.vx is 12-bit signed/wrapped (4096 = 2*pi).
    const i32 signed_ang = ((static_cast<i32>(s_field_view.pitch) + ANGLE_180) & ANGLE_MASK) - ANGLE_180;
    const f32 raw_rad = std::abs(static_cast<f32>(signed_ang) * static_cast<f32>(kFullTurn / 4096.0));
    if (!(raw_rad >= 0.12f && raw_rad <= 1.25f) || !std::isfinite(raw_rad)) return kDefaultIsoPitchRad;
    return std::clamp(raw_rad, kMinPitchRad, kMaxPitchRad);
}

void FieldSceneUIPanelEnd() {
    if (g_GameMode != GAME_MODE_MENU) return;
    s_panel_start =
        (s_panel_tail != nullptr && s_panel_tail != g_GfxOTHeads[GFX_LAYER_UI]) ? nextPrim(s_panel_tail) : nullptr;
    s_panel_frame = g_FrameCount;
    s_panel_buffer = g_GfxBufferIndex;
}

} // namespace bof3::bridge
