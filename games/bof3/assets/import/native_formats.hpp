#pragma once

// [bof3:native-formats] Source: Native C++23 JSON/TOML/PNG/WAV importers and exporters for BOF3 assets.

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <vector>

namespace core {
class FormatRegistry;
} // namespace core

namespace bof3::assets {

void RegisterFormats(core::FormatRegistry& registry);

} // namespace bof3::assets

namespace bof3::assets::import {

using ::core::byte;
using ::core::ByteSpan;
using ::core::Expected;
using ::core::i16;
using ::core::Opt;
using ::core::Str;
using ::core::StrView;
using ::core::u16;
using ::core::u32;
using ::core::u8;
using ::core::usize;

enum class NativeFormatError : u8 {
    None = 0,
    InvalidInput,
    InvalidHeader,
    UnsupportedFormat,
    Truncated,
    ParseError,
};

struct WavPcm16 {
    u32 sample_rate = 44100u;
    u16 channels = 2u;
    std::vector<i16> samples{};
    bool operator==(const WavPcm16&) const noexcept = default;
};

struct PngImageRgba8 {
    u32 width = 0u;
    u32 height = 0u;
    std::vector<byte> rgba8{};
    bool operator==(const PngImageRgba8&) const noexcept = default;
};

struct ContentEntry {
    Str key{};
    Str value{};
    bool operator==(const ContentEntry&) const noexcept = default;
};

struct ContentDocument {
    Str schema_id{};
    u32 version = 1u;
    std::vector<ContentEntry> entries{};
    bool operator==(const ContentDocument&) const noexcept = default;
};

struct ConfigTable {
    std::vector<ContentEntry> values{};

    [[nodiscard]] Opt<StrView> Find(StrView key) const noexcept;
    bool operator==(const ConfigTable&) const noexcept = default;
};

// PCM16 RIFF/WAVE export and import.
[[nodiscard]] Expected<std::vector<byte>, NativeFormatError> ExportWAV(const WavPcm16& wav);
[[nodiscard]] Expected<WavPcm16, NativeFormatError> ImportWAV(ByteSpan wav_bytes);

// RGBA8 PNG export (RFC 2083 + stored-block RFC 1950 zlib) and import (via engine::core::DecodeImage).
[[nodiscard]] Expected<std::vector<byte>, NativeFormatError> ExportPNG(const PngImageRgba8& image);
[[nodiscard]] Expected<PngImageRgba8, NativeFormatError> ImportPNG(ByteSpan png_bytes);

// Structured BOF3 content JSON export and import (via engine::core::json).
[[nodiscard]] Str ExportContentJSON(const ContentDocument& doc);
[[nodiscard]] Expected<ContentDocument, NativeFormatError> ImportContentJSON(StrView json_text);

// Flat/nested BOF3 config TOML import and export (via engine::core::toml).
[[nodiscard]] Expected<ConfigTable, NativeFormatError> ImportConfigTOML(StrView toml_text);
[[nodiscard]] Str ExportConfigTOML(const ConfigTable& cfg);

} // namespace bof3::assets::import
