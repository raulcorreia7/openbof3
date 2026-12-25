#pragma once

// Portable VFS package loading shared by mod loader hosts and tests.

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/core/vfs/vfs.hpp>
#include <openbof/modding/validation.hpp>
#include <openbof/sdk/pack.hpp>

#include <memory>
#include <utility>
#include <vector>

namespace openbof::modding {

using core::Expected;
using core::Opt;
using core::Str;
using core::u8;
using core::usize;

enum class ModLoaderStage : u8 {
    Idle = 0,
    Planned,
    Stage1Frozen,
    Stage2Active,
};

struct ModPackage {
    PackManifest manifest{};
    std::vector<std::pair<Str, Str>> data_toml_files;   // (relative_path, toml_source)
    std::vector<std::pair<Str, Str>> locale_toml_files; // (locale_key, toml_source)
    Str data_luau;
    Str data_updates_luau;
    Str data_final_fixes_luau;
    Str control_luau;
    Opt<Str> cook_manifest_json;
};

struct ModLoadError {
    ModLoaderStage stage = ModLoaderStage::Idle;
    Str mod_id;
    Str message;
    std::vector<ValidationIssue> validation_issues;
};

// Keep the same alias-aware provider used for data and scripts. Mount assets in
// resolved pack order and decode loose files before publishing a reload.
struct MountedPackage {
    ModPackage package;
    std::shared_ptr<const io::Mount> assets;
};

inline constexpr usize kDefaultMaxScriptBytes = 4u << 20;
inline constexpr usize kDefaultMaxDocumentBytes = 16u << 20;
inline constexpr usize kDefaultMaxTotalBytes = 128u << 20;

struct PackageReadLimits {
    usize max_script_bytes = kDefaultMaxScriptBytes;
    usize max_document_bytes = kDefaultMaxDocumentBytes;
    usize max_total_bytes = kDefaultMaxTotalBytes;
};

// Loads a ModPackage from any io::mount (directory, .pk4 zip archive, or memory mount).
// All reads finish before returning. The caller retains ownership of source.
[[nodiscard]] Expected<ModPackage, ModLoadError> LoadPackageFromMount(const io::Mount& source,
                                                                      PackageReadLimits limits = {});

// Wraps source with validated cook_manifest.json aliases, then loads the package and returns the mount.
[[nodiscard]] Expected<MountedPackage, ModLoadError> MountPackage(std::shared_ptr<const io::Mount> source,
                                                                  PackageReadLimits limits = {});

} // namespace openbof::modding
