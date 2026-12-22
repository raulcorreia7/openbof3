#include <engine/base/arena.hpp>
#include <engine/base/format_adapters.hpp>
#include <engine/base/profile.hpp>
#include <engine/base/tlsf_pool.hpp>

#include <array>
#include <cstring>
#include <doctest/doctest.h>
#include <limits>
#include <vector>

namespace {

using namespace core;

TEST_CASE("format_adapters: test_tlsf_pool_and_purge") {
    ENGINE_PROFILE_ZONE_NAMED("test_tlsf_pool");

    TLSFPool pool{usize{256} * 1024};
    REQUIRE_MESSAGE((pool.live_blocks() == 0 && pool.used_bytes() == 0), "initial TLSFPool state wrong");

    std::vector<void*> ptrs;
    for (usize i = 0; i < 64; ++i) {
        const usize sz = 64u + (i % 17u) * 128u;
        void* p = pool.alloc(sz, 16);
        REQUIRE_MESSAGE(p != nullptr, "TLSFPool alloc failed");
        std::memset(p, static_cast<int>(i & 0xFFu), sz);
        ptrs.push_back(p);
    }
    REQUIRE_MESSAGE((pool.live_blocks() == 64u && pool.used_bytes() > 0), "TLSFPool live block count mismatch");

    // Free alternating blocks to exercise coalescing in both directions
    for (usize i = 0; i < ptrs.size(); i += 2) pool.free(ptrs[i]);
    for (usize i = 1; i < ptrs.size(); i += 2) pool.free(ptrs[i]);
    REQUIRE_MESSAGE((pool.live_blocks() == 0u && pool.used_bytes() == 0u), "TLSFPool did not reclaim all blocks");

    // After full coalescing, a single large allocation must succeed
    void* big = pool.alloc(usize{200} * 1024, 16);
    REQUIRE_MESSAGE(big != nullptr, "TLSFPool coalesced large alloc failed");
    pool.free(big);

    // Tier-5 purge hook smoke test
    void* heap_p = engine_alloc(1024, 64);
    REQUIRE_MESSAGE(heap_p != nullptr, "engine_alloc failed");
    engine_free(heap_p);
    engine_purge_memory();
}

constexpr u8 kRed1x1Png[] = {
    0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00,
    0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x08, 0x06, 0x00, 0x00, 0x00, 0x1F, 0x15, 0xC4, 0x89, 0x00, 0x00, 0x00,
    0x0D, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9C, 0x63, 0xF8, 0xCF, 0xC0, 0xF0, 0x1F, 0x00, 0x05, 0x00, 0x01, 0xFF,
    0x89, 0x99, 0x3D, 0x1D, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82,
};

ByteSpan model_bytes(StrView json) {
    return {reinterpret_cast<const byte*>(json.data()), json.size()};
}

TEST_CASE("format_adapters: glTF dependencies, texture extensions and material bindings") {
    constexpr StrView json = R"({
        "asset":{"version":"2.0"},
        "extensionsUsed":["EXT_texture_webp"],
        "images":[{"uri":"textures/Red%20pixel.png"},
                  {"uri":"data:image/webp;base64,UklGRjwAAABXRUJQVlA4IDAAAADQAQCdASoBAAEAAgA0JaACdLoB+AADsAD+8MQL/yC5YXXI1/8gP+QH/ID/+PIAAAA="}],
        "textures":[{"source":0},{"source":0},{"source":0,"extensions":{"EXT_texture_webp":{"source":1}}}],
        "materials":[{"pbrMetallicRoughness":{"baseColorTexture":{"index":2}},"normalTexture":{"index":0}}]
    })";
    const auto missing = decode_gltf_textures(model_bytes(json));
    REQUIRE_FALSE(missing);
    CHECK(missing.error() == AssetError::VFSError);
    usize reads = 0;
    const auto loaded = decode_gltf_textures(model_bytes(json), [&](StrView path) {
        ++reads;
        CHECK(path == "textures/red pixel.png");
        const auto png = std::as_bytes(std::span{kRed1x1Png});
        return std::vector<byte>(png.begin(), png.end());
    });
    REQUIRE(loaded);
    CHECK(reads == 1);
    REQUIRE(loaded->textures.size() == 3);
    CHECK(loaded->textures[0] == loaded->textures[1]);
    CHECK(loaded->textures[2]->format == kFormatWebp);
    const auto image = std::static_pointer_cast<const DecodedImage>(loaded->textures[2]->custom);
    REQUIRE(image);
    CHECK(image->rgba8.size() == 4);
    REQUIRE(loaded->materials.size() == 1);
    CHECK(loaded->materials[0].base_color == 2);
    CHECK(loaded->materials[0].normal == 0);
    CHECK_FALSE(loaded->materials[0].emissive);

    const auto view = model_bytes(R"({"asset":{"version":"2.0"},"buffers":[{"uri":"data.bin","byteLength":74}],
        "bufferViews":[{"buffer":0,"byteOffset":4,"byteLength":70}],
        "images":[{"bufferView":0,"mimeType":"image/png"}],"textures":[{"source":0}]})");
    const auto from_buffer = decode_gltf_textures(view, [](StrView path) {
        CHECK(path == "data.bin");
        std::vector<byte> buffer(4);
        const auto png = std::as_bytes(std::span{kRed1x1Png});
        buffer.insert(buffer.end(), png.begin(), png.end());
        return buffer;
    });
    REQUIRE(from_buffer);
    CHECK(from_buffer->textures.size() == 1);
    CHECK_FALSE(decode_gltf_textures(view, [](StrView) { return std::vector<byte>(73); }));

    FormatAdapterRegistry reg;
    register_standard_format_adapters(reg);
    for (const StrView invalid :
         {R"({"asset":{"version":"1.0"}})", R"({"asset":{"version":"2.0"},"images":[{"uri":"%2e%2e/other.png"}]})",
          R"({"asset":{"version":"2.0"},"buffers":[{"uri":"https://host/file.bin","byteLength":4}]})",
          R"({"asset":{"version":"2.0"},"textures":[{"extensions":{"EXT_texture_webp":{}}}]})",
          R"({"asset":{"version":"2.0"},"images":[{"uri":"a.png"}],"textures":[{"source":1}]})",
          R"({"asset":{"version":"2.0"},"buffers":[{"byteLength":100}]})"}) {
        CHECK_FALSE(reg.decode(kFormatGltf, model_bytes(invalid)));
    }
    CHECK_FALSE(decode_gltf_textures(model_bytes(R"({"asset":{"version":"2.0"},
        "images":[{"uri":"data:image/png;base64,AAAA"}],"textures":[{"source":0}]})")));
}

