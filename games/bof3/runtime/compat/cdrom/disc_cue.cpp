#include <engine/core/vfs/source.hpp>

#include "compat/cdrom/disc.h"
#include "compat/cdrom/disc_catalog.h"
#include "compat/compat_platform.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#if defined(_WIN32)
  #include <fcntl.h>
  #include <io.h>
  #include <sys/stat.h>
#else
  #include <fcntl.h>
  #include <sys/stat.h>
  #include <unistd.h>
#endif

namespace psx {
namespace {

constexpr u32 kVolumeDescriptorLba = 16u;
constexpr u32 kModeOffset = 15u;
constexpr u8 kCueMode2 = 2u;
constexpr std::array<u8, 7> kPrimaryDescriptor = {1u, 'C', 'D', '0', '0', '1', 1u};
constexpr u32 kRootRecordOffset = 156u;

constexpr u32 kRecordLba = 2u;
constexpr u32 kRecordSize = 10u;
constexpr u32 kRecordNameLength = 32u;
constexpr u32 kRecordName = 33u;
constexpr StrView kFilePrefix = "FILE ";
constexpr usize kMaxFindCacheEntries = 4096u;
constexpr usize kPathScratchBytes = 512u;

using RawSector = std::array<u8, kRawSectorSize>;

std::optional<DiscFile> RecordExtent(const u8* record, u32 total_sectors) noexcept {
    const DiscFile file{.lba = compat::ReadLe32(record + kRecordLba), .size = compat::ReadLe32(record + kRecordSize)};
    if (file.lba >= total_sectors || file.size > u64{total_sectors - file.lba} * kSectorSize) {
        return std::nullopt;
    }
    return file;
}

bool ValidRecord(const u8* record, u32 remaining) noexcept {
    const auto length = record[0];
    return length <= remaining && length > kRecordName && record[kRecordNameLength] <= length - kRecordName;
}

StrView RecordNameInto(const u8* record, core::memory::Arena& arena) noexcept {
    const auto* name = reinterpret_cast<const char*>(record + kRecordName);
    return NormalizeDiscPathInto({name, record[kRecordNameLength]}, arena);
}

Str JoinPath(StrView dir, StrView leaf) {
    if (dir.empty()) return Str(leaf);
    Str out(dir);
    if (out.back() != '/' && out.back() != '\\') out.push_back('/');
    out.append(leaf);
    return out;
}

Str ParentPath(StrView path) {
    while (path.size() > 1u && (path.back() == '/' || path.back() == '\\')) path.remove_suffix(1u);
    const usize slash = path.find_last_of("/\\");
    if (slash == StrView::npos) return {};
    return slash == 0u ? Str("/") : Str(path.substr(0u, slash));
}

struct OwnedByteReader {
    DiscByteReader reader{};

    OwnedByteReader() = default;
    explicit OwnedByteReader(DiscByteReader r) noexcept : reader(r) {}

    OwnedByteReader(const OwnedByteReader&) = delete;
    OwnedByteReader& operator=(const OwnedByteReader&) = delete;

    OwnedByteReader(OwnedByteReader&& other) noexcept : reader(other.reader) { other.reader = {}; }

    OwnedByteReader& operator=(OwnedByteReader&& other) noexcept {
        if (this != &other) {
            Reset();
            reader = other.reader;
            other.reader = {};
        }
        return *this;
    }

    ~OwnedByteReader() { Reset(); }

    void Reset() noexcept {
        if (reader.destroy != nullptr) reader.destroy(reader.user_data);
        reader = {};
    }

    [[nodiscard]] bool Valid() const noexcept { return reader.read_range != nullptr && reader.total_size != nullptr; }

    [[nodiscard]] usize ReadRange(u64 offset, u8* dst, usize size) const {
        return reader.read_range(reader.user_data, offset, dst, size);
    }

    [[nodiscard]] u64 TotalSize() const { return reader.total_size(reader.user_data); }

