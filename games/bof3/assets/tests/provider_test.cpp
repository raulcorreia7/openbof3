#include <bof3/assets/formats/texture.hpp>
#include <engine/core/jobs/jobs.hpp>
#include <engine/core/vfs/async_vfs.hpp>
#include <engine/modding/provider_mount.hpp>
#include <engine/platform/dynlib.hpp>

#include <array>
#include <contract/mount_provider.h>
#include <cstring>
#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

TEST_CASE("bof3_disc_provider: C11 SdkMountProviderApi probe and error paths") {
    const auto probed = modding::ProbeMountProvider(BOF3_DISC_PROVIDER_PATH, "/nonexistent/bof3.cue");
    if (!probed.has_value()) {
        FAIL(probed.error());
    }
    CHECK(probed->provider_id == "bof3.disc");
    CHECK(probed->abi_version == MOUNT_PROVIDER_ABI_VERSION);
    CHECK_FALSE(probed->probed);

    const auto mount_err = modding::LoadMountProvider(BOF3_DISC_PROVIDER_PATH, "/nonexistent/bof3.cue");
    CHECK_FALSE(mount_err.has_value());
}

TEST_CASE("bof3_disc_provider: game.so carries zero link dependency on importer") {
    REQUIRE(std::filesystem::exists(BOF3_GAME_MODULE_PATH));
    std::ifstream in(BOF3_GAME_MODULE_PATH, std::ios::binary);
    REQUIRE(in.good());
    const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(bytes.find("bof3_importer.so") == std::string::npos);
}

TEST_CASE("bof3_disc_provider: disc-free total conversion mounts cleanly without disc provider") {
    core::JobSystem jobs{1};
    io::AsyncVFS vfs{jobs};
    auto mem = io::MakeMemoryMount({
        io::NamedBytes{"pack.toml",
                       {std::byte{'i'}, std::byte{'d'}, std::byte{'='}, std::byte{'"'}, std::byte{'t'}, std::byte{'c'},
                        std::byte{'"'}}},
    });
    REQUIRE(mem.has_value());
    vfs.AddMount(*mem, 100, "tc_base");
    const auto snap = vfs.Snapshot();
    const auto st = snap.Stat("pack.toml");
    REQUIRE(st.has_value());
    CHECK_FALSE(st->directory);
    CHECK(st->size == 7u);
}

TEST_CASE("bof3_disc_provider: VFS mount priority orders provider < base pack < mod") {
    core::JobSystem jobs{1};
    io::AsyncVFS vfs{jobs};
    const auto make_bytes = [](std::string_view text) {
        std::vector<std::byte> out;
        out.reserve(text.size());
        for (char c : text) out.push_back(static_cast<std::byte>(c));
        return out;
    };
    auto provider_mount = io::MakeMemoryMount({io::NamedBytes{"data/hero.json", make_bytes("provider")}});
    auto pack_mount = io::MakeMemoryMount({io::NamedBytes{"data/hero.json", make_bytes("pack")}});
    auto mod_mount = io::MakeMemoryMount({io::NamedBytes{"data/hero.json", make_bytes("mod")}});
    REQUIRE(provider_mount.has_value());
    REQUIRE(pack_mount.has_value());
    REQUIRE(mod_mount.has_value());

    vfs.AddMount(*provider_mount, 50, "provider:disc");
    vfs.AddMount(*pack_mount, 100, "base_pack");
    CHECK(vfs.ResolveProvenance("data/hero.json") == "base_pack");

    vfs.AddMount(*mod_mount, 200, "override_mod");
    CHECK(vfs.ResolveProvenance("data/hero.json") == "override_mod");
}

