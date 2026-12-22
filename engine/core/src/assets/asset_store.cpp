#include <engine/core/asset_store.hpp>
#include <engine/core/profile.hpp>

#include <algorithm>
#include <cstring>
#include <utility>

namespace engine::core {

namespace {

[[nodiscard]] Str normalize_match_path(StrView raw) {
    Str out;
    out.reserve(raw.size());
    for (const char ch : raw) {
        const char norm = (ch == '\\') ? '/' : ch;
        if (norm == '/' && !out.empty() && out.back() == '/') continue;
        out.push_back(norm);
    }
    while (!out.empty() && out.front() == '/') out.erase(out.begin());
    while (!out.empty() && out.back() == '/') out.pop_back();
    return out;
}

[[nodiscard]] bool paths_match_exact_or_suffix(StrView entry_path, StrView query_path) {
    if (entry_path.empty() || query_path.empty()) return false;
    if (entry_path == query_path) return true;
    if (entry_path.size() > query_path.size() && entry_path.ends_with(query_path) &&
        entry_path[entry_path.size() - query_path.size() - 1u] == '/') {
        return true;
    }
    if (query_path.size() > entry_path.size() && query_path.ends_with(entry_path) &&
        query_path[query_path.size() - entry_path.size() - 1u] == '/') {
        return true;
    }
    return false;
}

} // namespace

FormatAdapterRegistry::FormatAdapterRegistry() {
    register_adapter(kFormatRaw, [](ByteSpan raw) -> Expected<AssetPayload, AssetError> {
        AssetPayload out{};
        out.format = kFormatRaw;
        out.bytes.assign(raw.begin(), raw.end());
        return out;
    });

    register_adapter(kFormatZstd, [](ByteSpan raw) -> Expected<AssetPayload, AssetError> {
        auto decompressed = zstd_decompress(raw);
        if (!decompressed) {
            return std::unexpected(AssetError::DecodeFailed);
        }
        AssetPayload out{};
        out.format = kFormatZstd;
        out.bytes = std::move(*decompressed);
        return out;
    });

    register_adapter(kFormatUtf8, [](ByteSpan raw) -> Expected<AssetPayload, AssetError> {
        AssetPayload out{};
        out.format = kFormatUtf8;
        out.bytes.assign(raw.begin(), raw.end());
        out.text.resize(raw.size());
        if (!raw.empty()) {
            std::memcpy(out.text.data(), raw.data(), raw.size());
        }
        return out;
    });
}

void FormatAdapterRegistry::register_adapter(StrId format, FormatDecodeFn fn) {
    std::unique_lock lock(mtx_);
    adapters_.insert_or_assign(format, std::move(fn));
}

bool FormatAdapterRegistry::has_adapter(StrId format) const {
    std::shared_lock lock(mtx_);
    return adapters_.contains(format);
}

Expected<AssetPayload, AssetError> FormatAdapterRegistry::decode(StrId format, ByteSpan raw_bytes) const {
    FormatDecodeFn fn;
    {
        std::shared_lock lock(mtx_);
        const auto it = adapters_.find(format);
        if (it == adapters_.end() || !it->second) {
            return std::unexpected(AssetError::UnknownFormat);
        }
        fn = it->second;
    }
    return fn(raw_bytes);
}

AssetStore::AssetStore(AsyncVfs& vfs) : vfs_(vfs) {}

AssetStore::~AssetStore() {
    std::unique_lock lock(mtx_);
    cv_.wait(lock, [this] { return in_flight_ == 0; });
}

void AssetStore::register_adapter(StrId format, FormatDecodeFn fn) {
    adapters_.register_adapter(format, std::move(fn));
}

void AssetStore::dispatch_load_locked(u32 slot_index, u32 generation, u64 epoch, const Str& vfs_path, StrId format) {
    ++in_flight_;
    dispatch_count_.fetch_add(1, std::memory_order_relaxed);

    vfs_.read_async(vfs_path, [this, slot_index, generation, epoch, format](AsyncVfs::ReadResult result) {
        ENGINE_PROFILE_ZONE_NAMED("asset_store_load");
        AssetState final_state = AssetState::Failed;
        AssetError final_error = AssetError::None;
        std::shared_ptr<const AssetPayload> final_payload;

        if (!result) {
            final_error = AssetError::VfsError;
        } else {
            auto decoded = adapters_.decode(format, ByteSpan{result->data(), result->size()});
            if (!decoded) {
                final_error = decoded.error();
            } else {
                final_state = AssetState::Ready;
                final_payload = std::make_shared<AssetPayload>(std::move(*decoded));
            }
        }

        {
            std::scoped_lock lock(mtx_);
            if (slot_index < slots_.size()) {
                Entry& e = slots_[slot_index];
                if (e.occupied && e.generation == generation && e.load_epoch == epoch) {
                    e.state = final_state;
                    e.error = final_error;
                    e.payload = std::move(final_payload);
                }
            }
            --in_flight_;
            cv_.notify_all();
        }
    });
}

AssetHandle AssetStore::request(StrId asset_id, StrView vfs_path, StrId format) {
    std::scoped_lock lock(mtx_);

    if (const auto it = by_id_.find(asset_id); it != by_id_.end()) {
        const u32 idx = it->second;
        Entry& existing = slots_[idx];
        ++existing.ref_count;
        if (existing.state == AssetState::Failed) {
            existing.vfs_path = Str(vfs_path);
            existing.format = format;
            existing.state = AssetState::Pending;
            existing.error = AssetError::None;
            existing.payload.reset();
            ++existing.load_epoch;
            dispatch_load_locked(idx, existing.generation, existing.load_epoch, existing.vfs_path, existing.format);
        }
        return AssetHandle{idx, existing.generation};
    }

    u32 idx = 0;
    if (!free_list_.empty()) {
        idx = free_list_.back();
        free_list_.pop_back();
    } else {
        idx = static_cast<u32>(slots_.size());
        slots_.emplace_back();
    }

    Entry& entry = slots_[idx];
    entry.occupied = true;
    entry.asset_id = asset_id;
    entry.vfs_path = Str(vfs_path);
    entry.format = format;
    entry.ref_count = 1;
    ++entry.load_epoch;
    entry.state = AssetState::Pending;
    entry.error = AssetError::None;
    entry.payload.reset();

    by_id_.emplace(asset_id, idx);
    dispatch_load_locked(idx, entry.generation, entry.load_epoch, entry.vfs_path, entry.format);
    return AssetHandle{idx, entry.generation};
}

AssetState AssetStore::state(AssetHandle handle) const {
    std::scoped_lock lock(mtx_);
    if (!handle.valid() || handle.index >= slots_.size()) return AssetState::Failed;
    const Entry& e = slots_[handle.index];
    if (!e.occupied || e.generation != handle.generation) return AssetState::Failed;
    return e.state;
}

AssetError AssetStore::error(AssetHandle handle) const {
    std::scoped_lock lock(mtx_);
    if (!handle.valid() || handle.index >= slots_.size()) return AssetError::InvalidHandle;
    const Entry& e = slots_[handle.index];
    if (!e.occupied || e.generation != handle.generation) return AssetError::InvalidHandle;
    return e.error;
}

std::shared_ptr<const AssetPayload> AssetStore::get(AssetHandle handle) const {
    std::scoped_lock lock(mtx_);
    if (!handle.valid() || handle.index >= slots_.size()) return nullptr;
    const Entry& e = slots_[handle.index];
    if (!e.occupied || e.generation != handle.generation || e.state != AssetState::Ready) return nullptr;
    return e.payload;
}

bool AssetStore::wait(AssetHandle handle) const {
    std::unique_lock lock(mtx_);
    if (!handle.valid() || handle.index >= slots_.size()) return false;
    cv_.wait(lock, [this, handle] {
        const Entry& e = slots_[handle.index];
        return !e.occupied || e.generation != handle.generation || e.state != AssetState::Pending;
    });
    const Entry& e = slots_[handle.index];
    return e.occupied && e.generation == handle.generation && e.state == AssetState::Ready;
}

void AssetStore::release(AssetHandle handle) {
    std::scoped_lock lock(mtx_);
    if (!handle.valid() || handle.index >= slots_.size()) return;
    Entry& e = slots_[handle.index];
    if (!e.occupied || e.generation != handle.generation || e.ref_count == 0) return;

    --e.ref_count;
    if (e.ref_count == 0) {
        by_id_.erase(e.asset_id);
        e.occupied = false;
        e.asset_id = StrId{};
        e.vfs_path.clear();
        e.format = StrId{};
        e.payload.reset();
        e.generation = next_generation(e.generation);
        free_list_.push_back(handle.index);
    }
}

void AssetStore::invalidate_slot_locked(u32 slot_index) {
    Entry& e = slots_[slot_index];
    e.state = AssetState::Pending;
    e.error = AssetError::None;
    e.payload.reset();
    ++e.load_epoch;
    invalidation_count_.fetch_add(1u, std::memory_order_relaxed);
    dispatch_load_locked(slot_index, e.generation, e.load_epoch, e.vfs_path, e.format);
}

bool AssetStore::invalidate(StrId asset_id) {
    std::scoped_lock lock(mtx_);
    const auto it = by_id_.find(asset_id);
    if (it == by_id_.end()) return false;

    const u32 idx = it->second;
    if (!slots_[idx].occupied) return false;
    invalidate_slot_locked(idx);
    return true;
}

usize AssetStore::invalidate_path(StrView vfs_path) {
    const Str query = normalize_match_path(vfs_path);
    if (query.empty()) return 0u;

    std::scoped_lock lock(mtx_);
    usize reloaded = 0u;
    for (u32 idx = 0u; idx < static_cast<u32>(slots_.size()); ++idx) {
        const Entry& e = slots_[idx];
        if (!e.occupied) continue;
        if (paths_match_exact_or_suffix(normalize_match_path(e.vfs_path), query)) {
            invalidate_slot_locked(idx);
            ++reloaded;
        }
    }
    return reloaded;
}

usize AssetStore::invalidate_all() {
    std::scoped_lock lock(mtx_);
    usize reloaded = 0u;
    for (u32 idx = 0u; idx < static_cast<u32>(slots_.size()); ++idx) {
        if (!slots_[idx].occupied) continue;
        invalidate_slot_locked(idx);
        ++reloaded;
    }
    return reloaded;
}

usize AssetStore::resident_count() const {
    std::scoped_lock lock(mtx_);
    return by_id_.size();
}

u64 AssetStore::dispatch_count() const noexcept {
    return dispatch_count_.load(std::memory_order_relaxed);
}

u64 AssetStore::invalidation_count() const noexcept {
    return invalidation_count_.load(std::memory_order_relaxed);
}

} // namespace engine::core