TEST_CASE("format_adapters: test_standard_format_adapters") {
    FormatAdapterRegistry reg;
    register_standard_format_adapters(reg);

    // 1. Valid 1x1 red RGBA PNG (70 bytes) — decoded via Wuffs memory-safe PNG decoder
    CHECK(StrView(media::image_decoder_backend_name()) == "wuffs");
    auto png_res = reg.decode(kFormatPng, ByteSpan{reinterpret_cast<const byte*>(kRed1x1Png), sizeof(kRed1x1Png)});
    REQUIRE_MESSAGE(png_res.has_value(), "PNG decode failed");
    auto png_img = std::static_pointer_cast<const DecodedImage>(png_res->custom);
    REQUIRE_MESSAGE((png_img && png_img->width == 1u && png_img->height == 1u && png_img->rgba8.size() == 4u &&
                     png_img->rgba8[0] == byte{0xFF} && png_img->rgba8[3] == byte{0xFF}),
                    "PNG decoded pixels mismatch");

    // 2. Valid KTX2 header + RGBA8 level-0 pixel payload (VkFormat 37 = R8G8B8A8_UNORM)
    std::vector<u8> ktx2(80u + 24u + 16u, 0u);
    static constexpr u8 kKtx2Magic[12] = {0xAB, 0x4B, 0x54, 0x58, 0x20, 0x32, 0x30, 0xBB, 0x0D, 0x0A, 0x1A, 0x0A};
    std::memcpy(ktx2.data(), kKtx2Magic, 12);
    const u32 vk_rgba8 = 37u;
    const u32 w = 2u;
    const u32 h = 2u;
    const u32 mips = 1u;
    std::memcpy(ktx2.data() + 12, &vk_rgba8, 4);
    std::memcpy(ktx2.data() + 20, &w, 4);
    std::memcpy(ktx2.data() + 24, &h, 4);
    std::memcpy(ktx2.data() + 40, &mips, 4);
    const u64 lvl_off = 104u;
    const u64 lvl_len = 16u;
    std::memcpy(ktx2.data() + 80, &lvl_off, 8);
    std::memcpy(ktx2.data() + 88, &lvl_len, 8);
    std::memcpy(ktx2.data() + 96, &lvl_len, 8);
    ktx2[104] = 0x11u;
    ktx2[105] = 0x22u;
    ktx2[106] = 0x33u;
    ktx2[107] = 0xFFu;
    auto ktx_res = reg.decode(kFormatKtx2, ByteSpan{reinterpret_cast<const byte*>(ktx2.data()), ktx2.size()});
    REQUIRE_MESSAGE(ktx_res.has_value(), "KTX2 decode failed");
    auto ktx_hdr = std::static_pointer_cast<const DecodedKTX2Header>(ktx_res->custom);
    REQUIRE_MESSAGE((ktx_hdr && ktx_hdr->pixel_width == 2u && ktx_hdr->pixel_height == 2u &&
                     ktx_hdr->level_count == 1u && ktx_hdr->rgba8_level0.size() == 16u &&
                     ktx_hdr->rgba8_level0[0] == byte{0x11} && ktx_hdr->rgba8_level0[3] == byte{0xFF}),
                    "KTX2 header/level0 mismatch");

    const ByteSpan container{reinterpret_cast<const byte*>(ktx2.data()), ktx2.size()};
    const auto textures = decode_gltf_textures(model_bytes(R"({"asset":{"version":"2.0"},
        "extensionsUsed":["KHR_texture_basisu"], "images":[{"uri":"color.ktx2"}],
        "textures":[{"extensions":{"KHR_texture_basisu":{"source":0}}}]})"),
                                               [&](StrView path) {
                                                   CHECK(path == "color.ktx2");
                                                   return std::vector<byte>(container.begin(), container.end());
                                               });
    REQUIRE(textures);
    REQUIRE(textures->textures.size() == 1);
    CHECK(textures->textures.front()->format == kFormatKtx2);
    CHECK_FALSE(reg.decode(kFormatKtx2, container.first(80)));
    ktx2[88] = 15;
    CHECK_FALSE(reg.decode(kFormatKtx2, container));
    std::memset(ktx2.data() + 80, 0xff, 8);
    CHECK_FALSE(reg.decode(kFormatKtx2, container));

    // 3. Minimal valid glTF 2.0 JSON via cgltf
    const Str minimal_gltf = R"({"asset":{"version":"2.0"},"nodes":[{"name":"root"}],"meshes":[{"primitives":[]}]})";
    auto gltf_res =
        reg.decode(kFormatGltf, ByteSpan{reinterpret_cast<const byte*>(minimal_gltf.data()), minimal_gltf.size()});
    REQUIRE_MESSAGE(gltf_res.has_value(), "glTF cgltf decode failed");
    auto model = std::static_pointer_cast<const DecodedModelSummary>(gltf_res->custom);
    REQUIRE_MESSAGE((model && model->mesh_count == 1u && model->node_count == 1u), "glTF summary mismatch");

    // 4. CSV decode
    const Str csv_text = "id,name,cost\n1,Herb,8\n2,Vitamin,50\n";
    auto csv_res = reg.decode(kFormatCsv, ByteSpan{reinterpret_cast<const byte*>(csv_text.data()), csv_text.size()});
    REQUIRE_MESSAGE(csv_res.has_value(), "CSV decode failed");
    auto csv = std::static_pointer_cast<const DecodedCSV>(csv_res->custom);
    REQUIRE_MESSAGE((csv && csv->rows.size() == 3u && csv->rows[1][1] == "Herb" && csv->rows[2][2] == "50"),
                    "CSV rows mismatch");

    // 5. WebM (AV1+Opus via dav1d+libopus) adapter registered & opens valid WebM header, rejects garbage
    const Str junk = "not_a_webm_stream";
    auto webm_bad = reg.decode(kFormatWebm, ByteSpan{reinterpret_cast<const byte*>(junk.data()), junk.size()});
    REQUIRE_MESSAGE(!webm_bad.has_value(), "invalid WebM stream should fail cleanly");

    // Minimal valid EBML + Segment + Tracks(V_AV1 320x240 + A_OPUS 48kHz stereo) container
    static constexpr u8 kMinimalWebm[] = {
        // EBML header (ID 0x1A45DFA3, size 5 -> 0x85)
        0x1A,
        0x45,
        0xDF,
        0xA3,
        0x85,
        0x42,
        0x82,
        0x82,
        'w',
        'm',
        // Segment (ID 0x18538067, unknown size 0xFF)
        0x18,
        0x53,
        0x80,
        0x67,
        0xFF,
        // Tracks (ID 0x1654AE6B, size 0x2F -> 0xAF)
        0x16,
        0x54,
        0xAE,
        0x6B,
        0xAF,
        // TrackEntry #1 (AV1): ID 0xAE, size 0x1B (0x9B)
        0xAE,
        0x9B,
        0xD7,
        0x81,
        0x01, // TrackNumber = 1 (3B)
        0x86,
        0x85,
        'V',
        '_',
        'A',
        'V',
        '1', // CodecID = "V_AV1" (7B)
        0xE0,
        0x88, // Video (10B total)
        0xB0,
        0x82,
        0x01,
        0x40, // PixelWidth = 320
        0xBA,
        0x82,
        0x00,
        0xF0, // PixelHeight = 240
        0x23,
        0xE3,
        0x83,
        0x83,
        0x01,
        0xF4,
        0x00, // DefaultDuration (7B)
        // TrackEntry #2 (Opus): ID 0xAE, size 0x10 (0x90)
        0xAE,
        0x90,
        0xD7,
        0x81,
        0x02, // TrackNumber = 2 (3B)
        0x86,
        0x86,
        'A',
        '_',
        'O',
        'P',
        'U',
        'S', // CodecID = "A_OPUS" (8B)
        0xE1,
        0x83, // Audio (5B total)
        0x9F,
        0x81,
        0x02, // Channels = 2
    };
    auto webm_mv =
        media::open_webm_av1_movie(ByteSpan{reinterpret_cast<const byte*>(kMinimalWebm), sizeof(kMinimalWebm)});
    REQUIRE_MESSAGE(webm_mv.has_value(), "valid WebM AV1+Opus header failed to open");
    CHECK((*webm_mv)->codec() == media::MovieCodec::Av1Webm);
    CHECK((*webm_mv)->width() == 320u);
    CHECK((*webm_mv)->height() == 240u);
    CHECK((*webm_mv)->audio_sample_rate() == 48000u);
    CHECK((*webm_mv)->audio_channels() == 2u);
    CHECK(StrView(media::ktx2_decoder_backend_name()) == "builtin");
}

