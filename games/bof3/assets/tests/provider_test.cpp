#include <bof3/assets/formats/texture.hpp>
#include <engine/core/jobs/jobs.hpp>
#include <engine/core/vfs/async_vfs.hpp>
#include <engine/modding/provider_mount.hpp>
#include <engine/platform/dynlib.hpp>

#include <algorithm>
#include <array>
#include <contract/mount_provider.h>
#include <cstring>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/test_helpers.hpp>

namespace {

TEST_CASE("bof3_disc_provider: probe, zero importer link, VFS priority, and C11 v1 tail") {
    const auto probed = modding::ProbeMountProvider(BOF3_DISC_PROVIDER_PATH, "/nonexistent/bof3.cue");
    REQUIRE_MESSAGE(probed.has_value(), (probed ? "" : probed.error().c_str()));
    CHECK(probed->provider_id == "bof3.disc");
    CHECK(probed->abi_version == MOUNT_PROVIDER_ABI_VERSION);
    CHECK_FALSE(probed->probed);
    CHECK_FALSE(modding::LoadMountProvider(BOF3_DISC_PROVIDER_PATH, "/nonexistent/bof3.cue").has_value());

    REQUIRE(std::filesystem::exists(BOF3_GAME_MODULE_PATH));
    CHECK(fixtures::ToText(fixtures::ReadHostFile(BOF3_GAME_MODULE_PATH)).find("bof3_importer.so") ==
          std::string::npos);

    core::JobSystem jobs{1};
    io::AsyncVFS vfs{jobs};
    auto tc = io::MakeMemoryMount({io::NamedBytes{"pack.toml", fixtures::ToBytes("id=\"tc\"")}});
    auto prov = io::MakeMemoryMount({io::NamedBytes{"data/hero.json", fixtures::ToBytes("provider")}});
    auto pack = io::MakeMemoryMount({io::NamedBytes{"data/hero.json", fixtures::ToBytes("pack")}});
    auto mod = io::MakeMemoryMount({io::NamedBytes{"data/hero.json", fixtures::ToBytes("mod")}});
    REQUIRE((tc && prov && pack && mod));
    vfs.AddMount(*tc, 100, "tc_base");
    const auto st = vfs.Snapshot().Stat("pack.toml");
    REQUIRE(st.has_value());
    CHECK_FALSE(st->directory);
    CHECK(st->size == 7u);
    vfs.AddMount(*prov, 50, "provider:disc");
    vfs.AddMount(*pack, 100, "base_pack");
    CHECK(vfs.ResolveProvenance("data/hero.json") == "base_pack");
    vfs.AddMount(*mod, 200, "override_mod");
    CHECK(vfs.ResolveProvenance("data/hero.json") == "override_mod");

    platform::os::DynLib lib;
    REQUIRE(lib.Open(BOF3_DISC_PROVIDER_PATH));
    const auto* api = reinterpret_cast<SdkGetMountProviderFn>(lib.Symbol("engine_get_mount_provider"))();
    REQUIRE(api != nullptr);
    CHECK(api->abi_version == MOUNT_PROVIDER_ABI_VERSION);
    REQUIRE(api->struct_size >= sizeof(SdkMountProviderApi));
    CHECK((api->capabilities & (MOUNT_PROVIDER_CAP_STAT | MOUNT_PROVIDER_CAP_LIST)) ==
          (MOUNT_PROVIDER_CAP_STAT | MOUNT_PROVIDER_CAP_LIST));
    REQUIRE((api->stat_virtual && api->list_virtual && api->free_list));

    core::u64 out_size = 999u;
    CHECK_FALSE(api->stat_virtual(nullptr, "cooked/bof3/header.bin", 22u, &out_size));
    CHECK(out_size == 0u);
    char** out_paths = reinterpret_cast<char**>(core::uptr{1});
    core::usize out_count = 7u;
    CHECK_FALSE(api->list_virtual(nullptr, "cooked/", 7u, &out_paths, &out_count));
    CHECK(out_paths == nullptr);
    CHECK(out_count == 0u);
    api->free_list(nullptr, nullptr, 0u);
}

TEST_CASE("bof3_disc_provider: C11 decode_asset decodes TIM, ADPCM, XA, and rejects bad payloads") {
    using namespace bof3::assets::formats;

    const auto dec15 = modding::DecodeWithMountProvider(
        BOF3_DISC_PROVIDER_PATH, "tim",
        EncodeTim(TimImage{TimMode::Direct15, std::nullopt, WordGrid{0u, 0u, 2u, 1u, {0x0000u, 0x001Fu}}}));
    REQUIRE(dec15.has_value());
    CHECK((dec15->width == 2u && dec15->height == 1u && dec15->channels == 4u && dec15->payload.size() == 8u));
    CHECK((static_cast<unsigned>(dec15->payload[3]) == 0u && static_cast<unsigned>(dec15->payload[4]) == 255u &&
           static_cast<unsigned>(dec15->payload[5]) == 0u && static_cast<unsigned>(dec15->payload[7]) == 255u));

    // A one-pixel row leaves one padding byte. The second row must start at the next word.
    const auto dec24 = modding::DecodeWithMountProvider(
        BOF3_DISC_PROVIDER_PATH, "tim",
        EncodeTim(TimImage{TimMode::Direct24, {}, WordGrid{0u, 0u, 2u, 2u, {0x0201u, 0xEE03u, 0x0504u, 0xFF06u}}}));
    REQUIRE(dec24.has_value());
    CHECK((dec24->width == 1u && dec24->height == 2u && dec24->channels == 4u));
    const std::array<unsigned char, 8> rgb_rows{1u, 2u, 3u, 255u, 4u, 5u, 6u, 255u};
    CHECK(std::ranges::equal(dec24->payload, std::as_bytes(std::span{rgb_rows})));

    const auto dec4 = modding::DecodeWithMountProvider(
        BOF3_DISC_PROVIDER_PATH, "tim",
        EncodeTim(TimImage{TimMode::Indexed4, WordGrid{0u, 0u, 2u, 1u, {0x0000u, 0x03E0u}},
                           WordGrid{0u, 0u, 1u, 1u, {0x1010u}}}));
    REQUIRE(dec4.has_value());
    CHECK((dec4->width == 4u && dec4->height == 1u && dec4->payload.size() == 16u));
    CHECK((static_cast<unsigned>(dec4->payload[3]) == 0u && static_cast<unsigned>(dec4->payload[5]) == 255u &&
           static_cast<unsigned>(dec4->payload[7]) == 255u));

    std::array<std::byte, 16> adpcm_blk{};
    adpcm_blk[0] = std::byte{0x02};
    adpcm_blk[2] = std::byte{0x77};
    const auto dec_adpcm = modding::DecodeWithMountProvider(BOF3_DISC_PROVIDER_PATH, "adpcm", adpcm_blk);
    REQUIRE(dec_adpcm.has_value());
    CHECK((dec_adpcm->channels == 1u && dec_adpcm->sample_rate == 44100u && dec_adpcm->payload.size() == 56u));

    std::array<std::byte, 2336> xa_sec{};
    xa_sec[0] = std::byte{1};
    xa_sec[1] = std::byte{1};
    xa_sec[2] = std::byte{0x24};
    xa_sec[3] = std::byte{0x01};
    std::memcpy(xa_sec.data() + 4u, xa_sec.data(), 4u);
    const auto dec_xa = modding::DecodeWithMountProvider(BOF3_DISC_PROVIDER_PATH, "xa", xa_sec);
    REQUIRE(dec_xa.has_value());
    CHECK((dec_xa->channels == 2u && dec_xa->sample_rate == 37800u && dec_xa->payload.size() == 8064u));

    std::array<std::byte, 5> trunc{};
    CHECK_FALSE(modding::DecodeWithMountProvider(BOF3_DISC_PROVIDER_PATH, "unknown_fmt", adpcm_blk).has_value());
    CHECK_FALSE(modding::DecodeWithMountProvider(BOF3_DISC_PROVIDER_PATH, "adpcm", trunc).has_value());
}

} // namespace