    [[nodiscard]] Str Describe() const {
        return reader.describe != nullptr ? reader.describe(reader.user_data) : Str("byte-reader disc");
    }
};

struct LocalFileReaderState {
    int fd = -1;
    u64 size = 0u;
    Str path;
    Str cue;
};

usize LocalReadRange(void* user_data, u64 offset, u8* dst, usize size) {
    auto* st = static_cast<LocalFileReaderState*>(user_data);
    if (st == nullptr || st->fd < 0 || dst == nullptr || size == 0u || offset >= st->size) return 0u;
    const usize to_read = static_cast<usize>(std::min<u64>(size, st->size - offset));
    usize done = 0u;
    while (done < to_read) {
#if defined(_WIN32)
        if (::_lseeki64(st->fd, static_cast<i64>(offset + done), SEEK_SET) < 0) break;
        const int n = ::_read(st->fd, dst + done, static_cast<unsigned>(to_read - done));
#else
        const isize n = ::pread(st->fd, dst + done, to_read - done, static_cast<off_t>(offset + done));
#endif
        if (n <= 0) break;
        done += static_cast<usize>(n);
    }
    return done;
}

u64 LocalTotalSize(void* user_data) {
    const auto* st = static_cast<const LocalFileReaderState*>(user_data);
    return st != nullptr ? st->size : 0u;
}

StrView LocalCueText(void* user_data) {
    const auto* st = static_cast<const LocalFileReaderState*>(user_data);
    return st != nullptr ? StrView(st->cue) : StrView{};
}

Str LocalDescribe(void* user_data) {
    const auto* st = static_cast<const LocalFileReaderState*>(user_data);
    return st != nullptr ? ("disc image " + st->path) : Str("disc image");
}

void LocalDestroy(void* user_data) {
    auto* st = static_cast<LocalFileReaderState*>(user_data);
    if (st == nullptr) return;
    if (st->fd >= 0) {
#if defined(_WIN32)
        ::_close(st->fd);
#else
        ::close(st->fd);
#endif
    }
    delete st;
}

std::optional<DiscByteReader> OpenLocalFileReader(StrView bin_path, StrView image_label) {
    const Str owned(bin_path);
#if defined(_WIN32)
    const int fd = ::_open(owned.c_str(), _O_RDONLY | _O_BINARY);
    if (fd < 0) return std::nullopt;
    struct _stat64 st{};
    if (::_fstat64(fd, &st) != 0 || st.st_size <= 0) {
        ::_close(fd);
        return std::nullopt;
    }
    const u64 file_bytes = static_cast<u64>(st.st_size);
#else
    const int fd = ::open(owned.c_str(), O_RDONLY);
    if (fd < 0) return std::nullopt;
    struct stat st{};
    if (::fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0) {
        ::close(fd);
        return std::nullopt;
    }
    const u64 file_bytes = static_cast<u64>(st.st_size);
#endif
    auto* state = new LocalFileReaderState{
        .fd = fd,
        .size = file_bytes,
        .path = Str(image_label),
        .cue = {},
    };
    return DiscByteReader{
        .user_data = state,
        .read_range = &LocalReadRange,
        .total_size = &LocalTotalSize,
        .cue_text = &LocalCueText,
        .describe = &LocalDescribe,
        .destroy = &LocalDestroy,
    };
}

std::optional<Str> ReadSmallTextFile(StrView path, usize max_bytes) {
    const Str owned(path);
#if defined(_WIN32)
    const int fd = ::_open(owned.c_str(), _O_RDONLY | _O_BINARY);
    if (fd < 0) return std::nullopt;
    struct _stat64 st{};
    if (::_fstat64(fd, &st) != 0 || st.st_size < 0 || static_cast<u64>(st.st_size) > max_bytes) {
        ::_close(fd);
        return std::nullopt;
    }
    const usize size = static_cast<usize>(st.st_size);
#else
    const int fd = ::open(owned.c_str(), O_RDONLY);
    if (fd < 0) return std::nullopt;
    struct stat st{};
    if (::fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0 || static_cast<u64>(st.st_size) > max_bytes) {
        ::close(fd);
        return std::nullopt;
    }
    const usize size = static_cast<usize>(st.st_size);
#endif
    Str out(size, '\0');
    usize done = 0u;
    while (done < size) {
#if defined(_WIN32)
        const int n = ::_read(fd, out.data() + done, static_cast<unsigned>(size - done));
#else
        const isize n = ::read(fd, out.data() + done, size - done);
#endif
        if (n <= 0) break;
        done += static_cast<usize>(n);
    }
#if defined(_WIN32)
    ::_close(fd);
#else
    ::close(fd);
#endif
    out.resize(done);
    return out;
}

std::optional<Str> ParseCueFirstTrackFilename(StrView cue_text) {
    if (cue_text.find('\0') != StrView::npos) return std::nullopt;
    for (const StrView line : compat::SplitTrimmed(cue_text, '\n')) {
        if (!compat::StartsWithIgnoreCaseAscii(line, kFilePrefix)) continue;
        const usize open = line.find('"');
        const usize close = open == StrView::npos ? StrView::npos : line.find('"', open + 1u);
        if (close == StrView::npos) return std::nullopt;
        return Str(line.substr(open + 1u, close - open - 1u));
    }
    return std::nullopt;
}

std::optional<Str> FirstTrackFile(StrView cue_path) {
    constexpr usize kMaxCueBytes = usize{64u} * 1024u;
    const auto text = ReadSmallTextFile(cue_path, kMaxCueBytes);
    if (!text) return std::nullopt;
    const auto leaf = ParseCueFirstTrackFilename(*text);
    if (!leaf) return std::nullopt;
    const Str parent = ParentPath(cue_path);
    return parent.empty() ? *leaf : JoinPath(parent, *leaf);
}

class CueDiscImage final : public IDiscSource {
public:
    CueDiscImage(Str image_label, OwnedByteReader reader, u32 total_sectors, u32 stride, DiscCatalog catalog)
        : m_image(std::move(image_label)), m_reader(std::move(reader)), m_total_sectors(total_sectors),
          m_stride(stride) {
        if (stride == kSectorSize) {
            for (const auto& file : catalog.files) {
                if (file.raw_xa) m_unavailable.push_back({file.lba, file.size / kXaSectorSize});
            }
        }
    }

