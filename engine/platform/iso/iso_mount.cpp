#include <engine/core/strings.hpp>
#include <engine/core/utf8.hpp>
#include <engine/core/vfs/name_table.hpp>
#include <engine/platform/fs/files.hpp>
#include <engine/platform/iso/mount.hpp>

#include "iso_internal.hpp"

#include <algorithm>
#include <cstring>
#include <memory>
#include <mutex>
#include <utility>

namespace platform {

namespace fs = std::filesystem;

namespace {

using core::byte;
using core::MutByteSpan;
using core::PathToUtf8;
using core::u32;
using core::u64;
using core::usize;
using io::ByteSource;
using io::DirEntry;
using io::EntryInfo;
using io::Mount;
using io::NameTable;
using io::ReadError;
using io::ReadExact;
using io::VfsError;

constexpr usize kMaxBulkReadBytes = 2u * core::kBytesPerMiB;

[[nodiscard]] core::Expected<usize, ReadError> ReadIsoSectorRange(const ByteSource& backing, IsoSectorLayout layout,
                                                                  u64 lba, u64 size, usize sector_bytes,
                                                                  bool use_subheader, u64 offset, MutByteSpan out) {
    if (offset > size) return std::unexpected(ReadError::OutOfRange);
    const auto count = static_cast<usize>(std::min<u64>(size - offset, out.size()));
    MutByteSpan dst = out.first(count);
    if (dst.empty()) return 0u;

    const auto inner = static_cast<usize>(offset % sector_bytes);
    const u64 sector_lba = lba + offset / sector_bytes;
    const u64 first_pos =
        (use_subheader ? layout.SubheaderOffset(sector_lba) : layout.SectorOffset(sector_lba)) + inner;
    if (layout.stride == static_cast<u32>(sector_bytes) || dst.size() <= sector_bytes - inner) {
        if (!ReadExact(backing, first_pos, dst).has_value()) return std::unexpected(ReadError::SourceFailed);
        return count;
    }
    if (!CopyStridedBulk(backing, layout, lba, sector_bytes, use_subheader, offset, dst)) {
        return std::unexpected(ReadError::SourceFailed);
    }
    return count;
}

class IsoForm1Source final : public ByteSource {
public:
    IsoForm1Source(std::shared_ptr<const ByteSource> backing, u64 lba, u64 size, IsoSectorLayout layout)
        : m_backing(std::move(backing)), m_lba(lba), m_size(size), m_layout(layout) {}

    [[nodiscard]] u64 size() const noexcept override { return m_size; }

    [[nodiscard]] core::Expected<usize, ReadError> ReadAt(u64 offset, MutByteSpan out) const override {
        return ReadIsoSectorRange(*m_backing, m_layout, m_lba, m_size, kIsoSectorBytes, false, offset, out);
    }

private:
    std::shared_ptr<const ByteSource> m_backing;
    u64 m_lba = 0u;
    u64 m_size = 0u;
    IsoSectorLayout m_layout{};
};

class IsoMode2StreamSource final : public ByteSource {
public:
    IsoMode2StreamSource(std::shared_ptr<const ByteSource> backing, u64 lba, u64 sector_count, IsoSectorLayout layout)
        : m_backing(std::move(backing)), m_lba(lba), m_size(sector_count * kMode2SectorBytes), m_layout(layout) {}

    [[nodiscard]] u64 size() const noexcept override { return m_size; }

    [[nodiscard]] core::Expected<usize, ReadError> ReadAt(u64 offset, MutByteSpan out) const override {
        return ReadIsoSectorRange(*m_backing, m_layout, m_lba, m_size, kMode2SectorBytes, true, offset, out);
    }

private:
    std::shared_ptr<const ByteSource> m_backing;
    u64 m_lba = 0u;
    u64 m_size = 0u;
    IsoSectorLayout m_layout{};
};

class IsoMount final : public Mount {
public:
    IsoMount(std::shared_ptr<const ByteSource> backing, IsoSectorLayout layout, NameTable names,
             std::vector<detail::IsoEntry> entries)
        : m_backing(std::move(backing)), m_layout(layout), m_names(std::move(names)), m_entries(std::move(entries)),
          m_mode2_states(m_entries.size(), detail::Mode2StreamState::Form1) {
        for (usize i = 0u; i < m_entries.size(); ++i) m_mode2_states[i] = m_entries[i].mode2_state;
    }

    [[nodiscard]] core::Expected<EntryInfo, VfsError> Stat(core::StrView path) const override {
        if (const auto index = m_names.find(path)) {
            const detail::IsoEntry& entry = m_entries[*index];
            if (IsMode2StreamEntry(*index)) {
                const u64 sectors = (u64{entry.logical_size} + kIsoSectorBytes - 1u) / kIsoSectorBytes;
                return EntryInfo{sectors * kMode2SectorBytes, false};
            }
            return EntryInfo{entry.logical_size, false};
        }
        if (m_names.IsDirectory(path)) return EntryInfo{0u, true};
        return std::unexpected(VfsError::NotFound);
    }

    [[nodiscard]] core::Expected<std::unique_ptr<ByteSource>, VfsError> Open(core::StrView path) const override {
        const auto index = m_names.find(path);
        if (!index) return std::unexpected(VfsError::NotFound);
        const detail::IsoEntry& entry = m_entries[*index];
        if (IsMode2StreamEntry(*index)) {
            const u64 sectors = (u64{entry.logical_size} + kIsoSectorBytes - 1u) / kIsoSectorBytes;
            return std::make_unique<IsoMode2StreamSource>(m_backing, entry.lba, sectors, m_layout);
        }
        return std::make_unique<IsoForm1Source>(m_backing, entry.lba, entry.logical_size, m_layout);
    }

