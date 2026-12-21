#pragma once

#include <bof3/types.hpp>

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
    [[nodiscard]] bool contains(u32 width, u32 height) const noexcept;
    [[nodiscard]] bool resolve(u32 width, u32 height, const u32* native, u32* output) const noexcept;
    [[nodiscard]] bool high_resolution() const noexcept { return high_resolution_; }

private:
    friend struct CampaignData;
    [[nodiscard]] std::expected<void, std::string> add(const foundation::io::mount& assets, bool png_only = false);
    struct Generation;
    std::shared_ptr<Generation> generation_;
    bool high_resolution_{};
};

} // namespace bof3
