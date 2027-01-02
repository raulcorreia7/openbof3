#include <bof3/assets/formats/addresses.hpp>

#include "field_actors_internal.hpp"
#include "field_records.hpp"
#include "field_routes.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <stdexcept>
#include <utility>

namespace bof3::assets::import {
namespace {

using actors::kOverlayBase;
using actors::Octet;
using bof3::FieldMap;
using bof3::Placement;

constexpr u32 kActorStopOpcode = 0xFFu;
constexpr u32 kActorControlBase = 0xF0u;
constexpr u32 kFamilyShiftBits = 4u;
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
constexpr u32 kRouteOpMoveMin = 0x10u;
constexpr u32 kRouteOpWaitMin = 0x50u;
constexpr u32 kRouteOpWaitMax = 0x5fu;
constexpr u32 kRouteOpFaceMin = 0x60u;
constexpr u32 kRouteOpFaceMax = 0x66u;
constexpr u32 kRouteOpTurn = 0xc8u;
constexpr u32 kRouteOpTurnParty = 0xceu;
constexpr u32 kRouteOpHold = 0xe5u;
constexpr u32 kRouteOpEnd = 0xffu;
constexpr usize kRouteTurnBytes = 3u;
constexpr usize kDirectionEntryBytes = 8u;
constexpr usize kDirectionYOffset = 4u;
constexpr f32 kFixedPointScale = 65536.0f;
constexpr f32 kRouteTicksPerSecond = 30.0f;
constexpr f32 kRouteSpeedDivisor = 32.0f;
constexpr f32 kDefaultPauseSeconds = 0.25f;
constexpr usize kActorSpeedByteOffset = 11u;
constexpr usize kRouteDirectoryEntryBytes = 4u;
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

struct RouteDecoderState {
    Vec2 pos{};
    std::vector<Vec2> path;
    u32 pause_ticks = 0;
    u32 pause_stops = 0;
    bool in_pause_run = false;
    bool saw_turn_or_wait = false;
};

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
    if (row.size() <= kScriptIndexRowOffset || header.size() < kScriptDirHeaderOffset + kRouteDirectoryEntryBytes) {
        return std::nullopt;
    }
    const auto family = std::to_integer<u32>(row[0]) >> 4u;
    if (family == 1u || family > kMaxRouteFamily || row[kActorSpeedByteOffset] == byte{}) return std::nullopt;
    const auto directory = LoadLe<u32>(header.data() + kScriptDirHeaderOffset);
    if (directory < kOverlayBase) return std::nullopt;
    const usize entry = static_cast<usize>(directory - kOverlayBase) +
                        kRouteDirectoryEntryBytes * std::to_integer<usize>(row[kScriptIndexRowOffset]);
    if (entry > module.size() || module.size() - entry < kRouteDirectoryEntryBytes) return std::nullopt;
    const u32 raw_program = LoadLe<u32>(module.data() + entry);
    if (raw_program < kOverlayBase) return std::nullopt;
    const auto program = static_cast<usize>(raw_program - kOverlayBase);
    if (program >= module.size()) return std::nullopt;
    return program;
}

Opt<FieldRoutePoint> AttachmentOffset(ByteSpan module, ByteSpan header, ByteSpan row) {
    constexpr usize kRoutePointsHeaderOffset = 12u;
    constexpr u32 kAttached = 2u;
    constexpr u32 kAttachedFixed = 5u;
    constexpr usize kPointSize = 3u * sizeof(i16);
    const auto family = Octet(row, 0u) >> kFamilyShiftBits;
    if (family != kAttached && family != kAttachedFixed) return {};
    const auto table = core::LoadLe<u32>(header.data() + kRoutePointsHeaderOffset);
    if (table < kOverlayBase) return {};
    const auto at = usize{table - kOverlayBase} + std::to_integer<usize>(row.back()) * kPointSize;
    if (at + kPointSize > module.size()) return {};
    return FieldRoutePoint{
        static_cast<i16>(actors::Little(module, at)),
        static_cast<i16>(actors::Little(module, at + sizeof(i16))),
        static_cast<i16>(actors::Little(module, at + 2u * sizeof(i16))),
    };
}

using SpawnActors = std::array<Opt<u16>, formats::kEncounterEnemySlots>;
constexpr u32 kFamilyDirectSprite = 6u;
constexpr u32 kFamilyScriptedSpawn = 7u;
constexpr usize kSpawnSlotOffset = 16u;
constexpr usize kDuelPosOffset = 4u;
constexpr usize kDuelActorPosOffset = 6u;
constexpr usize kGarrDuelAreaIndex = 85u;
constexpr u32 kByteBits = 8u;
constexpr u16 kNoActorId = 0xffffu;
constexpr u8 kEmptySlot = 255u;
constexpr usize kScriptFlagOffset = 3u;
constexpr u16 kVariantReadyEnemyId = 1125u;
constexpr u16 kDragonLordEnemyId = 425u;
constexpr u32 kDragonLordEventOffset = 0x28d4u;
constexpr u32 kDragonLordSignature = 0xa10bda52u;
constexpr byte kDragonLordOpcode{0xcb};
constexpr usize kDragonLordMinExtra = 7u;
constexpr usize kDragonLordOpcodeOffset = 4u;
constexpr usize kDragonLordActorOffset = 5u;

SpawnActors ScriptedActors(const formats::EmiArchive& archive, ByteSpan executable, usize index) {
    SpawnActors result{};
    if (executable.empty() || index >= field::kAreaCount) return result;
    const auto module = formats::Entry(archive, kOverlayBase);
    const auto header = actors::Region(module, actors::HeaderOffset(executable, index), actors::kFieldHeaderBytes);
    Opt<u32> duel_position;
    actors::WalkActors(module, header, [&](usize, ByteSpan row, const FieldGuard&) {
        const auto family = Octet(row, 0u) >> kFamilyShiftBits;
        // The Garr duel replaces the party sprite at the same coordinates with a local battle actor.
        if (index == kGarrDuelAreaIndex && family == kFamilyDirectSprite && Octet(row, 1u) == 2u) {
            duel_position = core::LoadLe<u32>(row.data() + kDuelPosOffset);
        }
        if (family == 0u && duel_position && *duel_position == core::LoadLe<u32>(row.data() + kDuelActorPosOffset)) {
            result[0] = actors::Big(row, 1u);
        }
        if (family != kFamilyScriptedSpawn) return;
        const auto slot = Octet(row, kSpawnSlotOffset);
        if (slot < result.size() && !result[slot]) result[slot] = actors::Big(row, 1u);
    });
    return result;
}

Opt<u16> ActorId(const formats::EncounterBlock& block, usize local, const SpawnActors& spawns) {
    // At 0x16 ordinary opponents reference an actor in this area's script.
    const auto& enemy = block.enemies.at(local);
    const auto id = static_cast<u16>(enemy.unknown_15[1] | (u32{enemy.unknown_15[2]} << kByteBits));
    if (id != kNoActorId) return id;

    // Scripted fights store formation positions on the spawn rows. Read the
    // uncompressed encounter slots because leading 0xff gaps are significant.
    for (const auto& group : block.encounters) {
        if (group.rate) continue;
        for (usize i = 0; i < group.enemies.size(); ++i)
            if (group.enemies[i] == local && spawns[i]) return spawns[i];
    }
    // Both halves of the paired Ammonite use the same event handler and actor.
    for (const auto& group : block.encounters) {
        if (group.rate) continue;
        for (usize i = 0; i < group.enemies.size(); ++i) {
            const auto other = group.enemies[i];
            if (other != kEmptySlot && spawns[i] &&
                block.enemies.at(other).unknown_81[kScriptFlagOffset] == enemy.unknown_81[kScriptFlagOffset])
                return spawns[i];
        }
    }
    return std::nullopt;
}

// AREA172 selects Teepo and changes his sprite before the fight.
u16 DragonLordActor(const formats::EmiArchive& archive) {
    const auto module = FindEntry(archive, formats::kUsaAddresses.modules[6]);
    if (module.size() < kDragonLordEventOffset + kDragonLordMinExtra ||
        core::ReadBe<u32>(module, kDragonLordEventOffset) != kDragonLordSignature ||
        module[kDragonLordEventOffset + kDragonLordOpcodeOffset] != kDragonLordOpcode) {
        throw std::runtime_error("invalid Dragon Lord transformation");
    }
    return core::LoadBe<u16>(module.data() + kDragonLordEventOffset + kDragonLordActorOffset);
}

} // namespace

