#include <engine/core/asset_store.hpp>
#include <engine/core/profile.hpp>

#include <ankerl/unordered_dense.h>
#include <atomic>
#include <condition_variable>
#include <limits>
#include <mutex>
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

[[nodiscard]] constexpr u32 NextGeneration(u32 gen) noexcept {
    return gen == std::numeric_limits<u32>::max() ? 1u : gen + 1u;
}

} // namespace

struct AssetSystem::Impl {
    struct Entry {
        u32 generation = 1;
        bool occupied = false;
        StrID asset_id{};
        Str vfs_path;
        StrID format{};
        u32 ref_count = 0;
        u64 load_epoch = 0;
        AssetState state = AssetState::Pending;
        AssetError error = AssetError::None;
        std::shared_ptr<const AssetPayload> payload;
    };

    explicit Impl(io::AsyncVFS& vfs_in) : vfs(vfs_in) {}

    void DispatchLoadLocked(u32 slot_index, u32 generation, u64 epoch, const Str& vfs_path, StrID format) {
        ++in_flight;
        dispatch_count.fetch_add(1, std::memory_order_relaxed);

        vfs.ReadAsync(vfs_path, [this, slot_index, generation, epoch, format](io::AsyncVFS::ReadResult result) {
            ENGINE_PROFILE_ZONE_NAMED("asset_store_load");
            AssetState final_state = AssetState::Failed;
            AssetError final_error = AssetError::None;
            std::shared_ptr<const AssetPayload> final_payload;

            if (!result) {
                final_error = AssetError::VFSError;
            } else {
                auto decoded = adapters.Decode(format, ByteSpan{result->data(), result->size()});
                if (!decoded) {
                    final_error = decoded.error();
                } else {
                    final_state = AssetState::Ready;
                    final_payload = std::make_shared<AssetPayload>(std::move(*decoded));
                }
            }

            {
                std::scoped_lock lock(mtx);
                if (slot_index < slots.size()) {
                    Entry& e = slots[slot_index];
                    if (e.occupied && e.generation == generation && e.load_epoch == epoch) {
                        e.state = final_state;
                        e.error = final_error;
                        e.payload = std::move(final_payload);
                    }
                }
                --in_flight;
                cv.notify_all();
            }
        });
    }

    void InvalidateSlotLocked(u32 slot_index) {
        Entry& e = slots[slot_index];
        e.state = AssetState::Pending;
        e.error = AssetError::None;
        e.payload.reset();
        ++e.load_epoch;
        invalidation_count.fetch_add(1u, std::memory_order_relaxed);
        DispatchLoadLocked(slot_index, e.generation, e.load_epoch, e.vfs_path, e.format);
    }

    io::AsyncVFS& vfs;
    FormatRegistry adapters;

    mutable std::mutex mtx;
    mutable std::condition_variable cv;
    std::vector<Entry> slots;
    std::vector<u32> free_list;
    ankerl::unordered_dense::map<StrID, u32> by_id;
    u64 in_flight = 0;
    std::atomic<u64> dispatch_count{0};
    std::atomic<u64> invalidation_count{0};
};

AssetSystem::AssetSystem(io::AsyncVFS& vfs) : m_impl(MakeHeapBox<Impl>(vfs)) {}

AssetSystem::~AssetSystem() {
    std::unique_lock lock(m_impl->mtx);
    m_impl->cv.wait(lock, [this] { return m_impl->in_flight == 0; });
}

void AssetSystem::RegisterAdapter(StrID format, FormatDecodeFn fn) {
    m_impl->adapters.RegisterAdapter(format, std::move(fn));
}

AssetHandle AssetSystem::Request(StrID asset_id, StrView vfs_path, StrID format) {
    std::scoped_lock lock(m_impl->mtx);

    if (const auto it = m_impl->by_id.find(asset_id); it != m_impl->by_id.end()) {
        const u32 idx = it->second;
        Impl::Entry& existing = m_impl->slots[idx];
        ++existing.ref_count;
        if (existing.state == AssetState::Failed) {
            existing.vfs_path = Str(vfs_path);
            existing.format = format;
            existing.state = AssetState::Pending;
            existing.error = AssetError::None;
            existing.payload.reset();
            ++existing.load_epoch;
            m_impl->DispatchLoadLocked(idx, existing.generation, existing.load_epoch, existing.vfs_path,
                                       existing.format);
        }
        return AssetHandle{idx, existing.generation};
    }

    u32 idx = 0;
    if (!m_impl->free_list.empty()) {
        idx = m_impl->free_list.back();
        m_impl->free_list.pop_back();
    } else {
        idx = static_cast<u32>(m_impl->slots.size());
        m_impl->slots.emplace_back();
    }

    Impl::Entry& entry = m_impl->slots[idx];
    entry.occupied = true;
    entry.asset_id = asset_id;
    entry.vfs_path = Str(vfs_path);
    entry.format = format;
    entry.ref_count = 1;
    ++entry.load_epoch;
    entry.state = AssetState::Pending;
    entry.error = AssetError::None;
    entry.payload.reset();

    m_impl->by_id.emplace(asset_id, idx);
    m_impl->DispatchLoadLocked(idx, entry.generation, entry.load_epoch, entry.vfs_path, entry.format);
    return AssetHandle{idx, entry.generation};
}

