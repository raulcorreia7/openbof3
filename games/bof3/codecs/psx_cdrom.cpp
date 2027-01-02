#include <bof3/psx/cdrom.h>
#include <engine/core/vfs/mount.hpp>
#include <engine/core/vfs/source.hpp>
#include <engine/platform/iso/mount.hpp>

#include "psx_internal.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

namespace {

constexpr core::u32 kPvdLba = 16u;
constexpr core::usize kPvdVolumeIdOff = 40u;
constexpr core::usize kPvdVolumeIdLen = 32u;
constexpr core::u8 kPvdTypePrimary = 1u;
constexpr core::usize kDefaultAlign = 16u;
constexpr std::array<core::u8, 5u> kCd001Magic{'C', 'D', '0', '0', '1'};
constexpr std::array<core::u8, 12u> kRawSync{0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00};

class CallbackByteSource final : public io::ByteSource {
public:
    explicit CallbackByteSource(bof3_byte_reader_t reader) noexcept : m_reader(reader) {}

    [[nodiscard]] core::u64 size() const noexcept override { return m_reader.total_size; }

    [[nodiscard]] core::Expected<core::usize, io::ReadError> ReadAt(core::u64 offset,
                                                                    core::MutByteSpan out) const override {
        if (offset > m_reader.total_size) return std::unexpected(io::ReadError::OutOfRange);
        if (out.empty() || offset == m_reader.total_size) return 0u;
        core::usize got = 0u;
        const bof3_status_t st =
            m_reader.read_at(m_reader.userdata, offset, reinterpret_cast<core::u8*>(out.data()), out.size(), &got);
        if (st != BOF3_STATUS_OK || got > out.size()) return std::unexpected(io::ReadError::SourceFailed);
        return got;
    }

private:
    bof3_byte_reader_t m_reader{};
};

[[nodiscard]] bool MatchesCd001At(core::ByteSpan sample, core::usize offset) noexcept {
    constexpr core::usize kMagicOff = 1u;
    if (sample.size() < offset + kMagicOff + kCd001Magic.size()) return false;
    return std::to_integer<core::u8>(sample[offset]) == kPvdTypePrimary &&
           std::memcmp(sample.data() + offset + kMagicOff, kCd001Magic.data(), kCd001Magic.size()) == 0;
}

[[nodiscard]] bof3_sector_layout_t ToAbiLayout(platform::IsoSectorLayout layout) noexcept {
    if (layout.stride == static_cast<core::u32>(platform::kIsoSectorBytes)) return BOF3_SECTOR_LAYOUT_ISO_2048;
    if (layout.stride == static_cast<core::u32>(platform::kMode2SectorBytes)) return BOF3_SECTOR_LAYOUT_MODE2_2336;
    if (layout.stride == static_cast<core::u32>(platform::kRawSectorBytes)) {
        return layout.data_offset == platform::kRawMode2DataOffset ? BOF3_SECTOR_LAYOUT_RAW_2352_MODE2
                                                                   : BOF3_SECTOR_LAYOUT_RAW_2352_MODE1;
    }
    return BOF3_SECTOR_LAYOUT_UNKNOWN;
}

[[nodiscard]] core::Str LowerCopy(core::StrView text) {
    core::Str out;
    out.reserve(text.size());
    for (const char ch : text) {
        const auto c = static_cast<unsigned char>(ch);
        out.push_back((c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : static_cast<char>(c));
    }
    return out;
}

[[nodiscard]] core::Str NormalizeIsoQuery(core::StrView path) {
    while (!path.empty() && (path.front() == '/' || path.front() == '\\')) path.remove_prefix(1u);
    if (const core::usize semi = path.find(';'); semi != core::StrView::npos) path = path.substr(0u, semi);
    core::Str out = LowerCopy(path);
    std::ranges::replace(out, '\\', '/');
    return out;
}

[[nodiscard]] void* AllocWith(const bof3_abi_allocator_t* alloc, bool has_alloc, core::usize size) noexcept {
    if (has_alloc && alloc->allocate != nullptr) return alloc->allocate(alloc->userdata, size, kDefaultAlign);
    return std::malloc(size);
}

void FreeWith(const bof3_abi_allocator_t* alloc, bool has_alloc, void* ptr) noexcept {
    if (ptr == nullptr) return;
    if (has_alloc && alloc->release != nullptr) {
        alloc->release(alloc->userdata, ptr);
        return;
    }
    std::free(ptr);
}

} // namespace

struct bof3_cdrom_reader {
    bof3_abi_allocator_t allocator{};
    bool has_allocator = false;
    std::shared_ptr<const io::ByteSource> source;
    std::shared_ptr<const io::Mount> mount;
    platform::IsoSectorLayout layout{};
    bof3_sector_layout_t abi_layout = BOF3_SECTOR_LAYOUT_UNKNOWN;
    core::u32 sector_count = 0u;
    std::array<char, BOF3_CDROM_VOLUME_ID_CAPACITY> volume_id{};
    std::vector<platform::IsoFileRecord> entries;
    ankerl::unordered_dense::map<core::Str, core::u32> by_path;
};

extern "C" {

bof3_status_t BOF3_ABI_CALL bof3_cdrom_detect_layout(bof3_bytes_view_t sample, bof3_sector_layout_t* out_layout) {
    if (out_layout == nullptr || !psx_codecs::ValidView(sample)) return BOF3_STATUS_INVALID_ARGUMENT;
    *out_layout = BOF3_SECTOR_LAYOUT_UNKNOWN;
    const core::ByteSpan bytes = psx_codecs::ToByteSpan(sample);
    if (bytes.size() >= platform::kRawSectorBytes && std::memcmp(bytes.data(), kRawSync.data(), kRawSync.size()) == 0) {
        constexpr core::usize kModeOffset = 15u;
        const auto mode = std::to_integer<core::u8>(bytes[kModeOffset]);
        *out_layout = mode == 2u ? BOF3_SECTOR_LAYOUT_RAW_2352_MODE2 : BOF3_SECTOR_LAYOUT_RAW_2352_MODE1;
        return BOF3_STATUS_OK;
    }
    if (MatchesCd001At(bytes, static_cast<core::usize>(kPvdLba) * platform::kIsoSectorBytes)) {
        *out_layout = BOF3_SECTOR_LAYOUT_ISO_2048;
        return BOF3_STATUS_OK;
    }
    if (MatchesCd001At(bytes,
                       static_cast<core::usize>(kPvdLba) * platform::kMode2SectorBytes + platform::kMode2DataOffset)) {
        *out_layout = BOF3_SECTOR_LAYOUT_MODE2_2336;
        return BOF3_STATUS_OK;
    }
    if (MatchesCd001At(bytes,
                       static_cast<core::usize>(kPvdLba) * platform::kRawSectorBytes + platform::kRawMode2DataOffset)) {
        *out_layout = BOF3_SECTOR_LAYOUT_RAW_2352_MODE2;
        return BOF3_STATUS_OK;
    }
    if (MatchesCd001At(bytes,
                       static_cast<core::usize>(kPvdLba) * platform::kRawSectorBytes + platform::kRawMode1DataOffset)) {
        *out_layout = BOF3_SECTOR_LAYOUT_RAW_2352_MODE1;
        return BOF3_STATUS_OK;
    }
    return BOF3_STATUS_OK;
}

bof3_status_t BOF3_ABI_CALL bof3_cdrom_open(const bof3_cdrom_open_options_t* options,
                                            bof3_cdrom_reader_t** out_reader) {
    if (options == nullptr || out_reader == nullptr || !psx_codecs::HeaderOk(&options->header, sizeof(*options)) ||
        !psx_codecs::HeaderOk(&options->source.header, sizeof(options->source)) || options->source.read_at == nullptr) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    *out_reader = nullptr;

    return psx_codecs::GuardStatus([&] -> bof3_status_t {
        auto source = std::make_shared<CallbackByteSource>(options->source);
        auto layout = platform::DetectIsoLayout(*source);
        if (!layout) return BOF3_STATUS_CORRUPT_DATA;

        std::vector<platform::IsoFileRecord> entries;
        auto mount = platform::MakeIsoMount(source, &entries);
        if (!mount) return BOF3_STATUS_CORRUPT_DATA;

        const bool has_alloc = options->allocator != nullptr &&
                               psx_codecs::HeaderOk(&options->allocator->header, sizeof(*options->allocator));
        void* mem = AllocWith(options->allocator, has_alloc, sizeof(bof3_cdrom_reader_t));
        if (mem == nullptr) return BOF3_STATUS_OUT_OF_MEMORY;
        auto* reader = new (mem) bof3_cdrom_reader_t{};
        if (has_alloc) reader->allocator = *options->allocator;
        reader->has_allocator = has_alloc;
        reader->source = std::move(source);
        reader->mount = std::move(*mount);
        reader->layout = *layout;
        reader->abi_layout = ToAbiLayout(*layout);
        reader->sector_count = static_cast<core::u32>(reader->source->size() / layout->stride);
        reader->entries = std::move(entries);
        reader->by_path.reserve(reader->entries.size());
        for (core::usize i = 0u; i < reader->entries.size(); ++i) {
            reader->by_path.insert_or_assign(NormalizeIsoQuery(reader->entries[i].path), static_cast<core::u32>(i));
        }

        std::array<core::byte, platform::kIsoSectorBytes> pvd{};
        if (io::ReadExact(*reader->source, layout->SectorOffset(kPvdLba), core::MutByteSpan{pvd})) {
            core::usize end = kPvdVolumeIdLen;
            while (end > 0u && std::to_integer<core::u8>(pvd[kPvdVolumeIdOff + end - 1u]) == ' ') --end;
            const core::usize n = std::min(end, static_cast<core::usize>(BOF3_CDROM_VOLUME_ID_CAPACITY - 1u));
            std::memcpy(reader->volume_id.data(), pvd.data() + kPvdVolumeIdOff, n);
            reader->volume_id[n] = '\0';
        }
        *out_reader = reader;
        return BOF3_STATUS_OK;
    });
}

void BOF3_ABI_CALL bof3_cdrom_close(bof3_cdrom_reader_t* reader) {
    if (reader == nullptr) return;
    const bof3_abi_allocator_t alloc = reader->allocator;
    const bool has_alloc = reader->has_allocator;
    reader->~bof3_cdrom_reader_t();
    FreeWith(&alloc, has_alloc, reader);
}

bof3_status_t BOF3_ABI_CALL bof3_cdrom_get_info(const bof3_cdrom_reader_t* reader, bof3_cdrom_info_t* out_info) {
    if (reader == nullptr || out_info == nullptr || !psx_codecs::HeaderOk(&out_info->header, sizeof(*out_info))) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    std::memset(out_info, 0, sizeof(*out_info));
    out_info->header = psx_codecs::MakeHeader(sizeof(*out_info));
    out_info->layout = reader->abi_layout;
    out_info->sector_size = reader->layout.stride;
    out_info->user_data_offset = reader->layout.data_offset;
    out_info->user_data_size = static_cast<core::u32>(platform::kIsoSectorBytes);
    out_info->sector_count = reader->sector_count;
    out_info->file_count = static_cast<core::u32>(reader->entries.size());
    std::memcpy(out_info->volume_id, reader->volume_id.data(), sizeof(out_info->volume_id));
    return BOF3_STATUS_OK;
}

bof3_status_t BOF3_ABI_CALL bof3_cdrom_file_count(const bof3_cdrom_reader_t* reader, core::u32* out_count) {
    if (reader == nullptr || out_count == nullptr) return BOF3_STATUS_INVALID_ARGUMENT;
    *out_count = static_cast<core::u32>(reader->entries.size());
    return BOF3_STATUS_OK;
}

bof3_status_t BOF3_ABI_CALL bof3_cdrom_file_info(const bof3_cdrom_reader_t* reader, core::u32 index,
                                                 bof3_cdrom_entry_t* out_entry) {
    if (reader == nullptr || out_entry == nullptr || !psx_codecs::HeaderOk(&out_entry->header, sizeof(*out_entry))) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    if (index >= reader->entries.size()) return BOF3_STATUS_NOT_FOUND;
    const platform::IsoFileRecord& rec = reader->entries[index];
    std::memset(out_entry, 0, sizeof(*out_entry));
    out_entry->header = psx_codecs::MakeHeader(sizeof(*out_entry));
    out_entry->lba = rec.lba;
    out_entry->size_bytes = rec.size;
    out_entry->flags = reader->layout.HasMode2Subheader() ? BOF3_CDROM_ENTRY_FLAG_XA : 0u;
    out_entry->path = {rec.path.data(), rec.path.size()};
    return BOF3_STATUS_OK;
}

bof3_status_t BOF3_ABI_CALL bof3_cdrom_find_file(const bof3_cdrom_reader_t* reader, bof3_str_view_t path,
                                                 core::u32* out_index, bof3_cdrom_entry_t* out_entry) {
    if (reader == nullptr || out_index == nullptr || !psx_codecs::ValidStrView(path)) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    const auto it = reader->by_path.find(NormalizeIsoQuery(psx_codecs::ToStrView(path)));
    if (it == reader->by_path.end()) return BOF3_STATUS_NOT_FOUND;
    *out_index = it->second;
    if (out_entry != nullptr) return bof3_cdrom_file_info(reader, it->second, out_entry);
    return BOF3_STATUS_OK;
}

bof3_status_t BOF3_ABI_CALL bof3_cdrom_read_sectors(const bof3_cdrom_reader_t* reader, core::u32 start_lba,
                                                    core::u32 sector_count, bof3_mut_bytes_view_t out_buffer,
                                                    core::usize* out_written) {
    if (reader == nullptr || out_written == nullptr || !psx_codecs::ValidMutView(out_buffer)) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    if (start_lba > reader->sector_count || sector_count > reader->sector_count - start_lba) {
        return BOF3_STATUS_NOT_FOUND;
    }
    const core::u64 needed = static_cast<core::u64>(sector_count) * platform::kIsoSectorBytes;
    if (needed > std::numeric_limits<core::usize>::max()) return BOF3_STATUS_UNSUPPORTED;
    *out_written = static_cast<core::usize>(needed);
    if (out_buffer.data == nullptr || out_buffer.size < static_cast<core::usize>(needed)) {
        return BOF3_STATUS_BUFFER_TOO_SMALL;
    }
    if (sector_count == 0u) return BOF3_STATUS_OK;
    const core::MutByteSpan dst{reinterpret_cast<core::byte*>(out_buffer.data), static_cast<core::usize>(needed)};
    if (!platform::CopyStridedBulk(*reader->source, reader->layout, start_lba, platform::kIsoSectorBytes, false, 0u,
                                   dst)) {
        return BOF3_STATUS_IO_ERROR;
    }
    return BOF3_STATUS_OK;
}

bof3_status_t BOF3_ABI_CALL bof3_cdrom_read_file_range(const bof3_cdrom_reader_t* reader, core::u32 index,
                                                       core::u64 offset, bof3_mut_bytes_view_t out_buffer,
                                                       core::usize* out_written) {
    if (reader == nullptr || out_written == nullptr || !psx_codecs::ValidMutView(out_buffer)) {
        return BOF3_STATUS_INVALID_ARGUMENT;
    }
    if (index >= reader->entries.size()) return BOF3_STATUS_NOT_FOUND;
    const platform::IsoFileRecord& rec = reader->entries[index];
    if (offset > rec.size) return BOF3_STATUS_NOT_FOUND;
    const core::u64 avail = rec.size - offset;
    if (out_buffer.data == nullptr) {
        *out_written = static_cast<core::usize>(avail);
        return BOF3_STATUS_BUFFER_TOO_SMALL;
    }
    const auto to_read = static_cast<core::usize>(std::min<core::u64>(avail, out_buffer.size));
    if (to_read == 0u) {
        *out_written = 0u;
        return BOF3_STATUS_OK;
    }
    const core::MutByteSpan dst{reinterpret_cast<core::byte*>(out_buffer.data), to_read};
    const bool use_sub = reader->layout.HasMode2Subheader();
    const auto sector_bytes = use_sub ? platform::kMode2SectorBytes : platform::kIsoSectorBytes;
    if (!platform::CopyStridedBulk(*reader->source, reader->layout, rec.lba, sector_bytes, use_sub, offset, dst)) {
        return BOF3_STATUS_IO_ERROR;
    }
    *out_written = to_read;
    return BOF3_STATUS_OK;
}

} // extern "C"
