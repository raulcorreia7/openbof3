// [bof3:bmagic.choreography] 1:1 battle magic choreography descriptors and multi-beat
// step dispatch for all 124 overlays (magic001..magic226).
// Source: bof3-decomp src/overlays/bmagic/magic*/ and src/overlays/bmagic/shared/
#include <bof3/systems/core/dispatch_table.hpp>

#include "spells_internal.hpp"

#include <algorithm>
#include <array>
#include <span>

namespace bof3::story::spells {
namespace {

using detail::EmitPatternForTick;

// Beat handlers run through the offset dispatch table below; each delegates to the
// pattern emitter for the active choreography beat.
void StepBeatWindup(const SpellProgram& program, SpellState& ctx, SpellStepResult& result) {
    EmitPatternForTick(program, ctx, result);
}

void StepBeatRelease(const SpellProgram& program, SpellState& ctx, SpellStepResult& result) {
    EmitPatternForTick(program, ctx, result);
}

void StepBeatImpact(const SpellProgram& program, SpellState& ctx, SpellStepResult& result) {
    EmitPatternForTick(program, ctx, result);
}

void StepBeatAftermath(const SpellProgram& program, SpellState& ctx, SpellStepResult& result) {
    EmitPatternForTick(program, ctx, result);
}

void StepBeatFade(const SpellProgram& program, SpellState& ctx, SpellStepResult& result) {
    EmitPatternForTick(program, ctx, result);
}

void StepBeatSettle(const SpellProgram& program, SpellState& ctx, SpellStepResult& result) {
    EmitPatternForTick(program, ctx, result);
}

constexpr std::array<SpellStepFn, kSpellMaxBeats> kBeatSequence{{
    StepBeatWindup,
    StepBeatImpact,
    StepBeatImpact,
    StepBeatAftermath,
    StepBeatFade,
    StepBeatSettle,
    StepBeatImpact,
    StepBeatFade,
    StepBeatSettle,
    StepBeatRelease,
}};

// Mirrors decomp list-dispatch tables whose base pointer was offset by a byte index
// (for example magic143 Thunder Clap and its 11 offset-dispatch siblings). The leading
// null slots preserve the retail base offset so DispatchByteFrom validates the full
// table extent instead of a decayed one-entry pointer.
constexpr std::array<SpellStepFn, kSpellMaxBeats> ShiftBeatHandlers(u8 offset) noexcept {
    std::array<SpellStepFn, kSpellMaxBeats> table{};
    for (usize i = 0u; i < kSpellMaxBeats; ++i) {
        const usize dst = static_cast<usize>(offset) + i;
        if (dst < kSpellMaxBeats) {
            table[dst] = kBeatSequence[i];
        }
    }
    return table;
}

constexpr u16 kDefaultTotalTicks = 30u;
constexpr u16 kDefaultImpactTick = 15u;
constexpr u8 kDefaultTintR = 255u;
constexpr u8 kDefaultTintG = 128u;
constexpr u8 kDefaultTintB = 64u;

struct ChoreoSpec {
    u16 magic_id = 0u;
    SpellCategory category = SpellCategory::Elemental;
    SpellPattern pattern = SpellPattern::RingBurst;
    PsxAbrMode abr = PsxAbrMode::Additive;
    u16 total_ticks = kDefaultTotalTicks;
    u16 impact_tick = kDefaultImpactTick;
    u8 tint_r = kDefaultTintR;
    u8 tint_g = kDefaultTintG;
    u8 tint_b = kDefaultTintB;
    SpellFlag flags = SpellFlag::None;
    u8 step_table_offset = 0u;
    u8 hit_wave_count = 1u;
    std::array<u16, kSpellMaxHitWaves> hit_ticks{};
    u8 camera_swing_ticks = 0u;
    u8 camera_settle_ticks = 0u;
    SpellStepResult (*on_tick)(const SpellProgram&, SpellState&) = StepDefaultSpell;
};

[[nodiscard]] constexpr u16 ClampTick(u16 value, u16 total) noexcept {
    if (value == 0u) return 1u;
    return value > total ? total : value;
}

constexpr void AppendBeat(SpellChoreography& choreo, u16 start, u16 end, SpellBeatKind kind) noexcept {
    if (start >= end || choreo.beat_count >= kSpellMaxBeats) return;
    const u8 index = choreo.beat_count++;
    choreo.beats[index] = SpellBeat{
        .start_tick = start,
        .end_tick = end,
        .kind = kind,
        .pattern = choreo.pattern,
        .dispatch_offset = choreo.step_table_offset,
    };
}

[[nodiscard]] constexpr SpellChoreography MakeChoreo(const ChoreoSpec& spec) noexcept {
    SpellChoreography choreo{};
    choreo.magic_id = spec.magic_id;
    choreo.total_ticks = spec.total_ticks == 0u ? 1u : spec.total_ticks;
    choreo.impact_tick = ClampTick(spec.impact_tick, choreo.total_ticks);
    choreo.step_table_offset = spec.step_table_offset;
    choreo.step_handlers = ShiftBeatHandlers(spec.step_table_offset);
    choreo.pattern = spec.pattern;
    choreo.category = spec.category;
    choreo.abr = spec.abr;
    choreo.flags = spec.flags;
    if (spec.step_table_offset != 0u) choreo.flags = choreo.flags | SpellFlag::OffsetDispatch;
    if (IsFootGroundedRingPattern(spec.pattern)) choreo.flags = choreo.flags | SpellFlag::FootGroundedRing;
    choreo.tint_r = spec.tint_r;
    choreo.tint_g = spec.tint_g;
    choreo.tint_b = spec.tint_b;
    choreo.camera_swing_ticks = spec.camera_swing_ticks;
    choreo.camera_settle_ticks = spec.camera_settle_ticks;
    choreo.on_tick = spec.on_tick;

    const u8 wave_count = std::clamp<u8>(spec.hit_wave_count, u8{1u}, static_cast<u8>(kSpellMaxHitWaves));
    choreo.hit_wave_count = wave_count;
    for (u8 i = 0u; i < wave_count; ++i) {
        const u16 raw = spec.hit_ticks[i] == 0u ? choreo.impact_tick : spec.hit_ticks[i];
        choreo.hit_ticks[i] = ClampTick(raw, choreo.total_ticks);
    }
    if (choreo.hit_ticks[0] == 0u) choreo.hit_ticks[0] = choreo.impact_tick;

    const u16 total = choreo.total_ticks;
    const u16 impact = choreo.impact_tick;
    if (wave_count > 1u) {
        AppendBeat(choreo, 0u, choreo.hit_ticks[0], SpellBeatKind::Windup);
        for (u8 i = 0u; i < wave_count; ++i) {
            const u16 start = choreo.hit_ticks[i];
            const u16 wave_end = i + 1u < wave_count ? choreo.hit_ticks[i + 1u] : static_cast<u16>(total - total / 4u);
            const u16 end = wave_end > start ? wave_end : static_cast<u16>(std::min<u16>(total, start + 1u));
            AppendBeat(choreo, start, end, SpellBeatKind::Impact);
        }
        if (choreo.beat_count > 0u) {
            const u16 tail_tick = choreo.beats[choreo.beat_count - 1u].end_tick;
            AppendBeat(choreo, tail_tick, total, SpellBeatKind::Fade);
        }
    } else {
        AppendBeat(choreo, 0u, impact, SpellBeatKind::Windup);
        const u16 split_tick = std::min<u16>(total, static_cast<u16>(std::max<u16>(impact + 1u, total - total / 4u)));
        AppendBeat(choreo, impact, split_tick, SpellBeatKind::Impact);
        AppendBeat(choreo, split_tick, total, SpellBeatKind::Fade);
    }
    if (choreo.beat_count == 0u) {
        AppendBeat(choreo, 0u, total, SpellBeatKind::Release);
    }
    return choreo;
}

constexpr SpellCategory kElem = SpellCategory::Elemental;
constexpr SpellCategory kBreathCat = SpellCategory::Breath;
constexpr SpellCategory kDragonCat = SpellCategory::DragonTransform;
constexpr SpellCategory kSummon = SpellCategory::Summon;
constexpr SpellCategory kHealing = SpellCategory::Healing;
constexpr SpellCategory kBuff = SpellCategory::BuffDebuff;
constexpr SpellCategory kBossCat = SpellCategory::BossSignature;

constexpr SpellPattern kRing = SpellPattern::RingBurst;
constexpr SpellPattern kBolt = SpellPattern::BoltBeam;
constexpr SpellPattern kFlameCol = SpellPattern::FlameColumn;
constexpr SpellPattern kSparkle = SpellPattern::SparkleRise;
constexpr SpellPattern kOrbit = SpellPattern::BuffOrbit;
constexpr SpellPattern kDarkRing = SpellPattern::DarkRingDisc;
constexpr SpellPattern kStarFan = SpellPattern::StarFan;
constexpr SpellPattern kTrail = SpellPattern::TrailArc;
constexpr SpellPattern kAura = SpellPattern::TexturedAura;
constexpr SpellPattern kDragonShift = SpellPattern::DragonShift;
constexpr SpellPattern kScreen = SpellPattern::ScreenWave;

constexpr PsxAbrMode kAdd = PsxAbrMode::Additive;
constexpr PsxAbrMode kHalf = PsxAbrMode::HalfAlpha;
constexpr PsxAbrMode kSub = PsxAbrMode::Subtractive;
constexpr PsxAbrMode kQuarter = PsxAbrMode::QuarterAdditive;

constexpr SpellFlag kNone = SpellFlag::None;
constexpr SpellFlag kPF = SpellFlag::PaletteFade;
constexpr SpellFlag kCS = SpellFlag::CameraShake;
constexpr SpellFlag kDA = SpellFlag::DragonArchive;
constexpr SpellFlag kSF = SpellFlag::SplitUiAdditiveFlash;
constexpr SpellFlag kGF = SpellFlag::FootGroundedRing;
constexpr SpellFlag kMH = SpellFlag::MultiHit;
constexpr SpellFlag kOF = SpellFlag::OffsetDispatch;

constexpr auto kDefaultTick = StepDefaultSpell;
constexpr auto kWhelpTick = StepWhelpBreath;
constexpr auto kDragonTick = StepDragonTransform;
constexpr auto kBossTick = StepBossSignature;

#define SPELL_ROW(id, cat, pat, abr, total, impact, tr, tg, tb, flags, off, waves, h0, h1, h2, h3, swing, settle,      \
                  tick)                                                                                                \
    MakeChoreo({static_cast<u16>(id),                                                                                  \
                cat,                                                                                                   \
                pat,                                                                                                   \
                abr,                                                                                                   \
                static_cast<u16>(total),                                                                               \
                static_cast<u16>(impact),                                                                              \
                static_cast<u8>(tr),                                                                                   \
                static_cast<u8>(tg),                                                                                   \
                static_cast<u8>(tb),                                                                                   \
                flags,                                                                                                 \
                static_cast<u8>(off),                                                                                  \
                static_cast<u8>(waves),                                                                                \
                {static_cast<u16>(h0), static_cast<u16>(h1), static_cast<u16>(h2), static_cast<u16>(h3)},              \
                static_cast<u8>(swing),                                                                                \
                static_cast<u8>(settle),                                                                               \
                tick})

constexpr std::array<SpellChoreography, kSpellCount> kSpellChoreographies{{
    SPELL_ROW(1, kElem, kRing, kAdd, 30, 15, 255, 80, 32, kPF | kGF | kOF, 1, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(2, kElem, kRing, kAdd, 30, 15, 80, 224, 255, kGF, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(3, kElem, kBolt, kAdd, 30, 12, 255, 255, 160, kPF | kMH, 0, 4, 12u, 16u, 20u, 24u, 0, 0, kDefaultTick),
    SPELL_ROW(4, kElem, kScreen, kAdd, 24, 12, 160, 224, 255, kPF | kSF, 0, 1, 12u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(6, kHealing, kSparkle, kHalf, 30, 15, 80, 255, 160, kPF, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(8, kHealing, kScreen, kHalf, 36, 18, 80, 255, 224, kPF | kSF | kMH, 0, 3, 18u, 24u, 30u, 0u, 0, 0,
              kDefaultTick),
    SPELL_ROW(9, kBuff, kAura, kSub, 30, 15, 160, 255, 80, kNone, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(10, kHealing, kAura, kHalf, 24, 12, 160, 255, 255, kPF, 0, 1, 12u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(12, kBuff, kAura, kAdd, 30, 15, 255, 224, 80, kPF, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(13, kElem, kRing, kAdd, 24, 12, 255, 160, 32, kGF, 0, 1, 12u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(15, kHealing, kRing, kAdd, 36, 18, 255, 255, 224, kPF | kGF, 0, 1, 18u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(17, kElem, kRing, kSub, 36, 18, 160, 32, 255, kPF | kGF, 0, 1, 18u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(20, kBreathCat, kFlameCol, kAdd, 48, 24, 255, 160, 32, kPF, 0, 1, 24u, 0u, 0u, 0u, 0, 0, kWhelpTick),
    SPELL_ROW(21, kBuff, kScreen, kQuarter, 30, 15, 160, 224, 255, kPF | kSF | kOF, 1, 1, 15u, 0u, 0u, 0u, 0, 0,
              kDefaultTick),
    SPELL_ROW(38, kElem, kAura, kAdd, 24, 12, 255, 160, 80, kNone, 0, 1, 12u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(39, kElem, kRing, kAdd, 30, 15, 255, 80, 32, kPF | kGF, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(40, kElem, kStarFan, kAdd, 30, 15, 255, 255, 160, kNone, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(41, kElem, kRing, kAdd, 30, 15, 80, 224, 255, kPF | kGF, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(42, kElem, kStarFan, kAdd, 30, 15, 160, 224, 255, kNone, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(43, kElem, kBolt, kAdd, 30, 15, 255, 224, 80, kPF, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(44, kElem, kTrail, kAdd, 30, 15, 255, 160, 80, kNone, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(45, kElem, kAura, kHalf, 24, 12, 160, 160, 255, kNone, 0, 1, 12u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(46, kElem, kRing, kAdd, 30, 15, 255, 80, 80, kGF, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(48, kElem, kBolt, kAdd, 30, 15, 160, 224, 255, kNone, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(50, kElem, kRing, kAdd, 30, 15, 255, 160, 32, kGF, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(52, kElem, kAura, kAdd, 24, 12, 224, 160, 80, kNone, 0, 1, 12u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(53, kBossCat, kDarkRing, kAdd, 52, 26, 255, 80, 32, kPF | kCS | kGF, 0, 1, 26u, 0u, 0u, 0u, 4, 0,
              kBossTick),
    SPELL_ROW(54, kElem, kAura, kHalf, 24, 12, 80, 160, 255, kNone, 0, 1, 12u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(55, kElem, kDarkRing, kAdd, 36, 18, 255, 160, 80, kGF, 0, 1, 18u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(56, kElem, kAura, kAdd, 24, 12, 224, 224, 160, kNone, 0, 1, 12u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(57, kElem, kAura, kSub, 24, 12, 160, 32, 224, kNone, 0, 1, 12u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(58, kElem, kBolt, kAdd, 30, 15, 255, 224, 160, kOF, 1, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(59, kElem, kAura, kAdd, 30, 15, 255, 80, 160, kNone, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(60, kBreathCat, kFlameCol, kAdd, 48, 24, 80, 224, 255, kPF, 0, 1, 24u, 0u, 0u, 0u, 0, 0, kWhelpTick),
    SPELL_ROW(62, kBuff, kOrbit, kAdd, 36, 18, 255, 224, 80, kPF, 0, 1, 18u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(63, kBuff, kOrbit, kAdd, 36, 18, 80, 224, 255, kNone, 0, 1, 18u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(64, kElem, kBolt, kAdd, 30, 15, 255, 255, 80, kNone, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(65, kBuff, kAura, kHalf, 24, 12, 160, 255, 160, kNone, 0, 1, 12u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(66, kElem, kAura, kAdd, 30, 15, 255, 160, 80, kNone, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(67, kElem, kBolt, kAdd, 30, 15, 224, 160, 255, kNone, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(68, kBreathCat, kAura, kAdd, 48, 24, 160, 255, 80, kNone, 0, 1, 24u, 0u, 0u, 0u, 0, 0, kWhelpTick),
    SPELL_ROW(69, kElem, kBolt, kAdd, 36, 18, 255, 224, 255, kPF, 0, 1, 18u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(70, kHealing, kSparkle, kHalf, 30, 15, 80, 255, 160, kPF, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(71, kHealing, kSparkle, kHalf, 30, 15, 80, 255, 224, kPF, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(72, kHealing, kSparkle, kHalf, 36, 18, 160, 255, 255, kPF, 0, 1, 18u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(73, kHealing, kSparkle, kHalf, 36, 18, 224, 255, 224, kPF, 0, 1, 18u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(74, kHealing, kSparkle, kAdd, 36, 18, 255, 255, 160, kPF, 0, 1, 18u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(75, kElem, kRing, kAdd, 30, 15, 255, 160, 32, kPF | kGF, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(76, kElem, kDarkRing, kAdd, 36, 18, 255, 80, 80, kPF | kGF, 0, 1, 18u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(78, kBuff, kScreen, kSub, 30, 15, 160, 80, 224, kOF, 2, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(79, kElem, kRing, kAdd, 30, 15, 80, 160, 255, kGF, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(80, kElem, kAura, kAdd, 30, 15, 255, 224, 80, kNone, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(81, kElem, kAura, kAdd, 30, 15, 160, 224, 255, kNone, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(82, kBuff, kOrbit, kAdd, 36, 18, 255, 160, 80, kPF, 0, 1, 18u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(83, kBuff, kOrbit, kAdd, 36, 18, 255, 80, 160, kPF, 0, 1, 18u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(86, kElem, kRing, kAdd, 36, 18, 255, 224, 80, kPF | kGF, 0, 1, 18u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(87, kElem, kAura, kAdd, 30, 15, 80, 224, 255, kNone, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(88, kBuff, kScreen, kSub, 30, 15, 160, 32, 255, kPF, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(91, kElem, kDarkRing, kAdd, 36, 18, 255, 160, 32, kGF, 0, 1, 18u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(92, kElem, kFlameCol, kAdd, 36, 18, 255, 80, 32, kPF, 0, 1, 18u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(93, kElem, kRing, kAdd, 36, 18, 255, 160, 80, kPF | kGF | kOF, 6, 1, 18u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(94, kElem, kRing, kAdd, 30, 15, 80, 224, 255, kPF | kGF, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(95, kElem, kRing, kAdd, 36, 18, 80, 160, 255, kPF | kGF, 0, 1, 18u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(96, kElem, kAura, kAdd, 36, 18, 160, 224, 255, kNone, 0, 1, 18u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(97, kElem, kBolt, kAdd, 21, 5, 255, 255, 160, kPF | kOF, 1, 1, 5u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(98, kElem, kBolt, kAdd, 21, 5, 255, 255, 224, kPF | kOF, 1, 1, 5u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(99, kBuff, kOrbit, kAdd, 36, 18, 224, 224, 255, kPF, 0, 1, 18u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(100, kElem, kBolt, kAdd, 30, 15, 255, 224, 80, kNone, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(101, kElem, kRing, kAdd, 30, 15, 255, 160, 80, kGF, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(102, kElem, kAura, kAdd, 30, 15, 80, 255, 160, kNone, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(103, kElem, kBolt, kAdd, 30, 15, 160, 224, 255, kNone, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(104, kElem, kRing, kAdd, 30, 15, 255, 80, 160, kGF, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(105, kSummon, kSparkle, kAdd, 36, 18, 255, 224, 224, kNone, 0, 1, 18u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(106, kBuff, kOrbit, kQuarter, 36, 18, 160, 224, 255, kNone, 0, 1, 18u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(107, kElem, kRing, kAdd, 36, 18, 255, 160, 32, kGF, 0, 1, 18u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(108, kElem, kBolt, kAdd, 30, 15, 224, 255, 224, kNone, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(109, kElem, kScreen, kSub, 36, 18, 160, 32, 255, kNone, 0, 1, 18u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(110, kBossCat, kDarkRing, kSub, 52, 26, 160, 32, 255, kSF | kGF, 0, 1, 26u, 0u, 0u, 0u, 0, 0, kBossTick),
    SPELL_ROW(111, kSummon, kScreen, kAdd, 36, 18, 255, 224, 160, kNone, 0, 1, 18u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(113, kElem, kBolt, kAdd, 30, 15, 255, 255, 80, kNone, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(114, kElem, kBolt, kAdd, 36, 18, 80, 224, 255, kOF, 3, 1, 18u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(115, kBuff, kScreen, kHalf, 30, 15, 160, 255, 160, kPF, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(116, kElem, kBolt, kAdd, 30, 15, 255, 80, 32, kNone, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(117, kBuff, kScreen, kSub, 30, 15, 160, 80, 224, kPF, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(118, kElem, kRing, kAdd, 36, 18, 255, 160, 80, kGF, 0, 1, 18u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(120, kSummon, kAura, kAdd, 36, 18, 255, 224, 255, kNone, 0, 1, 18u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(121, kElem, kBolt, kAdd, 30, 15, 224, 224, 255, kNone, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(122, kElem, kBolt, kAdd, 30, 15, 255, 160, 224, kNone, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(123, kElem, kRing, kAdd, 30, 15, 255, 80, 80, kGF, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(124, kElem, kRing, kAdd, 30, 15, 80, 160, 255, kGF, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(125, kElem, kRing, kAdd, 30, 15, 160, 255, 80, kGF | kOF, 4, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(126, kSummon, kAura, kAdd, 36, 18, 255, 255, 224, kNone, 0, 1, 18u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(129, kElem, kRing, kAdd, 30, 15, 255, 224, 32, kGF | kOF, 5, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(130, kElem, kRing, kAdd, 30, 15, 80, 224, 255, kGF, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(131, kDragonCat, kDragonShift, kAdd, 56, 28, 255, 224, 160, kPF | kDA, 0, 1, 28u, 0u, 0u, 0u, 0, 0,
              kDragonTick),
    SPELL_ROW(132, kBreathCat, kAura, kAdd, 48, 24, 255, 160, 80, kPF, 0, 1, 24u, 0u, 0u, 0u, 0, 0, kWhelpTick),
    SPELL_ROW(137, kElem, kBolt, kAdd, 30, 15, 255, 160, 224, kNone, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(138, kElem, kAura, kHalf, 24, 12, 160, 160, 224, kNone, 0, 1, 12u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(143, kElem, kBolt, kAdd, 44, 4, 255, 255, 160, kPF | kOF, 1, 1, 4u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(144, kElem, kFlameCol, kAdd, 36, 18, 255, 80, 32, kPF, 0, 1, 18u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(145, kBuff, kAura, kHalf, 30, 15, 160, 255, 224, kNone, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(146, kBuff, kAura, kQuarter, 30, 15, 224, 160, 255, kNone, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(150, kBossCat, kBolt, kAdd, 52, 26, 255, 224, 255, kNone, 0, 1, 26u, 0u, 0u, 0u, 0, 0, kBossTick),
    SPELL_ROW(151, kDragonCat, kDragonShift, kAdd, 56, 28, 224, 255, 255, kPF | kDA, 0, 1, 28u, 0u, 0u, 0u, 0, 0,
              kDragonTick),
    SPELL_ROW(154, kElem, kAura, kAdd, 24, 12, 224, 80, 160, kOF, 2, 1, 12u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(158, kSummon, kStarFan, kAdd, 36, 18, 255, 255, 224, kNone, 0, 1, 18u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(159, kElem, kAura, kAdd, 30, 15, 160, 224, 255, kNone, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(161, kElem, kBolt, kAdd, 30, 15, 255, 160, 80, kSF, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(162, kHealing, kSparkle, kHalf, 36, 18, 80, 255, 224, kPF, 0, 1, 18u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(166, kSummon, kStarFan, kAdd, 36, 18, 224, 255, 255, kNone, 0, 1, 18u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(167, kElem, kRing, kAdd, 30, 15, 255, 80, 160, kPF | kGF, 0, 1, 15u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(168, kHealing, kSparkle, kAdd, 36, 18, 224, 255, 160, kPF, 0, 1, 18u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(169, kElem, kDarkRing, kAdd, 36, 18, 255, 80, 32, kPF | kGF, 0, 1, 18u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(172, kElem, kBolt, kAdd, 36, 18, 255, 255, 224, kNone, 0, 1, 18u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(173, kElem, kTrail, kAdd, 36, 18, 255, 160, 32, kNone, 0, 1, 18u, 0u, 0u, 0u, 0, 0, kDefaultTick),
    SPELL_ROW(213, kBossCat, kScreen, kSub, 52, 26, 160, 32, 255, kPF, 0, 1, 26u, 0u, 0u, 0u, 0, 0, kBossTick),
    SPELL_ROW(216, kBossCat, kAura, kAdd, 52, 26, 255, 80, 224, kNone, 0, 1, 26u, 0u, 0u, 0u, 0, 0, kBossTick),
    SPELL_ROW(218, kBossCat, kAura, kAdd, 52, 26, 255, 160, 80, kNone, 0, 1, 26u, 0u, 0u, 0u, 0, 0, kBossTick),
    SPELL_ROW(219, kBossCat, kRing, kAdd, 52, 26, 255, 224, 160, kGF, 0, 1, 26u, 0u, 0u, 0u, 0, 0, kBossTick),
    SPELL_ROW(220, kBossCat, kDarkRing, kSub, 52, 26, 160, 32, 255, kGF, 0, 1, 26u, 0u, 0u, 0u, 0, 0, kBossTick),
    SPELL_ROW(222, kBossCat, kDarkRing, kAdd, 52, 26, 255, 80, 32, kPF | kCS | kGF, 0, 1, 26u, 0u, 0u, 0u, 8, 22,
              kBossTick),
    SPELL_ROW(223, kBossCat, kAura, kAdd, 52, 26, 224, 160, 255, kNone, 0, 1, 26u, 0u, 0u, 0u, 0, 0, kBossTick),
    SPELL_ROW(225, kBossCat, kScreen, kAdd, 52, 26, 255, 224, 224, kNone, 0, 1, 26u, 0u, 0u, 0u, 0, 0, kBossTick),
    SPELL_ROW(226, kBossCat, kDarkRing, kAdd, 52, 26, 255, 255, 224, kPF | kCS | kGF, 0, 1, 26u, 0u, 0u, 0u, 8, 60,
              kBossTick),
}};

#undef SPELL_ROW

} // namespace

std::span<const SpellChoreography> AllSpellChoreographies() noexcept {
    return kSpellChoreographies;
}

const SpellChoreography* FindSpellChoreography(u16 magic_id) noexcept {
    for (const SpellChoreography& choreo : kSpellChoreographies) {
        if (choreo.magic_id == magic_id) return &choreo;
    }
    return nullptr;
}

bool IsSplitUiAdditiveFlash(u16 magic_id) noexcept {
    const SpellChoreography* choreo = FindSpellChoreography(magic_id);
    return choreo != nullptr && HasSpellFlag(choreo->flags, SpellFlag::SplitUiAdditiveFlash);
}

} // namespace bof3::story::spells
