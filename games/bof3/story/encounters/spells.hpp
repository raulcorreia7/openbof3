#pragma once

// [bof3:story.spells] Unified battle magic spell registry (124 spells, magic001..magic226),
// Act 1 spell runner, and 2D PSX primitive emitter contract.
// Source: bof3-decomp src/overlays/bmagic/magic001/ .. magic226/, src/overlays/bmagic/shared/

#include <bof3/assets/schema/types.hpp>
#include <bof3/story/ids.hpp>
#include <bof3/story/registry.hpp>
#include <bof3/systems/battle/bmagic_rules.hpp>
#include <bof3/systems/core/catalog_view.hpp>
#include <bof3/systems/core/psx_prim_emitter.hpp>

#include <array>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace bof3::story::spells {

using ::core::i16;
using ::core::i32;
using ::core::i8;
using ::core::StrView;
using ::core::u16;
using ::core::u8;
using ::core::usize;
using ::core::Vec3;

struct SpellProgram;
struct SpellState;
struct SpellStepResult;

inline constexpr usize kSpellCount = 124u;
inline constexpr i16 kDefaultSpellCameraPitch = -682;
inline constexpr i16 kSpellCameraShakeDelta = 20;
inline constexpr usize kSpellMaxBeats = 10u;
inline constexpr usize kSpellMaxHitWaves = 4u;

enum class DragonForm : u8 {
    Whelp = 0u,
    Kaiser = 1u,
    Tiamat = 2u,
};

enum class SpellId : u16 {
    Flare = 1u,
    Frost = 2u,
    Jolt = 3u,
    ElementStrike = 4u,
    Heal = 6u,
    Vitalize = 8u,
    Chlorine = 9u,
    Purify = 10u,
    Buff = 12u,
    SnapWave = 13u,
    Revive = 15u,
    Ebonfire = 17u,
    WhelpBreath = 20u,
    Protect = 21u,
};

enum class AbrMode : u8 {
    Average = 0,
    Additive = 1,
    Subtractive = 2,
    QuarterAdd = 3,
};

enum class PsxPrimKind : u8 {
    PolyG3 = 0,
    PolyG4 = 1,
    PolyFt4 = 2,
    Sprt = 3,
    PaletteFade = 4,
    CellSetPalette = 5,
};

struct PsxVertex2D {
    i16 x = 0;
    i16 y = 0;
    u8 r = 128u;
    u8 g = 128u;
    u8 b = 128u;
    u8 u = 0u;
    u8 v = 0u;
};

struct PsxPrimCommand {
    PsxPrimKind kind = PsxPrimKind::PolyG3;
    std::array<PsxVertex2D, 4> verts{};
    u16 tpage = 0u;
    u16 clut = 0u;
    u16 width = 0u;
    u16 height = 0u;
    AbrMode abr = AbrMode::Average;
    bool stp = false;
    bool gouraud_2x = true;
    u16 cell_index = 0u;
    u16 palette_index = 0u;
    i8 fade_delta = 0;
    u8 fade_frames = 0u;
};

class PsxPrimEmitter {
public:
    void Clear() noexcept { m_commands.clear(); }
    [[nodiscard]] std::span<const PsxPrimCommand> Commands() const noexcept { return m_commands; }
    [[nodiscard]] usize Size() const noexcept { return m_commands.size(); }

    void EmitPolyG3(const PsxVertex2D& v0, const PsxVertex2D& v1, const PsxVertex2D& v2, AbrMode abr = AbrMode::Average,
                    bool stp = false, bool gouraud_2x = true) {
        PsxPrimCommand cmd{};
        cmd.kind = PsxPrimKind::PolyG3;
        cmd.verts[0] = v0;
        cmd.verts[1] = v1;
        cmd.verts[2] = v2;
        cmd.abr = abr;
        cmd.stp = stp;
        cmd.gouraud_2x = gouraud_2x;
        m_commands.push_back(cmd);
    }

