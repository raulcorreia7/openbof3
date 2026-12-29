#include <engine/core/bytes.hpp>
#include <engine/core/format_adapters.hpp>
#include <engine/core/jobs/jobs.hpp>
#include <engine/core/memory/arena.hpp>
#include <engine/core/profile.hpp>
#include <engine/core/vfs/async_vfs.hpp>
#include <engine/core/vfs/source.hpp>

#include <array>
#include <cmath>
#include <cstring>
#include <doctest/doctest.h>
#include <limits>
#include <vector>

namespace {

using namespace core;

TEST_CASE("format_adapters: heap_alloc_and_purge") {
    ENGINE_PROFILE_ZONE_NAMED("test_heap_purge");
    void* heap_p = HeapAlloc(1024, 64);
    REQUIRE_MESSAGE(heap_p != nullptr, "HeapAlloc failed");
    CHECK((reinterpret_cast<uptr>(heap_p) % 64u) == 0u);
    HeapFree(heap_p);
    PurgeHeapMemory();
}

constexpr u8 kRed1x1Png[] = {
    0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00,
    0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x08, 0x06, 0x00, 0x00, 0x00, 0x1F, 0x15, 0xC4, 0x89, 0x00, 0x00, 0x00,
    0x0D, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9C, 0x63, 0xF8, 0xCF, 0xC0, 0xF0, 0x1F, 0x00, 0x05, 0x00, 0x01, 0xFF,
    0x89, 0x99, 0x3D, 0x1D, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82,
};

void VerifyPngAdapter(FormatRegistry& reg) {
    // 1. Valid 1x1 red RGBA PNG (70 bytes) — decoded via Wuffs memory-safe PNG decoder
    CHECK(StrView(core::ImageDecoderBackendName()) == "wuffs");
    auto png_res = reg.Decode(kFormatPng, ByteSpan{reinterpret_cast<const byte*>(kRed1x1Png), sizeof(kRed1x1Png)});
    REQUIRE_MESSAGE(png_res.has_value(), "PNG decode failed");
    auto png_img = std::static_pointer_cast<const DecodedImage>(png_res->custom);
    REQUIRE_MESSAGE((png_img && png_img->width == 1u && png_img->height == 1u && png_img->rgba8.size() == 4u &&
                     png_img->rgba8[0] == byte{0xFF} && png_img->rgba8[3] == byte{0xFF}),
                    "PNG decoded pixels mismatch");
}

void VerifyKtx2Adapter(FormatRegistry& reg) {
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
    auto ktx_res = reg.Decode(kFormatKtx2, ByteSpan{reinterpret_cast<const byte*>(ktx2.data()), ktx2.size()});
    REQUIRE_MESSAGE(ktx_res.has_value(), "KTX2 decode failed");
    auto ktx_hdr = std::static_pointer_cast<const DecodedKTX2Header>(ktx_res->custom);
    REQUIRE_MESSAGE((ktx_hdr && ktx_hdr->pixel_width == 2u && ktx_hdr->pixel_height == 2u &&
                     ktx_hdr->level_count == 1u && ktx_hdr->rgba8_level0.size() == 16u &&
                     ktx_hdr->rgba8_level0[0] == byte{0x11} && ktx_hdr->rgba8_level0[3] == byte{0xFF}),
                    "KTX2 header/level0 mismatch");

    const ByteSpan container{reinterpret_cast<const byte*>(ktx2.data()), ktx2.size()};
    CHECK_FALSE(reg.Decode(kFormatKtx2, container.first(80)));
    ktx2[88] = 15;
    CHECK_FALSE(reg.Decode(kFormatKtx2, container));
    std::memset(ktx2.data() + 80, 0xff, 8);
    CHECK_FALSE(reg.Decode(kFormatKtx2, container));
}

void VerifyCsvAdapter(FormatRegistry& reg) {
    const Str csv_text = "id,name,cost\n1,Herb,8\n2,Vitamin,50\n";
    auto csv_res = reg.Decode(kFormatCsv, ByteSpan{reinterpret_cast<const byte*>(csv_text.data()), csv_text.size()});
    REQUIRE_MESSAGE(csv_res.has_value(), "CSV decode failed");
    auto csv = std::static_pointer_cast<const DecodedCSV>(csv_res->custom);
    REQUIRE_MESSAGE((csv && csv->rows.size() == 3u && csv->rows[1][1] == "Herb" && csv->rows[2][2] == "50"),
                    "CSV rows mismatch");
}

void VerifyWebmAdapter(FormatRegistry& reg) {
    // 5. WebM (AV1+Opus via dav1d+libopus) adapter registered & opens valid WebM header, rejects garbage
    const Str junk = "not_a_webm_stream";
    auto webm_bad = reg.Decode(kFormatWebm, ByteSpan{reinterpret_cast<const byte*>(junk.data()), junk.size()});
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
    auto webm_mv = core::OpenWebmAv1Movie(ByteSpan{reinterpret_cast<const byte*>(kMinimalWebm), sizeof(kMinimalWebm)});
#if defined(ENGINE_HAS_AV1)
    REQUIRE_MESSAGE(webm_mv.has_value(), "valid WebM AV1+Opus header failed to open");
    CHECK((*webm_mv)->Codec() == core::MovieCodec::Av1Webm);
    CHECK((*webm_mv)->Width() == 320u);
    CHECK((*webm_mv)->Height() == 240u);
    CHECK((*webm_mv)->AudioSampleRate() == 48000u);
    CHECK((*webm_mv)->AudioChannels() == 2u);
#else
    CHECK_FALSE(webm_mv.has_value());
#endif
    CHECK(StrView(core::Ktx2DecoderBackendName()) == "builtin");
}

TEST_CASE("format_adapters: test_standard_format_adapters") {
    FormatRegistry reg;
    RegisterStandardFormatAdapters(reg);

    VerifyPngAdapter(reg);
    VerifyKtx2Adapter(reg);
    VerifyCsvAdapter(reg);
    VerifyWebmAdapter(reg);
}

namespace {

u32 TestCrc32(const u8* data, usize len) noexcept {
    u32 crc = 0xFFFFFFFFu;
    for (usize i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc & 1u) != 0u ? ((crc >> 1u) ^ 0xEDB88320u) : (crc >> 1u);
        }
    }
    return ~crc;
}

std::vector<byte> MakePngHeaderOnly(u32 width, u32 height) {
    std::vector<u8> out;
    out.reserve(64u);
    out.insert(out.end(), {0x89u, 0x50u, 0x4Eu, 0x47u, 0x0Du, 0x0Au, 0x1Au, 0x0Au});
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
    push_be32(TestCrc32(out.data() + ihdr_type_off, 17u));
    // IEND chunk
    push_be32(0u);
    const usize iend_type_off = out.size();
    out.insert(out.end(), {'I', 'E', 'N', 'D'});
    push_be32(TestCrc32(out.data() + iend_type_off, 4u));

    std::vector<byte> bytes(out.size());
    std::memcpy(bytes.data(), out.data(), out.size());
    return bytes;
}

} // namespace

