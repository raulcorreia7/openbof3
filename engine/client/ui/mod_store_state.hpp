#pragma once

// Explicit CatalogSync and PackLifecycle state machines with validated transitions
// and SHA-256 verification tracking. Zero dependency on platform/network I/O.

#include <engine/core/memory/heap_box.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

namespace client {

using core::ByteSpan;
using core::Str;
using core::StrView;
using core::u64;
using core::u8;

enum class CatalogSyncStatus : u8 {
    Idle = 0,
    Refreshing,
    Ready,
    Error,
};

enum class PackLifecycleStatus : u8 {
    Available = 0,
    Downloading,
    Verifying,
    Installed,
    UpdateAvailable,
    Removing,
};

enum class HashVerifyState : u8 {
    Unverified = 0,
    Pending,
    Verified,
    Mismatch,
};

[[nodiscard]] constexpr bool IsPackBusy(PackLifecycleStatus status) noexcept {
    return status == PackLifecycleStatus::Downloading || status == PackLifecycleStatus::Verifying ||
           status == PackLifecycleStatus::Removing;
}

class CatalogSyncMachine {
public:
    CatalogSyncMachine() = default;

    [[nodiscard]] bool CanTransition(CatalogSyncStatus target) const noexcept;
    bool BeginRefresh();
    bool CompleteRefresh();
    bool FailRefresh(StrView error);
    bool Reset();

    [[nodiscard]] CatalogSyncStatus Status() const noexcept { return m_status; }
    [[nodiscard]] u64 Revision() const noexcept { return m_revision; }
    [[nodiscard]] StrView LastError() const noexcept { return m_last_error; }

private:
    CatalogSyncStatus m_status = CatalogSyncStatus::Idle;
    u64 m_revision = 0u;
    Str m_last_error;
};

struct PackStateRecord {
    Str pack_id;
    PackLifecycleStatus status = PackLifecycleStatus::Available;
    PackLifecycleStatus prior_stable = PackLifecycleStatus::Available;
    HashVerifyState hash_state = HashVerifyState::Unverified;
    Str expected_sha256;
    Str installed_sha256;
    Str last_error;
    u64 revision = 0u;
};

class ModStoreState {
public:
    ModStoreState();
    ~ModStoreState();
    ModStoreState(const ModStoreState&) = delete;
    ModStoreState& operator=(const ModStoreState&) = delete;
    ModStoreState(ModStoreState&&) noexcept;
    ModStoreState& operator=(ModStoreState&&) noexcept;

    [[nodiscard]] CatalogSyncMachine& Catalog() noexcept { return m_catalog; }
    [[nodiscard]] const CatalogSyncMachine& Catalog() const noexcept { return m_catalog; }

    // Registers or updates a pack's catalog metadata and reconciles Installed vs UpdateAvailable.
    // Preserves in-flight busy states without clobbering active operations.
    void RegisterPack(StrView pack_id, StrView expected_sha256, bool installed = false, StrView installed_sha256 = {});

    [[nodiscard]] static bool CanPackTransition(PackLifecycleStatus from, PackLifecycleStatus to) noexcept;

    bool BeginDownload(StrView pack_id);
    bool FailDownload(StrView pack_id, StrView error);
    bool BeginVerify(StrView pack_id);
    // Verifies `payload_bytes` SHA-256 against `expected_sha256`. On match transitions to Installed
    // with HashVerifyState::Verified; on mismatch sets HashVerifyState::Mismatch and rolls back.
    bool FinishVerify(StrView pack_id, ByteSpan payload_bytes, Str& out_error);
    bool BeginRemove(StrView pack_id);
    bool FinishRemove(StrView pack_id, bool ok, StrView error = {});

    [[nodiscard]] const PackStateRecord* find(StrView pack_id) const noexcept;
    [[nodiscard]] bool IsBusy(StrView pack_id) const noexcept;
    [[nodiscard]] u64 Revision() const noexcept { return m_revision; }

private:
    struct Impl;
    [[nodiscard]] PackStateRecord* FindMut(StrView pack_id) noexcept;
    void BumpRecord(PackStateRecord& rec) noexcept;

    CatalogSyncMachine m_catalog{};
    core::HeapBox<Impl> m_impl;
    u64 m_revision = 0u;
};

} // namespace client
