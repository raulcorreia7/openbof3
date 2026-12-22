#include <bof3/content/retail/encounters.hpp>
#include <engine/base/scalars.hpp>

#include "../wire/wire.hpp"

#include <algorithm>

namespace bof3::retail {
namespace {

using namespace wire;
constexpr usize kEnemyRecordSize = 0x88u;
constexpr usize kEnemyActionsOffset = 0x34u;
constexpr usize kEnemyActionStride = 16u;
constexpr usize kBlockSize = 8 * 9 + 8 * kEnemyRecordSize;

void Validate(const EncounterBlock& block) {
    for (const auto& encounter : block.encounters)
        for (auto slot : encounter.enemies)
            if (slot != 255 && slot >= block.enemies.size()) throw std::runtime_error("invalid local enemy index");
    for (const auto& enemy : block.enemies)
        if (std::ranges::any_of(enemy.resistances, [](auto v) { return v > 7; }))
            throw std::runtime_error("invalid enemy resistance");
}

template <usize N> std::array<u8, N> Field(Bytes bytes, usize offset) {
    std::array<u8, N> values;
    std::ranges::transform(bytes.subspan(offset, N), values.begin(), std::to_integer<u8>);
    return values;
}

Enemy ReadEnemy(Bytes bytes) {
    auto at = [&](u32 i) { return std::to_integer<u8>(bytes[i]); };
    auto item = [&](u32 i) { return EnemyItem{at(i), at(i + 1), at(i + 2), at(i + 3)}; };
    std::array<EnemyAction, 4> actions;
    for (u32 i = 0; i < actions.size(); ++i) {
        auto start = kEnemyActionsOffset + kEnemyActionStride * i;
        actions[i] = {at(start), Field<7>(bytes, start + 1), Field<8>(bytes, start + 8)};
    }
    return {Field<8>(bytes, 0),
            Read16(bytes, 8),
            at(10),
            Field<3>(bytes, 11),
            at(14),
            at(15),
            Read16(bytes, 16),
            Read16(bytes, 18),
            at(20),
            Field<3>(bytes, 21),
            Field<8>(bytes, 24),
            Read16(bytes, 32),
            Read16(bytes, 34),
            Read16(bytes, 36),
            Read16(bytes, 38),
            Read16(bytes, 40),
            Read16(bytes, 42),
            item(44),
            item(48),
            actions,
            Field<4>(bytes, 116),
            Field<9>(bytes, 120),
            Field<7>(bytes, 129)};
}

void WriteEnemy(Buffer& out, const Enemy& enemy) {
    auto put = [&](const auto& field) { Append(out, std::as_bytes(std::span(field))); };
    put(enemy.name);
    Put16(out, enemy.id);
    out.push_back(std::byte{enemy.choice_ai});
    put(enemy.unknown_0b);
    out.insert(out.end(), {std::byte{enemy.target}, std::byte{enemy.unknown_0f}});
    Put16(out, enemy.zenny);
    Put16(out, enemy.experience);
    out.push_back(std::byte{enemy.level});
    put(enemy.unknown_15);
    put(enemy.initial_skills);
    for (auto value : {enemy.hp, enemy.ap, enemy.power, enemy.defense, enemy.agility, enemy.intellect})
        Put16(out, value);
    for (auto item : {enemy.steal, enemy.drop}) put(std::array{item.index, item.category, item.rate, item.flags});
    for (const auto& action : enemy.actions) {
        out.push_back(std::byte{action.condition});
        put(action.parameters);
        put(action.skills);
    }
    put(enemy.unknown_74);
    put(enemy.resistances);
    put(enemy.unknown_81);
}

} // namespace

EncounterBlock ParseEncounters(wire::Bytes bytes) {
    if (bytes.size() < kBlockSize) throw std::runtime_error("short encounter block");
    std::array<Encounter, 8> encounters;
    std::array<Enemy, 8> enemies;
    for (u32 i = 0; i < 8; ++i) {
        encounters[i] = {Field<8>(bytes, i * 9), std::to_integer<u8>(bytes[i * 9 + 8])};
        enemies[i] = ReadEnemy(bytes.subspan(72 + i * kEnemyRecordSize, kEnemyRecordSize));
    }
    EncounterBlock block{encounters, enemies, {bytes.begin() + kBlockSize, bytes.end()}};
    Validate(block);
    return block;
}

wire::Buffer EncodeEncounters(const EncounterBlock& block) {
    Validate(block);
    wire::Buffer out;
    for (const auto& encounter : block.encounters) {
        wire::Append(out, std::as_bytes(std::span(encounter.enemies)));
        out.push_back(std::byte{encounter.rate});
    }
    for (const auto& enemy : block.enemies) WriteEnemy(out, enemy);
    wire::Append(out, block.tail);
    return out;
}

} // namespace bof3::retail