TEST_CASE("format_adapters: rejects_oversized_and_malicious_png") {
    FormatRegistry reg;
    RegisterStandardFormatAdapters(reg);

    // Exceeds per-axis dimension cap (> 16384)
    const auto huge_dim = MakePngHeaderOnly(20000u, 20000u);
    const auto res_dim = reg.Decode(kFormatPng, ByteSpan{huge_dim});
    CHECK(!res_dim.has_value());
    CHECK(res_dim.error() == AssetError::DecodeFailed);

    // Within per-axis cap (16384x16384) but exceeds total pixel cap (268M > 64M pixels)
    const auto huge_pixels = MakePngHeaderOnly(16384u, 16384u);
    const auto res_pixels = reg.Decode(kFormatPng, ByteSpan{huge_pixels});
    CHECK(!res_pixels.has_value());
    CHECK(res_pixels.error() == AssetError::DecodeFailed);

    // Zero dimension header
    const auto zero_dim = MakePngHeaderOnly(0u, 16u);
    const auto res_zero = reg.Decode(kFormatPng, ByteSpan{zero_dim});
    CHECK(!res_zero.has_value());
    CHECK(res_zero.error() == AssetError::DecodeFailed);

    // Corrupt PNG payload with valid signature must fail and never fall through
    static constexpr u8 kCorruptPng[] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0xDE, 0xAD, 0xBE, 0xEF};
    const auto res_corrupt =
        reg.Decode(kFormatPng, ByteSpan{reinterpret_cast<const byte*>(kCorruptPng), sizeof(kCorruptPng)});
    CHECK(!res_corrupt.has_value());
    CHECK(res_corrupt.error() == AssetError::DecodeFailed);
}

void VerifyExact1x1Image(FormatRegistry& reg, StrID format, ByteSpan bytes, const char* fail_msg,
                         const std::array<byte, 4>& expected_rgba) {
    auto res = reg.Decode(format, bytes);
    REQUIRE_MESSAGE(res.has_value(), fail_msg);
    auto img = std::static_pointer_cast<const DecodedImage>(res->custom);
    REQUIRE((img && img->width == 1u && img->height == 1u && img->rgba8.size() == 4u));
    CHECK(img->rgba8[0] == expected_rgba[0]);
    CHECK(img->rgba8[1] == expected_rgba[1]);
    CHECK(img->rgba8[2] == expected_rgba[2]);
    CHECK(img->rgba8[3] == expected_rgba[3]);
}

void VerifyJpeg1x1Wuffs(FormatRegistry& reg) {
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
    auto res = reg.Decode(kFormatJpeg, ByteSpan{reinterpret_cast<const byte*>(kRed1x1Jpeg), sizeof(kRed1x1Jpeg)});
    REQUIRE_MESSAGE(res.has_value(), "JPEG Wuffs decode failed");
    auto img = std::static_pointer_cast<const DecodedImage>(res->custom);
    REQUIRE((img && img->width == 1u && img->height == 1u && img->rgba8.size() == 4u));
    CHECK(static_cast<u8>(img->rgba8[0]) > 240u);
    CHECK(static_cast<u8>(img->rgba8[1]) < 15u);
    CHECK(static_cast<u8>(img->rgba8[2]) < 15u);
    CHECK(img->rgba8[3] == byte{0xFF});
}

void VerifyExoticFallbackAndBounds(FormatRegistry& reg) {
    // 7. Exotic format not handled by Wuffs (binary PPM P6) -> strictly guarded stb_image fallback
    static constexpr u8 kExotic1x1Ppm[] = {'P', '6', '\n', '1', ' ', '1', '\n', '2', '5', '5', '\n', 0x12, 0x34, 0x56};
    VerifyExact1x1Image(
        reg, kFormatImage, ByteSpan{reinterpret_cast<const byte*>(kExotic1x1Ppm), sizeof(kExotic1x1Ppm)},
        "Exotic PPM fallback via guarded stb_image failed", {byte{0x12}, byte{0x34}, byte{0x56}, byte{0xFF}});

    // 8. Guarded stb_image fallback rejects oversized exotic images BEFORE stbi_load_from_memory
    static constexpr u8 kOversizedPpmDim[] = {
        'P', '6', '\n', '2', '0', '0', '0', '0', ' ', '2', '0', '0', '0', '0', '\n', '2', '5', '5', '\n', 0, 0, 0,
    };
    const auto res_ppm_dim =
        reg.Decode(kFormatImage, ByteSpan{reinterpret_cast<const byte*>(kOversizedPpmDim), sizeof(kOversizedPpmDim)});
    CHECK(!res_ppm_dim.has_value());
    CHECK(res_ppm_dim.error() == AssetError::DecodeFailed);

    static constexpr u8 kOversizedPpmPx[] = {
        'P', '6', '\n', '1', '6', '3', '8', '4', ' ', '1', '6', '3', '8', '4', '\n', '2', '5', '5', '\n', 0, 0, 0,
    };
    const auto res_ppm_px =
        reg.Decode(kFormatImage, ByteSpan{reinterpret_cast<const byte*>(kOversizedPpmPx), sizeof(kOversizedPpmPx)});
    CHECK(!res_ppm_px.has_value());
    CHECK(res_ppm_px.error() == AssetError::DecodeFailed);
}

TEST_CASE("format_adapters: wuffs_multi_format_and_guarded_stb_fallback") {
    FormatRegistry reg;
    RegisterStandardFormatAdapters(reg);

    VerifyJpeg1x1Wuffs(reg);

    // 2. 1x1 BMP (green: 0,255,0,255) via Wuffs BMP decoder
    static constexpr u8 kGreen1x1Bmp[] = {
        0x42, 0x4D, 0x3A, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x36, 0x00, 0x00, 0x00, 0x28,
        0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x00, 0x18, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0xC4, 0x0E, 0x00, 0x00, 0xC4, 0x0E, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0x00, 0x00,
    };
    VerifyExact1x1Image(reg, kFormatBmp, ByteSpan{reinterpret_cast<const byte*>(kGreen1x1Bmp), sizeof(kGreen1x1Bmp)},
                        "BMP Wuffs decode failed", {byte{0x00}, byte{0xFF}, byte{0x00}, byte{0xFF}});

    // 3. 1x1 GIF (blue: 0,0,255,255) via Wuffs GIF decoder
    static constexpr u8 kBlue1x1Gif[] = {
        0x47, 0x49, 0x46, 0x38, 0x37, 0x61, 0x01, 0x00, 0x01, 0x00, 0x81, 0x00, 0x00, 0x00, 0x00,
        0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x2C, 0x00, 0x00, 0x00, 0x00,
        0x01, 0x00, 0x01, 0x00, 0x00, 0x08, 0x04, 0x00, 0x01, 0x04, 0x04, 0x00, 0x3B,
    };
    VerifyExact1x1Image(reg, kFormatGif, ByteSpan{reinterpret_cast<const byte*>(kBlue1x1Gif), sizeof(kBlue1x1Gif)},
                        "GIF Wuffs decode failed", {byte{0x00}, byte{0x00}, byte{0xFF}, byte{0xFF}});

    // 4. 1x1 TGA (yellow: 255,255,0,255) via Wuffs TARGA decoder
    static constexpr u8 kYellow1x1Tga[] = {
        0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00,
        0x18, 0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x54, 0x52, 0x55,
        0x45, 0x56, 0x49, 0x53, 0x49, 0x4F, 0x4E, 0x2D, 0x58, 0x46, 0x49, 0x4C, 0x45, 0x2E, 0x00,
    };
    VerifyExact1x1Image(reg, kFormatTga, ByteSpan{reinterpret_cast<const byte*>(kYellow1x1Tga), sizeof(kYellow1x1Tga)},
                        "TGA Wuffs decode failed", {byte{0xFF}, byte{0xFF}, byte{0x00}, byte{0xFF}});

    // 5. 1x1 WebP lossless VP8L (green: 0,255,0,255) via Wuffs WebP decoder
    static constexpr u8 kGreen1x1Webp[] = {
        0x52, 0x49, 0x46, 0x46, 0x1C, 0x00, 0x00, 0x00, 0x57, 0x45, 0x42, 0x50, 0x56, 0x50, 0x38, 0x4C, 0x0F, 0x00,
        0x00, 0x00, 0x2F, 0x00, 0x00, 0x00, 0x00, 0x07, 0xD0, 0xFF, 0x88, 0xFE, 0x07, 0x22, 0xA2, 0xFF, 0x01, 0x00,
    };
    VerifyExact1x1Image(reg, kFormatWebp, ByteSpan{reinterpret_cast<const byte*>(kGreen1x1Webp), sizeof(kGreen1x1Webp)},
                        "WebP Wuffs decode failed", {byte{0x00}, byte{0xFF}, byte{0x00}, byte{0xFF}});

    // 6. 1x1 QOI (0x11, 0x22, 0x33, 0xCC) via Wuffs QOI decoder
    static constexpr u8 kPixel1x1Qoi[] = {
        0x71, 0x6F, 0x69, 0x66, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x04, 0x00,
        0xFF, 0x11, 0x22, 0x33, 0xCC, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01,
    };
    VerifyExact1x1Image(reg, kFormatQoi, ByteSpan{reinterpret_cast<const byte*>(kPixel1x1Qoi), sizeof(kPixel1x1Qoi)},
                        "QOI Wuffs decode failed", {byte{0x11}, byte{0x22}, byte{0x33}, byte{0xCC}});

    VerifyExoticFallbackAndBounds(reg);
}

