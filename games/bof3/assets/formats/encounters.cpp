#include <bof3/assets/formats/encounters.hpp>
#include <engine/core/scalars.hpp>

#include "wire.hpp"

#include <algorithm>

namespace bof3::assets::formats {
namespace {

using namespace wire;
constexpr usize kEncounterRecordBytes = 9u;
constexpr usize kEncounterRateOffset = 8u;
constexpr usize kEnemyTableOffset = kEncounterEnemySlots * kEncounterRecordBytes;
constexpr usize kEnemyRecordSize = 0x88u;
constexpr usize kEnemyActionsOffset = 0x34u;
constexpr usize kEnemyActionStride = 16u;
constexpr usize kEnemyActionSkillsOffset = 8u;
constexpr usize kBlockSize = kEnemyTableOffset + kEncounterEnemySlots * kEnemyRecordSize;
constexpr u8 kInvalidEnemySlot = 255u;
constexpr u8 kMaxResistance = 7u;
constexpr usize kEnemyIdOffset = 8u;
constexpr usize kEnemyChoiceAiOffset = 10u;
constexpr usize kEnemyUnknown0bOffset = 11u;
constexpr usize kEnemyTargetOffset = 14u;
constexpr usize kEnemyUnknown0fOffset = 15u;
constexpr usize kEnemyZennyOffset = 16u;
constexpr usize kEnemyExpOffset = 18u;
constexpr usize kEnemyLevelOffset = 20u;
constexpr usize kEnemyUnknown15Offset = 21u;
constexpr usize kEnemyInitSkillsOffset = 24u;
constexpr usize kEnemyHpOffset = 32u;
constexpr usize kEnemyApOffset = 34u;
constexpr usize kEnemyPowerOffset = 36u;
constexpr usize kEnemyDefenseOffset = 38u;
constexpr usize kEnemyAgilityOffset = 40u;
constexpr usize kEnemyIntellectOffset = 42u;
constexpr usize kEnemyStealOffset = 44u;
constexpr usize kEnemyDropOffset = 48u;
constexpr usize kEnemyUnknown74Offset = 116u;
constexpr usize kEnemyResistancesOffset = 120u;
constexpr usize kEnemyUnknown81Offset = 129u;
constexpr u32 kEnemyItemFlagsOffset = 3u;

void Validate(const EncounterBlock& block) {
    for (const auto& encounter : block.encounters)
        for (auto slot : encounter.enemies)
            if (slot != kInvalidEnemySlot && slot >= block.enemies.size())
                throw std::runtime_error("invalid local enemy index");
    for (const auto& enemy : block.enemies)
        if (std::ranges::any_of(enemy.resistances, [](auto v) { return v > kMaxResistance; }))
            throw std::runtime_error("invalid enemy resistance");
}

template <usize N> std::array<u8, N> Field(Bytes bytes, usize offset) {
    std::array<u8, N> values;
    std::ranges::transform(bytes.subspan(offset, N), values.begin(), std::to_integer<u8>);
    return values;
}

Enemy ReadEnemy(Bytes bytes) {
    auto at = [&](usize i) { return std::to_integer<u8>(bytes[i]); };
    auto item = [&](usize i) { return EnemyItem{at(i), at(i + 1), at(i + 2), at(i + kEnemyItemFlagsOffset)}; };
    std::array<EnemyAction, kEnemyActionCount> actions;
    for (usize i = 0; i < actions.size(); ++i) {
        auto start = kEnemyActionsOffset + kEnemyActionStride * i;
        actions[i] = {at(start), Field<kEnemyActionParamBytes>(bytes, start + 1),
                      Field<kEnemyActionSkillSlots>(bytes, start + kEnemyActionSkillsOffset)};
    }
    return {Field<kEnemyNameBytes>(bytes, 0),
            Read16(bytes, kEnemyIdOffset),
            at(kEnemyChoiceAiOffset),
            Field<kEnemyUnknown0bBytes>(bytes, kEnemyUnknown0bOffset),
            at(kEnemyTargetOffset),
            at(kEnemyUnknown0fOffset),
            Read16(bytes, kEnemyZennyOffset),
            Read16(bytes, kEnemyExpOffset),
            at(kEnemyLevelOffset),
            Field<kEnemyUnknown15Bytes>(bytes, kEnemyUnknown15Offset),
            Field<kEnemyInitialSkillSlots>(bytes, kEnemyInitSkillsOffset),
            Read16(bytes, kEnemyHpOffset),
            Read16(bytes, kEnemyApOffset),
            Read16(bytes, kEnemyPowerOffset),
            Read16(bytes, kEnemyDefenseOffset),
            Read16(bytes, kEnemyAgilityOffset),
            Read16(bytes, kEnemyIntellectOffset),
            item(kEnemyStealOffset),
            item(kEnemyDropOffset),
            actions,
            Field<kEnemyUnknown74Bytes>(bytes, kEnemyUnknown74Offset),
            Field<kEnemyResistanceCount>(bytes, kEnemyResistancesOffset),
            Field<kEnemyUnknown81Bytes>(bytes, kEnemyUnknown81Offset)};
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
    std::array<Encounter, kEncounterEnemySlots> encounters;
    std::array<Enemy, kEncounterEnemySlots> enemies;
    for (usize i = 0; i < kEncounterEnemySlots; ++i) {
        encounters[i] = {Field<kEncounterEnemySlots>(bytes, i * kEncounterRecordBytes),
                         std::to_integer<u8>(bytes[i * kEncounterRecordBytes + kEncounterRateOffset])};
        enemies[i] = ReadEnemy(bytes.subspan(kEnemyTableOffset + i * kEnemyRecordSize, kEnemyRecordSize));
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

} // namespace bof3::assets::formats
