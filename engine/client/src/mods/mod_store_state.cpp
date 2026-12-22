#include <engine/base/sha256.hpp>
#include <engine/client/mod_store_state.hpp>

namespace client {
namespace {

[[nodiscard]] Str normalize_hex_lower(StrView hex) {
    Str out;
    out.reserve(hex.size());
    for (const char ch : hex) {
        if (ch >= 'A' && ch <= 'F') {
            out.push_back(static_cast<char>(ch + ('a' - 'A')));
        } else {
            out.push_back(ch);
        }
    }
    return out;
}

[[nodiscard]] bool catalog_edge_allowed(CatalogSyncStatus from, CatalogSyncStatus to) noexcept {
    switch (from) {
    case CatalogSyncStatus::Idle:
        return to == CatalogSyncStatus::Refreshing;
    case CatalogSyncStatus::Refreshing:
        return to == CatalogSyncStatus::Ready || to == CatalogSyncStatus::Error;
    case CatalogSyncStatus::Ready:
        return to == CatalogSyncStatus::Refreshing || to == CatalogSyncStatus::Error;
    case CatalogSyncStatus::Error:
        return to == CatalogSyncStatus::Refreshing || to == CatalogSyncStatus::Idle;
    }
    return false;
}

} // namespace

bool CatalogSyncMachine::can_transition(CatalogSyncStatus target) const noexcept {
    return catalog_edge_allowed(status_, target);
}

bool CatalogSyncMachine::begin_refresh() {
    if (!can_transition(CatalogSyncStatus::Refreshing)) return false;
    status_ = CatalogSyncStatus::Refreshing;
    last_error_.clear();
    ++revision_;
    return true;
}

bool CatalogSyncMachine::complete_refresh() {
    if (!can_transition(CatalogSyncStatus::Ready)) return false;
    status_ = CatalogSyncStatus::Ready;
    last_error_.clear();
    ++revision_;
    return true;
}

bool CatalogSyncMachine::fail_refresh(StrView error) {
    if (!can_transition(CatalogSyncStatus::Error)) return false;
    status_ = CatalogSyncStatus::Error;
    last_error_.assign(error);
    ++revision_;
    return true;
}

bool CatalogSyncMachine::reset() {
    if (!can_transition(CatalogSyncStatus::Idle)) return false;
    status_ = CatalogSyncStatus::Idle;
    last_error_.clear();
    ++revision_;
    return true;
}

bool ModStoreState::can_pack_transition(PackLifecycleStatus from, PackLifecycleStatus to) noexcept {
    switch (from) {
    case PackLifecycleStatus::Available:
        return to == PackLifecycleStatus::Downloading;
    case PackLifecycleStatus::UpdateAvailable:
        return to == PackLifecycleStatus::Downloading || to == PackLifecycleStatus::Removing;
    case PackLifecycleStatus::Downloading:
        return to == PackLifecycleStatus::Verifying || to == PackLifecycleStatus::Available ||
               to == PackLifecycleStatus::UpdateAvailable || to == PackLifecycleStatus::Installed;
    case PackLifecycleStatus::Verifying:
        return to == PackLifecycleStatus::Installed || to == PackLifecycleStatus::Available ||
               to == PackLifecycleStatus::UpdateAvailable;
    case PackLifecycleStatus::Installed:
        return to == PackLifecycleStatus::UpdateAvailable || to == PackLifecycleStatus::Downloading ||
               to == PackLifecycleStatus::Removing;
    case PackLifecycleStatus::Removing:
        return to == PackLifecycleStatus::Available || to == PackLifecycleStatus::Installed ||
               to == PackLifecycleStatus::UpdateAvailable;
    }
    return false;
}

void ModStoreState::bump_record(PackStateRecord& rec) noexcept {
    ++rec.revision;
    ++revision_;
}

PackStateRecord* ModStoreState::find_mut(StrView pack_id) noexcept {
    const auto it = packs_.find(Str(pack_id));
    return it != packs_.end() ? &it->second : nullptr;
}

const PackStateRecord* ModStoreState::find(StrView pack_id) const noexcept {
    const auto it = packs_.find(Str(pack_id));
    return it != packs_.end() ? &it->second : nullptr;
}

bool ModStoreState::is_busy(StrView pack_id) const noexcept {
    const PackStateRecord* rec = find(pack_id);
    return rec != nullptr && is_pack_busy(rec->status);
}

void ModStoreState::register_pack(StrView pack_id, StrView expected_sha256, bool installed, StrView installed_sha256) {
    if (pack_id.empty()) return;
    const Str key(pack_id);
    const Str expected = normalize_hex_lower(expected_sha256);
    const Str installed_hash = normalize_hex_lower(installed_sha256);

    auto& rec = packs_[key];
    rec.pack_id = key;
    rec.expected_sha256 = expected;
    if (is_pack_busy(rec.status)) {
        return;
    }
    rec.installed_sha256 = installed ? installed_hash : Str{};
    PackLifecycleStatus next = PackLifecycleStatus::Available;
    if (installed) {
        const bool mismatch = !expected.empty() && installed_hash != expected;
        next = mismatch ? PackLifecycleStatus::UpdateAvailable : PackLifecycleStatus::Installed;
        rec.hash_state = mismatch ? HashVerifyState::Unverified : HashVerifyState::Verified;
    } else {
        rec.hash_state = HashVerifyState::Unverified;
    }
    rec.status = next;
    rec.prior_stable = next;
    rec.last_error.clear();
    bump_record(rec);
}

bool ModStoreState::begin_download(StrView pack_id) {
    PackStateRecord* rec = find_mut(pack_id);
    if (rec == nullptr || !can_pack_transition(rec->status, PackLifecycleStatus::Downloading)) {
        return false;
    }
    rec->prior_stable = rec->status;
    rec->status = PackLifecycleStatus::Downloading;
    rec->hash_state = HashVerifyState::Pending;
    rec->last_error.clear();
    bump_record(*rec);
    return true;
}

bool ModStoreState::fail_download(StrView pack_id, StrView error) {
    PackStateRecord* rec = find_mut(pack_id);
    if (rec == nullptr || rec->status != PackLifecycleStatus::Downloading) return false;
    rec->status = rec->prior_stable;
    rec->hash_state = HashVerifyState::Unverified;
    rec->last_error.assign(error);
    bump_record(*rec);
    return true;
}

bool ModStoreState::begin_verify(StrView pack_id) {
    PackStateRecord* rec = find_mut(pack_id);
    if (rec == nullptr || !can_pack_transition(rec->status, PackLifecycleStatus::Verifying)) {
        return false;
    }
    rec->status = PackLifecycleStatus::Verifying;
    rec->hash_state = HashVerifyState::Pending;
    bump_record(*rec);
    return true;
}

bool ModStoreState::finish_verify(StrView pack_id, ByteSpan payload_bytes, Str& out_error) {
    PackStateRecord* rec = find_mut(pack_id);
    if (rec == nullptr || rec->status != PackLifecycleStatus::Verifying) {
        out_error = "pack is not awaiting verification";
        return false;
    }
    const Str actual = core::sha256_hex(payload_bytes);
    if (!rec->expected_sha256.empty() && actual != rec->expected_sha256) {
        rec->status = rec->prior_stable;
        rec->hash_state = HashVerifyState::Mismatch;
        rec->last_error = "sha256 mismatch";
        out_error = rec->last_error;
        bump_record(*rec);
        return false;
    }
    rec->installed_sha256 = actual;
    rec->status = PackLifecycleStatus::Installed;
    rec->prior_stable = PackLifecycleStatus::Installed;
    rec->hash_state = HashVerifyState::Verified;
    rec->last_error.clear();
    out_error.clear();
    bump_record(*rec);
    return true;
}

bool ModStoreState::begin_remove(StrView pack_id) {
    PackStateRecord* rec = find_mut(pack_id);
    if (rec == nullptr || !can_pack_transition(rec->status, PackLifecycleStatus::Removing)) {
        return false;
    }
    rec->prior_stable = rec->status;
    rec->status = PackLifecycleStatus::Removing;
    rec->last_error.clear();
    bump_record(*rec);
    return true;
}

bool ModStoreState::finish_remove(StrView pack_id, bool ok, StrView error) {
    PackStateRecord* rec = find_mut(pack_id);
    if (rec == nullptr || rec->status != PackLifecycleStatus::Removing) return false;
    if (ok) {
        rec->status = PackLifecycleStatus::Available;
        rec->prior_stable = PackLifecycleStatus::Available;
        rec->installed_sha256.clear();
        rec->hash_state = HashVerifyState::Unverified;
        rec->last_error.clear();
    } else {
        rec->status = rec->prior_stable;
        rec->last_error.assign(error);
    }
    bump_record(*rec);
    return true;
}

} // namespace client