std::vector<u8> MakeKtx2Image(u32 vk_format, u32 width, u32 height, u32 level_count,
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
    FormatRegistry reg;
    RegisterStandardFormatAdapters(reg);

    struct FormatCase {
        u32 vk_format;
        u8 channels;
        bool bgr;
    };
    constexpr FormatCase kCases[] = {
        {9u, 1u, false}, {15u, 1u, false}, {16u, 2u, false}, {22u, 2u, false}, {23u, 3u, false}, {29u, 3u, false},
        {30u, 3u, true}, {36u, 3u, true},  {37u, 4u, false}, {43u, 4u, false}, {44u, 4u, true},  {50u, 4u, true},
    };

    for (const FormatCase& tc : kCases) {
        std::vector<u8> source(2u * tc.channels);
        for (u32 px = 0; px < 2u; ++px) {
            for (u32 ch = 0; ch < tc.channels; ++ch) {
                source[px * tc.channels + ch] = static_cast<u8>(0x10u * px + ch + 1u);
            }
        }
        const auto ktx2 = MakeKtx2Image(tc.vk_format, 2u, 1u, 1u, {source});
        const ByteSpan span{reinterpret_cast<const byte*>(ktx2.data()), ktx2.size()};
        const auto res = reg.Decode(kFormatKtx2, span);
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
    FormatRegistry reg;
    RegisterStandardFormatAdapters(reg);
    auto span = [](const std::vector<u8>& bytes) {
        return ByteSpan{reinterpret_cast<const byte*>(bytes.data()), bytes.size()};
    };

    // 2x2 RGB8 with two tightly packed mips: 12 bytes then 3 bytes.
    const std::vector<std::vector<u8>> mip_data = {
        {0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u, 11u},
        {0xAAu, 0xBBu, 0xCCu},
    };
    auto ktx2 = MakeKtx2Image(23u, 2u, 2u, 2u, mip_data);
    auto res = reg.Decode(kFormatKtx2, span(ktx2));
    REQUIRE(res);
    auto hdr = std::static_pointer_cast<const DecodedKTX2Header>(res->custom);
    REQUIRE((hdr && hdr->levels.size() == 2u && hdr->levels[1].byte_length == 3u));
    REQUIRE(hdr->rgba8_level0.size() == 16u);
    CHECK(hdr->rgba8_level0[0] == byte{0x00});
    CHECK(hdr->rgba8_level0[2] == byte{0x02});
    CHECK(hdr->rgba8_level0[3] == byte{0xFF});

    // Non-tight level sizes and mismatched uncompressed lengths are rejected for every mip.
    auto wrong_uncompressed = MakeKtx2Image(23u, 2u, 2u, 2u, mip_data, 0u, {12u, 4u});
    CHECK_FALSE(reg.Decode(kFormatKtx2, span(wrong_uncompressed)));

    auto wrong_mip_length = ktx2;
    const u64 bad_length = 4u;
    std::memcpy(wrong_mip_length.data() + 80u + 24u + 8u, &bad_length, sizeof(bad_length));
    CHECK_FALSE(reg.Decode(kFormatKtx2, span(wrong_mip_length)));

    // level_count beyond the mip chain defined by the dimensions is rejected.
    auto too_many_mips = MakeKtx2Image(23u, 2u, 2u, 3u, {mip_data[0], mip_data[1], mip_data[1]});
    CHECK_FALSE(reg.Decode(kFormatKtx2, span(too_many_mips)));

    // Strict payload bounds: truncated, overlapping the level table, zero length, and out of range.
    auto truncated = ktx2;
    truncated.pop_back();
    CHECK_FALSE(reg.Decode(kFormatKtx2, span(truncated)));

    auto overlaps_table = ktx2;
    const u64 bad_offset = 96u;
    std::memcpy(overlaps_table.data() + 80u, &bad_offset, sizeof(bad_offset));
    CHECK_FALSE(reg.Decode(kFormatKtx2, span(overlaps_table)));

    auto zero_length = ktx2;
    const u64 zero = 0u;
    std::memcpy(zero_length.data() + 80u + 8u, &zero, sizeof(zero));
    CHECK_FALSE(reg.Decode(kFormatKtx2, span(zero_length)));

    auto out_of_range = ktx2;
    const u64 past_end = ktx2.size() + 1u;
    std::memcpy(out_of_range.data() + 80u, &past_end, sizeof(past_end));
    CHECK_FALSE(reg.Decode(kFormatKtx2, span(out_of_range)));
}

TEST_CASE("format_adapters: ktx2_compressed_container_path_preserved") {
    FormatRegistry reg;
    RegisterStandardFormatAdapters(reg);

    const std::vector<std::vector<u8>> payload = {{0x10u, 0x20u, 0x30u, 0x40u}};
    const auto ktx2 = MakeKtx2Image(0u, 1u, 1u, 1u, payload, 1u);
    const ByteSpan span{reinterpret_cast<const byte*>(ktx2.data()), ktx2.size()};
    const auto res = reg.Decode(kFormatKtx2, span);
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

u32 TestAdler32(const u8* data, usize len) noexcept {
    constexpr u32 kAdlerMod = 65521u;
    u32 s1 = 1u;
    u32 s2 = 0u;
    for (usize i = 0; i < len; ++i) {
        s1 = (s1 + data[i]) % kAdlerMod;
        s2 = (s2 + s1) % kAdlerMod;
    }
    return (s2 << 16u) | s1;
}

std::vector<byte> MakeValidRgbaPng(u32 width, u32 height, u8 r, u8 g, u8 b, u8 a) {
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
    const u32 adler = TestAdler32(raw.data(), raw.size());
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
        push_be32(TestCrc32(out.data() + type_off, 4u + len));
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
    CHECK_FALSE(ImageDimensionsAllowed(20000u, 1u));
    CHECK(ImageDimensionsAllowed(20000u, 1u, ImageDecodeLimits::Unbounded()));
    CHECK_FALSE(ImageDimensionsAllowed(0u, 1u, ImageDecodeLimits::Unbounded()));
    CHECK_FALSE(ImageDimensionsAllowed(1u, 0u, ImageDecodeLimits::Unbounded()));
    CHECK_FALSE(ImageDimensionsAllowed(std::numeric_limits<u64>::max(), 2u, ImageDecodeLimits::Unbounded()));
    CHECK_FALSE(ImageDimensionsAllowed(std::numeric_limits<u32>::max(), std::numeric_limits<u32>::max(),
                                       ImageDecodeLimits::Unbounded()));

    constexpr u32 kWideWidth = 20000u;
    const auto wide_png = MakeValidRgbaPng(kWideWidth, 1u, 0x12u, 0x34u, 0x56u, 0xFFu);

    const auto rejected = DecodeImage(ByteSpan{wide_png});
    CHECK_FALSE(rejected.has_value());
    CHECK(rejected.error() == AssetError::DecodeFailed);

    const auto accepted = DecodeImage(ByteSpan{wide_png}, ImageDecodeLimits::Unbounded());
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

#if defined(ENGINE_HAS_AV1)
TEST_CASE("format_adapters: webm_ebml_bounds_and_wrap_rejection") {
    auto to_bytes = [](std::span<const u8> raw) {
        std::vector<byte> out(raw.size());
        std::memcpy(out.data(), raw.data(), raw.size());
        return out;
    };

    // 1. EBML header with unknown size (0xFF) must be rejected.
    static constexpr u8 kUnknownEbmlHdr[] = {
        0x1A, 0x45, 0xDF, 0xA3, 0xFF, 0x42, 0x82, 0x82, 'w', 'm', 0x18, 0x53, 0x80, 0x67, 0xFF, 0x00,
    };
    CHECK_FALSE(core::OpenWebmAv1Movie(to_bytes(kUnknownEbmlHdr)).has_value());

    // 2. EBML header with 8-byte VINT size near u64 max (wrap/OOB skip) must be rejected.
    static constexpr u8 kHugeEbmlHdr[] = {
        0x1A, 0x45, 0xDF, 0xA3, 0x01, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFE, 0x18, 0x53, 0x80, 0x67, 0xFF, 0x00,
    };
    CHECK_FALSE(core::OpenWebmAv1Movie(to_bytes(kHugeEbmlHdr)).has_value());

    // 3. Child element header crossing parent Tracks wire-byte end (would underflow te - ts) must be rejected.
    static constexpr u8 kCrossParentTracks[] = {
        // EBML header (size 5)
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
        // Segment (unknown size)
        0x18,
        0x53,
        0x80,
        0x67,
        0xFF,
        // Tracks declaring size 1 byte (0x81), but contains a 2-byte TrackEntry header followed by trailing bytes.
        0x16,
        0x54,
        0xAE,
        0x6B,
        0x81,
        0xAE,
        0x85,
        0xD7,
        0x81,
        0x01,
        0x86,
        0x81,
        'V',
    };
    CHECK_FALSE(core::OpenWebmAv1Movie(to_bytes(kCrossParentTracks)).has_value());

    // 4. Valid Tracks followed by a Cluster whose SimpleBlock claims wire bytes past buffer end must be rejected.
    static constexpr u8 kTruncatedClusterBlock[] = {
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
        0x18,
        0x53,
        0x80,
        0x67,
        0xFF,
        0x16,
        0x54,
        0xAE,
        0x6B,
        0x96,
        0xAE,
        0x94,
        0xD7,
        0x81,
        0x01,
        0x86,
        0x85,
        'V',
        '_',
        'A',
        'V',
        '1',
        0xE0,
        0x88,
        0xB0,
        0x82,
        0x01,
        0x40,
        0xBA,
        0x82,
        0x00,
        0xF0,
        // Cluster (unknown size) + SimpleBlock claiming 0x7E (126) bytes when only 4 remain.
        0x1F,
        0x43,
        0xB6,
        0x75,
        0xFF,
        0xA3,
        0xFE,
        0x81,
        0x00,
        0x00,
        0x00,
    };
    CHECK_FALSE(core::OpenWebmAv1Movie(to_bytes(kTruncatedClusterBlock)).has_value());
}
#endif

namespace {

[[nodiscard]] std::vector<byte> ToTextBytes(StrView text) {
    return std::vector<byte>{reinterpret_cast<const byte*>(text.data()),
                             reinterpret_cast<const byte*>(text.data() + text.size())};
}

[[nodiscard]] std::vector<byte> MakeTriangleBinBuffer() {
    // Layout: 3 positions (36B) + 3 normals (36B) + 3 uvs (24B) + 3 colors (48B) + 3 u16 indices (6B) + 2B pad = 152B.
    std::vector<byte> bin;
    bin.reserve(152u);
    auto push_f32 = [&](f32 v) {
        u32 bits = 0u;
        std::memcpy(&bits, &v, sizeof(bits));
        AppendLe<u32>(bin, bits);
    };
    const std::array<f32, 9u> pos{0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f};
    const std::array<f32, 9u> nrm{0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f};
    const std::array<f32, 6u> uvs{0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f};
    const std::array<f32, 12u> col{1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f};
    for (f32 v : pos) push_f32(v);
    for (f32 v : nrm) push_f32(v);
    for (f32 v : uvs) push_f32(v);
    for (f32 v : col) push_f32(v);
    AppendLe<u16>(bin, 0u);
    AppendLe<u16>(bin, 1u);
    AppendLe<u16>(bin, 2u);
    AppendLe<u16>(bin, 0u);
    return bin;
}

[[nodiscard]] Str MakeTriangleGltfJson(StrView buffer_uri, StrView image_uri) {
    Str json = R"({"asset":{"version":"2.0"},"buffers":[{"byteLength":152)";
    if (!buffer_uri.empty()) {
        json += R"(,"uri":")";
        json += buffer_uri;
        json += R"(")";
    }
    json += R"(}],"bufferViews":[)";
    json += R"({"buffer":0,"byteOffset":0,"byteLength":36,"target":34962},)";
    json += R"({"buffer":0,"byteOffset":36,"byteLength":36,"target":34962},)";
    json += R"({"buffer":0,"byteOffset":72,"byteLength":24,"target":34962},)";
    json += R"({"buffer":0,"byteOffset":96,"byteLength":48,"target":34962},)";
    json += R"({"buffer":0,"byteOffset":144,"byteLength":6,"target":34963}],)";
    json += R"("accessors":[)";
    json += R"({"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]},)";
    json += R"({"bufferView":1,"componentType":5126,"count":3,"type":"VEC3"},)";
    json += R"({"bufferView":2,"componentType":5126,"count":3,"type":"VEC2"},)";
    json += R"({"bufferView":3,"componentType":5126,"count":3,"type":"VEC4"},)";
    json += R"({"bufferView":4,"componentType":5123,"count":3,"type":"SCALAR"}],)";
    if (!image_uri.empty()) {
        json += R"("images":[{"uri":")";
        json += image_uri;
        json += R"("}],)";
    }
    json +=
        R"("meshes":[{"primitives":[{"attributes":{"POSITION":0,"NORMAL":1,"TEXCOORD_0":2,"COLOR_0":3},"indices":4}]}]})";
    return json;
}

