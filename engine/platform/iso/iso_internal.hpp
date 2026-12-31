#pragma once

#include <engine/core/types.hpp>
#include <engine/core/vfs/source.hpp>
#include <engine/platform/iso/mount.hpp>

#include "../fs/backend.hpp"

#include <filesystem>
#include <vector>

namespace platform::detail {

struct PvdInfo {
    IsoSectorLayout layout;
    core::u32 root_lba = 0u;
    core::u32 root_size = 0u;
};

enum class Mode2StreamState : core::u8 {
    Unknown = 0u,
    Form1 = 1u,
    Stream = 2u,
};

struct IsoEntry {
    core::Str path;
    core::u32 lba = 0u;
    core::u32 logical_size = 0u;
    Mode2StreamState mode2_state = Mode2StreamState::Form1;
};

struct ResolvedCueTarget {
    backend::directory_handle parent_dir;
    core::Str filename;
    std::filesystem::path full_path;
};

[[nodiscard]] core::Opt<core::Str> ParseCueFirstTrack(const io::ByteSource& source);
[[nodiscard]] core::Expected<ResolvedCueTarget, io::VfsError> ResolveCueTarget(const std::filesystem::path& cue_path,
                                                                               core::StrView name);
[[nodiscard]] core::Expected<PvdInfo, io::VfsError> ProbePvd(const io::ByteSource& backing);
[[nodiscard]] bool HasMode2StreamSubheader(const io::ByteSource& backing, const IsoSectorLayout& layout,
                                           core::u32 lba) noexcept;
[[nodiscard]] core::Expected<std::vector<IsoEntry>, io::VfsError> IndexIsoFiles(const io::ByteSource& backing,
                                                                                const PvdInfo& pvd);

} // namespace platform::detail
