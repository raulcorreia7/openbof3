#include <engine/core/constants.hpp>
#include <engine/core/log/log.hpp>
#include <engine/core/utf8.hpp>
#include <engine/core/vfs/remote_stream.hpp>
#include <engine/core/vfs/vfs.hpp>
#include <engine/platform/fs/directory_mount.hpp>
#include <engine/platform/fs/files.hpp>
#include <engine/platform/fs/source_mount.hpp>
#include <engine/platform/http/http_client.hpp>
#include <engine/platform/iso/mount.hpp>

#include "disc_index.hpp"
#include "disc_source_internal.hpp"

#include <algorithm>
#include <limits>
#include <memory>
#include <mutex>
#include <utility>

namespace bof3::assets::import {
namespace {

namespace fs = std::filesystem;
using core::PathToUtf8;
using disc::Lowercase;
using disc_src::Index;
using disc_src::SectorFile;
using io::ByteSource;
using io::ReadExact;

using core::kConstrainedMemory;
constexpr usize kDefaultCacheEntries = kConstrainedMemory ? 64u : 128u;
constexpr usize kDefaultCacheBytes = (kConstrainedMemory ? usize{8} : usize{16}) * 1024u * 1024u;

using SharedBytes = std::shared_ptr<const std::vector<byte>>;

} // namespace

struct DiscSource::State {
    Index index;
    fs::path path;
    std::shared_ptr<const ByteSource> image;
    io::Vfs vfs;
    disc::SectorLayout layout{};
    bool directory = false;
    bool remote = false;
    mutable std::mutex mtx;
    core::BoundedLRUCache<Str, SharedBytes> file_lru{kDefaultCacheEntries, kDefaultCacheBytes};
};

namespace {

struct SharedRemoteDiscCache {
    std::mutex mutex;
    ankerl::unordered_dense::map<Str, std::weak_ptr<io::RemoteRangeDiscSource>> by_url;
};

SharedRemoteDiscCache& GlobalRemoteDiscCache() {
    static SharedRemoteDiscCache cache{};
    return cache;
}

Expected<std::shared_ptr<io::RemoteRangeDiscSource>, Str> AcquireSharedRemoteDisc(StrView url) {
    auto& cache = GlobalRemoteDiscCache();
    {
        std::scoped_lock lock{cache.mutex};
        if (const auto it = cache.by_url.find(Str{url}); it != cache.by_url.end()) {
            if (auto existing = it->second.lock()) return existing;
        }
    }
    auto remote = io::RemoteRangeDiscSource::Connect(Str{url}, platform::HttpGet);
    if (!remote) return std::unexpected(Str{"cannot open remote disc: "} + Str{io::VfsErrorName(remote.error())});
    std::scoped_lock lock{cache.mutex};
    cache.by_url.insert_or_assign(Str{url}, *remote);
    return *remote;
}

} // namespace

DiscSource::DiscSource() : m_state(std::make_shared<State>()) {}

const fs::path& DiscSource::BinPath() const noexcept {
    static const fs::path empty;
    return m_state ? m_state->path : empty;
}

bool DiscSource::IsOpen() const noexcept {
    return m_state && !m_state->path.empty();
}
bool DiscSource::IsDirectory() const noexcept {
    return m_state && m_state->directory;
}
bool DiscSource::IsRemote() const noexcept {
    return m_state && m_state->remote;
}
bool DiscSource::HasImage() const noexcept {
    return m_state && m_state->image != nullptr;
}
bool DiscSource::HasHostFiles() const noexcept {
    return m_state && !m_state->index.local.empty();
}
u32 DiscSource::SectorSize() const noexcept {
    return m_state ? m_state->layout.stride : 0u;
}
u32 DiscSource::SectorDataOffset() const noexcept {
    return m_state ? m_state->layout.data_offset : 0u;
}
bool DiscSource::HasRawXaSectors() const noexcept {
    return m_state && m_state->layout.HasXa();
}

Expected<void, Str> DiscSource::Open(StrView source_path) {
    if (source_path.starts_with("http://") || source_path.starts_with("https://")) {
        auto remote = AcquireSharedRemoteDisc(source_path);
        if (!remote) return std::unexpected(remote.error());
        const std::shared_ptr<const ByteSource> image = std::move(*remote);
        std::vector<platform::IsoFileRecord> iso_records;
        auto mounted = platform::MakeIsoMount(image, &iso_records);
        if (!mounted)
            return std::unexpected(Str{"failed to mount remote ISO: "} + Str{io::VfsErrorName(mounted.error())});
        auto next = std::make_shared<State>();
        next->index.entries.reserve(iso_records.size());
        next->index.by_path.reserve(iso_records.size());
        for (auto& rec : iso_records) {
            Str key = Lowercase(rec.path);
            const usize idx = next->index.entries.size();
            next->index.entries.push_back(DiscFileEntry{key, rec.lba, rec.size});
            next->index.by_path.insert_or_assign(std::move(key), idx);
        }
        next->directory = false;
        next->remote = true;
        next->path = core::PathFromUtf8(source_path);
        next->image = image;
        next->layout = disc::StreamLayout(*image);
        next->vfs.Add(std::move(*mounted), 0);
        const auto budget = CacheStats();
        if (budget.max_entries) next->file_lru.SetBudget(budget.max_entries, budget.max_bytes);
        m_state = std::move(next);
        return {};
    }
    auto location = disc::Locate(source_path, "SLUS_004.22");
    if (!location) return std::unexpected(location.error());
    if (!location->image && location->tree != disc::Tree::Complete) {
        return std::unexpected("extracted disc folder requires SYSTEM.CNF and SLUS_004.22");
    }
    try {
        const auto& image = location->image;
        std::shared_ptr<const io::Mount> iso_mount;
        Expected<disc_src::Index, Str> index = std::unexpected(Str{});
        if (image) {
            std::vector<platform::IsoFileRecord> iso_records;
            if (auto mounted = platform::MakeIsoMount(image->source, &iso_records)) {
                iso_mount = std::move(*mounted);
                std::vector<DiscFileEntry> image_entries;
                image_entries.reserve(iso_records.size());
                for (auto& rec : iso_records) {
                    image_entries.push_back(DiscFileEntry{std::move(rec.path), rec.lba, rec.size});
                }
                index = disc_src::IndexFiles(*location, std::move(image_entries));
            } else {
                index = disc_src::IndexFiles(*location);
            }
        } else {
            index = disc_src::IndexFiles(*location);
        }
        if (!index) return std::unexpected(index.error());
        if (image && !image->layout.HasXa()) {
            ENGINE_LOG_CH_WARN(core::LogChannel::Engine,
                               "disc image lacks raw XA sector headers: " + PathToUtf8(image->path));
        }
        auto next = std::make_shared<State>();
        next->index = std::move(*index);
        next->directory = location->tree == disc::Tree::Complete;
        next->path = next->directory ? location->folder : image->path;
        if (image) {
            next->image = image->source;
            next->layout = image->layout;
            if (iso_mount) next->vfs.Add(std::move(iso_mount), 0);
        }
        if (location->tree != disc::Tree::None) {
            if (auto dir_mount = platform::MakeSourceMount(location->folder)) {
                next->vfs.Add(std::move(*dir_mount), 1);
            } else if (auto fallback = platform::MakeDirectoryMount(location->folder)) {
                next->vfs.Add(std::move(*fallback), 1);
            }
        }
        const auto budget = CacheStats();
        if (budget.max_entries) next->file_lru.SetBudget(budget.max_entries, budget.max_bytes);
        m_state = std::move(next);
        return {};
    } catch (const fs::filesystem_error& e) {
        return std::unexpected(e.what());
    }
}

std::vector<DiscFileEntry> DiscSource::ListFiles(StrView suffix_filter) const {
    if (!m_state) return {};
    if (suffix_filter.empty()) return m_state->index.entries;
    const Str lower_suffix = Lowercase(suffix_filter);
    std::vector<DiscFileEntry> out;
    for (const auto& e : m_state->index.entries) {
        if (e.path.ends_with(lower_suffix)) out.push_back(e);
    }
    return out;
}

Opt<DiscFileEntry> DiscSource::FindFile(StrView normalized_path) const {
    if (!m_state) return {};
    const auto& index = m_state->index;
    const auto it = index.by_path.find(Lowercase(normalized_path));
    if (it == index.by_path.end()) return {};
    return index.entries[it->second];
}

Opt<fs::path> DiscSource::HostPath(StrView normalized_path) const {
    if (!HasHostFiles()) return {};
    const auto& paths = m_state->index.local;
    const auto it = paths.find(Lowercase(normalized_path));
    if (it == paths.end()) return {};
    return it->second;
}

Expected<void, Str> DiscSource::ReadImage(u64 offset, MutByteSpan out) const {
    if (!HasImage()) return std::unexpected(Str("disc reader has no backing image"));
    if (!io::ReadExact(*m_state->image, offset, out).has_value()) {
        return std::unexpected(Str("failed to read disc image"));
    }
    return {};
}

Expected<std::unique_ptr<ByteSource>, Str> DiscSource::OpenFile(StrView path) const {
    const auto entry = FindFile(path);
    if (!entry) return std::unexpected("disc file not found: " + Str(path));
    if (!disc_src::IsStream(entry->path)) {
        if (auto opened = m_state->vfs.Open(entry->path)) return std::move(*opened);
    }
    if (const auto local = HostPath(entry->path)) {
        auto file = platform::OpenFileSource(*local);
        if (!file) return std::unexpected("cannot open extracted disc file: " + PathToUtf8(*local));
        if (disc_src::IsStream(entry->path)) {
            const auto layout = disc::StreamLayout(**file);
            if (layout.HasXa()) return std::make_unique<SectorFile>(std::move(*file), 0u, entry->size, layout);
        }
        return std::move(*file);
    }
    if (!HasImage()) return std::unexpected("disc reader has no backing image");
    return std::make_unique<SectorFile>(m_state->image, entry->lba, entry->size, m_state->layout);
}

Expected<std::unique_ptr<ByteSource>, Str> DiscSource::OpenStream(StrView path) const {
    const auto entry = FindFile(path);
    if (!entry) return std::unexpected("disc stream not found: " + Str(path));
    auto opened = m_state->vfs.Open(entry->path);
    if (!opened) return std::unexpected("cannot open disc stream from VFS: " + entry->path);
    return std::move(*opened);
}

Expected<SharedBytes, Str> DiscSource::ReadFileShared(StrView normalized_path) const {
    if (!IsOpen()) return std::unexpected(Str("disc reader is not open"));
    const Str key = Lowercase(normalized_path);
    usize cache_limit = 0u;
    if (m_state) {
        std::scoped_lock lock(m_state->mtx);
        if (auto* hit = m_state->file_lru.find(key); hit != nullptr && *hit != nullptr) {
            return *hit;
        }
        cache_limit = m_state->file_lru.Stats().max_bytes;
    }

    auto file = OpenFile(key);
    if (!file) return std::unexpected(file.error());
    const u64 file_size = (*file)->size();
    const auto count = static_cast<usize>(file_size);
    auto buffer = std::make_shared<std::vector<byte>>(count);
    if (count > 0u && !ReadExact(**file, 0u, *buffer)) {
        return std::unexpected("short disc file read: " + key);
    }
    SharedBytes shared = std::move(buffer);
    if (m_state && (cache_limit == 0u || count <= cache_limit)) {
        std::scoped_lock lock(m_state->mtx);
        (void)m_state->file_lru.Put(key, shared, count);
    }
    return shared;
}

Expected<std::vector<byte>, Str> DiscSource::ReadFilePrefix(StrView normalized_path, usize max_bytes) const {
    if (!IsOpen()) return std::unexpected(Str("disc reader is not open"));
    const Str key = Lowercase(normalized_path);
    SharedBytes cached;
    usize cache_limit = 0u;
    if (m_state) {
        std::scoped_lock lock(m_state->mtx);
        if (auto* hit = m_state->file_lru.find(key); hit != nullptr && *hit != nullptr) {
            cached = *hit;
        } else {
            cache_limit = m_state->file_lru.Stats().max_bytes;
        }
    }
    if (cached != nullptr) {
        const usize take = std::min(cached->size(), max_bytes);
        if (take == 0u) return std::vector<byte>{};
        return std::vector<byte>(cached->data(), cached->data() + take);
    }

    auto file = OpenFile(key);
    if (!file) return std::unexpected(file.error());
    const u64 file_size = (*file)->size();
    const auto count = static_cast<usize>(std::min<u64>(file_size, max_bytes));
    if (count == 0u) return std::vector<byte>{};
    if (count == file_size && (cache_limit == 0u || count <= cache_limit)) {
        auto buffer = std::make_shared<std::vector<byte>>(count);
        if (!ReadExact(**file, 0u, *buffer)) {
            return std::unexpected("short disc file read: " + key);
        }
        SharedBytes shared = std::move(buffer);
        {
            std::scoped_lock lock(m_state->mtx);
            (void)m_state->file_lru.Put(key, shared, count);
        }
        return *shared;
    }

    std::vector<byte> data(count);
    if (!ReadExact(**file, 0u, data)) return std::unexpected("short disc file read: " + key);
    return data;
}

Expected<std::vector<byte>, Str> DiscSource::ReadFile(StrView normalized_path) const {
    auto shared = ReadFileShared(normalized_path);
    if (!shared) return std::unexpected(std::move(shared.error()));
    return **shared;
}

void DiscSource::ReadFileAsync(StrView normalized_path, core::JobSystem& jobs,
                               std::function<void(Expected<std::vector<byte>, Str>)> on_done) const {
    Str path_copy(normalized_path);
    jobs.SubmitAsync([source = *this, path_copy = std::move(path_copy), cb = std::move(on_done)](u32) {
        cb(source.ReadFile(path_copy));
    });
}

void DiscSource::PrefetchFiles(Span<const StrView> normalized_paths, core::JobSystem& jobs, bool enabled) const {
    if (!enabled || !IsOpen() || normalized_paths.empty()) return;
    for (const StrView p : normalized_paths) {
        if (p.empty()) continue;
        Str key = Lowercase(p);
        if (m_state) {
            std::scoped_lock lock(m_state->mtx);
            if (m_state->file_lru.contains(key)) continue;
        }
        jobs.SubmitAsync([source = *this, key = std::move(key)](u32) {
            if (auto result = source.ReadFileShared(key); !result) {
                ENGINE_LOG_CH_WARN(core::LogChannel::Engine, result.error());
            }
        });
    }
}

void DiscSource::SetCacheBudget(usize max_entries, usize max_bytes) const {
    if (!m_state) return;
    std::scoped_lock lock(m_state->mtx);
    m_state->file_lru.SetBudget(max_entries, max_bytes);
}

core::LRUCacheStats DiscSource::CacheStats() const {
    if (!m_state) return {};
    std::scoped_lock lock(m_state->mtx);
    return m_state->file_lru.Stats();
}

void DiscSource::ClearCache() const {
    if (!m_state) return;
    std::scoped_lock lock(m_state->mtx);
    m_state->file_lru.clear();
}

} // namespace bof3::assets::import