[[nodiscard]] std::vector<byte> MakeMinimalTriangleGlb() {
    Str json = MakeTriangleGltfJson({}, {});
    while ((json.size() % 4u) != 0u) json.push_back(' ');
    const std::vector<byte> bin = MakeTriangleBinBuffer();
    const u32 total_len = static_cast<u32>(12u + 8u + json.size() + 8u + bin.size());

    std::vector<byte> glb;
    glb.reserve(total_len);
    AppendLe<u32>(glb, 0x46546C67u); // "glTF"
    AppendLe<u32>(glb, 2u);
    AppendLe<u32>(glb, total_len);
    AppendLe<u32>(glb, static_cast<u32>(json.size()));
    AppendLe<u32>(glb, 0x4E4F534Au); // "JSON"
    for (char ch : json) glb.push_back(static_cast<byte>(ch));
    AppendLe<u32>(glb, static_cast<u32>(bin.size()));
    AppendLe<u32>(glb, 0x004E4942u); // "BIN\0"
    glb.insert(glb.end(), bin.begin(), bin.end());
    return glb;
}

} // namespace

TEST_CASE("semantic_vfs: 11_namespace_table_and_winning_mount_first") {
    const auto specs = AllSemanticNamespaceSpecs();
    REQUIRE(specs.size() == kSemanticNamespaceCount);
    CHECK(ClassifySemanticPath("assets/textures/ui/panel.ktx2") == Opt<SemanticNamespace>{SemanticNamespace::Textures});
    CHECK(ClassifySemanticPath("assets/sprites/hero.png") == Opt<SemanticNamespace>{SemanticNamespace::Sprites});
    CHECK(ClassifySemanticPath("assets/models/house.glb") == Opt<SemanticNamespace>{SemanticNamespace::Models});
    CHECK(ClassifySemanticPath("assets/materials/stone.mat.toml") ==
          Opt<SemanticNamespace>{SemanticNamespace::Materials});
    CHECK(ClassifySemanticPath("assets/shaders/scene/scene.frag") ==
          Opt<SemanticNamespace>{SemanticNamespace::Shaders});
    CHECK(ClassifySemanticPath("assets/audio/startup.wav") == Opt<SemanticNamespace>{SemanticNamespace::Audio});
    CHECK(ClassifySemanticPath("assets/fonts/ui.toml") == Opt<SemanticNamespace>{SemanticNamespace::Fonts});
    CHECK(ClassifySemanticPath("assets/movies/intro.webm") == Opt<SemanticNamespace>{SemanticNamespace::Movies});
    CHECK(ClassifySemanticPath("assets/locales/en.toml") == Opt<SemanticNamespace>{SemanticNamespace::Locales});
    CHECK(ClassifySemanticPath("assets/overlays/hud.rml") == Opt<SemanticNamespace>{SemanticNamespace::Overlays});
    CHECK(ClassifySemanticPath("assets/data/items.toml") == Opt<SemanticNamespace>{SemanticNamespace::Data});

    // Reject path escapes and schemes.
    CHECK_FALSE(IsSafeConfinedRelativeRef("../escape.png"));
    CHECK_FALSE(IsSafeConfinedRelativeRef("/abs/path.png"));
    CHECK_FALSE(IsSafeConfinedRelativeRef("data:image/png;base64,AAAA"));
    CHECK_FALSE(IsSafeConfinedRelativeRef("http://example.invalid/x.png"));
    CHECK_FALSE(IsSafeConfinedRelativeRef("sub/%2e%2e/x.png"));

    // Pack A (prio 10) provides higher-priority format .ktx2; Pack B (prio 20) provides .png.
    // Winning mount MUST be chosen BEFORE selecting format within it -> Pack B's .png wins!
    const auto ktx_raw = MakeKtx2Image(37u, 1u, 1u, 1u, {{0x11u, 0x22u, 0x33u, 0xFFu}});
    std::vector<byte> ktx_bytes(ktx_raw.size());
    std::memcpy(ktx_bytes.data(), ktx_raw.data(), ktx_raw.size());
    const std::vector<byte> png_bytes{reinterpret_cast<const byte*>(kRed1x1Png),
                                      reinterpret_cast<const byte*>(kRed1x1Png) + sizeof(kRed1x1Png)};

    auto mount_a = io::MakeMemoryMount({
        {"assets/textures/hero.ktx2", ktx_bytes},
        {"assets/textures/only_base.ktx2", ktx_bytes},
        {"assets/locales/en.toml", ToTextBytes("ok = \"base\"\n")},
        {"assets/data/items.toml", ToTextBytes("count = 1\n")},
    });
    auto mount_b = io::MakeMemoryMount({{"assets/textures/hero.png", png_bytes}});
    REQUIRE(mount_a.has_value());
    REQUIRE(mount_b.has_value());

    SemanticVfs svfs;
    const auto id_a = svfs.AddMount(*mount_a, 10, "pack.base");
    const auto id_b = svfs.AddMount(*mount_b, 20, "pack.override");

    const auto hero = svfs.Resolve(SemanticNamespace::Textures, "hero");
    REQUIRE(hero.has_value());
    CHECK(hero->pack_id == "pack.override");
    CHECK(hero->path == "assets/textures/hero.png");
    CHECK(hero->extension == ".png");

    const auto loaded_hero = LoadSemanticTexture(svfs, "hero");
    REQUIRE(loaded_hero.has_value());
    CHECK_FALSE(loaded_hero->from_ktx2);
    CHECK(loaded_hero->width == 1u);
    CHECK(loaded_hero->rgba8[0] == byte{0xFFu});

    const auto loaded_base = LoadSemanticTexture(svfs, "only_base");
    REQUIRE(loaded_base.has_value());
    CHECK(loaded_base->from_ktx2);
    CHECK(loaded_base->rgba8[0] == byte{0x11u});

    // Generation bump invalidates pinned resolutions cleanly.
    CHECK(svfs.BumpGeneration(id_b));
    const auto stale_read = svfs.ReadPrimary(*hero);
    CHECK_FALSE(stale_read.has_value());
    CHECK(stale_read.error() == SemanticError::CrossMountEscape);

    // Same-priority conflict across different formats is Ambiguous.
    auto mount_rival = io::MakeMemoryMount({{"assets/textures/only_base.png", png_bytes}});
    REQUIRE(mount_rival.has_value());
    (void)svfs.AddMount(*mount_rival, 10, "pack.rival");
    const auto conflict = svfs.Resolve(SemanticNamespace::Textures, "only_base");
    CHECK_FALSE(conflict.has_value());
    CHECK(conflict.error() == SemanticError::Ambiguous);
    CHECK(svfs.Generation(id_a) == 1u);

    // KTX2 overlapping mip ranges must be rejected.
    FormatRegistry reg;
    RegisterStandardFormatAdapters(reg);
    auto overlap_ktx =
        MakeKtx2Image(23u, 2u, 2u, 2u, {{0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u, 11u}, {0xAAu, 0xBBu, 0xCCu}});
    const u64 mip0_offset = 80u + 48u;
    std::memcpy(overlap_ktx.data() + 80u + 24u, &mip0_offset, sizeof(mip0_offset));
    CHECK_FALSE(reg.Decode(kFormatKtx2, ByteSpan{reinterpret_cast<const byte*>(overlap_ktx.data()), overlap_ktx.size()})
                    .has_value());
}

