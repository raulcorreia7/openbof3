#include <content/retail/encounters.hpp>
#include <foundation/base/scalars.hpp>

#include "../wire/wire.hpp"

#include <algorithm>

namespace content::retail {
namespace {

using namespace wire;
constexpr usize kEnemyRecordSize = 0x88u;
constexpr usize kEnemyActionsOffset = 0x34u;
constexpr usize kEnemyActionStride = 16u;
constexpr usize block_size = 8 * 9 + 8 * kEnemyRecordSize;

void validate(const EncounterBlock& block) {
    for (const auto& encounter : block.encounters)
        for (auto slot : encounter.enemies)
            if (slot != 255 && slot >= block.enemies.size()) throw std::runtime_error("invalid local enemy index");
    for (const auto& enemy : block.enemies)
        if (std::ranges::any_of(enemy.resistances, [](auto v) { return v > 7; }))
            throw std::runtime_error("invalid enemy resistance");
}

template <usize N> std::array<u8, N> field(Bytes bytes, usize offset) {
    std::array<u8, N> values;
    std::ranges::transform(bytes.subspan(offset, N), values.begin(), std::to_integer<u8>);
    return values;
}

Enemy enemy(Bytes bytes) {
    auto at = [&](u32 i) { return std::to_integer<u8>(bytes[i]); };
    auto item = [&](u32 i) { return EnemyItem{at(i), at(i + 1), at(i + 2), at(i + 3)}; };
    std::array<EnemyAction, 4> actions;
    for (u32 i = 0; i < actions.size(); ++i) {
        auto start = kEnemyActionsOffset + kEnemyActionStride * i;
        actions[i] = {at(start), field<7>(bytes, start + 1), field<8>(bytes, start + 8)};
    }
    return {field<8>(bytes, 0),
            read16(bytes, 8),
            at(10),
            field<3>(bytes, 11),
            at(14),
            at(15),
            read16(bytes, 16),
            read16(bytes, 18),
            at(20),
            field<3>(bytes, 21),
            field<8>(bytes, 24),
            read16(bytes, 32),
            read16(bytes, 34),
            read16(bytes, 36),
            read16(bytes, 38),
            read16(bytes, 40),
            read16(bytes, 42),
            item(44),
            item(48),
            actions,
            field<4>(bytes, 116),
            field<9>(bytes, 120),
            field<7>(bytes, 129)};
}

void write_enemy(Buffer& out, const Enemy& enemy) {
    auto put = [&](const auto& field) { append(out, std::as_bytes(std::span(field))); };
    put(enemy.name);
    put16(out, enemy.id);
    out.push_back(std::byte{enemy.choice_ai});
    put(enemy.unknown_0b);
    out.insert(out.end(), {std::byte{enemy.target}, std::byte{enemy.unknown_0f}});
    put16(out, enemy.zenny);
    put16(out, enemy.experience);
    out.push_back(std::byte{enemy.level});
    put(enemy.unknown_15);
    put(enemy.initial_skills);
    for (auto value : {enemy.hp, enemy.ap, enemy.power, enemy.defense, enemy.agility, enemy.intellect})
        put16(out, value);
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

EncounterBlock parse_encounters(wire::Bytes bytes) {
    if (bytes.size() < block_size) throw std::runtime_error("short encounter block");
    std::array<Encounter, 8> encounters;
    std::array<Enemy, 8> enemies;
    for (u32 i = 0; i < 8; ++i) {
        encounters[i] = {field<8>(bytes, i * 9), std::to_integer<u8>(bytes[i * 9 + 8])};
        enemies[i] = enemy(bytes.subspan(72 + i * kEnemyRecordSize, kEnemyRecordSize));
    }
    EncounterBlock block{encounters, enemies, {bytes.begin() + block_size, bytes.end()}};
    validate(block);
    return block;
}

wire::Buffer encode_encounters(const EncounterBlock& block) {
    validate(block);
    wire::Buffer out;
    for (const auto& encounter : block.encounters) {
        wire::append(out, std::as_bytes(std::span(encounter.enemies)));
        out.push_back(std::byte{encounter.rate});
    }
    for (const auto& enemy : block.enemies) write_enemy(out, enemy);
    wire::append(out, block.tail);
    return out;
}

} // namespace content::retail
