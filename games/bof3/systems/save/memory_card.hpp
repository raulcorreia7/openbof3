#pragma once

#include <bof3/assets/formats/memcard.hpp>
#include <bof3/sim/party/save_projection.hpp>

#include <format>
#include <sdk/game_api.hpp>

namespace bof3::save {
inline constexpr StrView kSavePrefix = "BASLUS-00422BOF3";
inline std::vector<::core::byte> ProfileCard(const sdk::HostServiceTable& host, bool create) {
    if (!sdk::SupportsProfileSaves(&host)) return {};
    std::vector<::core::byte> card(assets::formats::kMemcardSize);
    bool present = false;
    if (!host.vfs->read_save(host.host, 0, reinterpret_cast<u8*>(card.data()), card.size(), &present)) return {};
    if (!present && create) return assets::formats::MakeBlankMemcard();
    if (!present || !assets::formats::ValidateMemcard(card)) return {};
    return card;
}
inline bool WriteProfile(const sdk::HostServiceTable& host, u32 slot, const sim_party::SaveBlockImage& image) {
    auto card = ProfileCard(host, true);
    if (card.empty() || !host.vfs->write_save || !slot || slot > assets::formats::kMemcardSlotCount) return false;
    const auto frame = sim_party::PackMemcardFileFrame(image);
    if (frame.size() > assets::formats::kMemcardMaxSaveBytes) return false;
    try {
        const auto info = assets::formats::ReadMemcardSlotInfo(card, slot);
        if (info.occupied) {
            if (!info.filename.starts_with(kSavePrefix)) return false;
            assets::formats::DeleteMemcardSave(card, slot);
        }
        assets::formats::WriteMemcardSave(card, std::format("{}{:02}", kSavePrefix, slot),
                                          std::as_bytes(std::span{frame}), slot);
    } catch (const std::runtime_error&) {
        return false;
    }
    return host.vfs->write_save(host.host, 0, reinterpret_cast<const u8*>(card.data()), card.size());
}
inline std::vector<Str> ProfileSlots(const sdk::HostServiceTable& host) {
    auto card = ProfileCard(host, true);
    if (card.empty()) return {};
    std::vector<Str> slots;
    for (u32 i = 1; i <= assets::formats::kMemcardSlotCount; ++i) {
        const auto info = assets::formats::ReadMemcardSlotInfo(card, i);
        if (!info.occupied)
            slots.emplace_back("Empty");
        else if (info.filename.starts_with(kSavePrefix))
            slots.emplace_back("Game save");
        else
            slots.emplace_back("In use");
    }
    return slots;
}

inline ::core::Expected<sim_party::SaveBlockImage, Str> ReadProfile(const sdk::HostServiceTable& host, u32 slot) {
    auto card = ProfileCard(host, false);
    if (card.empty() || !slot || slot > assets::formats::kMemcardSlotCount)
        return std::unexpected(Str{"No valid memory card"});
    try {
        auto file = assets::formats::ReadMemcardSave(card, slot);
        if (!file.filename.starts_with(kSavePrefix)) return std::unexpected(Str{"Not a game save"});
        return sim_party::UnpackMemcardFileFrame({reinterpret_cast<const u8*>(file.data.data()), file.data.size()});
    } catch (const std::runtime_error& e) {
        return std::unexpected(Str{e.what()});
    }
}

} // namespace bof3::save