TEST_CASE("semantic_vfs: sprites_materials_fonts_movies_overlays") {
    const auto png_4x2 = MakeValidRgbaPng(4u, 2u, 0x20u, 0x40u, 0x80u, 0xFFu);
    const auto bm_4x2 = MakeValidRgbaPng(4u, 2u, 0xFFu, 0xFFu, 0x00u, 0xFFu);
    const auto png_1x1 = MakeValidRgbaPng(1u, 1u, 0x10u, 0x20u, 0x30u, 0xFFu);

    const Str sprite_meta = R"(
fps = 15.0
brightmap = "hero_glow.png"

[[frames]]
x = 0
y = 0
w = 2
h = 2
pivot_x = 0.5
pivot_y = 1.0

[[frames]]
x = 2
y = 0
w = 2
h = 2
pivot_px_x = 1.0
pivot_px_y = 1.0
)";

    const Str mat_toml = R"(
albedo = "textures/stone_albedo.png"
normal = "textures/stone_normal.png"
roughness = "textures/stone_rough.png"
metallic = 0.25
brightmap = "textures/stone_glow.png"
alpha_mode = "mask"
alpha_cutoff = 0.4
)";

    const Str font_r8 = R"(
kind = "r8unorm"
atlas = "ui_r8.png"
width = 1
height = 1
channels = 1
)";

    const Str font_msdf = R"(