namespace {

u32 test_crc32(const u8* data, usize len) noexcept {
    u32 crc = 0xFFFFFFFFu;
    for (usize i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc & 1u) != 0u ? ((crc >> 1u) ^ 0xEDB88320u) : (crc >> 1u);
        }
    }
    return ~crc;
}

std::vector<byte> make_png_header_only(u32 width, u32 height) {
    std::vector<u8> out = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};
    auto push_be32 = [&](u32 v) {
        out.push_back(static_cast<u8>((v >> 24u) & 0xFFu));
        out.push_back(static_cast<u8>((v >> 16u) & 0xFFu));
        out.push_back(static_cast<u8>((v >> 8u) & 0xFFu));
        out.push_back(static_cast<u8>(v & 0xFFu));
    };
    // IHDR chunk (13 bytes)
    push_be32(13u);
    const usize ihdr_type_off = out.size();
    out.insert(out.end(), {'I', 'H', 'D', 'R'});
    push_be32(width);
    push_be32(height);
    out.insert(out.end(), {8u, 6u, 0u, 0u, 0u}); // 8-bit RGBA
    push_be32(test_crc32(out.data() + ihdr_type_off, 17u));
    // IEND chunk
    push_be32(0u);
    const usize iend_type_off = out.size();
    out.insert(out.end(), {'I', 'E', 'N', 'D'});
    push_be32(test_crc32(out.data() + iend_type_off, 4u));

    std::vector<byte> bytes(out.size());
    std::memcpy(bytes.data(), out.data(), out.size());
    return bytes;
}

} // namespace

TEST_CASE("format_adapters: rejects_oversized_and_malicious_png") {
    FormatAdapterRegistry reg;
    register_standard_format_adapters(reg);

    // Exceeds per-axis dimension cap (> 16384)
    const auto huge_dim = make_png_header_only(20000u, 20000u);
    const auto res_dim = reg.decode(kFormatPng, ByteSpan{huge_dim});
    CHECK(!res_dim.has_value());
    CHECK(res_dim.error() == AssetError::DecodeFailed);

    // Within per-axis cap (16384x16384) but exceeds total pixel cap (268M > 64M pixels)
    const auto huge_pixels = make_png_header_only(16384u, 16384u);
    const auto res_pixels = reg.decode(kFormatPng, ByteSpan{huge_pixels});
    CHECK(!res_pixels.has_value());
    CHECK(res_pixels.error() == AssetError::DecodeFailed);

    // Zero dimension header
    const auto zero_dim = make_png_header_only(0u, 16u);
    const auto res_zero = reg.decode(kFormatPng, ByteSpan{zero_dim});
    CHECK(!res_zero.has_value());
    CHECK(res_zero.error() == AssetError::DecodeFailed);

    // Corrupt PNG payload with valid signature must fail and never fall through
    static constexpr u8 kCorruptPng[] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0xDE, 0xAD, 0xBE, 0xEF};
    const auto res_corrupt =
        reg.decode(kFormatPng, ByteSpan{reinterpret_cast<const byte*>(kCorruptPng), sizeof(kCorruptPng)});
    CHECK(!res_corrupt.has_value());
    CHECK(res_corrupt.error() == AssetError::DecodeFailed);
}

