#include <bof3/sim/field/actor_vm.hpp>
#include <engine/core/bytes.hpp>

#include <algorithm>
#include <cstdlib>
#include <limits>
#include <utility>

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

[[nodiscard]] constexpr i32 DivideOrZero(i32 num, i32 den) noexcept {
    return den != 0 ? num / den : 0;
}

constexpr u8 kGroupMask = 0xF0u;
constexpr u8 kPayloadMask = 0x0Fu;
constexpr u8 kFacingMask = kFacingCount - 1u;
constexpr u8 kOppositeFacing = kFacingCount / 2u;
constexpr u8 kHighBit = 0x80u;
constexpr u8 kRunStepMove = 1u << 0u;
constexpr u8 kRunStartPC = 1u << 1u;
constexpr u32 kCursorCount = 1u << std::numeric_limits<u16>::digits;

enum class ScriptTest : u8 {
    SceneRecord = 0x00,
    Area = 0x01,
    SceneFlag = 0x02,
    Variable0 = 0x03,
    Variable1 = 0x04,
    Variable2 = 0x05,
    Variable3 = 0x06,
    ScenarioStep = 0x07,
    CellType = 0x08,
    ScenarioFlag = 0x09,
    AnimationPC = 0x0A,
    Leader = 0x0B,
    EventFlag = 0x0C,
    VitalItem = 0x0D,
    SceneRecordAtMost = 0x0E,
    PartyFlag = 0x0F,
    Gene = 0x10,
};

enum class ScriptGroup : u8 {
    Flow = 0x00,
    Walk = 0x10,
    RouteWait = 0x50,
    Face = 0x60,
    Stage = 0x80,
    Spawn = 0x90,
    Variable = 0xA0,
    Sound = 0xB0,
    Appearance = 0xC0,
    Wait = 0xD0,
    Control = 0xE0,
    Motion = 0xF0,
};

// Actor bytecode uses the high nibble for dispatch. Unassigned bytes retain the behavior of their group.
enum class FlowOp : u8 {
    Jump = 0x01,
    Loop = 0x02,
    CallArea = 0x03,
    IfEqual = 0x04,
    IfValuesEqual = 0x05,
    IfLess = 0x06,
    IfValuesLess = 0x07,
    IfMask = 0x08,
    IfValuesMask = 0x09,
    Label = 0x0A,
    End = 0x0B,
    ShowBattlers = 0x0C,
    SetPosition = 0x0D,
    RunScript = 0x0E,
    RunTalkScript = 0x0F,
};

enum class FaceOp : u8 {
    FaceAxisHigh = 0x65,
    FaceAxisLow = 0x66,
};

enum class StageOp : u8 {
    BeginStage = 0x80,
    EndStage = 0x81,
    FadeWhite = 0x82,
    FadeBlack = 0x83,
    ScrollToLeader = 0x85,
    SetRecord = 0x86,
    StartXA = 0x89,
    WaitXA = 0x8B,
};

enum class SpawnOp : u8 {
    WaitAlive = 0x9F,
};

enum class VariableOp : u8 {
    Assign = 0u,
    WaitEqual = 1u,
    Increment = 2u,
    Skip = 3u,
};

enum class SoundOp : u8 {
    PlaySE = 0xB0,
    PlayBGM = 0xB4,
    FadeBGM = 0xB5,
    PlaySequence = 0xB8,
    StopSequence = 0xB9,
    FadeSequence = 0xBA,
    Decrescendo = 0xBB,
    QueueSEVolume = 0xBC,
    PlayDistanceCue = 0xBD,
    StartBGM = 0xBE,
};

enum class AppearanceOp : u8 {
    StartPaletteFade = 0xC0,
    AddPaletteFade = 0xC1,
    SubtractPaletteFade = 0xC2,
    AddScale = 0xC3,
    SubtractScale = 0xC4,
    SetTransparency = 0xC5,
    AddTint = 0xC6,
    ScaleAndMove = 0xC7,
    TurnTo = 0xC8,
    SetRotation = 0xC9,
    SetAction = 0xCA,
    SelectSceneScript = 0xCB,
    TurnToParty = 0xCE,
};

enum class WaitOp : u8 {
    SnapParty = 0xD0,
    ToggleRouteStep = 0xD2,
    ToggleNoTarget = 0xD3,
    SetCallback = 0xD7,
    UnlockScroll = 0xD8,
    WaitMessage = 0xD9,
    WaitWindow = 0xDA,
    CallAreaAndYield = 0xDE,
    WaitBattle = 0xDF,
};

enum class ControlOp : u8 {
    TalkFacingParty = 0xE0,
    TalkFacingSelected = 0xE1,
    SetMessage = 0xE2,
    TalkFacingCurrent = 0xE3,
    ReleaseRoute = 0xE4,
    EndScript = 0xE5,
    ClearActor = 0xE6,
    SelectRoute = 0xE7,
    SetMoveMode = 0xE8,
    SetTint = 0xEA,
    ToggleHidden = 0xEB,
    ToggleNoScriptStart = 0xEC,
    ToggleRouteLock = 0xED,
    ToggleWaitStream = 0xEE,
    MarkMoving = 0xEF,
};

enum class MotionOp : u8 {
    ClearScriptActive = 0xF0,
    SetScriptActive = 0xF1,
    Move = 0xF2,
    MoveRampZ = 0xF3,
    MoveZ = 0xF4,
    StopMoving = 0xF5,
    SetScenarioStep = 0xF6,
    WalkTo = 0xF7,
    SetActorMode = 0xF8,
    MoveSnapZ = 0xFA,
    Hold = 0xFF,
};

[[nodiscard]] constexpr u8 ReadByteAt(Span<const u8> bytes, usize index) noexcept {
    return core::ReadBe<u8>(bytes, index).value_or(0u);
}

[[nodiscard]] constexpr bool IsScriptVariable(ScriptTest test) noexcept {
    return test >= ScriptTest::Variable0 && test <= ScriptTest::Variable3;
}

[[nodiscard]] constexpr usize GetVariableIndex(ScriptTest test) noexcept {
    return static_cast<usize>(test) - static_cast<usize>(ScriptTest::Variable0);
}

