#include <openbof/modding/package.hpp>

#include <algorithm>
#include <utility>

namespace openbof::modding {
namespace {

using Documents = std::vector<std::pair<Str, Str>>;

ModLoadError PackageError(StrView id, Str message) {
    return {ModLoaderStage::Idle, Str(id), std::move(message), {}};
}

Str LocaleKey(StrView path) {
    const auto name = path.substr(path.find_last_of('/') + 1);
    return Str(name.substr(0, name.size() - StrView{".toml"}.size()));
}

struct PackageReader {
    const io::Mount& files;
    const PackageReadLimits& limits;
    usize remaining;

    Expected<Str, io::VfsError> Read(StrView path, usize limit) {
        auto text = io::ReadText(files, path, std::min(limit, remaining));
        if (text) remaining -= text->size();
        return text;
    }

    static ModLoadError Failure(StrView id, StrView path, io::VfsError error) {
        return PackageError(id, "failed to read '" + Str(path) + "': " + Str(io::VfsErrorName(error)));
    }

    Expected<PackManifest, ModLoadError> Manifest() {
        for (const StrView path : {"pack.toml", "mod.toml"}) {
            auto text = Read(path, limits.max_document_bytes);
            if (!text) {
                if (text.error() == io::VfsError::NotFound) continue;
                return std::unexpected(Failure({}, path, text.error()));
            }
            auto parsed = ParsePackManifest(*text);
            if (!parsed) return std::unexpected(PackageError({}, "invalid pack manifest: " + parsed.error().message));
            return std::move(*parsed);
        }
        return std::unexpected(PackageError({}, "mod archive/folder missing pack.toml (or mod.toml)"));
    }

    Expected<Documents, ModLoadError> ReadDocuments(StrView directory, StrView id) {
        auto paths = files.ListFiles(directory);
        if (!paths) {
            if (paths.error() == io::VfsError::NotFound) return Documents{};
            return std::unexpected(Failure(id, directory, paths.error()));
        }

        Documents docs;
        for (auto& path : *paths) {
            if (!path.ends_with(".toml")) continue;
            auto text = Read(path, limits.max_document_bytes);
            if (!text) return std::unexpected(Failure(id, path, text.error()));
            docs.emplace_back(std::move(path), std::move(*text));
        }
        return docs;
    }

    Expected<void, ModLoadError> Scripts(ModPackage& pkg) {
        for (const auto& [path, destination] : {std::pair{"scripts/data.luau", &pkg.data_luau},
                                                std::pair{"scripts/data-updates.luau", &pkg.data_updates_luau},
                                                std::pair{"scripts/data-final-fixes.luau", &pkg.data_final_fixes_luau},
                                                std::pair{"scripts/control.luau", &pkg.control_luau}}) {
            auto text = Read(path, limits.max_script_bytes);
            if (text)
                *destination = std::move(*text);
            else if (text.error() != io::VfsError::NotFound)
                return std::unexpected(Failure(pkg.manifest.id, path, text.error()));
        }
        return {};
    }
};

} // namespace

Expected<MountedPackage, ModLoadError> MountPackage(std::shared_ptr<const io::Mount> source, PackageReadLimits limits) {
    ModPackage pkg;
    auto wrapped = WrapPackMount(std::move(source), &pkg.cook_manifest_json,
                                 std::min(limits.max_document_bytes, limits.max_total_bytes));
    if (!wrapped) return std::unexpected(PackageError({}, std::move(wrapped.error().message)));
    PackageReader reader{**wrapped, limits, limits.max_total_bytes};
    if (pkg.cook_manifest_json) reader.remaining -= pkg.cook_manifest_json->size();

    auto manifest = reader.Manifest();
    if (!manifest) return std::unexpected(std::move(manifest.error()));
    pkg.manifest = std::move(*manifest);

    auto data = reader.ReadDocuments("data", pkg.manifest.id);
    if (!data) return std::unexpected(std::move(data.error()));
    pkg.data_toml_files = std::move(*data);

    auto locales = reader.ReadDocuments("locales", pkg.manifest.id);
    if (!locales) return std::unexpected(std::move(locales.error()));
    for (auto& entry : *locales) entry.first = LocaleKey(entry.first);
    pkg.locale_toml_files = std::move(*locales);

    if (auto result = reader.Scripts(pkg); !result) return std::unexpected(std::move(result.error()));
    return MountedPackage{std::move(pkg), std::move(*wrapped)};
}

Expected<ModPackage, ModLoadError> LoadPackageFromMount(const io::Mount& source, PackageReadLimits limits) {
    // All reads finish before the borrowed mount goes out of scope.
    std::shared_ptr<const io::Mount> borrowed(std::shared_ptr<const io::Mount>{}, &source);
    auto mounted = MountPackage(std::move(borrowed), limits);
    if (!mounted) return std::unexpected(std::move(mounted.error()));
    return std::move(mounted->package);
}

} // namespace openbof::modding
