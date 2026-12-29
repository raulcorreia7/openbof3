#include <engine/core/bytes.hpp>
#include <engine/core/format_adapters.hpp>
#include <engine/core/jobs/jobs.hpp>
#include <engine/core/memory/arena.hpp>
#include <engine/core/profile.hpp>
#include <engine/core/vfs/async_vfs.hpp>
#include <engine/core/vfs/source.hpp>

#include <algorithm>
#include <array>
#include <cstring>
#include <doctest/doctest.h>
#include <fixtures/test_helpers.hpp>
#include <limits>
#include <vector>

namespace {

using namespace core;
using fixtures::ToBytes;

constexpr u8 kRed1x1Png[] = {
    0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00,
    0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x08, 0x06, 0x00, 0x00, 0x00, 0x1F, 0x15, 0xC4, 0x89, 0x00, 0x00, 0x00,
    0x0D, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9C, 0x63, 0xF8, 0xCF, 0xC0, 0xF0, 0x1F, 0x00, 0x05, 0x00, 0x01, 0xFF,
    0x89, 0x99, 0x3D, 0x1D, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82,
};

constexpr u8 kMinimalWebm[] = {
    0x1A, 0x45, 0xDF, 0xA3, 0x85, 0x42, 0x82, 0x82, 'w',  'm',  0x18, 0x53, 0x80, 0x67, 0xFF, 0x16, 0x54,
    0xAE, 0x6B, 0xAF, 0xAE, 0x9B, 0xD7, 0x81, 0x01, 0x86, 0x85, 'V',  '_',  'A',  'V',  '1',  0xE0, 0x88,
    0xB0, 0x82, 0x01, 0x40, 0xBA, 0x82, 0x00, 0xF0, 0x23, 0xE3, 0x83, 0x83, 0x01, 0xF4, 0x00, 0xAE, 0x90,
    0xD7, 0x81, 0x02, 0x86, 0x86, 'A',  '_',  'O',  'P',  'U',  'S',  0xE1, 0x83, 0x9F, 0x81, 0x02,
};

ByteSpan AsSpan(const auto& c) {
    return ByteSpan{reinterpret_cast<const byte*>(std::data(c)), std::size(c)};
}

void PushBe32(std::vector<byte>& out, u32 v) {
    out.push_back(static_cast<byte>((v >> 24u) & 0xFFu));
    out.push_back(static_cast<byte>((v >> 16u) & 0xFFu));
    out.push_back(static_cast<byte>((v >> 8u) & 0xFFu));
    out.push_back(static_cast<byte>(v & 0xFFu));
}

void PushPngChunk(std::vector<byte>& out, const char type[4], ByteSpan payload) {
    PushBe32(out, static_cast<u32>(payload.size()));
    const usize off = out.size();
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<byte>(type[i]));
    out.insert(out.end(), payload.begin(), payload.end());
    PushBe32(out, fixtures::Crc32Ieee(ByteSpan{out}.subspan(off)));
}

std::vector<byte> MakePng(u32 w, u32 h, bool with_idat, u8 r = 0u, u8 g = 0u, u8 b = 0u, u8 a = 0xFFu) {
    std::vector<byte> out = {byte{0x89}, byte{0x50}, byte{0x4E}, byte{0x47},
                             byte{0x0D}, byte{0x0A}, byte{0x1A}, byte{0x0A}};
    std::vector<byte> ihdr;
    PushBe32(ihdr, w);
    PushBe32(ihdr, h);
    for (u8 v : {u8{8}, u8{6}, u8{0}, u8{0}, u8{0}}) ihdr.push_back(static_cast<byte>(v));
    PushPngChunk(out, "IHDR", ihdr);
    if (with_idat) {
        const usize row = 1u + static_cast<usize>(w) * kRgbaChannels;
        std::vector<u8> raw(row * h, 0u);
        for (u32 y = 0u; y < h; ++y) {
            for (u32 x = 0u; x < w; ++x) {
                const usize p = static_cast<usize>(y) * row + 1u + static_cast<usize>(x) * kRgbaChannels;
                raw[p] = r;
                raw[p + 1u] = g;
                raw[p + 2u] = b;
                raw[p + 3u] = a;
            }
        }
        std::vector<byte> z{byte{0x78}, byte{0x01}};
        for (usize off = 0u; off < raw.size(); off += 65535u) {
            const usize chunk = std::min<usize>(65535u, raw.size() - off);
            z.push_back((off + chunk == raw.size()) ? byte{0x01} : byte{0x00});
            const auto len = static_cast<u16>(chunk);
            fixtures::AppendLe16(z, len);
            fixtures::AppendLe16(z, static_cast<u16>(~len));
            const auto* ptr = reinterpret_cast<const byte*>(raw.data() + off);
            z.insert(z.end(), ptr, ptr + chunk);
        }
        u32 s1 = 1u;
        u32 s2 = 0u;
        for (u8 v : raw) {
            s1 = (s1 + v) % 65521u;
            s2 = (s2 + s1) % 65521u;
        }
        PushBe32(z, (s2 << 16u) | s1);
        PushPngChunk(out, "IDAT", z);
    }
    PushPngChunk(out, "IEND", {});
    return out;
}