    explicit CueDiscImage(std::unique_ptr<IDiscSource> source)
        : m_image(source->Cue()), m_total_sectors(source->TotalSectors()), m_source(std::move(source)) {}

    bool Initialize() {
        RawSector scratch{};
        const auto raw = SectorView(kVolumeDescriptorLba, scratch);
        if (raw.size() != kRawSectorSize || raw[kModeOffset] != kCueMode2 ||
            !std::ranges::equal(raw.first(kSectorSync.size()), kSectorSync) ||
            std::memcmp(raw.data() + kSectorDataOffset, kPrimaryDescriptor.data(), kPrimaryDescriptor.size()) != 0) {
            return false;
        }
        constexpr usize kSubheaderCopyBytes = 4u;
        const auto payload = raw.subspan(kRawSectorSize - kXaSectorSize);
        if (m_stride == kXaSectorSize &&
            !std::ranges::equal(payload.first(kSubheaderCopyBytes),
                                payload.subspan(kSubheaderCopyBytes, kSubheaderCopyBytes))) {
            return false;
        }
        const auto* root = raw.data() + kSectorDataOffset + kRootRecordOffset;
        m_root_dir = RecordExtent(root, m_total_sectors);
        return ValidRecord(root, kSectorSize - kRootRecordOffset) && m_root_dir && m_root_dir->size != 0u;
    }

    std::optional<DiscFile> Find(StrView path) override {
        compat::StackArena<kPathScratchBytes> path_arena;
        Str fallback;
        StrView key = NormalizeDiscPathInto(path, path_arena.Get());
        if (key.empty() && !path.empty()) {
            fallback = NormalizeDiscPath(path);
            key = fallback;
        }
        if (m_find_cache.size() >= kMaxFindCacheEntries) m_find_cache.clear();
        if (const auto cached = m_find_cache.find(key); cached != m_find_cache.end()) {
            return cached->second;
        }
        if (!m_root_dir || key.empty()) return std::nullopt;

        DiscFile dir = *m_root_dir;
        std::optional<DiscFile> found;
        usize pos = 0u;
        while (pos < key.size()) {
            const usize slash = key.find('/', pos);
            const StrView component = (slash == StrView::npos) ? key.substr(pos) : key.substr(pos, slash - pos);
            if (!component.empty()) {
                const auto entry = FindInDirectory(dir, component);
                if (!entry) {
                    found = std::nullopt;
                    break;
                }
                dir = *entry;
                found = entry;
            }
            if (slash == StrView::npos) break;
            pos = slash + 1u;
        }
        m_find_cache.emplace(Str(key), found);
        return found;
    }

