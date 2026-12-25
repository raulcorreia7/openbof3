// [bof3:bmagic.childhood] Source: BMAGIC (emi/bmagic/magic001..021 :: magic001..magic021, magic020_WhelpBreath)
#include "bmagic_act1.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace bof3::story::spells {
namespace {

constexpr f32 kPi = std::numbers::pi_v<f32>;
constexpr u16 kDefaultTpage = 0x0010u;
constexpr u16 kDefaultClut = 0x0100u;
constexpr u16 kWhelpClut = 0x0120u;
constexpr u16 kWhelpPuffSize = 24u;
constexpr i16 kRingBaseRadius = 14;
constexpr i16 kRingStepRadius = 3;
constexpr i16 kBoltHalfWidth = 6;
constexpr i16 kBoltTopY = 16;
constexpr i16 kHealQuadHalf = 18;
constexpr u8 kFullChannel = 255u;
constexpr u8 kMidChannel = 160u;
constexpr u8 kLowChannel = 64u;
constexpr u8 kDimChannel = 32u;

constexpr auto kAct1Spells = std::to_array<BMagicSpellDesc>({
    {kMagicIdFlare, "magic001_flare", 32u, 16u, AbrMode::Additive, true, false},
    {kMagicIdFrost, "magic002_frost", 30u, 15u, AbrMode::Additive, false, false},
    {kMagicIdJolt, "magic003_jolt", 28u, 12u, AbrMode::Additive, true, false},
    {kMagicIdElementStrike, "magic004_element_strike", 26u, 13u, AbrMode::Additive, false, false},
    {kMagicIdHeal, "magic006_heal", 28u, 14u, AbrMode::Average, true, false},
    {kMagicIdVitalize, "magic008_vitalize", 34u, 18u, AbrMode::Average, true, false},
    {kMagicIdChlorine, "magic009_chlorine", 30u, 15u, AbrMode::Subtractive, false, false},
    {kMagicIdPurify, "magic010_purify", 24u, 12u, AbrMode::Average, false, false},
    {kMagicIdBuff, "magic012_buff", 32u, 16u, AbrMode::Additive, true, false},
    {kMagicIdSnapWave, "magic013_snap_wave", 26u, 13u, AbrMode::Additive, false, false},
    {kMagicIdRevive, "magic015_revive", 36u, 20u, AbrMode::Additive, true, false},
    {kMagicIdEbonfire, "magic017_ebonfire", 34u, 17u, AbrMode::Subtractive, true, false},
    {kMagicIdWhelpBreath, "magic020_whelp_breath", 48u, 24u, AbrMode::Additive, true, true},
    {kMagicIdProtect, "magic021_protect", 28u, 14u, AbrMode::QuarterAdd, false, false},
});

void EmitWhelpBreathPrimitives(BMagicExecutionState& state, PsxPrimEmitter& emitter) {
    const WhelpBreath breath{};
    if (state.whelp_stream.step == 0u) {
        state.whelp_stream = breath.Grow(state.whelp_stream);
    }
    const i32 segments = std::max<i32>(1, static_cast<i32>(state.whelp_stream.segments));
    const i32 max_seg = static_cast<i32>(WhelpBreath::kDefaultGrowthTicks * WhelpBreath::kDefaultSegmentsPerTick);
    const f32 frac = std::clamp(static_cast<f32>(segments) / static_cast<f32>(max_seg), 0.1f, 1.0f);
    const auto tip_x = static_cast<i16>(state.origin_x + static_cast<i16>((state.target_x - state.origin_x) * frac));
    const auto tip_y = static_cast<i16>(state.origin_y + static_cast<i16>((state.target_y - state.origin_y) * frac));

    // Fire stream beam (POLY_G4 with additive ABR and 2x Gouraud).
    const PsxVertex2D v0{state.origin_x, static_cast<i16>(state.origin_y - 6), kFullChannel, kMidChannel, kDimChannel};
    const PsxVertex2D v1{state.origin_x, static_cast<i16>(state.origin_y + 6), kFullChannel, kMidChannel, kDimChannel};
    const PsxVertex2D v2{tip_x, static_cast<i16>(tip_y - 14), kFullChannel, kLowChannel, kDimChannel};
    const PsxVertex2D v3{tip_x, static_cast<i16>(tip_y + 14), kFullChannel, kLowChannel, kDimChannel};
    emitter.EmitPolyG4(v0, v1, v2, v3, AbrMode::Additive, true, true);

    // Impact fire puff sprite once stream reaches target.
    if (state.whelp_stream.task_signal == 1u) {
        emitter.EmitSprt(PsxVertex2D{tip_x, tip_y, kFullChannel, kMidChannel, kLowChannel}, kWhelpPuffSize,
                         kWhelpPuffSize, kWhelpClut, AbrMode::Additive, true);
    }
}

void EmitRingPrimitives(const BMagicExecutionState& state, AbrMode abr, u8 r, u8 g, u8 b, PsxPrimEmitter& emitter) {
    const auto radius = static_cast<i16>(kRingBaseRadius + static_cast<i16>(state.tick) * kRingStepRadius);
    constexpr i32 kWedges = 4;
    for (i32 i = 0; i < kWedges; ++i) {
        const f32 a0 = (static_cast<f32>(i) / static_cast<f32>(kWedges)) * 2.0f * kPi;
        const f32 a1 = (static_cast<f32>(i + 1) / static_cast<f32>(kWedges)) * 2.0f * kPi;
        const PsxVertex2D center{state.target_x, state.target_y, r, g, b};
        const PsxVertex2D p0{static_cast<i16>(state.target_x + static_cast<i16>(std::cos(a0) * radius)),
                             static_cast<i16>(state.target_y + static_cast<i16>(std::sin(a0) * radius)), r, g, b};
        const PsxVertex2D p1{static_cast<i16>(state.target_x + static_cast<i16>(std::cos(a1) * radius)),
                             static_cast<i16>(state.target_y + static_cast<i16>(std::sin(a1) * radius)), r, g, b};
        emitter.EmitPolyG3(center, p0, p1, abr, true, true);
    }
}

void EmitBoltPrimitives(const BMagicExecutionState& state, PsxPrimEmitter& emitter) {
    const PsxVertex2D v0{static_cast<i16>(state.target_x - kBoltHalfWidth), kBoltTopY, kFullChannel, kFullChannel,
                         kMidChannel};
    const PsxVertex2D v1{static_cast<i16>(state.target_x + kBoltHalfWidth), kBoltTopY, kFullChannel, kFullChannel,
                         kMidChannel};
    const PsxVertex2D v2{static_cast<i16>(state.target_x - kBoltHalfWidth), state.target_y, kMidChannel, kFullChannel,
                         kFullChannel};
    const PsxVertex2D v3{static_cast<i16>(state.target_x + kBoltHalfWidth), state.target_y, kMidChannel, kFullChannel,
                         kFullChannel};
    emitter.EmitPolyG4(v0, v1, v2, v3, AbrMode::Additive, true, true);
}

void EmitTexturedAuraPrimitives(const BMagicExecutionState& state, AbrMode abr, u8 r, u8 g, u8 b,
                                PsxPrimEmitter& emitter) {
    const PsxVertex2D v0{static_cast<i16>(state.target_x - kHealQuadHalf),
                         static_cast<i16>(state.target_y - kHealQuadHalf),
                         r,
                         g,
                         b,
                         0u,
                         0u};
    const PsxVertex2D v1{static_cast<i16>(state.target_x + kHealQuadHalf),
                         static_cast<i16>(state.target_y - kHealQuadHalf),
                         r,
                         g,
                         b,
                         31u,
                         0u};
    const PsxVertex2D v2{static_cast<i16>(state.target_x - kHealQuadHalf),
                         static_cast<i16>(state.target_y + kHealQuadHalf),
                         r,
                         g,
                         b,
                         0u,
                         31u};
    const PsxVertex2D v3{static_cast<i16>(state.target_x + kHealQuadHalf),
                         static_cast<i16>(state.target_y + kHealQuadHalf),
                         r,
                         g,
                         b,
                         31u,
                         31u};
    emitter.EmitPolyFt4(v0, v1, v2, v3, kDefaultTpage, kDefaultClut, abr, true, true);
}

[[nodiscard]] constexpr bool IsRingSpell(u16 magic_id) noexcept {
    return magic_id == kMagicIdFlare || magic_id == kMagicIdEbonfire || magic_id == kMagicIdSnapWave;
}

[[nodiscard]] constexpr bool IsHealSpell(u16 magic_id) noexcept {
    return magic_id == kMagicIdHeal || magic_id == kMagicIdVitalize || magic_id == kMagicIdPurify ||
           magic_id == kMagicIdRevive;
}

void EmitSpellPrimitives(BMagicExecutionState& state, const BMagicSpellDesc& desc, PsxPrimEmitter& emitter) {
    if (desc.is_whelp_breath) {
        EmitWhelpBreathPrimitives(state, emitter);
        return;
    }
    if (state.magic_id == kMagicIdJolt) {
        EmitBoltPrimitives(state, emitter);
        return;
    }
    if (IsRingSpell(state.magic_id)) {
        const u8 r = state.magic_id == kMagicIdEbonfire ? kMidChannel : kFullChannel;
        const u8 g = state.magic_id == kMagicIdFlare ? kLowChannel : kDimChannel;
        const u8 b = state.magic_id == kMagicIdEbonfire ? kFullChannel : kDimChannel;
        EmitRingPrimitives(state, desc.blend_mode, r, g, b, emitter);
        return;
    }
    const bool is_heal = IsHealSpell(state.magic_id);
    const u8 r = is_heal ? kLowChannel : kMidChannel;
    const u8 g = is_heal ? kFullChannel : kMidChannel;
    const u8 b = is_heal ? kMidChannel : kFullChannel;
    EmitTexturedAuraPrimitives(state, desc.blend_mode, r, g, b, emitter);
}

} // namespace

