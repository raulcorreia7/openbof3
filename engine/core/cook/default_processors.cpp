#include <engine/core/blake3.hpp>
#include <engine/core/cook/default_processors.hpp>
#include <engine/core/json/json.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace core::cook {
namespace {

constexpr usize kRgbaBytesPerPixel = 4u;
constexpr usize kChannelG = 1u;
constexpr usize kChannelB = 2u;
constexpr usize kChannelA = 3u;
constexpr u8 kMaxU8 = 255u;
constexpr u32 kLumaWeightR = 77u;
constexpr u32 kLumaWeightG = 150u;
constexpr u32 kLumaWeightB = 29u;
constexpr u32 kLumaShift = 8u;
constexpr f64 kPcm16Scale = 32767.0;
constexpr f64 kPcm16Min = -32768.0;
constexpr f64 kDbFactor = 20.0;
constexpr f64 kDbBase = 10.0;
constexpr f64 kSilenceDbfs = -144.0;
constexpr usize kPcm16ByteWidth = 2u;
constexpr u32 kByteShift = 8u;
constexpr u16 kByteMask = 0xFFu;
constexpr int kFloatPrintPrecision = 4;

[[nodiscard]] Str FormatFloat(f64 value) {
    Str out;
    AppendFloat(out, value, kFloatPrintPrecision);
    return out;
}

[[nodiscard]] u8 PixelLuma(u8 r, u8 g, u8 b) noexcept {
    return static_cast<u8>((kLumaWeightR * r + kLumaWeightG * g + kLumaWeightB * b) >> kLumaShift);
}

[[nodiscard]] i16 ReadPcm16Le(ByteSpan bytes, usize byte_offset) noexcept {
    const auto lo = static_cast<u16>(std::to_integer<u8>(bytes[byte_offset]));
    const auto hi = static_cast<u16>(std::to_integer<u8>(bytes[byte_offset + 1u]));
    return static_cast<i16>(lo | static_cast<u16>(hi << kByteShift));
}

void WritePcm16Le(MutByteSpan bytes, usize byte_offset, i16 sample) noexcept {
    const auto raw = static_cast<u16>(sample);
    bytes[byte_offset] = static_cast<byte>(raw & kByteMask);
    bytes[byte_offset + 1u] = static_cast<byte>((raw >> kByteShift) & kByteMask);
}

[[nodiscard]] f64 LinearToDbfs(f64 linear) noexcept {
    return linear > 0.0 ? (kDbFactor * std::log10(linear)) : kSilenceDbfs;
}

void WriteCanonicalJsonValue(json::Writer& writer, const json::Value& value, bool sort_keys) {
    if (value.IsNull()) {
        writer.NullValue();
    } else if (const auto b = value.AsBool()) {
        writer.value(*b);
    } else if (value.IsInt()) {
        writer.value(*value.AsI64());
    } else if (value.IsUint()) {
        writer.value(*value.AsU64());
    } else if (const auto d = value.AsF64()) {
        writer.value(*d);
    } else if (const auto s = value.AsString()) {
        writer.value(*s);
    } else if (const auto* arr = value.AsArray()) {
        writer.BeginArray();
        for (const auto& elem : *arr) WriteCanonicalJsonValue(writer, elem, sort_keys);
        writer.EndArray();
    } else if (const auto* obj = value.AsObject()) {
        writer.BeginObject();
        std::vector<usize> order(obj->size());
        for (usize i = 0u; i < order.size(); ++i) order[i] = i;
        if (sort_keys) {
            std::ranges::sort(order, [&](usize a, usize b) { return (*obj)[a].first < (*obj)[b].first; });
        }
        for (const usize idx : order) {
            writer.Key((*obj)[idx].first);
            WriteCanonicalJsonValue(writer, (*obj)[idx].second, sort_keys);
        }
        writer.EndObject();
    }
}

[[nodiscard]] usize CountNormalEdges(ByteSpan rgba, u32 width, u32 height, u8 alpha_cutout) noexcept {
    usize edges = 0u;
    for (u32 y = 0u; y < height; ++y) {
        for (u32 x = 0u; x < width; ++x) {
            const usize idx = (static_cast<usize>(y) * width + x) * kRgbaBytesPerPixel;
            const bool solid = std::to_integer<u8>(rgba[idx + kChannelA]) >= alpha_cutout;
            if (!solid) continue;
            const bool left_empty =
                (x == 0u) || (std::to_integer<u8>(rgba[idx - kRgbaBytesPerPixel + kChannelA]) < alpha_cutout);
            const bool top_empty =
                (y == 0u) ||
                (std::to_integer<u8>(rgba[idx - static_cast<usize>(width) * kRgbaBytesPerPixel + kChannelA]) <
                 alpha_cutout);
            if (left_empty || top_empty) ++edges;
        }
    }
    return edges;
}

} // namespace

