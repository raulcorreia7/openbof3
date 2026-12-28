#pragma once

#include <bof3/assets/formats/emi.hpp>
#include <bof3/assets/import/retail_adapter.hpp>
#include <engine/core/asset_store.hpp>
#include <engine/core/vfs/vfs.hpp>
#include <engine/sim/host_bridge.hpp>

#include <functional>

namespace bof3::assets::import {

// Borrowed for one import. Sector numbers belong to the edition's file index,
// not to the storage that supplied its bytes. Mods can replace known data slots
// without changing that index or mounting executable content over the base.
class CatalogSource {
public:
    CatalogSource(const io::Vfs& files, Span<const DiscFileEntry> index, const io::Vfs* overlays = nullptr)
        : m_files(&files), m_index(index), m_overlays(overlays) {}

    // Existing single-catalog callers can borrow the reader and its warm cache.
    CatalogSource(const DiscSource& reader, const io::Vfs* overlays = nullptr)
        : m_reader(&reader), m_overlays(overlays) {}

    [[nodiscard]] Expected<std::vector<byte>, Str> ReadFile(StrView path) const;
    [[nodiscard]] std::vector<DiscFileEntry> ListFiles(StrView suffix) const;
    [[nodiscard]] bof3::assets::formats::EmiArchive Archive(StrView path) const;

private:
    const DiscSource* m_reader{};
    const io::Vfs* m_files{};
    Span<const DiscFileEntry> m_index{};
    const io::Vfs* m_overlays{};
};

inline bof3::assets::formats::EmiArchive ReadArchive(const CatalogSource& source, StrView path) {
    return source.Archive(path);
}

// Semantic textures/ lookup (KTX2 > PNG > WebP within winning mount) with clean fallback
// to retail TIM/EMI decoding when absent or unsupported.
[[nodiscard]] core::Opt<sim::RenderImage> TryLoadSemanticTextureImage(const core::SemanticVfs& semantic_vfs,
                                                                      StrView logical_id);
[[nodiscard]] sim::RenderImage LoadSemanticTextureOrFallback(const core::SemanticVfs* semantic_vfs, StrView logical_id,
                                                             const std::function<sim::RenderImage()>& retail_fallback);

} // namespace bof3::assets::import
