#include <engine/base/sha256.hpp>
#include <engine/client/mod_store_state.hpp>

namespace client {
namespace {

[[nodiscard]] Str NormalizeHexLower(StrView hex) {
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

[[nodiscard]] bool CatalogEdgeAllowed(CatalogSyncStatus from, CatalogSyncStatus to) noexcept {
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

bool CatalogSyncMachine::CanTransition(CatalogSyncStatus target) const noexcept {
    return CatalogEdgeAllowed(m_status, target);
}

bool CatalogSyncMachine::BeginRefresh() {
    if (!CanTransition(CatalogSyncStatus::Refreshing)) return false;
    m_status = CatalogSyncStatus::Refreshing;
    m_last_error.clear();
    ++m_revision;
    return true;
}

bool CatalogSyncMachine::CompleteRefresh() {
    if (!CanTransition(CatalogSyncStatus::Ready)) return false;
    m_status = CatalogSyncStatus::Ready;
    m_last_error.clear();
    ++m_revision;
    return true;
}

bool CatalogSyncMachine::FailRefresh(StrView error) {
    if (!CanTransition(CatalogSyncStatus::Error)) return false;
    m_status = CatalogSyncStatus::Error;
    m_last_error.assign(error);
    ++m_revision;
    return true;
}

bool CatalogSyncMachine::Reset() {
    if (!CanTransition(CatalogSyncStatus::Idle)) return false;
    m_status = CatalogSyncStatus::Idle;
    m_last_error.clear();
    ++m_revision;
    return true;
}

bool ModStoreState::CanPackTransition(PackLifecycleStatus from, PackLifecycleStatus to) noexcept {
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

void ModStoreState::BumpRecord(PackStateRecord& rec) noexcept {
    ++rec.revision;
    ++m_revision;
}

PackStateRecord* ModStoreState::FindMut(StrView pack_id) noexcept {
    const auto it = m_packs.find(Str(pack_id));
    return it != m_packs.end() ? &it->second : nullptr;
}

const PackStateRecord* ModStoreState::find(StrView pack_id) const noexcept {
    const auto it = m_packs.find(Str(pack_id));
    return it != m_packs.end() ? &it->second : nullptr;
}

bool ModStoreState::IsBusy(StrView pack_id) const noexcept {
    const PackStateRecord* rec = find(pack_id);
    return rec != nullptr && IsPackBusy(rec->status);
}

void ModStoreState::RegisterPack(StrView pack_id, StrView expected_sha256, bool installed, StrView installed_sha256) {
    if (pack_id.empty()) return;
    const Str key(pack_id);
    const Str expected = NormalizeHexLower(expected_sha256);
    const Str installed_hash = NormalizeHexLower(installed_sha256);

    auto& rec = m_packs[key];
    rec.pack_id = key;
    rec.expected_sha256 = expected;
    if (IsPackBusy(rec.status)) {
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
    BumpRecord(rec);
}

bool ModStoreState::BeginDownload(StrView pack_id) {
    PackStateRecord* rec = FindMut(pack_id);
    if (rec == nullptr || !CanPackTransition(rec->status, PackLifecycleStatus::Downloading)) {
        return false;
    }
    rec->prior_stable = rec->status;
    rec->status = PackLifecycleStatus::Downloading;
    rec->hash_state = HashVerifyState::Pending;
    rec->last_error.clear();
    BumpRecord(*rec);
    return true;
}

bool ModStoreState::FailDownload(StrView pack_id, StrView error) {
    PackStateRecord* rec = FindMut(pack_id);
    if (rec == nullptr || rec->status != PackLifecycleStatus::Downloading) return false;
    rec->status = rec->prior_stable;
    rec->hash_state = HashVerifyState::Unverified;
    rec->last_error.assign(error);
    BumpRecord(*rec);
    return true;
}

bool ModStoreState::BeginVerify(StrView pack_id) {
    PackStateRecord* rec = FindMut(pack_id);
    if (rec == nullptr || !CanPackTransition(rec->status, PackLifecycleStatus::Verifying)) {
        return false;
    }
    rec->status = PackLifecycleStatus::Verifying;
    rec->hash_state = HashVerifyState::Pending;
    BumpRecord(*rec);
    return true;
}

bool ModStoreState::FinishVerify(StrView pack_id, ByteSpan payload_bytes, Str& out_error) {
    PackStateRecord* rec = FindMut(pack_id);
    if (rec == nullptr || rec->status != PackLifecycleStatus::Verifying) {
        out_error = "pack is not awaiting verification";
        return false;
    }
    const Str actual = core::Sha256Hex(payload_bytes);
    if (!rec->expected_sha256.empty() && actual != rec->expected_sha256) {
        rec->status = rec->prior_stable;
        rec->hash_state = HashVerifyState::Mismatch;
        rec->last_error = "sha256 mismatch";
        out_error = rec->last_error;
        BumpRecord(*rec);
        return false;
    }
    rec->installed_sha256 = actual;
    rec->status = PackLifecycleStatus::Installed;
    rec->prior_stable = PackLifecycleStatus::Installed;
    rec->hash_state = HashVerifyState::Verified;
    rec->last_error.clear();
    out_error.clear();
    BumpRecord(*rec);
    return true;
}

bool ModStoreState::BeginRemove(StrView pack_id) {
    PackStateRecord* rec = FindMut(pack_id);
    if (rec == nullptr || !CanPackTransition(rec->status, PackLifecycleStatus::Removing)) {
        return false;
    }
    rec->prior_stable = rec->status;
    rec->status = PackLifecycleStatus::Removing;
    rec->last_error.clear();
    BumpRecord(*rec);
    return true;
}

bool ModStoreState::FinishRemove(StrView pack_id, bool ok, StrView error) {
    PackStateRecord* rec = FindMut(pack_id);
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
    BumpRecord(*rec);
    return true;
}

} // namespace client
