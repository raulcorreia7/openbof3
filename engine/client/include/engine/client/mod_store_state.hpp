#pragma once

// Explicit CatalogSync and PackLifecycle state machines with validated transitions
// and SHA-256 verification tracking. Zero dependency on platform/network I/O.

#include <engine/base/scalars.hpp>
#include <engine/base/strings.hpp>

#include <ankerl/unordered_dense.h>

namespace client {

using namespace core;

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

[[nodiscard]] constexpr bool is_pack_busy(PackLifecycleStatus status) noexcept {
    return status == PackLifecycleStatus::Downloading || status == PackLifecycleStatus::Verifying ||
           status == PackLifecycleStatus::Removing;
}

class CatalogSyncMachine {
public:
    CatalogSyncMachine() = default;

    [[nodiscard]] bool can_transition(CatalogSyncStatus target) const noexcept;
    bool begin_refresh();
    bool complete_refresh();
    bool fail_refresh(StrView error);
    bool reset();

    [[nodiscard]] CatalogSyncStatus status() const noexcept { return status_; }
    [[nodiscard]] u64 revision() const noexcept { return revision_; }
    [[nodiscard]] StrView last_error() const noexcept { return last_error_; }

private:
    CatalogSyncStatus status_ = CatalogSyncStatus::Idle;
    u64 revision_ = 0u;
    Str last_error_;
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
    ModStoreState() = default;

    [[nodiscard]] CatalogSyncMachine& catalog() noexcept { return catalog_; }
    [[nodiscard]] const CatalogSyncMachine& catalog() const noexcept { return catalog_; }

    // Registers or updates a pack's catalog metadata and reconciles Installed vs UpdateAvailable.
    // Preserves in-flight busy states without clobbering active operations.
    void register_pack(StrView pack_id, StrView expected_sha256, bool installed = false, StrView installed_sha256 = {});

    [[nodiscard]] static bool can_pack_transition(PackLifecycleStatus from, PackLifecycleStatus to) noexcept;

    bool begin_download(StrView pack_id);
    bool fail_download(StrView pack_id, StrView error);
    bool begin_verify(StrView pack_id);
    // Verifies `payload_bytes` SHA-256 against `expected_sha256`. On match transitions to Installed
    // with HashVerifyState::Verified; on mismatch sets HashVerifyState::Mismatch and rolls back.
    bool finish_verify(StrView pack_id, ByteSpan payload_bytes, Str& out_error);
    bool begin_remove(StrView pack_id);
    bool finish_remove(StrView pack_id, bool ok, StrView error = {});

    [[nodiscard]] const PackStateRecord* find(StrView pack_id) const noexcept;
    [[nodiscard]] bool is_busy(StrView pack_id) const noexcept;
    [[nodiscard]] u64 revision() const noexcept { return revision_; }

private:
    [[nodiscard]] PackStateRecord* find_mut(StrView pack_id) noexcept;
    void bump_record(PackStateRecord& rec) noexcept;

    CatalogSyncMachine catalog_{};
    ankerl::unordered_dense::map<Str, PackStateRecord> packs_;
    u64 revision_ = 0u;
};

} // namespace client