TEST_CASE("format_adapters: wuffs_multi_format_and_guarded_stb_fallback") {
    FormatAdapterRegistry reg;
    register_standard_format_adapters(reg);

    // 1. 1x1 JPEG (red, ~255,0,0,255) via Wuffs JPEG decoder
    static constexpr u8 kRed1x1Jpeg[] = {
        0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x10, 0x4A, 0x46, 0x49, 0x46, 0x00, 0x01, 0x01, 0x00, 0x00, 0x01, 0x00, 0x01,
        0x00, 0x00, 0xFF, 0xDB, 0x00, 0x43, 0x00, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
        0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
        0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
        0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0xFF,
        0xDB, 0x00, 0x43, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
        0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
        0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01,
        0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0xFF, 0xC0, 0x00, 0x11,
        0x08, 0x00, 0x01, 0x00, 0x01, 0x03, 0x01, 0x22, 0x00, 0x02, 0x11, 0x01, 0x03, 0x11, 0x01, 0xFF, 0xC4, 0x00,
        0x1F, 0x00, 0x00, 0x01, 0x05, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0xFF, 0xC4, 0x00, 0xB5, 0x10, 0x00,
        0x02, 0x01, 0x03, 0x03, 0x02, 0x04, 0x03, 0x05, 0x05, 0x04, 0x04, 0x00, 0x00, 0x01, 0x7D, 0x01, 0x02, 0x03,
        0x00, 0x04, 0x11, 0x05, 0x12, 0x21, 0x31, 0x41, 0x06, 0x13, 0x51, 0x61, 0x07, 0x22, 0x71, 0x14, 0x32, 0x81,
        0x91, 0xA1, 0x08, 0x23, 0x42, 0xB1, 0xC1, 0x15, 0x52, 0xD1, 0xF0, 0x24, 0x33, 0x62, 0x72, 0x82, 0x09, 0x0A,
        0x16, 0x17, 0x18, 0x19, 0x1A, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2A, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3A,
        0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4A, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5A, 0x63, 0x64,
        0x65, 0x66, 0x67, 0x68, 0x69, 0x6A, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7A, 0x83, 0x84, 0x85, 0x86,
        0x87, 0x88, 0x89, 0x8A, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9A, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6,
        0xA7, 0xA8, 0xA9, 0xAA, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7, 0xB8, 0xB9, 0xBA, 0xC2, 0xC3, 0xC4, 0xC5, 0xC6,
        0xC7, 0xC8, 0xC9, 0xCA, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6, 0xD7, 0xD8, 0xD9, 0xDA, 0xE1, 0xE2, 0xE3, 0xE4, 0xE5,
        0xE6, 0xE7, 0xE8, 0xE9, 0xEA, 0xF1, 0xF2, 0xF3, 0xF4, 0xF5, 0xF6, 0xF7, 0xF8, 0xF9, 0xFA, 0xFF, 0xC4, 0x00,
        0x1F, 0x01, 0x00, 0x03, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0xFF, 0xC4, 0x00, 0xB5, 0x11, 0x00,
        0x02, 0x01, 0x02, 0x04, 0x04, 0x03, 0x04, 0x07, 0x05, 0x04, 0x04, 0x00, 0x01, 0x02, 0x77, 0x00, 0x01, 0x02,
        0x03, 0x11, 0x04, 0x05, 0x21, 0x31, 0x06, 0x12, 0x41, 0x51, 0x07, 0x61, 0x71, 0x13, 0x22, 0x32, 0x81, 0x08,
        0x14, 0x42, 0x91, 0xA1, 0xB1, 0xC1, 0x09, 0x23, 0x33, 0x52, 0xF0, 0x15, 0x62, 0x72, 0xD1, 0x0A, 0x16, 0x24,
        0x34, 0xE1, 0x25, 0xF1, 0x17, 0x18, 0x19, 0x1A, 0x26, 0x27, 0x28, 0x29, 0x2A, 0x35, 0x36, 0x37, 0x38, 0x39,
        0x3A, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49, 0x4A, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5A, 0x63,
        0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6A, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7A, 0x82, 0x83, 0x84,
        0x85, 0x86, 0x87, 0x88, 0x89, 0x8A, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9A, 0xA2, 0xA3, 0xA4,
        0xA5, 0xA6, 0xA7, 0xA8, 0xA9, 0xAA, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7, 0xB8, 0xB9, 0xBA, 0xC2, 0xC3, 0xC4,
        0xC5, 0xC6, 0xC7, 0xC8, 0xC9, 0xCA, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6, 0xD7, 0xD8, 0xD9, 0xDA, 0xE2, 0xE3, 0xE4,
        0xE5, 0xE6, 0xE7, 0xE8, 0xE9, 0xEA, 0xF2, 0xF3, 0xF4, 0xF5, 0xF6, 0xF7, 0xF8, 0xF9, 0xFA, 0xFF, 0xDA, 0x00,
        0x0C, 0x03, 0x01, 0x00, 0x02, 0x11, 0x03, 0x11, 0x00, 0x3F, 0x00, 0xFC, 0x5F, 0xA2, 0x8A, 0x2B, 0xFC, 0xA7,
        0x3F, 0xEF, 0xE0, 0xFF, 0xD9,
    };
    {
        auto res = reg.decode(kFormatJpeg, ByteSpan{reinterpret_cast<const byte*>(kRed1x1Jpeg), sizeof(kRed1x1Jpeg)});
        REQUIRE_MESSAGE(res.has_value(), "JPEG Wuffs decode failed");
        auto img = std::static_pointer_cast<const DecodedImage>(res->custom);
        REQUIRE((img && img->width == 1u && img->height == 1u && img->rgba8.size() == 4u));
        CHECK(static_cast<u8>(img->rgba8[0]) > 240u);
        CHECK(static_cast<u8>(img->rgba8[1]) < 15u);
        CHECK(static_cast<u8>(img->rgba8[2]) < 15u);
        CHECK(img->rgba8[3] == byte{0xFF});
    }

    // 2. 1x1 BMP (green: 0,255,0,255) via Wuffs BMP decoder
    static constexpr u8 kGreen1x1Bmp[] = {
        0x42, 0x4D, 0x3A, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x36, 0x00, 0x00, 0x00, 0x28,
        0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x00, 0x18, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0xC4, 0x0E, 0x00, 0x00, 0xC4, 0x0E, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0x00, 0x00,
    };
    {
        auto res = reg.decode(kFormatBmp, ByteSpan{reinterpret_cast<const byte*>(kGreen1x1Bmp), sizeof(kGreen1x1Bmp)});
        REQUIRE_MESSAGE(res.has_value(), "BMP Wuffs decode failed");
        auto img = std::static_pointer_cast<const DecodedImage>(res->custom);
        REQUIRE((img && img->width == 1u && img->height == 1u && img->rgba8.size() == 4u));
        CHECK(img->rgba8[0] == byte{0x00});
        CHECK(img->rgba8[1] == byte{0xFF});
        CHECK(img->rgba8[2] == byte{0x00});
        CHECK(img->rgba8[3] == byte{0xFF});
    }

    // 3. 1x1 GIF (blue: 0,0,255,255) via Wuffs GIF decoder
    static constexpr u8 kBlue1x1Gif[] = {
        0x47, 0x49, 0x46, 0x38, 0x37, 0x61, 0x01, 0x00, 0x01, 0x00, 0x81, 0x00, 0x00, 0x00, 0x00,
        0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x2C, 0x00, 0x00, 0x00, 0x00,
        0x01, 0x00, 0x01, 0x00, 0x00, 0x08, 0x04, 0x00, 0x01, 0x04, 0x04, 0x00, 0x3B,
    };
    {
        auto res = reg.decode(kFormatGif, ByteSpan{reinterpret_cast<const byte*>(kBlue1x1Gif), sizeof(kBlue1x1Gif)});
        REQUIRE_MESSAGE(res.has_value(), "GIF Wuffs decode failed");
        auto img = std::static_pointer_cast<const DecodedImage>(res->custom);
        REQUIRE((img && img->width == 1u && img->height == 1u && img->rgba8.size() == 4u));
        CHECK(img->rgba8[0] == byte{0x00});
        CHECK(img->rgba8[1] == byte{0x00});
        CHECK(img->rgba8[2] == byte{0xFF});
        CHECK(img->rgba8[3] == byte{0xFF});
    }

    // 4. 1x1 TGA (yellow: 255,255,0,255) via Wuffs TARGA decoder
    static constexpr u8 kYellow1x1Tga[] = {
        0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00,
        0x18, 0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x54, 0x52, 0x55,
        0x45, 0x56, 0x49, 0x53, 0x49, 0x4F, 0x4E, 0x2D, 0x58, 0x46, 0x49, 0x4C, 0x45, 0x2E, 0x00,
    };
    {
        auto res =
            reg.decode(kFormatTga, ByteSpan{reinterpret_cast<const byte*>(kYellow1x1Tga), sizeof(kYellow1x1Tga)});
        REQUIRE_MESSAGE(res.has_value(), "TGA Wuffs decode failed");
        auto img = std::static_pointer_cast<const DecodedImage>(res->custom);
        REQUIRE((img && img->width == 1u && img->height == 1u && img->rgba8.size() == 4u));
        CHECK(img->rgba8[0] == byte{0xFF});
        CHECK(img->rgba8[1] == byte{0xFF});
        CHECK(img->rgba8[2] == byte{0x00});
        CHECK(img->rgba8[3] == byte{0xFF});
    }

    // 5. 1x1 WebP lossless VP8L (green: 0,255,0,255) via Wuffs WebP decoder
    static constexpr u8 kGreen1x1Webp[] = {
        0x52, 0x49, 0x46, 0x46, 0x1C, 0x00, 0x00, 0x00, 0x57, 0x45, 0x42, 0x50, 0x56, 0x50, 0x38, 0x4C, 0x0F, 0x00,
        0x00, 0x00, 0x2F, 0x00, 0x00, 0x00, 0x00, 0x07, 0xD0, 0xFF, 0x88, 0xFE, 0x07, 0x22, 0xA2, 0xFF, 0x01, 0x00,
    };
    {
        auto res =
            reg.decode(kFormatWebp, ByteSpan{reinterpret_cast<const byte*>(kGreen1x1Webp), sizeof(kGreen1x1Webp)});
        REQUIRE_MESSAGE(res.has_value(), "WebP Wuffs decode failed");
        auto img = std::static_pointer_cast<const DecodedImage>(res->custom);
        REQUIRE((img && img->width == 1u && img->height == 1u && img->rgba8.size() == 4u));
        CHECK(img->rgba8[0] == byte{0x00});
        CHECK(img->rgba8[1] == byte{0xFF});
        CHECK(img->rgba8[2] == byte{0x00});
        CHECK(img->rgba8[3] == byte{0xFF});
    }

    // 6. 1x1 QOI (0x11, 0x22, 0x33, 0xCC) via Wuffs QOI decoder
    static constexpr u8 kPixel1x1Qoi[] = {
        0x71, 0x6F, 0x69, 0x66, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x04, 0x00,
        0xFF, 0x11, 0x22, 0x33, 0xCC, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01,
    };
    {
        auto res = reg.decode(kFormatQoi, ByteSpan{reinterpret_cast<const byte*>(kPixel1x1Qoi), sizeof(kPixel1x1Qoi)});
        REQUIRE_MESSAGE(res.has_value(), "QOI Wuffs decode failed");
        auto img = std::static_pointer_cast<const DecodedImage>(res->custom);
        REQUIRE((img && img->width == 1u && img->height == 1u && img->rgba8.size() == 4u));
        CHECK(img->rgba8[0] == byte{0x11});
        CHECK(img->rgba8[1] == byte{0x22});
        CHECK(img->rgba8[2] == byte{0x33});
        CHECK(img->rgba8[3] == byte{0xCC});
    }

    // 7. Exotic format not handled by Wuffs (binary PPM P6) -> strictly guarded stb_image fallback
    static constexpr u8 kExotic1x1Ppm[] = {'P', '6', '\n', '1', ' ', '1', '\n', '2', '5', '5', '\n', 0x12, 0x34, 0x56};
    {
        auto res =
            reg.decode(kFormatImage, ByteSpan{reinterpret_cast<const byte*>(kExotic1x1Ppm), sizeof(kExotic1x1Ppm)});
        REQUIRE_MESSAGE(res.has_value(), "Exotic PPM fallback via guarded stb_image failed");
        auto img = std::static_pointer_cast<const DecodedImage>(res->custom);
        REQUIRE((img && img->width == 1u && img->height == 1u && img->rgba8.size() == 4u));
        CHECK(img->rgba8[0] == byte{0x12});
        CHECK(img->rgba8[1] == byte{0x34});
        CHECK(img->rgba8[2] == byte{0x56});
        CHECK(img->rgba8[3] == byte{0xFF});
    }

    // 8. Guarded stb_image fallback rejects oversized exotic images BEFORE stbi_load_from_memory
    static constexpr u8 kOversizedPpmDim[] = {
        'P', '6', '\n', '2', '0', '0', '0', '0', ' ', '2', '0', '0', '0', '0', '\n', '2', '5', '5', '\n', 0, 0, 0,
    };
    const auto res_ppm_dim =
        reg.decode(kFormatImage, ByteSpan{reinterpret_cast<const byte*>(kOversizedPpmDim), sizeof(kOversizedPpmDim)});
    CHECK(!res_ppm_dim.has_value());
    CHECK(res_ppm_dim.error() == AssetError::DecodeFailed);

    static constexpr u8 kOversizedPpmPx[] = {
        'P', '6', '\n', '1', '6', '3', '8', '4', ' ', '1', '6', '3', '8', '4', '\n', '2', '5', '5', '\n', 0, 0, 0,
    };
    const auto res_ppm_px =
        reg.decode(kFormatImage, ByteSpan{reinterpret_cast<const byte*>(kOversizedPpmPx), sizeof(kOversizedPpmPx)});
    CHECK(!res_ppm_px.has_value());
    CHECK(res_ppm_px.error() == AssetError::DecodeFailed);
}