kind = "msdf_rgb_linear"
atlas = "ui_msdf.png"
width = 1
height = 1
channels = 3
px_range = 4.0
em_size = 32.0
)";

    auto base_mount = io::MakeMemoryMount({
        {"assets/sprites/hero.png", png_4x2},
        {"assets/sprites/hero.meta.toml", ToTextBytes(sprite_meta)},
        {"assets/sprites/hero_glow.png", bm_4x2},
        {"assets/materials/stone.mat.toml", ToTextBytes(mat_toml)},
        {"assets/fonts/ui_r8.toml", ToTextBytes(font_r8)},
        {"assets/fonts/ui_r8.png", png_1x1},
        {"assets/fonts/ui_msdf.toml", ToTextBytes(font_msdf)},
        {"assets/fonts/ui_msdf.png", png_1x1},
        {"assets/movies/intro.webm", ToTextBytes("WEBM_STUB")},
        {"assets/overlays/hud.rml", ToTextBytes("<rml/>")},
        {"assets/overlays/hud.rcss", ToTextBytes("body {}")},
        {"assets/overlays/cross.rcss", ToTextBytes("p {}")},
    });
    auto top_mount = io::MakeMemoryMount({
        {"assets/sprites/split.png", png_4x2},
        {"assets/sprites/split.meta.toml",
         ToTextBytes("fps = 10\nbrightmap = \"hero_glow.png\"\n[[frames]]\nx = 0\ny = 0\nw = 2\nh = 2\n")},
        {"assets/overlays/hud.rml", ToTextBytes("<rml>top</rml>")},
        {"assets/overlays/hud.rcss", ToTextBytes("body { color: white; }")},
    });
    REQUIRE(base_mount.has_value());
    REQUIRE(top_mount.has_value());

    SemanticVfs svfs;
    (void)svfs.AddMount(*base_mount, 10, "pack.base");
    (void)svfs.AddMount(*top_mount, 20, "pack.top");

    // 1. Sprite atomic unit + UV normalization + brightmap.
    const auto sprite = LoadSemanticSprite(svfs, "hero");
    REQUIRE(sprite.has_value());
    REQUIRE(sprite->brightmap.has_value());
    REQUIRE(sprite->meta.frames.size() == 2u);
    CHECK(sprite->meta.fps == doctest::Approx(15.0f));
    CHECK(sprite->meta.frames[0].u0 == doctest::Approx(0.0f));
    CHECK(sprite->meta.frames[0].u1 == doctest::Approx(0.5f));
    CHECK(sprite->meta.frames[1].u0 == doctest::Approx(0.5f));
    CHECK(sprite->meta.frames[1].u1 == doctest::Approx(1.0f));
    CHECK(sprite->meta.frames[1].pivot_x == doctest::Approx(0.5f));

    // Cross-mount brightmap in top_mount referencing base_mount's hero_glow.png must be rejected.
    const auto split = LoadSemanticSprite(svfs, "split");
    CHECK_FALSE(split.has_value());
    CHECK(split.error() == SemanticError::CrossMountEscape);

    // Invalid sprite meta rejected (out-of-bounds rect, invalid fps).
    CHECK_FALSE(ParseSpriteMetaToml("fps = 12\n[[frames]]\nx = 3\ny = 0\nw = 2\nh = 2\n", 4u, 2u).has_value());
    CHECK_FALSE(ParseSpriteMetaToml("fps = -1\n[[frames]]\nx = 0\ny = 0\nw = 1\nh = 1\n", 4u, 2u).has_value());

    // 2. Materials: parsed manifest, zero-cost flat fallback when absent, invalid rejection.
    const auto mat = LoadSemanticMaterial(svfs, "stone");
    REQUIRE(mat.has_value());
    CHECK(mat->from_manifest);
    CHECK(mat->albedo == "textures/stone_albedo.png");
    CHECK(mat->alpha_mode == MaterialAlphaMode::Mask);
    CHECK(mat->metallic_factor == doctest::Approx(0.25f));

    const auto fallback_mat = LoadSemanticMaterial(svfs, "missing_material");
    REQUIRE(fallback_mat.has_value());
    CHECK_FALSE(fallback_mat->from_manifest);
    CHECK(fallback_mat->alpha_mode == MaterialAlphaMode::Opaque);

    CHECK_FALSE(ParseMaterialToml("alpha_mode = \"invalid\"\n").has_value());
    CHECK_FALSE(ParseMaterialToml("albedo = \"../escape.png\"\n").has_value());

    // 3. Fonts: R8Unorm vs 3-channel linear MSDF + invalid sRGB MSDF rejection.
    const auto r8 = LoadSemanticFontMeta(svfs, "ui_r8.toml");
    REQUIRE(r8.has_value());
    CHECK(r8->kind == FontAtlasKind::ScalarCoverageR8);
    CHECK(r8->channels == 1u);

    const auto msdf = LoadSemanticFontMeta(svfs, "ui_msdf.toml");
    REQUIRE(msdf.has_value());
    CHECK(msdf->kind == FontAtlasKind::MsdfRgbLinear);
    CHECK(msdf->channels == 3u);
    CHECK(msdf->linear_color);
    CHECK(msdf->px_range == doctest::Approx(4.0f));

    CHECK_FALSE(ParseFontAtlasMetaToml("kind = \"msdf\"\nsrgb = true\npx_range = 4.0\n").has_value());
    CHECK_FALSE(ParseFontAtlasMetaToml("kind = \"msdf\"\nchannels = 1\npx_range = 4.0\n").has_value());
    CHECK_FALSE(ParseFontAtlasMetaToml("kind = \"msdf\"\nchannels = 3\n").has_value());

    // 4. Movies: capability switch for AV1 off (Android/Emscripten) vs on.
    const auto mv_on = svfs.Resolve(SemanticNamespace::Movies, "intro", MovieResolveOptions{.av1_capable = true});
    REQUIRE(mv_on.has_value());
    CHECK(mv_on->path == "assets/movies/intro.webm");
    const auto mv_off = svfs.Resolve(SemanticNamespace::Movies, "intro", MovieResolveOptions{.av1_capable = false});
    CHECK_FALSE(mv_off.has_value());
    CHECK(mv_off.error() == SemanticError::UnsupportedCapability);

    // 5. Overlays: nested RCSS/font/image resolution confined to same winning mount.
    const auto hud = svfs.Resolve(SemanticNamespace::Overlays, "hud.rml");
    REQUIRE(hud.has_value());
    CHECK(hud->pack_id == "pack.top");
    const auto same_mount_rcss = svfs.ResolveConfinedOverlayAsset(*hud, "hud.rcss", SemanticNamespace::Overlays);
    REQUIRE(same_mount_rcss.has_value());
    CHECK(same_mount_rcss->pack_id == "pack.top");

    const auto cross_mount_rcss = svfs.ResolveConfinedOverlayAsset(*hud, "cross.rcss", SemanticNamespace::Overlays);
    CHECK_FALSE(cross_mount_rcss.has_value());
    CHECK(cross_mount_rcss.error() == SemanticError::CrossMountEscape);

    const auto cross_mount_font =
        svfs.ResolveConfinedOverlayAsset(*hud, "assets/fonts/ui_r8.png", SemanticNamespace::Fonts);
    CHECK_FALSE(cross_mount_font.has_value());
    CHECK(cross_mount_font.error() == SemanticError::CrossMountEscape);

    CHECK_FALSE(svfs.ResolveConfinedOverlayAsset(*hud, "../fonts/ui_r8.png", SemanticNamespace::Fonts).has_value());
}

