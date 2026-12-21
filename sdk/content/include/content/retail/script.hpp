#pragma once

#include <content/retail/animation.hpp>

#include <optional>

namespace content::retail {

struct ScriptSection {
    std::vector<std::uint16_t> slots;
    std::vector<std::optional<SpriteAnimation>> records;
};

class ScriptTable {
public:
    std::span<const ScriptSection> sections() const { return sections_; }

private:
    ScriptTable() = default;
    std::vector<ScriptSection> sections_;
    friend ScriptTable parse_script(std::span<const std::byte>);
};

ScriptTable parse_script(std::span<const std::byte> bytes);
std::vector<std::byte> encode_script(const ScriptTable& scripts);

} // namespace content::retail