    void EmitPolyG4(const PsxVertex2D& v0, const PsxVertex2D& v1, const PsxVertex2D& v2, const PsxVertex2D& v3,
                    AbrMode abr = AbrMode::Average, bool stp = false, bool gouraud_2x = true) {
        PsxPrimCommand cmd{};
        cmd.kind = PsxPrimKind::PolyG4;
        cmd.verts = {v0, v1, v2, v3};
        cmd.abr = abr;
        cmd.stp = stp;
        cmd.gouraud_2x = gouraud_2x;
        m_commands.push_back(cmd);
    }

    void EmitPolyFt4(const PsxVertex2D& v0, const PsxVertex2D& v1, const PsxVertex2D& v2, const PsxVertex2D& v3,
                     u16 tpage, u16 clut, AbrMode abr = AbrMode::Average, bool stp = false, bool gouraud_2x = true) {
        PsxPrimCommand cmd{};
        cmd.kind = PsxPrimKind::PolyFt4;
        cmd.verts = {v0, v1, v2, v3};
        cmd.tpage = tpage;
        cmd.clut = clut;
        cmd.abr = abr;
        cmd.stp = stp;
        cmd.gouraud_2x = gouraud_2x;
        m_commands.push_back(cmd);
    }

    void EmitSprt(const PsxVertex2D& pos, u16 width, u16 height, u16 clut, AbrMode abr = AbrMode::Average,
                  bool stp = false) {
        PsxPrimCommand cmd{};
        cmd.kind = PsxPrimKind::Sprt;
        cmd.verts[0] = pos;
        cmd.width = width;
        cmd.height = height;
        cmd.clut = clut;
        cmd.abr = abr;
        cmd.stp = stp;
        m_commands.push_back(cmd);
    }

    void EmitPaletteAllocFade(u16 palette_index, i8 fade_delta, u8 fade_frames) {
        PsxPrimCommand cmd{};
        cmd.kind = PsxPrimKind::PaletteFade;
        cmd.palette_index = palette_index;
        cmd.fade_delta = fade_delta;
        cmd.fade_frames = fade_frames;
        m_commands.push_back(cmd);
    }

    void EmitAreaCellSetPalette(u16 cell_index, u16 palette_index) {
        PsxPrimCommand cmd{};
        cmd.kind = PsxPrimKind::CellSetPalette;
        cmd.cell_index = cell_index;
        cmd.palette_index = palette_index;
        m_commands.push_back(cmd);
    }

private:
    std::vector<PsxPrimCommand> m_commands{};
};

enum class SpellCategory : u8 {
    Elemental = 0,
    Breath,
    DragonTransform,
    Summon,
    Healing,
    BuffDebuff,
    BossSignature,
};

