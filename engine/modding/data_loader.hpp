#pragma once

// VFS-backed three-stage DataPipeline loader:
//   1. Register:   data/prototypes/<category>.json
//   2. Patch:      data/patches/*.json
//   3. FinalFixes: data/final-fixes/*.json
//   4. Freeze:     compacts string IDs into dense deterministic u32 runtime IDs.

#include <engine/core/memory/string_map.hpp>
#include <engine/core/rules/data_pipeline.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/core/vfs/vfs.hpp>

namespace modding {

struct DataLoadSummary {
    core::usize prototype_files = 0u;
    core::usize patch_files = 0u;
    core::usize final_fix_files = 0u;
    core::usize prototypes_registered = 0u;
    core::usize patches_applied = 0u;
    core::usize patches_skipped = 0u;
};

[[nodiscard]] core::Expected<DataLoadSummary, core::Str>
LoadDataPipelineFromVfs(const io::Vfs& vfs, const core::StringSet& active_mod_ids,
                        core::rules::DataPipeline& out_pipeline);

} // namespace modding