std::vector<byte> MakeKtx2(u32 vk_fmt, u32 w, u32 h, u32 levels, const std::vector<std::vector<u8>>& mips,
                           u32 supercomp = 0u, const std::vector<u64>& uncomp_lens = {}) {
    static constexpr u8 kMagic[12] = {0xAB, 0x4B, 0x54, 0x58, 0x20, 0x32, 0x30, 0xBB, 0x0D, 0x0A, 0x1A, 0x0A};
    const u32 n = levels == 0u ? 1u : levels;
    const usize tbl_end = 80u + static_cast<usize>(n) * 24u;
    std::vector<byte> out(tbl_end, byte{0});
    std::memcpy(out.data(), kMagic, 12u);
    fixtures::PutLe32(out, 12u, vk_fmt);
    fixtures::PutLe32(out, 20u, w);
    fixtures::PutLe32(out, 24u, h);
    fixtures::PutLe32(out, 40u, levels);
    fixtures::PutLe32(out, 44u, supercomp);
    usize off = tbl_end;
    for (u32 i = 0u; i < n; ++i) {
        const auto& d = mips[i];
        const usize e = 80u + static_cast<usize>(i) * 24u;
        StoreLe(out.data() + e, static_cast<u64>(off));
        StoreLe(out.data() + e + 8u, static_cast<u64>(d.size()));
        StoreLe(out.data() + e + 16u, i < uncomp_lens.size() ? uncomp_lens[i] : static_cast<u64>(d.size()));
        for (u8 v : d) out.push_back(static_cast<byte>(v));
        off += d.size();
    }
    return out;
}

std::vector<byte> MakeTriangleBin() {
    std::vector<byte> bin;
    bin.reserve(152u);
    auto push_f = [&](f32 v) {
        u32 b = 0u;
        std::memcpy(&b, &v, 4u);
        AppendLe<u32>(bin, b);
    };
    for (f32 v : {0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 1.f, 0.f, 0.f, 1.f,
                  0.f, 0.f, 1.f, 0.f, 0.f, 1.f, 1.f, 0.f, 0.f, 1.f, 0.f, 1.f, 0.f, 1.f, 0.f, 0.f, 1.f, 1.f})
        push_f(v);
    for (u16 idx : {u16{0}, u16{1}, u16{2}, u16{0}}) AppendLe<u16>(bin, idx);
    return bin;
}

Str MakeTriangleGltfJson(StrView buf_uri, StrView img_uri) {
    Str j = R"({"asset":{"version":"2.0"},"buffers":[{"byteLength":152)";
    if (!buf_uri.empty()) j += Str(R"(,"uri":")") + Str(buf_uri) + '"';
    j += R"(}],"bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36,"target":34962},)"
         R"({"buffer":0,"byteOffset":36,"byteLength":36,"target":34962},)"
         R"({"buffer":0,"byteOffset":72,"byteLength":24,"target":34962},)"
         R"({"buffer":0,"byteOffset":96,"byteLength":48,"target":34962},)"
         R"({"buffer":0,"byteOffset":144,"byteLength":6,"target":34963}],"accessors":[)"
         R"({"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]},)"
         R"({"bufferView":1,"componentType":5126,"count":3,"type":"VEC3"},)"
         R"({"bufferView":2,"componentType":5126,"count":3,"type":"VEC2"},)"
         R"({"bufferView":3,"componentType":5126,"count":3,"type":"VEC4"},)"
         R"({"bufferView":4,"componentType":5123,"count":3,"type":"SCALAR"}],)";
    if (!img_uri.empty()) j += Str(R"("images":[{"uri":")") + Str(img_uri) + R"("}],)";
    return j +
           R"("meshes":[{"primitives":[{"attributes":{"POSITION":0,"NORMAL":1,"TEXCOORD_0":2,"COLOR_0":3},"indices":4}]}]})";
}

std::vector<byte> MakeTriangleGlb() {
    Str j = MakeTriangleGltfJson({}, {});
    while ((j.size() % 4u) != 0u) j.push_back(' ');
    const auto bin = MakeTriangleBin();
    std::vector<byte> glb;
    AppendLe<u32>(glb, 0x46546C67u);
    AppendLe<u32>(glb, 2u);
    AppendLe<u32>(glb, static_cast<u32>(28u + j.size() + bin.size()));
    AppendLe<u32>(glb, static_cast<u32>(j.size()));
    AppendLe<u32>(glb, 0x4E4F534Au);
    for (char c : j) glb.push_back(static_cast<byte>(c));
    AppendLe<u32>(glb, static_cast<u32>(bin.size()));
    AppendLe<u32>(glb, 0x004E4942u);
    glb.insert(glb.end(), bin.begin(), bin.end());
    return glb;
}