TEST_CASE("semantic_vfs: cgltf_static_model_and_uri_confinement") {
    const std::vector<byte> glb = MakeMinimalTriangleGlb();
    const auto parsed = ParseStaticGlb(ByteSpan{glb});
    REQUIRE(parsed.has_value());
    REQUIRE(parsed->vertices.size() == 3u);
    REQUIRE(parsed->indices.size() == 3u);
    CHECK(parsed->indices[0] == 0u);
    CHECK(parsed->indices[1] == 1u);
    CHECK(parsed->indices[2] == 2u);
    CHECK(parsed->vertices[1].position.x == doctest::Approx(1.0f));
    CHECK(parsed->vertices[1].uv.x == doctest::Approx(1.0f));
    CHECK(parsed->vertices[2].color.b == doctest::Approx(1.0f));
    CHECK(parsed->vertices[0].normal.z == doctest::Approx(1.0f));

    const std::vector<byte> bin = MakeTriangleBinBuffer();
    const auto tex = MakeValidRgbaPng(1u, 1u, 0xFFu, 0x00u, 0x00u, 0xFFu);

    auto base_mount = io::MakeMemoryMount({
        {"assets/models/crate/crate.gltf", ToTextBytes(MakeTriangleGltfJson("crate.bin", "crate.png"))},
        {"assets/models/crate/crate.bin", bin},
        {"assets/models/crate/crate.png", tex},
        {"assets/models/cross/mesh.bin", bin},
    });
    auto top_mount = io::MakeMemoryMount({
        {"assets/models/cross/mesh.gltf", ToTextBytes(MakeTriangleGltfJson("mesh.bin", {}))},
        {"assets/models/escape_dotdot.gltf", ToTextBytes(MakeTriangleGltfJson("../crate/crate.bin", {}))},
        {"assets/models/escape_abs.gltf", ToTextBytes(MakeTriangleGltfJson("/etc/passwd", {}))},
        {"assets/models/escape_data.gltf",
         ToTextBytes(MakeTriangleGltfJson("data:application/octet-stream;base64,AAAA", {}))},
        {"assets/models/escape_http.gltf", ToTextBytes(MakeTriangleGltfJson("http://example.invalid/a.bin", {}))},
        {"assets/models/escape_img.gltf", ToTextBytes(MakeTriangleGltfJson("ok.bin", "https://example.invalid/x.png"))},
        {"assets/models/ok.bin", bin},
    });
    REQUIRE(base_mount.has_value());
    REQUIRE(top_mount.has_value());

    SemanticVfs svfs;
    (void)svfs.AddMount(*base_mount, 10, "pack.base");
    (void)svfs.AddMount(*top_mount, 20, "pack.top");

    const auto crate = LoadSemanticModel(svfs, "crate/crate");
    REQUIRE(crate.has_value());
    CHECK(crate->vertices.size() == 3u);
    REQUIRE(crate->image_paths.size() == 1u);
    CHECK(crate->image_paths[0] == "assets/models/crate/crate.png");

    // Cross-mount .bin and URI escapes MUST be rejected.
    for (const StrView bad :
         {"cross/mesh", "escape_dotdot", "escape_abs", "escape_data", "escape_http", "escape_img"}) {
        const auto res = LoadSemanticModel(svfs, bad);
        CHECK_FALSE_MESSAGE(res.has_value(), "expected rejection for model " << bad);
        CHECK(res.error() == SemanticError::CrossMountEscape);
    }
}

TEST_CASE("semantic_vfs: unified_mount_first_precedence_and_thread_safety") {
    // Low-priority mount has higher-preference extension (.opus); high-priority mount has lower-preference (.wav).
    // Both core::SemanticVfs and core::ResolveSemanticPath(io::Vfs) MUST pick the high-priority mount's .wav!
    auto base_mount = io::MakeMemoryMount({
        {"assets/audio/startup.opus", ToTextBytes("BASE_OPUS")},
        {"assets/audio/only_base.opus", ToTextBytes("ONLY_BASE_OPUS")},
    });
    auto high_mount = io::MakeMemoryMount({
        {"assets/audio/startup.wav", ToTextBytes("HIGH_WAV")},
    });
    REQUIRE(base_mount.has_value());
    REQUIRE(high_mount.has_value());

    SemanticVfs svfs;
    const auto base_id = svfs.AddMount(*base_mount, 10, "pack.base");
    const auto high_id = svfs.AddMount(*high_mount, 20, "pack.override");
    CHECK(svfs.PublishedGeneration() == 2u);

    const auto svfs_hit = svfs.Resolve(SemanticNamespace::Audio, "startup");
    REQUIRE(svfs_hit.has_value());
    CHECK(svfs_hit->pack_id == "pack.override");
    CHECK(svfs_hit->path == "assets/audio/startup.wav");
    CHECK(svfs_hit->extension == ".wav");

    const io::Vfs vfs = svfs.BuildVfs();
    const auto vfs_hit = ResolveSemanticPath(vfs, SemanticNamespace::Audio, "startup");
    REQUIRE(vfs_hit.has_value());
    CHECK(vfs_hit->path == "assets/audio/startup.wav");
    CHECK(vfs_hit->extension == ".wav");

    // Fallback to lower mount still selects its preferred extension when absent from high mount.
    const auto base_hit = ResolveSemanticPath(vfs, SemanticNamespace::Audio, "only_base");
    REQUIRE(base_hit.has_value());
    CHECK(base_hit->path == "assets/audio/only_base.opus");
    CHECK(base_hit->extension == ".opus");

    // Same-priority cross-extension conflict MUST return Ambiguous in ResolveSemanticPath too.
    auto rival_mount = io::MakeMemoryMount({{"assets/audio/only_base.wav", ToTextBytes("RIVAL_WAV")}});
    REQUIRE(rival_mount.has_value());
    io::Vfs conflict_vfs;
    (void)conflict_vfs.Add(*base_mount, 10);
    (void)conflict_vfs.Add(*rival_mount, 10);
    const auto conflict = ResolveSemanticPath(conflict_vfs, SemanticNamespace::Audio, "only_base");
    CHECK_FALSE(conflict.has_value());
    CHECK(conflict.error() == SemanticError::Ambiguous);

    // Concurrent reads + generation bumps under std::shared_mutex remain race-free.
    CHECK(svfs.BumpGeneration(base_id));
    CHECK(svfs.BumpGeneration(high_id));
    CHECK(svfs.PublishedGeneration() == 4u);
}

