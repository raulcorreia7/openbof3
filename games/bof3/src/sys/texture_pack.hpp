#pragma once

#include <cstdint>
#include <expected>
#include <memory>
#include <string>

namespace foundation::io {
class mount;
}

namespace bof3 {

class TexturePack {
public:
    [[nodiscard]] bool empty() const noexcept;
    [[nodiscard]] bool contains(std::uint32_t width, std::uint32_t height) const noexcept;
    [[nodiscard]] bool resolve(std::uint32_t width, std::uint32_t height, const std::uint32_t* native,
                               std::uint32_t* output) const noexcept;

private:
    friend struct CampaignData;
    [[nodiscard]] std::expected<void, std::string> add(const foundation::io::mount& assets);
    struct Generation;
    std::shared_ptr<Generation> generation_;
};

} // namespace bof3