TEST_CASE("format_adapters: heap_purge, standard adapters, Wuffs multi-format, and image limits") {
    ENGINE_PROFILE_ZONE_NAMED("test_heap_purge");
    void* hp = HeapAlloc(1024u, 64u);
    REQUIRE(hp != nullptr);
    CHECK((reinterpret_cast<uptr>(hp) % 64u) == 0u);
    HeapFree(hp);
    PurgeHeapMemory();

    FormatRegistry reg;
    RegisterStandardFormatAdapters(reg);
    CHECK((StrView(ImageDecoderBackendName()) == "wuffs" && StrView(Ktx2DecoderBackendName()) == "builtin"));

    auto check_1x1 = [&](StrID fmt, ByteSpan data, std::array<byte, 4> rgba) {
        auto res = reg.Decode(fmt, data);
        REQUIRE(res);
        auto img = std::static_pointer_cast<const DecodedImage>(res->custom);
        REQUIRE((img && img->width == 1u && img->height == 1u && img->rgba8.size() == 4u));
        CHECK((img->rgba8[0] == rgba[0] && img->rgba8[1] == rgba[1] && img->rgba8[2] == rgba[2] &&
               img->rgba8[3] == rgba[3]));
    };

    check_1x1(kFormatPng, AsSpan(kRed1x1Png), {byte{0xFF}, byte{0x00}, byte{0x00}, byte{0xFF}});

    // CSV & WebM basic open/reject.
    auto csv_res = reg.Decode(kFormatCsv, ToBytes("id,name,cost\n1,Herb,8\n2,Vitamin,50\n"));
    REQUIRE(csv_res);
    auto csv = std::static_pointer_cast<const DecodedCSV>(csv_res->custom);
    CHECK((csv && csv->rows.size() == 3u && csv->rows[1][1] == "Herb" && csv->rows[2][2] == "50"));
    CHECK_FALSE(reg.Decode(kFormatWebm, ToBytes("not_a_webm_stream")).has_value());
    auto wmv = OpenWebmAv1Movie(AsSpan(kMinimalWebm));
#if defined(ENGINE_HAS_AV1)
    REQUIRE(wmv);
    CHECK(((*wmv)->Codec() == MovieCodec::Av1Webm && (*wmv)->Width() == 320u && (*wmv)->Height() == 240u &&
           (*wmv)->AudioSampleRate() == 48000u && (*wmv)->AudioChannels() == 2u));
#else
    CHECK_FALSE(wmv.has_value());
#endif

    // Wuffs JPEG, BMP, GIF, TGA, WebP, QOI + guarded stb_image PPM fallback.
    static constexpr u8 kJpeg[] = {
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
    auto jres = reg.Decode(kFormatJpeg, AsSpan(kJpeg));
    REQUIRE(jres);
    auto jimg = std::static_pointer_cast<const DecodedImage>(jres->custom);
    CHECK((jimg && jimg->width == 1u && static_cast<u8>(jimg->rgba8[0]) > 240u &&
           static_cast<u8>(jimg->rgba8[1]) < 15u && static_cast<u8>(jimg->rgba8[2]) < 15u &&
           jimg->rgba8[3] == byte{0xFF}));

    static constexpr u8 kBmp[] = {0x42, 0x4D, 0x3A, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x36, 0x00,
                                  0x00, 0x00, 0x28, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x00,
                                  0x00, 0x00, 0x01, 0x00, 0x18, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04, 0x00,
                                  0x00, 0x00, 0xC4, 0x0E, 0x00, 0x00, 0xC4, 0x0E, 0x00, 0x00, 0x00, 0x00,
                                  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0x00, 0x00};
    static constexpr u8 kGif[] = {0x47, 0x49, 0x46, 0x38, 0x37, 0x61, 0x01, 0x00, 0x01, 0x00, 0x81,
                                  0x00, 0x00, 0x00, 0x00, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                                  0x00, 0x00, 0x00, 0x2C, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01,
                                  0x00, 0x00, 0x08, 0x04, 0x00, 0x01, 0x04, 0x04, 0x00, 0x3B};
    static constexpr u8 kTga[] = {0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
                                  0x01, 0x00, 0x01, 0x00, 0x18, 0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00, 0x00,
                                  0x00, 0x00, 0x00, 0x00, 0x00, 0x54, 0x52, 0x55, 0x45, 0x56, 0x49, 0x53,
                                  0x49, 0x4F, 0x4E, 0x2D, 0x58, 0x46, 0x49, 0x4C, 0x45, 0x2E, 0x00};
    static constexpr u8 kWebp[] = {0x52, 0x49, 0x46, 0x46, 0x1C, 0x00, 0x00, 0x00, 0x57, 0x45, 0x42, 0x50,
                                   0x56, 0x50, 0x38, 0x4C, 0x0F, 0x00, 0x00, 0x00, 0x2F, 0x00, 0x00, 0x00,
                                   0x00, 0x07, 0xD0, 0xFF, 0x88, 0xFE, 0x07, 0x22, 0xA2, 0xFF, 0x01, 0x00};
    static constexpr u8 kQoi[] = {0x71, 0x6F, 0x69, 0x66, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x04, 0x00,
                                  0xFF, 0x11, 0x22, 0x33, 0xCC, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01};
    static constexpr u8 kPpm[] = {'P', '6', '\n', '1', ' ', '1', '\n', '2', '5', '5', '\n', 0x12, 0x34, 0x56};
    check_1x1(kFormatBmp, AsSpan(kBmp), {byte{0x00}, byte{0xFF}, byte{0x00}, byte{0xFF}});
    check_1x1(kFormatGif, AsSpan(kGif), {byte{0x00}, byte{0x00}, byte{0xFF}, byte{0xFF}});
    check_1x1(kFormatTga, AsSpan(kTga), {byte{0xFF}, byte{0xFF}, byte{0x00}, byte{0xFF}});
    check_1x1(kFormatWebp, AsSpan(kWebp), {byte{0x00}, byte{0xFF}, byte{0x00}, byte{0xFF}});
    check_1x1(kFormatQoi, AsSpan(kQoi), {byte{0x11}, byte{0x22}, byte{0x33}, byte{0xCC}});
    check_1x1(kFormatImage, AsSpan(kPpm), {byte{0x12}, byte{0x34}, byte{0x56}, byte{0xFF}});

    // Oversized & malicious PNG/PPM rejections + configurable decode limits.
    for (const auto& bad : {MakePng(20000u, 20000u, false), MakePng(16384u, 16384u, false), MakePng(0u, 16u, false)}) {
        const auto r = reg.Decode(kFormatPng, bad);
        CHECK((!r && r.error() == AssetError::DecodeFailed));
    }
    static constexpr u8 kCorruptPng[] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0xDE, 0xAD, 0xBE, 0xEF};
    CHECK(reg.Decode(kFormatPng, AsSpan(kCorruptPng)).error() == AssetError::DecodeFailed);
    for (const StrView ppm : {"P6\n20000 20000\n255\n000", "P6\n16384 16384\n255\n000"})
        CHECK(reg.Decode(kFormatImage, ToBytes(ppm)).error() == AssetError::DecodeFailed);

    CHECK((!ImageDimensionsAllowed(20000u, 1u) && ImageDimensionsAllowed(20000u, 1u, ImageDecodeLimits::Unbounded()) &&
           !ImageDimensionsAllowed(0u, 1u, ImageDecodeLimits::Unbounded()) &&
           !ImageDimensionsAllowed(1u, 0u, ImageDecodeLimits::Unbounded()) &&
           !ImageDimensionsAllowed(std::numeric_limits<u64>::max(), 2u, ImageDecodeLimits::Unbounded()) &&
           !ImageDimensionsAllowed(std::numeric_limits<u32>::max(), std::numeric_limits<u32>::max(),
                                   ImageDecodeLimits::Unbounded())));
    const auto wide_png = MakePng(20000u, 1u, true, 0x12u, 0x34u, 0x56u, 0xFFu);
    CHECK(DecodeImage(wide_png).error() == AssetError::DecodeFailed);
    const auto acc = DecodeImage(wide_png, ImageDecodeLimits::Unbounded());
    REQUIRE((acc && acc->width == 20000u && acc->height == 1u && acc->rgba8.size() == 80000u));
    CHECK((acc->rgba8[0] == byte{0x12} && acc->rgba8[3] == byte{0xFF} && acc->rgba8[79996] == byte{0x12} &&
           acc->rgba8[79999] == byte{0xFF}));
}

