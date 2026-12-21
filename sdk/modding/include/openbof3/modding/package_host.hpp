#pragma once

#include <openbof3/modding/package.hpp>

#include <filesystem>

namespace openbof3::sdk::modding {

struct PackageSource {
    std::shared_ptr<const foundation::io::mount> files;
    Str filename;
    bool directory{};
};

// Open once when an importer needs to inspect a second manifest format.
[[nodiscard]] Expected<PackageSource, ModLoadError> open_package_source(StrView utf8_path);

[[nodiscard]] Expected<MountedPackage, ModLoadError> mount_package_from_path(const std::filesystem::path& path,
                                                                             PackageReadLimits limits = {});
[[nodiscard]] Expected<ModPackage, ModLoadError> load_package_from_directory(const std::filesystem::path& dir,
                                                                             PackageReadLimits limits = {});
[[nodiscard]] Expected<ModPackage, ModLoadError> load_package_from_pk4(const std::filesystem::path& pk4_path,
                                                                       PackageReadLimits limits = {});
[[nodiscard]] Expected<ModPackage, ModLoadError> load_package_from_path(const std::filesystem::path& path,
                                                                        PackageReadLimits limits = {});

} // namespace openbof3::sdk::modding
