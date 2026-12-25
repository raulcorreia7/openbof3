#include "catalog_source.hpp"

#include <bof3/assets/import/virtual_emi.hpp>

#include <stdexcept>
#include <utility>

namespace bof3::assets::import {

Expected<std::vector<byte>, Str> CatalogSource::ReadFile(StrView path) const {
    if (m_reader) return m_reader->ReadFile(path);
    auto source = m_files->Open(path);
    if (!source) return std::unexpected("cannot open catalog file " + Str(path));
    // A catalog entry is a bounded working set. Streaming media takes a separate path.
    constexpr u64 kMaxCatalogFileBytes = 256u * 1024u * 1024u;
    if ((*source)->size() > kMaxCatalogFileBytes) return std::unexpected("oversized catalog file " + Str(path));
    std::vector<byte> bytes(static_cast<usize>((*source)->size()));
    if (!io::ReadExact(**source, 0, bytes)) return std::unexpected("cannot read catalog file " + Str(path));
    return bytes;
}

std::vector<DiscFileEntry> CatalogSource::ListFiles(StrView suffix) const {
    if (m_reader) return m_reader->ListFiles(suffix);
    std::vector<DiscFileEntry> files;
    for (const auto& file : m_index) {
        if (file.path.ends_with(suffix)) files.push_back(file);
    }
    return files;
}

bof3::assets::formats::EmiArchive CatalogSource::Archive(StrView path) const {
    auto raw = ReadFile(path);
    if (!raw) throw std::runtime_error(raw.error());
    auto base = bof3::assets::formats::ParseEmi(*raw);
    if (!m_overlays) return base;

    std::vector<byte> executable;
    VirtualEmiOptions options;
    options.read_executable = [this, &executable]() -> VirtualEmiOptions::Executable {
        auto bytes = ReadFile("slus_004.22");
        if (!bytes) return std::unexpected(std::move(bytes.error()));
        executable = std::move(*bytes);
        return executable;
    };
    auto resolved = ResolvePolicyVirtualEmi(std::move(base), *m_overlays, path, options);
    if (!resolved) throw std::runtime_error(Str(path) + ": " + resolved.error().message);
    return std::move(resolved->archive);
}

} // namespace bof3::assets::import
