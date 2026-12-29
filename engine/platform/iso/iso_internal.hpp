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

struct IsoEntry {
    core::Str path;
    core::u32 lba = 0u;
    core::u32 logical_size = 0u;
    bool mode2_stream = false;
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
[[nodiscard]] core::Expected<std::vector<IsoEntry>, io::VfsError> IndexIsoFiles(const io::ByteSource& backing,
                                                                                const PvdInfo& pvd);

} // namespace platform::detail
