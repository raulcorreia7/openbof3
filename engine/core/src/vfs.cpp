#include <engine/core/vfs.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <cctype>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <limits>
#include <physfs.h>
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
    for (const auto& rec : mounts_) {
        if (rec.provider) {
            if (auto st = rec.provider->stat(virtual_path); st.has_value() && !st->directory) {
                return rec.pack_id;
            }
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

namespace {

constexpr u64 kMaxPhysfsReadBytes = u64{256} * 1024u * 1024u;
u32 g_physfs_refs = 0;

bool physfs_acquire(cstr argv0) {
    std::scoped_lock lock(physfs_global_mutex());
    if (PHYSFS_isInit() == 0) {
        if (PHYSFS_init(argv0) == 0) {
            return false;
        }
        PHYSFS_permitSymbolicLinks(0);
    }
    ++g_physfs_refs;
    return true;
}

void physfs_release() noexcept {
    std::scoped_lock lock(physfs_global_mutex());
    if (g_physfs_refs > 0u) {
        --g_physfs_refs;
    }
    // Keep PhysFS initialized if other subsystems (e.g. foundation::host zip_mount) are still using it.
}

[[nodiscard]] bool validate_segments(StrView path, bool allow_empty) noexcept {
    if (path.empty()) return allow_empty;
    if (path.front() == '/' || path.back() == '/') return false;
    usize pos = 0;
    while (pos < path.size()) {
        const usize slash = path.find('/', pos);
        const StrView seg = slash == StrView::npos ? path.substr(pos) : path.substr(pos, slash - pos);
        if (seg.empty() || seg == "." || seg == "..") return false;
        for (const char ch : seg) {
            const auto u = static_cast<unsigned char>(ch);
            if (u < 0x20u || ch == '\\' || ch == ':') return false;
        }
        if (slash == StrView::npos) break;
        pos = slash + 1u;
    }
    return true;
}

class PhysfsMountAdapter final : public foundation::io::mount {
public:
    [[nodiscard]] std::expected<foundation::io::entry_info, foundation::io::vfs_error>
    stat(std::string_view path) const override {
        if (!UnionVfs::is_safe_dir_path(path)) {
            return std::unexpected(foundation::io::vfs_error::invalid_path);
        }
        const Str p(path);
        PHYSFS_Stat st{};
        {
            std::scoped_lock lock(physfs_global_mutex());
            if (PHYSFS_stat(p.c_str(), &st) == 0) {
                return std::unexpected(foundation::io::vfs_error::not_found);
            }
        }
        const bool is_dir = st.filetype == PHYSFS_FILETYPE_DIRECTORY;
        const u64 sz = st.filesize > 0 ? static_cast<u64>(st.filesize) : 0u;
        return foundation::io::entry_info{sz, is_dir};
    }

    [[nodiscard]] std::expected<std::unique_ptr<foundation::io::byte_source>, foundation::io::vfs_error>
    open(std::string_view path) const override {
        if (!UnionVfs::is_safe_path(path)) {
            return std::unexpected(foundation::io::vfs_error::invalid_path);
        }
        const Str p(path);
        std::vector<byte> data;
        {
            std::scoped_lock lock(physfs_global_mutex());
            PHYSFS_File* f = PHYSFS_openRead(p.c_str());
            if (f == nullptr) {
                return std::unexpected(foundation::io::vfs_error::not_found);
            }
            const PHYSFS_sint64 len = PHYSFS_fileLength(f);
            if (len < 0) {
                PHYSFS_close(f);
                return std::unexpected(foundation::io::vfs_error::io);
            }
            if (static_cast<u64>(len) > kMaxPhysfsReadBytes) {
                PHYSFS_close(f);
                return std::unexpected(foundation::io::vfs_error::too_large);
            }
            data.resize(static_cast<usize>(len));
            if (len > 0) {
                const PHYSFS_sint64 got = PHYSFS_readBytes(f, data.data(), static_cast<PHYSFS_uint64>(len));
                if (got != len) {
                    PHYSFS_close(f);
                    return std::unexpected(foundation::io::vfs_error::io);
                }
            }
            PHYSFS_close(f);
        }
        return std::make_unique<foundation::io::memory_source>(std::move(data));
    }

    [[nodiscard]] std::expected<std::vector<foundation::io::dir_entry>, foundation::io::vfs_error>
    list(std::string_view directory) const override {
        if (!UnionVfs::is_safe_dir_path(directory)) {
            return std::unexpected(foundation::io::vfs_error::invalid_path);
        }
        const Str dir(directory);
        std::vector<foundation::io::dir_entry> out;
        {
            std::scoped_lock lock(physfs_global_mutex());
            char** entries = PHYSFS_enumerateFiles(dir.c_str());
            if (entries == nullptr) {
                return std::unexpected(foundation::io::vfs_error::not_found);
            }
            for (char** it = entries; *it != nullptr; ++it) {
                const Str child = dir.empty() ? Str(*it) : (dir + "/" + *it);
                PHYSFS_Stat st{};
                const bool is_dir = PHYSFS_stat(child.c_str(), &st) != 0 && st.filetype == PHYSFS_FILETYPE_DIRECTORY;
                out.push_back(foundation::io::dir_entry{Str(*it), is_dir});
            }
            PHYSFS_freeList(entries);
        }
        std::ranges::sort(out, [](const auto& a, const auto& b) { return a.name < b.name; });
        return out;
    }
};

} // namespace

bool UnionVfs::is_safe_path(StrView virtual_path) noexcept {
    return validate_segments(virtual_path, false);
}

bool UnionVfs::is_safe_dir_path(StrView virtual_dir) noexcept {
    return validate_segments(virtual_dir, true);
}

UnionVfs::UnionVfs(cstr argv0) {
    initialized_ = physfs_acquire(argv0);
}

UnionVfs::~UnionVfs() {
    if (!initialized_) return;
    {
        std::scoped_lock lock(physfs_global_mutex());
        for (auto it = mounted_paths_.rbegin(); it != mounted_paths_.rend(); ++it) {
            (void)PHYSFS_unmount(it->c_str());
        }
        mounted_paths_.clear();
        if (owns_write_dir_) {
            (void)PHYSFS_setWriteDir(nullptr);
            owns_write_dir_ = false;
        }
    }
    physfs_release();
    initialized_ = false;
}

Expected<void, VfsError> UnionVfs::mount(StrView host_path, StrView mount_point, bool prepend) {
    if (!initialized_) return std::unexpected(VfsError::NotInitialized);
    if (host_path.empty()) return std::unexpected(VfsError::InvalidPath);
    if (!mount_point.empty() && !is_safe_dir_path(mount_point)) {
        return std::unexpected(VfsError::InvalidPath);
    }

    const Str hp(host_path);
    const Str mp(mount_point);
    std::scoped_lock lock(physfs_global_mutex());
    if (PHYSFS_mount(hp.c_str(), mp.empty() ? nullptr : mp.c_str(), prepend ? 0 : 1) == 0) {
        return std::unexpected(VfsError::MountFailed);
    }
    mounted_paths_.push_back(hp);
    return {};
}

bool UnionVfs::unmount(StrView host_path) {
    if (!initialized_ || host_path.empty()) return false;
    const Str hp(host_path);
    std::scoped_lock lock(physfs_global_mutex());
    if (PHYSFS_unmount(hp.c_str()) == 0) return false;
    std::erase(mounted_paths_, hp);
    return true;
}

Expected<void, VfsError> UnionVfs::set_write_dir(StrView host_dir) {
    if (!initialized_) return std::unexpected(VfsError::NotInitialized);
    if (host_dir.empty()) return std::unexpected(VfsError::InvalidPath);
    const Str hd(host_dir);
    std::scoped_lock lock(physfs_global_mutex());
    if (PHYSFS_setWriteDir(hd.c_str()) == 0) {
        return std::unexpected(VfsError::IoError);
    }
    owns_write_dir_ = true;
    return {};
}

Expected<void, VfsError> UnionVfs::write_file(StrView virtual_path, ByteSpan data) {
    if (!initialized_) return std::unexpected(VfsError::NotInitialized);
    if (!is_safe_path(virtual_path)) return std::unexpected(VfsError::InvalidPath);

    const Str vp(virtual_path);
    std::scoped_lock lock(physfs_global_mutex());
    if (PHYSFS_getWriteDir() == nullptr) return std::unexpected(VfsError::NoWriteDir);
    PHYSFS_File* f = PHYSFS_openWrite(vp.c_str());
    if (f == nullptr) {
        return std::unexpected(VfsError::IoError);
    }
    if (!data.empty()) {
        const PHYSFS_sint64 written = PHYSFS_writeBytes(f, data.data(), static_cast<PHYSFS_uint64>(data.size()));
        if (written < 0 || static_cast<usize>(written) != data.size()) {
            PHYSFS_close(f);
            return std::unexpected(VfsError::IoError);
        }
    }
    if (PHYSFS_close(f) == 0) {
        return std::unexpected(VfsError::IoError);
    }
    return {};
}

Expected<void, VfsError> UnionVfs::mkdir(StrView virtual_path) {
    if (!initialized_) return std::unexpected(VfsError::NotInitialized);
    if (!is_safe_path(virtual_path)) return std::unexpected(VfsError::InvalidPath);
    const Str vp(virtual_path);
    std::scoped_lock lock(physfs_global_mutex());
    if (PHYSFS_getWriteDir() == nullptr) return std::unexpected(VfsError::NoWriteDir);
    if (PHYSFS_mkdir(vp.c_str()) == 0) {
        return std::unexpected(VfsError::IoError);
    }
    return {};
}

Expected<void, VfsError> UnionVfs::remove_file(StrView virtual_path) {
    if (!initialized_) return std::unexpected(VfsError::NotInitialized);
    if (!is_safe_path(virtual_path)) return std::unexpected(VfsError::InvalidPath);
    const Str vp(virtual_path);
    std::scoped_lock lock(physfs_global_mutex());
    if (PHYSFS_getWriteDir() == nullptr) return std::unexpected(VfsError::NoWriteDir);
    if (PHYSFS_delete(vp.c_str()) == 0) {
        return std::unexpected(VfsError::IoError);
    }
    return {};
}

bool UnionVfs::exists(StrView virtual_path) const {
    if (!initialized_ || !is_safe_path(virtual_path)) return false;
    const Str vp(virtual_path);
    std::scoped_lock lock(physfs_global_mutex());
    return PHYSFS_exists(vp.c_str()) != 0;
}

Expected<std::vector<byte>, VfsError> UnionVfs::read_file(StrView virtual_path) const {
    if (!initialized_) return std::unexpected(VfsError::NotInitialized);
    if (!is_safe_path(virtual_path)) return std::unexpected(VfsError::InvalidPath);

    const Str vp(virtual_path);
    std::scoped_lock lock(physfs_global_mutex());
    PHYSFS_File* f = PHYSFS_openRead(vp.c_str());
    if (f == nullptr) {
        return std::unexpected(VfsError::NotFound);
    }
    const PHYSFS_sint64 len = PHYSFS_fileLength(f);
    if (len < 0 || static_cast<u64>(len) > kMaxPhysfsReadBytes) {
        PHYSFS_close(f);
        return std::unexpected(VfsError::IoError);
    }
    std::vector<byte> out(static_cast<usize>(len));
    if (len > 0) {
        const PHYSFS_sint64 got = PHYSFS_readBytes(f, out.data(), static_cast<PHYSFS_uint64>(len));
        if (got != len) {
            PHYSFS_close(f);
            return std::unexpected(VfsError::IoError);
        }
    }
    PHYSFS_close(f);
    return out;
}

Expected<std::vector<Str>, VfsError> UnionVfs::list_dir(StrView virtual_dir) const {
    if (!initialized_) return std::unexpected(VfsError::NotInitialized);
    if (!is_safe_dir_path(virtual_dir)) return std::unexpected(VfsError::InvalidPath);

    const Str vd(virtual_dir);
    std::vector<Str> out;
    {
        std::scoped_lock lock(physfs_global_mutex());
        char** entries = PHYSFS_enumerateFiles(vd.c_str());
        if (entries == nullptr) {
            return std::unexpected(VfsError::NotFound);
        }
        for (char** it = entries; *it != nullptr; ++it) {
            out.emplace_back(*it);
        }
        PHYSFS_freeList(entries);
    }
    std::ranges::sort(out);
    return out;
}

Opt<Str> UnionVfs::real_dir(StrView virtual_path) const {
    if (!initialized_ || !is_safe_path(virtual_path)) return std::nullopt;
    const Str vp(virtual_path);
    std::scoped_lock lock(physfs_global_mutex());
    const char* rd = PHYSFS_getRealDir(vp.c_str());
    if (rd == nullptr) return std::nullopt;
    return Str(rd);
}

std::shared_ptr<const foundation::io::mount> UnionVfs::as_mount() const {
    return std::make_shared<const PhysfsMountAdapter>();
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

namespace {

class PollingFileWatcher final : public IFileWatcher {
public:
    explicit PollingFileWatcher(u64 debounce_ms) noexcept : debounce_ns_(debounce_ms * 1'000'000ull) {}

    bool watch_directory(StrView directory) override {
        namespace fs = std::filesystem;
        std::error_code ec;
        fs::path root{directory};
        if (directory.empty() || !fs::exists(root, ec) || !fs::is_directory(root, ec)) {
            return false;
        }
        root_ = std::move(root);
        snapshots_.clear();
        active_ = true;
        scan_snapshot(snapshots_);
        last_poll_ns_ = now_ns();
        return true;
    }

    std::vector<FileChangeEvent> poll_changes() override {
        std::vector<FileChangeEvent> events;
        if (!active_ || root_.empty()) return events;

        const u64 now = now_ns();
        if (debounce_ns_ > 0u && now >= last_poll_ns_ && (now - last_poll_ns_) < debounce_ns_) {
            return events;
        }
        last_poll_ns_ = now;

        ankerl::unordered_dense::map<Str, FileStamp> current;
        scan_snapshot(current);

        for (const auto& [path, stamp] : current) {
            const auto it = snapshots_.find(path);
            if (it == snapshots_.end() || it->second.mtime_ns != stamp.mtime_ns || it->second.size != stamp.size) {
                events.push_back(FileChangeEvent{path, now, classify_watched_path(path), false});
            }
        }
        for (const auto& [path, _] : snapshots_) {
            if (!current.contains(path)) {
                events.push_back(FileChangeEvent{path, now, classify_watched_path(path), true});
            }
        }

        snapshots_ = std::move(current);
        std::ranges::sort(events, {}, &FileChangeEvent::path);
        return events;
    }

    void stop() override {
        active_ = false;
        root_.clear();
        snapshots_.clear();
    }

private:
    struct FileStamp {
        i64 mtime_ns = 0;
        u64 size = 0;
    };

    [[nodiscard]] static u64 now_ns() noexcept {
        return static_cast<u64>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
                .count());
    }

    void scan_snapshot(ankerl::unordered_dense::map<Str, FileStamp>& out) const {
        namespace fs = std::filesystem;
        std::error_code ec;
        if (!fs::exists(root_, ec)) return;
        for (fs::recursive_directory_iterator it(root_, fs::directory_options::skip_permission_denied, ec), end;
             !ec && it != end; it.increment(ec)) {
            if (!it->is_regular_file(ec)) continue;
            const auto rel = fs::relative(it->path(), root_, ec);
            if (ec) continue;
            const auto ftime = it->last_write_time(ec);
            if (ec) continue;
            const auto fsize = it->file_size(ec);
            if (ec) continue;
            const i64 ns = std::chrono::duration_cast<std::chrono::nanoseconds>(ftime.time_since_epoch()).count();
            out.insert_or_assign(rel.generic_string(), FileStamp{ns, static_cast<u64>(fsize)});
        }
    }

    u64 debounce_ns_ = 0u;
    u64 last_poll_ns_ = 0u;
    bool active_ = false;
    std::filesystem::path root_;
    ankerl::unordered_dense::map<Str, FileStamp> snapshots_;
};

} // namespace

std::unique_ptr<IFileWatcher> make_polling_file_watcher(u64 debounce_ms) {
    return std::make_unique<PollingFileWatcher>(debounce_ms);
}

} // namespace engine::vfs
