#pragma once

#include <cstdint>
#include <expected>
#include <memory>
#include <span>
#include <string>
#include <string_view>

namespace foundation::io {
class mount;
}

namespace bof3 {

class TexturePack {
public:
    struct Layer {
        const foundation::io::mount* assets;
        bool png_only{};
        std::string_view name{};
    };

    // Validate all selected layers before exposing a new immutable generation.
    [[nodiscard]] static std::expected<TexturePack, std::string> load(std::span<const Layer> layers);
    [[nodiscard]] bool empty() const noexcept;
    [[nodiscard]] bool contains(std::uint32_t width, std::uint32_t height) const noexcept;
    [[nodiscard]] bool resolve(std::uint32_t width, std::uint32_t height, const std::uint32_t* native,
                               std::uint32_t* output) const noexcept;
    [[nodiscard]] bool high_resolution() const noexcept { return high_resolution_; }

private:
    friend struct CampaignData;
    [[nodiscard]] std::expected<void, std::string> add(const foundation::io::mount& assets, bool png_only = false);
    struct Generation;
    std::shared_ptr<Generation> generation_;
    bool high_resolution_{};
};

} // namespace bof3
