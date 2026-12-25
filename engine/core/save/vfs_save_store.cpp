#include <engine/core/save/vfs_save_store.hpp>
#include <engine/core/vfs/async_vfs.hpp>

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <unordered_set>

namespace io {
namespace {

inline constexpr std::array<core::byte, 4> kCompressedMagic = {
    core::byte{'O'},
    core::byte{'B'},
    core::byte{'S'},
    core::byte{'Z'},
};

[[nodiscard]] bool HasCompressedMagic(core::ByteSpan bytes) noexcept {
    return bytes.size() >= kCompressedMagic.size() &&
           std::memcmp(bytes.data(), kCompressedMagic.data(), kCompressedMagic.size()) == 0;
}

[[nodiscard]] core::Expected<std::vector<core::byte>, SaveArchiveError> ReadAllFromSource(ByteSource& src,
                                                                                          core::u64 max_bytes) {
    const core::u64 total = src.size();
    if (total > max_bytes || total > static_cast<core::u64>(std::numeric_limits<core::usize>::max())) {
        return std::unexpected(SaveArchiveError::SizeLimitExceeded);
    }
    std::vector<core::byte> out(static_cast<core::usize>(total));
    core::u64 offset = 0;
    while (offset < total) {
        const auto rem = static_cast<core::usize>(total - offset);
        auto got = src.ReadAt(offset, core::MutByteSpan{out.data() + offset, rem});
        if (!got || *got == 0) {
            return std::unexpected(SaveArchiveError::Truncated);
        }
        offset += *got;
    }
    return out;
}

[[nodiscard]] core::Expected<void, SaveArchiveError> ValidateSlotsUnique(const std::vector<SaveSlotRecord>& slots) {
    std::unordered_set<std::string_view> seen;
    seen.reserve(slots.size());
    for (const SaveSlotRecord& slot : slots) {
        if (slot.id.empty()) return std::unexpected(SaveArchiveError::InvalidSection);
        if (!seen.insert(slot.id).second) return std::unexpected(SaveArchiveError::DuplicateSlotID);
    }
    return {};
}

} // namespace

VFSSaveStore::VFSSaveStore(std::shared_ptr<WritableMount> mount, VFSSaveStoreOptions options)
    : m_mount(std::move(mount)), m_options(std::move(options)) {
    m_archive.profile_id = m_options.profile_id;
    if (!Reload().has_value()) {
        m_archive.profile_id = m_options.profile_id;
    }
}

core::Expected<void, SaveArchiveError> VFSSaveStore::Reload() {
    if (!m_mount) return std::unexpected(SaveArchiveError::InvalidSection);
    auto opened = m_mount->Open(m_options.archive_path);
    if (!opened) {
        if (opened.error() == VfsError::NotFound) {
            m_archive = SaveArchive{};
            m_archive.profile_id = m_options.profile_id;
            return {};
        }
        return std::unexpected(SaveArchiveError::Truncated);
    }

    auto raw = ReadAllFromSource(**opened, m_options.limits.max_archive_bytes);
    if (!raw) return std::unexpected(raw.error());

    std::vector<core::byte> decoded_buf;
    core::ByteSpan archive_bytes = *raw;
    if (HasCompressedMagic(archive_bytes)) {
        const auto max_out = static_cast<core::usize>(
            std::min<core::u64>(m_options.limits.max_archive_bytes, std::numeric_limits<core::usize>::max()));
        auto decompressed = ZstdDecompress(archive_bytes.subspan(kCompressedMagic.size()), max_out);
        if (!decompressed) {
            return std::unexpected(decompressed.error() == ZstdError::OutputTooLarge
                                       ? SaveArchiveError::SizeLimitExceeded
                                       : SaveArchiveError::ChecksumMismatch);
        }
        decoded_buf = std::move(*decompressed);
        archive_bytes = decoded_buf;
    }

    auto parsed = DecodeSaveArchive(archive_bytes, m_options.limits);
    if (!parsed) return std::unexpected(parsed.error());
    m_archive = std::move(*parsed);
    return {};
}

core::Expected<void, SaveArchiveError> VFSSaveStore::Flush() const {
    if (!m_mount) return std::unexpected(SaveArchiveError::InvalidSection);
    auto encoded = EncodeSaveArchive(m_archive);
    if (!encoded) return std::unexpected(encoded.error());

    std::vector<core::byte> payload;
    core::ByteSpan to_write = *encoded;
    if (m_options.compress_zstd) {
        auto compressed = ZstdCompress(*encoded, m_options.zstd_level);
        if (!compressed) return std::unexpected(SaveArchiveError::InvalidSection);
        payload.reserve(kCompressedMagic.size() + compressed->size());
        payload.insert(payload.end(), kCompressedMagic.begin(), kCompressedMagic.end());
        payload.insert(payload.end(), compressed->begin(), compressed->end());
        to_write = payload;
    }

    if (const auto res = m_mount->Replace(m_options.archive_path, to_write); !res) {
        return std::unexpected(SaveArchiveError::Truncated);
    }
    return {};
}

std::vector<std::string> VFSSaveStore::ListSlotIds() const {
    std::vector<std::string> ids;
    ids.reserve(m_archive.slots.size());
    for (const SaveSlotRecord& slot : m_archive.slots) {
        ids.push_back(slot.id);
    }
    return ids;
}

core::Expected<SaveSlotRecord, SaveArchiveError> VFSSaveStore::LoadSlot(std::string_view id) const {
    const SaveSlotRecord* slot = m_archive.FindSlot(id);
    if (slot == nullptr) return std::unexpected(SaveArchiveError::InvalidSection);
    return *slot;
}

core::Expected<void, SaveArchiveError> VFSSaveStore::SaveSlot(SaveSlotRecord record) {
    if (record.id.empty()) return std::unexpected(SaveArchiveError::InvalidSection);
    SaveArchive next = m_archive;
    next.UpsertSlot(std::move(record));
    std::swap(m_archive, next);
    if (const auto flushed = Flush(); !flushed) {
        std::swap(m_archive, next);
        return std::unexpected(flushed.error());
    }
    return {};
}

bool VFSSaveStore::DeleteSlot(std::string_view id) {
    SaveArchive next = m_archive;
    if (!next.RemoveSlot(id)) return false;
    std::swap(m_archive, next);
    if (!Flush()) {
        std::swap(m_archive, next);
        return false;
    }
    return true;
}

core::Expected<void, SaveArchiveError> VFSSaveStore::ImportArchive(const SaveArchive& archive) {
    if (archive.schema_version != kSaveArchiveSchemaVersion) {
        return std::unexpected(SaveArchiveError::UnsupportedSchema);
    }
    if (const auto valid = ValidateSlotsUnique(archive.slots); !valid) {
        return std::unexpected(valid.error());
    }
    SaveArchive prev = m_archive;
    m_archive = archive;
    if (const auto flushed = Flush(); !flushed) {
        m_archive = std::move(prev);
        return std::unexpected(flushed.error());
    }
    return {};
}

} // namespace io
