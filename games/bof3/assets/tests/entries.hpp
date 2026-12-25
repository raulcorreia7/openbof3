#pragma once

#include <bof3/assets/formats/registry.hpp>

#include "corpus.hpp"

namespace corpus {

using core::usize;

// Count placements separately even when multiple archives hold the same bytes.
template <class Definition, class Inspect>
void Entries(const Disc& bin, std::string_view id, usize expected, Inspect inspect,
             std::span<const bof3::retail::Format> catalog = bof3::retail::Formats()) {
    const auto& format = bof3::retail::FindFormat(id, "usa", 1, catalog);
    usize count = 0;
    Archives(bin, [&](bof3::retail::EmiArchive& archive) {
        auto before = count;
        for (auto& entry : archive.entries) {
            bof3::retail::Input input{entry.payload, entry.file_type, entry.ram_ptr};
            if (!format.probe(input)) continue;
            auto decoded = format.decode(input);
            inspect(std::any_cast<const Definition&>(decoded));
            entry.payload = format.encode(decoded);
            ++count;
        }
        return before != count;
    });
    if (count != expected)
        throw std::runtime_error(std::string(id) + " unexpected entry count " + std::to_string(count));
}

} // namespace corpus
