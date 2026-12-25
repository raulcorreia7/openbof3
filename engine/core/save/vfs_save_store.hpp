#pragma once

#include <engine/core/save/save_archive.hpp>
#include <engine/core/vfs/vfs_mount.hpp>

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace io {

struct VFSSaveStoreOptions {
    std::string profile_id = "default";
    std::string archive_path = "saves.obsv";
    bool compress_zstd = false;
    core::i32 zstd_level = 3;
    SaveArchiveLimits limits{};
};

// VFS/WritableMount-backed ISaveSlotStore with atomic persistence and optional zstd compression.
// Automatically detects both uncompressed OBSV archives and zstd-compressed OBSZ archives on load.
class VFSSaveStore final : public ISaveSlotStore {
public:
    explicit VFSSaveStore(std::shared_ptr<WritableMount> mount, VFSSaveStoreOptions options = {});

    [[nodiscard]] core::Expected<void, SaveArchiveError> Reload();
    [[nodiscard]] core::Expected<void, SaveArchiveError> Flush() const;

    [[nodiscard]] std::vector<std::string> ListSlotIds() const override;
    [[nodiscard]] core::Expected<SaveSlotRecord, SaveArchiveError> LoadSlot(std::string_view id) const override;
    [[nodiscard]] core::Expected<void, SaveArchiveError> SaveSlot(SaveSlotRecord record) override;
    bool DeleteSlot(std::string_view id) override;
    [[nodiscard]] SaveArchive ExportArchive() const override { return m_archive; }
    [[nodiscard]] core::Expected<void, SaveArchiveError> ImportArchive(const SaveArchive& archive) override;

    [[nodiscard]] const std::string& ArchivePath() const noexcept { return m_options.archive_path; }
    [[nodiscard]] bool CompressZstd() const noexcept { return m_options.compress_zstd; }

private:
    std::shared_ptr<WritableMount> m_mount;
    VFSSaveStoreOptions m_options;
    SaveArchive m_archive;
};

} // namespace io
