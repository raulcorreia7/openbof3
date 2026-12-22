#pragma once

#include <bof3/types.hpp>

#include <expected>
#include <memory>
#include <span>
#include <string>
#include <string_view>

namespace io {
class Mount;
}

namespace bof3 {

class TexturePack {
public:
    struct Layer {
        const io::Mount* assets;
        bool png_only{};
        std::string_view name{};
    };

    // Validate all selected layers before exposing a new immutable generation.
    [[nodiscard]] static std::expected<TexturePack, std::string> Load(std::span<const Layer> layers);
    [[nodiscard]] bool empty() const noexcept;
    [[nodiscard]] bool contains(u32 width, u32 height) const noexcept;
    [[nodiscard]] bool Resolve(u32 width, u32 height, const u32* native, u32* output) const noexcept;
    [[nodiscard]] bool HighResolution() const noexcept { return m_high_resolution; }

private:
    friend struct CampaignData;
    [[nodiscard]] std::expected<void, std::string> Add(const io::Mount& assets, bool png_only = false);
    struct Generation;
    std::shared_ptr<Generation> m_generation;
    bool m_high_resolution{};
};

} // namespace bof3
