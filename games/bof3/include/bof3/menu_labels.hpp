#pragma once

#include <bof3/types.hpp>

#include <algorithm>
#include <array>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace bof3 {

// Command order is shared by the four menus. Inventory and equipment titles
// have independent identities even where their initial wording is identical.
class MenuLabels {
public:
    enum class Group : u8 { Command, Inventory, Ability, Equipment };

private:
    struct Label {
        std::string_view id, text;
    };
    struct Key {
        Group group{};
        u32 index{};
    };

    static constexpr Label kCommands[]{
        {"command.use", "Use"},        {"command.sort", "Sort"},   {"command.drop", "Drop"},
        {"command.equip", "Eqip"},     {"command.option", "Opti"}, {"command.ability", "Abil"},
        {"command.buy", "Buy"},        {"command.sell", "Sell"},   {"command.change", "Chng"},
        {"command.read", "Read"},      {"command.vital", "Vtal"},  {"command.quit", "Quit"},
        {"command.formation", "Form"}, {"command.button", "Bttn"}, {"command.init", "Init"},
        {"command.note", "Note"},      {"command.fast", "Fast"},   {"command.pool", "Pool"},
        {"command.ally", "Ally"},      {"command.gene", "Gene"},   {"command.type", "Knd"},
        {"command.look", "Look"},      {"command.end", "End"}};
    static constexpr Label kInventory[]{{"inventory.item", "ITEM"},
                                        {"inventory.weapon", "WEAPON"},
                                        {"inventory.armor", "ARMOR"},
                                        {"inventory.option", "OPTION"},
                                        {"inventory.vital", "VITAL"}};
    static constexpr Label kAbilities[]{{"ability.heal", "HEAL"},
                                        {"ability.assist", "ASSIST"},
                                        {"ability.attack", "ATTACK"},
                                        {"ability.skill", "SKILL"}};
    static constexpr Label kEquipment[]{{"equipment.item", "ITEM"},
                                        {"equipment.weapon", "WEAPON"},
                                        {"equipment.armor", "ARMOR"},
                                        {"equipment.option", "OPTION"},
                                        {"equipment.vital", "VITAL"}};
    static constexpr std::span<const Label> kGroups[]{kCommands, kInventory, kAbilities, kEquipment};
    std::array<std::vector<std::string>, std::size(kGroups)> m_overrides;

    static constexpr Key find(std::string_view id) noexcept {
        for (u32 g = 0; g < std::size(kGroups); ++g)
            for (u32 i = 0; i < kGroups[g].size(); ++i)
                if (kGroups[g][i].id == id) return {static_cast<Group>(g), i};
        return {static_cast<Group>(std::size(kGroups)), 0};
    }

    // Compatibility policy for centered text in the classic menus.
    static constexpr bool Encodable(std::string_view text) noexcept {
        if (text.find_first_not_of(' ') == std::string_view::npos) return false;
        return std::ranges::all_of(text, [](char c) {
            return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == ' ';
        });
    }

public:
    static constexpr bool Known(std::string_view id) noexcept {
        return static_cast<u32>(find(id).group) < std::size(kGroups);
    }

    static constexpr std::string_view Original(Group group, u32 index) noexcept {
        const auto g = static_cast<u32>(group);
        if (g >= std::size(kGroups) || index >= kGroups[g].size()) return {};
        return kGroups[g][index].text;
    }

    // A command has 37 px inside its frame. The wider titles are centered
    // at 78 px, with the right tab starting at 120 px. Each glyph uses 8 px.
    static constexpr bool FitsClassic(Group group, u32 index, std::string_view text) noexcept {
        const auto limit = group == Group::Command ? 4u : 10u;
        return !Original(group, index).empty() && text.size() <= limit && Encodable(text);
    }

    static constexpr bool FitsClassic(std::string_view id, std::string_view text) noexcept {
        const auto key = find(id);
        return FitsClassic(key.group, key.index, text);
    }

    [[nodiscard]] std::string_view get(Group group, u32 index) const noexcept {
        const auto g = static_cast<u32>(group);
        if (g < m_overrides.size() && index < m_overrides[g].size() && !m_overrides[g][index].empty())
            return m_overrides[g][index];
        return Original(group, index);
    }

    [[nodiscard]] std::string_view get(std::string_view id) const noexcept {
        const auto key = find(id);
        return get(key.group, key.index);
    }

    bool Replace(Group group, u32 index, std::string_view value) {
        if (Original(group, index).empty() || value.empty() || value.contains('\0')) return false;
        auto& changed = m_overrides[static_cast<u32>(group)];
        if (changed.empty()) changed.resize(kGroups[static_cast<u32>(group)].size());
        changed[index] = value;
        return true;
    }

    bool Replace(std::string_view id, std::string_view value) {
        const auto key = find(id);
        return Replace(key.group, key.index, value);
    }

    void Reset(Group group, u32 index) noexcept {
        const auto g = static_cast<u32>(group);
        if (g < m_overrides.size() && index < m_overrides[g].size()) m_overrides[g][index].clear();
    }

    void Reset(std::string_view id) noexcept {
        const auto key = find(id);
        Reset(key.group, key.index);
    }
};
} // namespace bof3
