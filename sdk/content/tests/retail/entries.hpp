#pragma once

#include <content/retail/registry.hpp>

#include "../corpus.hpp"

namespace corpus {

using foundation::scalars::usize;

// Count placements separately even when multiple archives hold the same bytes.
template <class Definition, class Inspect>
void entries(const Disc& bin, std::string_view id, usize expected, Inspect inspect,
             std::span<const content::retail::Format> catalog = content::retail::formats()) {
    using namespace content::retail;
    const auto& format = find_format(id, "usa", 1, catalog);
    usize count = 0;
    archives(bin, [&](EmiArchive& archive) {
        auto before = count;
        for (auto& entry : archive.entries) {
            Input input{entry.payload, entry.file_type, entry.ram_ptr};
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