std::vector<u8> make_ktx2_image(u32 vk_format, u32 width, u32 height, u32 level_count,
                                const std::vector<std::vector<u8>>& level_data, u32 supercompression_scheme = 0u,
                                const std::vector<u64>& uncompressed_lengths = {}) {
    static constexpr u8 kKtx2Magic[12] = {0xAB, 0x4B, 0x54, 0x58, 0x20, 0x32, 0x30, 0xBB, 0x0D, 0x0A, 0x1A, 0x0A};
    const u32 entries = level_count == 0u ? 1u : level_count;
    const usize table_end = 80u + static_cast<usize>(entries) * 24u;
    std::vector<u8> out(table_end, 0u);
    std::memcpy(out.data(), kKtx2Magic, sizeof(kKtx2Magic));

    auto put_u32 = [&](usize off, u32 value) { std::memcpy(out.data() + off, &value, sizeof(value)); };
    auto put_u64 = [&](usize off, u64 value) { std::memcpy(out.data() + off, &value, sizeof(value)); };
    put_u32(12u, vk_format);
    put_u32(20u, width);
    put_u32(24u, height);
    put_u32(40u, level_count);
    put_u32(44u, supercompression_scheme);

    usize payload_offset = table_end;
    for (u32 i = 0; i < entries; ++i) {
        const auto& data = level_data[i];
        const usize entry = 80u + static_cast<usize>(i) * 24u;
        put_u64(entry, payload_offset);
        put_u64(entry + 8u, data.size());
        const u64 uncompressed = i < uncompressed_lengths.size() ? uncompressed_lengths[i] : data.size();
        put_u64(entry + 16u, uncompressed);
        out.insert(out.end(), data.begin(), data.end());
        payload_offset += data.size();
    }
    return out;
}

