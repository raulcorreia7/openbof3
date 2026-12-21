#include <foundation/host/directory_mount.hpp>
#include <foundation/host/zip_mount.hpp>
#include <foundation/paths/utf8.hpp>
#include <openbof3/modding/package_host.hpp>

#include <utility>

namespace openbof3::sdk::modding {
namespace {

Expected<MountedPackage, ModLoadError> mount_source(const std::filesystem::path& path, bool directory,
                                                    PackageReadLimits limits) {
    auto provider = directory ? foundation::host::make_directory_mount(path) : foundation::host::make_zip_mount(path);
    if (!provider) {
        Str message = "failed to mount " + foundation::paths::path_to_utf8(path) + ": " +
                      Str(foundation::io::vfs_error_name(provider.error()));
        return std::unexpected(ModLoadError{ModLoaderStage::Idle, {}, std::move(message), {}});
    }
    return mount_package(std::move(*provider), limits);
}

ModPackage take_package(MountedPackage&& mounted) {
    return std::move(mounted.package);
}

} // namespace

Expected<MountedPackage, ModLoadError> mount_package_from_path(const std::filesystem::path& path,
                                                               PackageReadLimits limits) {
    std::error_code error;
    return mount_source(path, std::filesystem::is_directory(path, error), limits);
}

Expected<ModPackage, ModLoadError> load_package_from_directory(const std::filesystem::path& dir,
                                                               PackageReadLimits limits) {
    return mount_source(dir, true, limits).transform(take_package);
}

Expected<ModPackage, ModLoadError> load_package_from_pk4(const std::filesystem::path& path, PackageReadLimits limits) {
    return mount_source(path, false, limits).transform(take_package);
}

Expected<ModPackage, ModLoadError> load_package_from_path(const std::filesystem::path& path, PackageReadLimits limits) {
    return mount_package_from_path(path, limits).transform(take_package);
}

} // namespace openbof3::sdk::modding
