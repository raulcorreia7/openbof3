#include <engine/base/sha256.hpp>
#include <engine/client/mod_store_state.hpp>

#include <cstddef>
#include <doctest/doctest.h>
#include <vector>

namespace {

using namespace client;

[[nodiscard]] std::vector<std::byte> to_bytes(StrView text) {
    std::vector<std::byte> out;
    out.reserve(text.size());
    for (const char ch : text) {
        out.push_back(static_cast<std::byte>(ch));
    }
    return out;
}

TEST_CASE("mod_store_state: catalog sync validates transitions and tracks revisions") {
    CatalogSyncMachine catalog;
    CHECK(catalog.status() == CatalogSyncStatus::Idle);
    CHECK(catalog.revision() == 0u);
    CHECK_FALSE(catalog.complete_refresh());
    CHECK_FALSE(catalog.fail_refresh("invalid"));
    CHECK_FALSE(catalog.reset());

    REQUIRE(catalog.begin_refresh());
    CHECK(catalog.status() == CatalogSyncStatus::Refreshing);
    CHECK(catalog.revision() == 1u);
    CHECK_FALSE(catalog.begin_refresh());

    REQUIRE(catalog.fail_refresh("timeout"));
    CHECK(catalog.status() == CatalogSyncStatus::Error);
    CHECK(catalog.last_error() == "timeout");
    CHECK(catalog.revision() == 2u);

    REQUIRE(catalog.begin_refresh());
    CHECK(catalog.last_error().empty());
    REQUIRE(catalog.complete_refresh());
    CHECK(catalog.status() == CatalogSyncStatus::Ready);
    CHECK(catalog.revision() == 4u);
}

TEST_CASE("mod_store_state: pack lifecycle verifies sha256 and blocks duplicate jobs") {
    const auto payload_v1 = to_bytes("pack-payload-v1");
    const auto payload_v2 = to_bytes("pack-payload-v2");
    const auto corrupted = to_bytes("corrupted-bytes");
    const Str hash_v1 = core::sha256_hex(payload_v1);
    const Str hash_v2 = core::sha256_hex(payload_v2);

    ModStoreState store;
    store.register_pack("pack.alpha", hash_v1);
    const auto* rec = store.find("pack.alpha");
    REQUIRE(rec != nullptr);
    CHECK(rec->status == PackLifecycleStatus::Available);

    REQUIRE(store.begin_download("pack.alpha"));
    CHECK(store.is_busy("pack.alpha"));
    CHECK_FALSE(store.begin_download("pack.alpha")); // duplicate concurrent job blocked
    CHECK_FALSE(store.begin_remove("pack.alpha"));

    REQUIRE(store.begin_verify("pack.alpha"));
    Str err;
    CHECK_FALSE(store.finish_verify("pack.alpha", corrupted, err));
    CHECK_FALSE(err.empty());
    CHECK(rec->status == PackLifecycleStatus::Available);
    CHECK(rec->hash_state == HashVerifyState::Mismatch);

    REQUIRE(store.begin_download("pack.alpha"));
    REQUIRE(store.begin_verify("pack.alpha"));
    REQUIRE(store.finish_verify("pack.alpha", payload_v1, err));
    CHECK(rec->status == PackLifecycleStatus::Installed);
    CHECK(rec->hash_state == HashVerifyState::Verified);
    CHECK(rec->installed_sha256 == hash_v1);

    // Update detection and rollback on failed update download.
    store.register_pack("pack.alpha", hash_v2, true, hash_v1);
    CHECK(rec->status == PackLifecycleStatus::UpdateAvailable);
    REQUIRE(store.begin_download("pack.alpha"));
    REQUIRE(store.fail_download("pack.alpha", "network reset"));
    CHECK(rec->status == PackLifecycleStatus::UpdateAvailable);
    CHECK(rec->last_error == "network reset");

    // Complete update to v2, then test reinstall and remove rollback/success.
    REQUIRE(store.begin_download("pack.alpha"));
    REQUIRE(store.begin_verify("pack.alpha"));
    REQUIRE(store.finish_verify("pack.alpha", payload_v2, err));
    CHECK(rec->status == PackLifecycleStatus::Installed);
    CHECK(rec->installed_sha256 == hash_v2);

    REQUIRE(store.begin_download("pack.alpha"));
    REQUIRE(store.begin_verify("pack.alpha"));
    REQUIRE(store.finish_verify("pack.alpha", payload_v2, err));
    CHECK(rec->status == PackLifecycleStatus::Installed);

    REQUIRE(store.begin_remove("pack.alpha"));
    REQUIRE(store.finish_remove("pack.alpha", false, "permission denied"));
    CHECK(rec->status == PackLifecycleStatus::Installed);
    CHECK(rec->last_error == "permission denied");

    REQUIRE(store.begin_remove("pack.alpha"));
    REQUIRE(store.finish_remove("pack.alpha", true));
    CHECK(rec->status == PackLifecycleStatus::Available);
    CHECK(rec->installed_sha256.empty());
}

} // namespace
