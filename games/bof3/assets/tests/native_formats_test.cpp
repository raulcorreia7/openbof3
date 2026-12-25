#include <bof3/assets/import/native_formats.hpp>
#include <engine/core/format/format.hpp>

#include <doctest/doctest.h>

using namespace bof3::assets::import;
using namespace core;

TEST_CASE("bof3::assets::import native_formats WAV PCM16 export and import round-trip") {
    WavPcm16 src{
        .sample_rate = 44100u,
        .channels = 2u,
        .samples = {0, 1200, -1200, 16384, -16384, 32767, -32768, 42},
    };

    const auto encoded = ExportWAV(src);
    REQUIRE(encoded.has_value());
    CHECK(encoded->size() == 44u + src.samples.size() * sizeof(i16));

    const auto decoded = ImportWAV(*encoded);
    REQUIRE(decoded.has_value());
    CHECK(*decoded == src);

    // Reject truncated/invalid WAV.
    CHECK(ImportWAV(ByteSpan{encoded->data(), 8u}).error() == NativeFormatError::Truncated);
}

TEST_CASE("bof3::assets::import native_formats PNG RGBA8 export and import round-trip") {
    PngImageRgba8 img{};
    img.width = 4u;
    img.height = 3u;
    img.rgba8.resize(4u * 3u * 4u);
    for (usize i = 0u; i < img.rgba8.size(); ++i) {
        img.rgba8[i] = byte{static_cast<u8>((i * 37u + 11u) & 0xFFu)};
    }

    const auto png = ExportPNG(img);
    REQUIRE(png.has_value());
    CHECK(png->size() > 32u);

    const auto restored = ImportPNG(*png);
    REQUIRE(restored.has_value());
    CHECK(*restored == img);

    // Reject non-PNG header.
    const std::array<byte, 8> bad = {byte{'N'}, byte{'O'}, byte{'P'}, byte{'E'}, byte{0}, byte{0}, byte{0}, byte{0}};
    CHECK(ImportPNG(bad).error() == NativeFormatError::InvalidHeader);
}

TEST_CASE("bof3::assets::import native_formats Content JSON and Config TOML round-trip") {
    ContentDocument doc{
        .schema_id = "bof3.items.v1",
        .version = 2u,
        .entries =
            {
                {.key = "healing_herb", .value = "Restores 50 HP"},
                {.key = "wisdom_fruit", .value = "Restores 20 AP"},
            },
    };

    const Str json_text = ExportContentJSON(doc);
    const auto restored_doc = ImportContentJSON(json_text);
    REQUIRE(restored_doc.has_value());
    CHECK(*restored_doc == doc);

    const StrView toml_src = R"(
title = "Breath of Fire III"
widescreen = true
[audio]
sample_rate = 44100
reverb = "hall"
)";
    const auto cfg = ImportConfigTOML(toml_src);
    REQUIRE(cfg.has_value());
    CHECK(cfg->Find("title") == Opt<StrView>{"Breath of Fire III"});
    CHECK(cfg->Find("widescreen") == Opt<StrView>{"true"});
    CHECK(cfg->Find("audio.sample_rate") == Opt<StrView>{"44100"});
    CHECK(cfg->Find("audio.reverb") == Opt<StrView>{"hall"});

    ConfigTable flat{};
    flat.values = {{.key = "language", .value = "en"}, {.key = "profile", .value = "default"}};
    const Str exported_toml = ExportConfigTOML(flat);
    const auto reimported = ImportConfigTOML(exported_toml);
    REQUIRE(reimported.has_value());
    CHECK(reimported->Find("language") == Opt<StrView>{"en"});
    CHECK(reimported->Find("profile") == Opt<StrView>{"default"});
}

TEST_CASE("bof3::assets::RegisterFormats registers standard engine and BOF3 WAV codecs") {
    using core::literals::operator""_id;
    core::format::Registry registry;
    bof3::assets::RegisterFormats(registry);
    CHECK(registry.HasAdapter(core::kFormatImage));
    CHECK(registry.HasAdapter("bof3.wav"_id));

    WavPcm16 src{.sample_rate = 22050u, .channels = 1u, .samples = {100, -200, 300, -400}};
    const auto encoded = ExportWAV(src);
    REQUIRE(encoded.has_value());
    const auto decoded = registry.Decode("bof3.wav"_id, ByteSpan{*encoded});
    REQUIRE(decoded.has_value());
    CHECK(decoded->format == "bof3.wav"_id);
    CHECK(decoded->bytes.size() == src.samples.size() * sizeof(i16));
}