[[nodiscard]] constexpr u8 GetLabelScanLength(Span<const u8> bytecode, usize offset) noexcept {
    constexpr u8 kExtendedMode = 7u;
    constexpr u8 kExtendedLength = 5u;
    constexpr usize kRunFlagsOffset = 3u;
    const u8 opcode = bytecode[offset];
    if (opcode == std::to_underlying(MotionOp::SetActorMode) && ReadByteAt(bytecode, offset + 1u) == kExtendedMode)
        return kExtendedLength;
    if ((opcode == std::to_underlying(FlowOp::RunScript) || opcode == std::to_underlying(FlowOp::RunTalkScript)) &&
        (ReadByteAt(bytecode, offset + kRunFlagsOffset) & kRunStartPC) != 0u)
        return kExtendedLength;
    return kActorScriptLengths[opcode];
}

[[nodiscard]] constexpr i32 PackFixedCoord(u8 tile, u8 half) noexcept {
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

enum class SetupKind : u8 {
    Entity = 0x00,
    NoRoute = 0x01,
    Attached = 0x02,
    Voiced = 0x03,
    WithAction = 0x04,
    AttachedFixed = 0x05,
    Party = 0x06,
    BattleEntry = 0x07,
    Blocker = 0x08,
    SearchSpot = 0x09,
    EntityDefinition = 0x0A,
    PartyDefinition = 0x0B,
};

void ApplyTint(FieldActorRecord& actor, u8 flags, u8 mask) noexcept {
    if ((flags & kHighBit) != 0u)
        actor.flags |= kActorFlagSemiTransparent;
    else
        actor.flags &= static_cast<u8>(~kActorFlagSemiTransparent);
    actor.tint_flags = flags & mask;
}

// ExecuteSetupRecord checks the full fixed-width record before decoding. Setup coordinates store half, then tile.
[[nodiscard]] i32 ReadSetupCoord(core::ByteReader& fields) noexcept {
    const u8 half = *fields.Le<u8>();
    return PackFixedCoord(*fields.Le<u8>(), half);
}

void ReadActorIdentity(core::ByteReader& fields, SetupKind kind, FieldActorRecord& actor) noexcept {
    if (kind == SetupKind::Party) {
        actor.is_party_actor = true;
        actor.character_id = *fields.Le<u8>();
    } else {
        actor.scene_record_id = *fields.Be<u16>();
    }
    if (kind <= SetupKind::WithAction || kind == SetupKind::Blocker) {
        ApplyTint(actor, *fields.Le<u8>(), kPayloadMask);
    } else if (kind == SetupKind::SearchSpot) {
        (void)fields.Take(1u);
    }
    if (kind < SetupKind::Blocker) {
        actor.half_width = *fields.Le<u8>();
        actor.half_height = *fields.Le<u8>();
    }
}

void ReadActorScript(core::ByteReader& fields, SetupKind kind, FieldActorRecord& actor) noexcept {
    actor.message_id = *fields.Be<u16>();
    if (kind == SetupKind::NoRoute) return;
    if (kind == SetupKind::WithAction) {
        actor.action_index = *fields.Le<u8>();
        return;
    }
    actor.script_index = *fields.Le<u8>();
    if (kind == SetupKind::Attached || kind == SetupKind::AttachedFixed) {
        actor.args[0] = *fields.Le<u8>();
        actor.args[1] = *fields.Le<u8>();
    } else if (kind == SetupKind::Voiced) {
        actor.voice_flags = *fields.Le<u8>();
    }
}

void ReadActorDefinition(core::ByteReader& fields, FieldActorRecord& actor) noexcept {
    actor.vars.back() = std::to_underlying(SetupKind::EntityDefinition);
    actor.scene_record_id = *fields.Le<u8>();
    actor.script_index = *fields.Le<u8>();
    (void)fields.Take(1u);
    actor.message_id = *fields.Be<u16>();
    actor.tint_r = actor.tint_g = actor.tint_b = std::numeric_limits<i8>::min();
}

[[nodiscard]] FieldActorRecord DecodeSetupActor(Span<const u8> record, SetupKind kind) noexcept {
    core::ByteReader fields{record.subspan(1u)};
    FieldActorRecord actor{};
    actor.record_type = std::to_underlying(kind);
    actor.direction = record.front() & kPayloadMask;
    actor.vars.back() = actor.record_type;
    const bool definition = kind >= SetupKind::EntityDefinition;
    if (!definition) ReadActorIdentity(fields, kind, actor);
    actor.x_fixed = ReadSetupCoord(fields);
    actor.y_fixed = ReadSetupCoord(fields);
    if (!definition) {
        actor.walk_dest_x = actor.x_fixed;
        actor.walk_dest_y = actor.y_fixed;
    }
    if (kind == SetupKind::SearchSpot) {
        actor.vars[2] = *fields.Le<u8>();
        actor.args.front() = *fields.Le<u16>();
        actor.param = *fields.Le<u8>();
        return actor;
    }

    actor.mode = *fields.Le<u8>();
    actor.move_mode = *fields.Le<u8>();
    actor.step = *fields.Le<u8>();
    ApplyOptionFlags(actor, *fields.Le<u8>());
    if (definition) {
        actor.is_party_actor = kind == SetupKind::PartyDefinition;
        ReadActorDefinition(fields, actor);
    } else if (kind == SetupKind::Blocker) {
        actor.message_id = std::numeric_limits<u16>::max();
        actor.mirror = (actor.option_flags & kActorOptNoScriptStart) != 0u ? 1u : 0u;
    } else {
        ReadActorScript(fields, kind, actor);
    }
    return actor;
}

usize ExecuteSetupRecord(Span<const u8> stream, usize pos, ScriptRuntimeContext& ctx, AreaSetupResult& out) {
    if (pos >= stream.size()) return stream.size();
    constexpr u8 kTypeShift = 4u;
    const u8 type = stream[pos] >> kTypeShift;
    const u8 len = kSetupRecordLengths[type];
    if (len == 0u || len > stream.size() - pos) return stream.size();

    const auto kind = static_cast<SetupKind>(type);
    if (!ctx.actors || kind > SetupKind::PartyDefinition) return pos + len;
    auto actor = DecodeSetupActor(stream.subspan(pos, len), kind);
    if (ctx.map) actor.SetPosZInt(ctx.map->SampleHeight(actor.x_fixed, actor.y_fixed, false));
    if (!ctx.actors->Spawn(actor)) {
        ++out.actors_dropped_by_cap;
        return pos + len;
    }
    ++out.actors_spawned;
    if (kind == SetupKind::Blocker || (kind == SetupKind::EntityDefinition && actor.move_mode == 0u)) {
        MarkBlockerCells(ctx.map, actor.x_fixed, actor.y_fixed, out.blocker_cells_marked);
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

[[nodiscard]] bool IsPartyConditionMet(ScriptTest test, u8 arg, const sim_party::PartySimulationState* party) noexcept {
    if (!party) return false;
    switch (test) {
    case ScriptTest::VitalItem:
        // A zero id searches for a free slot in the retail inventory.
        if (arg == 0u) return party->inventory.vital_items.size() < sim_party::kRetailVitalSlots;
        return party->HasVitalItem(arg);
    case ScriptTest::PartyFlag: {
        const auto* character = party->FindCharacterBySlot(arg);
        return character && (character->party_flags & sim_party::kPartyFlagJoined) != 0u;
    }
    case ScriptTest::Gene:
        return party->HasUnlockedGene(arg);
    default:
        return false;
    }
}

[[nodiscard]] bool IsWorldConditionMet(ScriptTest test, u8 arg, const ScriptRuntimeContext& ctx) noexcept {
    if (!ctx.flags) return false;
    if (IsScriptVariable(test)) return ctx.flags->script_vars[GetVariableIndex(test)] == arg;
    if (test == ScriptTest::SceneFlag) return ctx.flags->TestScenarioFlag(ctx.script_scenario_id, arg);
    if (test == ScriptTest::EventFlag) return ctx.flags->TestEventFlag(arg);
    return false;
}

[[nodiscard]] i32 ReadWorldValue(ScriptTest test, const ScriptRuntimeContext& ctx) noexcept {
    if (IsScriptVariable(test)) return ctx.flags ? ctx.flags->script_vars[GetVariableIndex(test)] : 0;
    if (test == ScriptTest::SceneFlag) {
        if (!ctx.flags || ctx.scenario_id >= sim_world::kScenarioCount) return 0;
        return static_cast<i32>(core::LoadLe<u32>(ctx.flags->scenario_flags[ctx.scenario_id].data()));
    }
    if (test == ScriptTest::EventFlag) {
        return ctx.flags ? static_cast<i32>(core::LoadLe<u32>(ctx.flags->event_flags.data())) : 0;
    }
    return std::numeric_limits<u8>::max();
}

void ApplyRouteMove(FieldActorRecord& actor, u8 facing, ScriptRuntimeContext& ctx) noexcept {
    const u8 slot = facing & kFacingMask;
    const u8 rate = actor.move_mode < kRouteSpeedScaleCount ? kRouteSpeedScale[actor.move_mode] : 0u;
    constexpr u8 kLongRouteTicks = 32u;
    constexpr u8 kShortRouteTicks = 16u;
    const u8 base_ticks = (slot == std::to_underlying(Facing::UpRight) || slot == std::to_underlying(Facing::DownLeft))
                              ? kLongRouteTicks
                              : kShortRouteTicks;
    actor.timer = static_cast<u8>(DivideOrZero(base_ticks, rate));
    actor.vel_x = kFacingOffsets[slot].x * static_cast<i32>(rate);
    actor.vel_y = kFacingOffsets[slot].y * static_cast<i32>(rate);
    const i32 dest_x = actor.x_fixed + actor.vel_x * static_cast<i32>(actor.timer);
    const i32 dest_y = actor.y_fixed + actor.vel_y * static_cast<i32>(actor.timer);
    if ((actor.interaction_flags & kInteractionCursorMoving) == 0u && ctx.map != nullptr) {
        bool is_step = false;
        i16 target_z = ctx.map->SampleHeightStep(dest_x, dest_y, slot, false, is_step);
        if (is_step) target_z = ctx.map->SampleHeight(dest_x, dest_y, false);
        actor.vel_z = DivideOrZero(static_cast<i32>(target_z) - static_cast<i32>(actor.PosZInt()), actor.timer);
    }
    actor.flags |= kActorFlagStepMove;
}

bool BeginRouteLeg(FieldActorRecord& actor, Span<const u8> program, ScriptRuntimeContext& ctx) {
    const bool repeat = actor.script_steps != 0u;
    if (!repeat && actor.script_cursor >= program.size()) return false;
    const u8 op = repeat ? 0u : program[actor.script_cursor];
    if (!repeat && !ActorScriptVm::IsRouteWalk(op)) {
        // Stage a current-facing message without advancing through the subsequent scenario wait.
        if (op == std::to_underlying(ControlOp::TalkFacingCurrent) && program.size() - actor.script_cursor >= 2u)
            (void)ActorScriptVm::Step(actor, program, ctx);
        return false;
    }
    const auto facing = static_cast<u8>(repeat ? actor.direction & kFacingMask
                                               : (op - std::to_underlying(ScriptGroup::Walk)) / kFacingCount);
    const auto delta = kFacingStepOffsets[facing];
    const i32 x = actor.x_fixed + delta.x;
    const i32 y = actor.y_fixed + delta.y;
    if (x < 0 || y < 0 || !ctx.map->InBounds(x / kCoordOne, y / kCoordOne)) return false;
    if (!(actor.option_flags & kActorOptNoTarget) && ctx.actors &&
        ctx.actors->FindActorSlotInRange(x, y, ctx.map->SampleHeight(x, y), actor.voice_flags, actor.slot_index))
        return false;

    if (repeat)
        ApplyRouteMove(actor, facing, ctx);
    else
        (void)ActorScriptVm::Step(actor, program, ctx);
    --actor.script_steps;
    actor.direction = facing | kFacingCount;
    return actor.timer != 0u;
}

struct ActorTick {
    FieldActorRecord& actor;
    Span<const u8> bytecode;
    ScriptRuntimeContext& ctx;
    u8 facing;
    u8 width = 1u;

    // Operands beyond the stream are zero. Only the committed cursor wraps at 16 bits.
    [[nodiscard]] u8 ReadByte() noexcept {
        const usize offset = static_cast<usize>(actor.script_cursor) + width;
        ++width;
        return ReadByteAt(bytecode, offset);
    }

    [[nodiscard]] u16 ReadWord() noexcept {
        const u16 high = ReadByte();
        return static_cast<u16>((high << core::kBitsPerByte) | ReadByte());
    }

    [[nodiscard]] i32 ReadDelta() noexcept {
        return static_cast<i32>(static_cast<i16>(ReadWord())) << core::kBitsPerByte;
    }

    void Seek(u16 target) noexcept {
        actor.script_cursor = target;
        width = 0u;
    }

    void SeekLabel(u16 target) noexcept { Seek(ActorScriptVm::FindLabel(target, static_cast<u8>(target), bytecode)); }

    void CallAreaScript() {
        const u8 index = ReadByte();
        if (ctx.on_area_script) ctx.on_area_script(index);
        facing = actor.direction;
    }

    void StartAnimation(u8 id, Opt<u8> start_pc = {}) noexcept {
        actor.interaction_flags |= kInteractionScriptRunning;
        actor.option_flags |= kActorOptRouteLocked;
        actor.anim_script_id = id;
        if (start_pc) actor.anim_pc = *start_pc;
    }

    void EmitCamera(CameraCueKind kind) const {
        if (ctx.events) ctx.events->camera_cues.push_back({.kind = kind});
    }

    [[nodiscard]] u8 GetFacingTowardParty() const noexcept {
        return (ctx.leader_facing ^ kOppositeFacing) & kFacingMask;
    }
};

void Branch(ActorTick& tick, FlowOp op) noexcept {
    const u8 operand = tick.ReadByte();
    const i32 left =
        (std::to_underlying(op) & 1u) != 0u ? ActorScriptVm::ReadValue(operand, tick.actor, tick.ctx) : operand;
    const i32 right = ActorScriptVm::ReadValue(tick.ReadByte(), tick.actor, tick.ctx);
    bool taken = (right & left) != 0;
    if (op <= FlowOp::IfValuesEqual)
        taken = right == left;
    else if (op <= FlowOp::IfValuesLess)
        taken = right < left;
    if (!taken) tick.width += sizeof(u16);
    tick.SeekLabel(tick.ReadWord());
}

void RunScript(ActorTick& tick, FlowOp op) noexcept {
    auto& actor = tick.actor;
    u8 id = tick.ReadByte();
    const auto leader = tick.ctx.leader_character_id;
    if (op == FlowOp::RunTalkScript && id < kTalkMessageIds.size() && leader < kTalkMessageIds[id].size()) {
        id = kTalkMessageIds[id][leader];
    }
    actor.mirror = tick.ReadByte();
    const u8 flags = tick.ReadByte();
    if ((flags & kRunStepMove) != 0u)
        actor.flags |= kActorFlagStepMove;
    else
        actor.flags &= static_cast<u8>(~kActorFlagStepMove);
    tick.StartAnimation(id, (flags & kRunStartPC) != 0u ? tick.ReadByte() : 0u);
}

void Repeat(ActorTick& tick) noexcept {
    auto& actor = tick.actor;
    const auto displacement = static_cast<i8>(tick.ReadByte());
    const u8 count = tick.ReadByte();
    if (actor.script_count == 0u) {
        actor.script_count = count;
    } else if (--actor.script_count == 0u) {
        return;
    }
    tick.Seek(static_cast<u16>(actor.script_cursor + displacement));
}

void RunFlow(ActorTick& tick, FlowOp op) {
    auto& actor = tick.actor;
    if (op >= FlowOp::IfEqual && op <= FlowOp::IfValuesMask) {
        Branch(tick, op);
        return;
    }
    switch (op) {
    case FlowOp::Jump: {
        constexpr u16 kTargetMask = 0xC000u;
        const u16 target = tick.ReadWord();
        if ((target & kTargetMask) == kLabelFlag)
            tick.SeekLabel(target);
        else
            tick.Seek(static_cast<u16>(actor.script_cursor + target));
        return;
    }
    case FlowOp::Loop:
        Repeat(tick);
        break;
    case FlowOp::CallArea:
        tick.CallAreaScript();
        break;
    case FlowOp::Label:
    case FlowOp::ShowBattlers:
        tick.width = kActorScriptLengths[std::to_underlying(op)];
        return;
    case FlowOp::End:
        tick.Seek(0u);
        break;
    case FlowOp::SetPosition: {
        const u8 x = tick.ReadByte();
        actor.x_fixed = PackFixedCoord(x, tick.ReadByte());
        const u8 y = tick.ReadByte();
        actor.y_fixed = PackFixedCoord(y, tick.ReadByte());
        if (tick.ctx.map != nullptr) actor.SetPosZInt(tick.ctx.map->SampleHeight(actor.x_fixed, actor.y_fixed, false));
        return;
    }
    case FlowOp::RunScript:
    case FlowOp::RunTalkScript:
        RunScript(tick, op);
        break;
    default:
        return;
    }
}

[[nodiscard]] bool UpdateVariable(ActorTick& tick, u8 opcode) noexcept {
    constexpr u8 kIndexMask = 0x0Cu;
    constexpr u8 kIndexShift = 2u;
    constexpr u8 kOperationMask = 0x03u;
    const usize index = (opcode & kIndexMask) >> kIndexShift;
    auto* variable = tick.ctx.flags ? &tick.ctx.flags->script_vars[index] : nullptr;
    switch (static_cast<VariableOp>(opcode & kOperationMask)) {
    case VariableOp::Assign: {
        const u8 value = tick.ReadByte();
        if (variable) *variable = value;
        break;
    }
    case VariableOp::WaitEqual:
        return (variable ? *variable : 0u) == tick.ReadByte();
    case VariableOp::Increment:
        if (variable) ++*variable;
        break;
    case VariableOp::Skip:
        break;
    }
    return true;
}

void EmitSound(ActorTick& tick, SoundOp op) {
    const auto opcode = std::to_underlying(op);
    if (!tick.ctx.events) {
        tick.width = std::max<u8>(1u, kActorScriptLengths[opcode]);
        return;
    }
    auto& cues = tick.ctx.events->audio_cues;
    if (op < SoundOp::PlayBGM) {
        const auto page = static_cast<u16>(opcode - std::to_underlying(SoundOp::PlaySE));
        cues.push_back(
            {.kind = AudioCueKind::PlaySe, .cue_id = static_cast<u16>((page << core::kBitsPerByte) | tick.ReadByte())});
        return;
    }
    switch (op) {
    case SoundOp::PlayBGM:
        cues.push_back({.kind = AudioCueKind::PlayBgm, .cue_id = tick.ReadByte()});
        break;
    case SoundOp::FadeBGM:
        cues.push_back({.kind = AudioCueKind::FadeOutBgm, .cue_id = tick.ReadByte()});
        break;
    case SoundOp::StartBGM:
        cues.push_back({.kind = AudioCueKind::StartBgm, .cue_id = tick.ReadByte()});
        break;
    case SoundOp::PlaySequence: {
        // The final encoded argument feeds both trailing sequence parameters.
        const u8 first = tick.ReadByte();
        const u8 second = tick.ReadByte();
        const u8 last = tick.ReadByte();
        cues.push_back({.kind = AudioCueKind::PlaySequence, .arg0 = first, .arg1 = second, .arg2 = last, .arg3 = last});
        break;
    }
    case SoundOp::StopSequence:
        cues.push_back({.kind = AudioCueKind::StopSequence, .arg0 = tick.ReadByte(), .arg1 = tick.ReadByte()});
        break;
    case SoundOp::FadeSequence:
    case SoundOp::Decrescendo:
        cues.push_back({.kind = op == SoundOp::FadeSequence ? AudioCueKind::FadeInSequence : AudioCueKind::Decrescendo,
                        .arg0 = tick.ReadByte(),
                        .arg1 = tick.ReadByte(),
                        .arg2 = tick.ReadByte(),
                        .arg3 = tick.ReadByte()});
        break;
    case SoundOp::QueueSEVolume:
        cues.push_back({.kind = AudioCueKind::QueueSeVolume,
                        .cue_id = tick.ReadWord(),
                        .arg0 = tick.ReadByte(),
                        .arg1 = tick.ReadByte()});
        break;
    case SoundOp::PlayDistanceCue:
        cues.push_back({.kind = AudioCueKind::PlayDistanceCue, .cue_id = tick.ReadWord(), .arg0 = tick.ReadByte()});
        break;
    default:
        break;
    }
}

void SelectFacing(ActorTick& tick, FaceOp op) noexcept {
    auto& actor = tick.actor;
    constexpr std::array<u8, 5u> kFacingBases{0u, 0x14u, 0x1Cu, 0x24u, 0x2Cu};
    constexpr u8 kHighAxis = 0x34u;
    constexpr u8 kLowAxis = 0x10u;
    const usize index = std::to_underlying(op) & kPayloadMask;
    u8 animation = actor.direction & kFacingMask;
    if (index < kFacingBases.size()) {
        animation += kFacingBases[index];
    } else if (op == FaceOp::FaceAxisHigh || op == FaceOp::FaceAxisLow) {
        const u8 base = op == FaceOp::FaceAxisHigh ? kHighAxis : kLowAxis;
        animation = static_cast<u8>(base | (animation >> 1u));
        actor.direction = static_cast<u8>((actor.direction & kFacingMask) | 1u);
    }
    tick.StartAnimation(animation);
    tick.facing = actor.direction;
}

void RunStage(ActorTick& tick, StageOp op) {
    auto& actor = tick.actor;
    auto& ctx = tick.ctx;
    switch (op) {
    case StageOp::BeginStage:
        ctx.game_flags |= kGameFlagScriptActive;
        break;
    case StageOp::EndStage:
        ctx.game_flags &= static_cast<u16>(~kGameFlagScriptActive);
        break;
    case StageOp::FadeWhite:
        actor.interaction_flags |= kInteractionFadeWhite;
        tick.EmitCamera(CameraCueKind::FadeWhite);
        break;
    case StageOp::FadeBlack:
        actor.interaction_flags |= kInteractionFadeBlack;
        tick.EmitCamera(CameraCueKind::FadeBlack);
        break;
    case StageOp::ScrollToLeader:
        tick.EmitCamera(CameraCueKind::ScrollToLeader);
        break;
    case StageOp::SetRecord:
        actor.script_index = tick.ReadByte();
        tick.Seek(0u);
        break;
    case StageOp::StartXA: {
        const u16 id = tick.ReadWord();
        if (ctx.events) ctx.events->audio_cues.push_back({.kind = AudioCueKind::StartXa, .cue_id = id});
        break;
    }
    case StageOp::WaitXA:
        if (!ctx.xa_idle) tick.width = 0u;
        break;
    default:
        break;
    }
}

void Turn(ActorTick& tick, AppearanceOp op) noexcept {
    auto& actor = tick.actor;
    const bool toward_party = op == AppearanceOp::TurnToParty;
    const u8 current = toward_party ? actor.direction & kFacingMask : actor.direction;
    const u8 goal = toward_party ? tick.GetFacingTowardParty() : tick.ReadByte();
    constexpr u8 kPartyTurnTicks = 2u;
    const u8 turn = toward_party ? kPartyTurnTicks : tick.ReadByte();
    if (current != goal) {
        const bool clockwise = toward_party ? goal > current : (turn & kHighBit) != 0u;
        actor.direction = static_cast<u8>((clockwise ? current + 1u : current - 1u) & kFacingMask);
        actor.wait_timer = turn & kPayloadMask;
        tick.width = 0u;
    }
    tick.facing = actor.direction;
}

void ChangeScale(ActorTick& tick, AppearanceOp op) noexcept {
    auto& actor = tick.actor;
    if (op == AppearanceOp::ScaleAndMove) {
        constexpr u8 kScaleWithMotion = 2u;
        actor.scale_flag = kScaleWithMotion;
        actor.scale_x += tick.ReadDelta();
        actor.scale_y += tick.ReadDelta();
        actor.x_fixed += tick.ReadDelta();
        actor.y_fixed += tick.ReadDelta();
        actor.z_fixed += tick.ReadDelta();
        return;
    }
    const i32 sign = op == AppearanceOp::AddScale ? 1 : -1;
    actor.scale_flag = tick.ReadByte();
    actor.scale_x += sign * tick.ReadDelta();
    actor.scale_y += sign * tick.ReadDelta();
}

void ChangeAppearance(ActorTick& tick, AppearanceOp op) noexcept {
    auto& actor = tick.actor;
    if (op == AppearanceOp::TurnTo || op == AppearanceOp::TurnToParty) {
        Turn(tick, op);
        return;
    }
    switch (op) {
    case AppearanceOp::StartPaletteFade:
        tick.width = kActorScriptLengths[std::to_underlying(op)];
        break;
    case AppearanceOp::AddPaletteFade:
    case AppearanceOp::SubtractPaletteFade: {
        // Execution consumes four bytes for both deltas, although label scanning skips five for 0xC1.
        constexpr u8 kPaletteDeltaBytes = 4u;
        tick.width = kPaletteDeltaBytes;
        break;
    }
    case AppearanceOp::AddScale:
    case AppearanceOp::SubtractScale:
    case AppearanceOp::ScaleAndMove:
        ChangeScale(tick, op);
        break;
    case AppearanceOp::SetTransparency: {
        constexpr u8 kTintMask = 0x03u;
        ApplyTint(actor, tick.ReadByte(), kTintMask);
        break;
    }
    case AppearanceOp::AddTint:
        actor.tint_r = static_cast<i8>(actor.tint_r + static_cast<i8>(tick.ReadByte()));
        actor.tint_g = static_cast<i8>(actor.tint_g + static_cast<i8>(tick.ReadByte()));
        actor.tint_b = static_cast<i8>(actor.tint_b + static_cast<i8>(tick.ReadByte()));
        break;
    case AppearanceOp::SetRotation:
        actor.rotation = tick.ReadByte();
        break;
    case AppearanceOp::SetAction:
        actor.action_index = tick.ReadByte();
        break;
    case AppearanceOp::SelectSceneScript:
        actor.scene_record_id = tick.ReadWord();
        actor.anim_script_id = tick.ReadByte();
        actor.mirror = tick.ReadByte() & 1u;
        break;
    default:
        break;
    }
}

void RunWait(ActorTick& tick, WaitOp op) {
    auto& actor = tick.actor;
    auto& ctx = tick.ctx;
    switch (op) {
    case WaitOp::SnapParty:
        tick.EmitCamera(CameraCueKind::SnapPartyToScroll);
        break;
    case WaitOp::ToggleRouteStep:
        actor.option_flags ^= kActorOptRouteStep;
        actor.scale_flag = (actor.option_flags & kActorOptRouteStep) != 0u ? 0u : 1u;
        break;
    case WaitOp::ToggleNoTarget:
        actor.option_flags ^= kActorOptNoTarget;
        break;
    case WaitOp::SetCallback:
        actor.callback_index = tick.ReadByte();
        break;
    case WaitOp::UnlockScroll:
        ctx.game_flags &= static_cast<u16>(~kGameFlagScrollLock);
        actor.interaction_flags |= kInteractionMoving;
        tick.EmitCamera(CameraCueKind::UnlockScroll);
        break;
    case WaitOp::WaitMessage:
        if (ctx.message_busy) tick.width = 0u;
        break;
    case WaitOp::WaitWindow:
        if (ctx.window_effect_busy) tick.width = 0u;
        break;
    case WaitOp::CallAreaAndYield:
        tick.CallAreaScript();
        break;
    case WaitOp::WaitBattle:
        if (ctx.battle_busy) tick.width = 0u;
        break;
    default:
        break;
    }
}

void StartDialogue(ActorTick& tick, ControlOp op) {
    auto& actor = tick.actor;
    actor.target_direction = op == ControlOp::TalkFacingCurrent ? actor.direction & kFacingMask : actor.direction;
    u8 dialogue_facing = tick.facing;
    if (op == ControlOp::TalkFacingSelected) {
        dialogue_facing = tick.ReadByte();
        actor.message_id = tick.ReadByte();
        tick.facing = kActorNoFacing;
    } else {
        if (op == ControlOp::TalkFacingParty) {
            actor.interaction_flags |= kInteractionMoving;
            tick.facing = dialogue_facing = tick.GetFacingTowardParty();
        }
        // These opcodes advance the 16-bit cursor before fetching the message byte.
        ++actor.script_cursor;
        actor.message_id = ReadByteAt(tick.bytecode, actor.script_cursor);
    }
    if (tick.ctx.events)
        tick.ctx.events->dialogues.push_back(
            {.message_id = actor.message_id, .actor_slot = actor.slot_index, .facing = dialogue_facing});
    actor.interaction_flags &= static_cast<u8>(~kInteractionScriptRequest);
    if (op == ControlOp::TalkFacingSelected || (actor.option_flags & kActorOptNoScriptStart) == 0u)
        actor.interaction_flags |= kInteractionScriptPending;
    else
        actor.interaction_flags &= static_cast<u8>(~kInteractionScriptPending);
}

void RunControl(ActorTick& tick, ControlOp op) {
    auto& actor = tick.actor;
    if (op <= ControlOp::TalkFacingCurrent) {
        if (op == ControlOp::SetMessage)
            actor.message_id = tick.ReadWord();
        else
            StartDialogue(tick, op);
        return;
    }
    switch (op) {
    case ControlOp::ReleaseRoute:
        actor.option_flags &= static_cast<u8>(~(kActorOptRouteLocked | kActorOptWaitStream));
        actor.interaction_flags &= static_cast<u8>(~kInteractionScriptRunning);
        break;
    case ControlOp::EndScript:
        tick.ctx.game_flags &= static_cast<u16>(~kGameFlagScriptActive);
        actor.mode = actor.vars.front();
        break;
    case ControlOp::ClearActor:
        actor.flags = 0u;
        break;
    case ControlOp::SelectRoute:
        actor.mode = tick.ReadByte();
        actor.script_steps = 0u;
        tick.facing = kActorNoFacing;
        break;
    case ControlOp::SetMoveMode:
        actor.move_mode = tick.ReadByte();
        break;
    case ControlOp::SetTint:
        actor.tint_r = static_cast<i8>(tick.ReadByte());
        actor.tint_g = static_cast<i8>(tick.ReadByte());
        actor.tint_b = static_cast<i8>(tick.ReadByte());
        ++tick.width; // This tint operation consumes a fourth byte without applying it.
        break;
    case ControlOp::ToggleHidden:
        actor.flags ^= kActorFlagHidden;
        break;
    case ControlOp::ToggleNoScriptStart:
        actor.option_flags ^= kActorOptNoScriptStart;
        break;
    case ControlOp::ToggleRouteLock:
        actor.option_flags ^= kActorOptRouteLocked;
        break;
    case ControlOp::ToggleWaitStream:
        actor.option_flags ^= kActorOptWaitStream;
        break;
    case ControlOp::MarkMoving:
        actor.interaction_flags |= kInteractionMoving;
        break;
    default:
        break;
    }
}

void MoveRoute(ActorTick& tick, MotionOp op) noexcept {
    auto& actor = tick.actor;
    tick.facing = tick.ReadByte();
    actor.script_steps = tick.ReadByte();
    const i16 target_z = op == MotionOp::Move ? i16{0} : static_cast<i16>(tick.ReadWord());
    if (actor.script_steps != 0u) {
        ApplyRouteMove(actor, tick.facing, tick.ctx);
        if (op != MotionOp::Move) actor.interaction_flags |= kInteractionCursorMoving;
        if (op == MotionOp::MoveRampZ) {
            const i32 ticks = static_cast<i32>(actor.timer) * actor.script_steps;
            actor.vel_z = DivideOrZero(target_z - actor.PosZInt(), ticks);
        }
    }
    if (op == MotionOp::MoveSnapZ) {
        actor.vel_z = 0;
        actor.SetPosZInt(target_z);
    }
}

void WalkTo(ActorTick& tick) noexcept {
    auto& actor = tick.actor;
    const i32 x = static_cast<i32>(tick.ReadWord()) << core::kBitsPerByte;
    const i32 y = static_cast<i32>(tick.ReadWord()) << core::kBitsPerByte;
    const u8 steps = std::max<u8>(1u, tick.ReadByte());
    tick.facing = tick.ReadByte();
    if (actor.move_mode == 0u) return;
    const i16 z = tick.ctx.map ? tick.ctx.map->SampleHeight(x, y, false) : actor.PosZInt();
    actor.timer = steps;
    actor.counter = static_cast<u8>(steps + 1u);
    actor.flags |= kActorFlagStepMove;
    actor.vel_x = (x - actor.x_fixed) / steps;
    actor.vel_y = (y - actor.y_fixed) / steps;
    actor.vel_z = (z - actor.PosZInt()) / steps;
}

void RunMotion(ActorTick& tick, MotionOp op) noexcept {
    auto& actor = tick.actor;
    auto& ctx = tick.ctx;
    switch (op) {
    case MotionOp::ClearScriptActive:
        ctx.game_flags &= static_cast<u16>(~kGameFlagScriptActive);
        break;
    case MotionOp::SetScriptActive:
        ctx.game_flags |= kGameFlagScriptActive;
        break;
    case MotionOp::Move:
    case MotionOp::MoveRampZ:
    case MotionOp::MoveSnapZ:
        MoveRoute(tick, op);
        break;
    case MotionOp::MoveZ: {
        actor.interaction_flags |= kInteractionCursorMoving;
        const auto target_z = static_cast<i16>(tick.ReadWord());
        actor.timer = std::max<u8>(1u, tick.ReadByte());
        actor.vel_z = (target_z - actor.PosZInt()) / actor.timer;
        actor.vel_x = 0;
        actor.vel_y = 0;
        break;
    }
    case MotionOp::StopMoving:
        actor.interaction_flags &= static_cast<u8>(~kInteractionCursorMoving);
        break;
    case MotionOp::SetScenarioStep:
        ctx.scenario_step = tick.ReadByte();
        break;
    case MotionOp::WalkTo:
        WalkTo(tick);
        break;
    case MotionOp::Hold:
        tick.width = 0u;
        break;
    default:
        break;
    }
}

void RunAction(ActorTick& tick, u8 opcode) {
    auto& actor = tick.actor;
    const auto group = static_cast<ScriptGroup>(opcode & kGroupMask);
    if (group >= ScriptGroup::Walk && group < ScriptGroup::RouteWait) {
        tick.facing = static_cast<u8>((opcode - std::to_underlying(ScriptGroup::Walk)) / kFacingCount);
        actor.script_steps = opcode & kFacingMask;
        if (actor.script_steps != 0u) ApplyRouteMove(actor, tick.facing, tick.ctx);
        return;
    }
    switch (group) {
    case ScriptGroup::RouteWait:
        actor.wait_timer = opcode & kPayloadMask;
        break;
    case ScriptGroup::Face:
        SelectFacing(tick, static_cast<FaceOp>(opcode));
        break;
    case ScriptGroup::Stage:
        RunStage(tick, static_cast<StageOp>(opcode));
        break;
    case ScriptGroup::Spawn:
        if (opcode != std::to_underlying(SpawnOp::WaitAlive)) tick.width += sizeof(u16);
        break;
    case ScriptGroup::Appearance:
        ChangeAppearance(tick, static_cast<AppearanceOp>(opcode));
        break;
    case ScriptGroup::Wait:
        RunWait(tick, static_cast<WaitOp>(opcode));
        break;
    case ScriptGroup::Control:
        RunControl(tick, static_cast<ControlOp>(opcode));
        break;
    case ScriptGroup::Motion:
        RunMotion(tick, static_cast<MotionOp>(opcode));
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
    const ActorHandle h = m_actors.Insert(record);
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
    constexpr i32 kHeightShift = 7;
    constexpr i32 kHeightPadding = 0x100;
    if (height_diff > (total_reach << kHeightShift) + kHeightPadding) return false;

    const i32 x = rec.x_fixed + rec.vel_x * static_cast<i32>(rec.timer);
    const i32 y = rec.y_fixed + rec.vel_y * static_cast<i32>(rec.timer);
    const i32 bound = (total_reach + 2) << (kCoordShift - 1);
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
    constexpr u8 kTestMask = 0x1Fu;
    const auto test = static_cast<ScriptTest>(test_id & kTestMask);
    switch (test) {
    case ScriptTest::SceneRecord:
        return ctx.scenario_id == arg;
    case ScriptTest::Area:
        return static_cast<u8>(ctx.area_id) == arg;
    case ScriptTest::ScenarioStep:
        return ctx.scenario_step == arg;
    case ScriptTest::CellType:
        return ctx.cell_type == arg;
    case ScriptTest::ScenarioFlag:
        return ((ctx.scenario_flags & 1u) != 0u) == (arg == 1u);
    case ScriptTest::Leader:
        return ctx.leader_character_id == arg;
    case ScriptTest::SceneRecordAtMost:
        return ctx.scenario_id <= arg;
    case ScriptTest::VitalItem:
    case ScriptTest::PartyFlag:
    case ScriptTest::Gene:
        return IsPartyConditionMet(test, arg, ctx.party);
    default:
        return IsWorldConditionMet(test, arg, ctx);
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
    const auto test = static_cast<ScriptTest>(value_id);
    switch (test) {
    case ScriptTest::SceneRecord:
    case ScriptTest::SceneRecordAtMost:
        return static_cast<i8>(ctx.scenario_id);
    case ScriptTest::Area:
        return ctx.area_id;
    case ScriptTest::ScenarioStep:
        return static_cast<i8>(ctx.scenario_step);
    case ScriptTest::CellType:
        return ctx.cell_type;
    case ScriptTest::ScenarioFlag:
        return ctx.scenario_flags & 1u;
    case ScriptTest::AnimationPC:
        return actor.anim_pc;
    case ScriptTest::Leader:
        return ctx.leader_character_id;
    case ScriptTest::VitalItem:
        return 1;
    default:
        return ReadWorldValue(test, ctx);
    }
}

u16 ActorScriptVm::FindLabel(u16 cursor, u8 wanted_id, Span<const u8> bytecode) noexcept {
    if (bytecode.empty()) return 0u;
    if ((cursor & kLabelFlag) == 0u) return cursor;

    usize offset = 0u;
    for (u32 steps = 0u; offset < bytecode.size() && steps <= kCursorCount; ++steps) {
        if (bytecode[offset] == std::to_underlying(FlowOp::Label) && offset + 1u < bytecode.size() &&
            bytecode[offset + 1u] == wanted_id) {
            return static_cast<u16>(offset);
        }
        const u8 length = GetLabelScanLength(bytecode, offset);
        if (length == 0u) break;
        offset += length;
    }
    return 0u;
}

bool ActorScriptVm::IsRouteWalk(u8 opcode) noexcept {
    return opcode >= std::to_underlying(ScriptGroup::Walk) && opcode < std::to_underlying(ScriptGroup::RouteWait) &&
           (opcode & kFacingMask) != 0u;
}

void ActorScriptVm::AdvanceRoute(FieldActorRecord& actor, Span<const u8> program, ScriptRuntimeContext& ctx) {
    // Actor_RunRoute keeps the current half-step alive until Area_SetXFixed reaches the next height sample.
    constexpr u8 kScriptBusy = kInteractionScriptPending | kInteractionScriptRunning;
    if (!ctx.map || (actor.interaction_flags & kScriptBusy)) return;
    if (!actor.timer && !BeginRouteLeg(actor, program, ctx)) {
        actor.direction &= kFacingMask;
        actor.flags &= static_cast<u8>(~kActorFlagStepMove);
        return;
    }
    actor.x_fixed += actor.vel_x;
    actor.y_fixed += actor.vel_y;
    actor.SetPosZInt(static_cast<i16>(actor.PosZInt() + actor.vel_z));
    if (--actor.timer == 0u) actor.SetPosZInt(ctx.map->SampleHeight(actor.x_fixed, actor.y_fixed, false));
    actor.interaction_flags |= kInteractionScriptRequest;
}

u8 ActorScriptVm::Step(FieldActorRecord& actor, Span<const u8> bytecode, ScriptRuntimeContext& ctx) {
    ActorTick tick{actor, bytecode, ctx, actor.direction};
    // A tick can run one full cursor range of prefixes, followed by at most one action.
    u32 remaining = kCursorCount;
    while (actor.script_cursor < bytecode.size()) {
        const u8 opcode = bytecode[actor.script_cursor];
        const auto group = static_cast<ScriptGroup>(opcode & kGroupMask);
        tick.width = 1u;
        const bool prefix = group == ScriptGroup::Flow || group == ScriptGroup::Variable || group == ScriptGroup::Sound;
        if (!prefix) {
            RunAction(tick, opcode);
        } else {
            if (remaining == 0u) break;
            --remaining;
            if (group == ScriptGroup::Flow)
                RunFlow(tick, static_cast<FlowOp>(opcode));
            else if (group == ScriptGroup::Sound)
                EmitSound(tick, static_cast<SoundOp>(opcode));
            else if (!UpdateVariable(tick, opcode))
                break;
        }
        actor.script_cursor = static_cast<u16>(actor.script_cursor + tick.width);
        if (!prefix) {
            if (tick.facing != kActorNoFacing) actor.direction = tick.facing;
            break;
        }
    }
    return tick.facing;
}

} // namespace bof3::sim_field
