#pragma once

#include <bof3/assets/formats/addresses.hpp>
#include <bof3/assets/formats/emi.hpp>
#include <bof3/assets/formats/texture.hpp>
#include <bof3/assets/import/field_tile_bake.hpp>
#include <engine/core/bytes.hpp>

#include "field_conditions.hpp"
#include "field_records.hpp"

#include <stdexcept>
#include <utility>

namespace bof3::assets::import::actors {

constexpr u32 kOverlayBase = bof3::assets::formats::kUsaAddresses.modules[6];
constexpr usize kAreaDirectoryOffset = 0xe9974u; // SLUS_004.22, including EXE header.
constexpr usize kFieldHeaderBytes = 68u;

inline ByteSpan Region(ByteSpan bytes, usize offset, usize size) {
    if (offset > bytes.size() || size > bytes.size() - offset) throw std::runtime_error("truncated field overlay");
    return bytes.subspan(offset, size);
}

inline u32 Octet(ByteSpan data, usize i) noexcept {
    return std::to_integer<u32>(data[i]);
}

inline u16 Little(ByteSpan data, usize i) noexcept {
    return core::LoadLe<u16>(data.data() + i);
}

inline u16 Big(ByteSpan data, usize i) noexcept {
    return core::LoadBe<u16>(data.data() + i);
}

inline usize OffsetOf(ByteSpan data, usize i) {
    const auto address = core::LoadLe<u32>(data.data() + i);
    if (!address) return 0;
    if (address < kOverlayBase) throw std::runtime_error("invalid field pointer");
    return address - kOverlayBase;
}

inline bool Inside(const bof3::FieldMap& area, Vec2 p) noexcept {
    return p.x >= 0 && p.y >= 0 && p.x < static_cast<f32>(area.width) && p.y < static_cast<f32>(area.height);
}

// Both field scripts and music select the first enclosing SLUS encounter zone.
constexpr usize kZoneRoomOffset = 5u;
constexpr usize kZoneEncounterRateOffset = 4u;
constexpr usize kZoneEndYOffset = 3u;
constexpr usize kZoneRowBytes = 8u;
constexpr usize kExeHeaderBytes = 2048u;
constexpr usize kRoomDirectory = 0xeb164;
constexpr usize kLoadAddressOffset = 24u;

inline u32 Word(ByteSpan data, usize at) {
    return core::LoadLe<u32>(Region(data, at, sizeof(u32)).data());
}

inline usize Pointer(ByteSpan data, usize at) {
    const auto address = Word(data, at);
    const auto base = Word(data, kLoadAddressOffset);
    if (address < base) throw std::runtime_error("invalid room data pointer");
    return kExeHeaderBytes + usize{address - base};
}

void VisitZones(ByteSpan data, usize area, const auto& visit) {
    if (area >= field::kAreaCount) throw std::runtime_error("invalid room directory index");
    const auto start = Pointer(data, kRoomDirectory + area * sizeof(u32));
    const auto end =
        area + 1 == field::kAreaCount ? kRoomDirectory : Pointer(data, kRoomDirectory + (area + 1) * sizeof(u32));
    if (end < start || end > kRoomDirectory || (end - start) % kZoneRowBytes)
        throw std::runtime_error("invalid room directory entry");
    for (usize at = start; at < end; at += kZoneRowBytes) {
        const auto row = Region(data, at, kZoneRowBytes);
        MusicZone zone{};
        zone.start = Vec2{Octet(row, 0), Octet(row, 1)};
        zone.end = Vec2{Octet(row, 2) + 1, Octet(row, kZoneEndYOffset) + 1};
        zone.encounter_rate = Octet(row, kZoneEncounterRateOffset);
        zone.room = Octet(row, kZoneRoomOffset);
        visit(row, std::move(zone));
    }
}

constexpr u32 kActorStopOpcode = 0xFFu;
constexpr u32 kActorControlBase = 0xF0u;
constexpr u32 kFacingMask = 7u;
constexpr u32 kFacingLeftMin = 5u;
constexpr u32 kFamilyShiftBits = 4u;
constexpr u32 kFamilyPanelMin = 10u;
constexpr u32 kFamilyPanelMax = 11u;
constexpr usize kPanelTalkRefOffset = 12u;
constexpr usize kPanelModelOffset = 9u;
constexpr usize kAreaDirEntryBytes = 4u;
constexpr u32 kNoTalkRef = 0xFFFFu;

inline usize HeaderOffset(ByteSpan executable, usize index) {
    return OffsetOf(Region(executable, kAreaDirectoryOffset + index * kAreaDirEntryBytes, kAreaDirEntryBytes), 0u);
}

inline Vec2 ActorCoordinate(ByteSpan row, usize at) noexcept {
    return Vec2{static_cast<f32>(Octet(row, at)) + (Octet(row, at - 1u) ? 0.5f : 0.0f),
                static_cast<f32>(Octet(row, at + 2u)) + (Octet(row, at + 1u) ? 0.5f : 0.0f)};
}

SpawnState WalkActors(ByteSpan module, ByteSpan header, const auto& visit) {
    SpawnState state;
    usize at = OffsetOf(header, 0u);
    if (!at) return state;
    for (;;) {
        const u32 op = Octet(Region(module, at, 1u), 0u);
        if (op == kActorStopOpcode) break;
        if (op < kActorControlBase) {
            const auto row = Region(module, at, field::kActorRecords[op >> kFamilyShiftBits].size);
            visit(at, row, state.guard);
            at += row.size();
        } else {
            const usize size = field::kControlSizes[op - kActorControlBase];
            if (!size) throw std::runtime_error("invalid field condition");
            state.Control(Region(module, at, size));
            at += size;
        }
    }
    if (!state.branches.empty()) throw std::runtime_error("unterminated field condition");
    return state;
}

void DecodePanelActor(FieldMap& area, u32 family, usize offset, ByteSpan row, const FieldGuard& guard);
void DecodeAreaModels(const bof3::assets::formats::EmiArchive& archive, ByteSpan module, ByteSpan header, usize hdr_off,
                      const bof3::assets::formats::WordGrid& stage_texture, Span<const u16> stage_palette,
                      bof3::FieldMap& area, std::vector<field_bake::PanelSource>* panels = nullptr);

void ApplyReward(bof3::Placement& spot, u32 flag, u32 id, u32 category, bool actor) noexcept;
void DecodePortals(bof3::FieldMap& area, ByteSpan module, ByteSpan header);
void DecodeInteractions(bof3::FieldMap& area, ByteSpan module, ByteSpan header);
void DecodeSetupLists(bof3::FieldMap& area, ByteSpan module, ByteSpan header, usize hdr_off);
std::vector<u8> ExtractActorScriptBytes(u32 family, ByteSpan row, ByteSpan module, ByteSpan header, usize hdr_off);

} // namespace bof3::assets::import::actors
