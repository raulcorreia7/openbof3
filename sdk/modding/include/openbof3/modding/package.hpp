#pragma once

// Portable VFS package loading shared by mod loader hosts and tests.

#include <foundation/base/strings.hpp>
#include <foundation/base/types.hpp>
#include <foundation/io/vfs.hpp>
#include <openbof3/modding/validation.hpp>
#include <openbof3/sdk/pack.hpp>

#include <memory>
#include <utility>
#include <vector>

namespace openbof3::sdk::modding {

using namespace foundation::types;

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
    std::shared_ptr<const foundation::io::mount> assets;
};

struct PackageReadLimits {
    usize max_script_bytes = 4u << 20;
    usize max_document_bytes = 16u << 20;
    usize max_total_bytes = 128u << 20;
};

// Loads a ModPackage from any foundation::io::mount (directory, .pk4 zip archive, or memory mount).
// All reads finish before returning. The caller retains ownership of source.
[[nodiscard]] Expected<ModPackage, ModLoadError> load_package_from_mount(const foundation::io::mount& source,
                                                                         PackageReadLimits limits = {});

// Wraps source with validated cook_manifest.json aliases, then loads the package and returns the mount.
[[nodiscard]] Expected<MountedPackage, ModLoadError> mount_package(std::shared_ptr<const foundation::io::mount> source,
                                                                   PackageReadLimits limits = {});

} // namespace openbof3::sdk::modding
