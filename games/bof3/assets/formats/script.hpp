#pragma once

#include <bof3/assets/formats/animation.hpp>
#include <engine/core/scalars.hpp>

#include <optional>

namespace bof3::assets::formats {

using ::core::u16;
struct ScriptSection {
    std::vector<u16> slots;
    std::vector<std::optional<SpriteAnimation>> records;
};

class ScriptTable {
public:
    std::span<const ScriptSection> Sections() const { return m_sections; }

private:
    ScriptTable() = default;
    std::vector<ScriptSection> m_sections;
    friend ScriptTable ParseScript(std::span<const std::byte>);
};

ScriptTable ParseScript(std::span<const std::byte> bytes);
std::vector<std::byte> EncodeScript(const ScriptTable& scripts);

} // namespace bof3::assets::formats