    [[nodiscard]] core::Expected<std::vector<DirEntry>, VfsError> List(core::StrView directory) const override {
        return m_names.List(directory);
    }

private:
    [[nodiscard]] bool IsMode2StreamEntry(usize index) const noexcept {
        {
            std::scoped_lock lock{m_mode2_mutex};
            const detail::Mode2StreamState state = m_mode2_states[index];
            if (state == detail::Mode2StreamState::Stream) return true;
            if (state == detail::Mode2StreamState::Form1) return false;
        }
        const bool is_stream = detail::HasMode2StreamSubheader(*m_backing, m_layout, m_entries[index].lba);
        std::scoped_lock lock{m_mode2_mutex};
        m_mode2_states[index] = is_stream ? detail::Mode2StreamState::Stream : detail::Mode2StreamState::Form1;
        return is_stream;
    }

    std::shared_ptr<const ByteSource> m_backing;
    IsoSectorLayout m_layout{};
    NameTable m_names;
    std::vector<detail::IsoEntry> m_entries;
    mutable std::mutex m_mode2_mutex{};
    mutable std::vector<detail::Mode2StreamState> m_mode2_states{};
};

} // namespace

bool CopyStridedBulk(const ByteSource& backing, IsoSectorLayout layout, u64 lba, usize sector_bytes, bool use_subheader,
                     u64 offset, MutByteSpan dst) {
    const usize stride = layout.stride;
    const usize max_sectors = std::max<usize>(usize{1}, kMaxBulkReadBytes / stride);
    const auto first_inner = static_cast<usize>(offset % sector_bytes);
    const usize first_avail = sector_bytes - first_inner;
    const usize total_sectors =
        1u + (dst.size() > first_avail ? (dst.size() - first_avail - 1u) / sector_bytes + 1u : 0u);
    auto raw = std::make_unique_for_overwrite<byte[]>(std::min(total_sectors, max_sectors) * stride);

    usize remaining_sectors = total_sectors;
    while (!dst.empty()) {
        const auto inner = static_cast<usize>(offset % sector_bytes);
        const u64 sector_lba = lba + offset / sector_bytes;
        const u64 batch_pos =
            (use_subheader ? layout.SubheaderOffset(sector_lba) : layout.SectorOffset(sector_lba)) + inner;
        const usize avail = sector_bytes - inner;
        if (dst.size() <= avail) return ReadExact(backing, batch_pos, dst).has_value();

        const usize batch_sectors = std::min(remaining_sectors, max_sectors);
        const usize last_idx = batch_sectors - 1u;
        const usize batch_logical = std::min(dst.size(), avail + last_idx * sector_bytes);
        const usize last_len = batch_logical - (avail + (last_idx - 1u) * sector_bytes);
        const usize raw_bytes = last_idx * stride + last_len - inner;
        if (!ReadExact(backing, batch_pos, MutByteSpan{raw.get(), raw_bytes}).has_value()) return false;

        std::memcpy(dst.data(), raw.get(), avail);
        dst = dst.subspan(avail);
        offset += avail;
        usize raw_off = stride - inner;
        for (usize s = 1u; s < batch_sectors; ++s) {
            const usize take = std::min(dst.size(), sector_bytes);
            std::memcpy(dst.data(), raw.get() + raw_off, take);
            dst = dst.subspan(take);
            offset += take;
            raw_off += stride;
        }
        remaining_sectors -= batch_sectors;
    }
    return true;
}

core::Expected<std::shared_ptr<const Mount>, VfsError> MakeIsoMount(std::shared_ptr<const ByteSource> backing,
                                                                    std::vector<IsoFileRecord>* out_entries) {
    if (!backing) return std::unexpected(VfsError::Io);
    auto pvd = detail::ProbePvd(*backing);
    if (!pvd) return std::unexpected(pvd.error());
    auto files = detail::IndexIsoFiles(*backing, *pvd);
    if (!files) return std::unexpected(files.error());

    if (out_entries) {
        out_entries->clear();
        out_entries->reserve(files->size());
        for (const detail::IsoEntry& entry : *files) {
            out_entries->push_back(IsoFileRecord{entry.path, entry.lba, entry.logical_size});
        }
    }

    std::vector<core::StrView> raw_names;
    raw_names.reserve(files->size());
    for (const detail::IsoEntry& entry : *files) raw_names.push_back(entry.path);
    auto names = NameTable::Build(raw_names);
    if (!names) return std::unexpected(names.error());

    return std::make_shared<const IsoMount>(std::move(backing), pvd->layout, std::move(*names), std::move(*files));
}

core::Expected<std::shared_ptr<const Mount>, VfsError> MakeIsoMount(const fs::path& path) {
    const core::Str ext = core::ToLowerAscii(PathToUtf8(path.extension()));
    auto file = OpenFileSource(path);
    if (!file) return std::unexpected(file.error());

    if (ext == ".cue") {
        auto track_name = detail::ParseCueFirstTrack(**file);
        if (!track_name) return std::unexpected(VfsError::Corrupt);
        auto resolved = detail::ResolveCueTarget(path, *track_name);
        if (!resolved) return std::unexpected(resolved.error());
        file = backend::OpenFile(resolved->parent_dir, resolved->filename);
        if (!file) return std::unexpected(file.error());
    }

    std::shared_ptr<const ByteSource> shared_backing(std::move(*file));
    return MakeIsoMount(std::move(shared_backing));
}

} // namespace platform