TEST_CASE("format_adapters: ktx2_uncompressed_color_formats_channel_order") {
    FormatAdapterRegistry reg;
    register_standard_format_adapters(reg);

    struct FormatCase {
        u32 vk_format;
        u8 channels;
        bool bgr;
    };
    constexpr FormatCase cases[] = {
        {9u, 1u, false}, {15u, 1u, false}, {16u, 2u, false}, {22u, 2u, false}, {23u, 3u, false}, {29u, 3u, false},
        {30u, 3u, true}, {36u, 3u, true},  {37u, 4u, false}, {43u, 4u, false}, {44u, 4u, true},  {50u, 4u, true},
    };

    for (const FormatCase& tc : cases) {
        std::vector<u8> source(2u * tc.channels);
        for (u32 px = 0; px < 2u; ++px) {
            for (u32 ch = 0; ch < tc.channels; ++ch) {
                source[px * tc.channels + ch] = static_cast<u8>(0x10u * px + ch + 1u);
            }
        }
        const auto ktx2 = make_ktx2_image(tc.vk_format, 2u, 1u, 1u, {source});
        const ByteSpan span{reinterpret_cast<const byte*>(ktx2.data()), ktx2.size()};
        const auto res = reg.decode(kFormatKtx2, span);
        REQUIRE_MESSAGE(res.has_value(), "KTX2 format " << tc.vk_format << " decode failed");
        const auto hdr = std::static_pointer_cast<const DecodedKTX2Header>(res->custom);
        REQUIRE(hdr);
        REQUIRE_MESSAGE(hdr->rgba8_level0.size() == 8u, "KTX2 format " << tc.vk_format << " RGBA8 size mismatch");

        for (u32 px = 0; px < 2u; ++px) {
            const u8* p = source.data() + px * tc.channels;
            u8 r = p[0];
            const u8 g = tc.channels >= 2u ? p[1] : 0u;
            u8 b = tc.channels >= 3u ? p[2] : 0u;
            const u8 a = tc.channels == 4u ? p[3] : 0xFFu;
            if (tc.bgr) std::swap(r, b);
            CHECK(hdr->rgba8_level0[px * 4u + 0u] == static_cast<byte>(r));
            CHECK(hdr->rgba8_level0[px * 4u + 1u] == static_cast<byte>(g));
            CHECK(hdr->rgba8_level0[px * 4u + 2u] == static_cast<byte>(b));
            CHECK(hdr->rgba8_level0[px * 4u + 3u] == static_cast<byte>(a));
        }
    }
}