TEST_CASE("bof3_disc_provider: C11 decode_asset decodes TIM, ADPCM, and XA payloads") {
    using namespace bof3::assets::formats;

    // Direct15 2x1 TIM: pixel 0 transparent (0x0000), pixel 1 pure red (0x001F).
    const TimImage tim15{TimMode::Direct15, std::nullopt, WordGrid{0u, 0u, 2u, 1u, {0x0000u, 0x001Fu}}};
    const auto tim15_bytes = EncodeTim(tim15);
    const auto dec15 = modding::DecodeWithMountProvider(BOF3_DISC_PROVIDER_PATH, "tim", tim15_bytes);
    REQUIRE(dec15.has_value());
    CHECK(dec15->width == 2u);
    CHECK(dec15->height == 1u);
    CHECK(dec15->channels == 4u);
    REQUIRE(dec15->payload.size() == 8u);
    CHECK(static_cast<unsigned>(dec15->payload[3]) == 0u);
    CHECK(static_cast<unsigned>(dec15->payload[4]) == 255u);
    CHECK(static_cast<unsigned>(dec15->payload[5]) == 0u);
    CHECK(static_cast<unsigned>(dec15->payload[7]) == 255u);

    // Indexed4 4x1 TIM using a 2-color CLUT.
    const TimImage tim4{
        TimMode::Indexed4,
        WordGrid{0u, 0u, 2u, 1u, {0x0000u, 0x03E0u}},
        WordGrid{0u, 0u, 1u, 1u, {0x1010u}},
    };
    const auto tim4_bytes = EncodeTim(tim4);
    const auto dec4 = modding::DecodeWithMountProvider(BOF3_DISC_PROVIDER_PATH, "tim", tim4_bytes);
    REQUIRE(dec4.has_value());
    CHECK(dec4->width == 4u);
    CHECK(dec4->height == 1u);
    REQUIRE(dec4->payload.size() == 16u);
    CHECK(static_cast<unsigned>(dec4->payload[3]) == 0u);
    CHECK(static_cast<unsigned>(dec4->payload[5]) == 255u);
    CHECK(static_cast<unsigned>(dec4->payload[7]) == 255u);

    // 16-byte SPU ADPCM block -> 28 signed 16-bit samples (56 bytes).
    std::array<std::byte, 16> adpcm_blk{};
    adpcm_blk[0] = std::byte{0x02};
    adpcm_blk[2] = std::byte{0x77};
    const auto dec_adpcm = modding::DecodeWithMountProvider(BOF3_DISC_PROVIDER_PATH, "adpcm", adpcm_blk);
    REQUIRE(dec_adpcm.has_value());
    CHECK(dec_adpcm->channels == 1u);
    CHECK(dec_adpcm->sample_rate == 44100u);
    CHECK(dec_adpcm->payload.size() == 56u);

    // 2336-byte XA stereo audio sector -> 4032 signed 16-bit samples (8064 bytes).
    std::array<std::byte, 2336> xa_sec{};
    xa_sec[0] = std::byte{1};
    xa_sec[1] = std::byte{1};
    xa_sec[2] = std::byte{0x24};
    xa_sec[3] = std::byte{0x01};
    std::memcpy(xa_sec.data() + 4u, xa_sec.data(), 4u);
    const auto dec_xa = modding::DecodeWithMountProvider(BOF3_DISC_PROVIDER_PATH, "xa", xa_sec);
    REQUIRE(dec_xa.has_value());
    CHECK(dec_xa->channels == 2u);
    CHECK(dec_xa->sample_rate == 37800u);
    CHECK(dec_xa->payload.size() == 8064u);

    // Error paths: unknown format and truncated payload.
    CHECK_FALSE(modding::DecodeWithMountProvider(BOF3_DISC_PROVIDER_PATH, "unknown_fmt", adpcm_blk).has_value());
    std::array<std::byte, 5> trunc{};
    CHECK_FALSE(modding::DecodeWithMountProvider(BOF3_DISC_PROVIDER_PATH, "adpcm", trunc).has_value());
}

TEST_CASE("bof3_disc_provider: C11 v1 tail exports stat_virtual, list_virtual, free_list, and capability bits") {
    platform::os::DynLib lib;
    REQUIRE(lib.Open(BOF3_DISC_PROVIDER_PATH));
    void* sym = lib.Symbol("engine_get_mount_provider");
    REQUIRE(sym != nullptr);
    const auto get_api = reinterpret_cast<SdkGetMountProviderFn>(sym);
    const SdkMountProviderApi* api = get_api();
    REQUIRE(api != nullptr);
    CHECK(api->abi_version == MOUNT_PROVIDER_ABI_VERSION);
    REQUIRE(api->struct_size >= sizeof(SdkMountProviderApi));
    CHECK((api->capabilities & (MOUNT_PROVIDER_CAP_STAT | MOUNT_PROVIDER_CAP_LIST)) ==
          (MOUNT_PROVIDER_CAP_STAT | MOUNT_PROVIDER_CAP_LIST));
    REQUIRE(api->stat_virtual != nullptr);
    REQUIRE(api->list_virtual != nullptr);
    REQUIRE(api->free_list != nullptr);

    // Null/invalid context arguments fail cleanly without crashing.
    core::u64 out_size = 999u;
    CHECK_FALSE(api->stat_virtual(nullptr, "cooked/bof3/header.bin", 22u, &out_size));
    CHECK(out_size == 0u);

    char** out_paths = reinterpret_cast<char**>(core::uptr{1});
    core::usize out_count = 7u;
    CHECK_FALSE(api->list_virtual(nullptr, "cooked/", 7u, &out_paths, &out_count));
    CHECK(out_paths == nullptr);
    CHECK(out_count == 0u);

    // free_list with null pointer is a safe no-op.
    api->free_list(nullptr, nullptr, 0u);
}

} // namespace