TEST_CASE("format_adapters: ktx2 channel orders, mip validation, bounds, and supercompression") {
    FormatRegistry reg;
    RegisterStandardFormatAdapters(reg);

    struct FmtCase {
        u32 fmt;
        u8 ch;
        bool bgr;
    };
    for (const FmtCase tc : std::array<FmtCase, 12>{{
             {9u, 1u, false},
             {15u, 1u, false},
             {16u, 2u, false},
             {22u, 2u, false},
             {23u, 3u, false},
             {29u, 3u, false},
             {30u, 3u, true},
             {36u, 3u, true},
             {37u, 4u, false},
             {43u, 4u, false},
             {44u, 4u, true},
             {50u, 4u, true},
         }}) {
        std::vector<u8> src(2u * tc.ch);
        for (u32 px = 0u; px < 2u; ++px)
            for (u32 c = 0u; c < tc.ch; ++c) src[px * tc.ch + c] = static_cast<u8>(0x10u * px + c + 1u);
        const auto res = reg.Decode(kFormatKtx2, MakeKtx2(tc.fmt, 2u, 1u, 1u, {src}));
        REQUIRE(res);
        const auto hdr = std::static_pointer_cast<const DecodedKTX2Header>(res->custom);
        REQUIRE((hdr && hdr->rgba8_level0.size() == 8u));
        for (u32 px = 0u; px < 2u; ++px) {
            const u8* p = src.data() + px * tc.ch;
            u8 r = p[0];
            const u8 g = tc.ch >= 2u ? p[1] : 0u;
            u8 b = tc.ch >= 3u ? p[2] : 0u;
            const u8 a = tc.ch == 4u ? p[3] : 0xFFu;
            if (tc.bgr) std::swap(r, b);
            CHECK((hdr->rgba8_level0[px * 4u] == static_cast<byte>(r) &&
                   hdr->rgba8_level0[px * 4u + 1u] == static_cast<byte>(g) &&
                   hdr->rgba8_level0[px * 4u + 2u] == static_cast<byte>(b) &&
                   hdr->rgba8_level0[px * 4u + 3u] == static_cast<byte>(a)));
        }
    }

    // 2x2 RGB8 with 2 mips + malformed length/offset/overlap/truncation checks.
    const std::vector<std::vector<u8>> mips = {{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11}, {0xAA, 0xBB, 0xCC}};
    auto ktx2 = MakeKtx2(23u, 2u, 2u, 2u, mips);
    auto res = reg.Decode(kFormatKtx2, ktx2);
    REQUIRE(res);
    auto hdr = std::static_pointer_cast<const DecodedKTX2Header>(res->custom);
    CHECK((hdr && hdr->levels.size() == 2u && hdr->levels[1].byte_length == 3u && hdr->rgba8_level0.size() == 16u &&
           hdr->rgba8_level0[0] == byte{0x00} && hdr->rgba8_level0[2] == byte{0x02} &&
           hdr->rgba8_level0[3] == byte{0xFF}));

    CHECK_FALSE(reg.Decode(kFormatKtx2, ByteSpan{ktx2}.first(80u)));
    CHECK_FALSE(reg.Decode(kFormatKtx2, MakeKtx2(23u, 2u, 2u, 2u, mips, 0u, {12u, 4u})));
    CHECK_FALSE(reg.Decode(kFormatKtx2, MakeKtx2(23u, 2u, 2u, 3u, {mips[0], mips[1], mips[1]})));
    auto mut = [&](usize off, u64 val) {
        auto b = ktx2;
        StoreLe(b.data() + off, val);
        return b;
    };
    CHECK_FALSE(reg.Decode(kFormatKtx2, mut(80u + 24u + 8u, 4u)));    // wrong mip length
    CHECK_FALSE(reg.Decode(kFormatKtx2, mut(80u, 96u)));              // overlaps level table
    CHECK_FALSE(reg.Decode(kFormatKtx2, mut(88u, 0u)));               // zero length
    CHECK_FALSE(reg.Decode(kFormatKtx2, mut(80u, ktx2.size() + 1u))); // out of range
    CHECK_FALSE(reg.Decode(kFormatKtx2, mut(80u, std::numeric_limits<u64>::max())));
    CHECK_FALSE(reg.Decode(kFormatKtx2, mut(80u + 24u, 80u + 48u))); // overlapping mip ranges
    auto trunc = ktx2;
    trunc.pop_back();
    CHECK_FALSE(reg.Decode(kFormatKtx2, trunc));

    // Supercompressed container path preserved.
    const auto sc = MakeKtx2(0u, 1u, 1u, 1u, {{0x10, 0x20, 0x30, 0x40}}, 1u);
    const auto sc_res = reg.Decode(kFormatKtx2, sc);
    REQUIRE(sc_res);
    const auto sc_hdr = std::static_pointer_cast<const DecodedKTX2Header>(sc_res->custom);
    CHECK((sc_hdr && sc_hdr->supercompression_scheme == 1u && sc_hdr->rgba8_level0.empty() &&
           sc_res->bytes.size() == sc.size() && sc_hdr->levels.size() == 1u && sc_hdr->levels[0].byte_length == 4u));
}