TEST_CASE("format_adapters: ktx2_mip_size_validation_and_bounds") {
    FormatAdapterRegistry reg;
    register_standard_format_adapters(reg);
    auto span = [](const std::vector<u8>& bytes) {
        return ByteSpan{reinterpret_cast<const byte*>(bytes.data()), bytes.size()};
    };

    // 2x2 RGB8 with two tightly packed mips: 12 bytes then 3 bytes.
    const std::vector<std::vector<u8>> mip_data = {
        {0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u, 11u},
        {0xAAu, 0xBBu, 0xCCu},
    };
    auto ktx2 = make_ktx2_image(23u, 2u, 2u, 2u, mip_data);
    auto res = reg.decode(kFormatKtx2, span(ktx2));
    REQUIRE(res);
    auto hdr = std::static_pointer_cast<const DecodedKTX2Header>(res->custom);
    REQUIRE((hdr && hdr->levels.size() == 2u && hdr->levels[1].byte_length == 3u));
    REQUIRE(hdr->rgba8_level0.size() == 16u);
    CHECK(hdr->rgba8_level0[0] == byte{0x00});
    CHECK(hdr->rgba8_level0[2] == byte{0x02});
    CHECK(hdr->rgba8_level0[3] == byte{0xFF});

    // Non-tight level sizes and mismatched uncompressed lengths are rejected for every mip.
    auto wrong_uncompressed = make_ktx2_image(23u, 2u, 2u, 2u, mip_data, 0u, {12u, 4u});
    CHECK_FALSE(reg.decode(kFormatKtx2, span(wrong_uncompressed)));

    auto wrong_mip_length = ktx2;
    const u64 bad_length = 4u;
    std::memcpy(wrong_mip_length.data() + 80u + 24u + 8u, &bad_length, sizeof(bad_length));
    CHECK_FALSE(reg.decode(kFormatKtx2, span(wrong_mip_length)));

    // level_count beyond the mip chain defined by the dimensions is rejected.
    auto too_many_mips = make_ktx2_image(23u, 2u, 2u, 3u, {mip_data[0], mip_data[1], mip_data[1]});
    CHECK_FALSE(reg.decode(kFormatKtx2, span(too_many_mips)));

    // Strict payload bounds: truncated, overlapping the level table, zero length, and out of range.
    auto truncated = ktx2;
    truncated.pop_back();
    CHECK_FALSE(reg.decode(kFormatKtx2, span(truncated)));

    auto overlaps_table = ktx2;
    const u64 bad_offset = 96u;
    std::memcpy(overlaps_table.data() + 80u, &bad_offset, sizeof(bad_offset));
    CHECK_FALSE(reg.decode(kFormatKtx2, span(overlaps_table)));

    auto zero_length = ktx2;
    const u64 zero = 0u;
    std::memcpy(zero_length.data() + 80u + 8u, &zero, sizeof(zero));
    CHECK_FALSE(reg.decode(kFormatKtx2, span(zero_length)));

    auto out_of_range = ktx2;
    const u64 past_end = ktx2.size() + 1u;
    std::memcpy(out_of_range.data() + 80u, &past_end, sizeof(past_end));
    CHECK_FALSE(reg.decode(kFormatKtx2, span(out_of_range)));
}

TEST_CASE("format_adapters: ktx2_compressed_container_path_preserved") {
    FormatAdapterRegistry reg;
    register_standard_format_adapters(reg);

    const std::vector<std::vector<u8>> payload = {{0x10u, 0x20u, 0x30u, 0x40u}};
    const auto ktx2 = make_ktx2_image(0u, 1u, 1u, 1u, payload, 1u);
    const ByteSpan span{reinterpret_cast<const byte*>(ktx2.data()), ktx2.size()};
    const auto res = reg.decode(kFormatKtx2, span);
    REQUIRE(res);
    const auto hdr = std::static_pointer_cast<const DecodedKTX2Header>(res->custom);
    REQUIRE(hdr);
    CHECK(hdr->supercompression_scheme == 1u);
    CHECK(hdr->rgba8_level0.empty());
    CHECK(res->bytes.size() == ktx2.size());
    REQUIRE(hdr->levels.size() == 1u);
    CHECK(hdr->levels[0].byte_length == payload[0].size());
}