EnemySpritesBySlot ResolveEnemySprites(const formats::EncounterBlock& block, const formats::EmiArchive& archive,
                                       ByteSpan executable, usize area) {
    const auto spawns = ScriptedActors(archive, executable, area);
    EnemySpritesBySlot result{};
    for (usize local = 0u; local < block.enemies.size(); ++local) {
        const auto& enemy = block.enemies[local];
        if (!enemy.hp) continue;
        const auto actor =
            enemy.id == kDragonLordEnemyId ? Opt<u16>{DragonLordActor(archive)} : ActorId(block, local, spawns);
        if (!actor) continue;
        const bool variant = enemy.id == kVariantReadyEnemyId;
        result[local] = EnemySpriteBinding{enemy.id, *actor, static_cast<u16>(variant),
                                           enemy.unknown_15[1] != kEmptySlot || variant};
    }
    return result;
}

namespace actors {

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

std::vector<u8> ExtractActorScriptBytes(u32 family, ByteSpan row, ByteSpan module, ByteSpan header, usize hdr_off) {
    constexpr usize kPanelScriptIndexOffset = 10u;
    const bool panel = family == kFamilyPanelMin || family == kFamilyPanelMax;
    if (!panel && (family == 1u || family > kMaxRouteFamily)) return {};
    const usize index_offset = panel ? kPanelScriptIndexOffset : kScriptIndexRowOffset;
    if (row.size() <= index_offset) return {};
    const usize dir_off = OffsetOf(header, kScriptDirHeaderOffset);
    if (dir_off == 0u) return {};
    const usize entry_off = dir_off + kPtrSizeBytes * Octet(row, index_offset);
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

} // namespace actors

std::vector<FieldSetupRow> FieldSetupRows(const formats::EmiArchive& archive, ByteSpan executable, usize index) {
    std::vector<FieldSetupRow> rows;
    const auto module = formats::FindEntry(archive, kOverlayBase, 0u);
    if (module.empty() || executable.empty()) return rows;
    const auto header_offset = actors::HeaderOffset(executable, index);
    const auto header = actors::Region(module, header_offset, actors::kFieldHeaderBytes);
    actors::WalkActors(module, header, [&](usize, ByteSpan row, const FieldGuard& guard) {
        Span<const u8> route;
        // Never allow a live route to run into the next actor's program. Family four stores an action.
        if ((Octet(row, 0u) >> kFamilyShiftBits) < kMaxRouteFamily) {
            if (const auto start = ResolveRouteProgram(row, module, header)) {
                const auto directory = actors::OffsetOf(header, kScriptDirHeaderOffset);
                const auto end = NextScriptBoundary(module, header, header_offset, directory, *start);
                if (end)
                    route = {reinterpret_cast<const u8*>(module.data() + *start),
                             std::min(*end - *start, kMaxScriptProgramBytes)};
            }
        }
        rows.push_back({
            {reinterpret_cast<const u8*>(row.data()), row.size()},
            guard,
            route,
            AttachmentOffset(module, header, row),
        });
    });
    return rows;
}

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