    std::span<const u8> SectorView(u32 lba, std::span<u8, kRawSectorSize> scratch) override {
        if (lba >= m_total_sectors) return {};
        if (m_source) return m_source->SectorView(lba, scratch);
        if (Unavailable(lba)) return {};
        if (!m_reader.Valid()) return {};

        const u64 offset = static_cast<u64>(lba) * m_stride;
        if (m_stride == kRawSectorSize) {
            if (m_reader.ReadRange(offset, scratch.data(), kRawSectorSize) != kRawSectorSize) return {};
            return scratch;
        }
        std::array<u8, kXaSectorSize> payload{};
        if (m_reader.ReadRange(offset, payload.data(), m_stride) != m_stride) return {};
        ComposeSector(lba, std::span(payload).first(m_stride), scratch.data());
        return scratch;
    }

    bool ReadSector(u32 lba, u8* raw) override {
        if (raw == nullptr) return false;
        const std::span<u8, kRawSectorSize> out(raw, kRawSectorSize);
        const std::span<const u8> view = SectorView(lba, out);
        if (view.size() != kRawSectorSize) return false;
        if (view.data() != raw) compat::MemoryCopy(raw, view.data(), kRawSectorSize);
        return true;
    }

    [[nodiscard]] Str Cue() const override { return m_image; }
    [[nodiscard]] u32 TotalSectors() const override { return m_total_sectors; }

    [[nodiscard]] Str Describe() const override {
        if (m_source) return m_source->Describe();
        if (m_reader.Valid()) return m_reader.Describe();
        return "disc image " + m_image;
    }

private:
    std::optional<DiscFile> FindInDirectory(const DiscFile& directory, StrView name) {
        RawSector scratch{};
        compat::StackArena<kPathScratchBytes> entry_arena;
        auto remaining = directory.size;
        for (auto lba = directory.lba; remaining != 0u; ++lba) {
            const auto raw = SectorView(lba, scratch);
            if (raw.empty()) return std::nullopt;
            const auto bytes = std::min(remaining, kSectorSize);
            remaining -= bytes;
            const u8* records = raw.data() + kSectorDataOffset;
            for (u32 pos = 0u; pos < bytes && records[pos] != 0u; pos += records[pos]) {
                if (!ValidRecord(records + pos, bytes - pos)) return std::nullopt;
                const core::memory::ArenaTemp scope(entry_arena.Get());
                if (RecordNameInto(records + pos, entry_arena.Get()) == name) {
                    return RecordExtent(records + pos, m_total_sectors);
                }
            }
        }
        return std::nullopt;
    }

    struct Extent {
        u32 start;
        u32 sectors;
    };

    [[nodiscard]] bool Unavailable(u32 lba) const {
        const auto next = std::ranges::upper_bound(m_unavailable, lba, {}, &Extent::start);
        if (next == m_unavailable.begin()) return false;
        const auto& extent = *std::prev(next);
        return lba - extent.start < extent.sectors;
    }