namespace {

u32 test_adler32(const u8* data, usize len) noexcept {
    constexpr u32 kAdlerMod = 65521u;
    u32 s1 = 1u;
    u32 s2 = 0u;
    for (usize i = 0; i < len; ++i) {
        s1 = (s1 + data[i]) % kAdlerMod;
        s2 = (s2 + s1) % kAdlerMod;
    }
    return (s2 << 16u) | s1;
}

std::vector<byte> make_valid_rgba_png(u32 width, u32 height, u8 r, u8 g, u8 b, u8 a) {
    const usize row_bytes = 1u + static_cast<usize>(width) * kRgbaChannels;
    std::vector<u8> raw(row_bytes * static_cast<usize>(height), 0u);
    for (u32 y = 0; y < height; ++y) {
        const usize row_off = static_cast<usize>(y) * row_bytes;
        raw[row_off] = 0u; // PNG filter type None
        for (u32 x = 0; x < width; ++x) {
            const usize px = row_off + 1u + static_cast<usize>(x) * kRgbaChannels;
            raw[px + 0u] = r;
            raw[px + 1u] = g;
            raw[px + 2u] = b;
            raw[px + 3u] = a;
        }
    }

    // Wrap raw scanlines in a valid uncompressed (stored-block) zlib stream.
    std::vector<u8> zdata = {0x78u, 0x01u};
    constexpr usize kMaxStoredBlock = 65535u;
    for (usize off = 0; off < raw.size(); off += kMaxStoredBlock) {
        const usize chunk = std::min(kMaxStoredBlock, raw.size() - off);
        const bool is_final = (off + chunk) == raw.size();
        zdata.push_back(is_final ? 0x01u : 0x00u);
        const auto len = static_cast<u16>(chunk);
        const auto nlen = static_cast<u16>(~len);
        zdata.push_back(static_cast<u8>(len & 0xFFu));
        zdata.push_back(static_cast<u8>((len >> 8u) & 0xFFu));
        zdata.push_back(static_cast<u8>(nlen & 0xFFu));
        zdata.push_back(static_cast<u8>((nlen >> 8u) & 0xFFu));
        zdata.insert(zdata.end(), raw.begin() + static_cast<isize>(off), raw.begin() + static_cast<isize>(off + chunk));
    }
    const u32 adler = test_adler32(raw.data(), raw.size());
    zdata.push_back(static_cast<u8>((adler >> 24u) & 0xFFu));
    zdata.push_back(static_cast<u8>((adler >> 16u) & 0xFFu));
    zdata.push_back(static_cast<u8>((adler >> 8u) & 0xFFu));
    zdata.push_back(static_cast<u8>(adler & 0xFFu));

    std::vector<u8> out = {0x89u, 0x50u, 0x4Eu, 0x47u, 0x0Du, 0x0Au, 0x1Au, 0x0Au};
    auto push_be32 = [&](u32 v) {
        out.push_back(static_cast<u8>((v >> 24u) & 0xFFu));
        out.push_back(static_cast<u8>((v >> 16u) & 0xFFu));
        out.push_back(static_cast<u8>((v >> 8u) & 0xFFu));
        out.push_back(static_cast<u8>(v & 0xFFu));
    };
    auto push_chunk = [&](const char type[4], const u8* payload, usize len) {
        push_be32(static_cast<u32>(len));
        const usize type_off = out.size();
        out.insert(out.end(), type, type + 4);
        if (len > 0u) out.insert(out.end(), payload, payload + len);
        push_be32(test_crc32(out.data() + type_off, 4u + len));
    };

    std::vector<u8> ihdr;
    ihdr.reserve(13u);
    auto put_ihdr_u32 = [&](u32 v) {
        ihdr.push_back(static_cast<u8>((v >> 24u) & 0xFFu));
        ihdr.push_back(static_cast<u8>((v >> 16u) & 0xFFu));
        ihdr.push_back(static_cast<u8>((v >> 8u) & 0xFFu));
        ihdr.push_back(static_cast<u8>(v & 0xFFu));
    };
    put_ihdr_u32(width);
    put_ihdr_u32(height);
    ihdr.insert(ihdr.end(), {8u, 6u, 0u, 0u, 0u});
    push_chunk("IHDR", ihdr.data(), ihdr.size());
    push_chunk("IDAT", zdata.data(), zdata.size());
    push_chunk("IEND", nullptr, 0u);

    std::vector<byte> bytes(out.size());
    std::memcpy(bytes.data(), out.data(), out.size());
    return bytes;
}

} // namespace

TEST_CASE("format_adapters: configurable_image_decode_limits") {
    CHECK_FALSE(image_dimensions_allowed(20000u, 1u));
    CHECK(image_dimensions_allowed(20000u, 1u, ImageDecodeLimits::unbounded()));
    CHECK_FALSE(image_dimensions_allowed(0u, 1u, ImageDecodeLimits::unbounded()));
    CHECK_FALSE(image_dimensions_allowed(1u, 0u, ImageDecodeLimits::unbounded()));
    CHECK_FALSE(image_dimensions_allowed(std::numeric_limits<u64>::max(), 2u, ImageDecodeLimits::unbounded()));
    CHECK_FALSE(image_dimensions_allowed(std::numeric_limits<u32>::max(), std::numeric_limits<u32>::max(),
                                         ImageDecodeLimits::unbounded()));

    constexpr u32 kWideWidth = 20000u;
    const auto wide_png = make_valid_rgba_png(kWideWidth, 1u, 0x12u, 0x34u, 0x56u, 0xFFu);

    const auto rejected = decode_image(ByteSpan{wide_png});
    CHECK_FALSE(rejected.has_value());
    CHECK(rejected.error() == AssetError::DecodeFailed);

    const auto accepted = decode_image(ByteSpan{wide_png}, ImageDecodeLimits::unbounded());
    REQUIRE(accepted.has_value());
    CHECK(accepted->width == kWideWidth);
    CHECK(accepted->height == 1u);
    REQUIRE(accepted->rgba8.size() == static_cast<usize>(kWideWidth) * kRgbaChannels);
    CHECK(accepted->rgba8[0] == byte{0x12u});
    CHECK(accepted->rgba8[1] == byte{0x34u});
    CHECK(accepted->rgba8[2] == byte{0x56u});
    CHECK(accepted->rgba8[3] == byte{0xFFu});
    const usize last = accepted->rgba8.size() - kRgbaChannels;
    CHECK(accepted->rgba8[last + 0u] == byte{0x12u});
    CHECK(accepted->rgba8[last + 1u] == byte{0x34u});
    CHECK(accepted->rgba8[last + 2u] == byte{0x56u});
    CHECK(accepted->rgba8[last + 3u] == byte{0xFFu});
}

} // namespace
