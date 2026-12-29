#include <engine/core/math/color.hpp>
#include <engine/core/toml/toml.hpp>

#include "weather_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace client {

namespace {

namespace cd = core::math::detail;

constexpr f64 kMaxLightGain = 4.0;
constexpr u32 kDecimalBase = 10u;
constexpr f32 kDrizzleIntensity = 0.45f;
constexpr u32 kChangingSkiesPeriodTicks = 1800u;
constexpr i32 kWeatherSettingClear = 0;
constexpr i32 kWeatherSettingRain = 1;
constexpr i32 kWeatherSettingStorm = 2;
constexpr i32 kWeatherSettingSnow = 3;
constexpr i32 kWeatherSettingBlizzardPreset = 4;
constexpr i32 kWeatherSettingDust = 5;
constexpr i32 kWeatherSettingFireflies = 6;
constexpr i32 kWeatherSettingEmbers = 7;
constexpr i32 kWeatherSettingSandstorm = 8;
constexpr i32 kWeatherSettingDrizzle = 9;
constexpr i32 kWeatherSettingBlizzard = 10;
constexpr i32 kWeatherSettingChangingSkies = 11;

constexpr std::array<WeatherPreset, 4u> kChangingSkiesCycle = {
    WeatherPreset::Clear,
    WeatherPreset::Rain,
    WeatherPreset::Leaves,
    WeatherPreset::Snow,
};

struct PresetAlias {
    StrView name;
    WeatherPreset preset;
};

struct KindAlias {
    StrView name;
    ParticleKind kind;
};

constexpr auto kPresetAliases = std::to_array<PresetAlias>({
    {"clear", WeatherPreset::Clear},         {"none", WeatherPreset::Clear},
    {"off", WeatherPreset::Clear},           {"rain", WeatherPreset::Rain},
    {"storm", WeatherPreset::Storm},         {"snow", WeatherPreset::Snow},
    {"blizzard", WeatherPreset::Blizzard},   {"dust", WeatherPreset::Dust},
    {"fireflies", WeatherPreset::Fireflies}, {"firefly", WeatherPreset::Fireflies},
    {"embers", WeatherPreset::Embers},       {"ember", WeatherPreset::Embers},
    {"ash", WeatherPreset::Embers},          {"sandstorm", WeatherPreset::Sandstorm},
    {"sand", WeatherPreset::Sandstorm},      {"crystal", WeatherPreset::Crystal},
    {"prism", WeatherPreset::Crystal},       {"sparkles", WeatherPreset::Crystal},
    {"leaves", WeatherPreset::Leaves},       {"petals", WeatherPreset::Leaves},
});

constexpr auto kKindAliases = std::to_array<KindAlias>({
    {"rain", ParticleKind::Rain},
    {"splash", ParticleKind::RainSplash},
    {"rain_splash", ParticleKind::RainSplash},
    {"snow", ParticleKind::Snow},
    {"firefly", ParticleKind::Firefly},
    {"fireflies", ParticleKind::Firefly},
    {"ember", ParticleKind::Ember},
    {"embers", ParticleKind::Ember},
    {"sand", ParticleKind::DesertSand},
    {"desert_sand", ParticleKind::DesertSand},
    {"crystal", ParticleKind::CrystalSparkle},
    {"crystal_sparkle", ParticleKind::CrystalSparkle},
    {"sparkle", ParticleKind::CrystalSparkle},
    {"leaf", ParticleKind::LeafPetal},
    {"petal", ParticleKind::LeafPetal},
    {"leaf_petal", ParticleKind::LeafPetal},
    {"flame_cinder", ParticleKind::FlameCinder},
    {"ice_shard", ParticleKind::IceShard},
    {"icicle", ParticleKind::IceShard},
    {"arcane_spark", ParticleKind::ArcaneSpark},
    {"holy_mote", ParticleKind::HolyMote},
    {"aura_mote", ParticleKind::AuraMote},
    {"shimmer_glint", ParticleKind::ShimmerGlint},
    {"light_beam", ParticleKind::LightBeam},
    {"beam", ParticleKind::LightBeam},
    {"ray", ParticleKind::LightBeam},
    {"star_glimmer", ParticleKind::StarGlimmer},
    {"glimmer", ParticleKind::StarGlimmer},
    {"twinkle", ParticleKind::StarGlimmer},
    {"slash_arc", ParticleKind::SlashArc},
    {"impact_ring", ParticleKind::ImpactRing},
    {"claw_rend", ParticleKind::ClawRend},
    {"lightning_bolt", ParticleKind::LightningBolt},
    {"venom_bubble", ParticleKind::VenomBubble},
    {"void_wisp", ParticleKind::VoidWisp},
    {"rock_debris", ParticleKind::RockDebris},
    {"water_droplet", ParticleKind::WaterDroplet},
    {"sacred_sigil", ParticleKind::SacredSigil},
    {"status_spiral", ParticleKind::StatusSpiral},
    {"sound_wave", ParticleKind::SoundWave},
    {"shield_hex", ParticleKind::ShieldHex},
    {"wind_wisp", ParticleKind::WindWisp},
    {"wisp", ParticleKind::WindWisp},
});

constexpr std::array<StrView, kWeatherPresetCount> kPresetNames = {
    "clear", "rain", "storm", "snow", "blizzard", "dust", "fireflies", "embers", "sandstorm", "crystal", "leaves",
};

constexpr std::array<StrView, kParticleKindCount> kKindNames = {
    "rain",       "rain_splash",  "snow",          "firefly",      "ember",         "desert_sand",    "crystal_sparkle",
    "leaf_petal", "flame_cinder", "ice_shard",     "arcane_spark", "holy_mote",     "aura_mote",      "shimmer_glint",
    "light_beam", "star_glimmer", "slash_arc",     "impact_ring",  "claw_rend",     "lightning_bolt", "venom_bubble",
    "void_wisp",  "rock_debris",  "water_droplet", "sacred_sigil", "status_spiral", "sound_wave",     "shield_hex",
    "wind_wisp",
};

void ParseConfigSection(const core::toml::Table& tbl, WeatherConfig& out) noexcept {
    if (const Opt<StrView> preset_str = tbl.GetString("preset"); preset_str.has_value()) {
        if (const Opt<WeatherPreset> parsed = FindWeatherPreset(*preset_str); parsed.has_value()) {
            out = MakeDefaultWeatherConfig(*parsed, out.intensity > 0.0f ? out.intensity : 1.0f);
        }
    }
    if (const Opt<f64> intensity = tbl.GetF64("intensity"); intensity.has_value()) {
        out.intensity = static_cast<f32>(std::clamp(*intensity, 0.0, static_cast<f64>(weather::kMaxIntensity)));
    }
    if (const Opt<f64> wx = tbl.GetF64("wind_x"); wx.has_value()) out.wind_x = static_cast<f32>(*wx);
    if (const Opt<f64> wy = tbl.GetF64("wind_y"); wy.has_value()) out.wind_y = static_cast<f32>(*wy);
    if (const Opt<core::i64> tint = tbl.GetI64("tint"); tint.has_value()) {
        out.tint_rgb = static_cast<u32>(*tint) & weather::kRgbMask;
    } else if (const Opt<core::i64> tint_rgb = tbl.GetI64("tint_rgb"); tint_rgb.has_value()) {
        out.tint_rgb = static_cast<u32>(*tint_rgb) & weather::kRgbMask;
    }
    if (const Opt<f64> lg = tbl.GetF64("light_gain"); lg.has_value()) {
        out.light_gain = static_cast<f32>(std::clamp(*lg, 0.0, kMaxLightGain));
    }
    const bool default_enabled = out.preset != WeatherPreset::Clear && out.intensity > 0.0f;
    out.enabled = tbl.GetBool("enabled").value_or(default_enabled);
}

[[nodiscard]] bool ParseAreaId(StrView sv, u32& out_id) noexcept {
    if (sv.empty()) return false;
    u32 area_id = 0u;
    for (const core::c8 ch : sv) {
        if (ch < '0' || ch > '9') return false;
        const u32 digit = static_cast<u32>(ch - '0');
        if (area_id > (std::numeric_limits<u32>::max() - digit) / kDecimalBase) return false;
        area_id = (area_id * kDecimalBase) + digit;
    }
    out_id = area_id;
    return true;
}

} // namespace

