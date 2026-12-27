#pragma once

// [bof3:story.spells] Unified battle magic spell registry (124 spells, magic001..magic226),
// Act 1 spell runner, and 2D PSX primitive emitter contract.

#include <bof3/assets/schema/types.hpp>
#include <bof3/story/story_registry.hpp>
#include <bof3/systems/battle/bmagic_rules.hpp>
#include <bof3/systems/core/psx_prim_emitter.hpp>

#include <array>
#include <optional>
#include <span>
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

inline constexpr usize kBMagicOverlayCount = 124u;
inline constexpr i16 kBMagicDefaultCameraPitch = -682;
inline constexpr i16 kBMagicCameraShakeDelta = 20;
inline constexpr u8 kDragonFormWhelp = 0u;
inline constexpr u8 kDragonFormKaiser = 1u;
inline constexpr u8 kDragonFormTiamat = 2u;

inline constexpr u16 kMagicIdFlare = 1u;
inline constexpr u16 kMagicIdFrost = 2u;
inline constexpr u16 kMagicIdJolt = 3u;
inline constexpr u16 kMagicIdElementStrike = 4u;
inline constexpr u16 kMagicIdHeal = 6u;
inline constexpr u16 kMagicIdVitalize = 8u;
inline constexpr u16 kMagicIdChlorine = 9u;
inline constexpr u16 kMagicIdPurify = 10u;
inline constexpr u16 kMagicIdBuff = 12u;
inline constexpr u16 kMagicIdSnapWave = 13u;
inline constexpr u16 kMagicIdRevive = 15u;
inline constexpr u16 kMagicIdEbonfire = 17u;
inline constexpr u16 kMagicIdWhelpBreath = 20u;
inline constexpr u16 kMagicIdProtect = 21u;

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

struct BMagicSpellDesc {
    u16 magic_id = 0u;
    cstr name = "";
    u16 total_ticks = 30u;
    u16 impact_tick = 15u;
    AbrMode blend_mode = AbrMode::Additive;
    bool emits_palette_fade = false;
    bool is_whelp_breath = false;
};

struct BMagicExecutionState {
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
    [[nodiscard]] static std::optional<BMagicSpellDesc> Find(u16 magic_id) noexcept;
    [[nodiscard]] static std::span<const BMagicSpellDesc> AllSpells() noexcept;
    static void Begin(BMagicExecutionState& state, u16 magic_id, i16 origin_x, i16 origin_y, i16 target_x,
                      i16 target_y) noexcept;
    [[nodiscard]] static bool StepTick(BMagicExecutionState& state, PsxPrimEmitter& emitter);
};

using SpellRegistry = ChildhoodSpells;

void BMagicBegin(BMagicContext& ctx, const BMagicProgram& program, Vec3 origin, Vec3 target,
                 ::bof3::story::PsxPrimEmitter* emitter) noexcept;
[[nodiscard]] BMagicStepResult BMagicSharedStepTick(const BMagicProgram& program, BMagicContext& ctx);
[[nodiscard]] BMagicStepResult BMagicStepWhelpBreath(const BMagicProgram& program, BMagicContext& ctx);
[[nodiscard]] BMagicStepResult BMagicStepDragonTransform(const BMagicProgram& program, BMagicContext& ctx);
[[nodiscard]] BMagicStepResult BMagicStepBossSignature(const BMagicProgram& program, BMagicContext& ctx);

void RegisterAllBMagicPrograms(ProgramRegistry<BMagicProgram>& registry);

} // namespace bof3::story::spells
