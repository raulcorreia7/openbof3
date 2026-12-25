#include <engine/client/mod_store_state.hpp>
#include <engine/core/sha256.hpp>

#include <cstddef>
#include <doctest/doctest.h>
#include <vector>

namespace {

using namespace client;

[[nodiscard]] std::vector<std::byte> ToBytes(StrView text) {
    std::vector<std::byte> out;
    out.reserve(text.size());
    for (const char ch : text) {
        out.push_back(static_cast<std::byte>(ch));
    }
    return out;
}

TEST_CASE("mod_store_state: catalog sync validates transitions and tracks revisions") {
    CatalogSyncMachine catalog;
    CHECK(catalog.Status() == CatalogSyncStatus::Idle);
    CHECK(catalog.Revision() == 0u);
    CHECK_FALSE(catalog.CompleteRefresh());
    CHECK_FALSE(catalog.FailRefresh("invalid"));
    CHECK_FALSE(catalog.Reset());

    REQUIRE(catalog.BeginRefresh());
    CHECK(catalog.Status() == CatalogSyncStatus::Refreshing);
    CHECK(catalog.Revision() == 1u);
    CHECK_FALSE(catalog.BeginRefresh());

    REQUIRE(catalog.FailRefresh("timeout"));
    CHECK(catalog.Status() == CatalogSyncStatus::Error);
    CHECK(catalog.LastError() == "timeout");
    CHECK(catalog.Revision() == 2u);

    REQUIRE(catalog.BeginRefresh());
    CHECK(catalog.LastError().empty());
    REQUIRE(catalog.CompleteRefresh());
    CHECK(catalog.Status() == CatalogSyncStatus::Ready);
    CHECK(catalog.Revision() == 4u);
}

TEST_CASE("mod_store_state: pack lifecycle verifies sha256 and blocks duplicate jobs") {
    const auto payload_v1 = ToBytes("pack-payload-v1");
    const auto payload_v2 = ToBytes("pack-payload-v2");
    const auto corrupted = ToBytes("corrupted-bytes");
    const Str hash_v1 = core::Sha256Hex(payload_v1);
    const Str hash_v2 = core::Sha256Hex(payload_v2);

    ModStoreState store;
    store.RegisterPack("pack.alpha", hash_v1);
    const auto* rec = store.find("pack.alpha");
    REQUIRE(rec != nullptr);
    CHECK(rec->status == PackLifecycleStatus::Available);

    REQUIRE(store.BeginDownload("pack.alpha"));
    CHECK(store.IsBusy("pack.alpha"));
    CHECK_FALSE(store.BeginDownload("pack.alpha")); // duplicate concurrent job blocked
    CHECK_FALSE(store.BeginRemove("pack.alpha"));

    REQUIRE(store.BeginVerify("pack.alpha"));
    Str err;
    CHECK_FALSE(store.FinishVerify("pack.alpha", corrupted, err));
    CHECK_FALSE(err.empty());
    CHECK(rec->status == PackLifecycleStatus::Available);
    CHECK(rec->hash_state == HashVerifyState::Mismatch);

    REQUIRE(store.BeginDownload("pack.alpha"));
    REQUIRE(store.BeginVerify("pack.alpha"));
    REQUIRE(store.FinishVerify("pack.alpha", payload_v1, err));
    CHECK(rec->status == PackLifecycleStatus::Installed);
    CHECK(rec->hash_state == HashVerifyState::Verified);
    CHECK(rec->installed_sha256 == hash_v1);

    // Update detection and rollback on failed update download.
    store.RegisterPack("pack.alpha", hash_v2, true, hash_v1);
    CHECK(rec->status == PackLifecycleStatus::UpdateAvailable);
    REQUIRE(store.BeginDownload("pack.alpha"));
    REQUIRE(store.FailDownload("pack.alpha", "network reset"));
    CHECK(rec->status == PackLifecycleStatus::UpdateAvailable);
    CHECK(rec->last_error == "network reset");

    // Complete update to v2, then test reinstall and remove rollback/success.
    REQUIRE(store.BeginDownload("pack.alpha"));
    REQUIRE(store.BeginVerify("pack.alpha"));
    REQUIRE(store.FinishVerify("pack.alpha", payload_v2, err));
    CHECK(rec->status == PackLifecycleStatus::Installed);
    CHECK(rec->installed_sha256 == hash_v2);

    REQUIRE(store.BeginDownload("pack.alpha"));
    REQUIRE(store.BeginVerify("pack.alpha"));
    REQUIRE(store.FinishVerify("pack.alpha", payload_v2, err));
    CHECK(rec->status == PackLifecycleStatus::Installed);

    REQUIRE(store.BeginRemove("pack.alpha"));
    REQUIRE(store.FinishRemove("pack.alpha", false, "permission denied"));
    CHECK(rec->status == PackLifecycleStatus::Installed);
    CHECK(rec->last_error == "permission denied");

    REQUIRE(store.BeginRemove("pack.alpha"));
    REQUIRE(store.FinishRemove("pack.alpha", true));
    CHECK(rec->status == PackLifecycleStatus::Available);
    CHECK(rec->installed_sha256.empty());
}

} // namespace
