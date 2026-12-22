#include <engine/base/asset_store.hpp>
#include <engine/base/profile.hpp>

#include <utility>

namespace core {

namespace {

[[nodiscard]] Str NormalizeMatchPath(StrView raw) {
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

[[nodiscard]] bool PathsMatchExactOrSuffix(StrView entry_path, StrView query_path) {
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

AssetSystem::AssetSystem(io::AsyncVFS& vfs) : m_vfs(vfs) {}

AssetSystem::~AssetSystem() {
    std::unique_lock lock(m_mtx);
    m_cv.wait(lock, [this] { return m_in_flight == 0; });
}

void AssetSystem::RegisterAdapter(StrID format, FormatDecodeFn fn) {
    m_adapters.RegisterAdapter(format, std::move(fn));
}

void AssetSystem::DispatchLoadLocked(u32 slot_index, u32 generation, u64 epoch, const Str& vfs_path, StrID format) {
    ++m_in_flight;
    m_dispatch_count.fetch_add(1, std::memory_order_relaxed);

    m_vfs.ReadAsync(vfs_path, [this, slot_index, generation, epoch, format](io::AsyncVFS::ReadResult result) {
        ENGINE_PROFILE_ZONE_NAMED("asset_store_load");
        AssetState final_state = AssetState::Failed;
        AssetError final_error = AssetError::None;
        std::shared_ptr<const AssetPayload> final_payload;

        if (!result) {
            final_error = AssetError::VFSError;
        } else {
            auto decoded = m_adapters.Decode(format, ByteSpan{result->data(), result->size()});
            if (!decoded) {
                final_error = decoded.error();
            } else {
                final_state = AssetState::Ready;
                final_payload = std::make_shared<AssetPayload>(std::move(*decoded));
            }
        }

        {
            std::scoped_lock lock(m_mtx);
            if (slot_index < m_slots.size()) {
                Entry& e = m_slots[slot_index];
                if (e.occupied && e.generation == generation && e.load_epoch == epoch) {
                    e.state = final_state;
                    e.error = final_error;
                    e.payload = std::move(final_payload);
                }
            }
            --m_in_flight;
            m_cv.notify_all();
        }
    });
}

AssetHandle AssetSystem::Request(StrID asset_id, StrView vfs_path, StrID format) {
    std::scoped_lock lock(m_mtx);

    if (const auto it = m_by_id.find(asset_id); it != m_by_id.end()) {
        const u32 idx = it->second;
        Entry& existing = m_slots[idx];
        ++existing.ref_count;
        if (existing.state == AssetState::Failed) {
            existing.vfs_path = Str(vfs_path);
            existing.format = format;
            existing.state = AssetState::Pending;
            existing.error = AssetError::None;
            existing.payload.reset();
            ++existing.load_epoch;
            DispatchLoadLocked(idx, existing.generation, existing.load_epoch, existing.vfs_path, existing.format);
        }
        return AssetHandle{idx, existing.generation};
    }

    u32 idx = 0;
    if (!m_free_list.empty()) {
        idx = m_free_list.back();
        m_free_list.pop_back();
    } else {
        idx = static_cast<u32>(m_slots.size());
        m_slots.emplace_back();
    }

    Entry& entry = m_slots[idx];
    entry.occupied = true;
    entry.asset_id = asset_id;
    entry.vfs_path = Str(vfs_path);
    entry.format = format;
    entry.ref_count = 1;
    ++entry.load_epoch;
    entry.state = AssetState::Pending;
    entry.error = AssetError::None;
    entry.payload.reset();

    m_by_id.emplace(asset_id, idx);
    DispatchLoadLocked(idx, entry.generation, entry.load_epoch, entry.vfs_path, entry.format);
    return AssetHandle{idx, entry.generation};
}

AssetState AssetSystem::State(AssetHandle handle) const {
    std::scoped_lock lock(m_mtx);
    if (!handle.Valid() || handle.index >= m_slots.size()) return AssetState::Failed;
    const Entry& e = m_slots[handle.index];
    if (!e.occupied || e.generation != handle.generation) return AssetState::Failed;
    return e.state;
}

AssetError AssetSystem::error(AssetHandle handle) const {
    std::scoped_lock lock(m_mtx);
    if (!handle.Valid() || handle.index >= m_slots.size()) return AssetError::InvalidHandle;
    const Entry& e = m_slots[handle.index];
    if (!e.occupied || e.generation != handle.generation) return AssetError::InvalidHandle;
    return e.error;
}

std::shared_ptr<const AssetPayload> AssetSystem::get(AssetHandle handle) const {
    std::scoped_lock lock(m_mtx);
    if (!handle.Valid() || handle.index >= m_slots.size()) return nullptr;
    const Entry& e = m_slots[handle.index];
    if (!e.occupied || e.generation != handle.generation || e.state != AssetState::Ready) return nullptr;
    return e.payload;
}

bool AssetSystem::Wait(AssetHandle handle) const {
    std::unique_lock lock(m_mtx);
    if (!handle.Valid() || handle.index >= m_slots.size()) return false;
    m_cv.wait(lock, [this, handle] {
        const Entry& e = m_slots[handle.index];
        return !e.occupied || e.generation != handle.generation || e.state != AssetState::Pending;
    });
    const Entry& e = m_slots[handle.index];
    return e.occupied && e.generation == handle.generation && e.state == AssetState::Ready;
}

void AssetSystem::Release(AssetHandle handle) {
    std::scoped_lock lock(m_mtx);
    if (!handle.Valid() || handle.index >= m_slots.size()) return;
    Entry& e = m_slots[handle.index];
    if (!e.occupied || e.generation != handle.generation || e.ref_count == 0) return;

    --e.ref_count;
    if (e.ref_count == 0) {
        m_by_id.erase(e.asset_id);
        e.occupied = false;
        e.asset_id = StrID{};
        e.vfs_path.clear();
        e.format = StrID{};
        e.payload.reset();
        e.generation = NextGeneration(e.generation);
        m_free_list.push_back(handle.index);
    }
}

void AssetSystem::InvalidateSlotLocked(u32 slot_index) {
    Entry& e = m_slots[slot_index];
    e.state = AssetState::Pending;
    e.error = AssetError::None;
    e.payload.reset();
    ++e.load_epoch;
    m_invalidation_count.fetch_add(1u, std::memory_order_relaxed);
    DispatchLoadLocked(slot_index, e.generation, e.load_epoch, e.vfs_path, e.format);
}

bool AssetSystem::Invalidate(StrID asset_id) {
    std::scoped_lock lock(m_mtx);
    const auto it = m_by_id.find(asset_id);
    if (it == m_by_id.end()) return false;

    const u32 idx = it->second;
    if (!m_slots[idx].occupied) return false;
    InvalidateSlotLocked(idx);
    return true;
}

usize AssetSystem::InvalidatePath(StrView vfs_path) {
    const Str query = NormalizeMatchPath(vfs_path);
    if (query.empty()) return 0u;

    std::scoped_lock lock(m_mtx);
    usize reloaded = 0u;
    for (u32 idx = 0u; idx < static_cast<u32>(m_slots.size()); ++idx) {
        const Entry& e = m_slots[idx];
        if (!e.occupied) continue;
        if (PathsMatchExactOrSuffix(NormalizeMatchPath(e.vfs_path), query)) {
            InvalidateSlotLocked(idx);
            ++reloaded;
        }
    }
    return reloaded;
}

usize AssetSystem::InvalidateAll() {
    std::scoped_lock lock(m_mtx);
    usize reloaded = 0u;
    for (u32 idx = 0u; idx < static_cast<u32>(m_slots.size()); ++idx) {
        if (!m_slots[idx].occupied) continue;
        InvalidateSlotLocked(idx);
        ++reloaded;
    }
    return reloaded;
}

usize AssetSystem::ResidentCount() const {
    std::scoped_lock lock(m_mtx);
    return m_by_id.size();
}

u64 AssetSystem::DispatchCount() const noexcept {
    return m_dispatch_count.load(std::memory_order_relaxed);
}

u64 AssetSystem::InvalidationCount() const noexcept {
    return m_invalidation_count.load(std::memory_order_relaxed);
}

} // namespace core
