#include "disc_access.hpp"

#include "disc_location.hpp"

namespace bof3::transition {
std::unique_ptr<psx::IDiscSource> open_disc(std::string_view path, std::string_view boot_exe,
                                            psx::DiscCatalog catalog) {
    using legacy::disc::Tree;
    const auto source = legacy::disc::locate(path, boot_exe);
    if (!source) return {};
    if (source->tree == Tree::None) return psx::OpenDiscImage(source->image->path, catalog);
    if (source->image) return psx::OpenMixedTree(source->folder, source->image->path, boot_exe, catalog);
    const auto prefix = source->tree == Tree::BinOnly ? "BIN/" : "";
    return psx::OpenExtractedTree(source->folder, boot_exe, catalog, prefix);
}
} // namespace bof3::transition