Str PixelFaithfulTexturePostProcessor::ConfigHash() const {
    json::Writer w;
    w.BeginObject()
        .Key("alpha_cutout_threshold")
        .value(m_config.alpha_cutout_threshold)
        .Key("premultiply_alpha")
        .value(m_config.premultiply_alpha)
        .Key("derive_contact_mask")
        .value(m_config.derive_contact_mask)
        .Key("derive_normal_hint")
        .value(m_config.derive_normal_hint)
        .Key("derive_emissive_hint")
        .value(m_config.derive_emissive_hint)
        .Key("emissive_luma_threshold")
        .value(m_config.emissive_luma_threshold)
        .EndObject();
    return Blake3::Hex(w.View());
}

bool PixelFaithfulTexturePostProcessor::Process(const RawExtractedAsset& input, CookedAssetArtifact& artifact,
                                                Str& err) const {
    const usize expected_bytes =
        static_cast<usize>(input.width) * static_cast<usize>(input.height) * kRgbaBytesPerPixel;
    if (input.width == 0u || input.height == 0u || artifact.cooked_bytes.size() != expected_bytes) {
        err = "pixel texture requires non-zero dimensions matching RGBA8 byte count";
        return false;
    }

    usize contact_pixels = 0u;
    usize emissive_pixels = 0u;
    for (usize i = 0u; i < artifact.cooked_bytes.size(); i += kRgbaBytesPerPixel) {
        u8 r = std::to_integer<u8>(artifact.cooked_bytes[i]);
        u8 g = std::to_integer<u8>(artifact.cooked_bytes[i + kChannelG]);
        u8 b = std::to_integer<u8>(artifact.cooked_bytes[i + kChannelB]);
        const u8 a = std::to_integer<u8>(artifact.cooked_bytes[i + kChannelA]);

        if (a >= m_config.alpha_cutout_threshold) {
            ++contact_pixels;
            if (m_config.derive_emissive_hint && PixelLuma(r, g, b) >= m_config.emissive_luma_threshold) {
                ++emissive_pixels;
            }
        }
        if (m_config.premultiply_alpha && a < kMaxU8) {
            r = static_cast<u8>((static_cast<u32>(r) * a) / kMaxU8);
            g = static_cast<u8>((static_cast<u32>(g) * a) / kMaxU8);
            b = static_cast<u8>((static_cast<u32>(b) * a) / kMaxU8);
            artifact.cooked_bytes[i] = static_cast<byte>(r);
            artifact.cooked_bytes[i + kChannelG] = static_cast<byte>(g);
            artifact.cooked_bytes[i + kChannelB] = static_cast<byte>(b);
        }
    }

    artifact.output_format = "rgba8";
    artifact.metadata["pixel_faithful"] = "true";
    artifact.metadata["pixel_width"] = IntToStr(input.width);
    artifact.metadata["pixel_height"] = IntToStr(input.height);
    if (m_config.derive_contact_mask) artifact.metadata["contact_mask_pixels"] = IntToStr(contact_pixels);
    if (m_config.derive_emissive_hint) artifact.metadata["emissive_hint_pixels"] = IntToStr(emissive_pixels);
    if (m_config.derive_normal_hint) {
        const usize edges =
            CountNormalEdges(artifact.cooked_bytes, input.width, input.height, m_config.alpha_cutout_threshold);
        artifact.metadata["normal_hint_edges"] = IntToStr(edges);
    }
    return true;
}

