#pragma once

#include <bof3/legacy/retail_adapter.hpp>
#include <content/retail/emi.hpp>
#include <foundation/io/vfs.hpp>

namespace bof3::legacy {

// Borrowed for one import. Sector numbers belong to the edition's file index,
// not to the storage that supplied its bytes. Mods can replace known data slots
// without changing that index or mounting executable content over the base.
class CatalogSource {
public:
    CatalogSource(const foundation::io::vfs& files, Span<const DiscFileEntry> index,
                  const foundation::io::vfs* overlays = nullptr)
        : files_(&files), index_(index), overlays_(overlays) {}

    // Existing single-catalog callers can borrow the reader and its warm cache.
    CatalogSource(const DiscCueReader& reader) : reader_(&reader) {}

    [[nodiscard]] Expected<std::vector<byte>, Str> read_file(StrView path) const;
    [[nodiscard]] std::vector<DiscFileEntry> list_files(StrView suffix) const;
    [[nodiscard]] content::retail::EmiArchive archive(StrView path) const;

private:
    const DiscCueReader* reader_{};
    const foundation::io::vfs* files_{};
    Span<const DiscFileEntry> index_{};
    const foundation::io::vfs* overlays_{};
};

inline content::retail::EmiArchive read_archive(const CatalogSource& source, StrView path) {
    return source.archive(path);
}

} // namespace bof3::legacy