Vec3 LinearRgbToLms(Vec3 linear_rgb) noexcept {
    return Vec3{
        cd::kRgbToLR * linear_rgb.x + cd::kRgbToLG * linear_rgb.y + cd::kRgbToLB * linear_rgb.z,
        cd::kRgbToMR * linear_rgb.x + cd::kRgbToMG * linear_rgb.y + cd::kRgbToMB * linear_rgb.z,
        cd::kRgbToSR * linear_rgb.x + cd::kRgbToSG * linear_rgb.y + cd::kRgbToSB * linear_rgb.z,
    };
}

Vec3 LmsToLinearRgb(Vec3 lms) noexcept {
    return Vec3{
        cd::kLmsToRgbRL * lms.x + cd::kLmsToRgbRM * lms.y + cd::kLmsToRgbRS * lms.z,
        cd::kLmsToRgbGL * lms.x + cd::kLmsToRgbGM * lms.y + cd::kLmsToRgbGS * lms.z,
        cd::kLmsToRgbBL * lms.x + cd::kLmsToRgbBM * lms.y + cd::kLmsToRgbBS * lms.z,
    };
}

OklabTriplet LinearRgbToOklab(Vec3 linear_rgb) noexcept {
    const Vec3 lms = LinearRgbToLms(linear_rgb);
    const Vec3 r{std::cbrt(lms.x), std::cbrt(lms.y), std::cbrt(lms.z)};
    return OklabTriplet{
        cd::kLmsToOkLL * r.x + cd::kLmsToOkLM * r.y + cd::kLmsToOkLS * r.z,
        cd::kLmsToOkAL * r.x + cd::kLmsToOkAM * r.y + cd::kLmsToOkAS * r.z,
        cd::kLmsToOkBL * r.x + cd::kLmsToOkBM * r.y + cd::kLmsToOkBS * r.z,
    };
}