AssetState AssetSystem::State(AssetHandle handle) const {
    std::scoped_lock lock(m_impl->mtx);
    if (!handle.Valid() || handle.index >= m_impl->slots.size()) return AssetState::Failed;
    const Impl::Entry& e = m_impl->slots[handle.index];
    if (!e.occupied || e.generation != handle.generation) return AssetState::Failed;
    return e.state;
}

AssetError AssetSystem::error(AssetHandle handle) const {
    std::scoped_lock lock(m_impl->mtx);
    if (!handle.Valid() || handle.index >= m_impl->slots.size()) return AssetError::InvalidHandle;
    const Impl::Entry& e = m_impl->slots[handle.index];
    if (!e.occupied || e.generation != handle.generation) return AssetError::InvalidHandle;
    return e.error;
}

std::shared_ptr<const AssetPayload> AssetSystem::get(AssetHandle handle) const {
    std::scoped_lock lock(m_impl->mtx);
    if (!handle.Valid() || handle.index >= m_impl->slots.size()) return nullptr;
    const Impl::Entry& e = m_impl->slots[handle.index];
    if (!e.occupied || e.generation != handle.generation || e.state != AssetState::Ready) return nullptr;
    return e.payload;
}

bool AssetSystem::Wait(AssetHandle handle) const {
    std::unique_lock lock(m_impl->mtx);
    if (!handle.Valid() || handle.index >= m_impl->slots.size()) return false;
    m_impl->cv.wait(lock, [this, handle] {
        const Impl::Entry& e = m_impl->slots[handle.index];
        return !e.occupied || e.generation != handle.generation || e.state != AssetState::Pending;
    });
    const Impl::Entry& e = m_impl->slots[handle.index];
    return e.occupied && e.generation == handle.generation && e.state == AssetState::Ready;
}

void AssetSystem::Release(AssetHandle handle) {
    std::scoped_lock lock(m_impl->mtx);
    if (!handle.Valid() || handle.index >= m_impl->slots.size()) return;
    Impl::Entry& e = m_impl->slots[handle.index];
    if (!e.occupied || e.generation != handle.generation || e.ref_count == 0) return;

    --e.ref_count;
    if (e.ref_count == 0) {
        m_impl->by_id.erase(e.asset_id);
        e.occupied = false;
        e.asset_id = StrID{};
        e.vfs_path.clear();
        e.format = StrID{};
        e.payload.reset();
        e.generation = NextGeneration(e.generation);
        m_impl->free_list.push_back(handle.index);
    }
}

bool AssetSystem::Invalidate(StrID asset_id) {
    std::scoped_lock lock(m_impl->mtx);
    const auto it = m_impl->by_id.find(asset_id);
    if (it == m_impl->by_id.end()) return false;

    const u32 idx = it->second;
    if (!m_impl->slots[idx].occupied) return false;
    m_impl->InvalidateSlotLocked(idx);
    return true;
}

usize AssetSystem::InvalidatePath(StrView vfs_path) {
    const Str query = NormalizeMatchPath(vfs_path);
    if (query.empty()) return 0u;

    std::scoped_lock lock(m_impl->mtx);
    usize reloaded = 0u;
    for (u32 idx = 0u; idx < static_cast<u32>(m_impl->slots.size()); ++idx) {
        const Impl::Entry& e = m_impl->slots[idx];
        if (!e.occupied) continue;
        if (PathsMatchExactOrSuffix(NormalizeMatchPath(e.vfs_path), query)) {
            m_impl->InvalidateSlotLocked(idx);
            ++reloaded;
        }
    }
    return reloaded;
}

usize AssetSystem::InvalidateAll() {
    std::scoped_lock lock(m_impl->mtx);
    usize reloaded = 0u;
    for (u32 idx = 0u; idx < static_cast<u32>(m_impl->slots.size()); ++idx) {
        if (!m_impl->slots[idx].occupied) continue;
        m_impl->InvalidateSlotLocked(idx);
        ++reloaded;
    }
    return reloaded;
}

usize AssetSystem::ResidentCount() const {
    std::scoped_lock lock(m_impl->mtx);
    return m_impl->by_id.size();
}

u64 AssetSystem::DispatchCount() const noexcept {
    return m_impl->dispatch_count.load(std::memory_order_relaxed);
}

u64 AssetSystem::InvalidationCount() const noexcept {
    return m_impl->invalidation_count.load(std::memory_order_relaxed);
}

} // namespace core