#if defined(ENGINE_HAS_AV1)
TEST_CASE("format_adapters: webm bounds rejection and 80 MiB streaming bounded window") {
    static constexpr u8 kBad1[] = {0x1A, 0x45, 0xDF, 0xA3, 0xFF, 0x42, 0x82, 0x82,
                                   'w',  'm',  0x18, 0x53, 0x80, 0x67, 0xFF, 0x00};
    static constexpr u8 kBad2[] = {0x1A, 0x45, 0xDF, 0xA3, 0x01, 0xFF, 0xFF, 0xFF, 0xFF,
                                   0xFF, 0xFF, 0xFE, 0x18, 0x53, 0x80, 0x67, 0xFF, 0x00};
    static constexpr u8 kBad3[] = {0x1A, 0x45, 0xDF, 0xA3, 0x85, 0x42, 0x82, 0x82, 'w',  'm',  0x18, 0x53, 0x80, 0x67,
                                   0xFF, 0x16, 0x54, 0xAE, 0x6B, 0x81, 0xAE, 0x85, 0xD7, 0x81, 0x01, 0x86, 0x81, 'V'};
    static constexpr u8 kBad4[] = {0x1A, 0x45, 0xDF, 0xA3, 0x85, 0x42, 0x82, 0x82, 'w',  'm',  0x18, 0x53, 0x80, 0x67,
                                   0xFF, 0x16, 0x54, 0xAE, 0x6B, 0x96, 0xAE, 0x94, 0xD7, 0x81, 0x01, 0x86, 0x85, 'V',
                                   '_',  'A',  'V',  '1',  0xE0, 0x88, 0xB0, 0x82, 0x01, 0x40, 0xBA, 0x82, 0x00, 0xF0,
                                   0x1F, 0x43, 0xB6, 0x75, 0xFF, 0xA3, 0xFE, 0x81, 0x00, 0x00, 0x00};
    for (const ByteSpan bad : {AsSpan(kBad1), AsSpan(kBad2), AsSpan(kBad3), AsSpan(kBad4)})
        CHECK_FALSE(OpenWebmAv1Movie(bad).has_value());

    // Synthetic 80 MiB streaming source: minimal WebM + Cluster 1 audio + 80 MiB Void gap + Cluster 2.
    class StreamSrc final : public io::ByteSource {
    public:
        StreamSrc(std::vector<u8> p, u64 tot, u64 c2o, std::vector<u8> c2)
            : m_p(std::move(p)), m_c2(std::move(c2)), m_tot(tot), m_c2o(c2o) {}
        u64 size() const noexcept override { return m_tot; }
        std::expected<usize, io::ReadError> ReadAt(u64 off, MutByteSpan out) const override {
            if (off > m_tot) return std::unexpected(io::ReadError::OutOfRange);
            const usize n = static_cast<usize>(std::min<u64>(out.size(), m_tot - off));
            total_read += n;
            max_read = std::max(max_read, n);
            max_off = std::max(max_off, off + n);
            std::memset(out.data(), 0, n);
            auto copy = [&](u64 ro, const std::vector<u8>& src) {
                const u64 lo = std::max(off, ro);
                const u64 hi = std::min(off + n, ro + src.size());
                if (lo < hi)
                    std::memcpy(out.data() + static_cast<usize>(lo - off), src.data() + static_cast<usize>(lo - ro),
                                static_cast<usize>(hi - lo));
            };
            copy(0u, m_p);
            copy(m_c2o, m_c2);
            return n;
        }
        mutable u64 total_read = 0u, max_off = 0u;
        mutable usize max_read = 0u;

    private:
        std::vector<u8> m_p, m_c2;
        u64 m_tot = 0u, m_c2o = 0u;
    };

    std::vector<u8> prefix(std::begin(kMinimalWebm), std::end(kMinimalWebm));
    const std::array<u8, 15> c1 = {0x1F, 0x43, 0xB6, 0x75, 0x8A, 0xA3, 0x88, 0x82,
                                   0x00, 0x00, 0x00, 0xDE, 0xAD, 0xBE, 0xEF};
    prefix.insert(prefix.end(), c1.begin(), c1.end());
    constexpr u64 kGap = u64{80} * kBytesPerMiB;
    prefix.push_back(0xECu);
    prefix.push_back(0x01u);
    for (int sh = 48; sh >= 0; sh -= 8) prefix.push_back(static_cast<u8>((kGap >> static_cast<unsigned>(sh)) & 0xFFu));
    const u64 c2o = prefix.size() + kGap;
    std::vector<u8> c2 = {0x1F, 0x43, 0xB6, 0x75, 0x80};
    auto src = std::make_shared<StreamSrc>(std::move(prefix), c2o + c2.size(), c2o, std::move(c2));
    auto mv = OpenWebmAv1Movie(src);
    REQUIRE(mv);
    CHECK(((*mv)->Width() == 320u && (*mv)->Height() == 240u && (*mv)->AudioSampleRate() == 48000u &&
           (*mv)->AudioChannels() == 2u && src->total_read <= 65536u && src->max_read <= 65536u &&
           src->max_off <= 65536u));
    std::vector<byte> rgba;
    CHECK((!(*mv)->DecodeNextFrameRgba(rgba) && (*mv)->HasEnded() && src->max_read <= 65536u &&
           src->total_read <= 131072u));
}
#endif

