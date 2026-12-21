#pragma once

#include <bof3/types.hpp>

#include "console/memcard.h"

#include <filesystem>
#include <span>
#include <vector>

namespace bof3::transition {

// The reference substitutes a blank card on read failure. Refuse a damaged
// existing card before binding the store so a later save cannot replace it.
inline bool valid_cards(psx::CDiskCardStore& store, bool allow_missing) {
    std::vector<u8> bytes;
    for (i32 port = 0; port < psx::kMemCardPortCount; ++port) {
        const auto status = store.Read(port, bytes);
        if (status == psx::CardReadStatus::Missing && allow_missing) continue;
        if (status != psx::CardReadStatus::Ok || !psx::IsMemCardImage(bytes)) return false;
        const std::span<const u8, psx::kMemCardFrameSize> header(bytes.data(), psx::kMemCardFrameSize);
        if (header.back() != psx::MemCardFrameChecksum(header)) return false;
    }
    return true;
}

inline bool bind_cards(const char* profile) noexcept {
    try {
        if (!profile || !*profile) return true;
        const auto directory = std::filesystem::path(profile) / "saves";
        psx::CDiskCardStore store(directory);
        if (!valid_cards(store, true)) return false;
        psx::ConfigureMemCards(directory);
        return valid_cards(store, false);
    } catch (...) {
        return false;
    }
}

} // namespace bof3::transition
