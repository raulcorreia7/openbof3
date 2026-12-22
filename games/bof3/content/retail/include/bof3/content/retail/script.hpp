#pragma once

#include <bof3/content/retail/animation.hpp>
#include <engine/base/scalars.hpp>

#include <optional>

namespace bof3::retail {

using namespace core;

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

} // namespace bof3::retail
