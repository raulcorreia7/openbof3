// [bof3:native-formats] Source: Native C++23 JSON/TOML/PNG/WAV importers and exporters.
#include <bof3/assets/import/native_formats.hpp>
#include <engine/core/bytes.hpp>
#include <engine/core/format/format.hpp>

#include <algorithm>
#include <array>
#include <cstring>
#include <format>

namespace bof3::assets::import {
namespace {

using core::AppendLe;

constexpr usize kWavHeaderBytes = 44u;
constexpr usize kWavTagBytes = 4u;
constexpr usize kWavChunkHeaderBytes = 8u;
constexpr u32 kWavRiffOverheadBytes = 36u;
constexpr u32 kWavMaxRiffSize = 0xFFFFFFFFu;
constexpr u16 kWavAudioFormatPcm = 1u;
constexpr u16 kWavBitsPerSample = 16u;
constexpr u32 kWavFmtChunkBytes = 16u;

constexpr std::array<u8, 8> kPngSignature = {0x89u, 0x50u, 0x4Eu, 0x47u, 0x0Du, 0x0Au, 0x1Au, 0x0Au};

[[nodiscard]] bool TagEquals(ByteSpan tag_bytes, const char tag[kWavTagBytes]) noexcept {
    return tag_bytes.size() == kWavTagBytes && std::memcmp(tag_bytes.data(), tag, kWavTagBytes) == 0;
}

void AppendTag(std::vector<byte>& out, const char tag[kWavTagBytes]) {
    for (usize i = 0u; i < kWavTagBytes; ++i) out.push_back(byte{static_cast<u8>(tag[i])});
}

void FlattenTomlTable(const core::toml::Table& table, StrView prefix, std::vector<ContentEntry>& out) {
    for (const auto& [key, val] : table.entries) {
        const Str full_key = prefix.empty() ? key : std::format("{}.{}", prefix, key);
        if (const auto* sub = val.AsTable()) {
            FlattenTomlTable(*sub, full_key, out);
        } else if (const auto s = val.AsString()) {
            out.push_back(ContentEntry{.key = full_key, .value = Str{*s}});
        } else if (const auto b = val.AsBool()) {
            out.push_back(ContentEntry{.key = full_key, .value = *b ? "true" : "false"});
        } else if (const auto i = val.AsI64()) {
            out.push_back(ContentEntry{.key = full_key, .value = std::format("{}", *i)});
        } else if (const auto f = val.AsF64()) {
            out.push_back(ContentEntry{.key = full_key, .value = std::format("{}", *f)});
        }
    }
}

} // namespace

Opt<StrView> ConfigTable::Find(StrView key) const noexcept {
    for (const auto& entry : values) {
        if (entry.key == key) return entry.value;
    }
    return std::nullopt;
}

Expected<std::vector<byte>, NativeFormatError> ExportWAV(const WavPcm16& wav) {
    if (wav.sample_rate == 0u || wav.channels == 0u) {
        return std::unexpected(NativeFormatError::InvalidInput);
    }
    const u64 data_bytes_64 = static_cast<u64>(wav.samples.size()) * sizeof(i16);
    if (data_bytes_64 > static_cast<u64>(kWavMaxRiffSize - kWavRiffOverheadBytes)) {
        return std::unexpected(NativeFormatError::InvalidInput);
    }
    const u32 data_bytes = static_cast<u32>(data_bytes_64);
    const u16 block_align = static_cast<u16>(wav.channels * sizeof(i16));
    const u32 byte_rate = wav.sample_rate * static_cast<u32>(block_align);

    std::vector<byte> out;
    out.reserve(kWavHeaderBytes + data_bytes);
    AppendTag(out, "RIFF");
    AppendLe<u32>(out, static_cast<u32>(kWavRiffOverheadBytes + data_bytes));
    AppendTag(out, "WAVE");
    AppendTag(out, "fmt ");
    AppendLe<u32>(out, kWavFmtChunkBytes);
    AppendLe<u16>(out, kWavAudioFormatPcm);
    AppendLe<u16>(out, wav.channels);
    AppendLe<u32>(out, wav.sample_rate);
    AppendLe<u32>(out, byte_rate);
    AppendLe<u16>(out, block_align);
    AppendLe<u16>(out, kWavBitsPerSample);
    AppendTag(out, "data");
    AppendLe<u32>(out, data_bytes);
    for (const i16 s : wav.samples) {
        AppendLe<u16>(out, static_cast<u16>(s));
    }
    return out;
}

namespace {

[[nodiscard]] Expected<void, NativeFormatError> ParseWavFmtChunk(ByteSpan payload, WavPcm16& out) noexcept {
    core::ByteReader r{payload};
    const auto fmt_tag = r.Le<u16>();
    const auto channels = r.Le<u16>();
    const auto rate = r.Le<u32>();
    const auto skip = r.Take(6u);
    const auto bits = r.Le<u16>();
    if (!fmt_tag || !channels || !rate || !skip || !bits) return std::unexpected(NativeFormatError::InvalidHeader);
    if (*fmt_tag != kWavAudioFormatPcm || *bits != kWavBitsPerSample || *channels == 0u || *rate == 0u) {
        return std::unexpected(NativeFormatError::UnsupportedFormat);
    }
    out.channels = *channels;
    out.sample_rate = *rate;
    return {};
}

[[nodiscard]] Expected<void, NativeFormatError> ParseWavDataChunk(ByteSpan payload, WavPcm16& out) {
    if ((payload.size() & 1u) != 0u) return std::unexpected(NativeFormatError::Truncated);
    const usize count = payload.size() / sizeof(i16);
    out.samples.resize(count);
    core::ByteReader r{payload};
    for (usize i = 0u; i < count; ++i) {
        out.samples[i] = static_cast<i16>(*r.Le<u16>());
    }
    return {};
}

[[nodiscard]] bool ReadWavRiffHeader(core::ByteReader& reader) noexcept {
    const auto riff = reader.Take(4u);
    const auto riff_size = reader.Le<u32>();
    const auto wave = reader.Take(4u);
    return riff && riff_size && wave && TagEquals(*riff, "RIFF") && TagEquals(*wave, "WAVE");
}

[[nodiscard]] Expected<void, NativeFormatError> DispatchWavChunk(ByteSpan chunk_id, ByteSpan payload, WavPcm16& out,
                                                                 bool& has_fmt, bool& has_data) {
    if (TagEquals(chunk_id, "fmt ")) {
        has_fmt = true;
        return ParseWavFmtChunk(payload, out);
    }
    if (TagEquals(chunk_id, "data")) {
        has_data = true;
        return ParseWavDataChunk(payload, out);
    }
    return {};
}

} // namespace

Expected<WavPcm16, NativeFormatError> ImportWAV(ByteSpan wav_bytes) {
    if (wav_bytes.size() < kWavHeaderBytes) return std::unexpected(NativeFormatError::Truncated);
    core::ByteReader reader{wav_bytes};
    if (!ReadWavRiffHeader(reader)) return std::unexpected(NativeFormatError::InvalidHeader);

    WavPcm16 out{};
    bool has_fmt = false;
    bool has_data = false;
    while (reader.Remaining() >= kWavChunkHeaderBytes) {
        const auto chunk_id = reader.Take(4u);
        const auto chunk_size = reader.Le<u32>();
        const auto payload = (chunk_id && chunk_size) ? reader.Take(*chunk_size) : std::nullopt;
        if (!payload) return std::unexpected(NativeFormatError::Truncated);
        if (const auto res = DispatchWavChunk(*chunk_id, *payload, out, has_fmt, has_data); !res) {
            return std::unexpected(res.error());
        }
        if ((*chunk_size & 1u) != 0u && reader.Remaining() > 0u) (void)reader.Take(1u);
    }
    if (!has_fmt || !has_data) return std::unexpected(NativeFormatError::InvalidHeader);
    return out;
}

Expected<std::vector<byte>, NativeFormatError> ExportPNG(const PngImageRgba8& image) {
    auto encoded = core::format::EncodePNG(image.width, image.height, ByteSpan{image.rgba8});
    if (!encoded) return std::unexpected(NativeFormatError::InvalidInput);
    return std::move(*encoded);
}

Expected<PngImageRgba8, NativeFormatError> ImportPNG(ByteSpan png_bytes) {
    if (png_bytes.size() < kPngSignature.size() ||
        std::memcmp(png_bytes.data(), kPngSignature.data(), kPngSignature.size()) != 0) {
        return std::unexpected(NativeFormatError::InvalidHeader);
    }
    auto decoded = core::DecodeImage(png_bytes);
    if (!decoded) return std::unexpected(NativeFormatError::ParseError);
    return PngImageRgba8{
        .width = decoded->width,
        .height = decoded->height,
        .rgba8 = std::move(decoded->rgba8),
    };
}

Str ExportContentJSON(const ContentDocument& doc) {
    core::json::Writer w;
    w.BeginObject();
    w.Key("schema_id").value(doc.schema_id);
    w.Key("version").value(doc.version);
    w.Key("entries").BeginObject();
    for (const auto& entry : doc.entries) {
        w.Key(entry.key).value(entry.value);
    }
    w.EndObject().EndObject();
    return w.Take();
}

Expected<ContentDocument, NativeFormatError> ImportContentJSON(StrView json_text) {
    auto parsed = core::json::ParseText(json_text);
    if (!parsed || !parsed->IsObject()) return std::unexpected(NativeFormatError::ParseError);

    ContentDocument doc{};
    if (const auto* sid = parsed->find("schema_id"); sid && sid->AsString()) {
        doc.schema_id = Str{*sid->AsString()};
    }
    if (const auto* ver = parsed->find("version"); ver && ver->AsU64()) {
        doc.version = static_cast<u32>(*ver->AsU64());
    }
    if (const auto* entries = parsed->find("entries"); entries && entries->AsObject()) {
        doc.entries.reserve(entries->AsObject()->size());
        for (const auto& [k, v] : *entries->AsObject()) {
            if (const auto s = v.AsString()) {
                doc.entries.push_back(ContentEntry{.key = k, .value = Str{*s}});
            }
        }
    }
    return doc;
}

Expected<ConfigTable, NativeFormatError> ImportConfigTOML(StrView toml_text) {
    auto parsed = core::toml::ParseText(toml_text);
    if (!parsed) return std::unexpected(NativeFormatError::ParseError);
    ConfigTable out{};
    FlattenTomlTable(*parsed, {}, out.values);
    return out;
}

Str ExportConfigTOML(const ConfigTable& cfg) {
    core::toml::Table tbl{};
    for (const auto& entry : cfg.values) {
        tbl.Set(entry.key, core::toml::Value{entry.value});
    }
    return core::toml::Serialize(tbl);
}

} // namespace bof3::assets::import

namespace bof3::assets {

void RegisterFormats(core::FormatRegistry& registry) {
    using core::literals::operator""_id;
    core::format::RegisterStandard(registry);
    registry.RegisterAdapter("bof3.wav"_id,
                             [](core::ByteSpan raw) -> core::Expected<core::AssetPayload, core::AssetError> {
                                 auto wav = import::ImportWAV(raw);
                                 if (!wav) return std::unexpected(core::AssetError::DecodeFailed);
                                 core::AssetPayload payload;
                                 payload.format = "bof3.wav"_id;
                                 payload.bytes.resize(wav->samples.size() * sizeof(core::i16));
                                 if (!payload.bytes.empty()) {
                                     std::memcpy(payload.bytes.data(), wav->samples.data(), payload.bytes.size());
                                 }
                                 return payload;
                             });
}

} // namespace bof3::assets
