#include <engine/core/raii/scope_exit.hpp>
#include <engine/core/vfs/async_vfs.hpp>

#include <algorithm>
#include <cctype>
#include <condition_variable>
#include <cstring>
#include <limits>
#include <mutex>
#include <shared_mutex>
#include <utility>

namespace io {

struct AsyncVFS::Impl {
    struct MountRecord {
        io::Vfs::mount_id id{};
        i32 priority = 0;
        u64 seq = 0;
        Str pack_id;
        std::shared_ptr<const io::Mount> provider;
    };

    Impl(JobSystem& jobs_in, io::Vfs initial_vfs) : jobs(jobs_in), vfs(std::move(initial_vfs)) {}

    void FinishJob() noexcept {
        std::scoped_lock lock(flight_mtx);
        --in_flight;
        flight_cv.notify_all();
    }

    JobSystem& jobs;
    mutable std::shared_mutex vfs_mtx;
    io::Vfs vfs;
    std::vector<MountRecord> mounts;
    u64 next_seq = 1;

    mutable std::mutex flight_mtx;
    std::condition_variable flight_cv;
    u64 in_flight = 0;
};

AsyncVFS::AsyncVFS(JobSystem& jobs, io::Vfs initial_vfs)
    : m_impl(core::MakeHeapBox<Impl>(jobs, std::move(initial_vfs))) {}

AsyncVFS::~AsyncVFS() {
    WaitAll();
}

io::Vfs::mount_id AsyncVFS::AddMount(std::shared_ptr<const io::Mount> provider, i32 priority, Str pack_id) {
    std::unique_lock lock(m_impl->vfs_mtx);
    auto id = m_impl->vfs.Add(provider, priority);
    m_impl->mounts.push_back(
        Impl::MountRecord{id, priority, m_impl->next_seq++, std::move(pack_id), std::move(provider)});
    std::ranges::sort(m_impl->mounts, [](const Impl::MountRecord& a, const Impl::MountRecord& b) {
        if (a.priority != b.priority) return a.priority > b.priority;
        return a.seq > b.seq;
    });
    return id;
}

io::Vfs::mount_id AsyncVFS::AddMount(std::shared_ptr<const io::Mount> provider) {
    return AddMount(std::move(provider), 0, {});
}

bool AsyncVFS::RemoveMount(io::Vfs::mount_id id) {
    std::unique_lock lock(m_impl->vfs_mtx);
    std::erase_if(m_impl->mounts, [&](const Impl::MountRecord& rec) { return rec.id == id; });
    return m_impl->vfs.Remove(id);
}

Opt<Str> AsyncVFS::ResolveProvenance(StrView virtual_path) const {
    std::shared_lock lock(m_impl->vfs_mtx);
    const auto resolved = m_impl->vfs.Resolve(virtual_path);
    if (!resolved || resolved->info.directory) {
        return std::nullopt;
    }
    for (const auto& rec : m_impl->mounts) {
        if (rec.id == resolved->mount) {
            return rec.pack_id;
        }
    }
    return std::nullopt;
}

io::Vfs AsyncVFS::Snapshot() const {
    std::shared_lock lock(m_impl->vfs_mtx);
    return m_impl->vfs;
}

void AsyncVFS::ReadAsync(StrView path, ReadCallback on_complete) {
    io::Vfs snap = Snapshot();
    Str owned_path(path);

    {
        std::scoped_lock lock(m_impl->flight_mtx);
        ++m_impl->in_flight;
    }

    m_impl->jobs.SubmitAsync([impl = m_impl.get(), snap = std::move(snap), owned_path = std::move(owned_path),
                              cb = std::move(on_complete)](u32) mutable {
        auto guard = core::raii::MakeScopeExit([impl]() noexcept { impl->FinishJob(); });

        auto opened = snap.Open(owned_path);
        if (!opened) {
            if (cb) cb(std::unexpected(opened.error()));
            return;
        }

        const u64 file_size = (*opened)->size();
        if (file_size > static_cast<u64>(std::numeric_limits<usize>::max())) {
            if (cb) cb(std::unexpected(io::VfsError::TooLarge));
            return;
        }

        std::vector<byte> buffer(static_cast<usize>(file_size));
        u64 offset = 0;
        while (offset < file_size) {
            const auto remaining = static_cast<usize>(file_size - offset);
            auto read_res = (*opened)->ReadAt(offset, MutByteSpan{buffer.data() + offset, remaining});
            if (!read_res) {
                if (cb) cb(std::unexpected(io::VfsError::Io));
                return;
            }
            if (*read_res == 0) {
                if (cb) cb(std::unexpected(io::VfsError::Io));
                return;
            }
            offset += *read_res;
        }

        if (cb) cb(std::move(buffer));
    });
}

void AsyncVFS::StreamAsync(StrView path, usize chunk_bytes, ChunkCallback on_chunk, DoneCallback on_done) {
    io::Vfs snap = Snapshot();
    Str owned_path(path);
    const usize effective_chunk = chunk_bytes == 0 ? usize{64} * 1024 : chunk_bytes;

    {
        std::scoped_lock lock(m_impl->flight_mtx);
        ++m_impl->in_flight;
    }

    m_impl->jobs.SubmitAsync([impl = m_impl.get(), snap = std::move(snap), owned_path = std::move(owned_path),
                              effective_chunk, chunk_cb = std::move(on_chunk),
                              done_cb = std::move(on_done)](u32) mutable {
        auto guard = core::raii::MakeScopeExit([impl]() noexcept { impl->FinishJob(); });

        auto opened = snap.Open(owned_path);
        if (!opened) {
            if (done_cb) done_cb(std::unexpected(opened.error()));
            return;
        }

        const u64 total_size = (*opened)->size();
        const usize buf_size =
            static_cast<usize>(std::min<u64>(static_cast<u64>(effective_chunk), std::max<u64>(1, total_size)));
        std::vector<byte> chunk_buf(buf_size);

        u64 offset = 0;
        while (offset < total_size) {
            const usize to_read =
                static_cast<usize>(std::min<u64>(static_cast<u64>(chunk_buf.size()), total_size - offset));
            auto read_res = (*opened)->ReadAt(offset, MutByteSpan{chunk_buf.data(), to_read});
            if (!read_res) {
                if (done_cb) done_cb(std::unexpected(io::VfsError::Io));
                return;
            }
            if (*read_res == 0) {
                break;
            }
            if (chunk_cb && !chunk_cb(offset, ByteSpan{chunk_buf.data(), *read_res})) {
                offset += *read_res;
                break;
            }
            offset += *read_res;
        }

        if (done_cb) done_cb(offset);
    });
}

void AsyncVFS::WaitAll() {
    std::unique_lock lock(m_impl->flight_mtx);
    m_impl->flight_cv.wait(lock, [this] { return m_impl->in_flight == 0; });
}

WatchAssetKind ClassifyWatchedPath(StrView path) noexcept {
    const usize dot = path.rfind('.');
    if (dot == StrView::npos) return WatchAssetKind::Other;
    const StrView ext = path.substr(dot);
    auto ieq = [](StrView a, StrView b) noexcept {
        if (a.size() != b.size()) return false;
        for (usize i = 0; i < a.size(); ++i) {
            if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) {
                return false;
            }
        }
        return true;
    };
    if (ieq(ext, ".luau") || ieq(ext, ".lua")) return WatchAssetKind::Script;
    if (ieq(ext, ".png") || ieq(ext, ".ktx2")) return WatchAssetKind::Texture;
    if (ieq(ext, ".toml")) {
        if (path.find("locales/") != StrView::npos || path.find("locales\\") != StrView::npos) {
            return WatchAssetKind::Locale;
        }
        return WatchAssetKind::Data;
    }
    return WatchAssetKind::Other;
}

} // namespace io
