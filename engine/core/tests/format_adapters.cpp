#include <engine/core/bytes.hpp>
#include <engine/core/format_adapters.hpp>
#include <engine/core/memory/arena.hpp>
#include <engine/core/vfs/async_vfs.hpp>
#include <engine/core/vfs/source.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <doctest/doctest.h>
#include <fixtures/test_helpers.hpp>
#include <limits>
#include <numeric>
#include <stdexcept>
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
    for (int sh = 24; sh >= 0; sh -= 8) out.push_back(static_cast<byte>((v >> static_cast<unsigned>(sh)) & 0xFFu));
}

void PushPngChunk(std::vector<byte>& out, const char type[4], ByteSpan payload) {
    PushBe32(out, static_cast<u32>(payload.size()));
    const usize off = out.size();
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<byte>(type[i]));
    out.insert(out.end(), payload.begin(), payload.end());
    PushBe32(out, fixtures::Crc32Ieee(ByteSpan{out}.subspan(off)));
}

std::vector<byte> MakePng(u32 w, u32 h, bool with_idat, u8 r = 0x12u) {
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
        for (u32 y = 0u; y < h; ++y)
            for (u32 x = 0u; x < w; ++x) {
                const usize p = static_cast<usize>(y) * row + 1u + static_cast<usize>(x) * kRgbaChannels;
                raw[p] = r;
                raw[p + 3u] = 0xFFu;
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

struct Ktx2MipChain {
    fixtures::Ktx2Extent extent;
    std::vector<std::vector<u8>> mips;

    [[nodiscard]] std::vector<byte> Encode(u32 vk_fmt, u32 supercomp = 0u, fixtures::Ktx2Metadata metadata = {}) const;
};

std::vector<byte> Ktx2MipChain::Encode(u32 vk_fmt, u32 supercomp, fixtures::Ktx2Metadata metadata) const {
    const auto [w, h, levels] = extent;
    const u32 n = levels == 0u ? 1u : levels;
    REQUIRE((w > 0u && h > 0u && mips.size() == n));
    auto out = fixtures::Ktx2Header(vk_fmt, extent, supercomp, metadata);
    // The index starts at level zero, but payloads start at the smallest mip.
    const usize texel_size = mips.front().size() / (static_cast<usize>(w) * h);
    if (!texel_size) throw std::invalid_argument("empty KTX2 texel");
    const usize alignment = supercomp == 0u ? std::lcm(texel_size, usize{4}) : 1u;
    for (u32 remaining = n; remaining > 0u; --remaining) {
        const u32 i = remaining - 1u;
        const auto& d = mips[i];
        const usize e = 80u + static_cast<usize>(i) * 24u;
        const usize off = (out.size() + alignment - 1u) / alignment * alignment;
        out.resize(off);
        StoreLe(out.data() + e, static_cast<u64>(off));
        StoreLe(out.data() + e + 16u, static_cast<u64>(d.size()));
        const auto raw = std::as_bytes(std::span{d});
        if (supercomp == 2u) {
            const auto compressed = io::ZstdCompress(raw);
            REQUIRE(compressed);
            out.insert(out.end(), compressed->begin(), compressed->end());
        } else {
            out.insert(out.end(), raw.begin(), raw.end());
        }
        StoreLe(out.data() + e + 8u, static_cast<u64>(out.size() - off));
    }
    return out;
}

std::vector<byte> MakeTriangleBin() {
    std::vector<byte> bin;
    for (f32 v : {0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 1.f, 0.f, 0.f, 1.f,
                  0.f, 0.f, 1.f, 0.f, 0.f, 1.f, 1.f, 0.f, 0.f, 1.f, 0.f, 1.f, 0.f, 1.f, 0.f, 0.f, 1.f, 1.f}) {
        u32 b = 0u;
        std::memcpy(&b, &v, 4u);
        AppendLe<u32>(bin, b);
    }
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
    j.replace(j.find("152"), 3, "176");
    j.insert(j.find("],\"accessors"), R"(,{"buffer":0,"byteOffset":152,"byteLength":24})");
    j.insert(j.find("],\"meshes"),
             R"(,{"bufferView":5,"componentType":5126,"count":3,"type":"SCALAR"},)"
             R"({"bufferView":5,"byteOffset":12,"componentType":5126,"count":3,"type":"SCALAR"})");
    j.insert(j.find("\"meshes"), R"("nodes":[{"name":"root","translation":[1,2,3],"children":[1]},{"mesh":0}],)"
                                 R"("animations":[{"name":"idle","samplers":[{"input":6,"output":0}],)"
                                 R"("channels":[{"sampler":0,"target":{"node":1,"path":"translation"}}]}],)"
                                 R"("materials":[{}],)");
    j.insert(j.find("},\"indices"), R"(,"_SHADE":5,"TANGENT":3)");
    j.insert(j.find("\"indices"), R"("material":0,)");
    while ((j.size() % 4u) != 0u) j.push_back(' ');
    auto bin = MakeTriangleBin();
    for (f32 v : {0.0f, 1.0f, 1.9375f, 0.0f, 0.25f, 0.5f}) AppendLe<u32>(bin, std::bit_cast<u32>(v));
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

TEST_CASE("format_adapters: standard image and CSV adapters with bounded image decoding") {
    void* hp = HeapAlloc(1024u, 64u);
    REQUIRE((hp != nullptr && (reinterpret_cast<uptr>(hp) % 64u) == 0u));
    HeapFree(hp);
    PurgeHeapMemory();

    FormatRegistry reg;
    RegisterStandardFormatAdapters(reg);
    auto check_1x1 = [&](StrID fmt, ByteSpan data, std::array<byte, 4> rgba) {
        auto res = reg.Decode(fmt, data);
        REQUIRE(res);
        auto img = std::static_pointer_cast<const DecodedImage>(res->custom);
        REQUIRE((img && img->width == 1u && img->height == 1u && img->rgba8.size() == 4u));
        CHECK((img->rgba8[0] == rgba[0] && img->rgba8[1] == rgba[1] && img->rgba8[2] == rgba[2] &&
               img->rgba8[3] == rgba[3]));
    };

    static constexpr u8 kWebp[] = {0x52, 0x49, 0x46, 0x46, 0x1C, 0x00, 0x00, 0x00, 0x57, 0x45, 0x42, 0x50,
                                   0x56, 0x50, 0x38, 0x4C, 0x0F, 0x00, 0x00, 0x00, 0x2F, 0x00, 0x00, 0x00,
                                   0x00, 0x07, 0xD0, 0xFF, 0x88, 0xFE, 0x07, 0x22, 0xA2, 0xFF, 0x01, 0x00};
    static constexpr u8 kQoi[] = {0x71, 0x6F, 0x69, 0x66, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x04, 0x00,
                                  0xFF, 0x11, 0x22, 0x33, 0xCC, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01};
    static constexpr u8 kPpm[] = {'P', '6', '\n', '1', ' ', '1', '\n', '2', '5', '5', '\n', 0x12, 0x34, 0x56};
    check_1x1(kFormatPng, AsSpan(kRed1x1Png), {byte{0xFF}, byte{0x00}, byte{0x00}, byte{0xFF}});
    check_1x1(kFormatWebp, AsSpan(kWebp), {byte{0x00}, byte{0xFF}, byte{0x00}, byte{0xFF}});
    check_1x1(kFormatQoi, AsSpan(kQoi), {byte{0x11}, byte{0x22}, byte{0x33}, byte{0xCC}});
    check_1x1(kFormatImage, AsSpan(kPpm), {byte{0x12}, byte{0x34}, byte{0x56}, byte{0xFF}});

    auto csv_res = reg.Decode(kFormatCsv, ToBytes("id,name,cost\n1,Herb,8\n"));
    REQUIRE(csv_res);
    CHECK(std::static_pointer_cast<const DecodedCSV>(csv_res->custom)->rows[1][1] == "Herb");

    // Image bomb / overflow guards + unbounded opt-in.
    for (const auto& bad : {MakePng(20000u, 20000u, false), MakePng(0u, 16u, false)})
        CHECK(reg.Decode(kFormatPng, bad).error() == AssetError::DecodeFailed);
    CHECK(reg.Decode(kFormatImage, ToBytes("P6\n20000 20000\n255\n000")).error() == AssetError::DecodeFailed);
    CHECK((!ImageDimensionsAllowed(20000u, 1u) && ImageDimensionsAllowed(20000u, 1u, ImageDecodeLimits::Unbounded()) &&
           !ImageDimensionsAllowed(std::numeric_limits<u32>::max(), std::numeric_limits<u32>::max(),
                                   ImageDecodeLimits::Unbounded())));
    const auto wide_png = MakePng(20000u, 1u, true, 0x12u);
    CHECK(DecodeImage(wide_png).error() == AssetError::DecodeFailed);
    const auto acc = DecodeImage(wide_png, ImageDecodeLimits::Unbounded());
    REQUIRE((acc && acc->width == 20000u && acc->rgba8[0] == byte{0x12}));
}

TEST_CASE("format_adapters: KTX2 preserves channels and every mip across raw and Zstd storage") {
    FormatRegistry reg;
    RegisterStandardFormatAdapters(reg);
    const Ktx2MipChain pixel{{}, {{0x10, 0x20, 0x30, 0x40}}};
    const auto bgr_res = reg.Decode(kFormatKtx2, pixel.Encode(44u));
    REQUIRE(bgr_res);
    CHECK(bgr_res->bytes.empty());
    const auto bgr = std::static_pointer_cast<const DecodedKTX2Header>(bgr_res->custom);
    REQUIRE(bgr);
    CHECK(bgr->rgba8_level0 == std::vector<byte>{byte{0x30}, byte{0x20}, byte{0x10}, byte{0x40}});

    const Ktx2MipChain runtime_mips{{1u, 1u, 0u}, {{0xA0, 0x72}}};
    const auto normal = DecodeTextureBytes(runtime_mips.Encode(16u, 2u), "normal.ktx2");
    REQUIRE((normal && normal->vk_format == 16u && normal->mip_count == 1u && normal->source_rg));
    CHECK(normal->rgba8 == std::vector<byte>{byte{0xA0}, byte{0x72}, byte{0x00}, byte{0xFF}});

    const Ktx2MipChain mips{{2u, 2u, 2u}, {{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11}, {0xAA, 0xBB, 0xCC}}};
    const auto ktx2 = mips.Encode(23u);
    auto compressed = mips.Encode(23u, 2u);
    for (const ByteSpan encoded : {ByteSpan{ktx2}, ByteSpan{compressed}}) {
        const auto asset = reg.Decode(kFormatKtx2, encoded);
        REQUIRE(asset);
        const auto header = std::static_pointer_cast<const DecodedKTX2Header>(asset->custom);
        REQUIRE((header && header->additional_mips.size() == 1u));
        const auto pixels = DecodeTextureBytes(encoded, "orm.KTX2");
        REQUIRE((pixels && pixels->vk_format == 23u && pixels->additional_mips.size() == 1u));
        CHECK(pixels->rgba8 == std::vector<byte>{byte{0}, byte{1}, byte{2}, byte{255}, byte{3}, byte{4}, byte{5},
                                                 byte{255}, byte{6}, byte{7}, byte{8}, byte{255}, byte{9}, byte{10},
                                                 byte{11}, byte{255}});
        CHECK(pixels->rgba8 == header->rgba8_level0);
        const auto& last = pixels->additional_mips.front();
        CHECK(last.rgba8 == std::vector<byte>{byte{0xAA}, byte{0xBB}, byte{0xCC}, byte{0xFF}});
        CHECK(last.rgba8 == header->additional_mips.front().rgba8);
    }

    constexpr usize kSecondLevel = 80u + 24u;
    compressed[static_cast<usize>(LoadLe<u64>(compressed.data() + kSecondLevel))] ^= byte{1};
    CHECK_FALSE(reg.Decode(kFormatKtx2, compressed));
    CHECK_FALSE(DecodeTextureBytes(compressed, "orm.ktx2"));
    auto mut = [&](usize off, u64 val) {
        auto b = ktx2;
        StoreLe(b.data() + off, val);
        return b;
    };
    CHECK_FALSE(reg.Decode(kFormatKtx2, ByteSpan{ktx2}.first(80u)));
    CHECK_FALSE(reg.Decode(kFormatKtx2, mut(80u, 96u)));                                     // overlaps table
    CHECK_FALSE(reg.Decode(kFormatKtx2, mut(80u, std::numeric_limits<u64>::max())));         // overflow
    CHECK_FALSE(reg.Decode(kFormatKtx2, mut(kSecondLevel, LoadLe<u64>(ktx2.data() + 80u)))); // overlapping mips
    const auto opaque = pixel.Encode(0u, 1u);
    const auto sc_res = reg.Decode(kFormatKtx2, opaque);
    REQUIRE(sc_res);
    CHECK(sc_res->bytes == opaque);
    const auto unsupported = DecodeTextureBytes(opaque, "tile.ktx2");
    REQUIRE_FALSE(unsupported);
    CHECK(unsupported.error() == SemanticError::UnsupportedCapability);
    CHECK(std::static_pointer_cast<const DecodedKTX2Header>(sc_res->custom)->supercompression_scheme == 1u);
}

TEST_CASE("format_adapters: KTX2 maps channels and normalizes each mip to a top-left origin") {
    const Ktx2MipChain mips{{2u, 2u, 2u}, {{1, 2, 3, 4, 5, 6, 7, 8}, {9, 10}}};
    for (const u32 scheme : {0u, 2u}) {
        const auto encoded =
            mips.Encode(16u, scheme, {{"KTXorientation", "lu"}, {"KTXswizzle", "1gr0"}, {"author", "test"}});
        const auto tex = DecodeTextureBytes(encoded, "material.ktx2");
        REQUIRE((tex && !tex->source_rg && tex->vk_format == 16u && tex->additional_mips.size() == 1u));
        CHECK(tex->rgba8 == std::vector<byte>{byte{255}, byte{8}, byte{7}, byte{0}, byte{255}, byte{6}, byte{5},
                                              byte{0}, byte{255}, byte{4}, byte{3}, byte{0}, byte{255}, byte{2},
                                              byte{1}, byte{0}});
        CHECK(tex->additional_mips.front().rgba8 == std::vector<byte>{byte{255}, byte{10}, byte{9}, byte{0}});
    }
    const Ktx2MipChain normal{{}, {{160, 114}}};
    auto decode = [&](fixtures::Ktx2Metadata metadata) {
        return DecodeTextureBytes(normal.Encode(16u, 0u, metadata), "normal.ktx2");
    };
    const auto implicit = decode({{"KTXorientation", "rd"}, {"KTXswizzle", "rgba"}});
    const auto authored = decode({{"KTXswizzle", "rg01"}});
    REQUIRE((implicit && authored && implicit->rgba8 == authored->rgba8));
    CHECK((implicit->source_rg && !authored->source_rg));
    CHECK_FALSE(decode({{"KTXswizzle", "rgxa"}}));
    CHECK_FALSE(decode({{"KTXswizzle", "rgb"}}));
    CHECK_FALSE(decode({{"KTXswizzle", "rgba"}, {"KTXswizzle", "bgra"}}));
    CHECK_FALSE(decode({{"KTXorientation", "ri"}}));
    auto broken = mips.Encode(16u, 0u, {{"KTXswizzle", "rgba"}});
    const auto offset = LoadLe<u32>(broken.data() + 56u);
    fixtures::PutLe32(broken, 60u, 24u); // overlaps the smallest mip
    CHECK_FALSE(DecodeTextureBytes(broken, "normal.ktx2"));
    fixtures::PutLe32(broken, 60u, 20u);
    fixtures::PutLe32(broken, offset, std::numeric_limits<u32>::max());
    CHECK_FALSE(DecodeTextureBytes(broken, "normal.ktx2"));
}

#ifdef ENGINE_HAS_AV1
TEST_CASE("format_adapters: webm bounds rejection and 80 MiB streaming bounded window") {
    static constexpr u8 kBad[] = {0x1A, 0x45, 0xDF, 0xA3, 0x01, 0xFF, 0xFF, 0xFF, 0xFF,
                                  0xFF, 0xFF, 0xFE, 0x18, 0x53, 0x80, 0x67, 0xFF, 0x00};
    CHECK_FALSE(OpenWebmAv1Movie(AsSpan(kBad)).has_value());
    auto wmv = OpenWebmAv1Movie(AsSpan(kMinimalWebm));
    REQUIRE((wmv && (*wmv)->Width() == 320u && (*wmv)->Height() == 240u && (*wmv)->AudioSampleRate() == 48000u &&
             (*wmv)->Codec() == MovieCodec::Av1Webm));

    class StreamSrc final : public io::ByteSource {
    public:
        StreamSrc(std::vector<u8> p, u64 tot) : m_p(std::move(p)), m_tot(tot) {}
        u64 size() const noexcept override { return m_tot; }
        std::expected<usize, io::ReadError> ReadAt(u64 off, MutByteSpan out) const override {
            if (off > m_tot) return std::unexpected(io::ReadError::OutOfRange);
            const usize n = static_cast<usize>(std::min<u64>(out.size(), m_tot - off));
            max_read = std::max(max_read, n);
            std::memset(out.data(), 0, n);
            if (off < m_p.size()) {
                const usize cp = std::min<usize>(n, m_p.size() - static_cast<usize>(off));
                std::memcpy(out.data(), m_p.data() + off, cp);
            }
            return n;
        }
        mutable usize max_read = 0u;

    private:
        std::vector<u8> m_p;
        u64 m_tot = 0u;
    };

    std::vector<u8> prefix(std::begin(kMinimalWebm), std::end(kMinimalWebm));
    const std::array<u8, 15> c1 = {0x1F, 0x43, 0xB6, 0x75, 0x8A, 0xA3, 0x88, 0x82,
                                   0x00, 0x00, 0x00, 0xDE, 0xAD, 0xBE, 0xEF};
    prefix.insert(prefix.end(), c1.begin(), c1.end());
    constexpr u64 kGap = u64{80} * kBytesPerMiB;
    prefix.push_back(0xECu);
    prefix.push_back(0x01u);
    for (int sh = 48; sh >= 0; sh -= 8) prefix.push_back(static_cast<u8>((kGap >> static_cast<unsigned>(sh)) & 0xFFu));
    auto src = std::make_shared<StreamSrc>(std::move(prefix), prefix.size() + kGap + 5u);
    auto mv = OpenWebmAv1Movie(src);
    REQUIRE(mv);
    std::vector<byte> rgba;
    CHECK((!(*mv)->DecodeNextFrameRgba(rgba) && (*mv)->HasEnded() && src->max_read <= 65536u));
}
#endif

TEST_CASE("semantic_vfs: winning-mount precedence, cross-mount confinement, and glTF URI security") {
    REQUIRE(AllSemanticNamespaceSpecs().size() == kSemanticNamespaceCount);
    CHECK(ClassifySemanticPath("assets/textures/ui/panel.ktx2") == Opt<SemanticNamespace>{SemanticNamespace::Textures});
    for (const StrView bad : {"../escape.png", "/abs/path.png", "data:image/png;base64,AAAA",
                              "http://example.invalid/x.png", "sub/%2e%2e/x.png"})
        CHECK_FALSE(IsSafeConfinedRelativeRef(bad));

    const Ktx2MipChain levels{{5u, 3u, 3u},
                              {std::vector<u8>(60u, 0x11), std::vector<u8>(8u, 0x55), std::vector<u8>(4u, 0x22)}};
    const auto ktx_b = levels.Encode(37u);
    const std::vector<byte> png_b(reinterpret_cast<const byte*>(kRed1x1Png),
                                  reinterpret_cast<const byte*>(kRed1x1Png) + sizeof(kRed1x1Png));
    auto ma = io::MakeMemoryMount({{"assets/textures/hero.ktx2", ktx_b}, {"assets/textures/only_base.ktx2", ktx_b}});
    auto mb = io::MakeMemoryMount({{"assets/textures/hero.png", png_b}});
    auto mr = io::MakeMemoryMount({{"assets/textures/only_base.png", png_b}});
    REQUIRE((ma && mb && mr));

    SemanticVfs svfs;
    (void)svfs.AddMount(*ma, 10, "pack.base");
    const auto idb = svfs.AddMount(*mb, 20, "pack.override");
    const auto hero = svfs.Resolve(SemanticNamespace::Textures, "hero");
    REQUIRE((hero && hero->pack_id == "pack.override"));
    const auto lh = LoadSemanticTexture(svfs, "hero");
    const auto lb = LoadSemanticTexture(svfs, "only_base");
    CHECK((lh && !lh->from_ktx2 && lh->rgba8[0] == byte{0xFF} && lb && lb->from_ktx2 && lb->rgba8[0] == byte{0x11}));
    REQUIRE((lb && lb->mip_count == 3u && lb->additional_mips.size() == 2u));
    const auto& half = lb->additional_mips.front();
    const auto& last = lb->additional_mips.back();
    CHECK((half.width == 2u && half.height == 1u && half.rgba8 == std::vector<byte>(8u, byte{0x55})));
    CHECK((last.width == 1u && last.height == 1u && last.rgba8 == std::vector<byte>(4u, byte{0x22})));
    const auto compressed = DecodeTextureBytes(levels.Encode(43u, 2u), "panel.ktx2");
    REQUIRE((compressed && compressed->additional_mips.size() == 2u));
    CHECK(compressed->rgba8 == lb->rgba8);
    CHECK(compressed->additional_mips.front().rgba8 == half.rgba8);
    CHECK(compressed->additional_mips.back().rgba8 == last.rgba8);
    CHECK((svfs.BumpGeneration(idb) && svfs.PublishedGeneration() > 0u &&
           svfs.ReadPrimary(*hero).error() == SemanticError::CrossMountEscape));
    (void)svfs.AddMount(*mr, 10, "pack.rival");
    CHECK(svfs.Resolve(SemanticNamespace::Textures, "only_base").error() == SemanticError::Ambiguous);

    // Overlay & sprite cross-mount confinement + material/font validation.
    const auto png42 = MakePng(4u, 2u, true, 0x20u);
    auto bm = io::MakeMemoryMount({
        {"assets/sprites/hero.png", png42},
        {"assets/sprites/hero_glow.png", png42},
        {"assets/sprites/hero.meta.toml",
         ToBytes("fps=15.0\nbrightmap=\"hero_glow.png\"\n[[frames]]\nx=0\ny=0\nw=2\nh=2\n")},
        {"assets/overlays/cross.rcss", ToBytes("p {}")},
    });
    auto tm = io::MakeMemoryMount({
        {"assets/sprites/split.png", png42},
        {"assets/sprites/split.meta.toml",
         ToBytes("fps=10\nbrightmap=\"hero_glow.png\"\n[[frames]]\nx=0\ny=0\nw=2\nh=2\n")},
        {"assets/overlays/hud.rml", ToBytes("<rml>top</rml>")},
        {"assets/overlays/hud.rcss", ToBytes("body {}")},
    });
    REQUIRE((bm && tm));
    SemanticVfs avfs;
    (void)avfs.AddMount(*bm, 10, "pack.base");
    (void)avfs.AddMount(*tm, 20, "pack.top");
    CHECK(LoadSemanticSprite(avfs, "hero").has_value());
    CHECK(LoadSemanticSprite(avfs, "split").error() == SemanticError::CrossMountEscape);
    CHECK(LoadSemanticMaterial(avfs, "missing").has_value());
    CHECK_FALSE(LoadSemanticFontMeta(avfs, "missing").has_value());
    CHECK_FALSE(ParseMaterialToml("albedo=\"../escape.png\"\n").has_value());
    CHECK_FALSE(ParseFontAtlasMetaToml("kind=\"msdf\"\nsrgb=true\npx_range=4.0\n").has_value());

    const auto hud = avfs.Resolve(SemanticNamespace::Overlays, "hud.rml");
    REQUIRE(hud);
    CHECK(avfs.ResolveConfinedOverlayAsset(*hud, "hud.rcss", SemanticNamespace::Overlays)->pack_id == "pack.top");
    CHECK(avfs.ResolveConfinedOverlayAsset(*hud, "cross.rcss", SemanticNamespace::Overlays).error() ==
          SemanticError::CrossMountEscape);
    CHECK_FALSE(avfs.ResolveConfinedOverlayAsset(*hud, "../fonts/ui_r8.png", SemanticNamespace::Fonts).has_value());

    // Static GLB + glTF URI escape guards.
    const auto parsed = ParseStaticGlb(MakeTriangleGlb(), "_SHADE");
    REQUIRE((parsed && parsed->vertices.size() == 3u && parsed->indices == std::vector<u32>{0u, 1u, 2u}));
    CHECK(parsed->vertices.front().shade == 0.0f);
    CHECK(parsed->vertices.back().shade == 1.9375f);
    CHECK(parsed->vertices.back().color.b == 1.0f);
    CHECK(parsed->vertices.back().tangent.w == 1.0f);
    REQUIRE(parsed->nodes.size() == 2);
    CHECK(parsed->nodes.back().parent == 0);
    CHECK(parsed->nodes.back().world[3][1] == 2.0f);
    REQUIRE(parsed->primitives.size() == 1);
    CHECK(parsed->primitives.front().material == 0);
    REQUIRE(parsed->clips.size() == 1);
    CHECK(parsed->clips.front().name == "idle");
    REQUIRE(parsed->clips.front().tracks.size() == 1);
    CHECK(parsed->clips.front().tracks.front().times.back() == 0.5f);
    CHECK(parsed->clips.front().tracks.front().values.size() == 9);
    const auto bin = MakeTriangleBin();
    auto gm_base = io::MakeMemoryMount(
        {{"assets/models/crate/crate.gltf", ToBytes(MakeTriangleGltfJson("crate.bin", "crate.png"))},
         {"assets/models/crate/crate.bin", bin},
         {"assets/models/crate/crate.png", png_b},
         {"assets/models/cross/mesh.bin", bin}});
    auto gm_top = io::MakeMemoryMount({
        {"assets/models/cross/mesh.gltf", ToBytes(MakeTriangleGltfJson("mesh.bin", {}))},
        {"assets/models/escape_dotdot.gltf", ToBytes(MakeTriangleGltfJson("../crate/crate.bin", {}))},
        {"assets/models/escape_abs.gltf", ToBytes(MakeTriangleGltfJson("/etc/passwd", {}))},
        {"assets/models/escape_http.gltf", ToBytes(MakeTriangleGltfJson("http://example.invalid/a.bin", {}))},
    });
    REQUIRE((gm_base && gm_top));
    SemanticVfs mvfs;
    (void)mvfs.AddMount(*gm_base, 10, "pack.base");
    (void)mvfs.AddMount(*gm_top, 20, "pack.top");
    CHECK(LoadSemanticModel(mvfs, "crate/crate").has_value());
    for (const StrView bad : {"cross/mesh", "escape_dotdot", "escape_abs", "escape_http"})
        CHECK(LoadSemanticModel(mvfs, bad).error() == SemanticError::CrossMountEscape);
}

} // namespace
