#pragma once

#include <bof3/assets/formats/emi.hpp>
#include <bof3/assets/formats/encounters.hpp>
#include <bof3/assets/schema/content.hpp>
#include <engine/core/bytes.hpp>

#include <array>
#include <vector>

namespace bof3::assets::import {

struct RegionalPoint {
    u16 area;
    u16 slot;
    usize fishing_spot{};
    Vec2 position{};
};
[[nodiscard]] std::vector<RegionalPoint> RegionalPoints(ByteSpan module, ByteSpan header, usize area);

struct FieldTravel {
    std::vector<Placement> segments;
    std::vector<RegionalPoint> landmarks;
};
[[nodiscard]] FieldTravel DecodeTravel(const formats::EmiArchive& archive, ByteSpan executable, usize index,
                                       const FieldMap& terrain);

struct FieldRoutePoint {
    i16 x;
    i16 y;
    i16 z;
};

// Setup records borrow their bytes from the mounted overlay until attachment completes.
struct FieldSetupRow {
    Span<const u8> record;
    FieldGuard guard;
    Span<const u8> route;
    Opt<FieldRoutePoint> offset;
};

[[nodiscard]] std::vector<FieldSetupRow> FieldSetupRows(const formats::EmiArchive& archive, ByteSpan executable,
                                                        usize index);

// Indexed by the local encounter row. The same retail enemy can have different actors in different areas.
struct EnemySpriteBinding {
    static constexpr u16 kAttack = 2u;
    u16 enemy;
    u16 actor;
    u16 ready;
    bool can_attack;
};
using EnemySpritesBySlot = std::array<Opt<EnemySpriteBinding>, formats::kEncounterEnemySlots>;

[[nodiscard]] EnemySpritesBySlot ResolveEnemySprites(const formats::EncounterBlock& block,
                                                     const formats::EmiArchive& archive, ByteSpan executable,
                                                     usize area);

// GAME + 0xbc08 indexes the area movement program directory with actor byte 16.
// Lowers self-contained patrol, pacing, and one-shot routes; scripts with branches or scene calls stay deferred.
void DecodeRoute(Placement& npc, ByteSpan row, ByteSpan module, ByteSpan header, ByteSpan executable);

} // namespace bof3::assets::import
