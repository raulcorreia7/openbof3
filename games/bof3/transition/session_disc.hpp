#pragma once

#include <bof3/session_media.hpp>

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
    bool ReadSector(std::uint32_t lba, std::uint8_t* raw) override;
    std::span<const std::uint8_t> SectorView(std::uint32_t lba,
                                             std::span<std::uint8_t, psx::kRawSectorSize> scratch) override;
    void BindSlotLbas(std::span<const std::uint32_t> slot_lbas) override;
    [[nodiscard]] std::filesystem::path Cue() const override;
    [[nodiscard]] std::uint32_t TotalSectors() const override;
    [[nodiscard]] psx::DiscCacheStats CacheStats() const override;
    [[nodiscard]] std::string Describe() const override;

private:
    struct Replacement {
        std::string path;
        std::vector<std::byte> bytes;
        psx::DiscFile file;
    };

    struct SectorRange {
        std::uint32_t lba;
        std::uint32_t sectors;
        std::size_t replacement;
    };

    struct State {
        std::vector<Replacement> replacements;
        std::vector<SectorRange> ranges;
    };

    [[nodiscard]] const SectorRange* findRange(std::uint32_t lba) const noexcept;
    [[nodiscard]] bool matches(std::span<const bof3::SessionArchive> archives) const;
    bool readImpl(std::string_view path, std::size_t available, std::vector<std::byte>& out,
                  std::string& error) noexcept;
    bool replaceImpl(std::span<const bof3::SessionArchive> archives, std::string& error) noexcept;

    std::unique_ptr<psx::IDiscSource> original_;
    State state_;
    bool sealed_{false};
};

} // namespace bof3::transition
