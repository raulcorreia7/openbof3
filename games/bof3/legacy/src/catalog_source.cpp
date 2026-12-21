#include "catalog_source.hpp"

#include <bof3/legacy/virtual_emi.hpp>

#include <stdexcept>
#include <utility>

namespace bof3::legacy {

Expected<std::vector<byte>, Str> CatalogSource::read_file(StrView path) const {
    if (reader_) return reader_->read_file(path);
    auto source = files_->open(path);
    if (!source) return std::unexpected("cannot open catalog file " + Str(path));
    // A catalog entry is a bounded working set. Streaming media takes a separate path.
    if ((*source)->size() > 256u * 1024u * 1024u) return std::unexpected("oversized catalog file " + Str(path));
    std::vector<byte> bytes(static_cast<usize>((*source)->size()));
    if (!foundation::io::read_exact(**source, 0, bytes))
        return std::unexpected("cannot read catalog file " + Str(path));
    return bytes;
}

std::vector<DiscFileEntry> CatalogSource::list_files(StrView suffix) const {
    if (reader_) return reader_->list_files(suffix);
    std::vector<DiscFileEntry> files;
    for (const auto& file : index_) {
        if (file.path.ends_with(suffix)) files.push_back(file);
    }
    return files;
}

content::retail::EmiArchive CatalogSource::archive(StrView path) const {
    auto raw = read_file(path);
    if (!raw) throw std::runtime_error(raw.error());
    auto base = content::retail::parse_emi(*raw);
    if (!overlays_) return base;

    std::vector<byte> executable;
    VirtualEmiOptions options;
    options.read_executable = [this, &executable]() -> VirtualEmiOptions::Executable {
        auto bytes = read_file("slus_004.22");
        if (!bytes) return std::unexpected(std::move(bytes.error()));
        executable = std::move(*bytes);
        return executable;
    };
    auto resolved = resolve_policy_virtual_emi(std::move(base), *overlays_, path, options);
    if (!resolved) throw std::runtime_error(Str(path) + ": " + resolved.error().message);
    return std::move(resolved->archive);
}

} // namespace bof3::legacy
