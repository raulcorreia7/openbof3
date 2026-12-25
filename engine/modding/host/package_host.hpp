#pragma once

#include <openbof/modding/package.hpp>

#include <filesystem>

namespace openbof::modding {

struct PackageSource {
    std::shared_ptr<const io::Mount> files;
    Str filename;
    bool directory{};
};

// Open once when an importer needs to inspect a second manifest format.
[[nodiscard]] Expected<PackageSource, ModLoadError> OpenPackageSource(StrView utf8_path);

[[nodiscard]] Expected<MountedPackage, ModLoadError> MountPackageFromPath(const std::filesystem::path& path,
                                                                          PackageReadLimits limits = {});
[[nodiscard]] Expected<ModPackage, ModLoadError> LoadPackageFromDirectory(const std::filesystem::path& dir,
                                                                          PackageReadLimits limits = {});
[[nodiscard]] Expected<ModPackage, ModLoadError> LoadPackageFromPk4(const std::filesystem::path& pk4_path,
                                                                    PackageReadLimits limits = {});
[[nodiscard]] Expected<ModPackage, ModLoadError> LoadPackageFromPath(const std::filesystem::path& path,
                                                                     PackageReadLimits limits = {});

} // namespace openbof::modding