std::optional<BMagicSpellDesc> ChildhoodSpells::Find(u16 magic_id) noexcept {
    for (const BMagicSpellDesc& desc : kAct1Spells) {
        if (desc.magic_id == magic_id) return desc;
    }
    return std::nullopt;
}

std::span<const BMagicSpellDesc> ChildhoodSpells::AllSpells() noexcept {
    return kAct1Spells;
}

void ChildhoodSpells::Begin(BMagicExecutionState& state, u16 magic_id, i16 origin_x, i16 origin_y, i16 target_x,
                            i16 target_y) noexcept {
    state = BMagicExecutionState{};
    state.magic_id = magic_id;
    state.origin_x = origin_x;
    state.origin_y = origin_y;
    state.target_x = target_x;
    state.target_y = target_y;
    state.fade_count = BMagicRules::kPaletteFadeFrames;
}

bool ChildhoodSpells::StepTick(BMagicExecutionState& state, PsxPrimEmitter& emitter) {
    if (state.finished) return false;
    const std::optional<BMagicSpellDesc> desc_opt = Find(state.magic_id);
    const BMagicSpellDesc desc =
        desc_opt.value_or(BMagicSpellDesc{state.magic_id, "magic_generic", 24u, 12u, AbrMode::Additive, false, false});

    ++state.tick;
    if (desc.emits_palette_fade && state.fade_mode == 0u) {
        const BMagicPaletteFadeStep step =
            BMagicRules::StepPaletteFade(BMagicPaletteFadeDirection::Brighten, state.fade_count, state.fade_mode);
        emitter.EmitPaletteAllocFade(kDefaultClut, step.delta, BMagicRules::kPaletteFadeFrames);
    }

    EmitSpellPrimitives(state, desc, emitter);

    bool impact_now = false;
    if (!state.impact_fired && state.tick >= desc.impact_tick) {
        state.impact_fired = true;
        impact_now = true;
    }
    if (state.tick >= desc.total_ticks) {
        state.finished = true;
    }
    return impact_now;
}

} // namespace bof3::story::spells
