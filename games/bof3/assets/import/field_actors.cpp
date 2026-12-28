#include <bof3/assets/formats/addresses.hpp>

#include "area_sprites.hpp"
#include "field_actors_internal.hpp"
#include "field_conditions.hpp"
#include "field_records.hpp"
#include "field_routes.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace bof3::assets::import {
namespace {

using actors::Big;
using actors::Inside;
using actors::kAreaDirectoryOffset;
using actors::kFieldHeaderBytes;
using actors::kOverlayBase;
using actors::Octet;
using actors::OffsetOf;
using actors::Region;
using bof3::FieldMap;
using bof3::Placement;
using bof3::PlacementKind;

constexpr u32 kNoTalkRef = 0xFFFFu;
constexpr u32 kDirectSpriteFlag = 0x10000u;
constexpr u32 kActorStopOpcode = 0xFFu;
constexpr u32 kActorControlBase = 0xF0u;
constexpr u32 kFacingMask = 7u;
constexpr u32 kFacingLeftMin = 5u;
constexpr u32 kFamilyShiftBits = 4u;
constexpr u32 kFamilyShopInn = 5u;
constexpr u32 kFamilyDirectSprite = 6u;
constexpr u32 kFamilyScriptedSpawn = 7u;
constexpr u32 kFamilyBlocker = 8u;
constexpr u32 kFamilyContainer = 9u;
constexpr u32 kFamilyPanelMin = 10u;
constexpr u32 kFamilyPanelMax = 11u;
constexpr u32 kFamilyUnusedMin = 12u;
constexpr u32 kFamilyUnusedMax = 13u;
constexpr u32 kFamilyProp = 14u;
constexpr usize kPanelTalkRefOffset = 12u;
constexpr usize kPanelModelOffset = 9u;
constexpr usize kShopKindOffset = 16u;
constexpr usize kShopValueOffset = 17u;
constexpr usize kContainerFlagOffset = 8u;
constexpr usize kContainerItemOffset = 9u;
constexpr usize kContainerCategoryOffset = 10u;
constexpr usize kContainerStateOffset = 12u;
constexpr usize kDirectSpritePosOffset = 5u;
constexpr usize kStandardTalkRefRelOffset = 7u;
constexpr usize kAreaDirEntryBytes = 4u;
constexpr usize kDuelPosOffset = 4u;
constexpr usize kDuelActorPosOffset = 6u;
constexpr usize kGarrDuelAreaIndex = 85u;
constexpr usize kSetupListsHeaderOffset = 4u;
constexpr usize kScriptDirHeaderOffset = 16u;
constexpr usize kScriptIndexRowOffset = 16u;
constexpr usize kPtrSizeBytes = 4u;
constexpr u32 kMaxRouteFamily = 4u;
constexpr usize kMaxScriptProgramBytes = 1024u;
constexpr usize kMaxSetupListEntries = 0x1000u;
constexpr usize kMaxSetupChainBytes = 4096u;
constexpr u32 kRouteOpLoop = 0x0bu;
constexpr u32 kRouteOpLabel = 0x0au;
constexpr u32 kRouteOpTurn = 0xc8u;
constexpr u32 kRouteOpHold = 0xe5u;
constexpr usize kRouteTurnBytes = 3u;
constexpr auto kHeaderPointerOffsets =
    std::to_array<usize>({0u, 4u, 8u, 12u, 16u, 20u, 24u, 28u, 32u, 36u, 40u, 44u, 52u, 56u, 60u, 64u});

usize FindTableEnd(ByteSpan module, ByteSpan header, usize start_off, usize hdr_off) noexcept {
    usize limit = module.size();
    if (hdr_off > start_off) limit = std::min(limit, hdr_off);
    for (const usize po : kHeaderPointerOffsets) {
        const u32 addr = core::LoadLe<u32>(header.data() + po);
        if (addr > kOverlayBase + start_off && addr < kOverlayBase + module.size()) {
            limit = std::min(limit, static_cast<usize>(addr - kOverlayBase));
        }
    }
    return limit;
}

std::vector<u8> ExtractSetupChain(ByteSpan module, usize start_off) {
    std::vector<u8> bytes;
    usize at = start_off;
    while (at < module.size() && bytes.size() < kMaxSetupChainBytes) {
        const u32 op = Octet(module, at);
        if (op == kActorStopOpcode) {
            bytes.push_back(static_cast<u8>(op));
            return bytes;
        }
        const usize step = op < kActorControlBase ? field::kActorRecords[op >> kFamilyShiftBits].size
                                                  : field::kControlSizes[op - kActorControlBase];
        if (step == 0u || at + step > module.size() || bytes.size() + step > kMaxSetupChainBytes) return {};
        for (usize i = 0u; i < step; ++i) bytes.push_back(static_cast<u8>(Octet(module, at + i)));
        at += step;
    }
    return {};
}

void DecodeSetupLists(FieldMap& area, ByteSpan module, ByteSpan header, usize hdr_off) {
    const usize list_off = OffsetOf(header, kSetupListsHeaderOffset);
    if (list_off == 0u || list_off + kPtrSizeBytes > module.size()) return;
    usize table_end = FindTableEnd(module, header, list_off, hdr_off);
    usize last_non_empty = 0u;
    bool any_non_empty = false;
    for (usize slot = 0u; slot < kMaxSetupListEntries && list_off + (slot + 1u) * kPtrSizeBytes <= table_end; ++slot) {
        const u32 raw_ptr = core::LoadLe<u32>(module.data() + list_off + slot * kPtrSizeBytes);
        if (raw_ptr == 0u) {
            area.setup_lists.emplace_back();
            continue;
        }
        if (raw_ptr < kOverlayBase || raw_ptr - kOverlayBase >= module.size()) break;
        const auto chain_off = static_cast<usize>(raw_ptr - kOverlayBase);
        if (chain_off > list_off) table_end = std::min(table_end, chain_off);
        auto chain = ExtractSetupChain(module, chain_off);
        if (chain.empty()) break;
        last_non_empty = slot;
        any_non_empty = true;
        area.setup_lists.push_back(std::move(chain));
    }
    if (!any_non_empty) {
        area.setup_lists.clear();
    } else if (last_non_empty + 1u < area.setup_lists.size()) {
        area.setup_lists.resize(last_non_empty + 1u);
    }
}

Opt<usize> NextScriptBoundary(ByteSpan module, ByteSpan header, usize hdr_off, usize dir_off, usize prog_off) noexcept {
    usize limit = FindTableEnd(module, header, prog_off, hdr_off);
    const usize dir_end = FindTableEnd(module, header, dir_off, hdr_off);
    for (usize off = dir_off; off + kPtrSizeBytes <= dir_end; off += kPtrSizeBytes) {
        const u32 raw_ptr = core::LoadLe<u32>(module.data() + off);
        if (raw_ptr <= kOverlayBase) continue;
        const auto target = static_cast<usize>(raw_ptr - kOverlayBase);
        if (target > prog_off && target < module.size()) limit = std::min(limit, target);
    }
    return limit > prog_off ? Opt<usize>{limit} : std::nullopt;
}

void CopyScriptSlice(ByteSpan module, usize prog_off, usize max_end, bool unbounded_tail, std::vector<u8>& bytes) {
    bytes.reserve(max_end - prog_off);
    if (!unbounded_tail) {
        for (usize at = prog_off; at < max_end; ++at) bytes.push_back(static_cast<u8>(Octet(module, at)));
        return;
    }
    for (usize at = prog_off; at < max_end;) {
        const u32 op = Octet(module, at);
        bytes.push_back(static_cast<u8>(op));
        if (op == kRouteOpLoop || op == kRouteOpHold || op == kActorStopOpcode) return;
        usize extra = 0u;
        if (op == kRouteOpLabel) {
            extra = 1u;
        } else if (op == kRouteOpTurn) {
            extra = kRouteTurnBytes - 1u;
        }
        for (usize k = 1u; k <= extra && at + k < max_end; ++k) {
            bytes.push_back(static_cast<u8>(Octet(module, at + k)));
        }
        at += 1u + extra;
    }
}

std::vector<u8> ExtractActorScriptBytes(u32 family, ByteSpan row, ByteSpan module, ByteSpan header, usize hdr_off) {
    if (family == 1u || family > kMaxRouteFamily || row.size() <= kScriptIndexRowOffset) return {};
    const usize dir_off = OffsetOf(header, kScriptDirHeaderOffset);
    if (dir_off == 0u) return {};
    const usize entry_off = dir_off + kPtrSizeBytes * Octet(row, kScriptIndexRowOffset);
    if (entry_off + kPtrSizeBytes > module.size()) return {};
    const u32 prog_addr = core::LoadLe<u32>(module.data() + entry_off);
    if (prog_addr < kOverlayBase || prog_addr - kOverlayBase >= module.size()) return {};
    const auto prog_off = static_cast<usize>(prog_addr - kOverlayBase);
    const auto end_opt = NextScriptBoundary(module, header, hdr_off, dir_off, prog_off);
    if (!end_opt) return {};
    const usize max_end = std::min(*end_opt, prog_off + kMaxScriptProgramBytes);
    std::vector<u8> bytes;
    // Copy the bounded directory slice; when there is no subsequent pointer boundary, stop at terminal opcodes.
    CopyScriptSlice(module, prog_off, max_end, *end_opt == module.size(), bytes);
    return bytes;
}

Vec2 ActorCoordinate(ByteSpan row, usize at) noexcept {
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

bool OverlapsWarp(const FieldMap& area, Vec2 pos) noexcept {
    return std::ranges::any_of(area.placements, [&](const Placement& placement) {
        return placement.kind == PlacementKind::Warp &&
               std::abs(pos.x - placement.position.x) <= placement.half_extent.x + 0.5f &&
               std::abs(pos.y - placement.position.y) <= placement.half_extent.y + 0.5f;
    });
}

void DecodePanelActor(FieldMap& area, u32 family, usize offset, ByteSpan row, const FieldGuard& guard) {
    // Def-row actors reference area-defined 3D PanelPiece models rather than 2D AreaSprites entries.
    const Vec2 pos = ActorCoordinate(row, 2u);
    if (!Inside(area, pos) || pos == Vec2{}) return;
    const u16 talk_ref = Big(row, kPanelTalkRefOffset);
    Placement prop{};
    prop.position = pos;
    prop.id = static_cast<u32>(offset);
    prop.guard = guard;
    prop.value = Octet(row, kPanelModelOffset);
    prop.direction = static_cast<u8>(Octet(row, 0u) & kFacingMask);
    prop.facing_left = prop.direction >= kFacingLeftMin;
    if (prop.value < area.models.size() && !area.models[prop.value].quads.empty()) prop.model_index = prop.value;
    const bool talks = talk_ref != kNoTalkRef;
    prop.talk_ref = talk_ref;
    if (family == kFamilyPanelMax && !talks && !prop.model_index) return;
    prop.kind = talks ? PlacementKind::Actor : PlacementKind::Decoration;
    area.placements.push_back(std::move(prop));
}

void DecodePropActor(FieldMap& area, usize offset, ByteSpan row, const FieldGuard& guard) {
    // Family 14 (Actor_Create) stages non-speaking scene props and effect anchors.
    constexpr usize kPropPosOffset = 3u;
    const Vec2 pos = ActorCoordinate(row, kPropPosOffset);
    if (!Inside(area, pos) || pos == Vec2{}) return;
    Placement prop{};
    prop.kind = PlacementKind::Decoration;
    prop.position = pos;
    prop.id = static_cast<u32>(offset);
    prop.guard = guard;
    prop.value = Octet(row, 1u);
    prop.facing_left = (Octet(row, 0u) & kFacingMask) >= kFacingLeftMin;
    area.placements.push_back(std::move(prop));
}

void DecodeDirectSpriteActor(FieldMap& area, usize offset, ByteSpan row, const FieldGuard& guard) {
    const u16 talk_ref = Big(row, kPanelTalkRefOffset);
    const Vec2 pos = ActorCoordinate(row, kDirectSpritePosOffset);
    if (talk_ref == kNoTalkRef || !Inside(area, pos) || pos == Vec2{}) return;
    Placement npc{};
    npc.kind = PlacementKind::Actor;
    npc.position = pos;
    npc.id = static_cast<u32>(offset);
    npc.guard = guard;
    npc.sprite = kDirectSpriteFlag | Octet(row, 1u);
    npc.facing_left = (Octet(row, 0u) & kFacingMask) >= kFacingLeftMin;
    npc.talk_ref = talk_ref;
    area.placements.push_back(std::move(npc));
}

void ApplyActorRole(const FieldMap& area, u32 family, ByteSpan row, Placement& npc) noexcept {
    // Family 8 (Actor_SpawnBlocker) stamps solid walkmesh cells unless overlapping a doorway warp trigger.
    if (family == kFamilyBlocker && npc.kind == PlacementKind::Decoration && !OverlapsWarp(area, npc.position)) {
        npc.blocks_walk = true;
    }
    if (family == kFamilyShopInn) {
        if (Octet(row, kShopKindOffset) == 0u) npc.kind = PlacementKind::Shop;
        if (Octet(row, kShopKindOffset) == 1u) npc.kind = PlacementKind::Inn;
        npc.value = Octet(row, kShopValueOffset);
    }
}

void ApplyActorSprites(u32 family, u16 id, ByteSpan row, const AreaSprites& sprites, Placement& npc) {
    const bool alternate = sprites.Available(id, 1u);
    if (family == kFamilyContainer) {
        actors::ApplyReward(npc, Octet(row, kContainerFlagOffset), Octet(row, kContainerItemOffset),
                            Octet(row, kContainerCategoryOffset), true);
        // GAME + 0x11e70 hides collected loose items and switches containers to pose 1.
        if (!(Octet(row, kContainerStateOffset) & 1u) && alternate) npc.opened = sprites.Render(id, 1u, true);
    }
    const auto pose = family != kFamilyContainer && alternate ? 1u : 0u;
    if (sprites.Available(id, pose)) npc.image = sprites.Render(id, pose, true);
}

void DecodeStandardActor(FieldMap& area, u32 family, ByteSpan module, usize offset, ByteSpan row,
                         const FieldGuard& guard, ByteSpan header, usize hdr_off, ByteSpan executable,
                         const AreaSprites& sprites) {
    const usize x = field::kActorRecords[family].position + 1u;
    Placement npc{};
    npc.position = ActorCoordinate(row, x);
    if (!Inside(area, npc.position) || npc.position == Vec2{}) return;
    npc.id = static_cast<u32>(offset);
    npc.guard = guard;
    const auto id = Big(row, 1u);
    npc.sprite = id;
    npc.facing_left = (Octet(row, 0u) & kFacingMask) >= kFacingLeftMin;
    const u16 talk_ref =
        family < kFamilyBlocker ? Big(row, x + kStandardTalkRefRelOffset) : static_cast<u16>(kNoTalkRef);
    npc.talk_ref = talk_ref;
    npc.kind = talk_ref != kNoTalkRef ? PlacementKind::Actor : PlacementKind::Decoration;
    ApplyActorRole(area, family, row, npc);
    ApplyActorSprites(family, id, row, sprites, npc);
    DecodeRoute(npc, row, module, header, executable);
    npc.script_program = ExtractActorScriptBytes(family, row, module, header, hdr_off);
    if (!npc.waypoints.empty() && sprites.Available(id, 1u)) npc.motion = sprites.Animation(id, 1u);
    area.placements.push_back(std::move(npc));
}

void Actor(FieldMap& area, ByteSpan module, usize offset, ByteSpan row, const FieldGuard& guard, ByteSpan header,
           usize hdr_off, ByteSpan executable, const AreaSprites& sprites) {
    const auto family = Octet(module, offset) >> kFamilyShiftBits;
    if (family == kFamilyUnusedMin || family == kFamilyUnusedMax || family > kFamilyProp) return;
    if (family == kFamilyPanelMin || family == kFamilyPanelMax) {
        DecodePanelActor(area, family, offset, row, guard);
    } else if (family == kFamilyProp) {
        DecodePropActor(area, offset, row, guard);
    } else if (family == kFamilyDirectSprite) {
        DecodeDirectSpriteActor(area, offset, row, guard);
    } else {
        DecodeStandardActor(area, family, module, offset, row, guard, header, hdr_off, executable, sprites);
    }
}

usize HeaderOffset(ByteSpan executable, usize index) {
    return OffsetOf(Region(executable, kAreaDirectoryOffset + index * kAreaDirEntryBytes, kAreaDirEntryBytes), 0u);
}

ByteSpan FieldHeader(ByteSpan module, ByteSpan executable, usize index) {
    return Region(module, HeaderOffset(executable, index), kFieldHeaderBytes);
}

} // namespace

std::array<Opt<u16>, kMaxScriptedActors> ScriptedActors(const bof3::assets::formats::EmiArchive& archive,
                                                        ByteSpan executable, usize index) {
    std::array<Opt<u16>, kMaxScriptedActors> result{};
    const auto module = Entry(archive, kOverlayBase);
    Opt<u32> duel_position;
    WalkActors(module, FieldHeader(module, executable, index), [&](usize, ByteSpan row, const FieldGuard&) {
        const auto family = Octet(row, 0u) >> kFamilyShiftBits;
        // The Garr duel replaces the party sprite at the same coordinates with a local battle actor.
        if (index == kGarrDuelAreaIndex && family == kFamilyDirectSprite && Octet(row, 1u) == 2u) {
            duel_position = core::LoadLe<u32>(row.data() + kDuelPosOffset);
        }
        if (family == 0u && duel_position && *duel_position == core::LoadLe<u32>(row.data() + kDuelActorPosOffset)) {
            result[0] = Big(row, 1u);
        }
        if (family != kFamilyScriptedSpawn) return;
        const auto slot = Octet(row, kShopKindOffset);
        if (slot < result.size() && !result[slot]) result[slot] = Big(row, 1u);
    });
    return result;
}

void DecodeFieldActors(const bof3::assets::formats::EmiArchive& archive, ByteSpan executable, usize index,
                       const bof3::assets::formats::WordGrid& stage_texture, Span<const u16> stage_palette,
                       FieldMap& area) {
    const auto module = Entry(archive, kOverlayBase);
    const usize hdr_off = HeaderOffset(executable, index);
    const auto header = Region(module, hdr_off, kFieldHeaderBytes);
    actors::DecodeAreaModels(archive, module, header, hdr_off, stage_texture, stage_palette, area);
    actors::DecodePortals(area, module, header);
    actors::DecodeInteractions(area, module, header);
    const AreaSprites sprites(archive);
    const auto state = WalkActors(module, header, [&](usize at, ByteSpan row, const FieldGuard& guard) {
        Actor(area, module, at, row, guard, header, hdr_off, executable, sprites);
    });
    DecodeSetupLists(area, module, header, hdr_off);
    area.initial_chapter = state.chapter.value_or(1u);
    area.last_room = state.last_room;
}

void ConnectFieldEntrances(std::vector<FieldMap>& areas) {
    std::vector<Opt<Vec2>> arrivals(areas.size());
    for (usize source = 0; source < areas.size(); ++source) {
        std::erase_if(areas[source].placements, [&](const Placement& p) {
            if (p.kind != PlacementKind::Warp || p.return_to_previous) return false;
            if (p.value >= areas.size() || !Inside(areas[p.value], p.destination)) return true;
            if (p.value != source && !arrivals[p.value]) arrivals[p.value] = p.destination;
            return false;
        });
    }
    for (usize i = 0; i < areas.size(); ++i) {
        if (!arrivals[i]) continue;
        Placement entrance{};
        entrance.kind = PlacementKind::Entrance;
        entrance.position = *arrivals[i];
        areas[i].placements.push_back(std::move(entrance));
    }
}

namespace {

struct RouteDecoderState {
    Vec2 pos{};
    std::vector<Vec2> path;
    u32 pause_ticks = 0;
    u32 pause_stops = 0;
    bool in_pause_run = false;
    bool saw_turn_or_wait = false;
};

constexpr u32 kRouteOpMoveMin = 0x10u;
constexpr u32 kRouteOpWaitMin = 0x50u;
constexpr u32 kRouteOpWaitMax = 0x5fu;
constexpr u32 kRouteOpFaceMin = 0x60u;
constexpr u32 kRouteOpFaceMax = 0x66u;
constexpr u32 kRouteOpTurnParty = 0xceu;
constexpr u32 kRouteOpEnd = 0xffu;
constexpr usize kDirectionEntryBytes = 8u;
constexpr usize kDirectionYOffset = 4u;
constexpr f32 kFixedPointScale = 65536.0f;
constexpr f32 kRouteTicksPerSecond = 30.0f;
constexpr f32 kRouteSpeedDivisor = 32.0f;
constexpr f32 kDefaultPauseSeconds = 0.25f;
constexpr usize kActorSpeedByteOffset = 11u;
constexpr usize kRouteDirectoryEntryBytes = 4u;

bool StepRouteNonMove(ByteSpan stream, usize& pc, u32 op, RouteDecoderState& state) noexcept {
    if (op == kRouteOpLabel) {
        if (pc + 1u >= stream.size()) return false;
        pc += 2u;
        return true;
    }
    if (op >= kRouteOpWaitMin && op <= kRouteOpWaitMax) {
        const u32 ticks = op & 0xfu;
        if (ticks > 0u) {
            if (!state.in_pause_run) {
                ++state.pause_stops;
                state.in_pause_run = true;
            }
            state.pause_ticks += ticks;
            state.saw_turn_or_wait = true;
        }
        ++pc;
        return true;
    }
    if ((op >= kRouteOpFaceMin && op <= kRouteOpFaceMax) || op == kRouteOpTurnParty) {
        state.saw_turn_or_wait = true;
        ++pc;
        return true;
    }
    if (op == kRouteOpTurn) {
        if (pc + 2u >= stream.size()) return false;
        state.saw_turn_or_wait = true;
        pc += kRouteTurnBytes;
        return true;
    }
    return false;
}

bool StepRouteMove(ByteSpan executable, usize directions_offset, u32 op, RouteDecoderState& state) noexcept {
    const u32 steps = op & 7u;
    if (!steps) {
        state.saw_turn_or_wait = true;
        return true;
    }
    state.in_pause_run = false;
    const auto direction = (op - kRouteOpMoveMin) >> 3u;
    constexpr u32 kDirectionCount = 8u;
    if (direction >= kDirectionCount) return false;
    const usize entry_offset = directions_offset + kDirectionEntryBytes * static_cast<usize>(direction);
    if (entry_offset > executable.size() || executable.size() - entry_offset < kDirectionEntryBytes) {
        return false;
    }
    const auto* delta = executable.data() + entry_offset;
    const i32 ticks = (direction == 2u || direction == 6u) ? 32 : 16;
    const auto axis = [&](usize offset) {
        const auto displacement = std::bit_cast<i32>(core::LoadLe<u32>(delta + offset));
        return static_cast<f32>(displacement) * static_cast<f32>(ticks) / kFixedPointScale;
    };
    state.pos += Vec2{axis(0u), axis(kDirectionYOffset)} * static_cast<f32>(steps);
    state.path.push_back(state.pos);
    return true;
}

void CommitRoute(Placement& npc, u32 speed, bool loops, RouteDecoderState& state) {
    if (state.path.empty() || (loops && state.pos != npc.position)) return;
    npc.waypoints = std::move(state.path);
    npc.route_loops = loops;
    npc.speed = static_cast<f32>(speed) * (kRouteTicksPerSecond / kRouteSpeedDivisor);
    if (state.saw_turn_or_wait) {
        npc.paces = true;
        npc.pause_seconds = state.pause_stops > 0u ? static_cast<f32>(state.pause_ticks) /
                                                         (kRouteTicksPerSecond * static_cast<f32>(state.pause_stops))
                                                   : kDefaultPauseSeconds;
    }
}

Opt<usize> ResolveRouteProgram(ByteSpan row, ByteSpan module, ByteSpan header) noexcept {
    using core::LoadLe;
    constexpr usize kRouteIndexRowOffset = 16u;
    constexpr usize kRouteDirHeaderOffset = 16u;
    if (row.size() <= kRouteIndexRowOffset || header.size() < kRouteDirHeaderOffset + kRouteDirectoryEntryBytes) {
        return std::nullopt;
    }
    const auto family = std::to_integer<u32>(row[0]) >> 4u;
    if (family == 1u || family > kMaxRouteFamily || row[kActorSpeedByteOffset] == byte{}) return std::nullopt;
    const auto directory = LoadLe<u32>(header.data() + kRouteDirHeaderOffset);
    constexpr u32 kBase = bof3::assets::formats::kUsaAddresses.modules[6];
    if (directory < kBase) return std::nullopt;
    const usize entry = static_cast<usize>(directory - kBase) +
                        kRouteDirectoryEntryBytes * std::to_integer<usize>(row[kRouteIndexRowOffset]);
    if (entry > module.size() || module.size() - entry < kRouteDirectoryEntryBytes) return std::nullopt;
    const u32 raw_program = LoadLe<u32>(module.data() + entry);
    if (raw_program < kBase) return std::nullopt;
    const auto program = static_cast<usize>(raw_program - kBase);
    if (program >= module.size()) return std::nullopt;
    return program;
}

} // namespace

void DecodeRoute(Placement& npc, ByteSpan row, ByteSpan module, ByteSpan header, ByteSpan executable) {
    const auto program = ResolveRouteProgram(row, module, header);
    if (!program) return;

    constexpr usize kSpeedsOffset = 0xebbd4u;
    constexpr usize kDirectionsOffset = 0xebac0u;
    const usize speed_index = kSpeedsOffset + std::to_integer<usize>(row[kActorSpeedByteOffset]);
    if (speed_index >= executable.size()) throw std::runtime_error("truncated NPC speed table");
    const auto speed = std::to_integer<u32>(executable[speed_index]);
    if (!speed) return;

    RouteDecoderState state{};
    state.pos = npc.position;
    const auto stream = module.subspan(*program);
    for (usize pc = 0; pc < stream.size();) {
        const auto op = std::to_integer<u32>(stream[pc]);
        if (op == kRouteOpLoop || op == kRouteOpEnd || op == kRouteOpHold) {
            CommitRoute(npc, speed, op == kRouteOpLoop, state);
            return;
        }
        if (StepRouteNonMove(stream, pc, op, state)) continue;
        if (op < kRouteOpMoveMin || op >= kRouteOpWaitMin) return;
        ++pc;
        if (!StepRouteMove(executable, kDirectionsOffset, op, state)) return;
    }
}

} // namespace bof3::assets::import
