#include <engine/core/vfs.hpp>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <limits>
#include <utility>
#include <zstd.h>

namespace engine::vfs {

Expected<std::vector<byte>, ZstdError> zstd_compress(ByteSpan input, i32 level) {
    const usize bound = ZSTD_compressBound(input.size());
    if (ZSTD_isError(bound) != 0) {
        return std::unexpected(ZstdError::InternalError);
    }

    std::vector<byte> out(bound);
    const usize written = ZSTD_compress(out.data(), out.size(), input.data(), input.size(), level);
    if (ZSTD_isError(written) != 0) {
        return std::unexpected(ZstdError::InternalError);
    }
    out.resize(written);
    return out;
}

Expected<std::vector<byte>, ZstdError> zstd_decompress(ByteSpan input, usize max_output_bytes) {
    if (input.empty()) {
        return std::unexpected(ZstdError::InvalidInput);
    }

    const unsigned long long content_size = ZSTD_getFrameContentSize(input.data(), input.size());
    if (content_size == ZSTD_CONTENTSIZE_ERROR) {
        return std::unexpected(ZstdError::CorruptFrame);
    }

    if (content_size != ZSTD_CONTENTSIZE_UNKNOWN) {
        if (content_size > static_cast<unsigned long long>(max_output_bytes)) {
            return std::unexpected(ZstdError::OutputTooLarge);
        }
        std::vector<byte> out(static_cast<usize>(content_size));
        const usize written = ZSTD_decompress(out.data(), out.size(), input.data(), input.size());
        if (ZSTD_isError(written) != 0 || written != out.size()) {
            return std::unexpected(ZstdError::CorruptFrame);
        }
        return out;
    }

    // Streaming decompression when frame content size is unknown.
    struct DStreamDeleter {
        void operator()(ZSTD_DStream* s) const noexcept {
            if (s != nullptr) ZSTD_freeDStream(s);
        }
    };
    std::unique_ptr<ZSTD_DStream, DStreamDeleter> dstream{ZSTD_createDStream()};
    if (!dstream) {
        return std::unexpected(ZstdError::InternalError);
    }
    if (ZSTD_isError(ZSTD_initDStream(dstream.get())) != 0) {
        return std::unexpected(ZstdError::InternalError);
    }

    const usize chunk_cap = std::min(ZSTD_DStreamOutSize(), std::max(usize{1}, max_output_bytes));
    std::vector<byte> scratch(chunk_cap);
    std::vector<byte> out;

    ZSTD_inBuffer in_buf{input.data(), input.size(), 0};
    while (in_buf.pos < in_buf.size) {
        ZSTD_outBuffer out_buf{scratch.data(), scratch.size(), 0};
        const usize ret = ZSTD_decompressStream(dstream.get(), &out_buf, &in_buf);
        if (ZSTD_isError(ret) != 0) {
            return std::unexpected(ZstdError::CorruptFrame);
        }
        if (out_buf.pos > max_output_bytes - out.size()) {
            return std::unexpected(ZstdError::OutputTooLarge);
        }
        out.insert(out.end(), scratch.begin(), scratch.begin() + static_cast<isize>(out_buf.pos));
        if (ret == 0 && in_buf.pos == in_buf.size) {
            break;
        }
    }

    return out;
}

AsyncVfs::AsyncVfs(JobSystem& jobs, foundation::io::vfs initial_vfs) : jobs_(jobs), vfs_(std::move(initial_vfs)) {}

AsyncVfs::~AsyncVfs() {
    wait_all();
}

foundation::io::vfs::mount_id AsyncVfs::add_mount(std::shared_ptr<const foundation::io::mount> provider, i32 priority,
                                                  Str pack_id) {
    std::unique_lock lock(vfs_mtx_);
    auto id = vfs_.add(provider, priority);
    mounts_.push_back(MountRecord{id, priority, next_seq_++, std::move(pack_id), std::move(provider)});
    std::ranges::sort(mounts_, [](const MountRecord& a, const MountRecord& b) {
        if (a.priority != b.priority) return a.priority > b.priority;
        return a.seq > b.seq;
    });
    return id;
}

foundation::io::vfs::mount_id AsyncVfs::add_mount(std::shared_ptr<const foundation::io::mount> provider) {
    return add_mount(std::move(provider), 0, {});
}

bool AsyncVfs::remove_mount(foundation::io::vfs::mount_id id) {
    std::unique_lock lock(vfs_mtx_);
    std::erase_if(mounts_, [&](const MountRecord& rec) { return rec.id == id; });
    return vfs_.remove(id);
}

Opt<Str> AsyncVfs::resolve_provenance(StrView virtual_path) const {
    std::shared_lock lock(vfs_mtx_);
    const auto resolved = vfs_.resolve(virtual_path);
    if (!resolved || resolved->info.directory) {
        return std::nullopt;
    }
    for (const auto& rec : mounts_) {
        if (rec.id == resolved->mount) {
            return rec.pack_id;
        }
    }
    return std::nullopt;
}

foundation::io::vfs AsyncVfs::snapshot() const {
    std::shared_lock lock(vfs_mtx_);
    return vfs_;
}

void AsyncVfs::finish_job() noexcept {
    std::scoped_lock lock(flight_mtx_);
    --in_flight_;
    flight_cv_.notify_all();
}

void AsyncVfs::read_async(StrView path, ReadCallback on_complete) {
    foundation::io::vfs snap = snapshot();
    Str owned_path(path);

    {
        std::scoped_lock lock(flight_mtx_);
        ++in_flight_;
    }

    jobs_.submit_async(
        [this, snap = std::move(snap), owned_path = std::move(owned_path), cb = std::move(on_complete)](u32) mutable {
            struct FlightGuard {
                AsyncVfs* owner;
                ~FlightGuard() noexcept { owner->finish_job(); }
            } guard{this};

            auto opened = snap.open(owned_path);
            if (!opened) {
                if (cb) cb(std::unexpected(opened.error()));
                return;
            }

            const u64 file_size = (*opened)->size();
            if (file_size > static_cast<u64>(std::numeric_limits<usize>::max())) {
                if (cb) cb(std::unexpected(foundation::io::vfs_error::too_large));
                return;
            }

            std::vector<byte> buffer(static_cast<usize>(file_size));
            u64 offset = 0;
            while (offset < file_size) {
                const auto remaining = static_cast<usize>(file_size - offset);
                auto read_res = (*opened)->read_at(offset, MutByteSpan{buffer.data() + offset, remaining});
                if (!read_res) {
                    if (cb) cb(std::unexpected(foundation::io::vfs_error::io));
                    return;
                }
                if (*read_res == 0) {
                    if (cb) cb(std::unexpected(foundation::io::vfs_error::io));
                    return;
                }
                offset += *read_res;
            }

            if (cb) cb(std::move(buffer));
        });
}

void AsyncVfs::stream_async(StrView path, usize chunk_bytes, ChunkCallback on_chunk, DoneCallback on_done) {
    foundation::io::vfs snap = snapshot();
    Str owned_path(path);
    const usize effective_chunk = chunk_bytes == 0 ? usize{64} * 1024 : chunk_bytes;

    {
        std::scoped_lock lock(flight_mtx_);
        ++in_flight_;
    }

    jobs_.submit_async([this, snap = std::move(snap), owned_path = std::move(owned_path), effective_chunk,
                        chunk_cb = std::move(on_chunk), done_cb = std::move(on_done)](u32) mutable {
        struct FlightGuard {
            AsyncVfs* owner;
            ~FlightGuard() noexcept { owner->finish_job(); }
        } guard{this};

        auto opened = snap.open(owned_path);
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
            auto read_res = (*opened)->read_at(offset, MutByteSpan{chunk_buf.data(), to_read});
            if (!read_res) {
                if (done_cb) done_cb(std::unexpected(foundation::io::vfs_error::io));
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

void AsyncVfs::wait_all() {
    std::unique_lock lock(flight_mtx_);
    flight_cv_.wait(lock, [this] { return in_flight_ == 0; });
}

extern "C" std::mutex* engine_core_physfs_global_mutex() noexcept {
    static std::mutex mtx;
    return &mtx;
}

std::mutex& physfs_global_mutex() noexcept {
    return *engine_core_physfs_global_mutex();
}

WatchAssetKind classify_watched_path(StrView path) noexcept {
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

} // namespace engine::vfs
