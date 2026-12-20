#include "catalog_source.hpp"

#include <bof3/legacy/virtual_emi.hpp>
#include <content/retail/registry.hpp>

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
    using namespace content::retail;
    auto raw = read_file(path);
    if (!raw) throw std::runtime_error(raw.error());
    auto base = parse_emi(*raw);
    if (!overlays_) return base;

    // Select the decoder from the original placement. A replacement cannot
    // change its own type by spoofing a header or switching a load address.
    std::vector<std::pair<usize, const Format*>> changed;
    auto classify = [&](usize slot, const EmiEntry& entry) {
        const auto* format = classify_entry({entry.payload, entry.file_type, entry.ram_ptr});
        if (!format || format->id == "code" || format->id == "area-aux" || format->id == "reserve")
            return EmiSlotKind::OpaqueCode;
        changed.emplace_back(slot, format);
        return format->family.ends_with("table") ? EmiSlotKind::Table : EmiSlotKind::Data;
    };
    auto resolved = resolve_virtual_emi(std::move(base), *overlays_, path, classify);
    if (!resolved) throw std::runtime_error(Str(path) + ": " + resolved.error().message);
    for (const auto& [slot, format] : changed) {
        const auto& entry = resolved->entries.at(slot);
        format->validate({entry.payload, entry.file_type, entry.ram_ptr});
    }
    return std::move(*resolved);
}

} // namespace bof3::legacy
