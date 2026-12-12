#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string_view>

namespace reborn::game {

struct Crest {
    static constexpr int extent = 17;
    static constexpr std::uint8_t transparent = 4;
    std::array<std::array<std::uint8_t, extent>, extent> pixels;
};

inline Crest parse_crest(std::string_view source) {
    constexpr auto dimensions = "art/crest.txt must have 17 rows of 17 pixels";
    constexpr std::string_view symbols = "0123.";
    if (source.size() > Crest::extent * (Crest::extent + 2)) {
        throw std::runtime_error(dimensions);
    }

    Crest crest{};
    bool visible = false;
    for (auto& row : crest.pixels) {
        const auto newline = source.find('\n');
        auto line = source.substr(0, newline);
        if (newline == std::string_view::npos) {
            source = {};
        } else {
            source.remove_prefix(newline + 1);
            if (line.ends_with('\r')) {
                line.remove_suffix(1);
            }
        }
        if (line.size() != row.size()) {
            throw std::runtime_error(dimensions);
        }
        for (std::size_t x = 0; x < row.size(); ++x) {
            const auto ink = symbols.find(line[x]);
            if (ink == std::string_view::npos) {
                throw std::runtime_error("art/crest.txt pixels must be '.', '0', '1', '2', or '3'");
            }
            row[x] = static_cast<std::uint8_t>(ink);
            visible = visible || ink != Crest::transparent;
        }
    }
    if (!source.empty()) {
        throw std::runtime_error(dimensions);
    }
    if (!visible) {
        throw std::runtime_error("art/crest.txt must have at least one visible pixel");
    }
    return crest;
}

}

// Compatibility names for one release cycle.
namespace reborn {
using game::Crest;
using game::parse_crest;
}
