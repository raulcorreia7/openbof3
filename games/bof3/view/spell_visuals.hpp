#pragma once

// Retail ability indices and presentation recipes shared by both scene producers.
#include <engine/core/scalars.hpp>

#include <algorithm>
#include <array>
#include <initializer_list>
#include <sdk/game_api.hpp>

namespace bof3::visuals {
using ::core::f32;
using ::core::u32;
using ::core::u8;
using ::core::usize;

enum class AuraAction : u8 { None, Strike, Cast, Heal, Guard, Focus, Breath, Transform, Restore, Beam, Kyrie, Recoil };

inline constexpr usize kRetailAbilityCount = 228u;
inline constexpr u8 kReservedSpellMotif = 0xFFu;
inline constexpr u32 kSpellSampleTicks = 8u;

struct SpellVisualRecipe {
    u8 motif_id = kReservedSpellMotif;
    sdk::ColorRGBA color{0.75f, 0.55f, 1.0f, 1.0f};
    f32 radius_vh = 0.0f;
    f32 intensity = 0.0f;
    u8 level = 2u;
    bool casts_shadow = false;
    bool has_trajectory = false;
    AuraAction action = AuraAction::Cast;
    u32 active_ticks = 0u;

    [[nodiscard]] constexpr bool EmitsLight() const noexcept { return radius_vh > 0.0f && intensity > 0.0f; }
};

[[nodiscard]] consteval std::array<SpellVisualRecipe, kRetailAbilityCount> BuildSpellVisualRecipes() noexcept {
    std::array<SpellVisualRecipe, kRetailAbilityCount> table{};
    std::array<bool, kRetailAbilityCount> assigned{};
    const auto set_one = [&](usize id, SpellVisualRecipe r) {
        if (id < kRetailAbilityCount) {
            table[id] = r;
            assigned[id] = true;
        }
    };
    const auto set_list = [&](std::initializer_list<usize> ids, SpellVisualRecipe r) {
        for (usize id : ids) set_one(id, r);
    };
    const auto set_range = [&](usize lo, usize hi, SpellVisualRecipe r) {
        for (usize id = lo; id <= hi; ++id) set_one(id, r);
    };

    constexpr SpellVisualRecipe kReserved{};
    constexpr SpellVisualRecipe kHeavySlam{2u,    {0.92f, 0.72f, 0.38f, 1.0f}, 0.22f, 0.65f, 2u, true,
                                           false, AuraAction::Strike};
    constexpr SpellVisualRecipe kSlashArc{0u,   {1.00f, 0.86f, 0.58f, 1.0f}, 0.20f, 0.62f, 2u, false,
                                          true, AuraAction::Strike};
    constexpr SpellVisualRecipe kClawRend{1u,   {1.00f, 0.55f, 0.32f, 1.0f}, 0.22f, 0.72f, 2u, false,
                                          true, AuraAction::Strike};
    constexpr SpellVisualRecipe kParryFlash{
        3u, {0.92f, 0.96f, 1.00f, 1.0f}, 0.16f, 0.55f, 1u, false, false, AuraAction::Guard};
    constexpr SpellVisualRecipe kMindSpirit{4u, {0.78f, 0.52f, 1.00f, 1.0f}, 0.24f, 0.85f, 2u, true, true};
    constexpr SpellVisualRecipe kStatusSpiral{21u, {0.74f, 0.52f, 0.96f, 1.0f}, 0.18f, 0.45f, 1u, false, false};
    constexpr SpellVisualRecipe kVenomCloud{20u, {0.48f, 0.90f, 0.38f, 1.0f}, 0.20f, 0.42f, 1u, false, false};
    constexpr SpellVisualRecipe kDrainSiphon{23u, {0.82f, 0.54f, 1.00f, 1.0f}, 0.24f, 0.78f, 2u, true, true};
    constexpr SpellVisualRecipe kStanceFocus{
        19u, {0.55f, 0.88f, 1.00f, 1.0f}, 0.0f, 0.0f, 1u, false, false, AuraAction::Focus};
    constexpr SpellVisualRecipe kStatBuff{17u, {1.00f, 0.74f, 0.42f, 1.0f}, 0.20f, 0.52f, 1u, false, false};
    constexpr SpellVisualRecipe kWardBarrier{
        18u, {0.54f, 0.86f, 1.00f, 1.0f}, 0.22f, 0.60f, 2u, false, false, AuraAction::Guard};
    constexpr SpellVisualRecipe kHealBloom{
        15u, {0.56f, 1.00f, 0.76f, 1.0f}, 0.24f, 0.72f, 2u, false, false, AuraAction::Heal};
    constexpr SpellVisualRecipe kRevivePillar{
        16u, {1.00f, 0.96f, 0.78f, 1.0f}, 0.30f, 1.05f, 3u, true, false, AuraAction::Heal};
    constexpr SpellVisualRecipe kFireBurst{5u, {1.00f, 0.46f, 0.14f, 1.0f}, 0.28f, 1.05f, 2u, true, true};
    constexpr SpellVisualRecipe kInfernoPillar{6u, {1.00f, 0.52f, 0.16f, 1.0f}, 0.34f, 1.28f, 3u, true, false};
    constexpr SpellVisualRecipe kIceNova{7u, {0.42f, 0.84f, 1.00f, 1.0f}, 0.28f, 0.96f, 2u, true, false};
    constexpr SpellVisualRecipe kThunderStrike{8u, {1.00f, 0.92f, 0.42f, 1.0f}, 0.30f, 1.18f, 3u, true, true};
    constexpr SpellVisualRecipe kWindCyclone{9u, {0.66f, 0.96f, 0.72f, 1.0f}, 0.26f, 0.78f, 2u, true, true};
    constexpr SpellVisualRecipe kWarmWind{9u, {0.98f, 0.76f, 0.42f, 1.0f}, 0.28f, 0.88f, 2u, true, true};
    constexpr SpellVisualRecipe kEarthQuake{10u, {0.88f, 0.66f, 0.34f, 1.0f}, 0.30f, 0.92f, 2u, true, false};
    constexpr SpellVisualRecipe kTidalSurge{11u, {0.34f, 0.86f, 1.00f, 1.0f}, 0.28f, 0.90f, 2u, true, true};
    constexpr SpellVisualRecipe kHolyRadiance{12u, {1.00f, 0.94f, 0.78f, 1.0f}, 0.32f, 1.32f, 3u, true, true};
    constexpr SpellVisualRecipe kDarkVoid{13u, {0.68f, 0.42f, 0.98f, 1.0f}, 0.28f, 0.86f, 2u, true, false};
    constexpr SpellVisualRecipe kBreathFire{14u,  {1.00f, 0.48f, 0.16f, 1.0f}, 0.30f, 1.12f, 3u, true,
                                            true, AuraAction::Breath};
    constexpr SpellVisualRecipe kBreathIce{14u,  {0.42f, 0.84f, 1.00f, 1.0f}, 0.30f, 1.04f, 3u, true,
                                           true, AuraAction::Breath};
    constexpr SpellVisualRecipe kBreathThunder{14u,  {1.00f, 0.92f, 0.44f, 1.0f}, 0.30f, 1.14f, 3u, true,
                                               true, AuraAction::Breath};
    constexpr SpellVisualRecipe kBreathHoly{14u,  {1.00f, 0.95f, 0.80f, 1.0f}, 0.32f, 1.24f, 3u, true,
                                            true, AuraAction::Breath};
    constexpr SpellVisualRecipe kBreathDark{14u,  {0.68f, 0.44f, 0.98f, 1.0f}, 0.28f, 0.92f, 3u, true,
                                            true, AuraAction::Breath};
    constexpr SpellVisualRecipe kBreathEarth{14u,  {0.88f, 0.68f, 0.36f, 1.0f}, 0.28f, 0.96f, 3u, true,
                                             true, AuraAction::Breath};
    constexpr SpellVisualRecipe kBreathGeneric{14u,  {0.72f, 0.94f, 0.76f, 1.0f}, 0.28f, 0.96f, 2u, true,
                                               true, AuraAction::Breath};
    constexpr SpellVisualRecipe kEyeBeam{
        14u, {1.00f, 0.24f, 0.16f, 1.0f}, 0.30f, 1.26f, 3u, true, true, AuraAction::Beam};
    constexpr SpellVisualRecipe kSonicPulse{22u, {0.68f, 0.90f, 1.00f, 1.0f}, 0.22f, 0.54f, 2u, false, false};
    constexpr SpellVisualRecipe kTransformShift{24u,   {1.00f, 0.82f, 0.46f, 1.0f}, 0.32f, 1.18f, 3u, true,
                                                false, AuraAction::Transform};
    constexpr SpellVisualRecipe kMeteor{10u, {1.00f, 0.54f, 0.20f, 1.0f}, 0.36f, 1.34f, 3u, true, true};

    set_list({0u, 25u, 80u, 127u}, kReserved);
    set_range(111u, 113u, kReserved);
    set_range(145u, 148u, kReserved);
    set_range(213u, 214u, kReserved);

    set_list({1u, 13u, 14u, 20u, 21u, 116u, 128u, 154u, 160u, 161u, 165u, 170u}, kHeavySlam);
    set_list({2u, 3u, 11u, 12u, 15u, 16u, 45u, 57u, 119u, 140u, 141u, 164u}, kSlashArc);
    set_range(133u, 136u, kClawRend);
    set_one(26u, kParryFlash);
    set_list({6u, 7u, 17u, 22u, 37u, 138u, 172u}, kMindSpirit);
    set_list({8u, 10u, 27u, 30u, 31u, 44u, 52u, 69u, 139u, 152u, 158u, 159u, 173u, 225u}, kStatusSpiral);
    set_range(87u, 90u, kStatusSpiral);
    set_range(107u, 109u, kStatusSpiral);
    set_range(189u, 192u, kStatusSpiral);
    set_range(209u, 211u, kStatusSpiral);
    set_list({9u, 50u, 130u}, kVenomCloud);
    set_list({28u, 32u, 78u, 79u, 142u, 162u, 182u, 183u}, kDrainSiphon);
    set_list({23u, 24u, 36u, 39u, 40u, 42u, 60u, 61u, 65u, 68u, 163u, 166u, 216u}, kStanceFocus);
    set_list({18u, 19u, 34u, 35u, 41u, 62u, 84u, 85u, 167u, 186u, 187u}, kStatBuff);
    set_list({43u, 58u, 82u, 83u, 86u, 153u, 184u, 185u, 188u}, kWardBarrier);
    set_list({33u, 115u, 117u, 168u, 215u}, kHealBloom);
    set_range(70u, 75u, kHealBloom);
    set_range(174u, 179u, kHealBloom);
    set_list({76u, 77u, 169u, 180u, 181u}, kRevivePillar);
    set_list({5u, 55u, 91u, 92u, 114u, 118u, 155u, 193u, 194u, 222u}, kFireBurst);
    set_list({53u, 93u, 137u, 144u, 195u}, kInfernoPillar);
    set_list({49u, 67u, 94u, 95u, 96u, 196u, 197u, 198u}, kIceNova);
    set_list({4u, 97u, 98u, 99u, 143u, 199u, 200u, 201u}, kThunderStrike);
    set_list({29u, 59u, 100u, 101u, 202u, 203u, 223u, 224u}, kWindCyclone);
    set_list({103u, 104u, 205u, 206u}, kWarmWind);
    set_list({102u, 204u}, kEarthQuake);
    set_list({66u, 149u}, kTidalSurge);
    set_list({105u, 156u, 157u, 207u}, kHolyRadiance);
    set_list({56u, 63u, 106u, 129u, 171u, 208u}, kDarkVoid);
    set_list({46u, 122u, 219u}, kBreathFire);
    set_list({47u, 123u}, kBreathIce);
    set_one(124u, kBreathThunder);
    set_one(125u, kBreathHoly);
    set_list({126u, 132u}, kBreathDark);
    set_list({220u, 221u}, kBreathEarth);
    set_list({48u, 51u, 81u, 120u, 121u, 131u, 218u}, kBreathGeneric);
    set_one(150u, kEyeBeam);
    set_list({38u, 54u}, kSonicPulse);
    set_list({64u, 151u, 217u}, kTransformShift);
    set_list({110u, 212u, 226u, 227u}, kMeteor);

    // Campaign spell_sandbox, encounter 36. Count 60 Hz ticks from the first matching cue to light-off,
    // or the last complete cue interval for unlit effects. Zero denotes an unobserved end or reserved slot.
    constexpr auto active_ticks = std::to_array<::core::u16>({
        0,   0,   74,  426, 136, 122, 188, 170, 74,  146, 66,  218, 150, 176, 92,  100, 138, 226, 164, 200, 236,
        118, 180, 72,  72,  0,   60,  354, 74,  134, 220, 220, 128, 182, 282, 282, 0,   0,   818, 104, 160, 226,
        64,  220, 66,  58,  296, 296, 290, 168, 128, 128, 246, 308, 182, 132, 186, 406, 0,   386, 0,   80,  312,
        580, 0,   0,   322, 458, 0,   82,  128, 182, 224, 120, 110, 162, 0,   0,   326, 404, 0,   480, 282, 300,
        282, 282, 224, 468, 220, 220, 220, 132, 60,  400, 130, 288, 142, 42,  42,  174, 80,  276, 226, 96,  336,
        258, 272, 450, 354, 294, 346, 0,   0,   0,   454, 192, 332, 130, 138, 146, 280, 188, 280, 196, 322, 292,
        318, 0,   0,   2,   186, 584, 424, 132, 148, 126, 140, 338, 146, 0,   0,   218, 74,  90,  60,  0,   0,
        0,   0,   66,  394, 0,   130, 178, 100, 122, 160, 176, 116, 66,  132, 74,  188, 104, 74,  74,  128, 276,
        188, 202, 74,  226, 86,  42,  128, 182, 224, 120, 110, 162, 0,   0,   326, 404, 282, 300, 282, 282, 224,
        468, 220, 220, 220, 132, 60,  400, 130, 288, 142, 42,  42,  174, 80,  276, 226, 96,  336, 258, 272, 450,
        354, 294, 346, 0,   0,   192, 0,   0,   114, 110, 376, 376, 212, 262, 262, 362, 234, 234,
    });
    static_assert(active_ticks.size() == kRetailAbilityCount);
    for (usize i = 0u; i < kRetailAbilityCount; ++i) {
        if (table[i].motif_id != kReservedSpellMotif)
            table[i].active_ticks = active_ticks[i] ? active_ticks[i] : kSpellSampleTicks;
        if (!assigned[i]) {
            // Trigger a compile error if any retail ability slot 0..227 is uncovered.
            table[kRetailAbilityCount] = kReserved;
        }
    }
    return table;
}

inline constexpr auto kSpellVisualRecipes = BuildSpellVisualRecipes();

// Endpoints are normalized viewport coordinates with positive camera-space depth.
[[nodiscard]] inline sdk::VfxCue MakeSpellCue(const SpellVisualRecipe& recipe, sdk::Float3 impact,
                                              sdk::Float3 caster) noexcept {
    constexpr u32 kVfxCueFlagNormalizedCoords = 1u << 3u;
    constexpr u32 kVfxCueFlagHasTrajectory = 1u << 2u;
    constexpr u32 kVfxCueKindCombat = 1u;
    const u32 cue_flags = (static_cast<u32>(recipe.level) & 0x03u) |
                          (recipe.has_trajectory ? kVfxCueFlagHasTrajectory : 0u) | kVfxCueFlagNormalizedCoords |
                          (recipe.EmitsLight() ? sdk::kVfxCueFlagHasLight : 0u);
    return sdk::VfxCue{
        .kind = kVfxCueKindCombat,
        .motif_id = recipe.motif_id,
        .x = impact.x,
        .y = impact.y,
        .z = impact.z,
        .target_x = recipe.has_trajectory ? caster.x : 0.0f,
        .target_y = recipe.has_trajectory ? caster.y : 0.0f,
        .target_z = caster.z,
        .intensity = std::clamp(recipe.intensity, 0.35f, 1.45f),
        .scale = 1.0f,
        .flags = cue_flags,
    };
}

// 11 dual-context elemental 5-stage OKLCH ramps (Rim, Deep, Body, Hot, Core).
struct OklchStage {
    f32 l = 0.0f;
    f32 c = 0.0f;
    f32 h_deg = 0.0f;
};

struct ElementOklchRamp {
    const char* name = "";
    std::array<OklchStage, 5u> stages{};
};

inline constexpr std::array<ElementOklchRamp, 11u> kElementOklchRamps{{
    {"fire",
     {{{0.24f, 0.06f, 40.0f},
       {0.42f, 0.14f, 44.0f},
       {0.62f, 0.19f, 52.0f},
       {0.80f, 0.16f, 68.0f},
       {0.92f, 0.09f, 80.0f}}}},
    {"ice",
     {{{0.24f, 0.05f, 206.0f},
       {0.46f, 0.11f, 210.0f},
       {0.68f, 0.12f, 214.0f},
       {0.84f, 0.09f, 218.0f},
       {0.93f, 0.04f, 220.0f}}}},
    {"lightning",
     {{{0.26f, 0.06f, 102.0f},
       {0.50f, 0.12f, 104.0f},
       {0.72f, 0.15f, 106.0f},
       {0.86f, 0.12f, 108.0f},
       {0.94f, 0.06f, 109.0f}}}},
    {"wind",
     {{{0.24f, 0.04f, 193.0f},
       {0.48f, 0.09f, 195.0f},
       {0.68f, 0.10f, 197.0f},
       {0.84f, 0.07f, 199.0f},
       {0.93f, 0.04f, 200.0f}}}},
    {"earth",
     {{{0.22f, 0.05f, 70.0f},
       {0.40f, 0.10f, 72.0f},
       {0.58f, 0.12f, 74.0f},
       {0.74f, 0.10f, 76.0f},
       {0.88f, 0.06f, 79.0f}}}},
    {"water",
     {{{0.22f, 0.06f, 240.0f},
       {0.42f, 0.12f, 244.0f},
       {0.62f, 0.14f, 248.0f},
       {0.78f, 0.11f, 252.0f},
       {0.91f, 0.06f, 256.0f}}}},
    {"holy",
     {{{0.28f, 0.05f, 88.0f},
       {0.54f, 0.10f, 89.0f},
       {0.76f, 0.12f, 90.0f},
       {0.88f, 0.09f, 92.0f},
       {0.95f, 0.04f, 93.0f}}}},
    {"shadow",
     {{{0.18f, 0.06f, 292.0f},
       {0.32f, 0.13f, 300.0f},
       {0.48f, 0.16f, 310.0f},
       {0.66f, 0.14f, 320.0f},
       {0.82f, 0.08f, 326.0f}}}},
    {"chrysm",
     {{{0.22f, 0.06f, 322.0f},
       {0.42f, 0.14f, 324.0f},
       {0.62f, 0.16f, 326.0f},
       {0.78f, 0.13f, 328.0f},
       {0.90f, 0.07f, 330.0f}}}},
    {"physical",
     {{{0.24f, 0.02f, 80.0f},
       {0.46f, 0.03f, 80.0f},
       {0.68f, 0.03f, 80.0f},
       {0.84f, 0.03f, 80.0f},
       {0.94f, 0.02f, 80.0f}}}},
    {"heal",
     {{{0.24f, 0.05f, 162.0f},
       {0.46f, 0.11f, 164.0f},
       {0.66f, 0.12f, 166.0f},
       {0.82f, 0.09f, 168.0f},
       {0.92f, 0.05f, 169.0f}}}},
}};

} // namespace bof3::visuals