Vec3 OklabToLinearRgb(OklabTriplet lab) noexcept {
    const f32 l = lab.l + cd::kOkToLA * lab.a + cd::kOkToLB * lab.b;
    const f32 m = lab.l + cd::kOkToMA * lab.a + cd::kOkToMB * lab.b;
    const f32 s = lab.l + cd::kOkToSA * lab.a + cd::kOkToSB * lab.b;
    return LmsToLinearRgb(Vec3{l * l * l, m * m * m, s * s * s});
}

OklabTriplet SrgbToOklab(Vec3 srgb) noexcept {
    const core::Oklab lab = core::ToOklab(core::SrgbToLinear(core::LinearColor{srgb.x, srgb.y, srgb.z, 1.0f}));
    return OklabTriplet{lab.l, lab.a, lab.b};
}

Vec3 OklabToSrgb(OklabTriplet lab) noexcept {
    const core::LinearColor srgb = core::LinearToSrgb(core::FromOklab(core::Oklab{lab.l, lab.a, lab.b, 1.0f}));
    return Vec3{srgb.r, srgb.g, srgb.b};
}

Vec3 LerpOklabSrgb(Vec3 start_srgb, Vec3 end_srgb, f32 t) noexcept {
    const core::LinearColor lin =
        core::MixOklab(core::SrgbToLinear(core::LinearColor{start_srgb.x, start_srgb.y, start_srgb.z, 1.0f}),
                       core::SrgbToLinear(core::LinearColor{end_srgb.x, end_srgb.y, end_srgb.z, 1.0f}), t);
    const core::LinearColor srgb = core::LinearToSrgb(lin);
    return Vec3{srgb.r, srgb.g, srgb.b};
}

Vec3 UnpackRgb24(u32 rgb) noexcept {
    const core::Color c = core::Color::FromHexRgb(rgb);
    return Vec3{static_cast<f32>(c.r) * cd::kInvByteScale, static_cast<f32>(c.g) * cd::kInvByteScale,
                static_cast<f32>(c.b) * cd::kInvByteScale};
}

u32 PackRgb24(Vec3 srgb) noexcept {
    return (static_cast<u32>(cd::UnitToU8(srgb.x)) << cd::kShiftByte2) |
           (static_cast<u32>(cd::UnitToU8(srgb.y)) << cd::kShiftByte1) | static_cast<u32>(cd::UnitToU8(srgb.z));
}

u32 LerpOklabRgb24(u32 start_rgb, u32 end_rgb, f32 t) noexcept {
    return PackRgb24(LerpOklabSrgb(UnpackRgb24(start_rgb), UnpackRgb24(end_rgb), t));
}

Opt<WeatherPreset> FindWeatherPreset(StrView name) noexcept {
    for (const PresetAlias& entry : kPresetAliases) {
        if (core::EqualsIgnoreCaseAscii(name, entry.name)) return entry.preset;
    }
    return std::nullopt;
}

Opt<WeatherPreset> ResolveWeatherPresetAlias(StrView name) noexcept {
    return FindWeatherPreset(name);
}

StrView WeatherPresetName(WeatherPreset preset) noexcept {
    const usize idx = core::ToIndex(preset);
    return idx < kPresetNames.size() ? kPresetNames[idx] : StrView{"clear"};
}

