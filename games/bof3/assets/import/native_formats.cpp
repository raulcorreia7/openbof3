// [bof3:native-formats] Source: Native C++23 JSON/TOML/PNG/WAV importers and exporters.
#include <bof3/assets/import/native_formats.hpp>
#include <engine/core/bytes.hpp>
#include <engine/core/format_adapters.hpp>
#include <engine/core/io/json.hpp>
#include <engine/core/io/toml.hpp>

#include <algorithm>
#include <array>
#include <cstring>
#include <format>
#include <zlib.h>

namespace bof3::assets::import {
namespace {

using core::AppendLe;
using core::LoadLe;

void AppendBe32(std::vector<byte>& out, u32 v) {
    out.push_back(byte{static_cast<u8>((v >> 24u) & 0xFFu)});
    out.push_back(byte{static_cast<u8>((v >> 16u) & 0xFFu)});
    out.push_back(byte{static_cast<u8>((v >> 8u) & 0xFFu)});
    out.push_back(byte{static_cast<u8>(v & 0xFFu)});
}

constexpr usize kWavHeaderBytes = 44u;
constexpr u16 kWavAudioFormatPcm = 1u;
constexpr u16 kWavBitsPerSample = 16u;
constexpr u32 kWavFmtChunkBytes = 16u;
constexpr usize kPngHeaderChunkLen = 13u;
constexpr u8 kPngBitDepth8 = 8u;
constexpr u8 kPngColorRgba = 6u;
constexpr usize kPngRgbaStride = 4u;

constexpr std::array<u8, 8> kPngSignature = {0x89u, 0x50u, 0x4Eu, 0x47u, 0x0Du, 0x0Au, 0x1Au, 0x0Au};

[[nodiscard]] bool TagEquals(ByteSpan tag_bytes, const char tag[4]) noexcept {
    return tag_bytes.size() == 4u && std::memcmp(tag_bytes.data(), tag, 4u) == 0;
}

void AppendTag(std::vector<byte>& out, const char tag[4]) {
    for (usize i = 0u; i < 4u; ++i) out.push_back(byte{static_cast<u8>(tag[i])});
}

void AppendPngChunk(std::vector<byte>& out, const char type[4], ByteSpan payload) {
    AppendBe32(out, static_cast<u32>(payload.size()));
    const usize crc_start = out.size();
    AppendTag(out, type);
    out.insert(out.end(), payload.begin(), payload.end());
    const auto crc = static_cast<u32>(::crc32(0uL, reinterpret_cast<const Bytef*>(out.data() + crc_start),
                                              static_cast<uInt>(out.size() - crc_start)));
    AppendBe32(out, crc);
}

[[nodiscard]] Expected<std::vector<byte>, NativeFormatError> CompressZlib(ByteSpan raw) {
    uLongf dst_len = ::compressBound(static_cast<uLong>(raw.size()));
    std::vector<byte> compressed(static_cast<usize>(dst_len));
    const int rc =
        ::compress2(reinterpret_cast<Bytef*>(compressed.data()), &dst_len, reinterpret_cast<const Bytef*>(raw.data()),
                    static_cast<uLong>(raw.size()), Z_DEFAULT_COMPRESSION);
    if (rc != Z_OK) return std::unexpected(NativeFormatError::InvalidInput);
    compressed.resize(static_cast<usize>(dst_len));
    return compressed;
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
    if (data_bytes_64 > static_cast<u64>(0xFFFFFFFFu - 36u)) {
        return std::unexpected(NativeFormatError::InvalidInput);
    }
    const u32 data_bytes = static_cast<u32>(data_bytes_64);
    const u16 block_align = static_cast<u16>(wav.channels * sizeof(i16));
    const u32 byte_rate = wav.sample_rate * static_cast<u32>(block_align);

    std::vector<byte> out;
    out.reserve(kWavHeaderBytes + data_bytes);
    AppendTag(out, "RIFF");
    AppendLe<u32>(out, static_cast<u32>(36u + data_bytes));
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
    while (reader.Remaining() >= 8u) {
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
    const u64 expected_bytes = static_cast<u64>(image.width) * static_cast<u64>(image.height) * kPngRgbaStride;
    if (image.width == 0u || image.height == 0u || static_cast<u64>(image.rgba8.size()) != expected_bytes) {
        return std::unexpected(NativeFormatError::InvalidInput);
    }

    std::vector<byte> ihdr;
    ihdr.reserve(kPngHeaderChunkLen);
    AppendBe32(ihdr, image.width);
    AppendBe32(ihdr, image.height);
    ihdr.push_back(byte{kPngBitDepth8});
    ihdr.push_back(byte{kPngColorRgba});
    ihdr.push_back(byte{0u}); // deflate
    ihdr.push_back(byte{0u}); // standard filter
    ihdr.push_back(byte{0u}); // non-interlaced

    const usize row_bytes = static_cast<usize>(image.width) * kPngRgbaStride;
    std::vector<byte> scanlines;
    scanlines.reserve(static_cast<usize>(image.height) * (row_bytes + 1u));
    for (u32 y = 0u; y < image.height; ++y) {
        scanlines.push_back(byte{0u}); // filter type 0 (None)
        const usize src_off = static_cast<usize>(y) * row_bytes;
        scanlines.insert(scanlines.end(), image.rgba8.begin() + static_cast<std::ptrdiff_t>(src_off),
                         image.rgba8.begin() + static_cast<std::ptrdiff_t>(src_off + row_bytes));
    }

    const auto idat = CompressZlib(ByteSpan{scanlines});
    if (!idat) return std::unexpected(idat.error());

    std::vector<byte> out;
    out.reserve(kPngSignature.size() + idat->size() + 64u);
    for (const u8 b : kPngSignature) out.push_back(byte{b});
    AppendPngChunk(out, "IHDR", ByteSpan{ihdr});
    AppendPngChunk(out, "IDAT", ByteSpan{*idat});
    AppendPngChunk(out, "IEND", ByteSpan{});
    return out;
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
