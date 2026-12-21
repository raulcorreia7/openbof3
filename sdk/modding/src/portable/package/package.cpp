#include <openbof3/modding/package.hpp>

#include <algorithm>
#include <utility>

namespace openbof3::sdk::modding {
namespace {

namespace io = foundation::io;
using Documents = std::vector<std::pair<Str, Str>>;

ModLoadError package_error(StrView id, Str message) {
    return {ModLoaderStage::Idle, Str(id), std::move(message), {}};
}

Str locale_key(StrView path) {
    const auto name = path.substr(path.find_last_of('/') + 1);
    return Str(name.substr(0, name.size() - StrView{".toml"}.size()));
}

struct PackageReader {
    const io::mount& files;
    const PackageReadLimits& limits;
    usize remaining;

    Expected<Str, io::vfs_error> read(StrView path, usize limit) {
        auto text = io::read_text(files, path, std::min(limit, remaining));
        if (text) remaining -= text->size();
        return text;
    }

    static ModLoadError failure(StrView id, StrView path, io::vfs_error error) {
        return package_error(id, "failed to read '" + Str(path) + "': " + Str(io::vfs_error_name(error)));
    }

    Expected<PackManifest, ModLoadError> manifest() {
        for (const StrView path : {"pack.toml", "mod.toml"}) {
            auto text = read(path, limits.max_document_bytes);
            if (!text) {
                if (text.error() == io::vfs_error::not_found) continue;
                return std::unexpected(failure({}, path, text.error()));
            }
            auto parsed = parse_pack_manifest(*text);
            if (!parsed) return std::unexpected(package_error({}, "invalid pack manifest: " + parsed.error().message));
            return std::move(*parsed);
        }
        return std::unexpected(package_error({}, "mod archive/folder missing pack.toml (or mod.toml)"));
    }

    Expected<Documents, ModLoadError> documents(StrView directory, StrView id) {
        auto paths = files.list_files(directory);
        if (!paths) {
            if (paths.error() == io::vfs_error::not_found) return Documents{};
            return std::unexpected(failure(id, directory, paths.error()));
        }

        Documents docs;
        for (auto& path : *paths) {
            if (!path.ends_with(".toml")) continue;
            auto text = read(path, limits.max_document_bytes);
            if (!text) return std::unexpected(failure(id, path, text.error()));
            docs.emplace_back(std::move(path), std::move(*text));
        }
        return docs;
    }

    Expected<void, ModLoadError> scripts(ModPackage& pkg) {
        for (const auto& [path, destination] : {std::pair{"scripts/data.luau", &pkg.data_luau},
                                                std::pair{"scripts/data-updates.luau", &pkg.data_updates_luau},
                                                std::pair{"scripts/data-final-fixes.luau", &pkg.data_final_fixes_luau},
                                                std::pair{"scripts/control.luau", &pkg.control_luau}}) {
            auto text = read(path, limits.max_script_bytes);
            if (text)
                *destination = std::move(*text);
            else if (text.error() != io::vfs_error::not_found)
                return std::unexpected(failure(pkg.manifest.id, path, text.error()));
        }
        return {};
    }
};

} // namespace

Expected<MountedPackage, ModLoadError> mount_package(std::shared_ptr<const io::mount> source,
                                                     PackageReadLimits limits) {
    ModPackage pkg;
    auto wrapped = wrap_pack_mount(std::move(source), &pkg.cook_manifest_json,
                                   std::min(limits.max_document_bytes, limits.max_total_bytes));
    if (!wrapped) return std::unexpected(package_error({}, std::move(wrapped.error().message)));
    PackageReader reader{**wrapped, limits, limits.max_total_bytes};
    if (pkg.cook_manifest_json) reader.remaining -= pkg.cook_manifest_json->size();

    auto manifest = reader.manifest();
    if (!manifest) return std::unexpected(std::move(manifest.error()));
    pkg.manifest = std::move(*manifest);

    auto data = reader.documents("data", pkg.manifest.id);
    if (!data) return std::unexpected(std::move(data.error()));
    pkg.data_toml_files = std::move(*data);

    auto locales = reader.documents("locales", pkg.manifest.id);
    if (!locales) return std::unexpected(std::move(locales.error()));
    for (auto& entry : *locales) entry.first = locale_key(entry.first);
    pkg.locale_toml_files = std::move(*locales);

    if (auto result = reader.scripts(pkg); !result) return std::unexpected(std::move(result.error()));
    return MountedPackage{std::move(pkg), std::move(*wrapped)};
}

Expected<ModPackage, ModLoadError> load_package_from_mount(const io::mount& source, PackageReadLimits limits) {
    // All reads finish before the borrowed mount goes out of scope.
    std::shared_ptr<const io::mount> borrowed(std::shared_ptr<const io::mount>{}, &source);
    auto mounted = mount_package(std::move(borrowed), limits);
    if (!mounted) return std::unexpected(std::move(mounted.error()));
    return std::move(mounted->package);
}

} // namespace openbof3::sdk::modding
