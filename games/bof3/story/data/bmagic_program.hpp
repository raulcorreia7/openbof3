#pragma once

// [bof3:bmagic.program] Source: BMAGIC (emi/bmagic/magic001..155 :: BMagicProgram)
// Complete 124/124 retail bmagic spell overlay registry and shared PSX GTE/GPU
// primitive execution helpers (magic001..magic226).
// Uses ProgramRegistry<BMagicProgram> and shared PsxPrimEmitter (POLY_G3/G4/FT4/SPRT,
// ABR 0..3, STP, 2x Gouraud, GFX_PaletteAllocFade, and camera pitch shake).

#include <bof3/assets/schema/types.hpp>
#include <bof3/story/data/program_registry.hpp>
#include <bof3/systems/battle/bmagic_rules.hpp>
#include <bof3/systems/core/psx_prim_emitter.hpp>

namespace bof3::story::spells {

using ::core::i16;
using ::core::i32;
using ::core::StrView;
using ::core::u16;
using ::core::u8;
using ::core::usize;
using ::core::Vec3;
inline constexpr usize kBMagicOverlayCount = 124u;
inline constexpr i16 kBMagicDefaultCameraPitch = -682; // retail -DEG(60)
inline constexpr i16 kBMagicCameraShakeDelta = 20;     // retail BMAGIC_SWING_CAMERA +/-20
inline constexpr u8 kDragonFormWhelp = 0u;
inline constexpr u8 kDragonFormKaiser = 1u;
inline constexpr u8 kDragonFormTiamat = 2u;

enum class BMagicCategory : u8 {
    Elemental = 0,
    Breath,
    DragonTransform,
    Summon,
    Healing,
    BuffDebuff,
    BossSignature,
};

enum class BMagicPrimPattern : u8 {
    RingBurst = 0,
    BoltBeam,
    FlameColumn,
    SparkleRise,
    BuffOrbit,
    DarkRingDisc,
    StarFan,
    TrailArc,
    TexturedAura,
    DragonShift,
    ScreenWave,
};

struct BMagicContext {
    u16 magic_id = 0u;
    u16 tick = 0u;
    Vec3 origin{0.0f, 0.0f, 0.0f};
    Vec3 target{2.0f, 0.0f, 0.0f};
    u8 dragon_form = kDragonFormWhelp;
    i16 camera_pitch = kBMagicDefaultCameraPitch;
    i32 active_fade_slot = ::bof3::story::PsxPrimEmitter::kInvalidFadeSlot;
    bool impact_fired = false;
    bool finished = false;
    WhelpBreath::Stream whelp_stream{};
    u8 fade_count = BMagicRules::kPaletteFadeFrames;
    u8 fade_mode = 0u;
    ::bof3::story::PsxPrimEmitter* prim_emitter = nullptr;
};

struct BMagicStepResult {
    bool impact_now = false;
    bool finished = false;
    bool camera_shook = false;
    bool palette_faded = false;
};

struct BMagicProgram {
    u16 magic_id = 0u;
    StrView name{};
    BMagicCategory category = BMagicCategory::Elemental;
    BMagicPrimPattern pattern = BMagicPrimPattern::RingBurst;
    PsxAbrMode abr = PsxAbrMode::Additive;
    u16 total_ticks = 30u;
    u16 impact_tick = 15u;
    u8 tint_r = 255u;
    u8 tint_g = 128u;
    u8 tint_b = 64u;
    bool has_palette_fade = false;
    bool has_camera_shake = false;
    bool uses_dragon_archive = false;
    BMagicStepResult (*on_tick)(const BMagicProgram& program, BMagicContext& ctx) = nullptr;
};

// Initializes execution state for a bmagic overlay program.
void BMagicBegin(BMagicContext& ctx, const BMagicProgram& program, Vec3 origin, Vec3 target,
                 ::bof3::story::PsxPrimEmitter* emitter) noexcept;

// Deduplicated shared tick handlers for retail bmagic families.
[[nodiscard]] BMagicStepResult BMagicSharedStepTick(const BMagicProgram& program, BMagicContext& ctx);
[[nodiscard]] BMagicStepResult BMagicStepWhelpBreath(const BMagicProgram& program, BMagicContext& ctx);
[[nodiscard]] BMagicStepResult BMagicStepDragonTransform(const BMagicProgram& program, BMagicContext& ctx);
[[nodiscard]] BMagicStepResult BMagicStepBossSignature(const BMagicProgram& program, BMagicContext& ctx);

// Registers all 124 retail bmagic spell overlays (magic001..magic226) in ProgramRegistry.
void RegisterAllBMagicPrograms(ProgramRegistry<BMagicProgram>& registry);

} // namespace bof3::story::spells
