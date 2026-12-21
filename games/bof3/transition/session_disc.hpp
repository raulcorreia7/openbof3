#pragma once

#include <bof3/session_media.hpp>
#include <bof3/types.hpp>

#include "console/cdrom/disc.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace bof3::transition {

// Presents replaced .EMI archive payloads over an immutable original disc source.
class SessionDiscSource final : public psx::IDiscSource {
public:
    explicit SessionDiscSource(std::unique_ptr<psx::IDiscSource> original);

    bof3::SessionDisc access() noexcept;
    void seal() noexcept;

    std::optional<psx::DiscFile> Find(std::string_view path) override;
    [[nodiscard]] std::string_view DataSerial() const override;
    std::optional<psx::DiscFile> TimingExtent(std::string_view path) override;
    bool ReadSector(u32 lba, u8* raw) override;
    std::span<const u8> SectorView(u32 lba, std::span<u8, psx::kRawSectorSize> scratch) override;
    void BindSlotLbas(std::span<const u32> slot_lbas) override;
    [[nodiscard]] std::filesystem::path Cue() const override;
    [[nodiscard]] u32 TotalSectors() const override;
    [[nodiscard]] psx::DiscCacheStats CacheStats() const override;
    [[nodiscard]] std::string Describe() const override;

private:
    struct Replacement {
        std::string path;
        std::vector<std::byte> bytes;
        psx::DiscFile file;
    };

    struct SectorRange {
        u32 lba;
        u32 sectors;
        usize replacement;
    };

    struct State {
        std::vector<Replacement> replacements;
        std::vector<SectorRange> ranges;
    };

    [[nodiscard]] const SectorRange* findRange(u32 lba) const noexcept;
    [[nodiscard]] bool matches(std::span<const bof3::SessionArchive> archives) const;
    bool readImpl(std::string_view path, usize available, std::vector<std::byte>& out, std::string& error) noexcept;
    bool replaceImpl(std::span<const bof3::SessionArchive> archives, std::string& error) noexcept;

    std::unique_ptr<psx::IDiscSource> original_;
    State state_;
    bool sealed_{false};
};

} // namespace bof3::transition