enum class SpellPattern : u8 {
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

enum class SpellFlag : u8 {
    None = 0u,
    PaletteFade = 1u << 0u,
    CameraShake = 1u << 1u,
    DragonArchive = 1u << 2u,
    SplitUiAdditiveFlash = 1u << 3u,
    FootGroundedRing = 1u << 4u,
    MultiHit = 1u << 5u,
    OffsetDispatch = 1u << 6u,
};

[[nodiscard]] constexpr SpellFlag operator|(SpellFlag a, SpellFlag b) noexcept {
    return static_cast<SpellFlag>(std::to_underlying(a) | std::to_underlying(b));
}

[[nodiscard]] constexpr bool HasSpellFlag(SpellFlag mask, SpellFlag flag) noexcept {
    return (std::to_underlying(mask) & std::to_underlying(flag)) != 0u;
}

enum class SpellBeatKind : u8 {
    Windup = 0,
    Release,
    Impact,
    Aftermath,
    Fade,
    Settle,
};

// One contiguous slice of a spell's overlay timeline. The beat kind selects how the
// primitive emitter presents the slice and whether the UI flash layer is active.
struct SpellBeat {
    u16 start_tick = 0u;
    u16 end_tick = 0u;
    SpellBeatKind kind = SpellBeatKind::Release;
    SpellPattern pattern = SpellPattern::RingBurst;
    u8 dispatch_offset = 0u;
};

using SpellStepFn = void (*)(const SpellProgram&, SpellState&, SpellStepResult&);

struct SpellTiming {
    u16 total_ticks = 30u;
    u16 impact_tick = 15u;
};

struct SpellTint {
    u8 r = 255u;
    u8 g = 128u;
    u8 b = 64u;
};

struct SpellState {
    u16 magic_id = 0u;
    u16 tick = 0u;
    Vec3 origin{0.0f, 0.0f, 0.0f};
    Vec3 target{2.0f, 0.0f, 0.0f};
    DragonForm dragon_form = DragonForm::Whelp;
    i16 camera_pitch = kDefaultSpellCameraPitch;
    i32 active_fade_slot = ::bof3::story::PsxPrimEmitter::kInvalidFadeSlot;
    bool impact_fired = false;
    bool finished = false;
    WhelpBreath::Stream whelp_stream{};
    u8 fade_count = BMagicRules::kPaletteFadeFrames;
    u8 fade_mode = 0u;
    u8 beat_index = 0u;
    u8 hit_wave_index = 0u;
    u8 camera_swing_elapsed = 0u;
    u8 camera_settle_elapsed = 0u;
    bool split_ui_flash_active = false;
    ::bof3::story::PsxPrimEmitter* prim_emitter = nullptr;
};

struct SpellStepResult {
    bool impact_now = false;
    bool finished = false;
    bool camera_shook = false;
    bool palette_faded = false;
    bool hit_wave_now = false;
    bool split_ui_flash = false;
    u8 hit_wave_index = 0u;
};

[[nodiscard]] SpellStepResult StepDefaultSpell(const SpellProgram& program, SpellState& ctx);
[[nodiscard]] SpellStepResult StepWhelpBreath(const SpellProgram& program, SpellState& ctx);
[[nodiscard]] SpellStepResult StepDragonTransform(const SpellProgram& program, SpellState& ctx);
[[nodiscard]] SpellStepResult StepBossSignature(const SpellProgram& program, SpellState& ctx);

// Decompressed choreography record for one magic overlay: exact overlay beat layout,
// hit-wave ticks, swing camera timing, palette fade, split-UI additive flash flag,
// and the overlay's offset step-dispatch base (applied through DispatchByteFrom).
struct SpellChoreography {
    u16 magic_id = 0u;
    u16 total_ticks = 0u;
    u16 impact_tick = 0u;
    u8 step_table_offset = 0u;
    u8 beat_count = 0u;
    u8 hit_wave_count = 0u;
    std::array<u16, kSpellMaxHitWaves> hit_ticks{};
    std::array<SpellBeat, kSpellMaxBeats> beats{};
    std::array<SpellStepFn, kSpellMaxBeats> step_handlers{};
    SpellPattern pattern = SpellPattern::RingBurst;
    SpellCategory category = SpellCategory::Elemental;
    PsxAbrMode abr = PsxAbrMode::Additive;
    SpellFlag flags = SpellFlag::None;
    u8 tint_r = 255u;
    u8 tint_g = 128u;
    u8 tint_b = 64u;
    u8 camera_swing_ticks = 0u;
    u8 camera_settle_ticks = 0u;
    SpellStepResult (*on_tick)(const SpellProgram&, SpellState&) = StepDefaultSpell;
};

struct SpellProgram {
    u16 magic_id = 0u;
    Str name{};
    SpellCategory category = SpellCategory::Elemental;
    SpellPattern pattern = SpellPattern::RingBurst;
    PsxAbrMode abr = PsxAbrMode::Additive;
    u16 total_ticks = 30u;
    u16 impact_tick = 15u;
    u8 tint_r = 255u;
    u8 tint_g = 128u;
    u8 tint_b = 64u;
    bool has_palette_fade = false;
    bool has_camera_shake = false;
    bool uses_dragon_archive = false;
    bool split_ui_additive_flash = false;
    bool foot_grounded_ring = false;
    bool multi_hit = false;
    SpellFlag flags = SpellFlag::None;
    u8 step_table_offset = 0u;
    u8 beat_count = 0u;
    u8 hit_wave_count = 0u;
    u8 camera_swing_ticks = 0u;
    u8 camera_settle_ticks = 0u;
    std::array<u16, kSpellMaxHitWaves> hit_ticks{};
    std::array<SpellBeat, kSpellMaxBeats> beats{};
    std::array<SpellStepFn, kSpellMaxBeats> step_handlers{};
    ::core::StrID script_hook_id{};
    void* userdata = nullptr;
    SpellStepResult (*on_tick)(const SpellProgram& program, SpellState& ctx) = StepDefaultSpell;
};

struct ChildhoodSpellDesc {
    u16 magic_id = 0u;
    cstr name = "";
    u16 total_ticks = 30u;
    u16 impact_tick = 15u;
    AbrMode blend_mode = AbrMode::Additive;
    bool emits_palette_fade = false;
    bool is_whelp_breath = false;
};

struct ChildhoodSpellState {
    u16 magic_id = 0u;
    u16 tick = 0u;
    i16 origin_x = 160;
    i16 origin_y = 120;
    i16 target_x = 220;
    i16 target_y = 110;
    bool impact_fired = false;
    bool finished = false;
    WhelpBreath::Stream whelp_stream{};
    u8 fade_count = BMagicRules::kPaletteFadeFrames;
    u8 fade_mode = 0u;
};

class ChildhoodSpells {
public:
    [[nodiscard]] static std::optional<ChildhoodSpellDesc> Find(u16 magic_id) noexcept;
    [[nodiscard]] static std::optional<ChildhoodSpellDesc> Find(SpellId spell) noexcept { return Find(Id(spell)); }
    [[nodiscard]] static std::span<const ChildhoodSpellDesc> AllSpells() noexcept;
    static void Begin(ChildhoodSpellState& state, u16 magic_id, i16 origin_x, i16 origin_y, i16 target_x,
                      i16 target_y) noexcept;
    static void Begin(ChildhoodSpellState& state, SpellId spell, i16 origin_x, i16 origin_y, i16 target_x,
                      i16 target_y) noexcept {
        Begin(state, Id(spell), origin_x, origin_y, target_x, target_y);
    }
    [[nodiscard]] static bool StepTick(ChildhoodSpellState& state, PsxPrimEmitter& emitter);
};

[[nodiscard]] std::span<const SpellChoreography> AllSpellChoreographies() noexcept;
[[nodiscard]] const SpellChoreography* FindSpellChoreography(u16 magic_id) noexcept;
[[nodiscard]] bool IsSplitUiAdditiveFlash(u16 magic_id) noexcept;
[[nodiscard]] constexpr bool IsFootGroundedRingPattern(SpellPattern pattern) noexcept {
    return pattern == SpellPattern::RingBurst || pattern == SpellPattern::DarkRingDisc;
}

void BeginSpell(SpellState& ctx, const SpellProgram& program, Vec3 origin, Vec3 target,
                ::bof3::story::PsxPrimEmitter* emitter) noexcept;

void RegisterAllSpells(ProgramRegistry<SpellProgram>& registry);
void SeedSpellPrototypes(const ProgramRegistry<SpellProgram>& registry, sim::PrototypeDb& out_db,
                         bof3::core::StableIdRegistry* ids = nullptr);
void HydrateFromCatalog(ProgramRegistry<SpellProgram>& registry, const sim::PrototypeDb& db,
                        const bof3::core::StableIdRegistry* ids = nullptr);

} // namespace bof3::story::spells
