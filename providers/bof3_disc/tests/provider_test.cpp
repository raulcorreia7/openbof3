#include <engine/core/vfs/async_vfs.hpp>
#include <engine/modding/provider_mount.hpp>

#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <string>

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

TEST_CASE("bof3_disc_provider: game.so carries zero link dependency on disc provider or importer") {
    REQUIRE(std::filesystem::exists(BOF3_GAME_MODULE_PATH));
    std::ifstream in(BOF3_GAME_MODULE_PATH, std::ios::binary);
    REQUIRE(in.good());
    const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(bytes.find("bof3_disc_provider.so") == std::string::npos);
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

} // namespace