#if defined(ENGINE_HAS_AV1)
namespace {

class SyntheticStreamingWebmSource final : public io::ByteSource {
public:
    SyntheticStreamingWebmSource(std::vector<u8> prefix, u64 total_size, u64 cluster2_offset, std::vector<u8> cluster2)
        : m_prefix(std::move(prefix)), m_total_size(total_size), m_cluster2_offset(cluster2_offset),
          m_cluster2(std::move(cluster2)) {}

    [[nodiscard]] u64 size() const noexcept override { return m_total_size; }

    [[nodiscard]] std::expected<usize, io::ReadError> ReadAt(u64 offset, MutByteSpan out) const override {
        if (offset > m_total_size) return std::unexpected(io::ReadError::OutOfRange);
        const usize n = static_cast<usize>(std::min<u64>(static_cast<u64>(out.size()), m_total_size - offset));
        ++read_calls;
        total_bytes_read += static_cast<u64>(n);
        max_single_read = std::max(max_single_read, n);
        max_offset_read = std::max(max_offset_read, offset + static_cast<u64>(n));

        std::memset(out.data(), 0, n);
        CopyOverlap(offset, out.first(n), 0u, m_prefix);
        CopyOverlap(offset, out.first(n), m_cluster2_offset, m_cluster2);
        return n;
    }

    mutable u64 read_calls = 0u;
    mutable u64 total_bytes_read = 0u;
    mutable usize max_single_read = 0u;
    mutable u64 max_offset_read = 0u;

private:
    static void CopyOverlap(u64 read_off, MutByteSpan dst, u64 region_off, const std::vector<u8>& src) {
        const u64 read_end = read_off + static_cast<u64>(dst.size());
        const u64 region_end = region_off + static_cast<u64>(src.size());
        const u64 lo = std::max(read_off, region_off);
        const u64 hi = std::min(read_end, region_end);
        if (lo >= hi) return;
        std::memcpy(dst.data() + static_cast<usize>(lo - read_off), src.data() + static_cast<usize>(lo - region_off),
                    static_cast<usize>(hi - lo));
    }

    std::vector<u8> m_prefix;
    u64 m_total_size = 0u;
    u64 m_cluster2_offset = 0u;
    std::vector<u8> m_cluster2;
};

void PushBe64Vint(std::vector<u8>& out, u64 value) {
    out.push_back(0x01u);
    for (int shift = 48; shift >= 0; shift -= 8) {
        out.push_back(static_cast<u8>((value >> static_cast<unsigned>(shift)) & 0xFFu));
    }
}

} // namespace

TEST_CASE("format_adapters: webm_streaming_bounded_window_no_full_file_buffering") {
    // Build a synthetic 80 MiB WebM ByteSource (zero 80 MiB RAM allocation) with:
    // EBML Header + Segment(unknown) + Tracks(V_AV1 320x240 + A_OPUS 2ch) + Cluster 1 (with 80 MiB Void gap) +
    // Cluster 2.
    std::vector<u8> prefix = {
        // EBML header (ID 0x1A45DFA3, size 5)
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
        // TrackEntry #1 (AV1 320x240)
        0xAE,
        0x9B,
        0xD7,
        0x81,
        0x01,
        0x86,
        0x85,
        'V',
        '_',
        'A',
        'V',
        '1',
        0xE0,
        0x88,
        0xB0,
        0x82,
        0x01,
        0x40,
        0xBA,
        0x82,
        0x00,
        0xF0,
        0x23,
        0xE3,
        0x83,
        0x83,
        0x01,
        0xF4,
        0x00,
        // TrackEntry #2 (Opus 2ch)
        0xAE,
        0x90,
        0xD7,
        0x81,
        0x02,
        0x86,
        0x86,
        'A',
        '_',
        'O',
        'P',
        'U',
        'S',
        0xE1,
        0x83,
        0x9F,
        0x81,
        0x02,
        // Cluster 1 (ID 0x1F43B675, explicit size = 10B: one 8B audio SimpleBlock for track 2)
        0x1F,
        0x43,
        0xB6,
        0x75,
        0x8A,
        // SimpleBlock (ID 0xA3, size 8): track 2 (0x82), timecode 0x0000, flags 0x00, 4B payload
        0xA3,
        0x88,
        0x82,
        0x00,
        0x00,
        0x00,
        0xDE,
        0xAD,
        0xBE,
        0xEF,
    };

    // Insert a Void element (ID 0xEC) spanning 80 MiB so Cluster 2 starts past 80 MiB.
    constexpr u64 kGapPayloadBytes = u64{80} * kBytesPerMiB;
    prefix.push_back(0xECu);
    PushBe64Vint(prefix, kGapPayloadBytes);
    const u64 cluster2_offset = static_cast<u64>(prefix.size()) + kGapPayloadBytes;

    // Cluster 2: empty finite cluster at the 80 MiB mark.
    std::vector<u8> cluster2 = {0x1F, 0x43, 0xB6, 0x75, 0x80};
    const u64 total_size = cluster2_offset + static_cast<u64>(cluster2.size());

    auto source = std::make_shared<SyntheticStreamingWebmSource>(std::move(prefix), total_size, cluster2_offset,
                                                                 std::move(cluster2));
    auto movie = core::OpenWebmAv1Movie(source);
    REQUIRE(movie.has_value());
    CHECK((*movie)->Width() == 320u);
    CHECK((*movie)->Height() == 240u);
    CHECK((*movie)->AudioSampleRate() == 48000u);
    CHECK((*movie)->AudioChannels() == 2u);

    // Open() MUST NOT read or buffer the 80 MiB source; only the initial bounded window is read.
    CHECK(source->total_bytes_read <= usize{64} * 1024u);
    CHECK(source->max_single_read <= usize{64} * 1024u);
    CHECK(source->max_offset_read <= usize{64} * 1024u);

    // Streaming through the video track skips both the audio block and the 80 MiB Void gap via seeks,
    // reaching EOF cleanly without ever reading the 80 MiB gap into RAM!
    std::vector<byte> rgba;
    CHECK_FALSE((*movie)->DecodeNextFrameRgba(rgba));
    CHECK((*movie)->HasEnded());
    CHECK(source->max_single_read <= usize{64} * 1024u);
    CHECK(source->total_bytes_read <= usize{128} * 1024u);
}
#endif

} // namespace
