#include <engine/core/arena.hpp>
#include <engine/core/format_adapters.hpp>
#include <engine/core/profile.hpp>
#include <engine/core/tlsf_pool.hpp>

#include <array>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {

using namespace engine::core;

void check(bool cond, const char* msg) {
    if (!cond) throw std::runtime_error(msg);
}

void test_tlsf_pool_and_purge() {
    ENGINE_PROFILE_ZONE_NAMED("test_tlsf_pool");

    TlsfPool pool{usize{256} * 1024};
    check(pool.live_blocks() == 0 && pool.used_bytes() == 0, "initial TlsfPool state wrong");

    std::vector<void*> ptrs;
    for (usize i = 0; i < 64; ++i) {
        const usize sz = 64u + (i % 17u) * 128u;
        void* p = pool.alloc(sz, 16);
        check(p != nullptr, "TlsfPool alloc failed");
        std::memset(p, static_cast<int>(i & 0xFFu), sz);
        ptrs.push_back(p);
    }
    check(pool.live_blocks() == 64u && pool.used_bytes() > 0, "TlsfPool live block count mismatch");

    // Free alternating blocks to exercise coalescing in both directions
    for (usize i = 0; i < ptrs.size(); i += 2) pool.free(ptrs[i]);
    for (usize i = 1; i < ptrs.size(); i += 2) pool.free(ptrs[i]);
    check(pool.live_blocks() == 0u && pool.used_bytes() == 0u, "TlsfPool did not reclaim all blocks");

    // After full coalescing, a single large allocation must succeed
    void* big = pool.alloc(usize{200} * 1024, 16);
    check(big != nullptr, "TlsfPool coalesced large alloc failed");
    pool.free(big);

    // Tier-5 purge hook smoke test
    void* heap_p = engine_alloc(1024, 64);
    check(heap_p != nullptr, "engine_alloc failed");
    engine_free(heap_p);
    engine_purge_memory();
}

void test_standard_format_adapters() {
    FormatAdapterRegistry reg;
    register_standard_format_adapters(reg);

    // 1. Valid 1x1 red RGBA PNG (69 bytes)
    static constexpr u8 kRed1x1Png[] = {
        0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00,
        0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x08, 0x06, 0x00, 0x00, 0x00, 0x1F, 0x15, 0xC4, 0x89, 0x00, 0x00, 0x00,
        0x0D, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9C, 0x63, 0xF8, 0xCF, 0xC0, 0xF0, 0x1F, 0x00, 0x05, 0x00, 0x01, 0xFF,
        0x89, 0x99, 0x3D, 0x1D, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82,
    };
    auto png_res = reg.decode(kFormatPng, ByteSpan{reinterpret_cast<const byte*>(kRed1x1Png), sizeof(kRed1x1Png)});
    check(png_res.has_value(), "PNG decode failed");
    auto png_img = std::static_pointer_cast<const DecodedImage>(png_res->custom);
    check(png_img && png_img->width == 1u && png_img->height == 1u && png_img->rgba8.size() == 4u &&
              png_img->rgba8[0] == byte{0xFF} && png_img->rgba8[3] == byte{0xFF},
          "PNG decoded pixels mismatch");

    // 2. Valid 1x1 green RGBA QOI (14-byte header + 5-byte RGBA pixel + 8-byte end marker = 27 bytes)
    static constexpr u8 kGreen1x1Qoi[] = {
        'q',  'o',  'i',  'f',  0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x04, 0x00,
        0xFF, 0x00, 0xFF, 0x00, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01,
    };
    auto qoi_res = reg.decode(kFormatQoi, ByteSpan{reinterpret_cast<const byte*>(kGreen1x1Qoi), sizeof(kGreen1x1Qoi)});
    check(qoi_res.has_value(), "QOI decode failed");
    auto qoi_img = std::static_pointer_cast<const DecodedImage>(qoi_res->custom);
    check(qoi_img && qoi_img->width == 1u && qoi_img->height == 1u && qoi_img->rgba8[1] == byte{0xFF},
          "QOI decoded pixels mismatch");

    // 3. Valid KTX2 header
    std::array<u8, 80> ktx2{};
    static constexpr u8 kKtx2Magic[12] = {0xAB, 0x4B, 0x54, 0x58, 0x20, 0x32, 0x30, 0xBB, 0x0D, 0x0A, 0x1A, 0x0A};
    std::memcpy(ktx2.data(), kKtx2Magic, 12);
    const u32 w = 512;
    const u32 h = 256;
    const u32 mips = 4;
    std::memcpy(ktx2.data() + 20, &w, 4);
    std::memcpy(ktx2.data() + 24, &h, 4);
    std::memcpy(ktx2.data() + 40, &mips, 4);
    auto ktx_res = reg.decode(kFormatKtx2, ByteSpan{reinterpret_cast<const byte*>(ktx2.data()), ktx2.size()});
    check(ktx_res.has_value(), "KTX2 decode failed");
    auto ktx_hdr = std::static_pointer_cast<const DecodedKtx2Header>(ktx_res->custom);
    check(ktx_hdr && ktx_hdr->pixel_width == 512u && ktx_hdr->pixel_height == 256u && ktx_hdr->level_count == 4u,
          "KTX2 header mismatch");

    // 4. Minimal valid glTF 2.0 JSON via cgltf
    const Str minimal_gltf = R"({"asset":{"version":"2.0"},"nodes":[{"name":"root"}],"meshes":[{"primitives":[]}]})";
    auto gltf_res =
        reg.decode(kFormatGltf, ByteSpan{reinterpret_cast<const byte*>(minimal_gltf.data()), minimal_gltf.size()});
    check(gltf_res.has_value(), "glTF cgltf decode failed");
    auto model = std::static_pointer_cast<const DecodedModelSummary>(gltf_res->custom);
    check(model && model->mesh_count == 1u && model->node_count == 1u, "glTF summary mismatch");

    // 5. CSV decode
    const Str csv_text = "id,name,cost\n1,Herb,8\n2,Vitamin,50\n";
    auto csv_res = reg.decode(kFormatCsv, ByteSpan{reinterpret_cast<const byte*>(csv_text.data()), csv_text.size()});
    check(csv_res.has_value(), "CSV decode failed");
    auto csv = std::static_pointer_cast<const DecodedCsv>(csv_res->custom);
    check(csv && csv->rows.size() == 3u && csv->rows[1][1] == "Herb" && csv->rows[2][2] == "50", "CSV rows mismatch");

    // 6. MPEG-1 adapter registered (rejects invalid garbage bytes cleanly without crashing)
    const Str junk = "not_an_mpeg_stream";
    auto mpg_res = reg.decode(kFormatMpeg1, ByteSpan{reinterpret_cast<const byte*>(junk.data()), junk.size()});
    check(!mpg_res.has_value(), "invalid MPEG-1 stream should fail cleanly");
}

} // namespace

int main() {
    try {
        test_tlsf_pool_and_purge();
        test_standard_format_adapters();
    } catch (const std::exception& err) {
        std::cerr << err.what() << '\n';
        return 1;
    }
    return 0;
}
