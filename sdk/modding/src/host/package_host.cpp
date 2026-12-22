#include <engine/base/paths/utf8.hpp>
#include <engine/base/platform/directory_mount.hpp>
#include <engine/base/platform/zip_mount.hpp>
#include <openbof/modding/package_host.hpp>

#include <utility>

namespace openbof::modding {
namespace {

Expected<std::shared_ptr<const io::Mount>, ModLoadError> OpenSource(const std::filesystem::path& path, bool directory) {
    auto provider = directory ? platform::MakeDirectoryMount(path) : platform::MakeZipMount(path);
    if (!provider) {
        Str message = "failed to mount " + core::PathToUtf8(path) + ": " + Str(io::VfsErrorName(provider.error()));
        return std::unexpected(ModLoadError{ModLoaderStage::Idle, {}, std::move(message), {}});
    }
    return std::move(*provider);
}

Expected<MountedPackage, ModLoadError> MountSource(const std::filesystem::path& path, bool directory,
                                                   PackageReadLimits limits) {
    auto provider = OpenSource(path, directory);
    if (!provider) return std::unexpected(std::move(provider.error()));
    return MountPackage(std::move(*provider), limits);
}

ModPackage TakePackage(MountedPackage&& mounted) {
    return std::move(mounted.package);
}

} // namespace

Expected<PackageSource, ModLoadError> OpenPackageSource(StrView utf8_path) {
    const auto path = core::PathFromUtf8(utf8_path);
    if (path.empty()) return std::unexpected(ModLoadError{ModLoaderStage::Idle, {}, "Invalid package path", {}});
    std::error_code error;
    const bool directory = std::filesystem::is_directory(path, error);
    auto provider = OpenSource(path, directory);
    if (!provider) return std::unexpected(std::move(provider.error()));
    return PackageSource{std::move(*provider), core::PathToUtf8(path.filename()), directory};
}

Expected<MountedPackage, ModLoadError> MountPackageFromPath(const std::filesystem::path& path,
                                                            PackageReadLimits limits) {
    std::error_code error;
    return MountSource(path, std::filesystem::is_directory(path, error), limits);
}

Expected<ModPackage, ModLoadError> LoadPackageFromDirectory(const std::filesystem::path& dir,
                                                            PackageReadLimits limits) {
    return MountSource(dir, true, limits).transform(TakePackage);
}

Expected<ModPackage, ModLoadError> LoadPackageFromPk4(const std::filesystem::path& path, PackageReadLimits limits) {
    return MountSource(path, false, limits).transform(TakePackage);
}

Expected<ModPackage, ModLoadError> LoadPackageFromPath(const std::filesystem::path& path, PackageReadLimits limits) {
    return MountPackageFromPath(path, limits).transform(TakePackage);
}

} // namespace openbof::modding
