#pragma once

#include <bof3/content/retail/emi.hpp>
#include <bof3/importer/retail_adapter.hpp>
#include <engine/base/io/vfs.hpp>

namespace bof3::importer {

// Borrowed for one import. Sector numbers belong to the edition's file index,
// not to the storage that supplied its bytes. Mods can replace known data slots
// without changing that index or mounting executable content over the base.
class CatalogSource {
public:
    CatalogSource(const io::vfs& files, Span<const DiscFileEntry> index, const io::vfs* overlays = nullptr)
        : files_(&files), index_(index), overlays_(overlays) {}

    // Existing single-catalog callers can borrow the reader and its warm cache.
    CatalogSource(const DiscSource& reader) : reader_(&reader) {}

    [[nodiscard]] Expected<std::vector<byte>, Str> read_file(StrView path) const;
    [[nodiscard]] std::vector<DiscFileEntry> list_files(StrView suffix) const;
    [[nodiscard]] bof3::retail::EmiArchive archive(StrView path) const;

private:
    const DiscSource* reader_{};
    const io::vfs* files_{};
    Span<const DiscFileEntry> index_{};
    const io::vfs* overlays_{};
};

inline bof3::retail::EmiArchive read_archive(const CatalogSource& source, StrView path) {
    return source.archive(path);
}

} // namespace bof3::importer
