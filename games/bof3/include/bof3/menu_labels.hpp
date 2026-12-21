#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace bof3 {

// Command order is shared by the four menus. Inventory and equipment titles
// have independent identities even where their initial wording is identical.
class MenuLabels {
public:
    enum class Group : std::uint8_t { Command, Inventory, Ability, Equipment };

private:
    struct Label {
        std::string_view id, text;
    };
    struct Key {
        Group group;
        unsigned index;
    };

    static constexpr Label commands[]{
        {"command.use", "Use"},        {"command.sort", "Sort"},   {"command.drop", "Drop"},
        {"command.equip", "Eqip"},     {"command.option", "Opti"}, {"command.ability", "Abil"},
        {"command.buy", "Buy"},        {"command.sell", "Sell"},   {"command.change", "Chng"},
        {"command.read", "Read"},      {"command.vital", "Vtal"},  {"command.quit", "Quit"},
        {"command.formation", "Form"}, {"command.button", "Bttn"}, {"command.init", "Init"},
        {"command.note", "Note"},      {"command.fast", "Fast"},   {"command.pool", "Pool"},
        {"command.ally", "Ally"},      {"command.gene", "Gene"},   {"command.type", "Knd"},
        {"command.look", "Look"},      {"command.end", "End"}};
    static constexpr Label inventory[]{{"inventory.item", "ITEM"},
                                       {"inventory.weapon", "WEAPON"},
                                       {"inventory.armor", "ARMOR"},
                                       {"inventory.option", "OPTION"},
                                       {"inventory.vital", "VITAL"}};
    static constexpr Label abilities[]{{"ability.heal", "HEAL"},
                                       {"ability.assist", "ASSIST"},
                                       {"ability.attack", "ATTACK"},
                                       {"ability.skill", "SKILL"}};
    static constexpr Label equipment[]{{"equipment.item", "ITEM"},
                                       {"equipment.weapon", "WEAPON"},
                                       {"equipment.armor", "ARMOR"},
                                       {"equipment.option", "OPTION"},
                                       {"equipment.vital", "VITAL"}};
    static constexpr std::span<const Label> groups[]{commands, inventory, abilities, equipment};
    std::array<std::vector<std::string>, std::size(groups)> overrides;

    static constexpr Key find(std::string_view id) noexcept {
        for (unsigned g = 0; g < std::size(groups); ++g)
            for (unsigned i = 0; i < groups[g].size(); ++i)
                if (groups[g][i].id == id) return {static_cast<Group>(g), i};
        return {static_cast<Group>(std::size(groups)), 0};
    }

    // Compatibility policy for centered text in the classic menus.
    static constexpr bool encodable(std::string_view text) noexcept {
        if (text.find_first_not_of(' ') == std::string_view::npos) return false;
        return std::ranges::all_of(text, [](char c) {
            return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == ' ';
        });
    }

public:
    static constexpr bool known(std::string_view id) noexcept {
        return static_cast<unsigned>(find(id).group) < std::size(groups);
    }

    static constexpr std::string_view original(Group group, unsigned index) noexcept {
        const auto g = static_cast<unsigned>(group);
        if (g >= std::size(groups) || index >= groups[g].size()) return {};
        return groups[g][index].text;
    }

    // A command has 37 px inside its frame. The wider titles are centered
    // at 78 px, with the right tab starting at 120 px. Each glyph uses 8 px.
    static constexpr bool fits_classic(Group group, unsigned index, std::string_view text) noexcept {
        const auto limit = group == Group::Command ? 4u : 10u;
        return !original(group, index).empty() && text.size() <= limit && encodable(text);
    }

    static constexpr bool fits_classic(std::string_view id, std::string_view text) noexcept {
        const auto key = find(id);
        return fits_classic(key.group, key.index, text);
    }

    [[nodiscard]] std::string_view get(Group group, unsigned index) const noexcept {
        const auto g = static_cast<unsigned>(group);
        if (g < overrides.size() && index < overrides[g].size() && !overrides[g][index].empty())
            return overrides[g][index];
        return original(group, index);
    }

    [[nodiscard]] std::string_view get(std::string_view id) const noexcept {
        const auto key = find(id);
        return get(key.group, key.index);
    }

    bool replace(Group group, unsigned index, std::string_view value) {
        if (original(group, index).empty() || value.empty() || value.contains('\0')) return false;
        auto& changed = overrides[static_cast<unsigned>(group)];
        if (changed.empty()) changed.resize(groups[static_cast<unsigned>(group)].size());
        changed[index] = value;
        return true;
    }

    bool replace(std::string_view id, std::string_view value) {
        const auto key = find(id);
        return replace(key.group, key.index, value);
    }

    void reset(Group group, unsigned index) noexcept {
        const auto g = static_cast<unsigned>(group);
        if (g < overrides.size() && index < overrides[g].size()) overrides[g][index].clear();
    }

    void reset(std::string_view id) noexcept {
        const auto key = find(id);
        reset(key.group, key.index);
    }
};
} // namespace bof3