Str SurfaceMaterialDescriptorPostProcessor::ConfigHash() const {
    json::Writer w;
    w.BeginObject()
        .Key("default_surface")
        .value(m_config.default_surface)
        .Key("default_roughness")
        .value(m_config.default_roughness)
        .Key("default_metallic")
        .value(m_config.default_metallic)
        .Key("allow_water_foam")
        .value(m_config.allow_water_foam)
        .EndObject();
    return Blake3::Hex(w.View());
}

bool SurfaceMaterialDescriptorPostProcessor::Process(const RawExtractedAsset& input, CookedAssetArtifact& artifact,
                                                     Str& err) const {
    Str surface = m_config.default_surface;
    f64 roughness = m_config.default_roughness;
    f64 metallic = m_config.default_metallic;
    f64 emissive_strength = 0.0;
    bool water_foam = false;

    if (!input.raw_bytes.empty()) {
        const StrView text{reinterpret_cast<const c8*>(input.raw_bytes.data()), input.raw_bytes.size()};
        auto parsed = json::ParseText(text);
        if (!parsed || !parsed->IsObject()) {
            err = "material descriptor must be a valid JSON object";
            return false;
        }
        if (const auto* s = parsed->find("surface"); s && s->AsString()) surface = Str{*s->AsString()};
        if (const auto* r = parsed->find("roughness"); r && r->AsF64()) roughness = *r->AsF64();
        if (const auto* m = parsed->find("metallic"); m && m->AsF64()) metallic = *m->AsF64();
        if (const auto* e = parsed->find("emissive_strength"); e && e->AsF64()) emissive_strength = *e->AsF64();
        if (const auto* wf = parsed->find("water_foam"); wf && wf->AsBool()) {
            water_foam = *wf->AsBool() && m_config.allow_water_foam;
        }
    }

    roughness = std::clamp(roughness, 0.0, 1.0);
    metallic = std::clamp(metallic, 0.0, 1.0);
    emissive_strength = std::max(0.0, emissive_strength);

    json::Writer w;
    w.BeginObject()
        .Key("schema_version")
        .value(u32{1u})
        .Key("surface")
        .value(surface)
        .Key("roughness")
        .value(roughness)
        .Key("metallic")
        .value(metallic)
        .Key("emissive_strength")
        .value(emissive_strength)
        .Key("water_foam")
        .value(water_foam)
        .EndObject();

    const Str out_json = w.Take();
    artifact.cooked_bytes.resize(out_json.size());
    std::ranges::transform(out_json, artifact.cooked_bytes.begin(), [](c8 ch) { return static_cast<byte>(ch); });
    artifact.output_format = "json";
    artifact.metadata["material_surface"] = surface;
    artifact.metadata["schema_valid"] = "true";
    return true;
}

Str AudioNormalizationPostProcessor::ConfigHash() const {
    json::Writer w;
    w.BeginObject()
        .Key("passthrough_vanilla_0lsb")
        .value(m_config.passthrough_vanilla_0lsb)
        .Key("target_peak_dbfs")
        .value(m_config.target_peak_dbfs)
        .EndObject();
    return Blake3::Hex(w.View());
}