TEST_CASE("semantic_vfs: namespaces, winning-mount precedence, sprites, materials, fonts, movies, overlays, models") {
    REQUIRE(AllSemanticNamespaceSpecs().size() == kSemanticNamespaceCount);
    for (const auto& [path, ns] : std::array<std::pair<StrView, SemanticNamespace>, 11>{{
             {"assets/textures/ui/panel.ktx2", SemanticNamespace::Textures},
             {"assets/sprites/hero.png", SemanticNamespace::Sprites},
             {"assets/models/house.glb", SemanticNamespace::Models},
             {"assets/materials/stone.mat.toml", SemanticNamespace::Materials},
             {"assets/shaders/scene/scene.frag", SemanticNamespace::Shaders},
             {"assets/audio/startup.wav", SemanticNamespace::Audio},
             {"assets/fonts/ui.toml", SemanticNamespace::Fonts},
             {"assets/movies/intro.webm", SemanticNamespace::Movies},
             {"assets/locales/en.toml", SemanticNamespace::Locales},
             {"assets/overlays/hud.rml", SemanticNamespace::Overlays},
             {"assets/data/items.toml", SemanticNamespace::Data},
         }}) {
        CHECK(ClassifySemanticPath(path) == Opt<SemanticNamespace>{ns});
    }
    for (const StrView bad : {"../escape.png", "/abs/path.png", "data:image/png;base64,AAAA",
                              "http://example.invalid/x.png", "sub/%2e%2e/x.png"})
        CHECK_FALSE(IsSafeConfinedRelativeRef(bad));

    // Winning-mount-first precedence across textures & audio (SemanticVfs + ResolveSemanticPath(io::Vfs)).
    const auto ktx_b = MakeKtx2(37u, 1u, 1u, 1u, {{0x11, 0x22, 0x33, 0xFF}});
    const std::vector<byte> png_b(reinterpret_cast<const byte*>(kRed1x1Png),
                                  reinterpret_cast<const byte*>(kRed1x1Png) + sizeof(kRed1x1Png));
    auto ma = io::MakeMemoryMount({{"assets/textures/hero.ktx2", ktx_b},
                                   {"assets/textures/only_base.ktx2", ktx_b},
                                   {"assets/audio/startup.opus", ToBytes("BASE_OPUS")},
                                   {"assets/audio/only_base.opus", ToBytes("ONLY_BASE")}});
    auto mb =
        io::MakeMemoryMount({{"assets/textures/hero.png", png_b}, {"assets/audio/startup.wav", ToBytes("HIGH_WAV")}});
    auto mr = io::MakeMemoryMount(
        {{"assets/textures/only_base.png", png_b}, {"assets/audio/only_base.wav", ToBytes("RIVAL_WAV")}});
    REQUIRE((ma && mb && mr));

    SemanticVfs svfs;
    const auto ida = svfs.AddMount(*ma, 10, "pack.base");
    const auto idb = svfs.AddMount(*mb, 20, "pack.override");
    CHECK(svfs.PublishedGeneration() == 2u);
    const auto hero = svfs.Resolve(SemanticNamespace::Textures, "hero");
    REQUIRE((hero && hero->pack_id == "pack.override" && hero->path == "assets/textures/hero.png" &&
             hero->extension == ".png"));
    const auto lh = LoadSemanticTexture(svfs, "hero");
    const auto lb = LoadSemanticTexture(svfs, "only_base");
    CHECK((lh && !lh->from_ktx2 && lh->rgba8[0] == byte{0xFF} && lb && lb->from_ktx2 && lb->rgba8[0] == byte{0x11}));
    const auto ah = svfs.Resolve(SemanticNamespace::Audio, "startup");
    CHECK((ah && ah->pack_id == "pack.override" && ah->path == "assets/audio/startup.wav"));
    const io::Vfs vfs = svfs.BuildVfs();
    CHECK((ResolveSemanticPath(vfs, SemanticNamespace::Audio, "startup")->path == "assets/audio/startup.wav" &&
           ResolveSemanticPath(vfs, SemanticNamespace::Audio, "only_base")->path == "assets/audio/only_base.opus"));

    CHECK((svfs.BumpGeneration(idb) && svfs.ReadPrimary(*hero).error() == SemanticError::CrossMountEscape));
    (void)svfs.AddMount(*mr, 10, "pack.rival");
    CHECK((svfs.Resolve(SemanticNamespace::Textures, "only_base").error() == SemanticError::Ambiguous &&
           svfs.Generation(ida) == 1u));
    io::Vfs cvfs;
    (void)cvfs.Add(*ma, 10);
    (void)cvfs.Add(*mr, 10);
    CHECK(ResolveSemanticPath(cvfs, SemanticNamespace::Audio, "only_base").error() == SemanticError::Ambiguous);
    CHECK((svfs.BumpGeneration(ida) && svfs.PublishedGeneration() == 5u));

    // Sprites, materials, fonts, movies, overlays.
    const auto png42 = MakePng(4u, 2u, true, 0x20, 0x40, 0x80);
    const auto bm42 = MakePng(4u, 2u, true, 0xFF, 0xFF, 0x00);
    const auto png11 = MakePng(1u, 1u, true, 0x10, 0x20, 0x30);
    auto bm = io::MakeMemoryMount({
        {"assets/sprites/hero.png", png42},
        {"assets/sprites/hero_glow.png", bm42},
        {"assets/sprites/hero.meta.toml",
         ToBytes("fps = 15.0\nbrightmap = "
                 "\"hero_glow.png\"\n[[frames]]\nx=0\ny=0\nw=2\nh=2\npivot_x=0.5\npivot_y=1.0\n[[frames]]\nx=2\ny=0\nw="
                 "2\nh=2\npivot_px_x=1.0\npivot_px_y=1.0\n")},
        {"assets/materials/stone.mat.toml",
         ToBytes("albedo=\"textures/stone_albedo.png\"\nnormal=\"textures/stone_normal.png\"\nroughness=\"textures/"
                 "stone_rough.png\"\nmetallic=0.25\nbrightmap=\"textures/"
                 "stone_glow.png\"\nalpha_mode=\"mask\"\nalpha_cutoff=0.4\n")},
        {"assets/fonts/ui_r8.toml", ToBytes("kind=\"r8unorm\"\natlas=\"ui_r8.png\"\nwidth=1\nheight=1\nchannels=1\n")},
        {"assets/fonts/ui_r8.png", png11},
        {"assets/fonts/ui_msdf.toml", ToBytes("kind=\"msdf_rgb_linear\"\natlas=\"ui_msdf.png\"\nwidth=1\nheight="
                                              "1\nchannels=3\npx_range=4.0\nem_size=32.0\n")},
        {"assets/fonts/ui_msdf.png", png11},
        {"assets/movies/intro.webm", ToBytes("WEBM_STUB")},
        {"assets/overlays/hud.rml", ToBytes("<rml/>")},
        {"assets/overlays/hud.rcss", ToBytes("body {}")},
        {"assets/overlays/cross.rcss", ToBytes("p {}")},
    });
    auto tm = io::MakeMemoryMount({
        {"assets/sprites/split.png", png42},
        {"assets/sprites/split.meta.toml",
         ToBytes("fps=10\nbrightmap=\"hero_glow.png\"\n[[frames]]\nx=0\ny=0\nw=2\nh=2\n")},
        {"assets/overlays/hud.rml", ToBytes("<rml>top</rml>")},
        {"assets/overlays/hud.rcss", ToBytes("body { color: white; }")},
    });
    REQUIRE((bm && tm));
    SemanticVfs avfs;
    (void)avfs.AddMount(*bm, 10, "pack.base");
    (void)avfs.AddMount(*tm, 20, "pack.top");

    const auto sp = LoadSemanticSprite(avfs, "hero");
    REQUIRE((sp && sp->brightmap && sp->meta.frames.size() == 2u));
    CHECK((sp->meta.fps == doctest::Approx(15.0f) && sp->meta.frames[0].u0 == doctest::Approx(0.0f) &&
           sp->meta.frames[0].u1 == doctest::Approx(0.5f) && sp->meta.frames[1].u0 == doctest::Approx(0.5f) &&
           sp->meta.frames[1].u1 == doctest::Approx(1.0f) && sp->meta.frames[1].pivot_x == doctest::Approx(0.5f)));
    CHECK(LoadSemanticSprite(avfs, "split").error() == SemanticError::CrossMountEscape);
    CHECK_FALSE(ParseSpriteMetaToml("fps=12\n[[frames]]\nx=3\ny=0\nw=2\nh=2\n", 4u, 2u).has_value());
    CHECK_FALSE(ParseSpriteMetaToml("fps=-1\n[[frames]]\nx=0\ny=0\nw=1\nh=1\n", 4u, 2u).has_value());

    const auto mat = LoadSemanticMaterial(avfs, "stone");
    const auto fmat = LoadSemanticMaterial(avfs, "missing_material");
    CHECK((mat && mat->from_manifest && mat->albedo == "textures/stone_albedo.png" &&
           mat->alpha_mode == MaterialAlphaMode::Mask && mat->metallic_factor == doctest::Approx(0.25f) && fmat &&
           !fmat->from_manifest && fmat->alpha_mode == MaterialAlphaMode::Opaque));
    CHECK((!ParseMaterialToml("alpha_mode=\"invalid\"\n") && !ParseMaterialToml("albedo=\"../escape.png\"\n")));

    const auto r8 = LoadSemanticFontMeta(avfs, "ui_r8.toml");
    const auto msdf = LoadSemanticFontMeta(avfs, "ui_msdf.toml");
    CHECK((r8 && r8->kind == FontAtlasKind::ScalarCoverageR8 && r8->channels == 1u && msdf &&
           msdf->kind == FontAtlasKind::MsdfRgbLinear && msdf->channels == 3u && msdf->linear_color &&
           msdf->px_range == doctest::Approx(4.0f)));
    for (const StrView bad : {"kind=\"msdf\"\nsrgb=true\npx_range=4.0\n", "kind=\"msdf\"\nchannels=1\npx_range=4.0\n",
                              "kind=\"msdf\"\nchannels=3\n"})
        CHECK_FALSE(ParseFontAtlasMetaToml(bad).has_value());

    CHECK(avfs.Resolve(SemanticNamespace::Movies, "intro", {.av1_capable = true})->path == "assets/movies/intro.webm");
    CHECK(avfs.Resolve(SemanticNamespace::Movies, "intro", {.av1_capable = false}).error() ==
          SemanticError::UnsupportedCapability);

    const auto hud = avfs.Resolve(SemanticNamespace::Overlays, "hud.rml");
    REQUIRE((hud && hud->pack_id == "pack.top"));
    CHECK(avfs.ResolveConfinedOverlayAsset(*hud, "hud.rcss", SemanticNamespace::Overlays)->pack_id == "pack.top");
    CHECK(avfs.ResolveConfinedOverlayAsset(*hud, "cross.rcss", SemanticNamespace::Overlays).error() ==
          SemanticError::CrossMountEscape);
    CHECK(avfs.ResolveConfinedOverlayAsset(*hud, "assets/fonts/ui_r8.png", SemanticNamespace::Fonts).error() ==
          SemanticError::CrossMountEscape);
    CHECK_FALSE(avfs.ResolveConfinedOverlayAsset(*hud, "../fonts/ui_r8.png", SemanticNamespace::Fonts).has_value());

    // cgltf static GLB + URI confinement.
    const auto parsed = ParseStaticGlb(MakeTriangleGlb());
    REQUIRE((parsed && parsed->vertices.size() == 3u && parsed->indices == std::vector<u32>{0u, 1u, 2u}));
    CHECK((parsed->vertices[1].position.x == doctest::Approx(1.0f) &&
           parsed->vertices[1].uv.x == doctest::Approx(1.0f) && parsed->vertices[2].color.b == doctest::Approx(1.0f) &&
           parsed->vertices[0].normal.z == doctest::Approx(1.0f)));

    const auto bin = MakeTriangleBin();
    auto gm_base = io::MakeMemoryMount(
        {{"assets/models/crate/crate.gltf", ToBytes(MakeTriangleGltfJson("crate.bin", "crate.png"))},
         {"assets/models/crate/crate.bin", bin},
         {"assets/models/crate/crate.png", png11},
         {"assets/models/cross/mesh.bin", bin}});
    auto gm_top = io::MakeMemoryMount(
        {{"assets/models/cross/mesh.gltf", ToBytes(MakeTriangleGltfJson("mesh.bin", {}))},
         {"assets/models/escape_dotdot.gltf", ToBytes(MakeTriangleGltfJson("../crate/crate.bin", {}))},
         {"assets/models/escape_abs.gltf", ToBytes(MakeTriangleGltfJson("/etc/passwd", {}))},
         {"assets/models/escape_data.gltf",
          ToBytes(MakeTriangleGltfJson("data:application/octet-stream;base64,AAAA", {}))},
         {"assets/models/escape_http.gltf", ToBytes(MakeTriangleGltfJson("http://example.invalid/a.bin", {}))},
         {"assets/models/escape_img.gltf", ToBytes(MakeTriangleGltfJson("ok.bin", "https://example.invalid/x.png"))},
         {"assets/models/ok.bin", bin}});
    REQUIRE((gm_base && gm_top));
    SemanticVfs mvfs;
    (void)mvfs.AddMount(*gm_base, 10, "pack.base");
    (void)mvfs.AddMount(*gm_top, 20, "pack.top");
    const auto crate = LoadSemanticModel(mvfs, "crate/crate");
    CHECK((crate && crate->vertices.size() == 3u &&
           crate->image_paths == std::vector<Str>{"assets/models/crate/crate.png"}));
    for (const StrView bad : {"cross/mesh", "escape_dotdot", "escape_abs", "escape_data", "escape_http", "escape_img"})
        CHECK(LoadSemanticModel(mvfs, bad).error() == SemanticError::CrossMountEscape);
}

} // namespace