    Str m_image;
    OwnedByteReader m_reader;
    u32 m_total_sectors = 0u;
    u32 m_stride = kRawSectorSize;
    std::vector<Extent> m_unavailable;
    std::unique_ptr<IDiscSource> m_source;
    std::optional<DiscFile> m_root_dir;
    compat::StringMap<std::optional<DiscFile>> m_find_cache;
};

struct ByteSourceReaderState {
    std::shared_ptr<const io::ByteSource> source;
    Str cue;
    Str desc;
};

usize ByteSourceReadRange(void* user_data, u64 offset, u8* dst, usize size) {
    const auto* st = static_cast<const ByteSourceReaderState*>(user_data);
    if (st == nullptr || !st->source || dst == nullptr || size == 0u) return 0u;
    const auto res = st->source->ReadAt(offset, MutByteSpan{reinterpret_cast<byte*>(dst), size});
    return res ? *res : 0u;
}

u64 ByteSourceTotalSize(void* user_data) {
    const auto* st = static_cast<const ByteSourceReaderState*>(user_data);
    return (st != nullptr && st->source) ? st->source->size() : 0u;
}

StrView ByteSourceCueText(void* user_data) {
    const auto* st = static_cast<const ByteSourceReaderState*>(user_data);
    return st != nullptr ? StrView(st->cue) : StrView{};
}

Str ByteSourceDescribe(void* user_data) {
    const auto* st = static_cast<const ByteSourceReaderState*>(user_data);
    if (st != nullptr && !st->desc.empty()) return st->desc;
    return "vfs byte-source disc";
}

void ByteSourceDestroy(void* user_data) {
    delete static_cast<ByteSourceReaderState*>(user_data);
}

std::unique_ptr<IDiscSource> TryOpenReaderWithStride(Str image_label, OwnedByteReader& reader, u32 stride,
                                                     DiscCatalog catalog) {
    const u64 bytes = reader.TotalSize();
    const u64 sectors = bytes / stride;
    if (bytes == 0u || bytes % stride != 0u || sectors <= kVolumeDescriptorLba ||
        sectors > std::numeric_limits<u32>::max()) {
        return nullptr;
    }

    // Probe sector 16 without moving ownership out of reader on mismatch.
    RawSector raw{};
    const u64 offset = static_cast<u64>(kVolumeDescriptorLba) * stride;
    if (stride == kRawSectorSize) {
        if (reader.ReadRange(offset, raw.data(), kRawSectorSize) != kRawSectorSize) return nullptr;
    } else {
        std::array<u8, kXaSectorSize> payload{};
        if (reader.ReadRange(offset, payload.data(), stride) != stride) return nullptr;
        ComposeSector(kVolumeDescriptorLba, std::span(payload).first(stride), raw.data());
    }
    if (raw[kModeOffset] != kCueMode2 || !std::ranges::equal(std::span(raw).first(kSectorSync.size()), kSectorSync) ||
        std::memcmp(raw.data() + kSectorDataOffset, kPrimaryDescriptor.data(), kPrimaryDescriptor.size()) != 0) {
        return nullptr;
    }

    auto disc = std::make_unique<CueDiscImage>(std::move(image_label), std::move(reader), static_cast<u32>(sectors),
                                               stride, catalog);
    if (!disc->Initialize()) return nullptr;
    if (stride == kSectorSize) {
        compat::LogWarn("disc",
                        "2048-byte ISO has no XA headers or CD audio. Streamed audio and movies are unavailable.");
    }
    return disc;
}

std::unique_ptr<IDiscSource> OpenLocalTrack(StrView image_label, StrView bin_path, u32 stride, DiscCatalog catalog) {
    auto local = OpenLocalFileReader(bin_path, image_label);
    if (!local) return nullptr;
    OwnedByteReader owned(*local);
    return TryOpenReaderWithStride(Str(image_label), owned, stride, catalog);
}

} // namespace

std::unique_ptr<IDiscSource> OpenByteReaderDisc(DiscByteReader reader, DiscCatalog catalog) {
    OwnedByteReader owned(reader);
    if (!owned.Valid()) return nullptr;
    const Str label = owned.Describe();
    for (const u32 stride : {kRawSectorSize, kXaSectorSize, kSectorSize}) {
        if (auto disc = TryOpenReaderWithStride(label, owned, stride, catalog)) return disc;
    }
    return nullptr;
}

std::unique_ptr<IDiscSource> OpenByteSourceDisc(std::shared_ptr<const io::ByteSource> source, StrView cue_text,
                                                Str description, DiscCatalog catalog) {
    if (!source) return nullptr;
    auto* state = new ByteSourceReaderState{
        .source = std::move(source),
        .cue = Str(cue_text),
        .desc = std::move(description),
    };
    const DiscByteReader reader{
        .user_data = state,
        .read_range = &ByteSourceReadRange,
        .total_size = &ByteSourceTotalSize,
        .cue_text = &ByteSourceCueText,
        .describe = &ByteSourceDescribe,
        .destroy = &ByteSourceDestroy,
    };
    return OpenByteReaderDisc(reader, catalog);
}

std::unique_ptr<IDiscSource> OpenSectorImage(std::unique_ptr<IDiscSource> source) {
    if (!source) return nullptr;
    auto disc = std::make_unique<CueDiscImage>(std::move(source));
    return disc->Initialize() ? std::move(disc) : nullptr;
}

std::unique_ptr<IDiscSource> OpenDiscImage(StrView path, DiscCatalog catalog) {
    const auto bin = FirstTrackFile(path);
    const StrView target = bin ? StrView(*bin) : path;
    for (const u32 stride : {kRawSectorSize, kXaSectorSize, kSectorSize}) {
        if (auto disc = OpenLocalTrack(path, target, stride, catalog)) return disc;
    }
    return nullptr;
}

std::unique_ptr<IDiscSource> OpenCueImage(StrView cue) {
    const auto bin = FirstTrackFile(cue);
    return bin ? OpenLocalTrack(cue, *bin, kRawSectorSize, {}) : nullptr;
}

std::unique_ptr<IDiscSource> OpenBinImage(StrView bin) {
    return OpenLocalTrack(bin, bin, kRawSectorSize, {});
}

} // namespace psx