bool AudioNormalizationPostProcessor::Process(const RawExtractedAsset& input, CookedAssetArtifact& artifact,
                                              Str& err) const {
    if ((artifact.cooked_bytes.size() % kPcm16ByteWidth) != 0u) {
        err = "PCM16 audio clip byte length must be even";
        return false;
    }
    const usize sample_count = artifact.cooked_bytes.size() / kPcm16ByteWidth;
    f64 peak_abs = 0.0;
    f64 sum_sq = 0.0;
    for (usize i = 0u; i < sample_count; ++i) {
        const f64 s = static_cast<f64>(ReadPcm16Le(artifact.cooked_bytes, i * kPcm16ByteWidth));
        peak_abs = std::max(peak_abs, std::abs(s));
        sum_sq += s * s;
    }

    const f64 peak_linear = peak_abs / kPcm16Scale;
    const f64 rms_linear = sample_count > 0u ? (std::sqrt(sum_sq / static_cast<f64>(sample_count)) / kPcm16Scale) : 0.0;
    f64 applied_gain = 1.0;

    if (!m_config.passthrough_vanilla_0lsb && peak_abs > 0.0) {
        const f64 target_linear = std::pow(kDbBase, static_cast<f64>(m_config.target_peak_dbfs) / kDbFactor);
        applied_gain = (target_linear * kPcm16Scale) / peak_abs;
        for (usize i = 0u; i < sample_count; ++i) {
            const f64 scaled =
                std::round(static_cast<f64>(ReadPcm16Le(artifact.cooked_bytes, i * kPcm16ByteWidth)) * applied_gain);
            const auto clamped = static_cast<i16>(std::clamp(scaled, kPcm16Min, kPcm16Scale));
            WritePcm16Le(artifact.cooked_bytes, i * kPcm16ByteWidth, clamped);
        }
    }

    artifact.output_format = input.mime_or_format.empty() ? Str{"pcm16"} : input.mime_or_format;
    artifact.metadata["audio_mode"] = m_config.passthrough_vanilla_0lsb ? "vanilla_0lsb" : "normalized";
    artifact.metadata["sample_count"] = IntToStr(sample_count);
    artifact.metadata["peak_dbfs"] = FormatFloat(LinearToDbfs(peak_linear * applied_gain));
    artifact.metadata["rms_dbfs"] = FormatFloat(LinearToDbfs(rms_linear * applied_gain));
    artifact.metadata["gain_db"] = FormatFloat(LinearToDbfs(applied_gain));
    return true;
}

Str SchemaDataTablePostProcessor::ConfigHash() const {
    json::Writer w;
    w.BeginObject()
        .Key("require_object_or_array")
        .value(m_config.require_object_or_array)
        .Key("sort_object_keys")
        .value(m_config.sort_object_keys)
        .EndObject();
    return Blake3::Hex(w.View());
}

bool SchemaDataTablePostProcessor::Process(const RawExtractedAsset& input, CookedAssetArtifact& artifact,
                                           Str& err) const {
    const StrView text{reinterpret_cast<const c8*>(input.raw_bytes.data()), input.raw_bytes.size()};
    auto parsed = json::ParseText(text);
    if (!parsed) {
        err = parsed.error();
        return false;
    }
    if (m_config.require_object_or_array && !parsed->IsObject() && !parsed->IsArray()) {
        err = "data table JSON root must be an object or array";
        return false;
    }

    json::Writer w;
    WriteCanonicalJsonValue(w, *parsed, m_config.sort_object_keys);
    const Str canonical = w.Take();
    artifact.cooked_bytes.resize(canonical.size());
    std::ranges::transform(canonical, artifact.cooked_bytes.begin(), [](c8 ch) { return static_cast<byte>(ch); });
    artifact.output_format = "json";
    artifact.metadata["schema_valid"] = "true";
    if (const auto* arr = parsed->AsArray()) {
        artifact.metadata["table_entry_count"] = IntToStr(arr->size());
    } else if (const auto* obj = parsed->AsObject()) {
        artifact.metadata["table_entry_count"] = IntToStr(obj->size());
    }
    return true;
}

} // namespace core::cook