Opt<ParticleKind> FindParticleKind(StrView name) noexcept {
    for (const KindAlias& entry : kKindAliases) {
        if (core::EqualsIgnoreCaseAscii(name, entry.name)) return entry.kind;
    }
    return std::nullopt;
}

Opt<ParticleKind> ResolveParticleKindAlias(StrView name) noexcept {
    return FindParticleKind(name);
}

StrView ParticleKindName(ParticleKind kind) noexcept {
    const usize idx = core::ToIndex(kind);
    return idx < kKindNames.size() ? kKindNames[idx] : StrView{"ember"};
}

WeatherConfig MakeDefaultWeatherConfig(WeatherPreset preset, f32 intensity) noexcept {
    WeatherConfig cfg{};
    cfg.preset = preset;
    cfg.intensity = std::clamp(intensity, 0.0f, weather::kMaxIntensity);
    cfg.enabled = preset != WeatherPreset::Clear && cfg.intensity > 0.0f;
    return cfg;
}

WeatherConfig ResolveWeatherPriority(bool vanilla_disabled, Opt<WeatherConfig> area, Opt<WeatherConfig> global,
                                     Opt<WeatherConfig> builtin) noexcept {
    if (vanilla_disabled) return WeatherConfig{};
    if (area.has_value()) return *area;
    if (global.has_value()) return *global;
    if (builtin.has_value()) return *builtin;
    return WeatherConfig{};
}

WeatherConfig MapWeatherSettingToConfig(i32 weather_setting, u32 frame_tick) noexcept {
    switch (weather_setting) {
    case kWeatherSettingClear:
        return MakeDefaultWeatherConfig(WeatherPreset::Clear, 0.0f);
    case kWeatherSettingRain:
        return MakeDefaultWeatherConfig(WeatherPreset::Rain, 1.0f);
    case kWeatherSettingStorm:
        return MakeDefaultWeatherConfig(WeatherPreset::Storm, 1.0f);
    case kWeatherSettingSnow:
        return MakeDefaultWeatherConfig(WeatherPreset::Snow, 1.0f);
    case kWeatherSettingBlizzardPreset:
    case kWeatherSettingBlizzard:
        return MakeDefaultWeatherConfig(WeatherPreset::Blizzard, 1.0f);
    case kWeatherSettingDust:
        return MakeDefaultWeatherConfig(WeatherPreset::Dust, 1.0f);
    case kWeatherSettingFireflies:
        return MakeDefaultWeatherConfig(WeatherPreset::Fireflies, 1.0f);
    case kWeatherSettingEmbers:
        return MakeDefaultWeatherConfig(WeatherPreset::Embers, 1.0f);
    case kWeatherSettingSandstorm:
        return MakeDefaultWeatherConfig(WeatherPreset::Sandstorm, 1.0f);
    case kWeatherSettingDrizzle:
        return MakeDefaultWeatherConfig(WeatherPreset::Rain, kDrizzleIntensity);
    case kWeatherSettingChangingSkies: {
        const auto phase = static_cast<usize>((frame_tick / kChangingSkiesPeriodTicks) % kChangingSkiesCycle.size());
        const WeatherPreset preset = kChangingSkiesCycle[phase];
        return MakeDefaultWeatherConfig(preset, preset == WeatherPreset::Clear ? 0.0f : 1.0f);
    }
    default:
        return MakeDefaultWeatherConfig(WeatherPreset::Clear, 0.0f);
    }
}

bool ParseWeatherPresetsToml(StrView text, WeatherPresetTable& out) {
    const auto parsed = core::toml::ParseText(text);
    if (!parsed.has_value()) return false;
    const core::toml::Table& root = *parsed;
    if (const Opt<core::i64> schema = root.GetI64("schema"); schema.has_value()) {
        if (*schema != 1) return false;
        out.schema = 1u;
    }
    if (const core::toml::Table* weather_tbl = root.GetTable("weather"); weather_tbl != nullptr) {
        ParseConfigSection(*weather_tbl, out.global);
    }
    if (const core::toml::Table* area_tbl = root.GetTable("area"); area_tbl != nullptr) {
        for (const auto& [key, val] : area_tbl->entries) {
            const core::toml::Table* entry_tbl = val.AsTable();
            u32 area_id = 0u;
            if (entry_tbl == nullptr || !ParseAreaId(key, area_id) || area_id >= out.area_overrides.size()) continue;
            WeatherConfig cfg{};
            ParseConfigSection(*entry_tbl, cfg);
            out.area_overrides[area_id] = cfg;
        }
    }
    return true;
}

} // namespace client
