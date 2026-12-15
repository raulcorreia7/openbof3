#include <engine/core/arena.hpp>
#include <engine/core/format_adapters.hpp>
#include <engine/core/profile.hpp>
#include <engine/core/tlsf_pool.hpp>

#include <array>
#include <cstring>
#include <doctest/doctest.h>
#include <vector>

namespace {

using namespace engine::core;

TEST_CASE("format_adapters: test_tlsf_pool_and_purge") {
    ENGINE_PROFILE_ZONE_NAMED("test_tlsf_pool");

    TlsfPool pool{usize{256} * 1024};
    REQUIRE_MESSAGE((pool.live_blocks() == 0 && pool.used_bytes() == 0), "initial TlsfPool state wrong");

    std::vector<void*> ptrs;
    for (usize i = 0; i < 64; ++i) {
        const usize sz = 64u + (i % 17u) * 128u;
        void* p = pool.alloc(sz, 16);
        REQUIRE_MESSAGE(p != nullptr, "TlsfPool alloc failed");
        std::memset(p, static_cast<int>(i & 0xFFu), sz);
        ptrs.push_back(p);
    }
    REQUIRE_MESSAGE((pool.live_blocks() == 64u && pool.used_bytes() > 0), "TlsfPool live block count mismatch");

    // Free alternating blocks to exercise coalescing in both directions
    for (usize i = 0; i < ptrs.size(); i += 2) pool.free(ptrs[i]);
    for (usize i = 1; i < ptrs.size(); i += 2) pool.free(ptrs[i]);
    REQUIRE_MESSAGE((pool.live_blocks() == 0u && pool.used_bytes() == 0u), "TlsfPool did not reclaim all blocks");

    // After full coalescing, a single large allocation must succeed
    void* big = pool.alloc(usize{200} * 1024, 16);
    REQUIRE_MESSAGE(big != nullptr, "TlsfPool coalesced large alloc failed");
    pool.free(big);

    // Tier-5 purge hook smoke test
    void* heap_p = engine_alloc(1024, 64);
    REQUIRE_MESSAGE(heap_p != nullptr, "engine_alloc failed");
    engine_free(heap_p);
    engine_purge_memory();
}

TEST_CASE("format_adapters: test_standard_format_adapters") {
    FormatAdapterRegistry reg;
    register_standard_format_adapters(reg);

    // 1. Valid 1x1 red RGBA PNG (69 bytes) — decoded via Wuffs primary + stb_image fallback
    CHECK(StrView(engine::media::image_decoder_backend_name()) == "wuffs+stb");
    static constexpr u8 kRed1x1Png[] = {
        0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00,
        0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x08, 0x06, 0x00, 0x00, 0x00, 0x1F, 0x15, 0xC4, 0x89, 0x00, 0x00, 0x00,
        0x0D, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9C, 0x63, 0xF8, 0xCF, 0xC0, 0xF0, 0x1F, 0x00, 0x05, 0x00, 0x01, 0xFF,
        0x89, 0x99, 0x3D, 0x1D, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82,
    };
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
    auto ktx_hdr = std::static_pointer_cast<const DecodedKtx2Header>(ktx_res->custom);
    REQUIRE_MESSAGE((ktx_hdr && ktx_hdr->pixel_width == 2u && ktx_hdr->pixel_height == 2u &&
                     ktx_hdr->level_count == 1u && ktx_hdr->rgba8_level0.size() == 16u &&
                     ktx_hdr->rgba8_level0[0] == byte{0x11} && ktx_hdr->rgba8_level0[3] == byte{0xFF}),
                    "KTX2 header/level0 mismatch");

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
    auto csv = std::static_pointer_cast<const DecodedCsv>(csv_res->custom);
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
    auto webm_mv = open_webm_av1_movie(ByteSpan{reinterpret_cast<const byte*>(kMinimalWebm), sizeof(kMinimalWebm)});
    REQUIRE_MESSAGE(webm_mv.has_value(), "valid WebM AV1+Opus header failed to open");
    CHECK((*webm_mv)->codec() == MovieCodec::Av1Webm);
    CHECK((*webm_mv)->width() == 320u);
    CHECK((*webm_mv)->height() == 240u);
    CHECK((*webm_mv)->audio_sample_rate() == 48000u);
    CHECK((*webm_mv)->audio_channels() == 2u);
    CHECK(StrView(engine::media::ktx2_decoder_backend_name()) == "builtin");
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

TEST_CASE("format_adapters: rejects_oversized_and_malicious_png_without_stb_fallback") {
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
}

} // namespace
