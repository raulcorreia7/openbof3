// [bof3:native-formats] Source: Native C++23 JSON/TOML/PNG/WAV importers and exporters.
#include <bof3/assets/import/native_formats.hpp>
#include <engine/core/bytes.hpp>
#include <engine/core/format_adapters.hpp>
#include <engine/core/hash.hpp>
#include <engine/core/io/json.hpp>
#include <engine/core/io/toml.hpp>

#include <algorithm>
#include <array>
#include <cstring>
#include <format>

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
constexpr u32 kAdlerMod = 65521u;
constexpr usize kMaxDeflateStoredBlock = 65535u;
constexpr usize kPngRgbaStride = 4u;

constexpr std::array<u8, 8> kPngSignature = {0x89u, 0x50u, 0x4Eu, 0x47u, 0x0Du, 0x0Au, 0x1Au, 0x0Au};

[[nodiscard]] bool MatchTag(ByteSpan span, usize offset, const char tag[4]) noexcept {
    if (offset + 4u > span.size()) return false;
    return std::memcmp(span.data() + offset, tag, 4u) == 0;
}

void AppendTag(std::vector<byte>& out, const char tag[4]) {
    for (usize i = 0u; i < 4u; ++i) out.push_back(byte{static_cast<u8>(tag[i])});
}

[[nodiscard]] u32 Adler32(ByteSpan data) noexcept {
    u32 a = 1u;
    u32 b = 0u;
    for (const byte v : data) {
        a = (a + static_cast<u32>(v)) % kAdlerMod;
        b = (b + a) % kAdlerMod;
    }
    return (b << 16u) | a;
}

void AppendPngChunk(std::vector<byte>& out, const char type[4], ByteSpan payload) {
    AppendBe32(out, static_cast<u32>(payload.size()));
    const usize crc_start = out.size();
    AppendTag(out, type);
    out.insert(out.end(), payload.begin(), payload.end());
    const ByteSpan crc_region{out.data() + crc_start, out.size() - crc_start};
    AppendBe32(out, core::Crc32(crc_region));
}

[[nodiscard]] std::vector<byte> WrapZlibStored(ByteSpan raw) {
    std::vector<byte> z;
    z.reserve(raw.size() + 64u);
    z.push_back(byte{0x78u}); // CMF: deflate, 32 KiB window
    z.push_back(byte{0x01u}); // FLG: no dict, check bits

    usize pos = 0u;
    do {
        const usize chunk = std::min(kMaxDeflateStoredBlock, raw.size() - pos);
        const bool is_final = (pos + chunk) >= raw.size();
        z.push_back(byte{static_cast<u8>(is_final ? 0x01u : 0x00u)});
        const auto len16 = static_cast<u16>(chunk);
        AppendLe<u16>(z, len16);
        AppendLe<u16>(z, static_cast<u16>(~len16));
        if (chunk > 0u) {
            z.insert(z.end(), raw.begin() + static_cast<std::ptrdiff_t>(pos),
                     raw.begin() + static_cast<std::ptrdiff_t>(pos + chunk));
        }
        pos += chunk;
    } while (pos < raw.size());

    AppendBe32(z, Adler32(raw));
    return z;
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
    if (payload.size() < kWavFmtChunkBytes) return std::unexpected(NativeFormatError::InvalidHeader);
    const u16 fmt_tag = LoadLe<u16>(payload.data());
    const u16 channels = LoadLe<u16>(payload.data() + 2u);
    const u32 rate = LoadLe<u32>(payload.data() + 4u);
    const u16 bits = LoadLe<u16>(payload.data() + 14u);
    if (fmt_tag != kWavAudioFormatPcm || bits != kWavBitsPerSample || channels == 0u || rate == 0u) {
        return std::unexpected(NativeFormatError::UnsupportedFormat);
    }
    out.channels = channels;
    out.sample_rate = rate;
    return {};
}

[[nodiscard]] Expected<void, NativeFormatError> ParseWavDataChunk(ByteSpan payload, WavPcm16& out) {
    if ((payload.size() & 1u) != 0u) return std::unexpected(NativeFormatError::Truncated);
    const usize count = payload.size() / sizeof(i16);
    out.samples.resize(count);
    for (usize i = 0u; i < count; ++i) {
        out.samples[i] = static_cast<i16>(LoadLe<u16>(payload.data() + i * sizeof(i16)));
    }
    return {};
}

} // namespace

Expected<WavPcm16, NativeFormatError> ImportWAV(ByteSpan wav_bytes) {
    if (wav_bytes.size() < kWavHeaderBytes) return std::unexpected(NativeFormatError::Truncated);
    if (!MatchTag(wav_bytes, 0u, "RIFF") || !MatchTag(wav_bytes, 8u, "WAVE")) {
        return std::unexpected(NativeFormatError::InvalidHeader);
    }

    WavPcm16 out{};
    bool has_fmt = false;
    bool has_data = false;
    usize pos = 12u;
    while (static_cast<u64>(pos) + 8u <= static_cast<u64>(wav_bytes.size())) {
        const u32 chunk_size = LoadLe<u32>(wav_bytes.data() + pos + 4u);
        const u64 payload_off = static_cast<u64>(pos) + 8u;
        if (payload_off + static_cast<u64>(chunk_size) > static_cast<u64>(wav_bytes.size())) {
            return std::unexpected(NativeFormatError::Truncated);
        }
        const ByteSpan payload = wav_bytes.subspan(static_cast<usize>(payload_off), chunk_size);

        if (MatchTag(wav_bytes, pos, "fmt ")) {
            const auto res = ParseWavFmtChunk(payload, out);
            if (!res) return std::unexpected(res.error());
            has_fmt = true;
        } else if (MatchTag(wav_bytes, pos, "data")) {
            const auto res = ParseWavDataChunk(payload, out);
            if (!res) return std::unexpected(res.error());
            has_data = true;
        }
        const u64 next_pos = payload_off + static_cast<u64>(chunk_size) + static_cast<u64>(chunk_size & 1u);
        if (next_pos > static_cast<u64>(wav_bytes.size())) break;
        pos = static_cast<usize>(next_pos);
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

    const std::vector<byte> idat = WrapZlibStored(ByteSpan{scanlines});

    std::vector<byte> out;
    out.reserve(kPngSignature.size() + idat.size() + 64u);
    for (const u8 b : kPngSignature) out.push_back(byte{b});
    AppendPngChunk(out, "IHDR", ByteSpan{ihdr});
    AppendPngChunk(out, "IDAT", ByteSpan{idat});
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
