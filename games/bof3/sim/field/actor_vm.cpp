#include <bof3/sim/field/actor_vm.hpp>

#include <algorithm>
#include <cstdlib>

namespace bof3::sim_field {
namespace {

constexpr u8 kSetupCtrlIf = 0xF0u;
constexpr u8 kSetupCtrlIfNot = 0xF1u;
constexpr u8 kSetupCtrlIfChain = 0xF4u;
constexpr u8 kSetupCtrlChainEnd = 0xF5u;
constexpr u8 kSetupCtrlChainElseIf = 0xF6u;
constexpr u8 kSetupCtrlChainElse = 0xF7u;
constexpr u8 kSetupCtrlChainBranchEnd = 0xF8u;
constexpr u8 kSetupCtrlSetScenarioIdByte = 0xF9u;
constexpr u8 kSetupCtrlSetScenarioId = 0xFAu;
constexpr u8 kSetupCtrlBlockElse = 0xFDu;
constexpr u8 kSetupCtrlBlockEnd = 0xFEu;
constexpr u8 kSetupCtrlStreamEnd = 0xFFu;
constexpr u16 kLabelFlag = 0x4000u;

// Exact 256-entry retail actor script opcode length table matching s_ActorScriptLengths[256].
constexpr std::array<u8, 256u> kActorScriptLengths{{
    0x00u, 0x03u, 0x03u, 0x02u, 0x07u, 0x07u, 0x07u, 0x07u, 0x07u, 0x07u, 0x02u, 0x01u, 0x02u, 0x05u, 0x04u, 0x04u,
    0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u,
    0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u,
    0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u,
    0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u,
    0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u,
    0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x01u, 0x01u, 0x01u, 0x01u, 0x03u, 0x01u, 0x02u, 0x01u, 0x01u, 0x03u, 0x03u, 0x01u, 0x02u, 0x00u, 0x00u, 0x00u,
    0x03u, 0x03u, 0x03u, 0x03u, 0x03u, 0x03u, 0x00u, 0x00u, 0x03u, 0x03u, 0x03u, 0x03u, 0x03u, 0x03u, 0x00u, 0x01u,
    0x02u, 0x02u, 0x01u, 0x01u, 0x02u, 0x02u, 0x01u, 0x01u, 0x02u, 0x02u, 0x01u, 0x01u, 0x02u, 0x02u, 0x01u, 0x01u,
    0x02u, 0x02u, 0x02u, 0x02u, 0x02u, 0x02u, 0x00u, 0x00u, 0x04u, 0x03u, 0x05u, 0x05u, 0x05u, 0x04u, 0x02u, 0x00u,
    0x05u, 0x05u, 0x04u, 0x06u, 0x06u, 0x02u, 0x04u, 0x0Bu, 0x03u, 0x02u, 0x02u, 0x05u, 0x01u, 0x01u, 0x01u, 0x00u,
    0x01u, 0x05u, 0x01u, 0x01u, 0x08u, 0x01u, 0x01u, 0x02u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u, 0x02u, 0x01u,
    0x02u, 0x03u, 0x03u, 0x02u, 0x01u, 0x01u, 0x01u, 0x02u, 0x02u, 0x09u, 0x05u, 0x01u, 0x01u, 0x01u, 0x01u, 0x01u,
    0x01u, 0x01u, 0x03u, 0x05u, 0x04u, 0x01u, 0x02u, 0x07u, 0x02u, 0x03u, 0x05u, 0x01u, 0x01u, 0x01u, 0x03u, 0x01u,
}};

constexpr std::array<std::array<u8, 11u>, 3u> kTalkMessageIds{{
    {0x53u, 0u, 0u, 0x5Bu, 0x6Cu, 0u, 0u, 0u, 0u, 0u, 0u},
    {0x54u, 0u, 0u, 0x5Cu, 0x6Du, 0u, 0u, 0u, 0u, 0u, 0u},
    {0x55u, 0u, 0u, 0x5Du, 0x6Eu, 0u, 0u, 0u, 0u, 0u, 0u},
}};

[[nodiscard]] constexpr i32 DivSafe(i32 num, i32 den) noexcept {
    return den != 0 ? num / den : 0;
}

[[nodiscard]] constexpr u8 Arg8(Span<const u8> bc, usize cur, usize off) noexcept {
    return cur + off < bc.size() ? bc[cur + off] : 0u;
}

[[nodiscard]] constexpr u16 Arg16(Span<const u8> bc, usize cur, usize off) noexcept {
    return static_cast<u16>((static_cast<u16>(Arg8(bc, cur, off)) << 8u) | Arg8(bc, cur, off + 1u));
}

[[nodiscard]] constexpr i32 Pack24(Span<const u8> bc, usize cur, usize off) noexcept {
    const i32 hi = static_cast<i32>(static_cast<i8>(Arg8(bc, cur, off)));
    const i32 lo = static_cast<i32>(Arg8(bc, cur, off + 1u));
    return (hi << 16) | (lo << 8);
}

[[nodiscard]] constexpr i32 ToFixedCoord(u8 tile, u8 half) noexcept {
    return (static_cast<i32>(tile) << kCoordShift) | (half != 0u ? static_cast<i32>(kCoordHalf) : 0);
}

void MarkBlockerCells(FieldMapGrid* map, i32 x_fixed, i32 y_fixed, u32& count) noexcept {
    if (map == nullptr) return;
    const i32 cx = x_fixed >> kCoordShift;
    const i32 cy = y_fixed >> kCoordShift;
    const bool fx = (static_cast<u32>(x_fixed) & kCoordFracMask) != 0u;
    const bool fy = (static_cast<u32>(y_fixed) & kCoordFracMask) != 0u;
    map->SetCellCode(cx, cy, static_cast<u8>(CellType::Solid));
    ++count;
    if (fx) {
        map->SetCellCode(cx + 1, cy, static_cast<u8>(CellType::Solid));
        ++count;
    }
    if (fy) {
        map->SetCellCode(cx, cy + 1, static_cast<u8>(CellType::Solid));
        ++count;
    }
    if (fx && fy) {
        map->SetCellCode(cx + 1, cy + 1, static_cast<u8>(CellType::Solid));
        ++count;
    }
}

void ApplyOptionFlags(FieldActorRecord& rec, u8 opt) noexcept {
    rec.option_flags = opt;
    if ((opt & kActorOptHiddenOnSpawn) != 0u) {
        rec.flags |= kActorFlagHidden;
    }
}

usize SkipSetupBranch(Span<const u8> stream, usize pos) noexcept;

usize SkipSetupIf(Span<const u8> stream, usize pos) noexcept {
    if (pos + 2u > stream.size()) return stream.size();
    pos += 2u; // skip test_id and arg
    u8 depth = 1u;
    while (pos < stream.size() && depth > 0u) {
        const u8 op = stream[pos];
        if (op == kSetupCtrlStreamEnd) return pos;
        if (op >= kSetupCtrlIf) {
            if (op < kSetupCtrlBlockElse) {
                pos = SkipSetupBranch(stream, pos);
            } else if (op == kSetupCtrlBlockEnd) {
                --depth;
                ++pos;
            } else {
                ++pos;
            }
        } else {
            const u8 len = kSetupRecordLengths[op >> 4u];
            if (len == 0u) return stream.size();
            pos += len;
        }
    }
    return pos;
}

usize SkipSetupChainBody(Span<const u8> stream, usize pos) noexcept {
    while (pos < stream.size()) {
        const u8 op = stream[pos];
        if (op == kSetupCtrlStreamEnd) return pos;
        if (op == kSetupCtrlChainBranchEnd) return pos + 1u;
        if (op == kSetupCtrlChainElseIf || op == kSetupCtrlChainElse || op == kSetupCtrlChainEnd) return pos;
        if (op >= kSetupCtrlIf) {
            pos = SkipSetupBranch(stream, pos);
        } else {
            const u8 len = kSetupRecordLengths[op >> 4u];
            if (len == 0u) return stream.size();
            pos += len;
        }
    }
    return pos;
}

usize SkipSetupIfChain(Span<const u8> stream, usize pos) noexcept {
    if (pos >= stream.size()) return stream.size();
    ++pos; // skip test_id
    while (pos < stream.size()) {
        const u8 op = stream[pos];
        if (op == kSetupCtrlStreamEnd) return pos;
        if (op == kSetupCtrlChainEnd) return pos + 1u;
        if (op == kSetupCtrlChainElseIf) {
            pos = SkipSetupChainBody(stream, pos + 2u);
        } else if (op == kSetupCtrlChainElse) {
            pos = SkipSetupChainBody(stream, pos + 1u);
        } else {
            ++pos;
        }
    }
    return pos;
}

usize SkipSetupBranch(Span<const u8> stream, usize pos) noexcept {
    if (pos >= stream.size()) return stream.size();
    switch (stream[pos]) {
    case kSetupCtrlIf:
    case kSetupCtrlIfNot:
        return SkipSetupIf(stream, pos + 1u);
    case kSetupCtrlIfChain:
        return SkipSetupIfChain(stream, pos + 1u);
    case kSetupCtrlSetScenarioIdByte:
        return std::min(pos + 2u, stream.size());
    case kSetupCtrlSetScenarioId:
        return std::min(pos + 1u, stream.size());
    default:
        return pos + 1u;
    }
}

usize ExecuteSetupRecord(Span<const u8> stream, usize pos, ScriptRuntimeContext& ctx, AreaSetupResult& out) {
    if (pos >= stream.size()) return stream.size();
    const u8 head = stream[pos];
    const u8 type = head >> 4u;
    const u8 len = kSetupRecordLengths[type];
    if (len == 0u || pos + len > stream.size()) return stream.size();

    const Span<const u8> rec_bytes = stream.subspan(pos, len);

    auto spawn_actor = [&](FieldActorRecord rec, bool mark_blocker) {
        if (ctx.actors == nullptr) return;
        if (ctx.map != nullptr) {
            rec.SetPosZInt(ctx.map->SampleHeight(rec.x_fixed, rec.y_fixed, false));
        }
        if (ctx.actors->Spawn(rec).has_value()) {
            ++out.actors_spawned;
            if (mark_blocker) MarkBlockerCells(ctx.map, rec.x_fixed, rec.y_fixed, out.blocker_cells_marked);
        } else {
            ++out.actors_dropped_by_cap;
        }
    };

    switch (type) {
    case 0x0u: // ENTITY
    case 0x1u: // ENTITY_NO_ROUTE
    case 0x2u: // ENTITY_ATTACHED
    case 0x3u: // ENTITY_VOICED
    case 0x4u: // ENTITY_WITH_ACTION
    {
        FieldActorRecord rec{};
        rec.record_type = type;
        rec.direction = head & 0x0Fu;
        rec.vars[3u] = type;
        rec.scene_record_id = static_cast<u16>((static_cast<u16>(rec_bytes[1u]) << 8u) | rec_bytes[2u]);
        if ((rec_bytes[3u] & 0x80u) != 0u) rec.flags |= kActorFlagSemiTransparent;
        rec.tint_flags = rec_bytes[3u] & 0x0Fu;
        rec.half_width = rec_bytes[4u];
        rec.half_height = rec_bytes[5u];
        rec.x_fixed = rec.walk_dest_x = ToFixedCoord(rec_bytes[7u], rec_bytes[6u]);
        rec.y_fixed = rec.walk_dest_y = ToFixedCoord(rec_bytes[9u], rec_bytes[8u]);
        rec.mode = rec_bytes[0x0Au];
        rec.move_mode = rec_bytes[0x0Bu];
        rec.step = rec_bytes[0x0Cu];
        ApplyOptionFlags(rec, rec_bytes[0x0Du]);
        rec.message_id = static_cast<u16>((static_cast<u16>(rec_bytes[0x0Eu]) << 8u) | rec_bytes[0x0Fu]);
        if (type == 0x0u || type == 0x2u || type == 0x3u) rec.script_index = rec_bytes[0x10u];
        if (type == 0x2u) {
            rec.args[0u] = rec_bytes[0x11u];
            rec.args[1u] = rec_bytes[0x12u];
        } else if (type == 0x3u) {
            rec.voice_flags = rec_bytes[0x11u];
        } else if (type == 0x4u) {
            rec.action_index = rec_bytes[0x10u];
        }
        spawn_actor(std::move(rec), false);
        break;
    }
    case 0x5u: // ENTITY_ATTACHED_FIXED_FLAGS
    {
        FieldActorRecord rec{};
        rec.record_type = type;
        rec.direction = head & 0x0Fu;
        rec.vars[3u] = type;
        rec.scene_record_id = static_cast<u16>((static_cast<u16>(rec_bytes[1u]) << 8u) | rec_bytes[2u]);
        rec.half_width = rec_bytes[3u];
        rec.half_height = rec_bytes[4u];
        rec.x_fixed = rec.walk_dest_x = ToFixedCoord(rec_bytes[6u], rec_bytes[5u]);
        rec.y_fixed = rec.walk_dest_y = ToFixedCoord(rec_bytes[8u], rec_bytes[7u]);
        rec.mode = rec_bytes[9u];
        rec.move_mode = rec_bytes[0x0Au];
        rec.step = rec_bytes[0x0Bu];
        ApplyOptionFlags(rec, rec_bytes[0x0Cu]);
        rec.message_id = static_cast<u16>((static_cast<u16>(rec_bytes[0x0Du]) << 8u) | rec_bytes[0x0Eu]);
        rec.script_index = rec_bytes[0x0Fu];
        rec.args[0u] = rec_bytes[0x10u];
        rec.args[1u] = rec_bytes[0x11u];
        rec.tint_flags = 2u;
        spawn_actor(std::move(rec), false);
        break;
    }
    case 0x6u: // PARTY_FROM_RECORD
    {
        FieldActorRecord rec{};
        rec.record_type = type;
        rec.is_party_actor = true;
        rec.direction = head & 0x0Fu;
        rec.vars[3u] = type;
        rec.character_id = rec_bytes[1u];
        rec.half_width = rec_bytes[2u];
        rec.half_height = rec_bytes[3u];
        rec.x_fixed = rec.walk_dest_x = ToFixedCoord(rec_bytes[5u], rec_bytes[4u]);
        rec.y_fixed = rec.walk_dest_y = ToFixedCoord(rec_bytes[7u], rec_bytes[6u]);
        rec.mode = rec_bytes[8u];
        rec.move_mode = rec_bytes[9u];
        rec.step = rec_bytes[0x0Au];
        ApplyOptionFlags(rec, rec_bytes[0x0Bu]);
        rec.message_id = static_cast<u16>((static_cast<u16>(rec_bytes[0x0Cu]) << 8u) | rec_bytes[0x0Du]);
        rec.script_index = rec_bytes[0x0Eu];
        rec.tint_flags = 2u;
        spawn_actor(std::move(rec), false);
        break;
    }
    case 0x7u: // BATTLE_ENTRY
    {
        FieldActorRecord rec{};
        rec.record_type = type;
        rec.direction = head & 0x0Fu;
        rec.vars[3u] = type;
        rec.scene_record_id = static_cast<u16>((static_cast<u16>(rec_bytes[1u]) << 8u) | rec_bytes[2u]);
        rec.half_width = rec_bytes[3u];
        rec.half_height = rec_bytes[4u];
        rec.x_fixed = rec.walk_dest_x = ToFixedCoord(rec_bytes[6u], rec_bytes[5u]);
        rec.y_fixed = rec.walk_dest_y = ToFixedCoord(rec_bytes[8u], rec_bytes[7u]);
        rec.mode = rec_bytes[9u];
        rec.move_mode = rec_bytes[0x0Au];
        rec.step = rec_bytes[0x0Bu];
        ApplyOptionFlags(rec, rec_bytes[0x0Cu]);
        rec.message_id = static_cast<u16>((static_cast<u16>(rec_bytes[0x0Du]) << 8u) | rec_bytes[0x0Eu]);
        rec.script_index = rec_bytes[0x0Fu];
        rec.tint_flags = 2u;
        spawn_actor(std::move(rec), false);
        break;
    }
    case 0x8u: // BLOCKER
    {
        FieldActorRecord rec{};
        rec.record_type = type;
        rec.direction = head & 0x0Fu;
        rec.vars[3u] = type;
        rec.scene_record_id = static_cast<u16>((static_cast<u16>(rec_bytes[1u]) << 8u) | rec_bytes[2u]);
        if ((rec_bytes[3u] & 0x80u) != 0u) rec.flags |= kActorFlagSemiTransparent;
        rec.tint_flags = rec_bytes[3u] & 0x0Fu;
        rec.x_fixed = rec.walk_dest_x = ToFixedCoord(rec_bytes[5u], rec_bytes[4u]);
        rec.y_fixed = rec.walk_dest_y = ToFixedCoord(rec_bytes[7u], rec_bytes[6u]);
        rec.mode = rec_bytes[8u];
        rec.move_mode = rec_bytes[9u];
        rec.step = rec_bytes[0x0Au];
        ApplyOptionFlags(rec, rec_bytes[0x0Bu]);
        rec.message_id = 0xFFFFu;
        rec.mirror = static_cast<u8>((static_cast<u32>(rec.option_flags) >> 2u) & 1u);
        spawn_actor(std::move(rec), true);
        break;
    }
    case 0x9u: // SEARCH_SPOT / FLAGGED
    {
        FieldActorRecord rec{};
        rec.record_type = type;
        rec.direction = head & 0x0Fu;
        rec.vars[3u] = type;
        rec.scene_record_id = static_cast<u16>((static_cast<u16>(rec_bytes[1u]) << 8u) | rec_bytes[2u]);
        rec.x_fixed = rec.walk_dest_x = ToFixedCoord(rec_bytes[5u], rec_bytes[4u]);
        rec.y_fixed = rec.walk_dest_y = ToFixedCoord(rec_bytes[7u], rec_bytes[6u]);
        rec.vars[2u] = rec_bytes[8u]; // search spot flag bit
        rec.args[0u] = static_cast<i32>(rec_bytes[9u]) | (static_cast<i32>(rec_bytes[0x0Au]) << 8);
        rec.param = rec_bytes[0x0Bu];
        spawn_actor(std::move(rec), false);
        break;
    }
    case 0xAu: // ENTITY_DEF_ROW
    case 0xBu: // PARTY_DEF_ROW
    {
        FieldActorRecord rec{};
        rec.record_type = type;
        rec.is_party_actor = (type == 0xBu);
        rec.direction = head & 0x0Fu;
        rec.vars[3u] = type == 0xBu ? static_cast<u8>(type - 1u) : type;
        rec.x_fixed = ToFixedCoord(rec_bytes[2u], rec_bytes[1u]);
        rec.y_fixed = ToFixedCoord(rec_bytes[4u], rec_bytes[3u]);
        rec.mode = rec_bytes[5u];
        rec.move_mode = rec_bytes[6u];
        rec.step = rec_bytes[7u];
        ApplyOptionFlags(rec, rec_bytes[8u]);
        rec.scene_record_id = rec_bytes[9u];
        rec.script_index = rec_bytes[0x0Au];
        rec.message_id = static_cast<u16>((static_cast<u16>(rec_bytes[0x0Cu]) << 8u) | rec_bytes[0x0Du]);
        rec.tint_r = -0x80;
        rec.tint_g = -0x80;
        rec.tint_b = -0x80;
        rec.tint_flags = 2u;
        const bool blocks_cells = (type == 0xAu && rec.move_mode == 0u);
        spawn_actor(std::move(rec), blocks_cells);
        break;
    }
    case 0xCu: // SCROLL_ROUTE
    case 0xDu: // ENTITY_CALLBACK
    case 0xEu: // ACTOR_CREATE
    default:
        break;
    }
    return pos + len;
}

usize ExecuteSetupBranch(Span<const u8> stream, usize pos, ScriptRuntimeContext& ctx, AreaSetupResult& out);

usize ExecuteSetupIf(Span<const u8> stream, usize pos, bool invert, ScriptRuntimeContext& ctx, AreaSetupResult& out) {
    if (pos + 2u > stream.size()) return stream.size();
    const u8 test_id = stream[pos] & 0x1Fu;
    const u8 arg = stream[pos + 1u];
    ++out.branches_evaluated;
    bool cond = AreaSetupVm::EvaluateTest(test_id, arg, ctx);
    if (invert) cond = !cond;

    pos += 2u;
    bool in_else = false;
    u8 depth = 1u;
    while (pos < stream.size() && depth > 0u) {
        const u8 op = stream[pos];
        if (op == kSetupCtrlStreamEnd) return pos;
        const bool run_now = cond ? !in_else : in_else;
        if (op >= kSetupCtrlIf) {
            if (op < kSetupCtrlBlockElse) {
                pos = run_now ? ExecuteSetupBranch(stream, pos, ctx, out) : SkipSetupBranch(stream, pos);
            } else if (op == kSetupCtrlBlockEnd) {
                --depth;
                ++pos;
            } else {
                if (op == kSetupCtrlBlockElse) in_else = true;
                ++pos;
            }
        } else {
            if (run_now) {
                pos = ExecuteSetupRecord(stream, pos, ctx, out);
            } else {
                const u8 len = kSetupRecordLengths[op >> 4u];
                if (len == 0u) return stream.size();
                pos += len;
            }
        }
    }
    return pos;
}

usize ExecuteSetupChainBody(Span<const u8> stream, usize pos, ScriptRuntimeContext& ctx, AreaSetupResult& out) {
    while (pos < stream.size()) {
        const u8 op = stream[pos];
        if (op == kSetupCtrlStreamEnd) return pos;
        if (op == kSetupCtrlChainBranchEnd) return pos + 1u;
        if (op >= kSetupCtrlIf) {
            pos = ExecuteSetupBranch(stream, pos, ctx, out);
        } else {
            pos = ExecuteSetupRecord(stream, pos, ctx, out);
        }
    }
    return pos;
}

usize ExecuteSetupIfChain(Span<const u8> stream, usize pos, ScriptRuntimeContext& ctx, AreaSetupResult& out) {
    if (pos >= stream.size()) return stream.size();
    const u8 test_id = stream[pos++] & 0x1Fu;
    bool active = true;
    while (pos < stream.size()) {
        const u8 op = stream[pos];
        if (op == kSetupCtrlStreamEnd) return pos;
        if (op == kSetupCtrlChainEnd) return pos + 1u;
        if (op == kSetupCtrlChainElseIf) {
            if (pos + 2u > stream.size()) return stream.size();
            const u8 arg = stream[pos + 1u];
            pos += 2u;
            if (active) {
                ++out.branches_evaluated;
                if (AreaSetupVm::EvaluateTest(test_id, arg, ctx)) {
                    active = false;
                    pos = ExecuteSetupChainBody(stream, pos, ctx, out);
                } else {
                    pos = SkipSetupChainBody(stream, pos);
                }
            } else {
                pos = SkipSetupChainBody(stream, pos);
            }
        } else if (op == kSetupCtrlChainElse) {
            ++pos;
            if (active) {
                active = false;
                pos = ExecuteSetupChainBody(stream, pos, ctx, out);
            } else {
                pos = SkipSetupChainBody(stream, pos);
            }
        } else {
            ++pos;
        }
    }
    return pos;
}

usize ExecuteSetupBranch(Span<const u8> stream, usize pos, ScriptRuntimeContext& ctx, AreaSetupResult& out) {
    if (pos >= stream.size()) return stream.size();
    switch (stream[pos]) {
    case kSetupCtrlIf:
        return ExecuteSetupIf(stream, pos + 1u, false, ctx, out);
    case kSetupCtrlIfNot:
        return ExecuteSetupIf(stream, pos + 1u, true, ctx, out);
    case kSetupCtrlIfChain:
        return ExecuteSetupIfChain(stream, pos + 1u, ctx, out);
    case kSetupCtrlSetScenarioIdByte:
        if (pos + 1u < stream.size()) ctx.script_scenario_id = stream[pos + 1u];
        return std::min(pos + 2u, stream.size());
    case kSetupCtrlSetScenarioId:
        ctx.script_scenario_id = ctx.scenario_id;
        return std::min(pos + 1u, stream.size());
    default:
        return stream.size();
    }
}

void ApplyRouteMove(FieldActorRecord& actor, u8 facing, ScriptRuntimeContext& ctx) noexcept {
    const u8 slot = facing & 7u;
    const u8 rate = actor.move_mode < kRouteSpeedScaleCount ? kRouteSpeedScale[actor.move_mode] : 0u;
    const u8 base_ticks = (slot == 2u || slot == 6u) ? 32u : 16u;
    actor.timer = static_cast<u8>(DivSafe(base_ticks, rate));
    actor.vel_x = kFacingOffsets[slot].x * static_cast<i32>(rate);
    actor.vel_y = kFacingOffsets[slot].y * static_cast<i32>(rate);
    const i32 dest_x = actor.x_fixed + actor.vel_x * static_cast<i32>(actor.timer);
    const i32 dest_y = actor.y_fixed + actor.vel_y * static_cast<i32>(actor.timer);
    if ((actor.interaction_flags & kInteractionCursorMoving) == 0u && ctx.map != nullptr) {
        bool is_step = false;
        i16 target_z = ctx.map->SampleHeightStep(dest_x, dest_y, slot, false, is_step);
        if (is_step) target_z = ctx.map->SampleHeight(dest_x, dest_y, false);
        actor.vel_z = DivSafe(static_cast<i32>(target_z) - static_cast<i32>(actor.PosZInt()), actor.timer);
    }
    actor.flags |= kActorFlagStepMove;
}

void EmitSoundOp(FieldActorRecord& actor, Span<const u8> bc, ScriptRuntimeContext& ctx) {
    const u8 op = Arg8(bc, actor.script_cursor, 0u);
    auto push_cue = [&](AudioCue cue) {
        if (ctx.events != nullptr) ctx.events->audio_cues.push_back(cue);
    };
    switch (op) {
    case 0xB0u:
        push_cue({.kind = AudioCueKind::PlaySe, .cue_id = Arg8(bc, actor.script_cursor, 1u)});
        actor.script_cursor += 1u;
        break;
    case 0xB1u:
        push_cue(
            {.kind = AudioCueKind::PlaySe, .cue_id = static_cast<u16>(0x100u | Arg8(bc, actor.script_cursor, 1u))});
        actor.script_cursor += 1u;
        break;
    case 0xB2u:
        push_cue(
            {.kind = AudioCueKind::PlaySe, .cue_id = static_cast<u16>(0x200u | Arg8(bc, actor.script_cursor, 1u))});
        actor.script_cursor += 1u;
        break;
    case 0xB3u:
        push_cue(
            {.kind = AudioCueKind::PlaySe, .cue_id = static_cast<u16>(0x300u | Arg8(bc, actor.script_cursor, 1u))});
        actor.script_cursor += 1u;
        break;
    case 0xB4u:
        push_cue({.kind = AudioCueKind::PlayBgm, .cue_id = Arg8(bc, actor.script_cursor, 1u)});
        actor.script_cursor += 1u;
        break;
    case 0xB5u:
        push_cue({.kind = AudioCueKind::FadeOutBgm, .cue_id = Arg8(bc, actor.script_cursor, 1u)});
        actor.script_cursor += 1u;
        break;
    case 0xB8u:
        push_cue({.kind = AudioCueKind::PlaySequence,
                  .arg0 = Arg8(bc, actor.script_cursor, 1u),
                  .arg1 = Arg8(bc, actor.script_cursor, 2u),
                  .arg2 = Arg8(bc, actor.script_cursor, 3u),
                  .arg3 = Arg8(bc, actor.script_cursor, 3u)});
        actor.script_cursor += 3u;
        break;
    case 0xB9u:
        push_cue({.kind = AudioCueKind::StopSequence,
                  .arg0 = Arg8(bc, actor.script_cursor, 1u),
                  .arg1 = Arg8(bc, actor.script_cursor, 2u)});
        actor.script_cursor += 2u;
        break;
    case 0xBAu:
        push_cue({.kind = AudioCueKind::FadeInSequence,
                  .arg0 = Arg8(bc, actor.script_cursor, 1u),
                  .arg1 = Arg8(bc, actor.script_cursor, 2u),
                  .arg2 = Arg8(bc, actor.script_cursor, 3u),
                  .arg3 = Arg8(bc, actor.script_cursor, 4u)});
        actor.script_cursor += 4u;
        break;
    case 0xBBu:
        push_cue({.kind = AudioCueKind::Decrescendo,
                  .arg0 = Arg8(bc, actor.script_cursor, 1u),
                  .arg1 = Arg8(bc, actor.script_cursor, 2u),
                  .arg2 = Arg8(bc, actor.script_cursor, 3u),
                  .arg3 = Arg8(bc, actor.script_cursor, 4u)});
        actor.script_cursor += 4u;
        break;
    case 0xBCu:
        push_cue({.kind = AudioCueKind::QueueSeVolume,
                  .cue_id = Arg16(bc, actor.script_cursor, 1u),
                  .arg0 = Arg8(bc, actor.script_cursor, 3u),
                  .arg1 = Arg8(bc, actor.script_cursor, 4u)});
        actor.script_cursor += 4u;
        break;
    case 0xBDu:
        push_cue({.kind = AudioCueKind::PlayDistanceCue,
                  .cue_id = Arg16(bc, actor.script_cursor, 1u),
                  .arg0 = Arg8(bc, actor.script_cursor, 3u)});
        actor.script_cursor += 3u;
        break;
    case 0xBEu:
        push_cue({.kind = AudioCueKind::StartBgm, .cue_id = Arg8(bc, actor.script_cursor, 1u)});
        actor.script_cursor += 1u;
        break;
    default:
        break;
    }
}

} // namespace

void FieldEventBatch::Append(const FieldEventBatch& other) {
    transitions.insert(transitions.end(), other.transitions.begin(), other.transitions.end());
    battles.insert(battles.end(), other.battles.begin(), other.battles.end());
    dialogues.insert(dialogues.end(), other.dialogues.begin(), other.dialogues.end());
    audio_cues.insert(audio_cues.end(), other.audio_cues.begin(), other.audio_cues.end());
    camera_cues.insert(camera_cues.end(), other.camera_cues.begin(), other.camera_cues.end());
}

void ActorPool::Clear() noexcept {
    m_actors.Clear();
    m_slot_handles.clear();
}

bool ActorPool::CanSpawn() const noexcept {
    if (m_limits.max_field_actors == 0u) return true;
    return m_actors.Size() < m_limits.max_field_actors;
}

Opt<ActorHandle> ActorPool::Spawn(FieldActorRecord record) {
    if (!CanSpawn()) return std::nullopt;
    u32 slot = static_cast<u32>(m_slot_handles.size());
    for (u32 i = 0u; i < m_slot_handles.size(); ++i) {
        if (!m_actors.Contains(m_slot_handles[i])) {
            slot = i;
            break;
        }
    }
    record.slot_index = slot;
    record.flags |= kActorFlagInUse;
    const ActorHandle h = m_actors.Insert(std::move(record));
    if (slot == m_slot_handles.size()) {
        m_slot_handles.push_back(h);
    } else {
        m_slot_handles[slot] = h;
    }
    return h;
}

bool ActorPool::Despawn(ActorHandle handle) noexcept {
    const FieldActorRecord* rec = m_actors.Find(handle);
    if (rec == nullptr) return false;
    const u32 slot = rec->slot_index;
    const bool erased = m_actors.Erase(handle);
    if (erased && slot < m_slot_handles.size() && m_slot_handles[slot] == handle) {
        m_slot_handles[slot] = ActorHandle{};
    }
    return erased;
}

FieldActorRecord* ActorPool::FindBySlot(u32 slot_index) noexcept {
    if (slot_index >= m_slot_handles.size()) return nullptr;
    return m_actors.Find(m_slot_handles[slot_index]);
}

const FieldActorRecord* ActorPool::FindBySlot(u32 slot_index) const noexcept {
    if (slot_index >= m_slot_handles.size()) return nullptr;
    return m_actors.Find(m_slot_handles[slot_index]);
}

Opt<ActorHandle> ActorPool::HandleForSlot(u32 slot_index) const noexcept {
    if (slot_index >= m_slot_handles.size() || !m_actors.Contains(m_slot_handles[slot_index])) return std::nullopt;
    return m_slot_handles[slot_index];
}

bool ActorPool::IsActorInRange(const FieldActorRecord& rec, i32 pos_x, i32 pos_y, i16 z, i32 reach) noexcept {
    const i32 height_diff = std::abs(static_cast<i32>(rec.PosZInt()) - static_cast<i32>(z));
    const i32 total_reach = reach + static_cast<i32>(rec.voice_flags);
    if (height_diff > (total_reach << 7) + 0x100) return false;

    const i32 x = rec.x_fixed + rec.vel_x * static_cast<i32>(rec.timer);
    const i32 y = rec.y_fixed + rec.vel_y * static_cast<i32>(rec.timer);
    const i32 bound = (total_reach + 2) << 15;
    return std::abs(pos_x - x) < bound && std::abs(pos_y - y) < bound;
}

Opt<u32> ActorPool::FindActorSlotInRange(i32 pos_x, i32 pos_y, i16 z, i32 reach, Opt<u32> exclude_slot) const noexcept {
    for (u32 slot = 0u; slot < m_slot_handles.size(); ++slot) {
        if (exclude_slot.has_value() && *exclude_slot == slot) continue;
        const FieldActorRecord* rec = FindBySlot(slot);
        if (rec == nullptr || !rec->InUse() || (rec->option_flags & kActorOptNoTarget) != 0u) continue;
        if (IsActorInRange(*rec, pos_x, pos_y, z, reach)) return slot;
    }
    return std::nullopt;
}

bool AreaSetupVm::EvaluateTest(u8 test_id, u8 arg, const ScriptRuntimeContext& ctx) noexcept {
    switch (test_id & 0x1Fu) {
    case 0u: // SCRIPT_TEST_SCENE_RECORD
        return ctx.scenario_id == arg;
    case 1u: // SCRIPT_TEST_AREA_ID
        return (ctx.area_id & 0xFFu) == arg;
    case 2u: // SCRIPT_TEST_SCENE_FLAG
        return ctx.flags != nullptr && ctx.flags->TestScenarioFlag(ctx.script_scenario_id, arg);
    case 3u: // SCRIPT_TEST_VAR_0
        return ctx.flags != nullptr && ctx.flags->script_vars[0u] == arg;
    case 4u: // SCRIPT_TEST_VAR_1
        return ctx.flags != nullptr && ctx.flags->script_vars[1u] == arg;
    case 5u: // SCRIPT_TEST_VAR_2
        return ctx.flags != nullptr && ctx.flags->script_vars[2u] == arg;
    case 6u: // SCRIPT_TEST_VAR_3
        return ctx.flags != nullptr && ctx.flags->script_vars[3u] == arg;
    case 7u: // SCRIPT_TEST_SCENARIO_STATE
        return ctx.scenario_step == arg;
    case 8u: // SCRIPT_TEST_CELL_TYPE
        return ctx.cell_type == arg;
    case 9u: // SCRIPT_TEST_SCENARIO_FLAG
        return arg == 1u ? ((ctx.scenario_flags & 1u) != 0u) : ((ctx.scenario_flags & 1u) == 0u);
    case 11u: // SCRIPT_TEST_LEADER
        return ctx.leader_character_id == arg;
    case 12u: // SCRIPT_TEST_EVENT_FLAG
        return ctx.flags != nullptr && ctx.flags->TestEventFlag(arg);
    case 13u: // SCRIPT_TEST_VITAL_ITEM (Item_VitalHas scans 32 fixed slots where 0 marks empty)
        if (ctx.party == nullptr) return false;
        if (arg == 0u) return ctx.party->inventory.vital_items.size() < 32u;
        return ctx.party->HasVitalItem(arg);
    case 14u: // SCRIPT_TEST_SCENE_RECORD_AT_MOST
        return ctx.scenario_id <= arg;
    case 15u: // SCRIPT_TEST_PARTY_FLAG
        if (ctx.party != nullptr) {
            if (const auto* ch = ctx.party->FindCharacterBySlot(arg)) {
                return (ch->party_flags & sim_party::kPartyFlagJoined) != 0u;
            }
        }
        return false;
    case 16u: // SCRIPT_TEST_UNKNOWN_FLAG (Game_IsGeneFound)
        return ctx.party != nullptr && ctx.party->HasUnlockedGene(arg);
    default:
        return false;
    }
}

AreaSetupResult AreaSetupVm::ExecuteStream(Span<const u8> stream, ScriptRuntimeContext& ctx) {
    AreaSetupResult out{};
    ctx.script_scenario_id = ctx.scenario_id;
    usize pos = 0u;
    while (pos < stream.size()) {
        const u8 op = stream[pos];
        if (op == kSetupCtrlStreamEnd) break;
        if (op < kSetupCtrlIf) {
            pos = ExecuteSetupRecord(stream, pos, ctx, out);
        } else {
            pos = ExecuteSetupBranch(stream, pos, ctx, out);
        }
    }
    out.final_script_scenario_id = ctx.script_scenario_id;
    return out;
}

u8 ActorScriptVm::OpcodeLength(u8 opcode) noexcept {
    return kActorScriptLengths[opcode];
}

i32 ActorScriptVm::ReadValue(u8 value_id, const FieldActorRecord& actor, const ScriptRuntimeContext& ctx) noexcept {
    switch (value_id) {
    case 0u:
    case 14u:
        return static_cast<i8>(ctx.scenario_id);
    case 1u:
        return static_cast<i32>(ctx.area_id);
    case 2u:
        if (ctx.flags != nullptr && ctx.scenario_id < sim_world::kScenarioCount) {
            const auto& row = ctx.flags->scenario_flags[ctx.scenario_id];
            return static_cast<i32>(static_cast<u32>(row[0u]) | (static_cast<u32>(row[1u]) << 8u) |
                                    (static_cast<u32>(row[2u]) << 16u) | (static_cast<u32>(row[3u]) << 24u));
        }
        return 0;
    case 3u:
        return ctx.flags != nullptr ? static_cast<i32>(ctx.flags->script_vars[0u]) : 0;
    case 4u:
        return ctx.flags != nullptr ? static_cast<i32>(ctx.flags->script_vars[1u]) : 0;
    case 5u:
        return ctx.flags != nullptr ? static_cast<i32>(ctx.flags->script_vars[2u]) : 0;
    case 6u:
        return ctx.flags != nullptr ? static_cast<i32>(ctx.flags->script_vars[3u]) : 0;
    case 7u:
        return static_cast<i8>(ctx.scenario_step);
    case 8u:
        return static_cast<i32>(ctx.cell_type);
    case 9u:
        return static_cast<i32>(ctx.scenario_flags & 1u);
    case 10u:
        return static_cast<i32>(actor.anim_pc);
    case 11u:
        return static_cast<i32>(ctx.leader_character_id);
    case 12u:
        if (ctx.flags != nullptr) {
            const auto& ef = ctx.flags->event_flags;
            return static_cast<i32>(static_cast<u32>(ef[0u]) | (static_cast<u32>(ef[1u]) << 8u) |
                                    (static_cast<u32>(ef[2u]) << 16u) | (static_cast<u32>(ef[3u]) << 24u));
        }
        return 0;
    case 13u:
        return 1;
    default:
        return 0xFF;
    }
}

u16 ActorScriptVm::FindLabel(u16 cursor, u8 wanted_id, Span<const u8> bytecode) noexcept {
    if (bytecode.empty()) return 0u;
    if ((cursor & kLabelFlag) == 0u) return cursor;

    usize offset = 0u;
    u32 steps = 0u;
    while (offset < bytecode.size() && steps++ <= 0x10000u) {
        if (bytecode[offset] == 0x0Au && offset + 1u < bytecode.size() && bytecode[offset + 1u] == wanted_id) {
            return static_cast<u16>(offset);
        }
        const u8 op = bytecode[offset];
        if (op == 0xF8u) {
            offset += (offset + 1u < bytecode.size() && bytecode[offset + 1u] == 7u) ? 5u : 2u;
        } else if (op == 0x0Eu || op == 0x0Fu) {
            offset += (offset + 3u < bytecode.size() && (bytecode[offset + 3u] & 2u) != 0u) ? 5u : 4u;
        } else {
            const u8 len = kActorScriptLengths[op];
            if (len == 0u) return 0u;
            offset += len;
        }
    }
    return 0u;
}

u8 ActorScriptVm::Step(FieldActorRecord& actor, Span<const u8> bytecode, ScriptRuntimeContext& ctx) {
    if (bytecode.empty() || actor.script_cursor >= bytecode.size()) return actor.direction;

    u8 sel = actor.direction;

    // 1. Flow, script-var (0xA0..0xAF), and sound (0xB0..0xBF) prefix loop (exact Script_OpsUpdateFlow parity).
    u32 guard = 0x10000u;
    while (guard-- > 0u && actor.script_cursor < bytecode.size()) {
        const u8 op = bytecode[actor.script_cursor];
        const u8 group = op & 0xF0u;
        if (!(group < 0x10u || group == 0xA0u || group == 0xB0u)) break;

        if (group < 0x10u) {
            switch (op) {
            case 0x01u: // JUMP
                if ((Arg8(bytecode, actor.script_cursor, 1u) & 0xC0u) == 0x40u) {
                    const u16 raw = Arg16(bytecode, actor.script_cursor, 1u);
                    actor.script_cursor = FindLabel(raw, static_cast<u8>(raw & 0xFFu), bytecode);
                } else {
                    actor.script_cursor =
                        static_cast<u16>(actor.script_cursor + Arg16(bytecode, actor.script_cursor, 1u));
                }
                break;
            case 0x02u: // LOOP
                if (actor.script_count != 0u) {
                    if (--actor.script_count == 0u) {
                        actor.script_cursor = static_cast<u16>(actor.script_cursor + 3u);
                        break;
                    }
                    actor.script_cursor = static_cast<u16>(actor.script_cursor +
                                                           static_cast<i8>(Arg8(bytecode, actor.script_cursor, 1u)));
                } else {
                    actor.script_count = Arg8(bytecode, actor.script_cursor, 2u);
                    actor.script_cursor = static_cast<u16>(actor.script_cursor +
                                                           static_cast<i8>(Arg8(bytecode, actor.script_cursor, 1u)));
                }
                break;
            case 0x03u: // CALL_AREA_SCRIPT
                if (ctx.on_area_script) ctx.on_area_script(Arg8(bytecode, actor.script_cursor, 1u));
                sel = actor.direction;
                actor.script_cursor = static_cast<u16>(actor.script_cursor + 2u);
                break;
            case 0x04u:
            case 0x05u:
            case 0x06u:
            case 0x07u:
            case 0x08u:
            case 0x09u: {
                const bool var_lhs = (op == 0x05u || op == 0x07u || op == 0x09u);
                const i32 left = var_lhs ? ReadValue(Arg8(bytecode, actor.script_cursor, 1u), actor, ctx)
                                         : static_cast<i32>(Arg8(bytecode, actor.script_cursor, 1u));
                const i32 right = ReadValue(Arg8(bytecode, actor.script_cursor, 2u), actor, ctx);
                bool take_then = false;
                if (op == 0x04u || op == 0x05u) {
                    take_then = (right == left);
                } else if (op == 0x06u || op == 0x07u) {
                    take_then = (right < left);
                } else {
                    take_then = ((right & left) != 0);
                }
                const u16 dest = Arg16(bytecode, actor.script_cursor, take_then ? 3u : 5u);
                actor.script_cursor = FindLabel(dest, static_cast<u8>(dest & 0xFFu), bytecode);
                break;
            }
            case 0x0Au: // SKIP / LABEL
                actor.script_cursor = static_cast<u16>(actor.script_cursor + 2u);
                break;
            case 0x0Bu: // END
                actor.script_cursor = 0u;
                break;
            case 0x0Cu: // SHOW_BATTLERS
                actor.script_cursor = static_cast<u16>(actor.script_cursor + 2u);
                break;
            case 0x0Du: // SET_POSITION
                actor.x_fixed =
                    ToFixedCoord(Arg8(bytecode, actor.script_cursor, 1u), Arg8(bytecode, actor.script_cursor, 2u));
                actor.y_fixed =
                    ToFixedCoord(Arg8(bytecode, actor.script_cursor, 3u), Arg8(bytecode, actor.script_cursor, 4u));
                if (ctx.map != nullptr) {
                    actor.SetPosZInt(ctx.map->SampleHeight(actor.x_fixed, actor.y_fixed, false));
                }
                actor.script_cursor = static_cast<u16>(actor.script_cursor + 5u);
                break;
            case 0x0Eu: // RUN_SCRIPT
            case 0x0Fu: // RUN_TALK_SCRIPT
            {
                const u8 raw_id = Arg8(bytecode, actor.script_cursor, 1u);
                u8 anim_id = raw_id;
                if (op == 0x0Fu && raw_id < kTalkMessageIds.size() && ctx.leader_character_id < 11u) {
                    anim_id = kTalkMessageIds[raw_id][ctx.leader_character_id];
                }
                actor.interaction_flags |= kInteractionScriptRunning;
                actor.option_flags |= kActorOptRouteLocked;
                const u8 run_flags = Arg8(bytecode, actor.script_cursor, 3u);
                if ((run_flags & 1u) != 0u) {
                    actor.flags |= kActorFlagStepMove;
                } else {
                    actor.flags &= static_cast<u8>(~kActorFlagStepMove);
                }
                actor.mirror = Arg8(bytecode, actor.script_cursor, 2u);
                actor.anim_script_id = anim_id;
                if ((run_flags & 2u) != 0u) {
                    actor.anim_pc = Arg8(bytecode, actor.script_cursor, 4u);
                    actor.script_cursor = static_cast<u16>(actor.script_cursor + 5u);
                } else {
                    actor.anim_pc = 0u;
                    actor.script_cursor = static_cast<u16>(actor.script_cursor + 4u);
                }
                break;
            }
            default:
                actor.script_cursor = static_cast<u16>(actor.script_cursor + 1u);
                break;
            }
        } else if (group == 0xA0u) {
            const u8 var_idx = (op & 0x0Cu) >> 2u;
            const u8 sub_op = op & 3u;
            if (sub_op == 0u) {
                if (ctx.flags != nullptr) ctx.flags->script_vars[var_idx] = Arg8(bytecode, actor.script_cursor, 1u);
                actor.script_cursor = static_cast<u16>(actor.script_cursor + 2u);
            } else if (sub_op == 1u) {
                const u8 cur_val = ctx.flags != nullptr ? ctx.flags->script_vars[var_idx] : 0u;
                if (cur_val == Arg8(bytecode, actor.script_cursor, 1u)) {
                    actor.script_cursor = static_cast<u16>(actor.script_cursor + 2u);
                } else {
                    break; // hold cursor (outer switch decrements then increments -> unchanged)
                }
            } else if (sub_op == 2u) {
                if (ctx.flags != nullptr) ++ctx.flags->script_vars[var_idx];
                actor.script_cursor = static_cast<u16>(actor.script_cursor + 1u);
            } else {
                actor.script_cursor = static_cast<u16>(actor.script_cursor + 1u);
            }
        } else {
            EmitSoundOp(actor, bytecode, ctx);
            actor.script_cursor = static_cast<u16>(actor.script_cursor + 1u);
        }
    }

    if (actor.script_cursor >= bytecode.size()) return sel;
    const u8 op = bytecode[actor.script_cursor];
    const u8 group = op & 0xF0u;
    if (op < 0x10u || group == 0xB0u) return sel;

    switch (group) {
    case 0x10u:
    case 0x20u:
    case 0x30u:
    case 0x40u:
        sel = static_cast<u8>((op - 0x10u) >> 3u);
        actor.script_steps = op & 7u;
        if (actor.script_steps != 0u) ApplyRouteMove(actor, sel, ctx);
        break;
    case 0x50u:
        actor.wait_timer = op & 0x0Fu;
        break;
    case 0x60u: {
        u8 anim_id = actor.direction & 7u;
        switch (op) {
        case 0x61u:
            anim_id = static_cast<u8>((actor.direction & 7u) + 0x14u);
            break;
        case 0x62u:
            anim_id = static_cast<u8>((actor.direction & 7u) + 0x1Cu);
            break;
        case 0x63u:
            anim_id = static_cast<u8>((actor.direction & 7u) + 0x24u);
            break;
        case 0x64u:
            anim_id = static_cast<u8>((actor.direction & 7u) + 0x2Cu);
            break;
        case 0x65u:
            anim_id = static_cast<u8>(((static_cast<u32>(actor.direction) >> 1u) & 3u) | 0x34u);
            actor.direction = static_cast<u8>((actor.direction & 6u) + 1u);
            break;
        case 0x66u:
            anim_id = static_cast<u8>(((static_cast<u32>(actor.direction) >> 1u) & 3u) | 0x10u);
            actor.direction = static_cast<u8>((actor.direction & 6u) + 1u);
            break;
        default:
            break;
        }
        actor.interaction_flags |= kInteractionScriptRunning;
        actor.option_flags |= kActorOptRouteLocked;
        actor.anim_script_id = anim_id;
        sel = actor.direction;
        break;
    }
    case 0x80u:
        switch (op) {
        case 0x80u:
            ctx.game_flags |= kGameFlagScriptActive;
            break;
        case 0x81u:
            ctx.game_flags &= static_cast<u16>(~kGameFlagScriptActive);
            break;
        case 0x82u:
            actor.interaction_flags |= kInteractionFadeWhite;
            if (ctx.events != nullptr) ctx.events->camera_cues.push_back({.kind = CameraCueKind::FadeWhite});
            break;
        case 0x83u:
            actor.interaction_flags |= kInteractionFadeBlack;
            if (ctx.events != nullptr) ctx.events->camera_cues.push_back({.kind = CameraCueKind::FadeBlack});
            break;
        case 0x85u:
            if (ctx.events != nullptr) ctx.events->camera_cues.push_back({.kind = CameraCueKind::ScrollToLeader});
            break;
        case 0x86u:
            actor.script_index = Arg8(bytecode, actor.script_cursor, 1u);
            actor.script_cursor = 0xFFFFu;
            break;
        case 0x89u:
            if (ctx.events != nullptr) {
                ctx.events->audio_cues.push_back(
                    {.kind = AudioCueKind::StartXa, .cue_id = Arg16(bytecode, actor.script_cursor, 1u)});
            }
            actor.script_cursor = static_cast<u16>(actor.script_cursor + 2u);
            break;
        case 0x8Bu:
            if (!ctx.xa_idle) actor.script_cursor = static_cast<u16>(actor.script_cursor - 1u);
            break;
        default:
            break;
        }
        break;
    case 0x90u:
        if (op != 0x9Fu) actor.script_cursor = static_cast<u16>(actor.script_cursor + 2u);
        break;
    case 0xA0u:
        actor.script_cursor = static_cast<u16>(actor.script_cursor - 1u);
        break;
    case 0xC0u:
        switch (op) {
        case 0xC0u:
            actor.script_cursor = static_cast<u16>(actor.script_cursor + 4u);
            break;
        case 0xC1u:
        case 0xC2u:
            actor.script_cursor = static_cast<u16>(actor.script_cursor + 3u);
            break;
        case 0xC3u:
            actor.scale_flag = Arg8(bytecode, actor.script_cursor, 1u);
            actor.scale_x += Pack24(bytecode, actor.script_cursor, 2u);
            actor.scale_y += Pack24(bytecode, actor.script_cursor, 4u);
            actor.script_cursor = static_cast<u16>(actor.script_cursor + 5u);
            break;
        case 0xC4u:
            actor.scale_flag = Arg8(bytecode, actor.script_cursor, 1u);
            actor.scale_x -= Pack24(bytecode, actor.script_cursor, 2u);
            actor.scale_y -= Pack24(bytecode, actor.script_cursor, 4u);
            actor.script_cursor = static_cast<u16>(actor.script_cursor + 5u);
            break;
        case 0xC5u: {
            const u8 fl = Arg8(bytecode, actor.script_cursor, 1u);
            if ((fl & 0x80u) != 0u) {
                actor.flags |= kActorFlagSemiTransparent;
            } else {
                actor.flags &= static_cast<u8>(~kActorFlagSemiTransparent);
            }
            actor.tint_flags = fl & 3u;
            actor.script_cursor = static_cast<u16>(actor.script_cursor + 1u);
            break;
        }
        case 0xC6u:
            actor.tint_r = static_cast<i8>(actor.tint_r + static_cast<i8>(Arg8(bytecode, actor.script_cursor, 1u)));
            actor.tint_g = static_cast<i8>(actor.tint_g + static_cast<i8>(Arg8(bytecode, actor.script_cursor, 2u)));
            actor.tint_b = static_cast<i8>(actor.tint_b + static_cast<i8>(Arg8(bytecode, actor.script_cursor, 3u)));
            actor.script_cursor = static_cast<u16>(actor.script_cursor + 3u);
            break;
        case 0xC7u:
            actor.scale_flag = 2u;
            actor.scale_x += Pack24(bytecode, actor.script_cursor, 1u);
            actor.scale_y += Pack24(bytecode, actor.script_cursor, 3u);
            actor.x_fixed += Pack24(bytecode, actor.script_cursor, 5u);
            actor.y_fixed += Pack24(bytecode, actor.script_cursor, 7u);
            actor.z_fixed += Pack24(bytecode, actor.script_cursor, 9u);
            actor.script_cursor = static_cast<u16>(actor.script_cursor + 0x0Au);
            break;
        case 0xC8u: {
            const u8 goal = Arg8(bytecode, actor.script_cursor, 1u);
            if (actor.direction == goal) {
                actor.script_cursor = static_cast<u16>(actor.script_cursor + 2u);
            } else {
                const u8 turn_arg = Arg8(bytecode, actor.script_cursor, 2u);
                actor.direction =
                    static_cast<u8>(((turn_arg & 0x80u) != 0u ? (actor.direction + 1u) : (actor.direction - 1u)) & 7u);
                actor.wait_timer = turn_arg & 0x0Fu;
                actor.script_cursor = static_cast<u16>(actor.script_cursor - 1u);
            }
            sel = actor.direction;
            break;
        }
        case 0xC9u:
            actor.rotation = Arg8(bytecode, actor.script_cursor, 1u);
            actor.script_cursor = static_cast<u16>(actor.script_cursor + 1u);
            break;
        case 0xCAu:
            actor.action_index = Arg8(bytecode, actor.script_cursor, 1u);
            actor.script_cursor = static_cast<u16>(actor.script_cursor + 1u);
            break;
        case 0xCBu:
            actor.scene_record_id = Arg16(bytecode, actor.script_cursor, 1u);
            actor.anim_script_id = Arg8(bytecode, actor.script_cursor, 3u);
            actor.mirror = Arg8(bytecode, actor.script_cursor, 4u) & 1u;
            actor.script_cursor = static_cast<u16>(actor.script_cursor + 4u);
            break;
        case 0xCEu: {
            const u8 cur = actor.direction & 7u;
            const u8 goal = (ctx.leader_facing ^ 4u) & 7u;
            if (cur != goal) {
                const i8 delta = static_cast<i8>(goal - cur);
                actor.direction = static_cast<u8>((delta > 0 ? (cur + 1u) : (cur - 1u)) & 7u);
                actor.wait_timer = 2u;
                actor.script_cursor = static_cast<u16>(actor.script_cursor - 1u);
            }
            sel = actor.direction;
            break;
        }
        default:
            break;
        }
        break;
    case 0xD0u:
        switch (op) {
        case 0xD0u:
            if (ctx.events != nullptr) ctx.events->camera_cues.push_back({.kind = CameraCueKind::SnapPartyToScroll});
            break;
        case 0xD2u:
            actor.option_flags ^= kActorOptRouteStep;
            actor.scale_flag = (actor.option_flags & kActorOptRouteStep) != 0u ? 0u : 1u;
            break;
        case 0xD3u:
            actor.option_flags ^= kActorOptNoTarget;
            break;
        case 0xD7u:
            actor.callback_index = Arg8(bytecode, actor.script_cursor, 1u);
            actor.script_cursor = static_cast<u16>(actor.script_cursor + 1u);
            break;
        case 0xD8u:
            ctx.game_flags &= static_cast<u16>(~kGameFlagScrollLock);
            actor.interaction_flags |= kInteractionMoving;
            if (ctx.events != nullptr) ctx.events->camera_cues.push_back({.kind = CameraCueKind::UnlockScroll});
            break;
        case 0xD9u:
            if (ctx.message_busy) actor.script_cursor = static_cast<u16>(actor.script_cursor - 1u);
            break;
        case 0xDAu:
            if (ctx.window_effect_busy) actor.script_cursor = static_cast<u16>(actor.script_cursor - 1u);
            break;
        case 0xDEu:
            if (ctx.on_area_script) ctx.on_area_script(Arg8(bytecode, actor.script_cursor, 1u));
            sel = actor.direction;
            actor.script_cursor = static_cast<u16>(actor.script_cursor + 1u);
            break;
        case 0xDFu:
            if (ctx.battle_busy) actor.script_cursor = static_cast<u16>(actor.script_cursor - 1u);
            break;
        default:
            break;
        }
        break;
    case 0xE0u:
        switch (op) {
        case 0xE0u:
        case 0xE3u: {
            actor.target_direction = (op == 0xE0u) ? actor.direction : (actor.direction & 7u);
            if (op == 0xE0u) {
                actor.interaction_flags |= kInteractionMoving;
                sel = (ctx.leader_facing ^ 4u) & 7u;
            }
            actor.script_cursor = static_cast<u16>(actor.script_cursor + 1u);
            actor.message_id = Arg8(bytecode, actor.script_cursor, 0u);
            if (ctx.events != nullptr) {
                ctx.events->dialogues.push_back(DialogueTrigger{
                    .message_id = actor.message_id,
                    .actor_slot = actor.slot_index,
                    .facing = sel,
                });
            }
            actor.interaction_flags &= static_cast<u8>(~kInteractionScriptRequest);
            if ((actor.option_flags & kActorOptNoScriptStart) != 0u) {
                actor.interaction_flags &= static_cast<u8>(~kInteractionScriptPending);
            } else {
                actor.interaction_flags |= kInteractionScriptPending;
            }
            break;
        }
        case 0xE1u: {
            actor.target_direction = actor.direction;
            const u8 chosen = Arg8(bytecode, actor.script_cursor, 1u);
            actor.message_id = Arg8(bytecode, actor.script_cursor, 2u);
            if (ctx.events != nullptr) {
                ctx.events->dialogues.push_back(DialogueTrigger{
                    .message_id = actor.message_id,
                    .actor_slot = actor.slot_index,
                    .facing = chosen,
                });
            }
            actor.interaction_flags =
                static_cast<u8>((actor.interaction_flags & ~kInteractionScriptRequest) | kInteractionScriptPending);
            actor.script_cursor = static_cast<u16>(actor.script_cursor + 2u);
            sel = kActorNoFacing;
            break;
        }
        case 0xE2u:
            actor.message_id = Arg16(bytecode, actor.script_cursor, 1u);
            actor.script_cursor = static_cast<u16>(actor.script_cursor + 2u);
            break;
        case 0xE4u:
            actor.option_flags &= static_cast<u8>(~(kActorOptRouteLocked | kActorOptWaitStream));
            actor.interaction_flags &= static_cast<u8>(~kInteractionScriptRunning);
            break;
        case 0xE5u:
            ctx.game_flags &= static_cast<u16>(~kGameFlagScriptActive);
            actor.mode = actor.vars[0u];
            break;
        case 0xE6u:
            actor.flags = 0u;
            break;
        case 0xE7u:
            actor.mode = Arg8(bytecode, actor.script_cursor, 1u);
            actor.script_cursor = static_cast<u16>(actor.script_cursor + 1u);
            actor.script_steps = 0u;
            sel = kActorNoFacing;
            break;
        case 0xE8u:
            actor.move_mode = Arg8(bytecode, actor.script_cursor, 1u);
            actor.script_cursor = static_cast<u16>(actor.script_cursor + 1u);
            break;
        case 0xEAu:
            actor.tint_r = static_cast<i8>(Arg8(bytecode, actor.script_cursor, 1u));
            actor.tint_g = static_cast<i8>(Arg8(bytecode, actor.script_cursor, 2u));
            actor.tint_b = static_cast<i8>(Arg8(bytecode, actor.script_cursor, 3u));
            actor.script_cursor = static_cast<u16>(actor.script_cursor + 4u);
            break;
        case 0xEBu:
            actor.flags ^= kActorFlagHidden;
            break;
        case 0xECu:
            actor.option_flags ^= kActorOptNoScriptStart;
            break;
        case 0xEDu:
            actor.option_flags ^= kActorOptRouteLocked;
            break;
        case 0xEEu:
            actor.option_flags ^= kActorOptWaitStream;
            break;
        case 0xEFu:
            actor.interaction_flags |= kInteractionMoving;
            break;
        default:
            break;
        }
        break;
    case 0xF0u:
        switch (op) {
        case 0xF0u:
            ctx.game_flags &= static_cast<u16>(~kGameFlagScriptActive);
            break;
        case 0xF1u:
            ctx.game_flags |= kGameFlagScriptActive;
            break;
        case 0xF2u:
            sel = Arg8(bytecode, actor.script_cursor, 1u);
            actor.script_steps = Arg8(bytecode, actor.script_cursor, 2u);
            if (actor.script_steps != 0u) ApplyRouteMove(actor, sel, ctx);
            actor.script_cursor = static_cast<u16>(actor.script_cursor + 2u);
            break;
        case 0xF3u: {
            sel = Arg8(bytecode, actor.script_cursor, 1u);
            actor.script_steps = Arg8(bytecode, actor.script_cursor, 2u);
            const i16 target_z = static_cast<i16>(Arg16(bytecode, actor.script_cursor, 3u));
            if (actor.script_steps != 0u) {
                ApplyRouteMove(actor, sel, ctx);
                const i32 den = static_cast<i32>(actor.timer) * static_cast<i32>(actor.script_steps);
                actor.vel_z = DivSafe(static_cast<i32>(target_z) - static_cast<i32>(actor.PosZInt()), den);
                actor.interaction_flags |= kInteractionCursorMoving;
            }
            actor.script_cursor = static_cast<u16>(actor.script_cursor + 4u);
            break;
        }
        case 0xF4u: {
            actor.interaction_flags |= kInteractionCursorMoving;
            const i16 target_z = static_cast<i16>(Arg16(bytecode, actor.script_cursor, 1u));
            u8 ticks = Arg8(bytecode, actor.script_cursor, 3u);
            if (ticks == 0u) ticks = 1u;
            actor.timer = ticks;
            actor.vel_z = (static_cast<i32>(target_z) - static_cast<i32>(actor.PosZInt())) / static_cast<i32>(ticks);
            actor.vel_x = 0;
            actor.vel_y = 0;
            actor.script_cursor = static_cast<u16>(actor.script_cursor + 3u);
            break;
        }
        case 0xF5u:
            actor.interaction_flags &= static_cast<u8>(~kInteractionCursorMoving);
            break;
        case 0xF6u:
            ctx.scenario_step = Arg8(bytecode, actor.script_cursor, 1u);
            actor.script_cursor = static_cast<u16>(actor.script_cursor + 1u);
            break;
        case 0xF7u: {
            const i32 dst_x = (static_cast<i32>(Arg8(bytecode, actor.script_cursor, 1u)) << 16) |
                              (static_cast<i32>(Arg8(bytecode, actor.script_cursor, 2u)) << 8);
            const i32 dst_y = (static_cast<i32>(Arg8(bytecode, actor.script_cursor, 3u)) << 16) |
                              (static_cast<i32>(Arg8(bytecode, actor.script_cursor, 4u)) << 8);
            u8 steps = Arg8(bytecode, actor.script_cursor, 5u);
            if (steps == 0u) steps = 1u;
            sel = Arg8(bytecode, actor.script_cursor, 6u);
            if (actor.move_mode != 0u) {
                const i16 target_z = ctx.map != nullptr ? ctx.map->SampleHeight(dst_x, dst_y, false) : actor.PosZInt();
                actor.timer = steps;
                actor.counter = static_cast<u8>(steps + 1u);
                actor.flags |= kActorFlagStepMove;
                actor.vel_x = (dst_x - actor.x_fixed) / static_cast<i32>(steps);
                actor.vel_y = (dst_y - actor.y_fixed) / static_cast<i32>(steps);
                actor.vel_z =
                    (static_cast<i32>(target_z) - static_cast<i32>(actor.PosZInt())) / static_cast<i32>(steps);
            }
            actor.script_cursor = static_cast<u16>(actor.script_cursor + 6u);
            break;
        }
        case 0xFAu: {
            sel = Arg8(bytecode, actor.script_cursor, 1u);
            actor.script_steps = Arg8(bytecode, actor.script_cursor, 2u);
            const i16 target_z = static_cast<i16>(Arg16(bytecode, actor.script_cursor, 3u));
            if (actor.script_steps != 0u) {
                ApplyRouteMove(actor, sel, ctx);
                actor.interaction_flags |= kInteractionCursorMoving;
            }
            actor.vel_z = 0;
            actor.SetPosZInt(target_z);
            actor.script_cursor = static_cast<u16>(actor.script_cursor + 4u);
            break;
        }
        case 0xFFu:
            actor.script_cursor = static_cast<u16>(actor.script_cursor - 1u);
            break;
        default:
            break;
        }
        break;
    default:
        break;
    }

    actor.script_cursor = static_cast<u16>(actor.script_cursor + 1u);
    if (sel != kActorNoFacing) actor.direction = sel;
    return sel;
}

} // namespace bof3::sim_field
